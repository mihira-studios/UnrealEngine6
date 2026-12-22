// Copyright Epic Games, Inc. All Rights Reserved.

// Live-stage functional tests for FTheatreGeomMeshTranslator (B-EPOCH source-keyed memo).
//
// These complement the pure ComputeMemoKey/store/epoch unit tests (TheatreGeomMeshMemoStoreTests.cpp).
// Here we build a REAL composed UsdStage + FUsdSchemaTranslationContext + asset/info/link caches
// programmatically (headless, no editor drag-drop) and drive the actual CreateAssets() path, so the
// behaviors that only emerge from the live translator are proven by execution rather than by reasoning
// about the store in isolation.
//
// NOTE (per the brief): headless tests can FALSE-PASS the real drag-drop perf claim — the SOLE gate is
// the live re-measure reading the [THEATRE-SPIKE]/[THEATRE-DIAG] logs. These tests prove CORRECTNESS
// and the parse-collapse mechanics deterministically; they do not measure wall-clock on a real asset.
//
// FIDELITY MODEL — how a real drop's ~5 fan-out notices are reproduced:
//   AUsdStageActor keeps AssetCache / UsdInfoCache / PrimLinkCache / BBoxCache as PERSISTENT members
//   and builds a FRESH FUsdSchemaTranslationContext per notice. Each notice here gets a FRESH InfoCache
//   + PrimLinkCache + context, while the AssetCache and the process-wide memo store are the only state
//   that persists across notices — so with fresh info/link caches the stock translator would re-enqueue
//   a parse on EVERY notice, and ANY collapse observed is attributable solely to the memo.
//
//   There is NO batch scope any more: the source-geometry key is what collapses the fan-out (the source
//   is invariant across the notices) and what makes a later same-source prim hit across drops.
//
// Behaviors verified:
//   1. WITHIN-DROP COLLAPSE      — N notices for one mesh prim => exactly 1 parse.
//   2. CROSS-PRIM INSTANT REPEAT — a DIFFERENT prim path that references the same source => HIT, 0 extra
//                                  parses, AND the shared mesh's MaterialSlotToPrimPaths contains BOTH prims.
//   3. EPOCH INVALIDATION        — bumping a contributing source layer's epoch => miss => re-parse.
//   4. ZERO-GEO-GUARD            — an incomplete/zero-geometry parse is NOT memoized.
//   5. FULL-GEOMETRY-RENDER      — the memo-HIT mesh's vertex/triangle count == a stock parse's count (>0).
//   6. NON-THEATRE BYTE-IDENTICAL — a first (miss) drop's mesh == stock output.
//   7. FAIL-SAFE MISS            — geometry on an ANONYMOUS (unstable) layer => every notice re-parses.
//   8. COLLAPSED-SUBTREE KEY     — two blockout drafts built from the same kit part at different sizes
//                                  each parse (no cross-hit); the same draft placed again HITS.

#include "TheatreGeomMeshTranslator.h"

#if USE_USD_SDK && WITH_DEV_AUTOMATION_TESTS

#include "TheatreGeomMeshMemoStore.h"
#include "TheatreGeomSourceEpochTracker.h"
#include "TheatreGeomXformableTranslator.h"

#include "USDGeomMeshTranslator.h"

#include "Objects/USDInfoCache.h"
#include "Objects/USDPrimLinkCache.h"
#include "Objects/USDSchemaTranslator.h"
#include "UnrealUSDWrapper.h"
#include "USDAssetCache3.h"
#include "USDAssetUserData.h"
#include "USDInfoCacheObject.h"
#include "USDMemory.h"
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

