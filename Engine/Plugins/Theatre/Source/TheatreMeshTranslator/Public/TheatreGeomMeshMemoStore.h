// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"

#define UE_API THEATREMESHTRANSLATOR_API

/**
 * pxr-free inputs to the mesh-translator memo key.
 *
 * B-EPOCH PIVOT: the key is SOURCE-geometry-identity, NOT prim-path. It is invariant under which prim
 * references a given piece of unchanged source geometry, so a FRESH prim (bantrc14) that references the
 * same source as an earlier prim (bantrc12) computes the SAME key and HITS the earlier prim's entry —
 * a cross-drop instant repeat. The key stays session-stable and only shifts when the source geometry
 * (or a conversion input) actually changes; a per-source-layer change epoch supplies that shift.
 *
 * Two components, both assembled by the Private/ translator (pxr lives there; this header is Core-only
 * so the pure key derivation stays unit-testable):
 *
 *   1. SourceGeomIdentity — one string per contributing baked-geometry SOURCE (the mesh's geo layer
 *      plus aux: UsdGeomSubset children, sibling collision, interpreted-LOD child meshes). Each entry
 *      encodes { resolved SOURCE layer identifier, the inner ASSET-LOCAL geo prim/spec path, and that
 *      layer's current change-epoch }. The array is order-independent (aux prims arrive unordered), so
 *      ComputeMemoKey sorts it before hashing. NO composed prim path appears here — that is the crux.
 *
 *   2. NonGeoDigest — the entire non-geometry surface that affects the produced mesh: the full
 *      FUsdMeshConversionOptions block, the cheap Nanite inputs, USD.MeshNormalRepairThreshold,
 *      USD.SkipMeshTangentComputation, the collision settings, AND UsdUtils::GetAssetHashPrefix (which
 *      encodes bShareAssetsForIdenticalPrims — and, when sharing is OFF, the prim path + stage, so the
 *      key correctly stops colliding cross-prim exactly when the engine would not share the asset).
 *      Omitting any input here risks a wrong-mesh-VARIANT silent hit; omitting an aux source above
 *      risks a stale hit after a subset/collision/LOD edit.
 */
struct FTheatreGeomMeshMemoKeyInputs
{
	/** One entry per contributing source: "<layerId>\x1f<assetLocalPath>\x1f<epoch>". Order-independent. */
	TArray<FString> SourceGeomIdentity;

	/** The full non-geometry digest (options + nanite inputs + cvars + collision + asset-hash prefix). */
	FString NonGeoDigest;
};

/**
 * One memoized entry: the verbatim engine PrefixedAssetHash, the identity of the exact object recorded
 * under it, and the cached data needed to replay the PER-PRIM side effects on a CROSS-PRIM hit.
 *
 * Because the key is source-based (not prim-based), a hit can occur for a DIFFERENT prim path than the
 * one that recorded the entry. The shared UStaticMesh's UUsdMeshAssetUserData must then be updated for
 * the NEW prim exactly as the engine's bIsNew==false branch would (LinkAssetToPrim, PrimPaths,
 * PrimvarToUVIndex, and the material-slot-source recording) — otherwise material-override resolution
 * for the new prim silently reads a slot map that is missing it. RecordSourcePrimsForMaterialSlots is
 * engine-private and its input is a parse product, so we cache the derived slot->source-prim mapping
 * here (read back at record time from the freshly built mesh's public UserData) and REBASE it onto the
 * new prim's subtree on a hit — reproducing the recording WITHOUT re-parsing.
 *
 * Kept Core-only (plain strings / uint32 / TMap) so the Public header carries no CoreUObject/Engine/pxr
 * leakage — see the module Build.cs note.
 */
struct FTheatreGeomMeshMemoEntry
{
	FString PrefixedAssetHash;

	/** UObject::GetUniqueID() of the UStaticMesh recorded under this key (0 = unset). */
	uint32 RecordedObjectId = 0;

	/**
	 * The composed prim path that recorded this entry. Every cached slot source path below is this
	 * path or a descendant of it; the hit path rebases them from this prefix onto the hitting prim.
	 */
	FString RecordedPrimPath;

	/** Prim-independent primvar->UV-index map (identical for every prim sharing the mesh); replay verbatim. */
	TMap<FString, int32> PrimvarToUVIndex;

	/**
	 * Per material-slot-index, the recording prim's source geometry prim paths (subsets / the mesh
	 * itself). Mirrors UUsdMeshAssetUserData::MaterialSlotToPrimPaths but holds ONLY the recording
	 * prim's contribution, so the hit path can rebase it onto a different prim.
	 */
	TMap<int32, TArray<FString>> SlotToSourcePrimPaths;
};

/**
 * Session-scoped, in-memory memo mapping a source-geometry identity (see FTheatreGeomMeshMemoKeyInputs)
 * to the verbatim PrefixedAssetHash the engine already computed for that geometry, plus the per-prim
 * replay data.
 *
 * Lifetime: a process-wide singleton, NOT the per-notice FUsdSchemaTranslationContext (which is
 * recreated on every drain). That is the whole point — it survives the deferred notice drains that a
 * single drop spreads its ~5 re-parses across (the stack-scoped batch attempt could not), and it
 * persists across drops so a later same-source prim hits instantly. Growth is bounded in practice by
 * the number of distinct (source-geometry x conversion-options) combinations dropped in a session
 * (one small entry each); it is never persisted across editor sessions and is cleared on Reset().
 *
 * Thread-safety: translator tasks can run on the async thread pool, so all map access is guarded by a
 * critical section.
 */
class FTheatreGeomMeshMemoStore
{
public:
	UE_API static FTheatreGeomMeshMemoStore& Get();

	/** Returns true and fills the entry if MemoKey has a recorded value. */
	UE_API bool TryGet(uint64 MemoKey, FTheatreGeomMeshMemoEntry& OutEntry) const;

	/** Records (or overwrites) MemoKey -> Entry. An entry with an empty hash is never recorded. */
	UE_API void Record(uint64 MemoKey, const FTheatreGeomMeshMemoEntry& Entry);

	/** Clears the whole memo. Used by tests and, in principle, on stage teardown. */
	UE_API void Reset();

	UE_API int32 Num() const;

	/**
	 * Pure function: hashes the pxr-free inputs into a stable 64-bit memo key.
	 *
	 * Deterministic and side-effect-free. SourceGeomIdentity is sorted first so aux-prim ordering does
	 * not affect the key. Any change to a source identity string (layer, asset-local path, or epoch) or
	 * to NonGeoDigest yields a different key.
	 */
	UE_API static uint64 ComputeMemoKey(const FTheatreGeomMeshMemoKeyInputs& Inputs);

	// --- Test / diagnostics instrumentation -------------------------------------------------
	// Incremented every time the translator falls through to a real parse (Super::CreateAssets enqueues
	// a build chain). Lets the automation tests assert "5 fan-out notices -> 1 parse" deterministically.
	UE_API static void IncrementParseCounter();
	UE_API static int32 GetParseCounter();
	UE_API static void ResetParseCounter();

private:
	mutable FCriticalSection CriticalSection;
	TMap<uint64, FTheatreGeomMeshMemoEntry> KeyToEntry;
};

#undef UE_API
