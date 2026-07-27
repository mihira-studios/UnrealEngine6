// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreGeomMeshTranslator.h"

#if USE_USD_SDK

#include "TheatreGeomMeshMemoStore.h"

#include "Objects/USDInfoCache.h"
#include "Objects/USDPrimLinkCache.h"
#include "Objects/USDSchemaTranslator.h"
#include "UnrealUSDWrapper.h"
#include "USDAssetCache3.h"
#include "USDAssetUserData.h"
#include "USDConversionUtils.h"
#include "USDDrawModeComponent.h"
#include "USDMemory.h"
#include "USDObjectUtils.h"

#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"

#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"
#include "UObject/SoftObjectPath.h"

#include "USDIncludesStart.h"
#include "pxr/usd/usd/prim.h"
#include "USDIncludesEnd.h"

bool FTheatreGeomMeshTranslator::HasRenderableGeometry(const UStaticMesh* Mesh)
{
    if (!Mesh)
    {
        return false;
    }

    const FStaticMeshRenderData* RenderData = Mesh->GetRenderData();
    if (!RenderData || RenderData->LODResources.Num() == 0)
    {
        return false;
    }

    const FStaticMeshLODResources& LOD0 = RenderData->LODResources[0];
    return LOD0.GetNumVertices() > 0 && LOD0.GetNumTriangles() > 0;
}

bool FTheatreGeomMeshTranslator::TryCreateAssetsFromMemo(uint64& OutMemoKey, bool& bOutMemoKeyValid, uint64& OutBatchId)
{
    OutMemoKey = 0;
    bOutMemoKeyValid = false;
    OutBatchId = 0;

    // --- Batch gate -------------------------------------------------------------------------
    // The memo engages ONLY inside a Theatre dispatch batch. Outside any batch (BatchId == 0) — e.g.
    // a non-Theatre stage load, or a parse deferred past the dispatch — we never memoize: the memo
    // disengages entirely and the caller falls through to the stock parse (byte-identical to today).
    const uint64 BatchId = FTheatreGeomMeshMemoStore::GetCurrentBatchId();
    if (BatchId == 0)
    {
        // [THEATRE-DIAG] THROWAWAY — the money log for the fork. If this fires ~5x for ONE bantrc drop,
        // every fan-out re-parse ran with BatchId==0 => memo disengaged => the stack-local dispatch
        // scope did NOT span the parses. Confirms the live failure mode. (Additive; not [THEATRE-SPIKE].)
        UE_LOG(LogTemp, Warning, TEXT("[THEATRE-DIAG] memo DISENGAGED prim=%s reason=BatchId==0 (no active dispatch scope on this thread at parse time)"), *PrimPath.GetString());   // [THEATRE-DIAG]
        return false;
    }

    // --- Side-effect-free eligibility gates -------------------------------------------------
    // We must NOT run any guard with side effects here (notably ShouldSkipInstance, which marks a
    // prototype as translated on the InfoCache). Instanced prims are excluded outright below, so we
    // never need it — and Super::CreateAssets still runs the full guard set on the fall-through path.
    if (!IsMeshPrim())
    {
        return false;
    }

    // Regular, non-instance prim only. GetPrototypePrimPath returns PrimPath for a non-instance prim;
    // anything else means an instance/prototype -> fall through to the real path.
    if (GetPrototypePrimPath() != PrimPath)
    {
        return false;
    }

    if (!Context->UsdAssetCache || !Context->PrimLinkCache)
    {
        return false;
    }

    UE::FUsdPrim Prim = GetPrim();
    if (!Prim)
    {
        return false;
    }

    {
        FScopedUsdAllocs UsdAllocs;
        pxr::UsdPrim UsdPrim{Prim};
        if (!UsdPrim || UsdUtils::GetAppliedDrawMode(UsdPrim) != EUsdDrawMode::Default || UsdUtils::IsCollisionMesh(UsdPrim))
        {
            return false;
        }
    }

    if (ShouldSkipSkinnablePrim())
    {
        return false;
    }

    // --- Memo key ---------------------------------------------------------------------------
    // (PrimPath, StageRootLayerIdentifier, BatchId). No content walk, no stamp — the batch id IS the
    // invalidation boundary. All three inputs are read straight off the context/prim; no parse.
    FTheatreGeomMeshMemoKeyInputs Inputs;
    Inputs.PrimPath = PrimPath.GetString();
    Inputs.StageRootLayerIdentifier = Context->Stage.GetRootLayer().GetIdentifier();
    Inputs.BatchId = BatchId;

    OutMemoKey = FTheatreGeomMeshMemoStore::ComputeMemoKey(Inputs);
    bOutMemoKeyValid = true;
    OutBatchId = BatchId;

    FTheatreGeomMeshMemoEntry Entry;
    if (!FTheatreGeomMeshMemoStore::Get().TryGet(OutMemoKey, Entry))
    {
        // MISS: key is valid, so the caller reparses and records the hash at completion.
        return false;
    }

    // --- HIT: resolve the already-built mesh ------------------------------------------------
    UStaticMesh* CachedMesh = Cast<UStaticMesh>(Context->UsdAssetCache->GetCachedAsset(Entry.PrefixedAssetHash));

    // BLOCKER-2 defensive belt. Under batch scope the eviction race is largely structurally absent
    // (hits are same-batch, same synchronous instant) — but a re-entrant, SlowTask-pumped GC/eviction
    // mid-batch could swap or drop the cache entry for this hash. Verify GetCachedAsset returned the
    // EXACT object we recorded; if it is null or a different object, fall through to a real parse
    // (which re-records under this same key).
    if (!CachedMesh || CachedMesh->GetUniqueID() != Entry.RecordedObjectId)
    {
        return false;
    }

    // Reproduce the task chain's linking side effects via SHARED public engine API. On a hit the mesh
    // is the SAME shared object the MISS that created this memo built, so its UUsdMeshAssetUserData
    // already carries PrimvarToUVIndex, MaterialSlotToPrimPaths and metadata for this exact prim path
    // (the memo key includes primPath + stage). We therefore only need to (re)establish the
    // prim<->asset link and, defensively, re-assert this prim path on the UserData — both idempotent,
    // both public/exported. We deliberately do NOT recompute the material-slot source recording
    // (engine-private and, being AddUnique-idempotent for this same prim path, already present).
    const UE::FSdfPath LinkTargetPath = GetPrototypePrimPath();
    Context->PrimLinkCache->LinkAssetToPrim(LinkTargetPath, CachedMesh);

    if (UUsdMeshAssetUserData* UserData = UsdUnreal::ObjectUtils::GetOrCreateAssetUserData<UUsdMeshAssetUserData>(CachedMesh))
    {
        UserData->PrimPaths.AddUnique(PrimPath.GetString());
    }

    // [THEATRE-DIAG] THROWAWAY — the positive-collapse signal. If this fires, a fan-out re-parse was
    // served from the memo (no Super::CreateAssets, no engine [THEATRE-SPIKE] mesh= parse for it).
    UE_LOG(LogTemp, Warning, TEXT("[THEATRE-DIAG] memo HIT prim=%s batch=%llu -> COLLAPSED (no re-parse)"), *PrimPath.GetString(), (unsigned long long)OutBatchId);   // [THEATRE-DIAG]

    return true;
}