#include "USDIncludesStart.h"
#include "pxr/base/gf/vec3f.h"
#include "pxr/base/vt/array.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usdGeom/mesh.h"
#include "USDIncludesEnd.h"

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

	// A source mesh referenced by TWO sibling prims via internal references. instA and instB compose the
	// SAME source geometry (srcmesh) at the SAME asset-local path, so they resolve to the SAME source
	// key even though their composed prim paths differ — the cross-prim hit scenario.
	const TCHAR* CrossPrimBody =
		TEXT("def Xform \"root\"\n")
		TEXT("{\n")
		TEXT("    def Mesh \"srcmesh\"\n")
		TEXT("    {\n")
		TEXT("        float3[] extent = [(0, 0, 0), (100, 100, 0)]\n")
		TEXT("        int[] faceVertexCounts = [4]\n")
		TEXT("        int[] faceVertexIndices = [0, 1, 2, 3]\n")
		TEXT("        point3f[] points = [(0, 0, 0), (100, 0, 0), (100, 100, 0), (0, 100, 0)]\n")
		TEXT("        uniform token subdivisionScheme = \"none\"\n")
		TEXT("    }\n")
		TEXT("    def \"instA\" (prepend references = </root/srcmesh>)\n")
		TEXT("    {\n")
		TEXT("    }\n")
		TEXT("    def \"instB\" (prepend references = </root/srcmesh>)\n")
		TEXT("    {\n")
		TEXT("    }\n")
		TEXT("}\n");

	// An eligible Mesh prim with NO geometry — a zero-geometry parse.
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

	// Persistent per-stage state: exactly the pieces AUsdStageActor keeps alive across notices.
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

	bool BuildAssetCache(FHarness& Out)
	{
		Out.AssetCache.Reset(NewObject<UUsdAssetCache3>());
		Out.AssetCache->AssetDirectory.Path = GetTransientPackage()->GetPathName();
		return true;
	}

	bool BuildHarness(const FString& UsdaPath, FHarness& Out, FAutomationTestBase& Test)
	{
		Out.World = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/ false);
		if (!Out.World)
		{
			Test.AddError(TEXT("Failed to create test UWorld"));
			return false;
		}

		Out.Stage = UnrealUSDWrapper::OpenStage(*UsdaPath, EUsdInitialLoadSet::LoadAll, /*bUseStageCache*/ false, /*bForceReloadLayersFromDisk*/ true);
		if (!Out.Stage)
		{
			Test.AddError(FString::Printf(TEXT("Failed to open stage: %s"), *UsdaPath));
			return false;
		}

		return BuildAssetCache(Out);
	}

	// One notice: a FRESH info/link cache + context against the persistent AssetCache, translated by
	// TTranslator. Returns the UStaticMesh linked to InPrimPath.
	template <typename TTranslator>
	UStaticMesh* RunTranslatorOnce(FHarness& H, const TCHAR* InPrimPath)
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

		UE::FUsdPrim Prim = H.Stage.GetPrimAtPath(UE::FSdfPath(InPrimPath));
		{
			TTranslator Translator(Ctx, UE::FUsdTyped(Prim));
			Translator.CreateAssets();
		}
		Ctx->CompleteTasks();

		return Ctx->PrimLinkCache->GetSingleAssetForPrim<UStaticMesh>(UE::FSdfPath(InPrimPath));
	}

	// bTheatre selects the mesh-level override vs the stock base.
	UStaticMesh* RunOnce(FHarness& H, bool bTheatre, const TCHAR* InPrimPath)
	{
		return bTheatre ? RunTranslatorOnce<FTheatreGeomMeshTranslator>(H, InPrimPath)
						: RunTranslatorOnce<FUsdGeomMeshTranslator>(H, InPrimPath);
	}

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

	void ResetState()
	{
		FTheatreGeomMeshMemoStore::Get().Reset();
		FTheatreGeomMeshMemoStore::ResetParseCounter();
		FTheatreGeomSourceEpochTracker::Get().Reset();
	}
}

