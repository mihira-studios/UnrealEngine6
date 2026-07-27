// Copyright Epic Games, Inc. All Rights Reserved.

// Live-stage functional tests for FTheatreGeomMeshTranslator (BATCH-SCOPED memo).
//
// These complement the pure ComputeMemoKey/store unit tests (TheatreGeomMeshMemoStoreTests.cpp).
// Here we build a REAL composed UsdStage + FUsdSchemaTranslationContext + asset/info/link caches
// programmatically (headless, no editor drag-drop) and drive the actual CreateAssets() path, so the
// behaviors that only emerge from the live translator are proven by execution rather than by
// reasoning about the store in isolation.
//
// FIDELITY MODEL — how a real drop's ~5 fan-out notices are reproduced:
//   AUsdStageActor keeps AssetCache / UsdInfoCache / PrimLinkCache / BBoxCache as PERSISTENT members
//   and builds a FRESH FUsdSchemaTranslationContext per notice pointing at them. On a resync each
//   notice re-parses (the O2 root cause the memo exists to kill) — the engine does NOT dedup the parse
//   across notices. To model that honestly, each notice here gets a FRESH InfoCache + PrimLinkCache +
//   context, while the AssetCache and the process-wide memo store are the only state that persists
//   across notices. With fresh info/link caches, the stock translator would re-enqueue a parse on
//   EVERY notice; therefore ANY collapse observed is attributable solely to the memo.
//
//   The BATCH is modelled by wrapping the per-drop notice loop in a real FTheatreMeshDispatchBatchScope
//   (exactly what UTheatreStatics::ExecPythonCommandEx and the agent bridge construct around a
//   dispatch). The translator reads the scope's thread-local BatchId on the game thread.
//
// Behaviors verified:
//   1. WITHIN-DROP COLLAPSE      — N notices in ONE batch for one mesh prim => exactly 1 parse; the
//                                  batch's entry is purged when the scope tears down.
//   2. BATCH-MISS                — notices under DIFFERENT batch ids (and outside any scope) each
//                                  re-parse => no cross-batch stale hit.
//   3. ZERO-GEO-GUARD            — an incomplete/zero-geometry parse is NOT memoized => the real parse
//                                  runs (store never records the empty result).
//   4. FULL-GEOMETRY-RENDER      — the memo-HIT mesh's vertex/triangle count == a stock (unmemoized)
//                                  parse's count (>0). Guards the early-empty false-pass.
//   5. NON-THEATRE BYTE-IDENTICAL — outside any batch, the Theatre translator output == stock output.

#include "TheatreGeomMeshTranslator.h"

#if USE_USD_SDK && WITH_DEV_AUTOMATION_TESTS

#include "TheatreGeomMeshMemoStore.h"

#include "USDGeomMeshTranslator.h"

#include "Objects/USDInfoCache.h"
#include "Objects/USDPrimLinkCache.h"
#include "Objects/USDSchemaTranslator.h"
#include "UnrealUSDWrapper.h"
#include "USDAssetCache3.h"
#include "USDInfoCacheObject.h"
#include "USDPrimLinkCacheObject.h"

#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdGeomBBoxCache.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"
#include "UsdWrappers/UsdTyped.h"

#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"

namespace TheatreGeomMeshTranslatorFunctionalTestsImpl
{
    // A single-quad mesh — enough geometry that the built UStaticMesh has real vertices/triangles.
    const TCHAR* QuadGeometryBody =
        TEXT("def Xform \"root\"\n")
        TEXT("{\n")
        TEXT("    def Mesh \"mesh\"\n")
        TEXT("    {\n")
        TEXT("        float3[] extent = [(0, 0, 0), (100, 100, 0)]\n")
        TEXT("        int[] faceVertexCounts = [4]\n")
        TEXT("        int[] faceVertexIndices = [0, 1, 2, 3]\n")
        TEXT("        point3f[] points = [(0, 0, 0), (100, 0, 0), (100, 100, 0), (0, 100, 0)]\n")
        TEXT("        uniform token subdivisionScheme = \"none\"\n")
        TEXT("    }\n")
        TEXT("}\n");

