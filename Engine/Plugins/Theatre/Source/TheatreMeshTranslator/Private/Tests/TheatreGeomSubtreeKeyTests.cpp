// Copyright Mihira Visual Labs Pvt Ltd.

// Key-level tests for the COLLAPSED-SUBTREE memo identity (ResolveCollapsedSubtreeIdentity).
//
// The 2026-10-08 canal-block bug: two blockout drafts built from the same mix of kit parts produced the
// same key whatever their part sizes/positions, because the key held only the kit layer's geometry
// specs - so the second collapse root drew the first root's mesh. These tests drive the resolver on
// real on-disk composed stages and compare ComputeMemoKey results directly; the live translator HIT /
// parse-count behaviour is covered in TheatreGeomMeshTranslatorFunctionalTests.cpp.
//
// Behaviors verified:
//   1. PLACEMENT        - parts differing only in scale, or only in translate => different keys.
//   2. LOOK             - own `invisible`, a cube's `size`, a bound material => different keys.
//   3. ARRANGEMENT      - same parts swapped between two child paths => different keys.
//   4. SHARING          - one draft under two roots => same key; two byte-identical drafts => same key.
//   5. STRONGER OVER    - an `over` on one root's descendant moves only that root's key.
//   6. DRAFT EDIT       - editing a part's transform in its draft layer moves the key.
//   7. NO POLLUTION     - visibility force-authored into an `edits` sublayer, then that layer's epoch
//                         bumped: the key is unchanged (the outliner-toggle regression guard).
//   8. FAIL-SAFE        - points overridden on the anonymous session layer => no key; a non-array
//                         session opinion still resolves.
//   9. INSTANCE PROXIES - instanced parts are walked and keyed.

#include "CoreMinimal.h"

#if USE_USD_SDK && WITH_DEV_AUTOMATION_TESTS

#include "TheatreGeomMemoShared.h"
#include "TheatreGeomMeshMemoStore.h"
#include "TheatreGeomSourceEpochTracker.h"

#include "USDMemory.h"
#include "USDTypesConversion.h"

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#include "USDIncludesStart.h"
#include "pxr/base/gf/vec3d.h"
#include "pxr/base/gf/vec3f.h"
#include "pxr/base/vt/array.h"
#include "pxr/usd/sdf/attributeSpec.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/usd/editContext.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usdGeom/mesh.h"
#include "pxr/usd/usdGeom/tokens.h"
#include "pxr/usd/usdShade/tokens.h"
#include "USDIncludesEnd.h"

namespace TheatreGeomSubtreeKeyTestsImpl
{
	const TCHAR* KitBody =
		TEXT("def Xform \"kit\"\n{\n")
		TEXT("    def Mesh \"cube\"\n    {\n")
		TEXT("        int[] faceVertexCounts = [4]\n        int[] faceVertexIndices = [0, 1, 2, 3]\n")
		TEXT("        point3f[] points = [(0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0)]\n    }\n")
		TEXT("    def Mesh \"wedge\"\n    {\n")
		TEXT("        int[] faceVertexCounts = [3]\n        int[] faceVertexIndices = [0, 1, 2]\n")
		TEXT("        point3f[] points = [(0, 0, 0), (1, 0, 0), (0, 1, 0)]\n    }\n")
		TEXT("    def Xform \"wrapSmall\"\n    {\n        def Mesh \"geo\"\n        {\n")
		TEXT("            int[] faceVertexCounts = [4]\n            int[] faceVertexIndices = [0, 1, 2, 3]\n")
		TEXT("            point3f[] points = [(0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0)]\n        }\n    }\n")
		TEXT("    def Xform \"wrapBig\"\n    {\n        def Mesh \"geo\"\n        {\n")
		TEXT("            int[] faceVertexCounts = [4]\n            int[] faceVertexIndices = [0, 1, 2, 3]\n")
		TEXT("            point3f[] points = [(0, 0, 0), (9, 0, 0), (9, 9, 0), (0, 9, 0)]\n        }\n    }\n")
		TEXT("}\n");