// --- 1. WITHIN-DROP COLLAPSE ----------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreMeshXlatWithinDropCollapseTest,
	"Theatre.MeshTranslator.Functional.WithinDropCollapse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshXlatWithinDropCollapseTest::RunTest(const FString&)
{
	using namespace TheatreGeomMeshTranslatorFunctionalTestsImpl;
	ResetState();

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
	for (int32 Notice = 0; Notice < NumNotices; ++Notice)
	{
		UStaticMesh* Mesh = RunOnce(H, /*bTheatre*/ true, MeshPrimPath);
		if (Notice == 0)
		{
			FirstMesh = Mesh;
		}
		else
		{
			TestEqual(FString::Printf(TEXT("Notice %d reuses the same UStaticMesh"), Notice), Mesh, FirstMesh);
		}
	}

	TestNotNull(TEXT("First notice built a UStaticMesh (real parse happened)"), FirstMesh);

	const int32 ParseCount = FTheatreGeomMeshMemoStore::GetParseCounter();
	AddInfo(FString::Printf(TEXT("Parse counter after %d notices = %d (expected 1)"), NumNotices, ParseCount));
	TestEqual(TEXT("Exactly one parse across all notices (collapse)"), ParseCount, 1);
	TestEqual(TEXT("Memo store holds exactly one entry"), FTheatreGeomMeshMemoStore::Get().Num(), 1);

	H.Teardown();
	ResetState();
	return true;
}

// --- 2. CROSS-PRIM INSTANT REPEAT (the headline B-epoch behavior + item-3 correctness) -------
// Drop instA (real parse + record). Drop instB — a DIFFERENT prim path referencing the SAME source —
// which must HIT instA's entry with ZERO extra parses, resolve the SAME shared UStaticMesh, and (the
// item-3 material-slot correctness) leave the shared mesh's MaterialSlotToPrimPaths carrying BOTH prims.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreMeshXlatCrossPrimInstantRepeatTest,
	"Theatre.MeshTranslator.Functional.CrossPrimInstantRepeat",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshXlatCrossPrimInstantRepeatTest::RunTest(const FString&)
{
	using namespace TheatreGeomMeshTranslatorFunctionalTestsImpl;
	ResetState();

	const FString Path = UniqueUsdaPath(TEXT("crossprim"));
	if (!TestTrue(TEXT("Write fixture"), WriteFixture(Path, CrossPrimBody)))
	{
		return false;
	}

	FHarness H;
	if (!BuildHarness(Path, H, *this))
	{
		H.Teardown();
		return false;
	}

	// Drop instA — a real parse + record.
	UStaticMesh* MeshA = RunOnce(H, /*bTheatre*/ true, TEXT("/root/instA"));
	TestNotNull(TEXT("instA built a mesh"), MeshA);
	TestEqual(TEXT("instA drop is one parse"), FTheatreGeomMeshMemoStore::GetParseCounter(), 1);

	// Drop instB — a FRESH prim path, same source => HIT, no extra parse.
	UStaticMesh* MeshB = RunOnce(H, /*bTheatre*/ true, TEXT("/root/instB"));
	TestNotNull(TEXT("instB resolved a mesh"), MeshB);
	AddInfo(FString::Printf(TEXT("Parse counter after cross-prim drop = %d (expected 1)"), FTheatreGeomMeshMemoStore::GetParseCounter()));
	TestEqual(TEXT("Cross-prim drop added NO parse (instant repeat)"), FTheatreGeomMeshMemoStore::GetParseCounter(), 1);
	TestEqual(TEXT("Both prims resolve to the SAME shared UStaticMesh"), MeshB, MeshA);

	// Item-3 correctness: the shared mesh's material-slot map must include BOTH prims, or the new prim's
	// material overrides would resolve against a slot map that is missing it (silently wrong).
	if (TestNotNull(TEXT("Shared mesh present"), MeshA))
	{
		UUsdMeshAssetUserData* UserData = MeshA->GetAssetUserData<UUsdMeshAssetUserData>();
		if (TestNotNull(TEXT("Shared mesh has UUsdMeshAssetUserData"), UserData))
		{
			bool bHasInstA = false;
			bool bHasInstB = false;
			for (const TPair<int32, FUsdPrimPathList>& SlotPair : UserData->MaterialSlotToPrimPaths)
			{
				bHasInstA |= SlotPair.Value.PrimPaths.Contains(TEXT("/root/instA"));
				bHasInstB |= SlotPair.Value.PrimPaths.Contains(TEXT("/root/instB"));
			}
			AddInfo(FString::Printf(TEXT("MaterialSlotToPrimPaths slots=%d hasInstA=%d hasInstB=%d"),
				UserData->MaterialSlotToPrimPaths.Num(), (int)bHasInstA, (int)bHasInstB));
			TestTrue(TEXT("Slot map contains instA (the recording prim)"), bHasInstA);
			TestTrue(TEXT("Slot map contains instB (the cross-prim HIT prim) — item-3 correctness"), bHasInstB);

			// Both prims are also registered on the shared asset's PrimPaths.
			TestTrue(TEXT("UserData->PrimPaths contains instA"), UserData->PrimPaths.Contains(TEXT("/root/instA")));
			TestTrue(TEXT("UserData->PrimPaths contains instB"), UserData->PrimPaths.Contains(TEXT("/root/instB")));
		}
	}

	H.Teardown();
	ResetState();
	return true;
}

