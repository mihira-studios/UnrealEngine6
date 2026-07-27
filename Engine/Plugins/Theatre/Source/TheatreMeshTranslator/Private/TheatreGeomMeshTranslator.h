// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "USDGeomMeshTranslator.h"

#if USE_USD_SDK

class UStaticMesh;

/**
 * Theatre override of the engine Mesh translator that skips the wasted geometry re-parse when the same
 * baked geometry is parsed again — whether that is the ~5 payload-fan-out notices of one drop, or a
 * later drop of a DIFFERENT prim that references the same unchanged source asset.
 *
 * Root cause (settled): dropping a heavy asset re-parses its geometry (~15s x ~5 fan-out notices)
 * purely to recompute a content hash the asset cache already holds (newBuild==0, UStaticMesh reused),
 * then throws the parse away. The engine already SHARES the built mesh across prims with identical
 * geometry (bShareAssetsForIdenticalPrims); the only waste on a same-source re-drop is LoadMeshDescriptions.
 *
 * B-EPOCH PIVOT: the memo keys on SOURCE-geometry-identity (contributing source layers + their inner
 * asset-local geo paths + a per-source-layer change-epoch) plus the full non-geometry digest — NOT the
 * composed prim path. A same-source prim therefore HITS an earlier prim's entry across drops. The
 * change-epoch (FTheatreGeomSourceEpochTracker, driven by synchronous Sdf content notices) supplies
 * invalidation: an edit/reload of a contributing layer bumps its epoch, shifts the key, and forces a
 * real re-parse. This survives the deferred notice drains that a single drop spreads its re-parses
 * across (the stack-scoped batch attempt could not).
 *
 * CROSS-PRIM side effects: because a hit can occur for a NEW prim path, the hit path reproduces ALL
 * per-prim side effects the engine's bIsNew==false branch performs for that prim (LinkAssetToPrim,
 * PrimPaths, PrimvarToUVIndex, and the material-slot-source recording — REBASED onto the new prim),
 * using only public/shared API + data cached in the memo entry. If it cannot faithfully rebase the
 * material-slot map, it falls through to a real parse rather than serve an incomplete slot map.
 *
 * Global blast radius: registering a "Mesh" translator replaces mesh translation editor-wide. The
 * safety invariant is absolute — on any ineligibility, unresolvable source, or miss we fall through to
 * the real, correct parse (Super::CreateAssets), so a non-Theatre stage is byte-identical to today.
 *
 * See TheatreGeomMeshMemoStore.h for the memo/key contract and TheatreGeomSourceEpochTracker.h for the
 * invalidation epoch.
 */
class FTheatreGeomMeshTranslator : public FUsdGeomMeshTranslator
{
public:
    using Super = FUsdGeomMeshTranslator;
    using FUsdGeomMeshTranslator::FUsdGeomMeshTranslator;

    virtual void CreateAssets() override;

    /**
     * True iff Mesh has renderable geometry (render data present, at least one LOD, and that LOD has
     * both vertices and triangles). The record path uses this so an early/incomplete/zero-geometry
     * parse is never memoized — memoizing it would make a later hit resolve an empty mesh. Exposed for
     * the zero-geo-guard unit test.
     */
    static bool HasRenderableGeometry(const UStaticMesh* Mesh);

private:
    // Attempts the memo hit. Returns true iff the eligibility gates hold, the source resolved to a
    // stable key, that key is recorded, we identity-verified the cached mesh, and we reproduced every
    // per-prim side effect for THIS prim — the caller must then NOT call Super. Returns false on any
    // ineligibility / unresolvable source / miss / non-reproducible side effect (the caller falls
    // through to a real parse), setting OutMemoKey/bOutMemoKeyValid so the caller records after it.
    bool TryCreateAssetsFromMemo(uint64& OutMemoKey, bool& bOutMemoKeyValid);
};

#endif	  // #if USE_USD_SDK
