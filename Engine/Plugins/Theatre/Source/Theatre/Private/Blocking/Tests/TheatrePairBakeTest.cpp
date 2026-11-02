// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreFightMath.h"
#include "Blocking/TheatreRouteButtons.h"
#include "Blocking/TheatreRouteTiming.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Doc 95 slice C4a (the victim bake): the pure parts the bake reads.
 *    Theatre.Route.Timing.PairIntentNested  ParseMarksJson reads the victim's intent from get_route_take's beat `pair` (nested under
 *                                           "takedown" - what the Route BAKE parses) exactly as from the preview payload's flat `pair`.
 *    Theatre.Fight.Pin.ClipStartRecord      clip_start_seconds = StepToSeconds(play step) round-trips through SecondsToStep over the whole
 *                                           Route range (5 s pre-roll .. last + 15 s), so the attacker (C4b) pins the victim's very step.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Timing.PairIntentNested; Automation RunTests Theatre.Fight.Pin.ClipStartRecord; Quit"
 */

namespace
{
	// No using-directive and unique names: anonymous namespaces merge across a unity blob.
	TArray<TSharedPtr<FJsonValue>> PairBakeTestMarks(const FString& Json)
	{
		TArray<TSharedPtr<FJsonValue>> Out;
		FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Json), Out);
		return Out;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRouteTimingPairIntentNestedTest, "Theatre.Route.Timing.PairIntentNested",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRouteTimingPairIntentNestedTest::RunTest(const FString&)
{
	// get_route_take's beat `pair` (animlib._route_pairs.row): role + "takedown" {kind, direction, entry, variant}, plus read-side keys.
	const FString Nested = TEXT("[{\"name\": \"m001\", \"location\": [0, 0, 0], \"beats\": [")
		TEXT("{\"name\": \"b001\", \"kind\": \"idle\", \"duration_seconds\": 3.0},")
		TEXT("{\"name\": \"b002\", \"kind\": \"paired\", \"variant\": \"takedown_stand_back\", \"pair\": {\"mark\": \"m001\", \"beat\": \"b002\", \"role\": \"victim\",")
		TEXT(" \"takedown\": {\"kind\": \"takedown\", \"direction\": \"back\", \"entry\": \"stand\", \"variant\": \"takedown_stand_back\"},")
		TEXT(" \"leader\": null, \"followed_by\": [], \"clip\": null, \"derived_pose\": null, \"status\": \"ok\", \"problems\": []}}]}]");
	// The preview payload's flat `pair` (querylib._route_solve_preview._payload_pair_intent).
	const FString Flat = TEXT("[{\"name\": \"m001\", \"location\": [0, 0, 0], \"beats\": [")
		TEXT("{\"name\": \"b001\", \"kind\": \"idle\", \"duration_seconds\": 3.0},")
		TEXT("{\"name\": \"b002\", \"kind\": \"paired\", \"pair\": {\"role\": \"victim\", \"kind\": \"takedown\", \"direction\": \"back\", \"entry\": \"stand\",")
		TEXT(" \"variant\": \"takedown_stand_back\"}}]}]");
	for (const FString* Json : { &Nested, &Flat })
	{
		TArray<TheatreRouteTiming::FMarkInput> Marks;
		FString Error;
		const bool bOk = TheatreRouteTiming::ParseMarksJson(PairBakeTestMarks(*Json), Marks, Error);
		const TCHAR* Which = Json == &Nested ? TEXT("nested (bake)") : TEXT("flat (preview)");
		TestTrue(FString::Printf(TEXT("%s: parses"), Which), bOk && Marks.Num() == 1 && Marks[0].Beats.Num() == 2);
		if (!bOk || Marks.Num() != 1 || Marks[0].Beats.Num() != 2)
		{
			continue;
		}
		const TheatreRouteTiming::FBeatInput& B = Marks[0].Beats[1];
		TestEqual(FString::Printf(TEXT("%s: role"), Which), B.PairRole, FString(TEXT("victim")));
		TestEqual(FString::Printf(TEXT("%s: kind"), Which), B.PairKind, FString(TEXT("takedown")));
		TestEqual(FString::Printf(TEXT("%s: direction"), Which), B.PairDirection, FString(TEXT("back")));
		TestEqual(FString::Printf(TEXT("%s: entry"), Which), B.PairEntry, FString(TEXT("stand")));
		TestEqual(FString::Printf(TEXT("%s: variant"), Which), B.PairVariant, FString(TEXT("takedown_stand_back")));
		TestFalse(FString::Printf(TEXT("%s: a victim has no target yaw"), Which), B.PairTargetYawDeg.IsSet());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFightPinClipStartRecordTest, "Theatre.Fight.Pin.ClipStartRecord",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFightPinClipStartRecordTest::RunTest(const FString&)
{
	// The Route bake's step (1 / (24 x 3)); a 30 s shot: pre-roll -5 s .. last + 15 s = 45 s.
	const double Dt = 1.0 / 72.0;
	int32 Bad = 0;
	int32 FirstBad = INDEX_NONE;
	for (int32 Step = -360; Step <= 72 * 45; ++Step)
	{
		// What FinalizeRoute writes (clip_start_seconds, a %.17g double through record_route_bake) and what C4b reads back.
		if (TheatreFight::SecondsToStep(TheatreFight::StepToSeconds(Step, Dt), Dt) != Step)
		{
			FirstBad = FirstBad == INDEX_NONE ? Step : FirstBad;
			++Bad;
		}
	}
	TestEqual(FString::Printf(TEXT("every record step round-trips (first bad %d)"), FirstBad), Bad, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRouteButtonsKeptOnProjectionTest, "Theatre.Route.Buttons.KeptOnProjection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRouteButtonsKeptOnProjectionTest::RunTest(const FString&)
{
	using namespace TheatreRouteButtons;
	// The Play -> Record batch of doc 95 C4b: kept attacker would-be W, snapshot projection O (victim's old record), and the intermediate
	// projection N while the victim's new record is written but not yet playing.
	const FString W = TEXT("sha256:would"), O = TEXT("sha256:old"), N = TEXT("sha256:null-token"), Edited = TEXT("sha256:edited");
	TestTrue(TEXT("would-be shown: keep"), KeptOnProjection(W, W, O, true) == EKeptOnProjection::Keep);
	TestTrue(TEXT("snapshot shown: keep"), KeptOnProjection(O, W, O, true) == EKeptOnProjection::Keep);
	TestTrue(TEXT("a third hash with a basis: ask"), KeptOnProjection(N, W, O, true) == EKeptOnProjection::AskWouldBe);
	TestTrue(TEXT("... the leaders are mid-commit (would-be unchanged): keep"), KeptOnProjection(N, W, O, true, FString(W)) == EKeptOnProjection::Keep);
	TestTrue(TEXT("... the take was edited (would-be moved): drop"), KeptOnProjection(Edited, W, O, true, FString(Edited)) == EKeptOnProjection::Drop);
	TestTrue(TEXT("... the query failed (empty): drop"), KeptOnProjection(N, W, O, true, FString()) == EKeptOnProjection::Drop);
	TestTrue(TEXT("no basis: the old rule (drop on any other hash)"), KeptOnProjection(N, W, FString(), false) == EKeptOnProjection::Drop);
	TestTrue(TEXT("no basis, own hash: keep"), KeptOnProjection(W, W, FString(), false) == EKeptOnProjection::Keep);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
