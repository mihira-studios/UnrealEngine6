// Copyright Mihira Visual Labs Pvt Ltd.

// MEASUREMENT (2026-11-30, R4 "clear the session layer before a level save"): what the ENGINE's USD build does to the
// dirty flag of an anonymous session layer. The USD stage editor's PreSaveWorld hook (USDStageEditorModule.cpp:106-205)
// offers every DIRTY used layer for saving, unless its comment is UnrealIdentifiers::LayerSavedComment; an anonymous one
// opens a Save-As browser. Whether a "clear" stops that prompt depends on which clear leaves the layer CLEAN, so these
// tests pin the engine's actual behaviour (pxr 0.26.8 outside the engine measured the same on 2026-11-30):
//   - SdfLayer::Clear() empties the layer but leaves it DIRTY            -> no help on its own.
//   - SdfLayer::Reload() of an anonymous layer empties it AND cleans it   -> the only API "clear" that ends the prompt.
//   - A snapshot taken by TransferContent into a scratch anonymous layer restores the exact content (round trip).
//   - The LayerSavedComment marker is readable back, i.e. the hook's own skip condition can be met without clearing.
// In-memory stages only: no files, no editor stage, no Theatre scene.

#if WITH_DEV_AUTOMATION_TESTS && USE_USD_SDK

#include "Misc/AutomationTest.h"
#include "UnrealUSDWrapper.h"
#include "USDStageEditorSaveRows.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/UsdStage.h"

#include "USDIncludesStart.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/sdf/primSpec.h"
#include "USDIncludesEnd.h"

