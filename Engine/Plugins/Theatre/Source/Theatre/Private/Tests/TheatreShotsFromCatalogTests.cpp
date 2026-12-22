// Copyright Mihira Visual Labs Pvt Ltd.

// Doc 136 section 5: the pure parts of creating a scene's shots from the warehouse catalog - the plan JSON
// (stagelib.plan_shots_from_catalog, doc 136 section 4), the frame layout through the timeline's Add Shot conversion,
// the prompt text, the per-scene key and the catalog id riding only on the new shot's CreateRecord step. No UObject, no
// USD, no Python. theatre_py's side: tests/test_plan_shots_from_catalog.py, tests/test_shot_records.py (catalog id).

#include "Systems/TheatreShotsFromCatalog.h"
#include "Usd/TheatreSceneDataSave.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

namespace TheatreShotsFromCatalogTests
{
	using namespace TheatreShotsFromCatalog;

	const TCHAR* U1 = TEXT("0b6c3e0e-9a51-4c8e-9f3c-2d1a7e5b4c11");
	const TCHAR* U2 = TEXT("1c7d4f1f-0b62-4d9f-8a4d-3e2b8f6c5d22");
	const TCHAR* U3 = TEXT("2d8e5a2a-1c73-4ea0-9b5e-4f3c9a7d6e33");

	FString ShotJson(const FString& Name, const FString& Uuid, const FString& Frames, const FString& Seconds = TEXT("3.0"),
		const FString& Source = TEXT("default"))
	{
		return FString::Printf(TEXT("{\"name\": \"%s\", \"uuid\": \"%s\", \"seconds\": %s, \"frames\": %s, \"seconds_source\": \"%s\", ")
			TEXT("\"intent\": {\"shot_type\": null, \"shot_size\": \"MS\", \"camera_angle\": null, \"action\": \"x\", \"dialogue\": null}}"),
			*Name, *Uuid, *Seconds, *Frames, *Source);
	}

