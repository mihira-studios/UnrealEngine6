// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"

#define UE_API THEATREMESHTRANSLATOR_API

/**
 * pxr-free inputs to the mesh-translator memo key.
 *
 * BATCH-SCOPED PIVOT: the memo no longer keys on any content-derived stamp. Within one synchronous
 * drop (add / duplicate / delete dispatched through a single Theatre command) the source geometry of
 * a given mesh prim is INVARIANT — the ~5 payload-fan-out notices re-parse the identical mesh. So the
 * key is simply "which prim, on which stage, in which batch": (PrimPath, StageRootLayerIdentifier,
 * BatchId). This is correct BY CONSTRUCTION — there is no content-invalidation surface because a memo
 * entry never outlives the batch that produced it (see FTheatreMeshDispatchBatchScope + PurgeBatch).
 *
 * A change to the source geometry lands in a DIFFERENT batch (a new dispatch => a new monotonic
 * BatchId) => a different key => a real re-parse. There is no path by which a stale entry from a prior
 * batch is served, because prior-batch entries are purged when their batch scope tears down.
 *
 * The struct is retained (over a bare 3-arg ComputeMemoKey) so the pure key derivation stays
 * unit-testable and so a future off-notice pre-warm path (design 08 §8) can build the same key
 * without constructing a translator.
 */
struct FTheatreGeomMeshMemoKeyInputs
{
    /** Composed prim path (identity of the mesh prim on this stage). */
    FString PrimPath;

    /** Stage root layer identifier — disambiguates identical prim paths across different stages. */
    FString StageRootLayerIdentifier;

    /**
     * The active dispatch batch id (see FTheatreMeshDispatchBatchScope). Monotonic, never 0 for an
     * engaged memo, never reused within a session. This is what confines a memo entry to the single
     * synchronous drop over which the geometry is invariant.
     */
    uint64 BatchId = 0;
};

/**
 * One memoized entry: the verbatim engine PrefixedAssetHash plus the identity of the exact object
 * that was recorded under it. The recorded-object id is the BLOCKER-2 defensive belt: on a HIT the
 * translator re-resolves GetCachedAsset(hash) and confirms it is still the SAME object (a re-entrant
 * GC/eviction mid-batch could otherwise swap or drop it). Kept as a plain uint32 so the Public header
 * stays Core-only (no CoreUObject/Engine leakage — see the module Build.cs note).
 */
struct FTheatreGeomMeshMemoEntry
{
    FString PrefixedAssetHash;

    /** UObject::GetUniqueID() of the UStaticMesh recorded under this key (0 = unset). */
    uint32 RecordedObjectId = 0;
};

/**
 * Session-scoped, in-memory, per-mesh-prim memo mapping a cheap pre-parse identity
 * (see FTheatreGeomMeshMemoKeyInputs) to the verbatim PrefixedAssetHash the engine already computed
 * for that mesh, together with the batch bookkeeping that bounds the memo's lifetime.
 *
 * Lifetime: a process-wide singleton, NOT the per-notice FUsdSchemaTranslationContext (which is
 * recreated on every drain). That is the whole point — it collapses the ~5 fan-out notices within a
 * single drop. Under the batch pivot the ONLY hits that ever occur are same-batch, so a completed
 * batch's entries are dead weight and are PURGED at batch-scope teardown (PurgeBatch) — the store
 * does NOT grow unbounded across a session. It is never persisted across editor sessions.
 *
 * Thread-safety: translator tasks can run on the async thread pool, so all map access is guarded by a
 * critical section. The current-batch id is thread-local (each thread has its own active batch);
 * translation reads it on the game thread where CreateAssets runs.
 */
class FTheatreGeomMeshMemoStore
{
public:
    UE_API static FTheatreGeomMeshMemoStore& Get();

    /** Returns true and fills the entry (hash + recorded-object id) if MemoKey has a recorded value. */
    UE_API bool TryGet(uint64 MemoKey, FTheatreGeomMeshMemoEntry& OutEntry) const;

