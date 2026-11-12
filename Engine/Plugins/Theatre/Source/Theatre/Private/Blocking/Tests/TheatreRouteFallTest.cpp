// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreRouteTiming.h"
#include "Blocking/TheatreShotSimCommon.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Fall v1 (stays down, 2026-11-11): the pure parts of the Route fall bake.
 *    Theatre.Route.Fall.Plan          PlanTake: a fall is OPEN-ENDED (no length, nothing to the solver, the GOAL held to the end) with a
 *                                     plain reason - never "not timed"; a fall with a pinned clip (provider / variant) is not timed (v1
 *                                     plays no clip)
 *    Theatre.Route.Fall.Steps         BuildPlaySteps: ONE Fall step as the GOAL's last beat (after the beats before it); refused anywhere
 *                                     else (a middle mark, a beat after it) and when a clip is pinned
 *    Theatre.Route.Fall.Fingerprint   WithRouteFallPart: only a fall take carries ";fall=", LAST; every other string (plain, takedown,
 *                                     get-up, upper) stays byte-identical; "fall" is a CODE key
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Fall; Quit"
 */

namespace
{
	// No using-directive and unique names: anonymous namespaces merge across a unity blob.
	TheatreRouteTiming::FBeatInput RouteFallTestBeat(const TCHAR* Name, const TCHAR* Kind)
	{
		TheatreRouteTiming::FBeatInput B;
		B.Name = Name;
		B.Kind = Kind;
		return B;
	}

	/** START (yaw 0, no beats) + GOAL m002 (arrival yaw 90) holding GoalBeats. */
	TArray<TheatreRouteTiming::FMarkInput> RouteFallTestMarks(const TArray<TheatreRouteTiming::FBeatInput>& GoalBeats)
	{
		TheatreRouteTiming::FMarkInput Start;
		Start.Name = TEXT("m001");
		Start.ArrivalYawDeg = 0.0;
		TheatreRouteTiming::FMarkInput Goal;
		Goal.Name = TEXT("m002");
		Goal.ArrivalYawDeg = 90.0;
		Goal.Beats = GoalBeats;
		return { Start, Goal };
	}

	TheatreRouteTiming::FBeatInput RouteFallTestIdle(const TCHAR* Name, double Seconds)
	{
		TheatreRouteTiming::FBeatInput B = RouteFallTestBeat(Name, TEXT("idle"));
		B.DurationSeconds = Seconds;
		return B;
	}