	/** One directory per test, so Sdf's layer registry never serves a layer from another test. */
	struct FFixtureDir
	{
		FString Dir;

		FFixtureDir()
		{
			Dir = FPaths::ConvertRelativePathToFull(FPaths::Combine(
				FPaths::ProjectIntermediateDir(), TEXT("TheatreSubtreeKeyTests"), FGuid::NewGuid().ToString(EGuidFormats::Digits)));
			IFileManager::Get().MakeDirectory(*Dir, /*Tree*/ true);
		}

		FString Write(const TCHAR* FileName, const FString& Body, const TCHAR* ExtraMetadata = TEXT("")) const
		{
			const FString Path = FPaths::Combine(Dir, FileName);
			FString Content = TEXT("#usda 1.0\n(\n    metersPerUnit = 0.01\n    upAxis = \"Z\"\n");
			Content += ExtraMetadata;
			Content += TEXT(")\n\n");
			Content += Body;
			FFileHelper::SaveStringToFile(Content, *Path);
			return Path;
		}
	};

	/** A blockout-shaped draft: an Xform whose children are kit parts with their own xformOps. */
	FString DraftBody(const FString& Parts)
	{
		return TEXT("def Xform \"draft\"\n{\n") + Parts + TEXT("}\n");
	}

	FString KitPart(const TCHAR* Name, const TCHAR* KitPath, const TCHAR* Scale, const TCHAR* Translate, const TCHAR* Extra = TEXT(""))
	{
		return FString::Printf(
			TEXT("    def Mesh \"%s\" (prepend references = @kit.usda@<%s>)\n    {\n")
			TEXT("        double3 xformOp:translate = %s\n        double3 xformOp:scale = %s\n")
			TEXT("        uniform token[] xformOpOrder = [\"xformOp:translate\", \"xformOp:scale\"]\n%s    }\n"),
			Name, KitPath, Translate, Scale, Extra);
	}

	using FRoot = TPair<FString, FString>;	// (rootName, draftFile)

	/** Root layer placing each draft file under /world/<root>. */
	FString WorldBody(const TArray<FRoot>& Roots)
	{
		FString Body = TEXT("def Xform \"world\"\n{\n");
		for (const FRoot& Root : Roots)
		{
			Body += FString::Printf(
				TEXT("    def Xform \"%s\" (kind = \"component\"\n        prepend references = @%s@</draft>)\n    {\n    }\n"),
				*Root.Key, *Root.Value);
		}
		return Body + TEXT("}\n");
	}

	pxr::UsdStageRefPtr OpenStage(const FString& RootPath)
	{
		return pxr::UsdStage::Open(UnrealToUsd::ConvertString(*RootPath).Get());
	}

	/** Resolves the subtree identity under PrimPath and hashes it exactly as the translator does. */
	bool KeyOf(const pxr::UsdStageRefPtr& Stage, const TCHAR* PrimPath, uint64& OutKey)
	{
		const pxr::UsdPrim Prim = Stage->GetPrimAtPath(UnrealToUsd::ConvertPath(PrimPath).Get());
		if (!Prim)
		{
			return false;
		}
		FTheatreGeomMeshMemoKeyInputs Inputs;
		if (!TheatreGeomMeshTranslatorImpl::ResolveCollapsedSubtreeIdentity(
				Prim, pxr::UsdTimeCode::Default(), pxr::UsdShadeTokens->allPurpose, Inputs.SourceGeomIdentity))
		{
			return false;
		}
		OutKey = FTheatreGeomMeshMemoStore::ComputeMemoKey(Inputs);
		return true;
	}

	const TCHAR* Unit = TEXT("(1, 1, 1)");
	const TCHAR* Origin = TEXT("(0, 0, 0)");
}	 // namespace TheatreGeomSubtreeKeyTestsImpl

