// Copyright Mihira Visual Labs Pvt Ltd.

// Format-3 beta blockers (2026-11-19): the pure rules behind re-reading a shot from scene data
// (UTheatreSceneDataLibrary::ReloadShotSceneData) and behind applying shot add / delete / rename / duplicate / move /
// resize to a scene whose timeline is stored in USD (UTheatreTimeline::ApplySceneDraftToSceneData). No UObject, no USD,
// no Python. theatre_py's side of the same contract: tests/test_shot_records.py.

#include "Usd/TheatreSceneDataSave.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"

namespace TheatreSceneDataShotEditTests
{
	using namespace TheatreSceneData;

	FGuid Id(uint32 A)
	{
		return FGuid(A, 0x1111, 0x2222, 0x3333);
	}

	FHeldTake Held(const FGuid& TakeId, const FString& File, ETheatreSceneDataTakeType Type = ETheatreSceneDataTakeType::Camera)
	{
		FHeldTake Out;
		Out.Id = TakeId;
		Out.File = File;
		Out.Type = Type;
		return Out;
	}

	FTheatreSceneDataTake Record(const FGuid& TakeId, const FString& File, ETheatreSceneDataTakeType Type = ETheatreSceneDataTakeType::Camera)
	{
		FTheatreSceneDataTake Out;
		Out.Id = TakeId;
		Out.File = File;
		Out.Type = Type;
		Out.bRegistered = TakeId.IsValid();
		return Out;
	}

	FDraftShot Shot(const FString& Name, EDraftShotKind Kind = EDraftShotKind::Saved, int32 Frames = 48, int32 SavedFrames = 48,
		const FString& Source = FString())
	{
		FDraftShot Out;
		Out.Name = Name;
		Out.Kind = Kind;
		Out.FrameCount = Frames;
		Out.SavedFrameCount = Kind == EDraftShotKind::New ? 0 : SavedFrames;
		Out.Source = Source;
		Out.ActiveCamera = TEXT("/world/sc_02/cameras/cam_a");
		return Out;
	}