namespace TheatreSessionLayerDirtyTests
{
	/** A session layer made dirty the way Theatre's previews leave it: an `over` authored, a sublayer added and removed. */
	UE::FSdfLayer MakeDirtySessionLayer(UE::FUsdStage& Stage)
	{
		Stage = UnrealUSDWrapper::NewStage();
		UE::FSdfLayer Session = Stage.GetSessionLayer();
		pxr::SdfLayerRefPtr Raw = pxr::SdfLayerRefPtr(Session);
		pxr::SdfCreatePrimInLayer(Raw, pxr::SdfPath("/world/sc/chr/hero"));
		Session.InsertSubLayerPath(TEXT("C:/nowhere/proposal.usda"), 0);
		Session.RemoveSubLayerPath(0);
		return Session;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSessionLayerClearLeavesDirtyTest,
	"Theatre.SessionLayer.ClearLeavesDirty",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSessionLayerClearLeavesDirtyTest::RunTest(const FString&)
{
	UE::FUsdStage Stage;
	UE::FSdfLayer Session = TheatreSessionLayerDirtyTests::MakeDirtySessionLayer(Stage);
	if (!TestTrue(TEXT("an in-memory stage has an anonymous session layer"), Session && Session.IsAnonymous()))
	{
		return false;
	}
	TestTrue(TEXT("authoring dirties it"), Session.IsDirty());

	Session.Clear();
	AddInfo(FString::Printf(TEXT("MEASURED SdfLayer::Clear(): empty=%d dirty=%d"), Session.IsEmpty() ? 1 : 0, Session.IsDirty() ? 1 : 0));
	TestTrue(TEXT("Clear empties it"), Session.IsEmpty());
	TestTrue(TEXT("Clear leaves it DIRTY (so the PreSaveWorld hook would still offer it)"), Session.IsDirty());

	// The trap (measured in the editor by the 2026-11-30 S0 rerun, R4M): once Clear() has run, a Reload no longer cleans
	// the layer - Reload must REPLACE Clear, never follow it.
	Session.Reload(/*bForce*/ true);
	AddInfo(FString::Printf(TEXT("MEASURED Reload(force) AFTER Clear(): dirty=%d"), Session.IsDirty() ? 1 : 0));
	TestTrue(TEXT("a Reload after a Clear leaves it dirty"), Session.IsDirty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSessionLayerReloadCleansTest,
	"Theatre.SessionLayer.ReloadCleansAnonymous",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSessionLayerReloadCleansTest::RunTest(const FString&)
{
	UE::FUsdStage Stage;
	UE::FSdfLayer Session = TheatreSessionLayerDirtyTests::MakeDirtySessionLayer(Stage);
	if (!TestTrue(TEXT("dirty to start"), Session && Session.IsDirty()))
	{
		return false;
	}
	Session.Reload(/*bForce*/ true);
	AddInfo(FString::Printf(TEXT("MEASURED SdfLayer::Reload(force) on the anonymous session layer: empty=%d dirty=%d"),
		Session.IsEmpty() ? 1 : 0, Session.IsDirty() ? 1 : 0));
	TestTrue(TEXT("Reload of an anonymous layer empties it"), Session.IsEmpty());
	TestFalse(TEXT("Reload of an anonymous layer leaves it CLEAN"), Session.IsDirty());
	TestEqual(TEXT("it is still the stage's session layer"), Stage.GetSessionLayer().GetIdentifier(), Session.GetIdentifier());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSessionLayerSnapshotRoundTripTest,
	"Theatre.SessionLayer.SnapshotRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSessionLayerSnapshotRoundTripTest::RunTest(const FString&)
{
	UE::FUsdStage Stage = UnrealUSDWrapper::NewStage();
	UE::FSdfLayer Session = Stage.GetSessionLayer();
	pxr::SdfLayerRefPtr Raw = pxr::SdfLayerRefPtr(Session);
	pxr::SdfCreatePrimInLayer(Raw, pxr::SdfPath("/world/sc/chr/hero/root/Animation"));
	Session.InsertSubLayerPath(TEXT("C:/work/envproposal/sc/proposal.usda"), 0);
	std::string Before;
	Raw->ExportToString(&Before);

	// Snapshot, wipe clean, restore.
	pxr::SdfLayerRefPtr Snapshot = pxr::SdfLayer::CreateAnonymous("theatre_session_snapshot");
	Snapshot->TransferContent(Raw);
	Session.Reload(/*bForce*/ true);
	TestTrue(TEXT("wiped"), Session.IsEmpty() && !Session.IsDirty());
	Raw->TransferContent(Snapshot);

	std::string After;
	Raw->ExportToString(&After);
	TestEqual(TEXT("the restored session layer exports byte-identical"), FString(UTF8_TO_TCHAR(After.c_str())), FString(UTF8_TO_TCHAR(Before.c_str())));
	TestEqual(TEXT("the sublayer is back"), Session.GetNumSubLayerPaths(), (int64)1);
	TestTrue(TEXT("the prim spec is back"), Raw->GetPrimAtPath(pxr::SdfPath("/world/sc/chr/hero/root/Animation")) != nullptr);
	TestTrue(TEXT("restoring dirties it again (the next save would clear again)"), Session.IsDirty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSessionLayerSavedMarkerTest,
	"Theatre.SessionLayer.SavedCommentMarker",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSessionLayerSavedMarkerTest::RunTest(const FString&)
{
	UE::FUsdStage Stage;
	UE::FSdfLayer Session = TheatreSessionLayerDirtyTests::MakeDirtySessionLayer(Stage);
	Session.SetComment(UnrealIdentifiers::LayerSavedComment);
	// The hook's own predicate (USDStageEditorModule.cpp:121): offered only if dirty AND the comment is not the marker.
	const bool bHookWouldOffer = Session.IsDirty() && Session.GetComment() != UnrealIdentifiers::LayerSavedComment;
	AddInfo(FString::Printf(TEXT("MEASURED marker: dirty=%d comment='%s' hook would offer=%d"),
		Session.IsDirty() ? 1 : 0, *Session.GetComment(), bHookWouldOffer ? 1 : 0));
	TestTrue(TEXT("still dirty"), Session.IsDirty());
	TestFalse(TEXT("but the stock hook's predicate skips it"), bHookWouldOffer);
	return true;
}

// Item 5 (lead ruling 2026-11-30): the engine's save-prompt collector (USDStageEditorModule.cpp SaveStageActorLayersForWorld)
// now skips the stage's ANONYMOUS SESSION layer, through the THEATRE-marked header-only predicate
// UE::UsdStageEditorModule::SaveRows::ShouldOfferLayerForSave. These tests run the collector's row loop (GetUsedLayers +
// the predicate) exactly as the engine does, minus the dialog and the save.

namespace TheatreSessionLayerDirtyTests
{
	/** The collector's row loop: identifiers of the used layers the save prompt would offer. */
	TArray<FString> OfferedLayerIds(const UE::FUsdStage& Stage)
	{
		TArray<FString> Ids;
		const UE::FSdfLayer SessionLayer = Stage.GetSessionLayer();
		for (const UE::FSdfLayer& UsedLayer : Stage.GetUsedLayers())
		{
			if (UE::UsdStageEditorModule::SaveRows::ShouldOfferLayerForSave(UsedLayer, SessionLayer))
			{
				Ids.Add(UsedLayer.GetIdentifier());
			}
		}
		return Ids;
	}

	FString ExportLayer(const UE::FSdfLayer& Layer)
	{
		std::string Text;
		pxr::SdfLayerRefPtr(Layer)->ExportToString(&Text);
		return FString(UTF8_TO_TCHAR(Text.c_str()));
	}

	/** A memory-only stage with a dirty session layer, a dirty anonymous root and a dirty anonymous (non-session) sublayer. */
	struct FThreeDirtyLayers
	{
		UE::FUsdStage Stage;
		UE::FSdfLayer Session;
		UE::FSdfLayer Root;
		pxr::SdfLayerRefPtr Sub;

		FThreeDirtyLayers()
		{
			Session = MakeDirtySessionLayer(Stage);
			Root = Stage.GetRootLayer();
			pxr::SdfCreatePrimInLayer(pxr::SdfLayerRefPtr(Root), pxr::SdfPath("/world"));
			Sub = pxr::SdfLayer::CreateAnonymous("theatre_test_sublayer");
			pxr::SdfCreatePrimInLayer(Sub, pxr::SdfPath("/world/sc/prp/crate"));
			Root.InsertSubLayerPath(UTF8_TO_TCHAR(Sub->GetIdentifier().c_str()), 0);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSessionLayerSaveRowsSkipSessionTest,
	"Theatre.SessionLayer.SaveRowsSkipSession",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSessionLayerSaveRowsSkipSessionTest::RunTest(const FString&)
{
	TheatreSessionLayerDirtyTests::FThreeDirtyLayers L;
	const FString SubId = UTF8_TO_TCHAR(L.Sub->GetIdentifier().c_str());
	if (!TestTrue(TEXT("setup: all three layers dirty, session + root anonymous"),
			L.Session.IsDirty() && L.Session.IsAnonymous() && L.Root.IsDirty() && L.Root.IsAnonymous() && L.Sub->IsDirty()))
	{
		return false;
	}
	const TArray<FString> Offered = TheatreSessionLayerDirtyTests::OfferedLayerIds(L.Stage);
	AddInfo(FString::Printf(TEXT("MEASURED offered rows: %s"), *FString::Join(Offered, TEXT(", "))));
	TestFalse(TEXT("the dirty anonymous SESSION layer is not offered"), Offered.Contains(L.Session.GetIdentifier()));
	TestTrue(TEXT("the dirty anonymous ROOT layer (memory-only stage) IS offered"), Offered.Contains(L.Root.GetIdentifier()));
	TestTrue(TEXT("a dirty non-session anonymous sublayer IS offered"), Offered.Contains(SubId));
	TestEqual(TEXT("exactly root + sublayer"), Offered.Num(), 2);

	// The stock marker still wins for a non-session layer.
	L.Root.SetComment(UnrealIdentifiers::LayerSavedComment);
	TestFalse(TEXT("the saved-comment marker still skips the root"),
		TheatreSessionLayerDirtyTests::OfferedLayerIds(L.Stage).Contains(L.Root.GetIdentifier()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSessionLayerSaveRowsLeaveSessionTest,
	"Theatre.SessionLayer.SaveRowsLeaveSessionUntouched",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSessionLayerSaveRowsLeaveSessionTest::RunTest(const FString&)
{
	TheatreSessionLayerDirtyTests::FThreeDirtyLayers L;
	// Session state of the kinds Theatre keeps there: an authored over with a value, and a sublayer.
	pxr::SdfLayerRefPtr Raw = pxr::SdfLayerRefPtr(L.Session);
	pxr::SdfCreatePrimInLayer(Raw, pxr::SdfPath("/world/sc/chr/hero/root/Animation"));
	L.Session.InsertSubLayerPath(TEXT("C:/work/envproposal/sc/proposal.usda"), 0);
	const FString Before = TheatreSessionLayerDirtyTests::ExportLayer(L.Session);
	const FString CommentBefore = L.Session.GetComment();

	TheatreSessionLayerDirtyTests::OfferedLayerIds(L.Stage);
	TheatreSessionLayerDirtyTests::OfferedLayerIds(L.Stage);	// twice: a save then a close

	TestTrue(TEXT("the session layer is still dirty"), L.Session.IsDirty());
	TestEqual(TEXT("the session layer exports byte-identical"), TheatreSessionLayerDirtyTests::ExportLayer(L.Session), Before);
	TestEqual(TEXT("no comment was written to it"), L.Session.GetComment(), CommentBefore);
	TestEqual(TEXT("it is still the stage's session layer"), L.Stage.GetSessionLayer().GetIdentifier(), L.Session.GetIdentifier());
	TestEqual(TEXT("its sublayer is still there"), L.Session.GetNumSubLayerPaths(), (int64)1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && USE_USD_SDK