	FString PlanJson(const TArray<FString>& Shots, const FString& Fps = TEXT("24.0"))
	{
		return FString::Printf(TEXT("{\"sequence\": {\"id\": \"%s\", \"scene_number\": 118, \"location\": \"INT. HALL - NIGHT 116\"}, ")
			TEXT("\"fps\": %s, \"shots\": [%s]}"), U3, *Fps, *FString::Join(Shots, TEXT(", ")));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreShotsFromCatalogParseTest,
	"Theatre.Shots.FromCatalog.ParsePlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreShotsFromCatalogParseTest::RunTest(const FString& Parameters)
{
	using namespace TheatreShotsFromCatalogTests;

	FPlan Plan;
	FString Error;
	const FString Json = PlanJson({
		ShotJson(TEXT("sh010"), FString(U1).ToUpper(), TEXT("72")),
		ShotJson(TEXT("sh020"), U2, TEXT("108"), TEXT("4.5"), TEXT("estimate"))});
	TestTrue(TEXT("a section 4 plan parses"), ParsePlan(Json, Plan, Error));
	TestEqual(TEXT("no error"), Error, FString());
	TestEqual(TEXT("sequence id"), Plan.SequenceId, FString(U3));
	TestEqual(TEXT("location"), Plan.Location, FString(TEXT("INT. HALL - NIGHT 116")));
	TestEqual(TEXT("fps"), Plan.Fps, 24.0);
	if (TestEqual(TEXT("two shots"), Plan.Shots.Num(), 2))
	{
		TestEqual(TEXT("plan order kept"), Plan.Shots[0].Name, FString(TEXT("sh010")));
		TestEqual(TEXT("uuid lower-cased"), Plan.Shots[0].Uuid, FString(U1));
		TestEqual(TEXT("frames"), Plan.Shots[0].Frames, 72);
		TestEqual(TEXT("default source"), Plan.Shots[0].SecondsSource, FString(TEXT("default")));
		TestEqual(TEXT("second shot"), Plan.Shots[1].Name, FString(TEXT("sh020")));
		TestEqual(TEXT("second frames"), Plan.Shots[1].Frames, 108);
		TestEqual(TEXT("second seconds"), Plan.Shots[1].Seconds, 4.5);
	}
	TestEqual(TEXT("total seconds = frames / fps"), Plan.TotalSeconds(), 7.5);

	FPlan NoFps;
	TestTrue(TEXT("no fps parses"), ParsePlan(TEXT("{\"sequence\": {\"id\": null}, \"shots\": []}"), NoFps, Error));
	TestEqual(TEXT("fps defaults to 24"), NoFps.Fps, 24.0);
	TestEqual(TEXT("an empty plan has no shots"), NoFps.Shots.Num(), 0);
	TestEqual(TEXT("a null sequence id reads empty"), NoFps.SequenceId, FString());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreShotsFromCatalogRefusalsTest,
	"Theatre.Shots.FromCatalog.ParseRefusals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreShotsFromCatalogRefusalsTest::RunTest(const FString& Parameters)
{
	using namespace TheatreShotsFromCatalogTests;

	auto Refused = [this](const TCHAR* What, const FString& Json, const TCHAR* Expect)
	{
		FPlan Plan;
		FString Error;
		const bool bParsed = ParsePlan(Json, Plan, Error);
		TestFalse(FString::Printf(TEXT("%s is refused"), What), bParsed);
		TestTrue(FString::Printf(TEXT("%s says why (\"%s\")"), What, *Error), Error.Contains(Expect));
		TestEqual(FString::Printf(TEXT("%s leaves no shots"), What), Plan.Shots.Num(), 0);
	};
	Refused(TEXT("not JSON"), TEXT("Traceback ..."), TEXT("not a JSON object"));
	Refused(TEXT("a list"), TEXT("[1, 2]"), TEXT("not a JSON object"));
	Refused(TEXT("no shots list"), TEXT("{\"sequence\": {}}"), TEXT("no \"shots\""));
	Refused(TEXT("a shot that is not an object"), PlanJson({TEXT("3")}), TEXT("shots[0] is not an object"));
	Refused(TEXT("no name"), PlanJson({ShotJson(TEXT(""), U1, TEXT("72"))}), TEXT("has no name"));
	Refused(TEXT("a name that is not a shot name"), PlanJson({ShotJson(TEXT("10sh"), U1, TEXT("72"))}), TEXT("not a shot name"));
	Refused(TEXT("a repeated name"), PlanJson({ShotJson(TEXT("sh010"), U1, TEXT("72")), ShotJson(TEXT("SH010"), U2, TEXT("72"))}),
		TEXT("planned twice"));
	Refused(TEXT("a repeated uuid"), PlanJson({ShotJson(TEXT("sh010"), U1, TEXT("72")), ShotJson(TEXT("sh020"), FString(U1).ToUpper(), TEXT("72"))}),
		TEXT("planned twice"));
	Refused(TEXT("a uuid that is not one"), PlanJson({ShotJson(TEXT("sh010"), TEXT("sc050"), TEXT("72"))}), TEXT("no catalog uuid"));
	Refused(TEXT("one frame"), PlanJson({ShotJson(TEXT("sh010"), U1, TEXT("1"))}), TEXT("at least 2"));
	Refused(TEXT("zero frames"), PlanJson({ShotJson(TEXT("sh010"), U1, TEXT("0"))}), TEXT("at least 2"));
	Refused(TEXT("fractional frames"), PlanJson({ShotJson(TEXT("sh010"), U1, TEXT("72.5"))}), TEXT("whole number of frames"));
	Refused(TEXT("no frames"), PlanJson({TEXT("{\"name\": \"sh010\", \"uuid\": \"0b6c3e0e-9a51-4c8e-9f3c-2d1a7e5b4c11\"}")}),
		TEXT("whole number of frames"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreShotsFromCatalogFrameLayoutTest,
	"Theatre.Shots.FromCatalog.FrameLayout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreShotsFromCatalogFrameLayoutTest::RunTest(const FString& Parameters)
{
	using namespace TheatreShotsFromCatalog;

	// A planned shot of N frames is N frames on the timeline (both ends included): 1001 .. 1000 + N in USD. Through
	// DraftAddShot's own seconds rule at every rate the timeline might run at.
	for (const float Fps : {24.f, 23.976f, 25.f, 29.97f, 30.f, 48.f, 60.f})
	{
		bool bAllExact = true;
		for (int32 Frames = 2; Frames <= 200000; Frames += (Frames < 500 ? 1 : 97))
		{
			if (DraftFramesForSeconds(DraftSecondsForFrames(Frames, Fps), Fps) != Frames)
			{
				AddError(FString::Printf(TEXT("%d frames at %.3f fps came back as %d"), Frames, Fps,
					DraftFramesForSeconds(DraftSecondsForFrames(Frames, Fps), Fps)));
				bAllExact = false;
				break;
			}
		}
		TestTrue(FString::Printf(TEXT("every length round-trips at %.3f fps"), Fps), bAllExact);
	}
	// The 3 s default at 24 fps: 72 frames, USD 1001..1072 (create_shot's own default 1001..1120 is 120 frames).
	TestEqual(TEXT("3 s at 24 fps"), DraftFramesForSeconds(DraftSecondsForFrames(72, 24.f), 24.f), 72);
	TestEqual(TEXT("72 frames = 71 / 24 s"), DraftSecondsForFrames(72, 24.f), 71.f / 24.f);
	TestEqual(TEXT("an unset rate reads as 24"), DraftSecondsForFrames(25, 0.f), 1.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreShotsFromCatalogPromptTest,
	"Theatre.Shots.FromCatalog.PromptAndSceneKey",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreShotsFromCatalogPromptTest::RunTest(const FString& Parameters)
{
	using namespace TheatreShotsFromCatalogTests;

	FPlan Plan;
	FString Error;
	TestTrue(TEXT("parses"), ParsePlan(PlanJson({ShotJson(TEXT("sh010"), U1, TEXT("72")), ShotJson(TEXT("sh020"), U2, TEXT("108"))}), Plan, Error));
	TestEqual(TEXT("prompt"), PromptText(Plan).ToString(),
		FString(TEXT("The script has 2 shots for this scene (about 7.5 s). Create them?")));

	FPlan One;
	TestTrue(TEXT("parses one"), ParsePlan(PlanJson({ShotJson(TEXT("sh010"), U1, TEXT("72"))}), One, Error));
	TestEqual(TEXT("singular"), PromptText(One).ToString(), FString(TEXT("The script has 1 shot for this scene (about 3 s). Create them?")));

	FPlan Long;
	TArray<FString> Shots;
	for (int32 Index = 0; Index < 10; ++Index)
	{
		const FString Uuid = FString::Printf(TEXT("0b6c3e0e-9a51-4c8e-9f3c-%012d"), Index);
		Shots.Add(ShotJson(FString::Printf(TEXT("sh%03d"), (Index + 1) * 10), Uuid, TEXT("100")));
	}
	TestTrue(TEXT("parses ten"), ParsePlan(PlanJson(Shots), Long, Error));
	TestEqual(TEXT("10 s and over: whole seconds"), PromptText(Long).ToString(),
		FString(TEXT("The script has 10 shots for this scene (about 42 s). Create them?")));

	TestEqual(TEXT("scene key: the sequence folder, case-folded"), SceneKey(TEXT("C:\\Projects\\hem\\sequences\\SC_02\\SC_02_scene.usda")),
		FString(TEXT("c:/projects/hem/sequences/sc_02")));
	TestEqual(TEXT("same scene, other spelling"), SceneKey(TEXT("c:/projects/hem/sequences/sc_02/sc_02_scene.usda")),
		SceneKey(TEXT("C:\\Projects\\hem\\sequences\\SC_02\\SC_02_scene.usda")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreShotsFromCatalogRecordStepTest,
	"Theatre.Shots.FromCatalog.RecordStep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreShotsFromCatalogRecordStepTest::RunTest(const FString& Parameters)
{
	using namespace TheatreSceneData;
	using namespace TheatreShotsFromCatalogTests;

	auto NewShot = [](const FString& Name, const FString& CatalogId)
	{
		FDraftShot Out;
		Out.Name = Name;
		Out.Kind = EDraftShotKind::New;
		Out.FrameCount = 72;
		Out.ActiveCamera = TEXT("/world/sc_02/cameras/cam_a");
		Out.CatalogShotId = CatalogId;
		return Out;
	};
	// An empty scene: the catalog's two shots, then a manual one in the same draft.
	const FShotStructurePlan Plan = PlanShotStructureApply({}, {NewShot(TEXT("sh010"), U1), NewShot(TEXT("sh020"), U2), NewShot(TEXT("shX"), FString())});
	TestTrue(TEXT("not refused"), Plan.Refused.IsEmpty());
	TestTrue(TEXT("playlist in plan order"), Plan.Playlist == TArray<FString>({TEXT("sh010"), TEXT("sh020"), TEXT("shX")}));
	TestEqual(TEXT("nothing after the commit"), Plan.AfterCommit.Num(), 0);

	TMap<FString, FString> RecordIds;
	for (const FShotStep& Step : Plan.BeforeCommit)
	{
		if (Step.Kind == EShotStepKind::CreateRecord)
		{
			RecordIds.Add(Step.Shot, Step.CatalogShotId);
		}
		else
		{
			TestTrue(FString::Printf(TEXT("\"%s\" carries no catalog id"), *Step.ToString()), Step.CatalogShotId.IsEmpty());
		}
		if (Step.Kind == EShotStepKind::CreateShotFiles)
		{
			TestEqual(FString::Printf(TEXT("%s files are its 72 frames"), *Step.Shot), Step.ToFrames, 72);
		}
	}
	TestEqual(TEXT("three records"), RecordIds.Num(), 3);
	TestEqual(TEXT("sh010's record carries its uuid"), RecordIds.FindRef(TEXT("sh010")), FString(U1));
	TestEqual(TEXT("sh020's record carries its uuid"), RecordIds.FindRef(TEXT("sh020")), FString(U2));
	TestEqual(TEXT("a manual shot's record carries none"), RecordIds.FindRef(TEXT("shX")), FString());

	FShotStep Manual;
	Manual.Kind = EShotStepKind::CreateRecord;
	Manual.Shot = TEXT("shX");
	TestEqual(TEXT("a manual record's step reads as before"), Manual.ToString(), FString(TEXT("create record shX")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreShotsFromCatalogPollTest,
	"Theatre.Shots.FromCatalog.PollAnswer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreShotsFromCatalogPollTest::RunTest(const FString& Parameters)
{
	using namespace TheatreShotsFromCatalogTests;

	FPollResult Poll;
	FString Error;

	TestTrue(TEXT("idle parses"), ParsePollText(TEXT("{\"state\": \"idle\", \"plan\": null, \"error\": null, \"seconds\": 0.0}"), Poll, Error));
	TestTrue(TEXT("idle"), Poll.State == EPollState::Idle);

	TestTrue(TEXT("running parses"), ParsePollText(TEXT("{\"state\": \"running\", \"plan\": null, \"error\": null, \"seconds\": 1.25}"), Poll, Error));
	TestTrue(TEXT("running"), Poll.State == EPollState::Running);
	TestEqual(TEXT("elapsed"), Poll.Seconds, 1.25);

	const FString Done = FString::Printf(TEXT("{\"state\": \"done\", \"plan\": %s, \"error\": null, \"seconds\": 3.4}"),
		*PlanJson({ShotJson(TEXT("sh010"), U1, TEXT("72")), ShotJson(TEXT("sh020"), U2, TEXT("48"))}));
	TestTrue(TEXT("done parses"), ParsePollText(Done, Poll, Error));
	TestTrue(TEXT("done"), Poll.State == EPollState::Done);
	TestEqual(TEXT("python seconds"), Poll.Seconds, 3.4);
	if (TestEqual(TEXT("the plan came through ParsePlan"), Poll.Plan.Shots.Num(), 2))
	{
		TestEqual(TEXT("first name"), Poll.Plan.Shots[0].Name, FString(TEXT("sh010")));
		TestEqual(TEXT("second frames"), Poll.Plan.Shots[1].Frames, 48);
		TestEqual(TEXT("uuid"), Poll.Plan.Shots[0].Uuid, FString(U1));
	}
	TestEqual(TEXT("fps"), Poll.Plan.Fps, 24.0);

	TestTrue(TEXT("an empty plan is a Done with no shots"),
		ParsePollText(TEXT("{\"state\": \"done\", \"plan\": {\"sequence\": {\"id\": null}, \"shots\": []}, \"error\": null, \"seconds\": 0.5}"), Poll, Error));
	TestEqual(TEXT("no shots"), Poll.Plan.Shots.Num(), 0);

	TestTrue(TEXT("error parses"), ParsePollText(TEXT("{\"state\": \"error\", \"plan\": null, \"error\": \"warehouse: nope\", \"seconds\": 2.0}"), Poll, Error));
	TestTrue(TEXT("error"), Poll.State == EPollState::Error);
	TestEqual(TEXT("error text"), Poll.Error, FString(TEXT("warehouse: nope")));

	// Refusals: the caller shows these as a failed plan, never as a plan.
	TestFalse(TEXT("not JSON"), ParsePollText(TEXT("nope"), Poll, Error));
	TestFalse(TEXT("no state"), ParsePollText(TEXT("{\"plan\": null}"), Poll, Error));
	TestFalse(TEXT("unknown state"), ParsePollText(TEXT("{\"state\": \"paused\"}"), Poll, Error));
	TestFalse(TEXT("done without a plan"), ParsePollText(TEXT("{\"state\": \"done\", \"plan\": null}"), Poll, Error));
	TestFalse(TEXT("done with a plan ParsePlan refuses (1 frame)"),
		ParsePollText(FString::Printf(TEXT("{\"state\": \"done\", \"plan\": %s}"), *PlanJson({ShotJson(TEXT("sh010"), U1, TEXT("1"))})), Poll, Error));
	TestTrue(TEXT("and says why"), Error.Contains(TEXT("at least 2")));
	return true;
}

#endif	  // WITH_DEV_AUTOMATION_TESTS