void FTheatreGeomMeshTranslator::CreateAssets()
{
    // [THEATRE-DIAG] THROWAWAY — additive diagnostic for the batch-scope-vs-content-stamp fork. Kept
    // SEPARATE from [THEATRE-SPIKE] (do NOT revert either here). This log firing at all PROVES the
    // Theatre translator won the LIFO registry .Top() and is intercepting this prim's parse (diag #2).
    // BatchId is the per-pass value the memo gates on (diag #1): if it is 0 here, the memo is
    // structurally disengaged because there is no active dispatch scope on THIS thread at parse time.
    UE_LOG(LogTemp, Warning, TEXT("[THEATRE-DIAG] Theatre::CreateAssets ENTER prim=%s BatchId=%llu gameThread=%d"),   // [THEATRE-DIAG]
        *PrimPath.GetString(), (unsigned long long)FTheatreGeomMeshMemoStore::GetCurrentBatchId(), (int)IsInGameThread());   // [THEATRE-DIAG]

    uint64 MemoKey = 0;
    bool bMemoKeyValid = false;
    uint64 BatchId = 0;

    if (TryCreateAssetsFromMemo(MemoKey, bMemoKeyValid, BatchId))
    {
        // HIT: linking reproduced, cached mesh reused, no build task chain constructed.
        return;
    }

    // MISS or ineligible: the real, correct engine path. This ENQUEUES the build task chain; the hash
    // does not exist until that chain completes, so we record at the completion boundary below.
    const int32 NumTasksBefore = Context->TranslatorTasks.Num();
    Super::CreateAssets();
    const bool bEnqueuedBuildChain = Context->TranslatorTasks.Num() > NumTasksBefore;

    if (bEnqueuedBuildChain)
    {
        // A real geometry parse was scheduled. Count it (deterministic test seam).
        FTheatreGeomMeshMemoStore::IncrementParseCounter();

        if (bMemoKeyValid)
        {
            // Append a record continuation onto the engine's own chain so it runs at the CompleteTasks
            // completion boundary, strictly after the mesh is built, linked and cached. A task
            // returning false drops its continuation, so this fires only when the build proceeds
            // (bIsNew==true) — i.e. exactly when a new hash is produced. When the asset cache already
            // held the mesh (bIsNew==false) the chain stops early and we simply do not memoize this
            // prim path yet: safe, just no speed-up on its next notice.
            TSharedPtr<FUsdSchemaTranslatorTaskChain> Chain = Context->TranslatorTasks.Last();
            if (Chain.IsValid())
            {
                TSharedRef<FUsdSchemaTranslationContext> ContextRef = Context;
                const UE::FSdfPath LinkTargetPath = GetPrototypePrimPath();
                const uint64 CapturedKey = MemoKey;
                const uint64 CapturedBatchId = BatchId;

                Chain->Then(
                    ESchemaTranslationLaunchPolicy::Sync,
                    [ContextRef, LinkTargetPath, CapturedKey, CapturedBatchId]() -> bool
                    {
                        if (ContextRef->PrimLinkCache && ContextRef->UsdAssetCache)
                        {
                            if (UStaticMesh* Mesh = ContextRef->PrimLinkCache->GetSingleAssetForPrim<UStaticMesh>(LinkTargetPath))
                            {
                                // ZERO-GEOMETRY RECORD GUARD: never memoize a parse whose built mesh
                                // has no renderable geometry. An early/incomplete parse must not poison
                                // the batch — skip memoizing it; the real parse runs on the next notice
                                // and records the full-geometry result.
                                if (HasRenderableGeometry(Mesh))
                                {
                                    const FString Hash = ContextRef->UsdAssetCache->GetHashForAsset(FSoftObjectPath(Mesh));
                                    if (!Hash.IsEmpty())
                                    {
                                        FTheatreGeomMeshMemoStore::Get().Record(CapturedKey, Hash, Mesh->GetUniqueID(), CapturedBatchId);
                                    }
                                }
                            }
                        }
                        return true;
                    }
                );
            }
        }
    }
}

#endif	  // #if USE_USD_SDK