// --- 3. EPOCH INVALIDATION ------------------------------------------------------------------
// Bumping a contributing source layer's change-epoch shifts the key => the next drop of the SAME prim
// misses and re-parses. Proves the translator reads the CURRENT epoch into the key.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreMeshXlatEpochInvalidationTest,
	"Theatre.MeshTranslator.Functional.EpochInvalidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshXlatEpochInvalidationTest::RunTest(const FString&)
{
	using namespace TheatreGeomMeshTranslatorFunctionalTestsImpl;
	ResetState();

	const FString Path = UniqueUsdaPath(TEXT("epoch"));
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

	// First drop + a redundant notice: 1 parse, then a hit.
	RunOnce(H, /*bTheatre*/ true, MeshPrimPath);
	RunOnce(H, /*bTheatre*/ true, MeshPrimPath);
	TestEqual(TEXT("First drop collapses to one parse"), FTheatreGeomMeshMemoStore::GetParseCounter(), 1);

	// Simulate an edit/reload of the contributing source layer: bump its epoch. The mesh geometry lives
	// in the stage's root layer for this fixture, so that is the contributing source.
	const FString SourceLayerId = H.Stage.GetRootLayer().GetIdentifier();
	FTheatreGeomSourceEpochTracker::Get().BumpLayer(SourceLayerId);
	AddInfo(FString::Printf(TEXT("Bumped epoch for source layer: %s"), *SourceLayerId));

	// The next drop must MISS (epoch changed) and re-parse.
	RunOnce(H, /*bTheatre*/ true, MeshPrimPath);
	AddInfo(FString::Printf(TEXT("Parse counter after epoch bump = %d (expected 2)"), FTheatreGeomMeshMemoStore::GetParseCounter()));
	TestEqual(TEXT("Epoch bump forces a real re-parse (no stale hit)"), FTheatreGeomMeshMemoStore::GetParseCounter(), 2);

	H.Teardown();
	ResetState();
	return true;
}

// --- 4. ZERO-GEO-GUARD ----------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreMeshXlatZeroGeoGuardTest,
	"Theatre.MeshTranslator.Functional.ZeroGeoGuard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshXlatZeroGeoGuardTest::RunTest(const FString&)
{
	using namespace TheatreGeomMeshTranslatorFunctionalTestsImpl;

	// (a) Predicate: null and geometry-less meshes are rejected.
	TestFalse(TEXT("Null mesh has no renderable geometry"), FTheatreGeomMeshTranslator::HasRenderableGeometry(nullptr));
	{
		TStrongObjectPtr<UStaticMesh> Empty(NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient));
		TestFalse(TEXT("Fresh UStaticMesh (no render data) has no renderable geometry"),
			FTheatreGeomMeshTranslator::HasRenderableGeometry(Empty.Get()));
	}

	// (b) Live empty-mesh drop: nothing may be recorded.
	ResetState();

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

	for (int32 Notice = 0; Notice < 3; ++Notice)
	{
		UStaticMesh* Mesh = RunOnce(H, /*bTheatre*/ true, MeshPrimPath);
		if (Mesh)
		{
			uint32 V = 0, T = 0;
			GeometryCounts(Mesh, V, T);
			TestEqual(TEXT("Empty fixture yields zero vertices"), V, (uint32)0);
			TestEqual(TEXT("Empty fixture yields zero triangles"), T, (uint32)0);
		}
	}
	TestEqual(TEXT("Zero-geometry parse is NOT memoized (guard held)"), FTheatreGeomMeshMemoStore::Get().Num(), 0);

	AddInfo(FString::Printf(TEXT("Parse counter over empty-mesh batch = %d"), FTheatreGeomMeshMemoStore::GetParseCounter()));

	H.Teardown();
	ResetState();
	return true;
}