// --- 1. PLACEMENT ------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSubtreeKeyPlacementTest,
	"Theatre.MeshTranslator.SubtreeKey.Placement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSubtreeKeyPlacementTest::RunTest(const FString&)
{
	using namespace TheatreGeomSubtreeKeyTestsImpl;
	FScopedUsdAllocs UsdAllocs;
	FTheatreGeomSourceEpochTracker::Get().Reset();

	FFixtureDir Fx;
	Fx.Write(TEXT("kit.usda"), KitBody);
	Fx.Write(TEXT("base.usda"), DraftBody(KitPart(TEXT("p1"), TEXT("/kit/cube"), Unit, Origin)));
	Fx.Write(TEXT("scaled.usda"), DraftBody(KitPart(TEXT("p1"), TEXT("/kit/cube"), TEXT("(2, 1, 1)"), Origin)));
	Fx.Write(TEXT("moved.usda"), DraftBody(KitPart(TEXT("p1"), TEXT("/kit/cube"), Unit, TEXT("(0, 0, 50)"))));
	const FString Root = Fx.Write(TEXT("root.usda"), WorldBody({FRoot(TEXT("base"), TEXT("base.usda")), FRoot(TEXT("scaled"), TEXT("scaled.usda")), FRoot(TEXT("moved"), TEXT("moved.usda"))}));

	const pxr::UsdStageRefPtr Stage = OpenStage(Root);
	uint64 Base = 0, Scaled = 0, Moved = 0;
	TestTrue(TEXT("base resolves"), KeyOf(Stage, TEXT("/world/base"), Base));
	TestTrue(TEXT("scaled resolves"), KeyOf(Stage, TEXT("/world/scaled"), Scaled));
	TestTrue(TEXT("moved resolves"), KeyOf(Stage, TEXT("/world/moved"), Moved));
	TestNotEqual(TEXT("Scale-only difference changes the key (canal-block collision)"), Base, Scaled);
	TestNotEqual(TEXT("Translate-only difference changes the key"), Base, Moved);
	return true;
}

// --- 2. LOOK -----------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSubtreeKeyLookTest,
	"Theatre.MeshTranslator.SubtreeKey.Look",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSubtreeKeyLookTest::RunTest(const FString&)
{
	using namespace TheatreGeomSubtreeKeyTestsImpl;
	FScopedUsdAllocs UsdAllocs;
	FTheatreGeomSourceEpochTracker::Get().Reset();

	FFixtureDir Fx;
	Fx.Write(TEXT("kit.usda"), KitBody);
	Fx.Write(TEXT("base.usda"), DraftBody(KitPart(TEXT("p1"), TEXT("/kit/cube"), Unit, Origin)));
	Fx.Write(TEXT("hidden.usda"), DraftBody(KitPart(TEXT("p1"), TEXT("/kit/cube"), Unit, Origin, TEXT("        token visibility = \"invisible\"\n"))));
	Fx.Write(TEXT("inherited.usda"), DraftBody(KitPart(TEXT("p1"), TEXT("/kit/cube"), Unit, Origin, TEXT("        token visibility = \"inherited\"\n"))));
	Fx.Write(TEXT("bound.usda"), DraftBody(
		KitPart(TEXT("p1"), TEXT("/kit/cube"), Unit, Origin, TEXT("        rel material:binding = </draft/mtl>\n"))
		+ TEXT("    def Material \"mtl\"\n    {\n    }\n")));
	Fx.Write(TEXT("cube1.usda"), DraftBody(TEXT("    def Cube \"c\"\n    {\n        double size = 1\n    }\n")));
	Fx.Write(TEXT("cube2.usda"), DraftBody(TEXT("    def Cube \"c\"\n    {\n        double size = 2\n    }\n")));
	const FString Root = Fx.Write(TEXT("root.usda"), WorldBody({
		FRoot(TEXT("base"), TEXT("base.usda")), FRoot(TEXT("hidden"), TEXT("hidden.usda")), FRoot(TEXT("inherited"), TEXT("inherited.usda")),
		FRoot(TEXT("bound"), TEXT("bound.usda")), FRoot(TEXT("cube1"), TEXT("cube1.usda")), FRoot(TEXT("cube2"), TEXT("cube2.usda"))}));

	const pxr::UsdStageRefPtr Stage = OpenStage(Root);
	uint64 Base = 0, Hidden = 0, Inherited = 0, Bound = 0, Cube1 = 0, Cube2 = 0;
	TestTrue(TEXT("base resolves"), KeyOf(Stage, TEXT("/world/base"), Base));
	TestTrue(TEXT("hidden resolves"), KeyOf(Stage, TEXT("/world/hidden"), Hidden));
	TestTrue(TEXT("inherited resolves"), KeyOf(Stage, TEXT("/world/inherited"), Inherited));
	TestTrue(TEXT("bound resolves"), KeyOf(Stage, TEXT("/world/bound"), Bound));
	TestTrue(TEXT("cube1 resolves"), KeyOf(Stage, TEXT("/world/cube1"), Cube1));
	TestTrue(TEXT("cube2 resolves"), KeyOf(Stage, TEXT("/world/cube2"), Cube2));

	TestNotEqual(TEXT("An invisible part changes the key"), Base, Hidden);
	TestEqual(TEXT("An authored `inherited` is not a change (outliner hide/unhide residue)"), Base, Inherited);
	TestNotEqual(TEXT("A bound material changes the key"), Base, Bound);
	TestNotEqual(TEXT("A Cube's size changes the key (gprim with no points array)"), Cube1, Cube2);
	return true;
}