    /**
     * Records (or overwrites) MemoKey -> {hash, recorded-object id}, tagging the entry with BatchId so
     * PurgeBatch can reclaim it when the batch ends. An empty hash is never recorded.
     */
    UE_API void Record(uint64 MemoKey, const FString& PrefixedAssetHash, uint32 RecordedObjectId, uint64 BatchId);

    /** Removes every entry recorded under BatchId. Called at batch-scope teardown (the outermost, and
     *  only, scope of a given id — ids are never reused). Bounds the store's lifetime. */
    UE_API void PurgeBatch(uint64 BatchId);

    /** Clears the whole memo. Used by tests and, in principle, on stage teardown. */
    UE_API void Reset();

    UE_API int32 Num() const;

    /**
     * Pure function: hashes the pxr-free inputs into a stable 64-bit memo key.
     *
     * Deterministic and side-effect-free. Any change to PrimPath, StageRootLayerIdentifier or BatchId
     * yields a different key.
     */
    UE_API static uint64 ComputeMemoKey(const FTheatreGeomMeshMemoKeyInputs& Inputs);

    // --- Batch-scope machinery (session/thread state; mirrors the parse-counter statics) ----
    // A "batch" is one synchronous Theatre dispatch (add/duplicate/delete via ExecPythonCommandEx, or
    // an agent-bridge /exec). AllocateBatchId hands out a fresh monotonic id; the current thread's
    // active batch is set/read via the thread-local accessors below. FTheatreMeshDispatchBatchScope is
    // the RAII wrapper the two dispatch sites use.

    /** Monotonic across the whole session. Never returns 0. Never reused. */
    UE_API static uint64 AllocateBatchId();

    /** This thread's active batch id (0 = no active batch => memo disengages). */
    UE_API static uint64 GetCurrentBatchId();
    UE_API static void SetCurrentBatchId(uint64 BatchId);

    // --- Test / diagnostics instrumentation -------------------------------------------------
    // Incremented every time the translator falls through to a real parse (Super::CreateAssets on a
    // mesh prim). Lets the automation tests assert "5 fan-out notices -> 1 parse" deterministically.
    UE_API static void IncrementParseCounter();
    UE_API static int32 GetParseCounter();
    UE_API static void ResetParseCounter();

private:
    mutable FCriticalSection CriticalSection;
    TMap<uint64, FTheatreGeomMeshMemoEntry> KeyToEntry;

    // BatchId -> the memo keys recorded under it, so PurgeBatch is O(entries-in-batch), not O(store).
    TMap<uint64, TArray<uint64>> BatchToKeys;
};

/**
 * RAII scope that marks a synchronous Theatre dispatch as one memo batch. Constructed around the
 * single dispatch funnel (UTheatreStatics::ExecPythonCommandEx) and the agent-bridge /exec dispatch;
 * both sites share this one helper.
 *
 * SAVE/RESTORE, not clear-to-zero: a SlowTask-pumped Slate tick can re-enter mid-load with a nested
 * dispatch, so on teardown we restore the PREVIOUS thread-local batch id rather than zeroing it. Each
 * scope owns a fresh, never-reused monotonic id and purges exactly that id on teardown, so nested
 * scopes are correct: the inner scope reclaims only its own entries and hands the outer batch back.
 */
class FTheatreMeshDispatchBatchScope
{
public:
    UE_API FTheatreMeshDispatchBatchScope();
    UE_API ~FTheatreMeshDispatchBatchScope();

    FTheatreMeshDispatchBatchScope(const FTheatreMeshDispatchBatchScope&) = delete;
    FTheatreMeshDispatchBatchScope& operator=(const FTheatreMeshDispatchBatchScope&) = delete;

    uint64 GetBatchId() const { return BatchId; }

private:
    uint64 BatchId = 0;
    uint64 PreviousBatchId = 0;
};

#undef UE_API
