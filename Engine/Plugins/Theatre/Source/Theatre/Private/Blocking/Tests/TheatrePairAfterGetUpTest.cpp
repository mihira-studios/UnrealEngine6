// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreFightMath.h"
#include "Blocking/TheatreFightPairs.h"
#include "Blocking/TheatreRouteTiming.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Doc 95 "As built (beats after a get-up)" (2026-10-26): the pure parts of the beats that follow a victim's get-up.
 *    Theatre.Route.Timing.AfterGetUp.Plan      PlanTake: the beats after a getsUp victim takedown on the LAST mark are flagged, their
 *                                              offsets / facing unknown, and they feed the solver NOTHING (the takedown never moves);
 *                                              a stays-down takedown / an attacker / a middle mark plan exactly as before
 *    Theatre.Route.Timing.AfterGetUp.Steps     BuildPlaySteps stops at them (a kind that may not follow a get-up is refused);
 *                                              BuildAfterGetUpSteps plans them from the stood-up yaw (relative turn from there, a target
 *                                              turn the SHORT way onto its resolved yaw), beat indices into the whole mark
 *    Theatre.Route.Timing.AfterGetUp.Shape     IsAfterGetUpKind / IsStandingPairBeatKinds / ParseMarksJson (target, followed_by prims)
 *    Theatre.Fight.AfterGetUp.Math             ComposeRootMotion (the engine's root-motion mapping through the -90 deg sim mesh),
 *                                              YawToward, AfterGetUpHoldsSettle
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Timing.AfterGetUp; Automation RunTests Theatre.Fight.AfterGetUp; Quit"
 */

namespace
{
	// No using-directive and unique names: anonymous namespaces merge across a unity blob.
	TheatreRouteTiming::FBeatInput AfterGetUpTestBeat(const TCHAR* Name, const TCHAR* Kind)
	{
		TheatreRouteTiming::FBeatInput B;
		B.Name = Name;
		B.Kind = Kind;
		return B;
	}

	TheatreRouteTiming::FBeatInput AfterGetUpTestTakedown(bool bGetsUp, const TCHAR* Role = TEXT("victim"))
	{
		TheatreRouteTiming::FBeatInput B = AfterGetUpTestBeat(TEXT("b004"), TEXT("paired"));
		B.PairRole = Role;
		B.PairKind = TEXT("takedown");
		B.PairDirection = TEXT("back");
		B.PairEntry = TEXT("stand");
		B.PairAfter = bGetsUp ? TEXT("getsUp") : TEXT("");
		return B;
	}

	/** A pair resolver that always finds a 2 s clip (the plan's facts; no asset). */
	TheatreRouteTiming::FOptions AfterGetUpTestOptions()
	{
		TheatreRouteTiming::FOptions O;
		O.TurnRateDegS = 90.0;
		O.ResolvePairClip = [](const TheatreRouteTiming::FBeatInput&, TheatreRouteTiming::FPairBeatClip& Out, FString&)
		{
			Out.ClipId = TEXT("fx_test");
			Out.ObjectPath = TEXT("/Game/Test/AM_Takedown_V.AM_Takedown_V");
			Out.Seconds = 2.0;
			Out.RagdollSeconds = 0.8;
			return true;
		};
		return O;
	}

	/** START (yaw 0) + m002 holding [takedown, turn +90, idle 1 s]. */
	TArray<TheatreRouteTiming::FMarkInput> AfterGetUpTestMarks(bool bGetsUp, const TCHAR* Role = TEXT("victim"))
	{
		TheatreRouteTiming::FMarkInput Start;
		Start.Name = TEXT("m001");
		Start.ArrivalYawDeg = 0.0;
		TheatreRouteTiming::FMarkInput Goal;
		Goal.Name = TEXT("m002");
		Goal.ArrivalYawDeg = 90.0;
		Goal.Beats.Add(AfterGetUpTestTakedown(bGetsUp, Role));
		TheatreRouteTiming::FBeatInput Turn = AfterGetUpTestBeat(TEXT("b005"), TEXT("turn"));
		Turn.TurnDegrees = 90.0;
		Goal.Beats.Add(Turn);
		TheatreRouteTiming::FBeatInput Idle = AfterGetUpTestBeat(TEXT("b006"), TEXT("idle"));
		Idle.DurationSeconds = 1.0;
		Goal.Beats.Add(Idle);
		return { Start, Goal };
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRouteTimingAfterGetUpPlanTest, "Theatre.Route.Timing.AfterGetUp.Plan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRouteTimingAfterGetUpPlanTest::RunTest(const FString&)
{
	using namespace TheatreRouteTiming;
	const FOptions Options = AfterGetUpTestOptions();

	const FTakePlan Up = PlanTake(AfterGetUpTestMarks(true), Options);
	const FMarkPlan& M = Up.Marks[1];
	TestEqual(TEXT("getsUp: the beats after it start at index 1"), M.AfterGetUpFrom, 1);
	TestFalse(TEXT("the takedown is not one of them"), M.Beats[0].bAfterGetUp);
	TestTrue(TEXT("the turn and the idle are"), M.Beats[1].bAfterGetUp && M.Beats[2].bAfterGetUp);
	TestFalse(TEXT("their offsets are unknown (the get-up's end is a bake fact)"), M.Beats[1].OffsetSeconds.IsSet() || M.Beats[2].OffsetSeconds.IsSet());
	TestFalse(TEXT("the facing after the get-up is unknown"), M.Beats[1].FacingYawAfterDeg.IsSet() || M.DepartureYawDeg.IsSet());
	TestTrue(TEXT("a relative turn still has its own length"), M.Beats[1].DurationSeconds.IsSet() && FMath::IsNearlyEqual(*M.Beats[1].DurationSeconds, 1.0));
	TestTrue(TEXT("they feed the solver nothing"), M.Beats[1].SolverSeconds == 0.0 && M.Beats[2].SolverSeconds == 0.0);
	TestTrue(TEXT("the mark's hold is the takedown's alone"), FMath::IsNearlyEqual(M.HoldSeconds, 2.0) && FMath::IsNearlyZero(M.NetTurnDeg));
	TestTrue(TEXT("the reason says after the get-up"), M.Beats[1].Reason.Contains(TEXT("after the get-up")));

	// Stays down / an attacker: planned exactly as before (no flag, the turn in the hold and the net turn).
	for (const bool bAttacker : { false, true })
	{
		const FTakePlan Down = PlanTake(AfterGetUpTestMarks(bAttacker, bAttacker ? TEXT("attacker") : TEXT("victim")), Options);
		const FMarkPlan& D = Down.Marks[1];
		const TCHAR* Who = bAttacker ? TEXT("attacker getsUp field") : TEXT("stays down");
		TestEqual(FString::Printf(TEXT("%s: nothing after a get-up"), Who), D.AfterGetUpFrom, static_cast<int32>(INDEX_NONE));
		TestFalse(FString::Printf(TEXT("%s: no flag"), Who), D.Beats[1].bAfterGetUp);
		TestTrue(FString::Printf(TEXT("%s: the turn counts in the net turn"), Who), FMath::IsNearlyEqual(D.NetTurnDeg, 90.0) || !D.bNetTurnKnown);
	}

	// A getsUp takedown on a MIDDLE mark: not the last mark - planned as before (the bake / validity refuse it, PAIR_NOT_LAST).
	TArray<FMarkInput> Middle = AfterGetUpTestMarks(true);
	FMarkInput Last;
	Last.Name = TEXT("m003");
	Middle.Add(Last);
	TestEqual(TEXT("middle mark: nothing after a get-up"), PlanTake(Middle, Options).Marks[1].AfterGetUpFrom, static_cast<int32>(INDEX_NONE));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRouteTimingAfterGetUpStepsTest, "Theatre.Route.Timing.AfterGetUp.Steps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRouteTimingAfterGetUpStepsTest::RunTest(const FString&)
{
	using namespace TheatreRouteTiming;
	const FOptions Options = AfterGetUpTestOptions();

	// The main queue stops at the takedown.
	{
		const FTakePlan Up = PlanTake(AfterGetUpTestMarks(true), Options);
		TArray<FPlayStep> Steps;
		FString Refusal;
		TestTrue(TEXT("the queue builds"), BuildPlaySteps(Up.Marks[1], Options.TurnRateDegS, Steps, Refusal));
		TestTrue(TEXT("... with the takedown clip only"), Steps.Num() == 1 && Steps[0].Kind == EPlayStep::PairedMontage);
	}
	// A kind that may not follow a get-up is refused there, in the get-up's words.
	{
		TArray<FMarkInput> Marks = AfterGetUpTestMarks(true);
		Marks[1].Beats.Add(AfterGetUpTestBeat(TEXT("b007"), TEXT("sitOn")));
		TArray<FPlayStep> Steps;
		FString Refusal;
		TestFalse(TEXT("sitOn after a get-up: refused"), BuildPlaySteps(PlanTake(Marks, Options).Marks[1], Options.TurnRateDegS, Steps, Refusal));
		TestTrue(TEXT("... saying so"), Refusal.Contains(TEXT("after a get-up only turn / idle / look around")));
	}
	// From the stood-up yaw: relative +90 from 30 -> 120; a target turn resolved to -150 turns the SHORT way (+90) -> -150; the idle holds.
	{
		FMarkInput Mark = AfterGetUpTestMarks(true)[1];
		FBeatInput Face = AfterGetUpTestBeat(TEXT("b007"), TEXT("turn"));
		Face.bAbsoluteTurn = true;
		Face.Target = TEXT("/world/sc_02/chr/trailer_1");
		Mark.Beats.Insert(Face, 2); // [takedown, turn +90, face, idle]
		TArray<FPlayStep> Steps;
		FString Refusal;
		TestFalse(TEXT("a target turn with no yaw resolved: refused"), BuildAfterGetUpSteps(Mark, 1, 30.0, Options, Steps, Refusal));
		Mark.Beats[2].FaceYawDeg = -150.0;
		if (!TestTrue(FString::Printf(TEXT("the beats after the get-up build (%s)"), *Refusal), BuildAfterGetUpSteps(Mark, 1, 30.0, Options, Steps, Refusal)))
		{
			return false;
		}
		if (!TestEqual(TEXT("turn, turn, hold"), Steps.Num(), 3))
		{
			return false;
		}
		TestTrue(TEXT("relative turn from the stood-up yaw"), Steps[0].Kind == EPlayStep::Turn && FMath::IsNearlyEqual(Steps[0].TargetYawDeg, 120.0) && Steps[0].BeatIndex == 1);
		TestTrue(TEXT("target turn: the short way onto its yaw"), Steps[1].Kind == EPlayStep::Turn && FMath::IsNearlyEqual(FMath::UnwindDegrees(Steps[1].TargetYawDeg), -150.0)
			&& FMath::IsNearlyEqual(Steps[1].TurnDeg, 90.0) && Steps[1].BeatIndex == 2);
		TestTrue(TEXT("the idle holds 1 s"), Steps[2].Kind == EPlayStep::Hold && FMath::IsNearlyEqual(Steps[2].BudgetSeconds, 1.0) && Steps[2].BeatIndex == 3);

		Mark.Beats.Add(AfterGetUpTestBeat(TEXT("b009"), TEXT("fall")));
		TestFalse(TEXT("a fall after the get-up: refused"), BuildAfterGetUpSteps(Mark, 1, 30.0, Options, Steps, Refusal));
		TestTrue(TEXT("... in the get-up's words"), Refusal.Contains(TEXT("PAIR_NOT_LAST")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRouteTimingAfterGetUpShapeTest, "Theatre.Route.Timing.AfterGetUp.Shape",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRouteTimingAfterGetUpShapeTest::RunTest(const FString&)
{
	using namespace TheatreRouteTiming;
	TestTrue(TEXT("turn / idle / lookAround"), IsAfterGetUpKind(TEXT("turn")) && IsAfterGetUpKind(TEXT("idle")) && IsAfterGetUpKind(TEXT("lookAround")));
	TestFalse(TEXT("nothing else"), IsAfterGetUpKind(TEXT("sitOn")) || IsAfterGetUpKind(TEXT("paired")) || IsAfterGetUpKind(TEXT("fall")) || IsAfterGetUpKind(TEXT("lookat")));

	TestTrue(TEXT("[paired]"), IsStandingPairBeatKinds({ TEXT("paired") }));
	TestTrue(TEXT("[idle, paired, turn, lookAround]"), IsStandingPairBeatKinds({ TEXT("idle"), TEXT("paired"), TEXT("turn"), TEXT("lookAround") }));
	TestFalse(TEXT("[paired, sitOn]"), IsStandingPairBeatKinds({ TEXT("paired"), TEXT("sitOn") }));
	TestFalse(TEXT("[turn]"), IsStandingPairBeatKinds({ TEXT("turn") }));
	TestFalse(TEXT("[]"), IsStandingPairBeatKinds({}));

	TArray<TSharedPtr<FJsonValue>> Values;
	FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(TEXT("[{\"name\": \"m002\", \"beats\": [")
		TEXT("{\"name\": \"b004\", \"kind\": \"paired\", \"pair\": {\"role\": \"victim\", \"takedown\": {\"kind\": \"takedown\", \"direction\": \"back\", \"entry\": \"stand\", \"after\": \"getsUp\"},")
		TEXT(" \"followed_by\": [{\"take_id\": \"t\", \"prim_path\": \"/world/sc_02/chr/trailer_1\", \"character\": \"trailer_1\"}]}},")
		TEXT("{\"name\": \"b005\", \"kind\": \"turn\", \"target\": \"/world/sc_02/chr/trailer_1\"}]}]")), Values);
	TArray<FMarkInput> Marks;
	FString Error;
	if (!TestTrue(FString::Printf(TEXT("parses (%s)"), *Error), ParseMarksJson(Values, Marks, Error) && Marks.Num() == 1 && Marks[0].Beats.Num() == 2))
	{
		return false;
	}
	TestTrue(TEXT("the victim's attackers"), Marks[0].Beats[0].PairFollowerPrims == TArray<FString>{ TEXT("/world/sc_02/chr/trailer_1") });
	TestEqual(TEXT("the turn's target"), Marks[0].Beats[1].Target, FString(TEXT("/world/sc_02/chr/trailer_1")));
	TestTrue(TEXT("a target turn is absolute"), Marks[0].Beats[1].bAbsoluteTurn);
	TestEqual(TEXT("the beats after the get-up start at 1"), FindAfterGetUpFrom(Marks[0]), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFightAfterGetUpMathTest, "Theatre.Fight.AfterGetUp.Math",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFightAfterGetUpMathTest::RunTest(const FString&)
{
	// The proxy's sim mesh is yawed -90 (TheatreCharacterProxy): the clip's component +Y is the actor's forward (+X).
	const FTransform MeshToActor(FRotator(0.0, -90.0, 0.0), FVector(0.0, 0.0, -90.0));
	TheatreFight::FContactPose Start;
	Start.FeetCm = FVector(10.0, 20.0, 15.0);
	Start.YawDeg = 90.0; // facing world +Y
	const FTransform Forward100Turn30(FRotator(0.0, 30.0, 0.0), FVector(0.0, 100.0, 0.0));
	const TheatreFight::FContactPose End = TheatreFight::ComposeRootMotion(Start, Forward100Turn30, MeshToActor);
	TestTrue(TEXT("100 cm forward of a +Y-facing start = +Y in the world"), End.FeetCm.Equals(FVector(10.0, 120.0, 15.0), 1e-3));
	TestTrue(TEXT("the clip's 30 deg turn adds to the yaw"), FMath::IsNearlyEqual(End.YawDeg, 120.0, 1e-3));
	const TheatreFight::FContactPose Still = TheatreFight::ComposeRootMotion(Start, FTransform::Identity, MeshToActor);
	TestTrue(TEXT("no root motion: where it started"), Still.FeetCm.Equals(Start.FeetCm, 1e-6) && FMath::IsNearlyEqual(Still.YawDeg, 90.0, 1e-6));

	const TOptional<double> East = TheatreFight::YawToward(FVector(0.0, 0.0, 0.0), FVector(100.0, 0.0, 50.0));
	const TOptional<double> South = TheatreFight::YawToward(FVector(0.0, 0.0, 0.0), FVector(0.0, -100.0, 0.0));
	TestTrue(TEXT("toward +X = 0"), East.IsSet() && FMath::IsNearlyZero(*East, 1e-9));
	TestTrue(TEXT("toward -Y = -90"), South.IsSet() && FMath::IsNearlyEqual(*South, -90.0, 1e-9));
	TestFalse(TEXT("on the spot: no direction"), TheatreFight::YawToward(FVector(1.0, 1.0, 0.0), FVector(1.5, 1.2, 9.0)).IsSet());

	using TheatreFightPairs::AfterGetUpHoldsSettle;
	TestFalse(TEXT("no beats after: never held"), AfterGetUpHoldsSettle(false, true, false, false));
	TestFalse(TEXT("still getting up: not this hold (the get-up's own)"), AfterGetUpHoldsSettle(true, false, false, false));
	TestTrue(TEXT("stood up, beats owed: held"), AfterGetUpHoldsSettle(true, true, false, false));
	TestFalse(TEXT("played: released"), AfterGetUpHoldsSettle(true, true, false, true));
	TestFalse(TEXT("get-up refused: released (it stays down)"), AfterGetUpHoldsSettle(true, true, true, false));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
