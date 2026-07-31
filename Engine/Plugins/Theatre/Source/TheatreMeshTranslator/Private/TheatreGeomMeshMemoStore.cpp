// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreGeomMeshMemoStore.h"

#include "HAL/ThreadSafeCounter.h"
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

void FTheatreGeomMeshMemoStore::Record(uint64 MemoKey, const FTheatreGeomMeshMemoEntry& Entry)
{
	if (Entry.PrefixedAssetHash.IsEmpty())
	{
		// Never record an empty hash — an empty value would masquerade as a valid HIT and then fail to
		// resolve a cached asset. Callers must gate on a non-empty hash before recording.
		return;
	}

	FScopeLock Lock(&CriticalSection);
	KeyToEntry.Add(MemoKey, Entry);
}

void FTheatreGeomMeshMemoStore::Reset()
{
	FScopeLock Lock(&CriticalSection);
	KeyToEntry.Reset();
}

int32 FTheatreGeomMeshMemoStore::Num() const
{
	FScopeLock Lock(&CriticalSection);
	return KeyToEntry.Num();
}

uint64 FTheatreGeomMeshMemoStore::ComputeMemoKey(const FTheatreGeomMeshMemoKeyInputs& Inputs)
{
	using namespace TheatreGeomMeshMemoStoreImpl;

	// Sort the source identities so aux-prim ordering (GetAuxiliaryPrims returns an unordered set) does
	// not perturb the key. Copy-and-sort keeps ComputeMemoKey pure.
	TArray<FString> SortedSources = Inputs.SourceGeomIdentity;
	SortedSources.Sort();

	// Assemble a single canonical string, then hash it. We build it explicitly (rather than hashing
	// field-by-field) so the field boundaries are unambiguous and the encoding is trivial to reason
	// about in tests.
	TStringBuilder<1024> Builder;

	Builder << TEXT("SRC=");
	for (const FString& Source : SortedSources)
	{
		Builder << Source << FieldSep;
	}
	Builder << TEXT("DIGEST=") << Inputs.NonGeoDigest;

	const FString Canonical = Builder.ToString();

	// SHA-1 over the UTF-8 bytes, folded to 64 bits. Collisions are not a concern: the key space is
	// (source-geometry identity x conversion digest) and the memo self-heals on the next real parse.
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