// --- 3. ARRANGEMENT ----------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSubtreeKeyArrangementTest,
	"Theatre.MeshTranslator.SubtreeKey.Arrangement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSubtreeKeyArrangementTest::RunTest(const FString&)
{
	using namespace TheatreGeomSubtreeKeyTestsImpl;
	FScopedUsdAllocs UsdAllocs;
	FTheatreGeomSourceEpochTracker::Get().Reset();

	FFixtureDir Fx;
	Fx.Write(TEXT("kit.usda"), KitBody);
	Fx.Write(TEXT("ab.usda"), DraftBody(
		KitPart(TEXT("p1"), TEXT("/kit/cube"), Unit, Origin) + KitPart(TEXT("p2"), TEXT("/kit/wedge"), Unit, TEXT("(0, 0, 50)"))));
	Fx.Write(TEXT("ba.usda"), DraftBody(
		KitPart(TEXT("p1"), TEXT("/kit/wedge"), Unit, Origin) + KitPart(TEXT("p2"), TEXT("/kit/cube"), Unit, TEXT("(0, 0, 50)"))));
	const FString Root = Fx.Write(TEXT("root.usda"), WorldBody({FRoot(TEXT("ab"), TEXT("ab.usda")), FRoot(TEXT("ba"), TEXT("ba.usda"))}));

	const pxr::UsdStageRefPtr Stage = OpenStage(Root);
	uint64 AB = 0, BA = 0;
	TestTrue(TEXT("ab resolves"), KeyOf(Stage, TEXT("/world/ab"), AB));
	TestTrue(TEXT("ba resolves"), KeyOf(Stage, TEXT("/world/ba"), BA));
	TestNotEqual(TEXT("Same parts in swapped positions => different keys"), AB, BA);
	return true;
}