    // An eligible Mesh prim with NO geometry — a zero-geometry parse. Passes the translator's
    // eligibility gates (IsMeshPrim, non-instance, default draw mode, non-collision, non-skinnable)
    // but yields no renderable geometry, so the record guard must refuse to memoize it.
    const TCHAR* EmptyGeometryBody =
        TEXT("def Xform \"root\"\n")
        TEXT("{\n")
        TEXT("    def Mesh \"mesh\"\n")
        TEXT("    {\n")
        TEXT("        uniform token subdivisionScheme = \"none\"\n")
        TEXT("    }\n")
        TEXT("}\n");

    const TCHAR* MeshPrimPath = TEXT("/root/mesh");

    FString UniqueUsdaPath(const TCHAR* Tag)
    {
        const FString Dir = FPaths::ConvertRelativePathToFull(
            FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("TheatreMeshXlatTests"))
        );
        IFileManager::Get().MakeDirectory(*Dir, /*Tree*/ true);
        return FPaths::Combine(Dir, FString::Printf(TEXT("%s_%s.usda"), Tag, *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    }

    bool WriteFixture(const FString& Path, const TCHAR* GeometryBody)
    {
        FString Content = TEXT("#usda 1.0\n(\n");
        Content += TEXT("    defaultPrim = \"root\"\n    metersPerUnit = 0.01\n    upAxis = \"Z\"\n)\n\n");
        Content += GeometryBody;
        return FFileHelper::SaveStringToFile(Content, *Path);
    }

    // Persistent per-stage state: exactly the pieces AUsdStageActor keeps alive across notices. The
    // AssetCache is the one the memo relies on to resolve an already-built mesh on a HIT.
    struct FHarness
    {
        UWorld* World = nullptr;
        TStrongObjectPtr<UUsdAssetCache3> AssetCache;
        UE::FUsdStage Stage;

        void Teardown()
        {
            if ((bool)Stage)
            {
                UnrealUSDWrapper::EraseStageFromCache(Stage);
                Stage = UE::FUsdStage();
            }
            AssetCache.Reset();
            if (World)
            {
                World->DestroyWorld(false);
                World = nullptr;
            }
        }
    };

    bool BuildHarness(const FString& UsdaPath, FHarness& Out, FAutomationTestBase& Test)
    {
        Out.World = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/ false);
        if (!Out.World)
        {
            Test.AddError(TEXT("Failed to create test UWorld"));
            return false;
        }

        // bUseStageCache=false + bForceReloadLayersFromDisk=true: each test gets a pristine stage,
        // immune to layer-registry contamination from a sibling test that dirtied the same path.
        Out.Stage = UnrealUSDWrapper::OpenStage(*UsdaPath, EUsdInitialLoadSet::LoadAll, /*bUseStageCache*/ false, /*bForceReloadLayersFromDisk*/ true);
        if (!Out.Stage)
        {
            Test.AddError(FString::Printf(TEXT("Failed to open stage: %s"), *UsdaPath));
            return false;
        }

        Out.AssetCache.Reset(NewObject<UUsdAssetCache3>());
        // Keep generated assets in the transient package (headless — no content browser).
        Out.AssetCache->AssetDirectory.Path = GetTransientPackage()->GetPathName();
        return true;
    }

