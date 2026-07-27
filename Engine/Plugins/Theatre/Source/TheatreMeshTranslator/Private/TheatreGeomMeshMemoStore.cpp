// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreGeomMeshMemoStore.h"

#include "HAL/ThreadSafeCounter64.h"
#include "Misc/SecureHash.h"
#include "Misc/StringBuilder.h"

namespace TheatreGeomMeshMemoStoreImpl
{
    // Field separator that cannot appear inside a USD layer identifier / prim path in a way that would
    // let two distinct input sets collide after concatenation. We use a control-char run.
    static const TCHAR* FieldSep = TEXT("\x1f|\x1f");

    // Session-scoped parse counter (see header). Atomic so the async parse path and the game-thread
    // test assertions don't race.
    static FThreadSafeCounter GParseCounter;

    // Monotonic batch-id allocator. Session-global (not thread-local) so an id is unique across the
    // whole process — a re-entrant nested dispatch on the same thread still gets a distinct id, and
    // two threads dispatching concurrently never collide. Starts at 0; Increment() returns the new
    // value, so the first id handed out is 1 (0 is reserved for "no active batch").
    static FThreadSafeCounter64 GBatchIdCounter;

    // This thread's active batch. Translation runs on the game thread and reads this in CreateAssets;
    // each thread that opens a dispatch scope tracks its own current batch.
    static thread_local uint64 GCurrentBatchId = 0;
}

FTheatreGeomMeshMemoStore& FTheatreGeomMeshMemoStore::Get()
{
    // Function-local static: constructed on first use, destroyed at process exit. Session-scoped by
    // construction, never serialized.
    static FTheatreGeomMeshMemoStore Instance;
    return Instance;
}

bool FTheatreGeomMeshMemoStore::TryGet(uint64 MemoKey, FTheatreGeomMeshMemoEntry& OutEntry) const
{
    FScopeLock Lock(&CriticalSection);
    if (const FTheatreGeomMeshMemoEntry* Found = KeyToEntry.Find(MemoKey))
    {
        OutEntry = *Found;
        return true;
    }
    return false;
}

void FTheatreGeomMeshMemoStore::Record(uint64 MemoKey, const FString& PrefixedAssetHash, uint32 RecordedObjectId, uint64 BatchId)
{
    if (PrefixedAssetHash.IsEmpty())
    {
        // Never record an empty hash — an empty value would masquerade as a valid HIT and then fail
        // to resolve a cached asset. Callers must gate on a non-empty hash before recording.
        return;
    }

    if (BatchId == 0)
    {
        // A record with no owning batch could never be purged (PurgeBatch is keyed by id) => the
        // unbounded-growth bug. The translator never records outside a batch, but guard defensively.
        return;
    }

    FScopeLock Lock(&CriticalSection);
    KeyToEntry.Add(MemoKey, FTheatreGeomMeshMemoEntry{PrefixedAssetHash, RecordedObjectId});
    BatchToKeys.FindOrAdd(BatchId).AddUnique(MemoKey);
}

void FTheatreGeomMeshMemoStore::PurgeBatch(uint64 BatchId)
{
    if (BatchId == 0)
    {
        return;
    }

    FScopeLock Lock(&CriticalSection);
    if (TArray<uint64>* Keys = BatchToKeys.Find(BatchId))
    {
        for (uint64 MemoKey : *Keys)
        {
            KeyToEntry.Remove(MemoKey);
        }
        BatchToKeys.Remove(BatchId);
    }
}

void FTheatreGeomMeshMemoStore::Reset()
{
    FScopeLock Lock(&CriticalSection);
    KeyToEntry.Reset();
    BatchToKeys.Reset();
}

int32 FTheatreGeomMeshMemoStore::Num() const
{
    FScopeLock Lock(&CriticalSection);
    return KeyToEntry.Num();
}

uint64 FTheatreGeomMeshMemoStore::ComputeMemoKey(const FTheatreGeomMeshMemoKeyInputs& Inputs)
{
    using namespace TheatreGeomMeshMemoStoreImpl;

    // Assemble a single canonical string, then hash it. We build the string explicitly (rather than
    // hashing field-by-field) so the field boundaries are unambiguous and the encoding is trivial to
    // reason about in tests.
    TStringBuilder<512> Builder;

    Builder << TEXT("PRIM=") << Inputs.PrimPath << FieldSep;
    Builder << TEXT("ROOT=") << Inputs.StageRootLayerIdentifier << FieldSep;
    Builder << TEXT("BATCH=") << Inputs.BatchId;

    const FString Canonical = Builder.ToString();

    // SHA-1 over the UTF-8 bytes, folded to 64 bits. Collisions are not a concern: the key space is
    // (prim path x stage x monotonic batch id) and the memo is session-scoped and self-healing on the
    // next real parse.
    FTCHARToUTF8 Utf8(*Canonical);
    FSHAHash Hash;
    FSHA1::HashBuffer(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length(), Hash.Hash);

    uint64 Key = 0;
    for (int32 ByteIndex = 0; ByteIndex < 8; ++ByteIndex)
    {
        Key = (Key << 8) | static_cast<uint64>(Hash.Hash[ByteIndex]);
    }
    return Key;
}

uint64 FTheatreGeomMeshMemoStore::AllocateBatchId()
{
    // Increment() returns the post-increment value, so the first id is 1 and 0 is never handed out.
    // int64 -> uint64: monotonic and non-negative for any realistic session length.
    return static_cast<uint64>(TheatreGeomMeshMemoStoreImpl::GBatchIdCounter.Increment());
}

uint64 FTheatreGeomMeshMemoStore::GetCurrentBatchId()
{
    return TheatreGeomMeshMemoStoreImpl::GCurrentBatchId;
}

void FTheatreGeomMeshMemoStore::SetCurrentBatchId(uint64 BatchId)
{
    TheatreGeomMeshMemoStoreImpl::GCurrentBatchId = BatchId;
}

void FTheatreGeomMeshMemoStore::IncrementParseCounter()
{
    TheatreGeomMeshMemoStoreImpl::GParseCounter.Increment();
}

int32 FTheatreGeomMeshMemoStore::GetParseCounter()
{
    return TheatreGeomMeshMemoStoreImpl::GParseCounter.GetValue();
}

void FTheatreGeomMeshMemoStore::ResetParseCounter()
{
    TheatreGeomMeshMemoStoreImpl::GParseCounter.Reset();
}

// --- FTheatreMeshDispatchBatchScope -------------------------------------------------------------

FTheatreMeshDispatchBatchScope::FTheatreMeshDispatchBatchScope()
{
    // SAVE the previous (possibly non-zero, under re-entrancy) batch, then open a fresh one.
    PreviousBatchId = FTheatreGeomMeshMemoStore::GetCurrentBatchId();
    BatchId = FTheatreGeomMeshMemoStore::AllocateBatchId();
    FTheatreGeomMeshMemoStore::SetCurrentBatchId(BatchId);
}

FTheatreMeshDispatchBatchScope::~FTheatreMeshDispatchBatchScope()
{
    // Reclaim this batch's now-dead entries, then RESTORE the previous batch (do NOT clear to zero —
    // an outer, re-entered dispatch is still live and owns PreviousBatchId).
    FTheatreGeomMeshMemoStore::Get().PurgeBatch(BatchId);
    FTheatreGeomMeshMemoStore::SetCurrentBatchId(PreviousBatchId);
}
