// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreRouteTiming.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  2026-11-11 (lead): one-mark STANDING takes and the fall's "already down" - the pure parts.
 *    Theatre.Route.Fall.StandingTake        IsStandingTakeBeats / IsStandingTakeJson: a lone START with no beats, in-place beats only (idle,
 *                                           turn with no target, lookAround, perform, fall) or the doc 95 standing victim bakes; a turn
 *                                           toward a target, sitOn / standUp / lookAt / moment keep the refusal; two marks never read standing
 *    Theatre.Route.Fall.AlreadyDownSteps    PlanTake / BuildPlaySteps: a lone START's fall plays (the START is the take's last mark); an
 *                                           already-down fall is ONE Fall step flagged bAlreadyDown, only as the one beat of a lone START
 *                                           (FALL_ALREADY_DOWN_NOT_START elsewhere); untilShotEnd stays GOAL-only; the JSON edge reads /
 *                                           writes `already_down` on a fall only
 *    Theatre.Route.Fall.AlreadyDownStart    AlreadyDownStartStep: -3.0 s on the bake's step grid (72 Hz: step -216), clamped to the first
 *                                           stored pre-roll step when that is shorter, 0 when there is nothing to start in
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Fall; Quit"
 */

namespace
{
	// No using-directive and unique names: anonymous namespaces merge across a unity blob.
	TheatreRouteTiming::FBeatInput RouteStandingTestBeat(const TCHAR* Name, const TCHAR* Kind)
	{
		TheatreRouteTiming::FBeatInput B;
		B.Name = Name;
		B.Kind = Kind;
		return B;
	}

	TheatreRouteTiming::FBeatInput RouteStandingTestIdle(const TCHAR* Name, double Seconds)
	{
		TheatreRouteTiming::FBeatInput B = RouteStandingTestBeat(Name, TEXT("idle"));
		B.DurationSeconds = Seconds;
		return B;
	}

	TheatreRouteTiming::FBeatInput RouteStandingTestFall(const TCHAR* Name, bool bAlreadyDown)
	{
		TheatreRouteTiming::FBeatInput B = RouteStandingTestBeat(Name, TEXT("fall"));
		B.bAlreadyDown = bAlreadyDown;
		return B;
	}

	/** One mark, START (yaw 0), holding Beats. */
	TArray<TheatreRouteTiming::FMarkInput> RouteStandingTestLoneStart(const TArray<TheatreRouteTiming::FBeatInput>& Beats)
	{
		TheatreRouteTiming::FMarkInput Start;
		Start.Name = TEXT("m001");
		Start.ArrivalYawDeg = 0.0;
		Start.Beats = Beats;
		return { Start };
	}

	TheatreRouteTiming::FOptions RouteStandingTestOptions()
	{
		TheatreRouteTiming::FOptions O;
		O.TurnRateDegS = 120.0;
		return O;
	}