// --- 5. FULL-GEOMETRY-RENDER (critical false-pass guard) ------------------------------------
// Prove the CROSS-PRIM memo-HIT mesh carries the SAME full geometry a stock (unmemoized) parse produces.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreMeshXlatFullGeometryRenderTest,
	"Theatre.MeshTranslator.Functional.FullGeometryRender",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshXlatFullGeometryRenderTest::RunTest(const FString&)
{
	using namespace TheatreGeomMeshTranslatorFunctionalTestsImpl;
	ResetState();

	const FString TheatrePath = UniqueUsdaPath(TEXT("fullgeo_theatre"));
	const FString StockPath = UniqueUsdaPath(TEXT("fullgeo_stock"));
	if (!TestTrue(TEXT("Write theatre fixture"), WriteFixture(TheatrePath, CrossPrimBody))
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

	// Theatre: instA parses + records; instB HITs. Capture instB's (memoized) geometry.
	RunOnce(TheatreH, /*bTheatre*/ true, TEXT("/root/instA"));
	UStaticMesh* HitMesh = RunOnce(TheatreH, /*bTheatre*/ true, TEXT("/root/instB"));
	uint32 HitVerts = 0, HitTris = 0;
	GeometryCounts(HitMesh, HitVerts, HitTris);
	TestEqual(TEXT("Cross-prim collapsed to a single parse"), FTheatreGeomMeshMemoStore::GetParseCounter(), 1);

	// Stock: one unmemoized parse, ground truth for the geometry.
	uint32 StockVerts = 0, StockTris = 0;
	{
		UStaticMesh* StockMesh = RunOnce(StockH, /*bTheatre*/ false, MeshPrimPath);
		GeometryCounts(StockMesh, StockVerts, StockTris);
	}

	AddInfo(FString::Printf(TEXT("HIT geometry = %u verts / %u tris ; stock = %u verts / %u tris"),
		HitVerts, HitTris, StockVerts, StockTris));

	TestTrue(TEXT("Stock parse produced non-zero geometry (sanity)"), StockVerts > 0 && StockTris > 0);
	TestEqual(TEXT("HIT mesh vertex count == stock parse vertex count"), HitVerts, StockVerts);
	TestEqual(TEXT("HIT mesh triangle count == stock parse triangle count"), HitTris, StockTris);

	TheatreH.Teardown();
	StockH.Teardown();
	ResetState();
	return true;
}

// --- 6. NON-THEATRE BYTE-IDENTICAL ----------------------------------------------------------
// A first (miss) drop through the Theatre override must be byte-identical to stock: on a miss it calls
// Super::CreateAssets and only side-records into the memo (which does not touch the produced mesh).

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreMeshXlatNonTheatreByteIdenticalTest,
	"Theatre.MeshTranslator.Functional.NonTheatreByteIdentical",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshXlatNonTheatreByteIdenticalTest::RunTest(const FString&)
{
	using namespace TheatreGeomMeshTranslatorFunctionalTestsImpl;
	ResetState();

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

	UStaticMesh* StockMesh = RunOnce(StockH, /*bTheatre*/ false, MeshPrimPath);
	const FString StockHash = StockMesh ? StockH.AssetCache->GetHashForAsset(FSoftObjectPath(StockMesh)) : FString();

	// First drop through the Theatre override: a MISS => falls through to Super and produces the same mesh.
	UStaticMesh* TheatreMesh = RunOnce(TheatreH, /*bTheatre*/ true, MeshPrimPath);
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

	StockH.Teardown();
	TheatreH.Teardown();
	ResetState();
	return true;
}

// --- 7. FAIL-SAFE MISS on an unstable (anonymous) source layer -------------------------------
// If the geometry's strongest opinion is on an anonymous / per-drop layer, the source cannot be given a
// stable identity across drops, so the translator MUST miss every time (a real parse, never a stale
// hit) and never record. Modelled with an in-memory stage (anonymous root layer).

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreMeshXlatFailSafeTransientLayerTest,
	"Theatre.MeshTranslator.Functional.FailSafeTransientLayer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshXlatFailSafeTransientLayerTest::RunTest(const FString&)
{
	using namespace TheatreGeomMeshTranslatorFunctionalTestsImpl;
	ResetState();

	FHarness H;
	H.World = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/ false);
	if (!TestNotNull(TEXT("World"), H.World))
	{
		H.Teardown();
		return false;
	}

	// In-memory stage => anonymous root layer (no stable, non-anonymous identifier).
	H.Stage = UnrealUSDWrapper::NewStage();
	if (!TestTrue(TEXT("In-memory stage created"), (bool)H.Stage))
	{
		H.Teardown();
		return false;
	}
	BuildAssetCache(H);

	// Author a real quad mesh into the anonymous stage via pxr.
	{
		FScopedUsdAllocs UsdAllocs;
		pxr::UsdStageRefPtr PxrStage = H.Stage;
		pxr::UsdGeomMesh Mesh = pxr::UsdGeomMesh::Define(PxrStage, pxr::SdfPath("/root/mesh"));

		pxr::VtArray<pxr::GfVec3f> Points = {{0, 0, 0}, {100, 0, 0}, {100, 100, 0}, {0, 100, 0}};
		Mesh.CreatePointsAttr(pxr::VtValue(Points));
		pxr::VtArray<int> Counts = {4};
		Mesh.CreateFaceVertexCountsAttr(pxr::VtValue(Counts));
		pxr::VtArray<int> Indices = {0, 1, 2, 3};
		Mesh.CreateFaceVertexIndicesAttr(pxr::VtValue(Indices));
	}

	// Confirm the root layer really is anonymous (the premise of this test).
	TestTrue(TEXT("Stage root layer is anonymous"), H.Stage.GetRootLayer().IsAnonymous());

	constexpr int32 NumNotices = 3;
	for (int32 Notice = 0; Notice < NumNotices; ++Notice)
	{
		RunOnce(H, /*bTheatre*/ true, MeshPrimPath);
	}

	AddInfo(FString::Printf(TEXT("Parse counter over %d notices on an anonymous layer = %d (expected %d)"),
		NumNotices, FTheatreGeomMeshMemoStore::GetParseCounter(), NumNotices));
	TestEqual(TEXT("Every notice re-parses on an unstable source (no collapse, fail-safe)"),
		FTheatreGeomMeshMemoStore::GetParseCounter(), NumNotices);
	TestEqual(TEXT("Nothing recorded for an unresolvable source"), FTheatreGeomMeshMemoStore::Get().Num(), 0);

	H.Teardown();
	ResetState();
	return true;
}