// --- 4. SHARING (the latency win must survive) -------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSubtreeKeySharingTest,
	"Theatre.MeshTranslator.SubtreeKey.Sharing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSubtreeKeySharingTest::RunTest(const FString&)
{
	using namespace TheatreGeomSubtreeKeyTestsImpl;
	FScopedUsdAllocs UsdAllocs;
	FTheatreGeomSourceEpochTracker::Get().Reset();

	FFixtureDir Fx;
	Fx.Write(TEXT("kit.usda"), KitBody);
	const FString Parts = KitPart(TEXT("p1"), TEXT("/kit/cube"), TEXT("(2, 3, 4)"), TEXT("(10, 0, 0)"));
	Fx.Write(TEXT("draftA.usda"), DraftBody(Parts));
	Fx.Write(TEXT("twin.usda"), DraftBody(Parts));
	const FString Root = Fx.Write(TEXT("root.usda"), WorldBody({
		FRoot(TEXT("a1"), TEXT("draftA.usda")), FRoot(TEXT("a2"), TEXT("draftA.usda")), FRoot(TEXT("twin"), TEXT("twin.usda"))}));

	const pxr::UsdStageRefPtr Stage = OpenStage(Root);
	uint64 A1 = 0, A2 = 0, Twin = 0;
	TestTrue(TEXT("a1 resolves"), KeyOf(Stage, TEXT("/world/a1"), A1));
	TestTrue(TEXT("a2 resolves"), KeyOf(Stage, TEXT("/world/a2"), A2));
	TestTrue(TEXT("twin resolves"), KeyOf(Stage, TEXT("/world/twin"), Twin));
	TestEqual(TEXT("One draft placed twice shares one key"), A1, A2);
	TestEqual(TEXT("A byte-identical second draft shares the key too (content, not layer id)"), A1, Twin);
	return true;
}

// --- 5. STRONGER OVER --------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSubtreeKeyStrongerOverTest,
	"Theatre.MeshTranslator.SubtreeKey.StrongerOver",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSubtreeKeyStrongerOverTest::RunTest(const FString&)
{
	using namespace TheatreGeomSubtreeKeyTestsImpl;
	FScopedUsdAllocs UsdAllocs;
	FTheatreGeomSourceEpochTracker::Get().Reset();

	FFixtureDir Fx;
	Fx.Write(TEXT("kit.usda"), KitBody);
	Fx.Write(TEXT("draftA.usda"), DraftBody(KitPart(TEXT("p1"), TEXT("/kit/cube"), Unit, Origin)));
	const FString Root = Fx.Write(TEXT("root.usda"),
		WorldBody({FRoot(TEXT("plain"), TEXT("draftA.usda")), FRoot(TEXT("overridden"), TEXT("draftA.usda"))})
		+ TEXT("over \"world\"\n{\n    over \"overridden\"\n    {\n        over \"p1\"\n        {\n")
		  TEXT("            double3 xformOp:translate = (0, 0, 75)\n        }\n    }\n}\n"));

	const pxr::UsdStageRefPtr Stage = OpenStage(Root);
	uint64 Plain = 0, Overridden = 0;
	TestTrue(TEXT("plain resolves"), KeyOf(Stage, TEXT("/world/plain"), Plain));
	TestTrue(TEXT("overridden resolves"), KeyOf(Stage, TEXT("/world/overridden"), Overridden));
	TestNotEqual(TEXT("A stronger-layer over on a descendant moves that root's key"), Plain, Overridden);
	return true;
}

// --- 6. DRAFT EDIT -----------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSubtreeKeyDraftEditTest,
	"Theatre.MeshTranslator.SubtreeKey.DraftEdit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSubtreeKeyDraftEditTest::RunTest(const FString&)
{
	using namespace TheatreGeomSubtreeKeyTestsImpl;
	FScopedUsdAllocs UsdAllocs;
	FTheatreGeomSourceEpochTracker::Get().Reset();

	FFixtureDir Fx;
	Fx.Write(TEXT("kit.usda"), KitBody);
	const FString DraftPath = Fx.Write(TEXT("draftA.usda"), DraftBody(KitPart(TEXT("p1"), TEXT("/kit/cube"), Unit, Origin)));
	const FString Root = Fx.Write(TEXT("root.usda"), WorldBody({FRoot(TEXT("a"), TEXT("draftA.usda"))}));

	const pxr::UsdStageRefPtr Stage = OpenStage(Root);
	uint64 Before = 0, After = 0;
	TestTrue(TEXT("resolves before edit"), KeyOf(Stage, TEXT("/world/a"), Before));

	const pxr::SdfLayerRefPtr Draft = pxr::SdfLayer::Find(UnrealToUsd::ConvertString(*DraftPath).Get());
	if (!TestTrue(TEXT("draft layer is loaded"), (bool)Draft))
	{
		return false;
	}
	const pxr::SdfAttributeSpecHandle Scale = Draft->GetAttributeAtPath(pxr::SdfPath("/draft/p1.xformOp:scale"));
	if (!TestTrue(TEXT("draft scale spec exists"), (bool)Scale))
	{
		return false;
	}
	Scale->SetDefaultValue(pxr::VtValue(pxr::GfVec3d(1.0, 1.0, 3.0)));

	TestTrue(TEXT("resolves after edit"), KeyOf(Stage, TEXT("/world/a"), After));
	TestNotEqual(TEXT("Editing a part's transform in its draft moves the key"), Before, After);
	return true;
}