    // One notice: a FRESH info/link cache + context against the persistent AssetCache, exactly as the
    // stage actor builds a fresh context per notice. bTheatre selects the override vs the stock base.
    // Returns the UStaticMesh linked to the mesh prim (owned by the persistent AssetCache).
    UStaticMesh* RunOnce(FHarness& H, bool bTheatre)
    {
        const float Time = 0.0f;
        const EUsdPurpose Purposes = EUsdPurpose::Proxy | EUsdPurpose::Render | EUsdPurpose::Guide;

        TStrongObjectPtr<UUsdInfoCache> InfoCacheObj(NewObject<UUsdInfoCache>(GetTransientPackage(), NAME_None, RF_Transient));
        TStrongObjectPtr<UUsdPrimLinkCache> LinkCacheObj(NewObject<UUsdPrimLinkCache>(GetTransientPackage(), NAME_None, RF_Transient));
        TSharedPtr<UE::FUsdGeomBBoxCache> BBoxCache = MakeShared<UE::FUsdGeomBBoxCache>(Time, Purposes, /*bUseExtentsHint*/ true, /*bIgnoreVisibility*/ false);

        TSharedRef<FUsdSchemaTranslationContext> Ctx = MakeShared<FUsdSchemaTranslationContext>(H.Stage, *H.AssetCache);
        Ctx->Level = H.World->GetCurrentLevel();
        Ctx->ObjectFlags = RF_Transient;
        Ctx->Time = Time;
        Ctx->PurposesToLoad = Purposes;
        Ctx->NaniteTriangleThreshold = 1000000;   // well above a 2-tri quad => Nanite off
        Ctx->UsdInfoCache = &InfoCacheObj->GetInner();
        Ctx->PrimLinkCache = &LinkCacheObj->GetInner();
        Ctx->BBoxCache = BBoxCache;

        Ctx->UsdInfoCache->RebuildCacheForSubtrees({UE::FSdfPath::AbsoluteRootPath()}, *Ctx);

        UE::FUsdPrim Prim = H.Stage.GetPrimAtPath(UE::FSdfPath(MeshPrimPath));
        if (bTheatre)
        {
            FTheatreGeomMeshTranslator Translator(Ctx, UE::FUsdTyped(Prim));
            Translator.CreateAssets();
        }
        else
        {
            FUsdGeomMeshTranslator Translator(Ctx, UE::FUsdTyped(Prim));
            Translator.CreateAssets();
        }
        Ctx->CompleteTasks();

        return Ctx->PrimLinkCache->GetSingleAssetForPrim<UStaticMesh>(UE::FSdfPath(MeshPrimPath));
    }

    // LOD0 vertex/triangle counts of a built mesh, (0,0) if it has none.
    void GeometryCounts(const UStaticMesh* Mesh, uint32& OutVerts, uint32& OutTris)
    {
        OutVerts = 0;
        OutTris = 0;
        if (Mesh && Mesh->GetRenderData() && Mesh->GetRenderData()->LODResources.Num() > 0)
        {
            const FStaticMeshLODResources& LOD0 = Mesh->GetRenderData()->LODResources[0];
            OutVerts = LOD0.GetNumVertices();
            OutTris = LOD0.GetNumTriangles();
        }
    }
}

// --- 1. WITHIN-DROP COLLAPSE ----------------------------------------------------------------
// The headline perf claim: the ~5 payload-fan-out notices a single drop generates for one mesh prim
// must collapse to a single real geometry parse. First notice MISS -> parse + record; the rest HIT the
// memo and reuse the cached mesh. When the batch scope tears down its entry is purged (bounded store).

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FTheatreMeshXlatWithinDropCollapseTest,
    "Theatre.MeshTranslator.Functional.WithinDropCollapse",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshXlatWithinDropCollapseTest::RunTest(const FString&)
{
    using namespace TheatreGeomMeshTranslatorFunctionalTestsImpl;

    FTheatreGeomMeshMemoStore::Get().Reset();
    FTheatreGeomMeshMemoStore::ResetParseCounter();

    const FString Path = UniqueUsdaPath(TEXT("collapse"));
    if (!TestTrue(TEXT("Write fixture"), WriteFixture(Path, QuadGeometryBody)))
    {
        return false;
    }

    FHarness H;
    if (!BuildHarness(Path, H, *this))
    {
        H.Teardown();
        return false;
    }

    constexpr int32 NumNotices = 5;
    UStaticMesh* FirstMesh = nullptr;
    {
        // One synchronous drop = one batch scope. All notices share the same BatchId.
        FTheatreMeshDispatchBatchScope Batch;
        for (int32 Notice = 0; Notice < NumNotices; ++Notice)
        {
            UStaticMesh* Mesh = RunOnce(H, /*bTheatre*/ true);
            if (Notice == 0)
            {
                FirstMesh = Mesh;
            }
            else
            {
                // Every subsequent notice must resolve to the SAME shared mesh (a memo hit, not a rebuild).
                TestEqual(FString::Printf(TEXT("Notice %d reuses the same UStaticMesh"), Notice), Mesh, FirstMesh);
            }
        }

        TestNotNull(TEXT("First notice built a UStaticMesh (real parse happened)"), FirstMesh);
        TestEqual(TEXT("Memo store holds exactly one entry during the batch"), FTheatreGeomMeshMemoStore::Get().Num(), 1);
    }

    const int32 ParseCount = FTheatreGeomMeshMemoStore::GetParseCounter();
    AddInfo(FString::Printf(TEXT("Parse counter after %d notices = %d (expected 1)"), NumNotices, ParseCount));
    TestEqual(TEXT("Exactly one parse across all notices (collapse)"), ParseCount, 1);
    TestEqual(TEXT("Batch entry purged on scope teardown (store bounded)"), FTheatreGeomMeshMemoStore::Get().Num(), 0);

    H.Teardown();
    FTheatreGeomMeshMemoStore::Get().Reset();
    FTheatreGeomMeshMemoStore::ResetParseCounter();
    return true;
}