	TArray<FString> Steps(const TArray<FShotStep>& In)
	{
		TArray<FString> Out;
		for (const FShotStep& Step : In)
		{
			Out.Add(Step.ToString());
		}
		return Out;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataReloadPlanTest,
	"Theatre.SceneData.Reload.Plan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataReloadPlanTest::RunTest(const FString&)
{
	using namespace TheatreSceneDataShotEditTests;
	const FString FileA = TEXT("C:/p/sq/sh010/takes/cam_a/niepce/niepce_v001/a.usda");
	const FString FileB = TEXT("C:/p/sq/sh010/takes/cam_a/niepce/niepce_v002/b.usda");
	const FString FileC = TEXT("C:/p/sq/sh010/takes/cam_a/niepce/niepce_v003/c.usda");

	// Python registered B (new id) and deactivated A: the editor holds A (stored) and an unsaved empty take.
	const TArray<FHeldTake> HeldTakes = {Held(Id(1), FileA), Held(FGuid(), FString()), Held(Id(9), FileC)};
	const TArray<FTheatreSceneDataTake> Records = {Record(Id(1), FileA), Record(Id(2), FileB)};
	const FShotReloadPlan Plan = PlanShotReload(HeldTakes, Records);
	TestEqual(TEXT("A reused by id"), Plan.HeldForRecord[0], 0);
	TestEqual(TEXT("B built"), Plan.HeldForRecord[1], (int32)INDEX_NONE);
	TestEqual(TEXT("the never-saved empty take is kept"), Plan.Kept, TArray<int32>({1}));
	TestEqual(TEXT("a stored take USD no longer has is dropped"), Plan.Dropped, TArray<int32>({2}));

	// File match, case- and slash-insensitive; an unregistered sublayered file (no id) matches a held take by file.
	const FShotReloadPlan ByFile = PlanShotReload({Held(FGuid(), TEXT("c:\\P\\sq\\SH010\\takes\\cam_a\\niepce\\niepce_v001\\A.usda"))},
		{Record(FGuid(), FileA)});
	TestEqual(TEXT("matched by file"), ByFile.HeldForRecord[0], 0);
	// A held take recorded but never stored now registered: matched by file, takes the registry id.
	TestEqual(TEXT("unstored held take matched by file to a registered record"), PlanShotReload({Held(FGuid(), FileB)}, {Record(Id(2), FileB)}).HeldForRecord[0], 0);
	// Same file under a DIFFERENT stored id: another registry entry, never merged.
	const FShotReloadPlan OtherId = PlanShotReload({Held(Id(7), FileB)}, {Record(Id(2), FileB)});
	TestEqual(TEXT("different ids for one file: not the same take"), OtherId.HeldForRecord[0], (int32)INDEX_NONE);
	TestEqual(TEXT("... and the stale one is dropped"), OtherId.Dropped, TArray<int32>({0}));
	// Type must agree; ids win over files (an id match is never stolen by an earlier file match).
	TestEqual(TEXT("a waypoint never reuses a camera take"),
		PlanShotReload({Held(FGuid(), FileA, ETheatreSceneDataTakeType::Waypoint)}, {Record(FGuid(), FileA)}).HeldForRecord[0], (int32)INDEX_NONE);
	const FShotReloadPlan IdFirst = PlanShotReload({Held(FGuid(), FileA), Held(Id(1), FileA)}, {Record(Id(1), FileA)});
	TestEqual(TEXT("the id match wins"), IdFirst.HeldForRecord[0], 1);
	TestEqual(TEXT("the file-only twin goes"), IdFirst.Dropped, TArray<int32>({0}));
	// Nothing held, nothing recorded.
	const FShotReloadPlan Empty = PlanShotReload({}, {});
	TestTrue(TEXT("empty"), Empty.HeldForRecord.IsEmpty() && Empty.Kept.IsEmpty() && Empty.Dropped.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataShotLeafTest,
	"Theatre.SceneData.ShotEdit.SanitisedLeaf",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataShotLeafTest::RunTest(const FString&)
{
	using TheatreSceneData::SanitisedShotLeaf;
	// theatre_py stagelib/_route_paths.py sanitise_leaf.
	TestEqual(TEXT("'-' -> '_'"), SanitisedShotLeaf(TEXT("sh010-1")), FString(TEXT("sh010_1")));
	TestEqual(TEXT("clash with '_'"), SanitisedShotLeaf(TEXT("sh010-1")), SanitisedShotLeaf(TEXT("sh010_1")));
	TestEqual(TEXT("leading digit"), SanitisedShotLeaf(TEXT("0010")), FString(TEXT("_0010")));
	TestEqual(TEXT("empty"), SanitisedShotLeaf(FString()), FString(TEXT("prim")));
	TestEqual(TEXT("unchanged"), SanitisedShotLeaf(TEXT("Sh_A9")), FString(TEXT("Sh_A9")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataShotEditPlanTest,
	"Theatre.SceneData.ShotEdit.Plan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataShotEditPlanTest::RunTest(const FString&)
{
	using namespace TheatreSceneDataShotEditTests;
	const TArray<FString> Saved = {TEXT("sh010"), TEXT("sh020"), TEXT("sh030")};

	// Pure move: only the playlist, the manifest kept.
	FShotStructurePlan Plan = PlanShotStructureApply(Saved, {Shot(TEXT("sh020")), Shot(TEXT("sh010")), Shot(TEXT("sh030"))});
	TestTrue(TEXT("move: no steps"), Plan.Refused.IsEmpty() && Plan.BeforeCommit.IsEmpty() && Plan.AfterCommit.IsEmpty());
	TestEqual(TEXT("move: playlist in draft order"), Plan.Playlist, TArray<FString>({TEXT("sh020"), TEXT("sh010"), TEXT("sh030")}));
	TestFalse(TEXT("move: manifest kept"), Plan.bRegenerateManifest);

	// Delete: record, then this machine's uasset, both after the playlist.
	Plan = PlanShotStructureApply(Saved, {Shot(TEXT("sh010")), Shot(TEXT("sh030"))});
	TestEqual(TEXT("delete: nothing before"), Plan.BeforeCommit.Num(), 0);
	TestEqual(TEXT("delete: after"), Steps(Plan.AfterCommit), TArray<FString>({TEXT("remove record sh020"), TEXT("delete uasset sh020")}));
	TestTrue(TEXT("delete: manifest rebuilt"), Plan.bRegenerateManifest);

	// Resize.
	Plan = PlanShotStructureApply(Saved, {Shot(TEXT("sh010"), EDraftShotKind::Saved, 60, 48), Shot(TEXT("sh020")), Shot(TEXT("sh030"))});
	TestEqual(TEXT("resize"), Steps(Plan.BeforeCommit), TArray<FString>({TEXT("resize sh010 48 -> 60")}));
	TestEqual(TEXT("resize keeps the shot's camera and start"), Plan.BeforeCommit[0].ActiveCamera, FString(TEXT("/world/sc_02/cameras/cam_a")));

	// Add + duplicate + rename (+ a copy of the renamed shot) + resize of the copy, in one draft: files first (draft order),
	// then new / copied records, then moves, then lengths; the old name's folder and uasset after the playlist.
	Plan = PlanShotStructureApply(Saved, {
		Shot(TEXT("sh010")),
		Shot(TEXT("sh010-1"), EDraftShotKind::Copy, 30, 48, TEXT("sh010")),
		Shot(TEXT("shB"), EDraftShotKind::Rename, 48, 48, TEXT("sh020")),
		Shot(TEXT("sh020-1"), EDraftShotKind::Copy, 48, 48, TEXT("sh020")),
		Shot(TEXT("sh030")),
		Shot(TEXT("sh040"), EDraftShotKind::New, 24)});
	TestTrue(TEXT("mixed: not refused"), Plan.Refused.IsEmpty());
	TestEqual(TEXT("mixed: before the playlist"), Steps(Plan.BeforeCommit), TArray<FString>({
		TEXT("copy files sh010 -> sh010-1"), TEXT("copy files sh020 -> shB"), TEXT("copy files sh020 -> sh020-1"),
		TEXT("create files sh040 (24 frames)"),
		TEXT("copy record sh010 -> sh010-1"), TEXT("copy record sh020 -> sh020-1"), TEXT("create record sh040"),
		TEXT("move record sh020 -> shB"),
		TEXT("resize sh010-1 48 -> 30")}));
	TestEqual(TEXT("mixed: playlist"), Plan.Playlist, TArray<FString>({TEXT("sh010"), TEXT("sh010-1"), TEXT("shB"), TEXT("sh020-1"), TEXT("sh030"), TEXT("sh040")}));
	TestEqual(TEXT("mixed: after the playlist"), Steps(Plan.AfterCommit), TArray<FString>({TEXT("delete folder sh020"), TEXT("delete uasset sh020")}));
	TestTrue(TEXT("mixed: manifest rebuilt"), Plan.bRegenerateManifest);

	// Refusals: split (out of format 3 v1), a repeated name, a copy of a shot not saved, a rename that also stays.
	TestFalse(TEXT("split refused"), PlanShotStructureApply(Saved, {Shot(TEXT("sh010"), EDraftShotKind::Saved, 20, 48),
		Shot(TEXT("sh010-s1"), EDraftShotKind::Split, 28, 48, TEXT("sh010")), Shot(TEXT("sh020")), Shot(TEXT("sh030"))}).Refused.IsEmpty());
	TestFalse(TEXT("repeated name refused"), PlanShotStructureApply(Saved, {Shot(TEXT("sh010")), Shot(TEXT("sh010"))}).Refused.IsEmpty());
	TestFalse(TEXT("copy of an unsaved shot refused"), PlanShotStructureApply(Saved, {Shot(TEXT("x-1"), EDraftShotKind::Copy, 48, 48, TEXT("x"))}).Refused.IsEmpty());
	TestFalse(TEXT("renamed and kept refused"), PlanShotStructureApply(Saved, {Shot(TEXT("sh010")),
		Shot(TEXT("shZ"), EDraftShotKind::Rename, 48, 48, TEXT("sh010"))}).Refused.IsEmpty());
	const FShotStructurePlan Refused = PlanShotStructureApply(Saved, {Shot(TEXT("sh010")), Shot(TEXT("sh010"))});
	TestTrue(TEXT("a refused plan has no steps"), Refused.BeforeCommit.IsEmpty() && Refused.AfterCommit.IsEmpty() && Refused.Playlist.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataIdMapTest,
	"Theatre.SceneData.ShotEdit.IdMap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataIdMapTest::RunTest(const FString&)
{
	using namespace TheatreSceneData;
	const FGuid Old = TheatreSceneDataShotEditTests::Id(1), New = TheatreSceneDataShotEditTests::Id(2);
	TSharedRef<FJsonObject> Map = MakeShared<FJsonObject>();
	Map->SetStringField(UuidText(Old), UuidText(New));
	Map->SetStringField(TEXT("not-a-uuid"), UuidText(New));
	Map->SetNumberField(UuidText(New), 3);
	const TMap<FGuid, FGuid> Parsed = ParseIdMap(&Map.Get());
	TestEqual(TEXT("one usable entry"), Parsed.Num(), 1);
	TestTrue(TEXT("old -> new"), Parsed.Contains(Old) && Parsed[Old] == New);
	TestEqual(TEXT("null map"), ParseIdMap(nullptr).Num(), 0);
	return true;
}

#endif	  // WITH_DEV_AUTOMATION_TESTS