	TheatreRouteTiming::FOptions RouteFallTestOptions()
	{
		TheatreRouteTiming::FOptions O;
		O.TurnRateDegS = 120.0;
		return O;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRouteFallPlanTest, "Theatre.Route.Fall.Plan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRouteFallPlanTest::RunTest(const FString&)
{
	using namespace TheatreRouteTiming;
	const FOptions Options = RouteFallTestOptions();

	// GOAL [fall]: open-ended, says so, adds nothing, holds the GOAL to the end; the take reads fully timed.
	{
		const FTakePlan Plan = PlanTake(RouteFallTestMarks({ RouteFallTestBeat(TEXT("b001"), TEXT("fall")) }), Options);
		const FMarkPlan& G = Plan.Marks[1];
		if (!TestEqual(TEXT("one beat"), G.Beats.Num(), 1))
		{
			return false;
		}
		const FBeatPlan& F = G.Beats[0];
		TestTrue(TEXT("open-ended, not 'not timed'"), F.Timing == EBeatTiming::OpenEnded);
		TestEqual(TEXT("timing word"), FString(LexToString(F.Timing)), FString(TEXT("open_ended")));
		TestTrue(TEXT("says it in plain words"), F.Reason.Contains(TEXT("falls (ragdoll)")) && F.Reason.Contains(TEXT("stays down to the end of the take")));
		TestFalse(TEXT("no length of its own"), F.DurationSeconds.IsSet());
		TestTrue(TEXT("starts on the arrival"), F.OffsetSeconds.IsSet() && FMath::IsNearlyZero(*F.OffsetSeconds));
		TestEqual(TEXT("nothing to the solver"), F.SolverSeconds, 0.0);
		TestTrue(TEXT("the GOAL is held to the end"), G.bHeldUntilShotEnd);
		TestEqual(TEXT("no hold"), G.HoldSeconds, 0.0);
		TestFalse(TEXT("loses no time"), G.bLosesTime);
		TestTrue(TEXT("all beats timed (open-ended is fine)"), G.AllBeatsTimed());
		TestEqual(TEXT("nothing untimed"), Plan.DescribeUntimedBeats().Num(), 0);
	}
	// GOAL [idle 1.5 s, fall]: the fall starts after the idle.
	{
		const FTakePlan Plan = PlanTake(RouteFallTestMarks({ RouteFallTestIdle(TEXT("b001"), 1.5), RouteFallTestBeat(TEXT("b002"), TEXT("fall")) }), Options);
		const FMarkPlan& G = Plan.Marks[1];
		TestTrue(TEXT("after the idle"), G.Beats[1].OffsetSeconds.IsSet() && FMath::IsNearlyEqual(*G.Beats[1].OffsetSeconds, 1.5));
		TestTrue(TEXT("the hold is the idle's"), FMath::IsNearlyEqual(G.HoldSeconds, 1.5));
	}
	// A pinned clip: v1 plays none, so the fall is not timed (and the bake refuses it) rather than baked as a bare ragdoll.
	for (const bool bProvider : { true, false })
	{
		FBeatInput Pinned = RouteFallTestBeat(TEXT("b001"), TEXT("fall"));
		(bProvider ? Pinned.Provider : Pinned.Variant) = TEXT("AM_shove_react");
		const FTakePlan Plan = PlanTake(RouteFallTestMarks({ Pinned }), Options);
		const FBeatPlan& F = Plan.Marks[1].Beats[0];
		const TCHAR* What = bProvider ? TEXT("provider") : TEXT("variant");
		TestTrue(FString::Printf(TEXT("%s pinned: not timed"), What), F.Timing == EBeatTiming::NotTimed);
		TestTrue(FString::Printf(TEXT("%s pinned: says why"), What), F.Reason.Contains(TEXT("clip chosen for it")));
		TestFalse(FString::Printf(TEXT("%s pinned: the GOAL is not held"), What), Plan.Marks[1].bHeldUntilShotEnd);
		TestEqual(FString::Printf(TEXT("%s pinned: listed untimed"), What), Plan.DescribeUntimedBeats().Num(), 1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRouteFallStepsTest, "Theatre.Route.Fall.Steps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRouteFallStepsTest::RunTest(const FString&)
{
	using namespace TheatreRouteTiming;
	const FOptions Options = RouteFallTestOptions();

	// GOAL [fall]: one Fall step, no budget.
	{
		const FTakePlan Plan = PlanTake(RouteFallTestMarks({ RouteFallTestBeat(TEXT("b001"), TEXT("fall")) }), Options);
		TArray<FPlayStep> Steps;
		FString Refusal;
		if (!TestTrue(FString::Printf(TEXT("GOAL [fall]: playable (%s)"), *Refusal), BuildPlaySteps(Plan.Marks[1], Options.TurnRateDegS, Steps, Refusal)))
		{
			return false;
		}
		if (!TestEqual(TEXT("one step"), Steps.Num(), 1))
		{
			return false;
		}
		TestTrue(TEXT("a Fall step"), Steps[0].Kind == EPlayStep::Fall);
		TestEqual(TEXT("its beat"), Steps[0].BeatIndex, 0);
		TestEqual(TEXT("its kind"), Steps[0].BeatKind, FString(TEXT("fall")));
		TestEqual(TEXT("no budget"), Steps[0].BudgetSeconds, 0.0);
		TestTrue(TEXT("no clip"), Steps[0].ClipPath.IsEmpty());
	}
	// GOAL [idle 1, fall]: the hold, then the fall.
	{
		const FTakePlan Plan = PlanTake(RouteFallTestMarks({ RouteFallTestIdle(TEXT("b001"), 1.0), RouteFallTestBeat(TEXT("b002"), TEXT("fall")) }), Options);
		TArray<FPlayStep> Steps;
		FString Refusal;
		TestTrue(TEXT("GOAL [idle, fall]: playable"), BuildPlaySteps(Plan.Marks[1], Options.TurnRateDegS, Steps, Refusal));
		TestTrue(TEXT("hold then fall"), Steps.Num() == 2 && Steps[0].Kind == EPlayStep::Hold && FMath::IsNearlyEqual(Steps[0].BudgetSeconds, 1.0)
			&& Steps[1].Kind == EPlayStep::Fall && Steps[1].BeatIndex == 1);
	}
	// A beat after the fall: refused (FALL_LAST), never stood through.
	{
		const FTakePlan Plan = PlanTake(RouteFallTestMarks({ RouteFallTestBeat(TEXT("b001"), TEXT("fall")), RouteFallTestIdle(TEXT("b002"), 1.0) }), Options);
		TArray<FPlayStep> Steps;
		FString Refusal;
		TestFalse(TEXT("a beat after the fall: refused"), BuildPlaySteps(Plan.Marks[1], Options.TurnRateDegS, Steps, Refusal));
		TestTrue(TEXT("... naming the rule"), Refusal.Contains(TEXT("FALL_LAST")) && Refusal.Contains(TEXT("b001")));
		TestEqual(TEXT("... and no steps"), Steps.Num(), 0);
	}
	// A fall on a middle mark (a STOP): refused.
	{
		TArray<FMarkInput> Marks = RouteFallTestMarks({ RouteFallTestBeat(TEXT("b001"), TEXT("fall")) });
		FMarkInput Last;
		Last.Name = TEXT("m003");
		Marks.Add(Last);
		const FTakePlan Plan = PlanTake(Marks, Options);
		TestEqual(TEXT("the middle mark is a STOP"), Plan.Marks[1].RouteKind, FString(TEXT("STOP")));
		TArray<FPlayStep> Steps;
		FString Refusal;
		TestFalse(TEXT("a fall on a STOP: refused"), BuildPlaySteps(Plan.Marks[1], Options.TurnRateDegS, Steps, Refusal));
		TestTrue(TEXT("... naming the rule"), Refusal.Contains(TEXT("FALL_LAST")));
	}
	// A pinned clip: refused, with the plan's reason.
	{
		FBeatInput Pinned = RouteFallTestBeat(TEXT("b001"), TEXT("fall"));
		Pinned.Variant = TEXT("AM_shove_react");
		const FTakePlan Plan = PlanTake(RouteFallTestMarks({ Pinned }), Options);
		TArray<FPlayStep> Steps;
		FString Refusal;
		TestFalse(TEXT("pinned clip: refused"), BuildPlaySteps(Plan.Marks[1], Options.TurnRateDegS, Steps, Refusal));
		TestTrue(TEXT("... saying why"), Refusal.Contains(TEXT("clip chosen for it")));
	}
	// The untilShotEnd idle is untouched by the fall branch (it is still the only other open-ended beat that plays).
	{
		FBeatInput Until = RouteFallTestBeat(TEXT("b001"), TEXT("idle"));
		Until.bUntilShotEnd = true;
		const FTakePlan Plan = PlanTake(RouteFallTestMarks({ Until }), Options);
		TArray<FPlayStep> Steps;
		FString Refusal;
		TestTrue(TEXT("GOAL [idle untilShotEnd]: still playable, no step"), BuildPlaySteps(Plan.Marks[1], Options.TurnRateDegS, Steps, Refusal) && Steps.Num() == 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRouteFallFingerprintTest, "Theatre.Route.Fall.Fingerprint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRouteFallFingerprintTest::RunTest(const FString&)
{
	const FString Base = TEXT("genanim-fp/1;code=x;route=y");
	const FString Want = Base + TEXT(";fall=") + TheatreShotSim::GRouteFallCodeVersion;
	TestEqual(TEXT("no fall: byte-identical"), TheatreGenAnim::WithRouteFallPart(Base, false), Base);
	const FString Fall = TheatreGenAnim::WithRouteFallPart(Base, true);
	TestEqual(TEXT("a fall: appended LAST"), Fall, Want);
	TestEqual(TEXT("the version"), FString(TheatreShotSim::GRouteFallCodeVersion), FString(TEXT("route-fall/1 2026-11-11")));
	TestTrue(TEXT("has-fall reads it"), TheatreGenAnim::RouteFingerprintHasFall(Fall) && !TheatreGenAnim::RouteFingerprintHasFall(Base));

	// Every other part's string is unchanged without a fall (the takedown, the get-up, the upper part), and the fall goes AFTER the upper.
	const FString Paired = TheatreGenAnim::WithRoutePairsPart(Base, true);
	const FString GetsUp = TheatreGenAnim::WithRouteGetUpPart(Paired, true);
	const FString Upper = TheatreGenAnim::WithRouteUpperPart(Base, true, TEXT("abc"));
	TestEqual(TEXT("takedown: byte-identical"), TheatreGenAnim::WithRouteFallPart(Paired, false), Paired);
	TestEqual(TEXT("get-up: byte-identical"), TheatreGenAnim::WithRouteFallPart(GetsUp, false), GetsUp);
	TestEqual(TEXT("upper: byte-identical"), TheatreGenAnim::WithRouteFallPart(Upper, false), Upper);
	TestTrue(TEXT("upper + fall: the fall LAST"), TheatreGenAnim::WithRouteFallPart(Upper, true).EndsWith(FString(TEXT(";fall=")) + TheatreShotSim::GRouteFallCodeVersion)
		&& TheatreGenAnim::WithRouteFallPart(Upper, true).StartsWith(Upper));
	TestFalse(TEXT("a takedown does not read as a fall"), TheatreGenAnim::RouteFingerprintHasFall(GetsUp));

	// "fall" is a CODE key: a bump reads BAKE CODE CHANGED, only on fall takes; a take without one never drifts on it.
	const TheatreGenAnim::FSolverDrift Bump = TheatreGenAnim::CompareSolverFingerprints(Base + TEXT(";fall=route-fall/0"), Fall);
	TestTrue(TEXT("fall is a CODE key"), Bump.bDrift && Bump.bBakeCodeChanged);
	const TheatreGenAnim::FSolverDrift Added = TheatreGenAnim::CompareSolverFingerprints(Base, Fall);
	TestTrue(TEXT("a fall recorded without the part reads BAKE CODE CHANGED"), Added.bDrift && Added.bBakeCodeChanged);
	TestFalse(TEXT("same fall: no drift"), TheatreGenAnim::CompareSolverFingerprints(Fall, Fall).bDrift);
	TestFalse(TEXT("no fall either side: no drift"), TheatreGenAnim::CompareSolverFingerprints(Paired, TheatreGenAnim::WithRouteFallPart(Paired, false)).bDrift);
	// The projection appends the part only when the record carries it.
	TestEqual(TEXT("projection of a record without a fall = the record"), TheatreGenAnim::WithRouteFallPart(Paired, TheatreGenAnim::RouteFingerprintHasFall(Paired)), Paired);
	TestEqual(TEXT("projection of a fall record = the record"), TheatreGenAnim::WithRouteFallPart(Base, TheatreGenAnim::RouteFingerprintHasFall(Fall)), Fall);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