// --- 7. NO POLLUTION (outliner visibility toggle into `edits`) ---------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSubtreeKeyNoPollutionTest,
	"Theatre.MeshTranslator.SubtreeKey.NoEditsLayerPollution",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSubtreeKeyNoPollutionTest::RunTest(const FString&)
{
	using namespace TheatreGeomSubtreeKeyTestsImpl;
	FScopedUsdAllocs UsdAllocs;
	FTheatreGeomSourceEpochTracker::Get().Reset();

	FFixtureDir Fx;
	Fx.Write(TEXT("kit.usda"), KitBody);
	Fx.Write(TEXT("draftA.usda"), DraftBody(KitPart(TEXT("p1"), TEXT("/kit/cube"), Unit, Origin)));
	// What SetVisibilityInternal leaves behind after hide+unhide: `inherited` on every descendant, in the
	// edit target. The edits layer also carries an unrelated prim, standing in for the shot's other work.
	const FString EditsPath = Fx.Write(TEXT("edits.usda"),
		TEXT("over \"world\"\n{\n    over \"a\"\n    {\n        token visibility = \"inherited\"\n")
		TEXT("        over \"p1\"\n        {\n            token visibility = \"inherited\"\n        }\n    }\n")
		TEXT("    over \"unrelated\"\n    {\n    }\n}\n"));
	const FString Root = Fx.Write(TEXT("root.usda"), WorldBody({FRoot(TEXT("a"), TEXT("draftA.usda"))}),
		TEXT("    subLayers = [@edits.usda@]\n"));

	const pxr::UsdStageRefPtr Stage = OpenStage(Root);
	uint64 Before = 0, AfterBump = 0, AfterEdit = 0;
	TestTrue(TEXT("resolves"), KeyOf(Stage, TEXT("/world/a"), Before));

	// Any edit to the shot's edits layer bumps its epoch. A spec-identity key would shift here.
	const FString EditsId = UsdToUnreal::ConvertString(pxr::SdfLayer::Find(UnrealToUsd::ConvertString(*EditsPath).Get())->GetIdentifier());
	FTheatreGeomSourceEpochTracker::Get().BumpLayer(EditsId);
	TestTrue(TEXT("resolves after epoch bump"), KeyOf(Stage, TEXT("/world/a"), AfterBump));
	TestEqual(TEXT("An edits-layer epoch bump does not move the key"), Before, AfterBump);

	// A real unrelated edit in the same layer.
	{
		const pxr::SdfLayerHandle EditsLayer = pxr::SdfLayer::Find(UnrealToUsd::ConvertString(*EditsPath).Get());
		const pxr::UsdEditContext EditContext(Stage, pxr::UsdEditTarget(EditsLayer));
		Stage->OverridePrim(pxr::SdfPath("/world/unrelated/child"));
	}
	TestTrue(TEXT("resolves after unrelated edit"), KeyOf(Stage, TEXT("/world/a"), AfterEdit));
	TestEqual(TEXT("An unrelated edit in the edits layer does not move the key"), Before, AfterEdit);
	return true;
}

