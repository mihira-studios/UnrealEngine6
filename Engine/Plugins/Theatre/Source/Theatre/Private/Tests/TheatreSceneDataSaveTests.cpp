// Copyright Mihira Visual Labs Pvt Ltd.

// Slice C2, save half (doc 112 sections 3.1, 3.3, 3.4): the pure rules of the one save - where a save goes, when a scene
// built from USD may be saved, the record sent to stagelib.save_shot_data and its answer, storable section ids, which
// uasset differences are reported (per package stamp) and which uasset packages a refresh rewrites. No UObject, no USD,
// no Python. theatre_py's side of the same contract: tests/test_scene_data_save.py.

#include "Usd/TheatreSceneDataSave.h"
#include "Usd/TheatreSceneFormat.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace TheatreSceneDataSaveTests
{
	TSharedPtr<FJsonObject> Parse(const FString& Text)
	{
		TSharedPtr<FJsonObject> Out;
		FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Text), Out);
		return Out;
	}

	FString Write(const TSharedRef<FJsonObject>& Obj)
	{
		FString Out;
		FJsonSerializer::Serialize(Obj, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out));
		return Out;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataSaveRouteTest,
	"Theatre.SceneData.Save.Route",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataSaveRouteTest::RunTest(const FString&)
{
	using namespace TheatreSceneData;
	// Format 2 (the session's format 2 or 3): the uasset, exactly as before.
	TestTrue(TEXT("format 2, session 2: uasset"), ChooseSaveRoute(false, 2, 2) == ESaveRoute::Uasset);
	TestTrue(TEXT("format 2, session 3: uasset"), ChooseSaveRoute(false, 2, 3) == ESaveRoute::Uasset);
	TestTrue(TEXT("legacy: uasset"), ChooseSaveRoute(false, 1, 3) == ESaveRoute::Uasset);
	TestTrue(TEXT("unknown format: uasset"), ChooseSaveRoute(false, INDEX_NONE, 3) == ESaveRoute::Uasset);
	// Format 3 while the session is 2: read-only as newer (RefuseSaveIfReadOnly refuses first) - unchanged path.
	TestTrue(TEXT("format 3, session 2: uasset path (read-only)"), ChooseSaveRoute(false, 3, 2) == ESaveRoute::Uasset);
	// Format 3 as the session's format: a timeline from the uasset is stale; one from scene data saves to USD.
	TestTrue(TEXT("format 3, timeline from the uasset: refused"), ChooseSaveRoute(false, 3, 3) == ESaveRoute::RefuseStaleUasset);
	TestTrue(TEXT("built from scene data: scene data"), ChooseSaveRoute(true, 3, 3) == ESaveRoute::SceneData);

	TestTrue(TEXT("may save: session 3 + theatre_py writes 3"), MayBuiltSceneBeSaved(3, true));
	TestFalse(TEXT("not with theatre_py at 2 (preview)"), MayBuiltSceneBeSaved(3, false));
	TestFalse(TEXT("not with the session at 2 (kill switch / theatre_py 2)"), MayBuiltSceneBeSaved(2, true));

	TestTrue(TEXT("no sidecar at format 3: built from USD"), BuildsWithoutSidecar(3, 3));
	TestFalse(TEXT("no sidecar at format 2: the uasset path"), BuildsWithoutSidecar(2, 3));
	TestFalse(TEXT("no sidecar, session 2: the uasset path (unchanged)"), BuildsWithoutSidecar(3, 2));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataSaveRecordTest,
	"Theatre.SceneData.Save.Record",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataSaveRecordTest::RunTest(const FString&)
{
	using namespace TheatreSceneData;
	FGuid TakeId, SectionId;
	FGuid::Parse(TEXT("11111111-2222-3333-4444-555555555555"), TakeId);
	FGuid::Parse(TEXT("aaaaaaaa-0000-0000-0000-000000000001"), SectionId);
	TestEqual(TEXT("ids round-trip as the sidecar stores them"), UuidText(TakeId), FString(TEXT("11111111-2222-3333-4444-555555555555")));

	FEditorShotRecord Record;
	Record.Name = TEXT("sh010");
	Record.ShotPrims = {TEXT("/world/sq91/cameras/cam_a")};
	FEditorTake& Recorded = Record.Takes.AddDefaulted_GetRef();
	Recorded.Id = TakeId;
	Recorded.Type = ETheatreSceneDataTakeType::Camera;
	Recorded.Name = TEXT("Take 1");
	Recorded.Prim = TEXT("/world/sq91/cameras/cam_a");
	Recorded.File = TEXT("C:/p/sq91/sh010/takes/cam_a/niepce/niepce_v001/x.usda");
	Recorded.Sections.Add({SectionId, TEXT("Niepce"), 1001, 1040});
	FEditorTake& Waypoint = Record.Takes.AddDefaulted_GetRef();
	Waypoint.Type = ETheatreSceneDataTakeType::Waypoint;
	Waypoint.Name = TEXT("wp");
	Waypoint.Prim = TEXT("/world/sq91/prp/crate");
	Waypoint.bSendAuthoredFiles = true;

	const FString Json = TheatreSceneDataSaveTests::Write(EditorShotRecordToJson(Record));
	TestEqual(TEXT("the record save_shot_data reads"), Json, FString(TEXT(
		"{\"name\":\"sh010\",\"shot_prims\":[\"/world/sq91/cameras/cam_a\"],\"active_camera\":null,\"takes\":["
		"{\"id\":\"11111111-2222-3333-4444-555555555555\",\"type\":\"camera\",\"name\":\"Take 1\",\"prim\":\"/world/sq91/cameras/cam_a\","
		"\"file\":\"C:/p/sq91/sh010/takes/cam_a/niepce/niepce_v001/x.usda\",\"sections\":[{\"id\":\"aaaaaaaa-0000-0000-0000-000000000001\","
		"\"name\":\"Niepce\",\"start_frame\":1001,\"end_frame\":1040}]},"
		"{\"id\":null,\"type\":\"waypoint\",\"name\":\"wp\",\"prim\":\"/world/sq91/prp/crate\",\"file\":null,\"sections\":[],\"authored_files\":[]}]}")));

	// The answer.
	const TSharedPtr<FJsonObject> Answer = TheatreSceneDataSaveTests::Parse(TEXT(
		"{\"shot\":\"sh010\",\"revision\":\"r2\",\"take_ids\":[\"11111111-2222-3333-4444-555555555555\",null],"
		"\"base_take_ids\":[\"11111111-2222-3333-4444-555555555555\",\"77777777-0000-0000-0000-000000000000\"],"
		"\"refused\":[{\"index\":1,\"name\":\"wp\",\"why\":\"outside the sequence\"}],\"kept_from_others\":[\"77777777-0000-0000-0000-000000000000\"],"
		"\"dismissed_added\":[]}"));
	FSaveResult Result;
	FString Error;
	TestTrue(TEXT("parsed"), Answer.IsValid() && ParseSaveResult(*Answer, 2, Result, Error));
	TestEqual(TEXT("revision"), Result.Revision, FString(TEXT("r2")));
	TestTrue(TEXT("first take id"), Result.TakeIds.Num() == 2 && Result.TakeIds[0] == TakeId);
	TestFalse(TEXT("a refused take has no id"), Result.TakeIds.Num() == 2 && Result.TakeIds[1].IsValid());
	TestEqual(TEXT("base"), Result.BaseTakeIds.Num(), 2);
	TestEqual(TEXT("refused line"), Result.Refused.Num() == 1 ? Result.Refused[0] : FString(), FString(TEXT("wp: outside the sequence")));
	TestFalse(TEXT("a take-id count that does not match is an error"), ParseSaveResult(*Answer, 3, Result, Error));
	const TSharedPtr<FJsonObject> NoRevision = TheatreSceneDataSaveTests::Parse(TEXT("{\"take_ids\":[]}"));
	TestFalse(TEXT("no revision is an error"), NoRevision.IsValid() && ParseSaveResult(*NoRevision, 0, Result, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataSaveSectionIdsTest,
	"Theatre.SceneData.Save.SectionIds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataSaveSectionIdsTest::RunTest(const FString&)
{
	using namespace TheatreSceneData;
	FGuid A, ASameStart;
	FGuid::Parse(TEXT("aaaaaaaa-0000-0000-0000-000000000001"), A);
	FGuid::Parse(TEXT("aaaaaaaa-1111-0000-0000-000000000002"), ASameStart);	 // same sc_aaaaaaaa prim name
	TArray<FGuid> Ids = {A, FGuid(), ASameStart};
	uint32 Next = 0xb0000000;
	const int32 Changed = EnsureStorableSectionIds(Ids, [&Next]() { return FGuid(Next++, 1, 2, 3); });
	TestEqual(TEXT("the invalid id and the clashing one are replaced"), Changed, 2);
	TestTrue(TEXT("the first keeps its id"), Ids[0] == A);
	TestTrue(TEXT("all valid"), Ids[1].IsValid() && Ids[2].IsValid());
	TestTrue(TEXT("all prefixes distinct"), Ids[0].A != Ids[1].A && Ids[1].A != Ids[2].A && Ids[0].A != Ids[2].A);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataSaveDivergenceTest,
	"Theatre.SceneData.Save.Divergence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataSaveDivergenceTest::RunTest(const FString&)
{
	using namespace TheatreSceneData;
	TArray<FDifference> All;
	All.Add({TEXT("sh010"), TEXT("take name"), TEXT("A"), TEXT("B")});	 // sh010 uasset stamped (this revision)
	All.Add({TEXT("sh020"), TEXT("take name"), TEXT("A"), TEXT("B")});	 // sh020 uasset stamped (another revision)
	All.Add({TEXT("sh030"), TEXT("active camera"), TEXT("A"), TEXT("B")});	 // sh030 uasset stamp-less: an older Theatre
	All.Add({TEXT("sh040"), TEXT("shot"), TEXT("present"), TEXT("missing")});	 // only USD has sh040
	const TMap<FString, FString> Stamps = {{TEXT("sh010"), TEXT("rev-now")}, {TEXT("sh020"), TEXT("rev-old")}, {TEXT("sh030"), FString()}};

	TArray<FDifference> Reported = DifferencesToReport(All, TEXT("rev-now"), Stamps, TEXT("rev-now"));
	TestEqual(TEXT("stamped scene: only the stamp-less shot"), Reported.Num(), 1);
	TestEqual(TEXT("it is sh030"), Reported.Num() == 1 ? Reported[0].Shot : FString(), FString(TEXT("sh030")));

	Reported = DifferencesToReport(All, FString(), Stamps, TEXT("rev-now"));
	TestEqual(TEXT("stamp-less scene: also the shot only USD has"), Reported.Num(), 2);

	TestTrue(TEXT("refresh: the saved shot"), ShouldRefreshShotUasset(true, true, TEXT("rev-old")));
	TestTrue(TEXT("refresh: a missing uasset"), ShouldRefreshShotUasset(false, false, FString()));
	TestTrue(TEXT("refresh: a stamp-less uasset (only reached when not held)"), ShouldRefreshShotUasset(false, true, FString()));
	TestFalse(TEXT("no refresh: another shot already stamped"), ShouldRefreshShotUasset(false, true, TEXT("rev-old")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneFormatActiveVersionTest,
	"Theatre.SceneFormat.ActiveVersion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneFormatActiveVersionTest::RunTest(const FString&)
{
	using TheatreSceneFormat::ResolveActiveVersion;
	// Lead 2026-11-19: the Python install switches format 3 on and off; the console variable is a kill switch.
	TestEqual(TEXT("theatre_py writes 3: 3"), ResolveActiveVersion(true, 3), 3);
	TestEqual(TEXT("theatre_py writes 2: 2 (the build alone changes nothing)"), ResolveActiveVersion(true, 2), 2);
	TestEqual(TEXT("no answer: 2"), ResolveActiveVersion(true, INDEX_NONE), 2);
	TestEqual(TEXT("kill switch: 2"), ResolveActiveVersion(false, 3), 2);
	TestEqual(TEXT("never above what this build writes"), ResolveActiveVersion(true, 9), TheatreSceneFormat::CurrentVersion);
	TestEqual(TEXT("never below 2"), ResolveActiveVersion(true, 1), 2);
	return true;
}

#endif	  // WITH_DEV_AUTOMATION_TESTS