// --- 8. COLLAPSED-SUBTREE KEY (2026-10-08 canal-block regression) -------------------------------
// Two component roots reference DIFFERENT drafts that use the same kit mesh at different scales; a third
// root references the first draft again. The old source-only subtree key gave all three one key, so the
// second root drew the first root's mesh. Now: A parses, B parses (different content), C HITS A's entry.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreMeshXlatCollapsedSubtreeKeyTest,
	"Theatre.MeshTranslator.Functional.CollapsedSubtreeKey",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreMeshXlatCollapsedSubtreeKeyTest::RunTest(const FString&)
{
	using namespace TheatreGeomMeshTranslatorFunctionalTestsImpl;
	ResetState();

	const FString Dir = FPaths::GetPath(UniqueUsdaPath(TEXT("subtree"))) / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	IFileManager::Get().MakeDirectory(*Dir, /*Tree*/ true);

	const FString Header = TEXT("#usda 1.0\n(\n    metersPerUnit = 0.01\n    upAxis = \"Z\"\n)\n\n");
	const auto DraftBody = [](const TCHAR* Scale)
	{
		return FString::Printf(
			TEXT("def Xform \"draft\"\n{\n    def Mesh \"p1\" (prepend references = @kit.usda@</kit/cube>)\n    {\n")
			TEXT("        double3 xformOp:scale = %s\n        uniform token[] xformOpOrder = [\"xformOp:scale\"]\n    }\n}\n"),
			Scale);
	};
	const auto RootDef = [](const TCHAR* RootName, const TCHAR* DraftFile)
	{
		return FString::Printf(
			TEXT("    def Xform \"%s\" (kind = \"component\"\n        prepend references = @%s@</draft>)\n    {\n    }\n"),
			RootName, DraftFile);
	};

	bool bWrote = FFileHelper::SaveStringToFile(Header +
		TEXT("def Xform \"kit\"\n{\n    def Mesh \"cube\"\n    {\n")
		TEXT("        float3[] extent = [(0, 0, 0), (100, 100, 0)]\n        int[] faceVertexCounts = [4]\n")
		TEXT("        int[] faceVertexIndices = [0, 1, 2, 3]\n")
		TEXT("        point3f[] points = [(0, 0, 0), (100, 0, 0), (100, 100, 0), (0, 100, 0)]\n")
		TEXT("        uniform token subdivisionScheme = \"none\"\n    }\n}\n"), *(Dir / TEXT("kit.usda")));
	bWrote &= FFileHelper::SaveStringToFile(Header + DraftBody(TEXT("(1, 1, 1)")), *(Dir / TEXT("draftA.usda")));
	bWrote &= FFileHelper::SaveStringToFile(Header + DraftBody(TEXT("(2, 1, 1)")), *(Dir / TEXT("draftB.usda")));

	const FString RootPath = Dir / TEXT("root.usda");
	bWrote &= FFileHelper::SaveStringToFile(Header + TEXT("def Xform \"world\"\n{\n")
		+ RootDef(TEXT("rootA"), TEXT("draftA.usda"))
		+ RootDef(TEXT("rootB"), TEXT("draftB.usda"))
		+ RootDef(TEXT("rootC"), TEXT("draftA.usda"))
		+ TEXT("}\n"), *RootPath);
	if (!TestTrue(TEXT("Write fixtures"), bWrote))
	{
		return false;
	}

	FHarness H;
	if (!BuildHarness(RootPath, H, *this))
	{
		H.Teardown();
		return false;
	}

	UStaticMesh* MeshA = RunTranslatorOnce<FTheatreGeomXformableTranslator>(H, TEXT("/world/rootA"));
	TestNotNull(TEXT("rootA collapsed to a mesh"), MeshA);
	TestEqual(TEXT("rootA is one parse"), FTheatreGeomMeshMemoStore::GetParseCounter(), 1);

	UStaticMesh* MeshB = RunTranslatorOnce<FTheatreGeomXformableTranslator>(H, TEXT("/world/rootB"));
	TestNotNull(TEXT("rootB collapsed to a mesh"), MeshB);
	AddInfo(FString::Printf(TEXT("Parse counter after rootB = %d (expected 2)"), FTheatreGeomMeshMemoStore::GetParseCounter()));
	TestEqual(TEXT("A different draft of the same kit part re-parses (no wrong-mesh hit)"), FTheatreGeomMeshMemoStore::GetParseCounter(), 2);
	TestTrue(TEXT("rootB does not draw rootA's mesh"), MeshB != MeshA);

	UStaticMesh* MeshC = RunTranslatorOnce<FTheatreGeomXformableTranslator>(H, TEXT("/world/rootC"));
	AddInfo(FString::Printf(TEXT("Parse counter after rootC = %d (expected 2)"), FTheatreGeomMeshMemoStore::GetParseCounter()));
	TestEqual(TEXT("The same draft placed again HITS (no parse)"), FTheatreGeomMeshMemoStore::GetParseCounter(), 2);
	TestEqual(TEXT("rootC shares rootA's mesh"), MeshC, MeshA);

	H.Teardown();
	ResetState();
	return true;
}

#endif   // USE_USD_SDK && WITH_DEV_AUTOMATION_TESTS