// --- 2. BATCH-MISS --------------------------------------------------------------------------
// Notices under DIFFERENT batch ids (a fresh scope each) must each re-parse — proving there is no
// cross-batch stale hit — and a notice OUTSIDE any scope (BatchId == 0) also re-parses (memo
// disengaged). Together these prove the batch id is the invalidation boundary.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FTheatreMeshXlatBatchMissTest,
    "Theatre.MeshTranslator.Functional.BatchMiss",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshXlatBatchMissTest::RunTest(const FString&)
{
    using namespace TheatreGeomMeshTranslatorFunctionalTestsImpl;

    FTheatreGeomMeshMemoStore::Get().Reset();
    FTheatreGeomMeshMemoStore::ResetParseCounter();

    const FString Path = UniqueUsdaPath(TEXT("batchmiss"));
    if (!TestTrue(TEXT("Write fixture"), WriteFixture(Path, QuadGeometryBody)))
    {
        return false;
    }

    FHarness H;
    if (!BuildHarness(Path, H, *this))
    {
        H.Teardown();
        return false;
    }

    // Three notices, each in its OWN batch — three distinct BatchIds => three distinct keys => three misses.
    constexpr int32 NumDistinctBatches = 3;
    for (int32 i = 0; i < NumDistinctBatches; ++i)
    {
        FTheatreMeshDispatchBatchScope Batch;
        RunOnce(H, /*bTheatre*/ true);
    }

    // One more notice OUTSIDE any scope: BatchId == 0 => memo disengages entirely => real parse.
    RunOnce(H, /*bTheatre*/ true);

    const int32 ParseCount = FTheatreGeomMeshMemoStore::GetParseCounter();
    AddInfo(FString::Printf(TEXT("Parse counter across 3 distinct batches + 1 no-scope notice = %d (expected 4)"), ParseCount));
    TestEqual(TEXT("Each distinct batch (and the no-scope notice) re-parses — no cross-batch hit"), ParseCount, NumDistinctBatches + 1);
    TestEqual(TEXT("Store empty (every batch purged, no-scope recorded nothing)"), FTheatreGeomMeshMemoStore::Get().Num(), 0);

    H.Teardown();
    FTheatreGeomMeshMemoStore::Get().Reset();
    FTheatreGeomMeshMemoStore::ResetParseCounter();
    return true;
}

