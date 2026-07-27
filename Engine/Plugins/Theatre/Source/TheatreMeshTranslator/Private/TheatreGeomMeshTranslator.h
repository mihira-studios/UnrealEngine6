// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "USDGeomMeshTranslator.h"

#if USE_USD_SDK

class UStaticMesh;

/**
 * Theatre override of the engine Mesh translator that skips the wasted geometry re-parse when a
 * heavy asset is re-parsed multiple times within one synchronous drop.
 *
 * Root cause (settled): dropping a heavy asset re-parses its geometry (~15s x ~5 fan-out notices)
 * purely to recompute a content hash the asset cache already holds (newBuild==0, UStaticMesh
 * reused), then throws the parse away.
 *
 * BATCH-SCOPED PIVOT: within one synchronous drop the geometry is INVARIANT, so the translator
 * memoizes the already-known PrefixedAssetHash under a key of (PrimPath, StageRootLayerIdentifier,
 * BatchId) — where BatchId is the current thread's active dispatch batch (see
 * FTheatreMeshDispatchBatchScope). On a hit it resolves the cached mesh and reproduces the task
 * chain's linking side effects WITHOUT constructing the build task chain. The memo entry is purged
 * when the batch ends, so there is no cross-drop staleness surface and no content-invalidation to get
 * wrong: a geometry change lands in a later batch => a new BatchId => a new key => a real re-parse.
 *
 * Global blast radius: registering a "Mesh" translator replaces mesh translation editor-wide. The
 * safety invariant is therefore absolute — outside a Theatre dispatch batch (BatchId == 0) the memo
 * disengages and we fall through to the real, correct parse (Super::CreateAssets), so a non-Theatre
 * stage is byte-identical to today.
 *
 * See TheatreGeomMeshMemoStore.h for the memo and the memo-key contract.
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
     * parse is never memoized — memoizing it would poison the batch and make the real parse a HIT on
     * an empty mesh. Exposed for the zero-geo-guard unit test.
     */
    static bool HasRenderableGeometry(const UStaticMesh* Mesh);

private:
    // Attempts the memo hit. Returns true iff we are inside an active batch, the eligibility gates
    // hold, and we resolved (and identity-verified) a cached mesh and reproduced linking — the caller
    // must then NOT call Super. Returns false when there is no active batch or on any ineligibility /
    // miss (the caller falls through to a real parse), and sets OutMemoKey/bOutMemoKeyValid /
    // OutBatchId so the caller can record the hash after the real parse.
    bool TryCreateAssetsFromMemo(uint64& OutMemoKey, bool& bOutMemoKeyValid, uint64& OutBatchId);
};

#endif	  // #if USE_USD_SDK