// --- 8. FAIL-SAFE ------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSubtreeKeyFailSafeTest,
	"Theatre.MeshTranslator.SubtreeKey.FailSafeAnonymous",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSubtreeKeyFailSafeTest::RunTest(const FString&)
{
	using namespace TheatreGeomSubtreeKeyTestsImpl;
	FScopedUsdAllocs UsdAllocs;
	FTheatreGeomSourceEpochTracker::Get().Reset();

	FFixtureDir Fx;
	Fx.Write(TEXT("kit.usda"), KitBody);
	Fx.Write(TEXT("draftA.usda"), DraftBody(KitPart(TEXT("p1"), TEXT("/kit/cube"), Unit, Origin)));
	const FString Root = Fx.Write(TEXT("root.usda"), WorldBody({FRoot(TEXT("geo"), TEXT("draftA.usda")), FRoot(TEXT("vis"), TEXT("draftA.usda"))}));

	const pxr::UsdStageRefPtr Stage = OpenStage(Root);
	{
		const pxr::UsdEditContext EditContext(Stage, pxr::UsdEditTarget(Stage->GetSessionLayer()));
		pxr::VtArray<pxr::GfVec3f> Points{pxr::GfVec3f(0, 0, 0), pxr::GfVec3f(5, 0, 0), pxr::GfVec3f(5, 5, 0), pxr::GfVec3f(0, 5, 0)};
		pxr::UsdGeomMesh(Stage->GetPrimAtPath(pxr::SdfPath("/world/geo/p1"))).GetPointsAttr().Set(Points);
		pxr::UsdGeomImageable(Stage->GetPrimAtPath(pxr::SdfPath("/world/vis/p1"))).GetVisibilityAttr().Set(pxr::UsdGeomTokens->invisible);
	}

	uint64 Geo = 0, Vis = 0;
	TestFalse(TEXT("Points on the anonymous session layer => no key (real parse)"), KeyOf(Stage, TEXT("/world/geo"), Geo));
	TestTrue(TEXT("A non-array session opinion still resolves (keyed by value)"), KeyOf(Stage, TEXT("/world/vis"), Vis));
	return true;
}

// --- 9. INSTANCE PROXIES -----------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSubtreeKeyInstanceProxyTest,
	"Theatre.MeshTranslator.SubtreeKey.InstanceProxies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSubtreeKeyInstanceProxyTest::RunTest(const FString&)
{
	using namespace TheatreGeomSubtreeKeyTestsImpl;
	FScopedUsdAllocs UsdAllocs;
	FTheatreGeomSourceEpochTracker::Get().Reset();

	FFixtureDir Fx;
	Fx.Write(TEXT("kit.usda"), KitBody);
	Fx.Write(TEXT("small.usda"), DraftBody(TEXT("    def Xform \"i1\" (instanceable = true\n        prepend references = @kit.usda@</kit/wrapSmall>)\n    {\n    }\n")));
	Fx.Write(TEXT("big.usda"), DraftBody(TEXT("    def Xform \"i1\" (instanceable = true\n        prepend references = @kit.usda@</kit/wrapBig>)\n    {\n    }\n")));
	const FString Root = Fx.Write(TEXT("root.usda"), WorldBody({FRoot(TEXT("small"), TEXT("small.usda")), FRoot(TEXT("big"), TEXT("big.usda"))}));

	const pxr::UsdStageRefPtr Stage = OpenStage(Root);
	uint64 Small = 0, Big = 0;
	TestTrue(TEXT("A subtree whose only Gprim is an instance proxy resolves"), KeyOf(Stage, TEXT("/world/small"), Small));
	TestTrue(TEXT("big resolves"), KeyOf(Stage, TEXT("/world/big"), Big));
	TestNotEqual(TEXT("Instances of different prototypes => different keys"), Small, Big);
	return true;
}

#endif	  // USE_USD_SDK && WITH_DEV_AUTOMATION_TESTS