	TArray<TSharedPtr<FJsonValue>> RouteStandingTestJson(const FString& Text)
	{
		TArray<TSharedPtr<FJsonValue>> Out;
		FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Text), Out);
		return Out;
	}

	TheatreRouteTiming::FStandingBeat RouteStandingTestShape(const TCHAR* Kind, bool bHasTarget = false)
	{
		TheatreRouteTiming::FStandingBeat B;
		B.Kind = Kind;
		B.bHasTarget = bHasTarget;
		return B;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRouteFallStandingTakeTest, "Theatre.Route.Fall.StandingTake",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRouteFallStandingTakeTest::RunTest(const FString&)
{
	using namespace TheatreRouteTiming;

	// (a) no beats: the character stands on START for the shot.
	TestTrue(TEXT("no beats: standing"), IsStandingTakeBeats({}));
	// (b) in place only.
	TestTrue(TEXT("idle only"), IsStandingTakeBeats({ RouteStandingTestShape(TEXT("idle")) }));
	TestTrue(TEXT("a fall only"), IsStandingTakeBeats({ RouteStandingTestShape(TEXT("fall")) }));
	TestTrue(TEXT("idle, turn (degrees), lookAround, perform, fall"), IsStandingTakeBeats({ RouteStandingTestShape(TEXT("idle")), RouteStandingTestShape(TEXT("turn")),
		RouteStandingTestShape(TEXT("lookAround")), RouteStandingTestShape(TEXT("perform")), RouteStandingTestShape(TEXT("fall")) }));
	for (const TCHAR* Kind : { TEXT("idle"), TEXT("turn"), TEXT("lookAround"), TEXT("perform"), TEXT("fall") })
	{
		TestTrue(FString::Printf(TEXT("%s is an in-place kind"), Kind), IsStandingBeatKind(Kind));
	}
	// (c) the doc 95 standing victim - unchanged, including a turn toward its tied attacker after a get-up.
	TestTrue(TEXT("takedown victim"), IsStandingTakeBeats({ RouteStandingTestShape(TEXT("paired")) }));
	TestTrue(TEXT("idle, takedown"), IsStandingTakeBeats({ RouteStandingTestShape(TEXT("idle")), RouteStandingTestShape(TEXT("paired")) }));
	TestTrue(TEXT("takedown, turn toward the attacker (after a get-up)"), IsStandingTakeBeats({ RouteStandingTestShape(TEXT("paired")), RouteStandingTestShape(TEXT("turn"), true) }));
	TestTrue(TEXT("the victim rule is unchanged"), IsStandingPairBeatKinds({ TEXT("paired") }) && !IsStandingPairBeatKinds({ TEXT("idle") }));
	// The refusals that stay.
	TestFalse(TEXT("a turn toward a target"), IsStandingTakeBeats({ RouteStandingTestShape(TEXT("turn"), true) }));
	TestFalse(TEXT("idle then a turn toward a target"), IsStandingTakeBeats({ RouteStandingTestShape(TEXT("idle")), RouteStandingTestShape(TEXT("turn"), true) }));
	for (const TCHAR* Kind : { TEXT("sitOn"), TEXT("standUp"), TEXT("lookAt"), TEXT("moment"), TEXT("") })
	{
		TestFalse(FString::Printf(TEXT("'%s' keeps the refusal"), Kind), IsStandingTakeBeats({ RouteStandingTestShape(TEXT("idle")), RouteStandingTestShape(Kind) }));
		TestFalse(FString::Printf(TEXT("'%s' is not an in-place kind"), Kind), IsStandingBeatKind(Kind));
	}
	TestFalse(TEXT("takedown then a seat"), IsStandingTakeBeats({ RouteStandingTestShape(TEXT("paired")), RouteStandingTestShape(TEXT("sitOn")) }));

	// The JSON edge (the bake and the preview read this).
	TestTrue(TEXT("json: one mark, no beats key"), IsStandingTakeJson(RouteStandingTestJson(TEXT("[{\"name\":\"m001\"}]"))));
	TestTrue(TEXT("json: one mark, empty beats"), IsStandingTakeJson(RouteStandingTestJson(TEXT("[{\"name\":\"m001\",\"beats\":[]}]"))));
	TestTrue(TEXT("json: idle + turn by degrees + fall"), IsStandingTakeJson(RouteStandingTestJson(TEXT(
		"[{\"name\":\"m001\",\"beats\":[{\"kind\":\"idle\",\"duration_seconds\":1.0},{\"kind\":\"turn\",\"turn_degrees\":90.0,\"target\":null},{\"kind\":\"fall\",\"already_down\":false}]}]"))));
	TestFalse(TEXT("json: a turn toward a target"), IsStandingTakeJson(RouteStandingTestJson(TEXT("[{\"name\":\"m001\",\"beats\":[{\"kind\":\"turn\",\"target\":\"/world/sc_01/chr/manny\"}]}]"))));
	TestTrue(TEXT("json: an empty target is no target"), IsStandingTakeJson(RouteStandingTestJson(TEXT("[{\"name\":\"m001\",\"beats\":[{\"kind\":\"turn\",\"turn_degrees\":45.0,\"target\":\"\"}]}]"))));
	TestFalse(TEXT("json: sitOn"), IsStandingTakeJson(RouteStandingTestJson(TEXT("[{\"name\":\"m001\",\"beats\":[{\"kind\":\"sitOn\"}]}]"))));
	TestTrue(TEXT("json: the takedown victim"), IsStandingTakeJson(RouteStandingTestJson(TEXT("[{\"name\":\"m001\",\"beats\":[{\"kind\":\"idle\"},{\"kind\":\"paired\"}]}]"))));
	TestFalse(TEXT("json: two marks are never standing"), IsStandingTakeJson(RouteStandingTestJson(TEXT("[{\"name\":\"m001\"},{\"name\":\"m002\"}]"))));
	TestFalse(TEXT("json: no marks"), IsStandingTakeJson(RouteStandingTestJson(TEXT("[]"))));
	TestFalse(TEXT("json: a non-object mark"), IsStandingTakeJson(RouteStandingTestJson(TEXT("[1]"))));
	TestFalse(TEXT("json: a non-object beat"), IsStandingTakeJson(RouteStandingTestJson(TEXT("[{\"name\":\"m001\",\"beats\":[3]}]"))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRouteFallAlreadyDownStepsTest, "Theatre.Route.Fall.AlreadyDownSteps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRouteFallAlreadyDownStepsTest::RunTest(const FString&)
{
	using namespace TheatreRouteTiming;
	const FOptions Options = RouteStandingTestOptions();
	TestEqual(TEXT("the lead seconds"), GAlreadyDownLeadSeconds, 3.0);
	TestEqual(TEXT("the code"), FString(GCodeFallAlreadyDownNotStart), FString(TEXT("FALL_ALREADY_DOWN_NOT_START")));

	// Lone START [fall, already down]: the plain fall's plan (open-ended, nothing to the solver), flagged; ONE Fall step flagged.
	{
		const FTakePlan Plan = PlanTake(RouteStandingTestLoneStart({ RouteStandingTestFall(TEXT("b001"), true) }), Options);
		const FMarkPlan& S = Plan.Marks[0];
		TestEqual(TEXT("a lone START reads START"), S.RouteKind, FString(TEXT("START")));
		TestTrue(TEXT("... and is the take's only mark"), S.bOnlyMark);
		const FBeatPlan& F = S.Beats[0];
		TestTrue(TEXT("open-ended"), F.Timing == EBeatTiming::OpenEnded);
		TestTrue(TEXT("flagged already down"), F.bAlreadyDown);
		TestTrue(TEXT("says it in plain words"), F.Reason.Contains(TEXT("already down")) && F.Reason.Contains(TEXT("before the shot")));
		TestEqual(TEXT("nothing to the solver"), F.SolverSeconds, 0.0);
		TestTrue(TEXT("held to the end"), S.bHeldUntilShotEnd);
		TArray<FPlayStep> Steps;
		FString Refusal;
		if (!TestTrue(FString::Printf(TEXT("playable (%s)"), *Refusal), BuildPlaySteps(S, Options.TurnRateDegS, Steps, Refusal)) || !TestEqual(TEXT("one step"), Steps.Num(), 1))
		{
			return false;
		}
		TestTrue(TEXT("a Fall step"), Steps[0].Kind == EPlayStep::Fall);
		TestTrue(TEXT("flagged already down"), Steps[0].bAlreadyDown);
		TestEqual(TEXT("no budget"), Steps[0].BudgetSeconds, 0.0);
		const TSharedRef<FJsonObject> J = BeatPlanToJson(F);
		bool bJson = false;
		TestTrue(TEXT("json: already_down true"), J->TryGetBoolField(TEXT("already_down"), bJson) && bJson);
	}
	// Lone START [fall] (plain): plays too (one-mark standing take), not flagged; the JSON is the plain fall's (no already_down key).
	{
		const FTakePlan Plan = PlanTake(RouteStandingTestLoneStart({ RouteStandingTestFall(TEXT("b001"), false) }), Options);
		TArray<FPlayStep> Steps;
		FString Refusal;
		TestTrue(TEXT("plain fall on a lone START: playable"), BuildPlaySteps(Plan.Marks[0], Options.TurnRateDegS, Steps, Refusal) && Steps.Num() == 1
			&& Steps[0].Kind == EPlayStep::Fall && !Steps[0].bAlreadyDown);
		TestTrue(TEXT("plain reason"), Plan.Marks[0].Beats[0].Reason.Contains(TEXT("falls (ragdoll)")));
		TestFalse(TEXT("json: no already_down key on a plain fall"), BeatPlanToJson(Plan.Marks[0].Beats[0])->HasField(TEXT("already_down")));
	}
	// Lone START [idle 1, fall (plain)]: hold, then the fall.
	{
		const FTakePlan Plan = PlanTake(RouteStandingTestLoneStart({ RouteStandingTestIdle(TEXT("b001"), 1.0), RouteStandingTestFall(TEXT("b002"), false) }), Options);
		TArray<FPlayStep> Steps;
		FString Refusal;
		TestTrue(TEXT("idle then plain fall on a lone START"), BuildPlaySteps(Plan.Marks[0], Options.TurnRateDegS, Steps, Refusal) && Steps.Num() == 2
			&& Steps[0].Kind == EPlayStep::Hold && Steps[1].Kind == EPlayStep::Fall);
	}
	// Lone START [idle 1, fall already down]: refused - something comes before it on START.
	{
		const FTakePlan Plan = PlanTake(RouteStandingTestLoneStart({ RouteStandingTestIdle(TEXT("b001"), 1.0), RouteStandingTestFall(TEXT("b002"), true) }), Options);
		TArray<FPlayStep> Steps;
		FString Refusal;
		TestFalse(TEXT("already down after an idle: refused"), BuildPlaySteps(Plan.Marks[0], Options.TurnRateDegS, Steps, Refusal));
		TestTrue(TEXT("... with the code"), Refusal.Contains(GCodeFallAlreadyDownNotStart) && Refusal.Contains(TEXT("b002")));
		TestEqual(TEXT("... and no steps"), Steps.Num(), 0);
	}
	// START + GOAL [fall already down]: the fall is the last beat of the last mark, but not on a lone START - refused with the code.
	{
		TArray<FMarkInput> Marks = RouteStandingTestLoneStart({});
		FMarkInput Goal;
		Goal.Name = TEXT("m002");
		Goal.ArrivalYawDeg = 90.0;
		Goal.Beats = { RouteStandingTestFall(TEXT("b001"), true) };
		Marks.Add(Goal);
		const FTakePlan Plan = PlanTake(Marks, Options);
		TestFalse(TEXT("two marks: START is not the only mark"), Plan.Marks[0].bOnlyMark);
		TArray<FPlayStep> Steps;
		FString Refusal;
		TestFalse(TEXT("already down on a GOAL: refused"), BuildPlaySteps(Plan.Marks[1], Options.TurnRateDegS, Steps, Refusal));
		TestTrue(TEXT("... with the code"), Refusal.Contains(GCodeFallAlreadyDownNotStart));
		// The plain fall on that GOAL is exactly what it was.
		Marks[1].Beats = { RouteStandingTestFall(TEXT("b001"), false) };
		const FTakePlan Plain = PlanTake(Marks, Options);
		TestTrue(TEXT("plain fall on a GOAL: unchanged"), BuildPlaySteps(Plain.Marks[1], Options.TurnRateDegS, Steps, Refusal) && Steps.Num() == 1 && !Steps[0].bAlreadyDown);
	}
	// START [fall] + GOAL: START is not the last mark - FALL_LAST, as before.
	{
		TArray<FMarkInput> Marks = RouteStandingTestLoneStart({ RouteStandingTestFall(TEXT("b001"), false) });
		FMarkInput Goal;
		Goal.Name = TEXT("m002");
		Marks.Add(Goal);
		const FTakePlan Plan = PlanTake(Marks, Options);
		TArray<FPlayStep> Steps;
		FString Refusal;
		TestFalse(TEXT("a fall on the START of a two-mark take: refused"), BuildPlaySteps(Plan.Marks[0], Options.TurnRateDegS, Steps, Refusal));
		TestTrue(TEXT("... FALL_LAST"), Refusal.Contains(TEXT("FALL_LAST")));
	}
	// untilShotEnd stays GOAL-only: a lone START's untilShotEnd idle is still refused (theatre_py reads it INVALID).
	{
		FBeatInput Until = RouteStandingTestBeat(TEXT("b001"), TEXT("idle"));
		Until.bUntilShotEnd = true;
		const FTakePlan Plan = PlanTake(RouteStandingTestLoneStart({ Until }), Options);
		TArray<FPlayStep> Steps;
		FString Refusal;
		TestFalse(TEXT("untilShotEnd on a lone START: still refused"), BuildPlaySteps(Plan.Marks[0], Options.TurnRateDegS, Steps, Refusal));
	}
	// The JSON edge: already_down is read on a fall only.
	{
		const TArray<TSharedPtr<FJsonValue>> Json = RouteStandingTestJson(TEXT(
			"[{\"name\":\"m001\",\"beats\":[{\"name\":\"b001\",\"kind\":\"idle\",\"duration_seconds\":1.0,\"already_down\":true},{\"name\":\"b002\",\"kind\":\"fall\",\"already_down\":true}]}]"));
		TArray<FMarkInput> Parsed;
		FString Error;
		if (TestTrue(TEXT("parses"), ParseMarksJson(Json, Parsed, Error)) && TestEqual(TEXT("one mark, two beats"), Parsed.Num() == 1 ? Parsed[0].Beats.Num() : -1, 2))
		{
			TestFalse(TEXT("an idle never reads already down"), Parsed[0].Beats[0].bAlreadyDown);
			TestTrue(TEXT("the fall does"), Parsed[0].Beats[1].bAlreadyDown);
		}
		const TArray<TSharedPtr<FJsonValue>> Absent = RouteStandingTestJson(TEXT("[{\"name\":\"m001\",\"beats\":[{\"name\":\"b001\",\"kind\":\"fall\"}]}]"));
		TestTrue(TEXT("absent = a plain fall"), ParseMarksJson(Absent, Parsed, Error) && Parsed.Num() == 1 && !Parsed[0].Beats[0].bAlreadyDown);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRouteFallAlreadyDownStartTest, "Theatre.Route.Fall.AlreadyDownStart",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRouteFallAlreadyDownStartTest::RunTest(const FString&)
{
	using namespace TheatreRouteTiming;
	bool bClamped = true;
	// The bake's grid: 24 fps x 3 substeps = 72 Hz; the stored pre-roll is 5 s = 360 steps.
	const double Dt = 1.0 / 72.0;
	const int32 Step = AlreadyDownStartStep(Dt, 360, bClamped);
	TestEqual(TEXT("-3.0 s = step -216 at 72 Hz"), Step, -216);
	TestFalse(TEXT("not clamped"), bClamped);
	TestTrue(TEXT("exactly -3.0 s"), FMath::IsNearlyEqual(Step * Dt, -3.0, 1e-9));
	// 30 fps x 3 = 90 Hz: step -270.
	TestEqual(TEXT("-3.0 s = step -270 at 90 Hz"), AlreadyDownStartStep(1.0 / 90.0, 450, bClamped), -270);
	// 23.976 fps: rounds to the nearest step - within half a step of -3 s (theatre_py's record floor allows 0.05 s).
	{
		const double NtscDt = 1.0 / (23.976 * 3.0);
		const int32 NtscStep = AlreadyDownStartStep(NtscDt, 360, bClamped);
		TestTrue(TEXT("23.976 fps: within half a step of -3 s"), FMath::Abs(NtscStep * NtscDt + 3.0) <= 0.5 * NtscDt + 1e-12);
		TestTrue(TEXT("23.976 fps: inside the record floor"), NtscStep * NtscDt >= -3.0 - 0.05);
	}
	// A stored pre-roll shorter than 3 s: clamped to its first step, said so.
	TestEqual(TEXT("short stored pre-roll: its first step"), AlreadyDownStartStep(Dt, 100, bClamped), -100);
	TestTrue(TEXT("... clamped"), bClamped);
	// Exactly 3 s stored: not clamped.
	TestEqual(TEXT("3 s stored: -216"), AlreadyDownStartStep(Dt, 216, bClamped), -216);
	TestFalse(TEXT("... not clamped"), bClamped);
	// Nothing to start in.
	TestEqual(TEXT("no step length: 0"), AlreadyDownStartStep(0.0, 360, bClamped), 0);
	TestFalse(TEXT("... not clamped"), bClamped);
	TestEqual(TEXT("no stored pre-roll: 0"), AlreadyDownStartStep(Dt, 0, bClamped), 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