// --- 3. ZERO-GEO-GUARD ----------------------------------------------------------------------
// An eligible mesh prim that yields no renderable geometry must NOT be memoized: memoizing an
// early/empty result would poison the batch and turn the real parse into a HIT on an empty mesh.
// Verified two ways: the pure HasRenderableGeometry predicate, and a live empty-mesh drop whose batch
// records nothing.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FTheatreMeshXlatZeroGeoGuardTest,
    "Theatre.MeshTranslator.Functional.ZeroGeoGuard",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshXlatZeroGeoGuardTest::RunTest(const FString&)
{
    using namespace TheatreGeomMeshTranslatorFunctionalTestsImpl;

    // (a) Predicate: null and geometry-less meshes are rejected; a real built mesh is accepted.
    TestFalse(TEXT("Null mesh has no renderable geometry"), FTheatreGeomMeshTranslator::HasRenderableGeometry(nullptr));
    {
        TStrongObjectPtr<UStaticMesh> Empty(NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient));
        TestFalse(TEXT("Fresh UStaticMesh (no render data) has no renderable geometry"),
            FTheatreGeomMeshTranslator::HasRenderableGeometry(Empty.Get()));
    }

    // (b) Live empty-mesh drop: nothing may be recorded, whether the engine returns null or a
    //     zero-geometry mesh for the empty prim.
    FTheatreGeomMeshMemoStore::Get().Reset();
    FTheatreGeomMeshMemoStore::ResetParseCounter();

    const FString Path = UniqueUsdaPath(TEXT("zerogeo"));
    if (!TestTrue(TEXT("Write empty-mesh fixture"), WriteFixture(Path, EmptyGeometryBody)))
    {
        return false;
    }

    FHarness H;
    if (!BuildHarness(Path, H, *this))
    {
        H.Teardown();
        return false;
    }

    {
        FTheatreMeshDispatchBatchScope Batch;
        for (int32 Notice = 0; Notice < 3; ++Notice)
        {
            UStaticMesh* Mesh = RunOnce(H, /*bTheatre*/ true);
            // If a mesh object is produced at all, it must be geometry-less (that is the whole point of
            // the fixture) — so the guard is exercised rather than trivially skipped by a null mesh.
            if (Mesh)
            {
                uint32 V = 0, T = 0;
                GeometryCounts(Mesh, V, T);
                TestEqual(TEXT("Empty fixture yields zero vertices"), V, (uint32)0);
                TestEqual(TEXT("Empty fixture yields zero triangles"), T, (uint32)0);
            }
        }
        // The hard requirement: the zero-geometry parse was never memoized.
        TestEqual(TEXT("Zero-geometry parse is NOT memoized (guard held)"), FTheatreGeomMeshMemoStore::Get().Num(), 0);
    }

    AddInfo(FString::Printf(TEXT("Parse counter over empty-mesh batch = %d"), FTheatreGeomMeshMemoStore::GetParseCounter()));

    H.Teardown();
    FTheatreGeomMeshMemoStore::Get().Reset();
    FTheatreGeomMeshMemoStore::ResetParseCounter();
    return true;
}

// --- 4. FULL-GEOMETRY-RENDER (critical false-pass guard) ------------------------------------
// A parse-count win with broken/empty geometry is a FALSE PASS. Prove the memo-HIT mesh carries the
// SAME full geometry a stock (unmemoized) parse produces: identical, non-zero vertex/triangle counts.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FTheatreMeshXlatFullGeometryRenderTest,
    "Theatre.MeshTranslator.Functional.FullGeometryRender",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshXlatFullGeometryRenderTest::RunTest(const FString&)
{
    using namespace TheatreGeomMeshTranslatorFunctionalTestsImpl;

    FTheatreGeomMeshMemoStore::Get().Reset();
    FTheatreGeomMeshMemoStore::ResetParseCounter();

    const FString TheatrePath = UniqueUsdaPath(TEXT("fullgeo_theatre"));
    const FString StockPath = UniqueUsdaPath(TEXT("fullgeo_stock"));
    if (!TestTrue(TEXT("Write theatre fixture"), WriteFixture(TheatrePath, QuadGeometryBody))
        || !TestTrue(TEXT("Write stock fixture"), WriteFixture(StockPath, QuadGeometryBody)))
    {
        return false;
    }

    FHarness TheatreH;
    FHarness StockH;
    if (!BuildHarness(TheatrePath, TheatreH, *this) || !BuildHarness(StockPath, StockH, *this))
    {
        TheatreH.Teardown();
        StockH.Teardown();
        return false;
    }

    // Theatre: 5 notices in one batch => 1 parse; the mesh returned by the last (HIT) notice is the
    // memoized result. Capture its geometry.
    uint32 HitVerts = 0, HitTris = 0;
    {
        FTheatreMeshDispatchBatchScope Batch;
        UStaticMesh* HitMesh = nullptr;
        for (int32 Notice = 0; Notice < 5; ++Notice)
        {
            HitMesh = RunOnce(TheatreH, /*bTheatre*/ true);
        }
        GeometryCounts(HitMesh, HitVerts, HitTris);
    }
    TestEqual(TEXT("Collapsed to a single parse"), FTheatreGeomMeshMemoStore::GetParseCounter(), 1);

    // Stock: one unmemoized parse, ground truth for the geometry.
    uint32 StockVerts = 0, StockTris = 0;
    {
        UStaticMesh* StockMesh = RunOnce(StockH, /*bTheatre*/ false);
        GeometryCounts(StockMesh, StockVerts, StockTris);
    }

    AddInfo(FString::Printf(TEXT("HIT geometry = %u verts / %u tris ; stock = %u verts / %u tris"),
        HitVerts, HitTris, StockVerts, StockTris));

    TestTrue(TEXT("Stock parse produced non-zero geometry (sanity)"), StockVerts > 0 && StockTris > 0);
    TestEqual(TEXT("HIT mesh vertex count == stock parse vertex count"), HitVerts, StockVerts);
    TestEqual(TEXT("HIT mesh triangle count == stock parse triangle count"), HitTris, StockTris);

    TheatreH.Teardown();
    StockH.Teardown();
    FTheatreGeomMeshMemoStore::Get().Reset();
    FTheatreGeomMeshMemoStore::ResetParseCounter();
    return true;
}

// --- 5. NON-THEATRE BYTE-IDENTICAL ----------------------------------------------------------
// Editor-wide blast radius: OUTSIDE a Theatre dispatch batch (BatchId == 0), the override must be
// byte-identical to stock FUsdGeomMeshTranslator. We build the same mesh prim twice from two
// independent harnesses/caches — once stock, once via the Theatre override with NO batch scope (so it
// falls through to Super) — and assert the engine's own content hash and the render data match, and
// that the Theatre run recorded nothing.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FTheatreMeshXlatNonTheatreByteIdenticalTest,
    "Theatre.MeshTranslator.Functional.NonTheatreByteIdentical",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshXlatNonTheatreByteIdenticalTest::RunTest(const FString&)
{
    using namespace TheatreGeomMeshTranslatorFunctionalTestsImpl;

    FTheatreGeomMeshMemoStore::Get().Reset();
    FTheatreGeomMeshMemoStore::ResetParseCounter();

    const FString StockPath = UniqueUsdaPath(TEXT("stock"));
    const FString TheatrePath = UniqueUsdaPath(TEXT("theatre"));
    if (!TestTrue(TEXT("Write stock fixture"), WriteFixture(StockPath, QuadGeometryBody))
        || !TestTrue(TEXT("Write theatre fixture"), WriteFixture(TheatrePath, QuadGeometryBody)))
    {
        return false;
    }

    FHarness StockH;
    FHarness TheatreH;
    if (!BuildHarness(StockPath, StockH, *this) || !BuildHarness(TheatrePath, TheatreH, *this))
    {
        StockH.Teardown();
        TheatreH.Teardown();
        return false;
    }

    UStaticMesh* StockMesh = RunOnce(StockH, /*bTheatre*/ false);
    const FString StockHash = StockMesh ? StockH.AssetCache->GetHashForAsset(FSoftObjectPath(StockMesh)) : FString();

    // No batch scope here — the Theatre override sees BatchId == 0 and must fall through to Super.
    UStaticMesh* TheatreMesh = RunOnce(TheatreH, /*bTheatre*/ true);
    const FString TheatreHash = TheatreMesh ? TheatreH.AssetCache->GetHashForAsset(FSoftObjectPath(TheatreMesh)) : FString();

    AddInfo(FString::Printf(TEXT("Stock hash   = %s"), *StockHash));
    AddInfo(FString::Printf(TEXT("Theatre hash = %s"), *TheatreHash));

    TestNotNull(TEXT("Stock translator built a mesh"), StockMesh);
    TestNotNull(TEXT("Theatre translator built a mesh"), TheatreMesh);
    TestFalse(TEXT("Stock hash is non-empty"), StockHash.IsEmpty());
    TestEqual(TEXT("Theatre content hash is byte-identical to stock"), TheatreHash, StockHash);

    uint32 StockV = 0, StockT = 0, TheatreV = 0, TheatreT = 0;
    GeometryCounts(StockMesh, StockV, StockT);
    GeometryCounts(TheatreMesh, TheatreV, TheatreT);
    TestEqual(TEXT("Identical vertex count"), TheatreV, StockV);
    TestEqual(TEXT("Identical triangle count"), TheatreT, StockT);

    // The Theatre run had no active batch — it fell through to Super and must not have engaged the memo.
    TestEqual(TEXT("Theatre run recorded nothing (fell through, not a memo hit)"), FTheatreGeomMeshMemoStore::Get().Num(), 0);

    StockH.Teardown();
    TheatreH.Teardown();
    FTheatreGeomMeshMemoStore::Get().Reset();
    FTheatreGeomMeshMemoStore::ResetParseCounter();
    return true;
}

#endif   // USE_USD_SDK && WITH_DEV_AUTOMATION_TESTS
