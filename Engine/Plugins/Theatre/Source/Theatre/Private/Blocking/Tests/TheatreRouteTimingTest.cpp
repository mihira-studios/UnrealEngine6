// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreGenAnimSolver.h"
#include "Blocking/TheatreRouteTiming.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Tests for the PURE beat-schedule function TheatreRouteTiming (doc 81 C2c). No world, no navmesh, no UObject.
 *  The BA1 LIVE vector (arrive 4.048 / leave 6.798 / GOAL 9.799) needs a navmesh, so it is a live script
 *  (.crew/scripts/ba1_preview_test.py); here its hold side is pinned, and the pure solver is fed the plan's numbers.
 *
 *  Run: Session Frontend -> Automation -> Theatre.Route.Timing, or
 *       -ExecCmds="Automation RunTests Theatre.Route.Timing; Quit"
 */

namespace
{
	using namespace TheatreRouteTiming;

	constexpr double TestTurnRateDegS = 120.0; // deg/s - the BA1 live value

	FBeatInput Beat(const TCHAR* Kind)
	{
		FBeatInput B;
		B.Kind = Kind;
		return B;
	}
	FBeatInput Idle(double Seconds)
	{
		FBeatInput B = Beat(TEXT("idle"));
		B.DurationSeconds = Seconds;
		return B;
	}
	FBeatInput Turn(double Deg, TOptional<double> Duration = TOptional<double>())
	{
		FBeatInput B = Beat(TEXT("turn"));
		B.TurnDegrees = Deg;
		B.DurationSeconds = Duration;
		return B;
	}
	FBeatInput FaceYaw(double YawDeg)
	{
		FBeatInput B = Beat(TEXT("turn"));
		B.bAbsoluteTurn = true;
		B.FaceYawDeg = YawDeg;
		return B;
	}

	FMarkInput Mark(const TCHAR* Name, TArray<FBeatInput> Beats = {})
	{
		FMarkInput M;
		M.Name = Name;
		for (int32 I = 0; I < Beats.Num(); ++I)
		{
			Beats[I].Name = FString::Printf(TEXT("b%03d"), I + 1);
		}
		M.Beats = MoveTemp(Beats);
		return M;
	}

	/** START, m002 carrying `Mid`, GOAL m003 - the BA1 live shape. */
	TArray<FMarkInput> Take(TArray<FBeatInput> Mid)
	{
		return { Mark(TEXT("m001")), Mark(TEXT("m002"), MoveTemp(Mid)), Mark(TEXT("m003")) };
	}

	FOptions Options()
	{
		FOptions O;
		O.TurnRateDegS = TestTurnRateDegS;
		return O;
	}

	const FMarkPlan& Mid(const FTakePlan& P) { return P.Marks[1]; }
}

#define ROUTE_TIMING_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Theatre.Route.Timing." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

//------------------------------------------------------------------------------------------------
// The BA1 live vector: m002 = [idle 2 s, turn +90] at 120 deg/s -> hold 2.75 s.
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingBa1VectorTest, "Ba1Vector.HoldIs2p75")
bool FRouteTimingBa1VectorTest::RunTest(const FString&)
{
	const FTakePlan P = PlanTake(Take({ Idle(2.0), Turn(90.0) }), Options());
	const FMarkPlan& M = Mid(P);

	TestEqual(TEXT("kinds"), P.Marks[0].RouteKind + TEXT("/") + M.RouteKind + TEXT("/") + P.Marks[2].RouteKind, FString(TEXT("START/STOP/GOAL")));
	TestNearlyEqual(TEXT("m002 hold = 2 + 90/120"), M.HoldSeconds, 2.75, 1e-9);
	TestNearlyEqual(TEXT("the solver is fed the same hold"), M.SolverHoldSeconds, 2.75, 1e-9);
	TestNearlyEqual(TEXT("net turn"), M.NetTurnDeg, 90.0, 1e-9);
	TestFalse(TEXT("not epsilon"), M.bHoldEpsilon);
	TestFalse(TEXT("nothing lost"), M.bLosesTime);
	TestTrue(TEXT("all beats timed"), M.AllBeatsTimed());
	if (TestEqual(TEXT("two beats"), M.Beats.Num(), 2))
	{
		TestNearlyEqual(TEXT("idle offset"), M.Beats[0].OffsetSeconds.Get(-1.0), 0.0, 1e-9);
		TestNearlyEqual(TEXT("idle duration"), M.Beats[0].DurationSeconds.Get(-1.0), 2.0, 1e-9);
		TestNearlyEqual(TEXT("turn offset"), M.Beats[1].OffsetSeconds.Get(-1.0), 2.0, 1e-9);
		TestNearlyEqual(TEXT("turn duration"), M.Beats[1].DurationSeconds.Get(-1.0), 0.75, 1e-9);
		TestEqual(TEXT("idle status"), M.Beats[0].Status, FString(TEXT("modeled")));
	}
	TestEqual(TEXT("START has no beats and no hold"), P.Marks[0].HoldSeconds, 0.0);
	return true;
}

//------------------------------------------------------------------------------------------------
// The plan's numbers through the pure solver: the departure - arrival at m002 is the 2.75 s hold. (The preview's live
// arrive 4.048 / leave 6.798 are the same solve on the real navmesh path - ba1_preview_test.py.)
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingSolverFeedTest, "Ba1Vector.SolverDepartureMinusArrivalIsHold")
bool FRouteTimingSolverFeedTest::RunTest(const FString&)
{
	const FTakePlan P = PlanTake(Take({ Idle(2.0), Turn(90.0) }), Options());

	TheatreGenAnimSolver::FSolveParams Params;
	Params.Gaits.Rows[0] = { TEXT("walk"), 200.0, 500.0, 100.0 };
	Params.Gaits.Rows[1] = { TEXT("run"), 500.0, 700.0, 300.0 };
	Params.Gaits.Rows[2] = { TEXT("sprint"), 700.0, 450.0, 500.0 };
	Params.Gaits.RunFromCmS = 350.0;
	Params.Gaits.SprintFromCmS = 600.0;
	Params.TurnRateDegS = TestTurnRateDegS;
	Params.CornerSettings.MinRadiusCm = 50.0f;
	Params.CornerSettings.LatAccelCmS2 = 600.0f;

	const FVector Where[3] = { FVector(0, 0, 0), FVector(500, 0, 0), FVector(500, 400, 0) };
	TArray<TheatreGenAnimSolver::FMarkInput> Marks;
	TArray<FVector> Points;
	TArray<int32> Index;
	for (int32 I = 0; I < 3; ++I)
	{
		TheatreGenAnimSolver::FMarkInput In;
		In.LocationUE = Where[I];
		In.HoldSeconds = P.Marks[I].SolverHoldSeconds;
		In.TurnDeltaDeg = P.Marks[I].NetTurnDeg;
		Marks.Add(In);
		Points.Add(Where[I]);
		Index.Add(I);
	}
	const TheatreGenAnimSolver::FSolveResult R = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);
	if (TestTrue(TEXT("solve ok"), R.bOk) && TestEqual(TEXT("three marks"), R.Marks.Num(), 3))
	{
		TestNearlyEqual(TEXT("departure - arrival at m002"), R.Marks[1].DepartureTimeSec - R.Marks[1].ArrivalTimeSec, 2.75, 1e-3);
		TestNearlyEqual(TEXT("the solver's turn is the net 90"), R.Marks[1].TurnDeltaDeg, 90.0, 1e-9);
	}
	return true;
}

//------------------------------------------------------------------------------------------------
// Order matters: the schedule plays the beats as authored.
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingOrderTest, "OrderMatters")
bool FRouteTimingOrderTest::RunTest(const FString&)
{
	{
		const FMarkPlan M = Mid(PlanTake(Take({ Turn(90.0), Idle(2.0) }), Options()));
		TestNearlyEqual(TEXT("[turn, idle] hold"), M.HoldSeconds, 2.75, 1e-9);
		if (TestEqual(TEXT("two beats"), M.Beats.Num(), 2))
		{
			TestEqual(TEXT("first is the turn"), M.Beats[0].Kind, FString(TEXT("turn")));
			TestNearlyEqual(TEXT("turn at offset 0"), M.Beats[0].OffsetSeconds.Get(-1.0), 0.0, 1e-9);
			TestNearlyEqual(TEXT("idle after the turn"), M.Beats[1].OffsetSeconds.Get(-1.0), 0.75, 1e-9);
		}
	}
	{
		const FMarkPlan M = Mid(PlanTake(Take({ Idle(2.0), Turn(90.0) }), Options()));
		TestNearlyEqual(TEXT("[idle, turn] hold"), M.HoldSeconds, 2.75, 1e-9);
		if (TestEqual(TEXT("two beats"), M.Beats.Num(), 2))
		{
			TestNearlyEqual(TEXT("turn at offset 2"), M.Beats[1].OffsetSeconds.Get(-1.0), 2.0, 1e-9);
		}
	}
	return true;
}

//------------------------------------------------------------------------------------------------
// Turns are applied in sequence, never summed: [turn +90, idle 2, turn -90] = two turns, net 0, the full hold.
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingSequentialTurnsTest, "TurnsAreSequentialNotSummed")
bool FRouteTimingSequentialTurnsTest::RunTest(const FString&)
{
	TArray<FMarkInput> Marks = Take({ Turn(90.0), Idle(2.0), Turn(-90.0) });
	Marks[1].ArrivalYawDeg = 10.0;
	const FMarkPlan M = Mid(PlanTake(Marks, Options()));

	TestNearlyEqual(TEXT("full hold = 0.75 + 2 + 0.75"), M.HoldSeconds, 3.5, 1e-9);
	TestNearlyEqual(TEXT("net turn is 0"), M.NetTurnDeg, 0.0, 1e-9);
	TestFalse(TEXT("a real hold, not epsilon"), M.bHoldEpsilon);
	TestEqual(TEXT("still a STOP"), M.RouteKind, FString(TEXT("STOP")));
	if (TestEqual(TEXT("three beats"), M.Beats.Num(), 3))
	{
		TestNearlyEqual(TEXT("turn 1 duration"), M.Beats[0].DurationSeconds.Get(-1.0), 0.75, 1e-9);
		TestNearlyEqual(TEXT("turn 2 duration"), M.Beats[2].DurationSeconds.Get(-1.0), 0.75, 1e-9);
		TestNearlyEqual(TEXT("turn 2 offset"), M.Beats[2].OffsetSeconds.Get(-1.0), 2.75, 1e-9);
		TestNearlyEqual(TEXT("facing delta after turn 1"), M.Beats[0].FacingDeltaAfterDeg.Get(-999.0), 90.0, 1e-9);
		TestNearlyEqual(TEXT("facing delta after the idle"), M.Beats[1].FacingDeltaAfterDeg.Get(-999.0), 90.0, 1e-9);
		TestNearlyEqual(TEXT("facing delta after turn 2"), M.Beats[2].FacingDeltaAfterDeg.Get(-999.0), 0.0, 1e-9);
		TestNearlyEqual(TEXT("yaw after turn 1 = 10 + 90"), M.Beats[0].FacingYawAfterDeg.Get(-999.0), 100.0, 1e-9);
		TestNearlyEqual(TEXT("yaw after turn 2 = back to 10"), M.Beats[2].FacingYawAfterDeg.Get(-999.0), 10.0, 1e-9);
		TestNearlyEqual(TEXT("each beat records its own turn"), M.Beats[0].TurnDeg + M.Beats[2].TurnDeg, 0.0, 1e-9);
	}
	TestNearlyEqual(TEXT("net facing at departure"), M.DepartureYawDeg.Get(-999.0), 10.0, 1e-9);
	return true;
}

//------------------------------------------------------------------------------------------------
// D16(5): per turn beat, duration = max(authored, |deg| / rate).
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingTurnDurationTest, "TurnDurationIsMaxPerBeat")
bool FRouteTimingTurnDurationTest::RunTest(const FString&)
{
	const FMarkPlan M = Mid(PlanTake(Take({ Turn(90.0, 3.0), Turn(-90.0, 0.1), Turn(180.0) }), Options()));
	if (TestEqual(TEXT("three beats"), M.Beats.Num(), 3))
	{
		TestNearlyEqual(TEXT("authored 3 s beats 0.75 s"), M.Beats[0].DurationSeconds.Get(-1.0), 3.0, 1e-9);
		TestNearlyEqual(TEXT("0.1 s authored loses to 0.75 s (a left turn)"), M.Beats[1].DurationSeconds.Get(-1.0), 0.75, 1e-9);
		TestNearlyEqual(TEXT("180 deg = 1.5 s"), M.Beats[2].DurationSeconds.Get(-1.0), 1.5, 1e-9);
		TestNearlyEqual(TEXT("offsets accumulate per beat"), M.Beats[2].OffsetSeconds.Get(-1.0), 3.75, 1e-9);
	}
	TestNearlyEqual(TEXT("hold = the sum of the per-beat times, not one summed turn"), M.HoldSeconds, 5.25, 1e-9);
	TestNearlyEqual(TEXT("net turn 90 - 90 + 180"), M.NetTurnDeg, 180.0, 1e-9);
	return true;
}

//------------------------------------------------------------------------------------------------
// Absolute turns are measured from the facing the previous beats left behind (shortest way round).
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingAbsoluteTurnTest, "AbsoluteTurn")
bool FRouteTimingAbsoluteTurnTest::RunTest(const FString&)
{
	{
		TArray<FMarkInput> Marks = Take({ Turn(45.0), FaceYaw(90.0) });
		Marks[1].ArrivalYawDeg = 0.0;
		const FMarkPlan M = Mid(PlanTake(Marks, Options()));
		if (TestEqual(TEXT("two beats"), M.Beats.Num(), 2))
		{
			TestNearlyEqual(TEXT("the absolute turn starts from the facing after the relative one: 90 - 45"), M.Beats[1].TurnDeg, 45.0, 1e-9);
			TestNearlyEqual(TEXT("so it takes 45/120 s"), M.Beats[1].DurationSeconds.Get(-1.0), 0.375, 1e-9);
			TestNearlyEqual(TEXT("and lands on 90"), M.Beats[1].FacingYawAfterDeg.Get(-999.0), 90.0, 1e-9);
		}
	}
	{
		TArray<FMarkInput> Marks = Take({ FaceYaw(-170.0) });
		Marks[1].ArrivalYawDeg = 170.0;
		const FMarkPlan M = Mid(PlanTake(Marks, Options()));
		TestNearlyEqual(TEXT("170 -> -170 is +20, not -340"), M.Beats[0].TurnDeg, 20.0, 1e-9);
	}
	{
		// No arrival facing (the preview's case): the angle is NOT guessed.
		const FMarkPlan M = Mid(PlanTake(Take({ FaceYaw(90.0), Idle(1.0) }), Options()));
		TestEqual(TEXT("unknown-until-baked"), M.Beats[0].Timing, EBeatTiming::UnknownUntilBaked);
		TestFalse(TEXT("duration is unset, not 0"), M.Beats[0].DurationSeconds.IsSet());
		TestFalse(TEXT("the next beat's offset is unknown"), M.Beats[1].OffsetSeconds.IsSet());
		TestFalse(TEXT("facing after is unknown"), M.Beats[1].FacingDeltaAfterDeg.IsSet());
		TestFalse(TEXT("net turn flagged unknown"), M.bNetTurnKnown);
		TestTrue(TEXT("hold is a lower bound"), M.bLosesTime);
	}
	return true;
}

//------------------------------------------------------------------------------------------------
// Flag cases: lookAround / sitOn / standUp.
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingAnimationBeatsTest, "Flag.AnimationDrivenBeats")
bool FRouteTimingAnimationBeatsTest::RunTest(const FString&)
{
	{
		// No authored duration, no resolver: "duration unknown until baked" - never 0.
		const FTakePlan P = PlanTake(Take({ Beat(TEXT("lookAround")), Idle(2.0) }), Options());
		const FMarkPlan& M = Mid(P);
		TestEqual(TEXT("timing"), M.Beats[0].Timing, EBeatTiming::UnknownUntilBaked);
		TestFalse(TEXT("duration unset"), M.Beats[0].DurationSeconds.IsSet());
		TestEqual(TEXT("offset of the lookAround itself is known"), M.Beats[0].OffsetSeconds.Get(-1.0), 0.0);
		TestFalse(TEXT("the idle after it starts at an unknown time"), M.Beats[1].OffsetSeconds.IsSet());
		TestNearlyEqual(TEXT("the idle's own duration is still 2"), M.Beats[1].DurationSeconds.Get(-1.0), 2.0, 1e-9);
		TestTrue(TEXT("reason says so"), M.Beats[0].Reason.StartsWith(TEXT("duration unknown until baked")));
		TestTrue(TEXT("mark flagged: hold is a lower bound"), M.bLosesTime);
		TestFalse(TEXT("not all beats timed"), M.AllBeatsTimed());
		TestNearlyEqual(TEXT("solver hold counts only what is known"), M.SolverHoldSeconds, 2.0, 1e-9);
		TestEqual(TEXT("listed for a bake to refuse on"), P.DescribeUntimedBeats().Num(), 1);
	}
	{
		// Alone on a mark it still keeps the mark a STOP (epsilon), and says so.
		const FMarkPlan M = Mid(PlanTake(Take({ Beat(TEXT("sitOn")) }), Options()));
		TestTrue(TEXT("epsilon STOP"), M.bHoldEpsilon);
		TestNearlyEqual(TEXT("the epsilon"), M.SolverHoldSeconds, GStopEpsilonSeconds, 1e-12);
		TestNearlyEqual(TEXT("the reported hold is not the epsilon"), M.HoldSeconds, 0.0, 1e-12);
	}
	{
		// An authored duration is used, but flagged partial: whether the clip fits it is a bake matter.
		FBeatInput B = Beat(TEXT("standUp"));
		B.DurationSeconds = 1.8;
		const FMarkPlan M = Mid(PlanTake(Take({ B }), Options()));
		TestEqual(TEXT("timing"), M.Beats[0].Timing, EBeatTiming::Timed);
		TestEqual(TEXT("status"), M.Beats[0].Status, FString(TEXT("partial")));
		TestNearlyEqual(TEXT("duration"), M.Beats[0].DurationSeconds.Get(-1.0), 1.8, 1e-9);
		TestTrue(TEXT("lower bound caveat stays"), M.bLosesTime);
	}
	{
		// Provider/variant identifies an asset: the resolver's length is used and HOW is printed on the beat.
		FBeatInput B = Beat(TEXT("lookAround"));
		B.Provider = TEXT("locomotion");
		B.Variant = TEXT("/Game/Anims/LookAround_01");
		FOptions O = Options();
		int32 Calls = 0;
		O.ResolveAnimClip = [&Calls](const FBeatInput& In, FBeatClip& OutClip, FString&)
		{
			++Calls;
			OutClip.ObjectPath = In.Variant;
			OutClip.Seconds = 2.4;
			OutClip.Source = In.Variant + TEXT(": play length 2.400 s / rate scale 1.000");
			return true;
		};
		const FMarkPlan M = Mid(PlanTake(Take({ B, Idle(1.0) }), O));
		TestEqual(TEXT("resolver consulted once"), Calls, 1);
		TestEqual(TEXT("timing"), M.Beats[0].Timing, EBeatTiming::Timed);
		TestEqual(TEXT("status"), M.Beats[0].Status, FString(TEXT("modeled")));
		TestNearlyEqual(TEXT("clip length"), M.Beats[0].DurationSeconds.Get(-1.0), 2.4, 1e-9);
		TestNearlyEqual(TEXT("the next beat is offset by it"), M.Beats[1].OffsetSeconds.Get(-1.0), 2.4, 1e-9);
		TestTrue(TEXT("the reason names the source"), M.Beats[0].Reason.Contains(TEXT("/Game/Anims/LookAround_01")));
		TestEqual(TEXT("doc 84: the clip rides on the beat"), M.Beats[0].ClipPath, FString(TEXT("/Game/Anims/LookAround_01")));
		TestNearlyEqual(TEXT("doc 84: and its play time"), M.Beats[0].ClipSeconds.Get(-1.0), 2.4, 1e-9);
		TestFalse(TEXT("nothing lost"), M.bLosesTime);

		// A resolver that cannot identify the asset: back to unknown.
		FOptions None = Options();
		None.ResolveAnimClip = [](const FBeatInput&, FBeatClip&, FString&) { return false; };
		const FMarkPlan U = Mid(PlanTake(Take({ B }), None));
		TestEqual(TEXT("unresolvable variant"), U.Beats[0].Timing, EBeatTiming::UnknownUntilBaked);
		TestTrue(TEXT("the pin is named in the reason"), U.Beats[0].Reason.Contains(TEXT("locomotion")));

		// Doc 84 (lookAround): the beat lasts max(authored, clip) - a longer authored time is stood after the clip ...
		B.DurationSeconds = 5.0;
		const FMarkPlan A = Mid(PlanTake(Take({ B }), O));
		TestNearlyEqual(TEXT("authored 5 s beats the 2.4 s clip"), A.Beats[0].DurationSeconds.Get(-1.0), 5.0, 1e-9);
		TestEqual(TEXT("still modeled (the clip is known)"), A.Beats[0].Status, FString(TEXT("modeled")));
		// ... and a shorter one never cuts the clip short.
		B.DurationSeconds = 1.0;
		const FMarkPlan Short = Mid(PlanTake(Take({ B }), O));
		TestNearlyEqual(TEXT("authored 1 s < the 2.4 s clip: the beat lasts the clip"), Short.Beats[0].DurationSeconds.Get(-1.0), 2.4, 1e-9);
		TestTrue(TEXT("and says so"), Short.Beats[0].Reason.Contains(TEXT("never cut short")));

		// sitOn / standUp keep ADR 69's rule: an authored duration is the beat's length (partial), the clip only when unauthored.
		FBeatInput Up = Beat(TEXT("standUp"));
		Up.Variant = TEXT("/Game/Anims/StandUp_01");
		Up.DurationSeconds = 1.0;
		const FMarkPlan U2 = Mid(PlanTake(Take({ Up }), O));
		TestNearlyEqual(TEXT("standUp: authored 1 s is the length"), U2.Beats[0].DurationSeconds.Get(-1.0), 1.0, 1e-9);
		TestEqual(TEXT("standUp: partial"), U2.Beats[0].Status, FString(TEXT("partial")));

		// A resolver that REFUSES says why, and the reason reaches the beat.
		FOptions Refusing = Options();
		Refusing.ResolveAnimClip = [](const FBeatInput&, FBeatClip&, FString& OutWhyNot) { OutWhyNot = TEXT("clip X moves its root 14 cm"); return false; };
		const FMarkPlan R2 = Mid(PlanTake(Take({ Beat(TEXT("lookAround")) }), Refusing));
		TestEqual(TEXT("refused clip: unknown"), R2.Beats[0].Timing, EBeatTiming::UnknownUntilBaked);
		TestTrue(TEXT("refused clip: the resolver's reason is on the beat"), R2.Beats[0].ClipWhyNot.Contains(TEXT("14 cm")) && R2.Beats[0].Reason.Contains(TEXT("14 cm")));
	}
	return true;
}

//------------------------------------------------------------------------------------------------
// Flag cases: lookAt (disabled until S4) and moment chips (islands, later).
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingNotTimedTest, "Flag.LookAtAndMomentAreNotTimed")
bool FRouteTimingNotTimedTest::RunTest(const FString&)
{
	{
		const FTakePlan P = PlanTake(Take({ Beat(TEXT("lookAt")), Idle(1.0) }), Options());
		const FMarkPlan& M = Mid(P);
		TestEqual(TEXT("timing"), M.Beats[0].Timing, EBeatTiming::NotTimed);
		TestTrue(TEXT("reason names S4"), M.Beats[0].Reason.Contains(TEXT("S4")));
		TestFalse(TEXT("duration unset"), M.Beats[0].DurationSeconds.IsSet());
		TestFalse(TEXT("later offsets are unknown"), M.Beats[1].OffsetSeconds.IsSet());
		TestFalse(TEXT("a bake must not treat it as timed"), M.AllBeatsTimed());
	}
	{
		const FTakePlan P = PlanTake(Take({ Idle(1.0), Beat(TEXT("moment")) }), Options());
		const FMarkPlan& M = Mid(P);
		TestEqual(TEXT("timing"), M.Beats[1].Timing, EBeatTiming::NotTimed);
		TestTrue(TEXT("reason says islands"), M.Beats[1].Reason.Contains(TEXT("island")));
		TestTrue(TEXT("mark carries the chip"), M.bHasChip);
		TestTrue(TEXT("take carries the chip"), P.bTakeHasMomentChip);
		TestNearlyEqual(TEXT("the idle before the chip is still scheduled"), M.Beats[0].OffsetSeconds.Get(-1.0), 0.0, 1e-9);
		TestFalse(TEXT("not all beats timed"), M.AllBeatsTimed());
	}
	{
		FBeatInput Weird = Beat(TEXT("juggle"));
		const FMarkPlan M = Mid(PlanTake(Take({ Weird }), Options()));
		TestEqual(TEXT("unknown kind"), M.Beats[0].Timing, EBeatTiming::NotTimed);
		TestTrue(TEXT("hold is a lower bound"), M.bLosesTime);
	}
	return true;
}

//------------------------------------------------------------------------------------------------
// Flag cases: elastic idle and untilShotEnd (ADR 69 / C69-1).
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingElasticTest, "Flag.ElasticAndUntilShotEnd")
bool FRouteTimingElasticTest::RunTest(const FString&)
{
	FBeatInput Elastic = Beat(TEXT("idle"));
	Elastic.bElastic = true;
	{
		// A solo, moment-free take has no slack: exactly 0 s, modeled (not ignored).
		const FMarkPlan M = Mid(PlanTake(Take({ Elastic, Turn(90.0) }), Options()));
		TestEqual(TEXT("modeled"), M.Beats[0].Status, FString(TEXT("modeled")));
		TestEqual(TEXT("timed"), M.Beats[0].Timing, EBeatTiming::Timed);
		TestNearlyEqual(TEXT("exactly 0 s"), M.Beats[0].DurationSeconds.Get(-1.0), 0.0, 1e-12);
		TestNearlyEqual(TEXT("the turn follows at 0"), M.Beats[1].OffsetSeconds.Get(-1.0), 0.0, 1e-12);
		TestFalse(TEXT("nothing lost"), M.bLosesTime);
	}
	{
		// Another mark carries a moment chip: the slack is unknown.
		TArray<FMarkInput> Marks = Take({ Elastic });
		Marks[2].Beats.Add(Beat(TEXT("moment")));
		const FTakePlan P = PlanTake(Marks, Options());
		TestTrue(TEXT("take has a chip"), P.bTakeHasMomentChip);
		TestEqual(TEXT("elastic idle is unknown"), Mid(P).Beats[0].Timing, EBeatTiming::UnknownUntilBaked);
		TestFalse(TEXT("duration unset"), Mid(P).Beats[0].DurationSeconds.IsSet());
		TestTrue(TEXT("mark flagged"), Mid(P).bLosesTime);
	}
	{
		// Elastic WITH a duration: the authored duration; partial only when a chip could add slack.
		FBeatInput E = Elastic;
		E.DurationSeconds = 2.0;
		const FMarkPlan Solo = Mid(PlanTake(Take({ E }), Options()));
		TestEqual(TEXT("solo: modeled"), Solo.Beats[0].Status, FString(TEXT("modeled")));
		TestNearlyEqual(TEXT("solo: duration"), Solo.Beats[0].DurationSeconds.Get(-1.0), 2.0, 1e-9);
		TArray<FMarkInput> Marks = Take({ E });
		Marks[0].Beats.Add(Beat(TEXT("moment")));
		TestEqual(TEXT("with a chip: partial"), Mid(PlanTake(Marks, Options())).Beats[0].Status, FString(TEXT("partial")));
	}
	{
		// untilShotEnd on the GOAL's final beat: open-ended, offset known, duration unset (C69-1: through the SIM range).
		FBeatInput UntilEnd = Beat(TEXT("idle"));
		UntilEnd.bUntilShotEnd = true;
		TArray<FMarkInput> Marks = Take({});
		Marks[2].Beats = { Idle(3.0), UntilEnd };
		const FTakePlan GoalPlan = PlanTake(Marks, Options());
		const FMarkPlan& G = GoalPlan.Marks[2];
		TestEqual(TEXT("open-ended"), G.Beats[1].Timing, EBeatTiming::OpenEnded);
		TestFalse(TEXT("duration unset"), G.Beats[1].DurationSeconds.IsSet());
		TestNearlyEqual(TEXT("it starts when the idle ends"), G.Beats[1].OffsetSeconds.Get(-1.0), 3.0, 1e-9);
		TestTrue(TEXT("held until the shot end"), G.bHeldUntilShotEnd);
		TestNearlyEqual(TEXT("known hold part"), G.HoldSeconds, 3.0, 1e-9);
		TestFalse(TEXT("not a lower-bound loss"), G.bLosesTime);
		TestTrue(TEXT("a bake may proceed: open-ended is not untimed"), G.AllBeatsTimed());
	}
	return true;
}

//------------------------------------------------------------------------------------------------
// Flag case: no turn rate -> a turn's own time is unknown, not 0. And mark kinds / epsilon.
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingKindsAndRateTest, "Flag.NoTurnRateAndMarkKinds")
bool FRouteTimingKindsAndRateTest::RunTest(const FString&)
{
	{
		FOptions NoRate;
		NoRate.TurnRateDegS = 0.0;
		const FMarkPlan M = Mid(PlanTake(Take({ Turn(90.0), Turn(0.0) }), NoRate));
		TestEqual(TEXT("a 90 deg turn without a rate is unknown"), M.Beats[0].Timing, EBeatTiming::UnknownUntilBaked);
		TestTrue(TEXT("reason names the rate"), M.Beats[0].Reason.Contains(TEXT("rate")));
		TestEqual(TEXT("a 0 deg turn needs no rate"), M.Beats[1].Timing, EBeatTiming::Timed);
		TestNearlyEqual(TEXT("the facing still advances by the known angle"), M.NetTurnDeg, 90.0, 1e-9);
	}
	{
		// Mark kinds, and the epsilon only for an interior STOP with no time and no net turn.
		TArray<FMarkInput> Marks = { Mark(TEXT("a"), { Idle(1.0) }), Mark(TEXT("b")), Mark(TEXT("c"), { Turn(90.0), Turn(-90.0) }),
			Mark(TEXT("d"), { Beat(TEXT("lookAt")) }), Mark(TEXT("e")) };
		Marks[4].bWalkOn = true;
		const FTakePlan P = PlanTake(Marks, Options());
		TestEqual(TEXT("START with beats stays START"), P.Marks[0].RouteKind, FString(TEXT("START")));
		TestFalse(TEXT("no epsilon on START"), P.Marks[0].bHoldEpsilon);
		TestEqual(TEXT("PASS"), P.Marks[1].RouteKind, FString(TEXT("PASS")));
		TestEqual(TEXT("STOP"), P.Marks[2].RouteKind, FString(TEXT("STOP")));
		TestFalse(TEXT("turns that cancel still take time: no epsilon"), P.Marks[2].bHoldEpsilon);
		TestEqual(TEXT("STOP whose only beat has no time"), P.Marks[3].RouteKind, FString(TEXT("STOP")));
		TestTrue(TEXT("-> epsilon"), P.Marks[3].bHoldEpsilon);
		TestEqual(TEXT("walkOn last"), P.Marks[4].RouteKind, FString(TEXT("GOAL_PASS")));
		TestFalse(TEXT("PASS has no epsilon"), P.Marks[1].bHoldEpsilon);
	}
	return true;
}

//------------------------------------------------------------------------------------------------
// The JSON edge: the preview's input -> plan -> marks[].beats[] fields the manual beat editor reads.
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingJsonTest, "Json.OffsetAndDurationFields")
bool FRouteTimingJsonTest::RunTest(const FString&)
{
	const TCHAR* Input = TEXT(R"JSON({"marks":[
		{"name":"m001","beats":[]},
		{"name":"m002","beats":[
			{"name":"b001","kind":"idle","duration_seconds":2.0,"elastic":false,"until_shot_end":false,"turn_degrees":null},
			{"name":"b002","kind":"turn","duration_seconds":null,"turn_degrees":90},
			{"name":"b003","kind":"lookAround","duration_seconds":null,"provider":"p","variant":"v"},
			{"name":"b004","kind":"turn","face_direction":[0.0,1.0,0.0]}]},
		{"name":"m003","end_behavior":"stop","beats":[]}]})JSON");
	TSharedPtr<FJsonObject> Root;
	if (!TestTrue(TEXT("json parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(FString(Input)), Root) && Root.IsValid()))
	{
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* MarkValues = nullptr;
	Root->TryGetArrayField(TEXT("marks"), MarkValues);
	TArray<FMarkInput> Marks;
	FString Error;
	if (!TestTrue(TEXT("marks parse"), ParseMarksJson(*MarkValues, Marks, Error)))
	{
		return false;
	}
	TestEqual(TEXT("variant carried"), Marks[1].Beats[2].Variant, FString(TEXT("v")));
	TestTrue(TEXT("face_direction (0,1,0) is an absolute turn"), Marks[1].Beats[3].bAbsoluteTurn);
	TestNearlyEqual(TEXT("UE yaw of +Y is 90"), Marks[1].Beats[3].FaceYawDeg.Get(-999.0), 90.0, 1e-9);
	TestFalse(TEXT("null turn_degrees is unauthored"), Marks[1].Beats[0].TurnDegrees.IsSet());

	const FTakePlan P = PlanTake(Marks, Options());
	const FMarkPlan& M = Mid(P);
	const TSharedRef<FJsonObject> Idle0 = BeatPlanToJson(M.Beats[0]);
	const TSharedRef<FJsonObject> Turn1 = BeatPlanToJson(M.Beats[1]);
	const TSharedRef<FJsonObject> Look = BeatPlanToJson(M.Beats[2]);
	const TSharedRef<FJsonObject> After = BeatPlanToJson(M.Beats[3]);

	double V = -1.0;
	TestTrue(TEXT("idle offset_seconds"), Idle0->TryGetNumberField(TEXT("offset_seconds"), V) && FMath::IsNearlyEqual(V, 0.0));
	TestTrue(TEXT("idle duration_seconds"), Idle0->TryGetNumberField(TEXT("duration_seconds"), V) && FMath::IsNearlyEqual(V, 2.0));
	TestTrue(TEXT("turn offset_seconds"), Turn1->TryGetNumberField(TEXT("offset_seconds"), V) && FMath::IsNearlyEqual(V, 2.0));
	TestTrue(TEXT("turn duration_seconds"), Turn1->TryGetNumberField(TEXT("duration_seconds"), V) && FMath::IsNearlyEqual(V, 0.75));
	TestTrue(TEXT("lookAround offset known"), Look->TryGetNumberField(TEXT("offset_seconds"), V) && FMath::IsNearlyEqual(V, 2.75));
	TestTrue(TEXT("lookAround duration is JSON null"), Look->HasField(TEXT("duration_seconds")) && Look->GetField<EJson::None>(TEXT("duration_seconds"))->IsNull());
	TestEqual(TEXT("lookAround timing"), Look->GetStringField(TEXT("timing")), FString(TEXT("duration_unknown_until_baked")));
	TestTrue(TEXT("doc 84: lookAround clip is JSON null (no resolver)"), Look->HasField(TEXT("clip")) && Look->GetField<EJson::None>(TEXT("clip"))->IsNull());
	TestTrue(TEXT("the beat after it has a null offset"), After->HasField(TEXT("offset_seconds")) && After->GetField<EJson::None>(TEXT("offset_seconds"))->IsNull());
	TestTrue(TEXT("status kept"), Idle0->GetStringField(TEXT("status")) == TEXT("modeled"));
	return true;
}

// ================================================================================================
// Doc 82 - the second preview pass (PlanAndSolve) and beat playback (BuildPlaySteps). Still no world: the solve is a fake that
// hands back a fixed polyline, which is exactly the contract the preview / bake callbacks fulfil with the real navmesh solve.
// ================================================================================================

namespace
{
	/** START (0,0) -> m002 (500,0) -> m003 (500,400): arrives at m002 travelling +X (yaw 0), at m003 travelling +Y (yaw 90). */
	void BaPath(TheatreRouteTiming::FSolvedPath& Out)
	{
		Out.Points = { FVector(0, 0, 0), FVector(500, 0, 0), FVector(500, 400, 0) };
		Out.MarkPointIndex = { 0, 1, 2 };
	}

	/** A mark plan with its arrival yaw given (what PlanAndSolve feeds the plan after the first solve). */
	TheatreRouteTiming::FMarkPlan MidPlan(TArray<TheatreRouteTiming::FBeatInput> Beats, TOptional<double> ArrivalYaw)
	{
		TArray<TheatreRouteTiming::FMarkInput> Marks = Take(MoveTemp(Beats));
		Marks[1].ArrivalYawDeg = ArrivalYaw;
		return TheatreRouteTiming::PlanTake(Marks, Options()).Marks[1];
	}

	double SumBudgets(const TArray<TheatreRouteTiming::FPlayStep>& Steps)
	{
		double Sum = 0.0;
		for (const TheatreRouteTiming::FPlayStep& S : Steps)
		{
			Sum += S.BudgetSeconds;
		}
		return Sum;
	}
}

//------------------------------------------------------------------------------------------------
// A faceDirection turn is "unknown until baked" on the first solve; the arrival heading off the solved path times it, and the take
// is solved a second time with the real hold.
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingTwoPassFaceDirectionTest, "TwoPass.FaceDirectionTimedOnSecondSolve")
bool FRouteTimingTwoPassFaceDirectionTest::RunTest(const FString&)
{
	TArray<double> FedHolds;
	auto Solve = [&FedHolds](const FTakePlan& Plan, FSolvedPath& Out)
	{
		FedHolds.Add(Plan.Marks[1].SolverHoldSeconds);
		BaPath(Out);
		return true;
	};
	FTwoPassResult R;
	TestTrue(TEXT("solves"), PlanAndSolve(Take({ FaceYaw(90.0) }), Options(), Solve, R));
	TestEqual(TEXT("two solves"), R.NumSolves, 2);
	if (TestEqual(TEXT("the callback ran twice"), FedHolds.Num(), 2))
	{
		TestNearlyEqual(TEXT("pass 1 fed the STOP epsilon (the angle was unknown)"), FedHolds[0], GStopEpsilonSeconds, 1e-12);
		TestNearlyEqual(TEXT("pass 2 fed the timed turn: 90 / 120"), FedHolds[1], 0.75, 1e-9);
	}
	TestNearlyEqual(TEXT("m002 arrives travelling +X"), R.ArrivalYawDeg[1].Get(-999.0), 0.0, 1e-9);
	TestNearlyEqual(TEXT("m003 arrives travelling +Y"), R.ArrivalYawDeg[2].Get(-999.0), 90.0, 1e-9);
	TestFalse(TEXT("START keeps the caller's (none here)"), R.ArrivalYawDeg[0].IsSet());
	const FMarkPlan& M = R.Plan.Marks[1];
	TestEqual(TEXT("timed now"), M.Beats[0].Timing, EBeatTiming::Timed);
	TestEqual(TEXT("modeled now"), M.Beats[0].Status, FString(TEXT("modeled")));
	TestNearlyEqual(TEXT("its duration"), M.Beats[0].DurationSeconds.Get(-1.0), 0.75, 1e-9);
	TestNearlyEqual(TEXT("its angle"), M.Beats[0].TurnDeg, 90.0, 1e-9);
	TestNearlyEqual(TEXT("departure facing = the face direction"), M.DepartureYawDeg.Get(-999.0), 90.0, 1e-9);
	TestFalse(TEXT("no longer a lower bound"), M.bLosesTime);
	TestTrue(TEXT("headings stable"), R.bHeadingsStable);
	TestEqual(TEXT("no notes"), R.Notes.Num(), 0);
	return true;
}

//------------------------------------------------------------------------------------------------
// A relative-turn-only take (the BA1 take) is solved ONCE: the headings only add facings, the solver inputs are bit-identical.
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingTwoPassRelativeOnlyTest, "TwoPass.RelativeOnlySolvesOnce")
bool FRouteTimingTwoPassRelativeOnlyTest::RunTest(const FString&)
{
	int32 Calls = 0;
	auto Solve = [&Calls](const FTakePlan&, FSolvedPath& Out)
	{
		++Calls;
		BaPath(Out);
		return true;
	};
	FTwoPassResult R;
	TestTrue(TEXT("solves"), PlanAndSolve(Take({ Idle(2.0), Turn(90.0) }), Options(), Solve, R));
	TestEqual(TEXT("one solve"), R.NumSolves, 1);
	TestEqual(TEXT("the callback ran once"), Calls, 1);
	const FMarkPlan& M = R.Plan.Marks[1];
	TestNearlyEqual(TEXT("the BA1 hold is untouched"), M.SolverHoldSeconds, 2.75, 1e-12);
	TestNearlyEqual(TEXT("the turn now has an absolute facing: 0 + 90"), M.Beats[1].FacingYawAfterDeg.Get(-999.0), 90.0, 1e-9);
	TestNearlyEqual(TEXT("and so does the mark"), M.DepartureYawDeg.Get(-999.0), 90.0, 1e-9);
	return true;
}

//------------------------------------------------------------------------------------------------
// The arrival-heading rule: walk back past segments shorter than 1 cm; Z is ignored; no heading at START or with nothing usable.
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingArrivalYawTest, "TwoPass.ArrivalHeadingRule")
bool FRouteTimingArrivalYawTest::RunTest(const FString&)
{
	const TArray<FVector> Points = { FVector(0, 0, 0), FVector(100, 0, 50), FVector(100, 0.5, 0) };
	TestNearlyEqual(TEXT("the 0.5 cm stub is skipped: heading from (0,0)"), ArrivalYawAt(Points, 2).Get(-999.0),
		FMath::RadiansToDegrees(FMath::Atan2(0.5, 100.0)), 1e-9);
	TestNearlyEqual(TEXT("Z does not tilt it"), ArrivalYawAt(Points, 1).Get(-999.0), 0.0, 1e-9);
	TestFalse(TEXT("START has no arrival"), ArrivalYawAt(Points, 0).IsSet());
	TestFalse(TEXT("an invalid index has none"), ArrivalYawAt(Points, 7).IsSet());
	const TArray<FVector> Stacked = { FVector(5, 5, 0), FVector(5.2, 5, 0), FVector(5, 5.3, 0) };
	TestFalse(TEXT("no segment of 1 cm: unknown, never 0"), ArrivalYawAt(Stacked, 2).IsSet());
	TestNearlyEqual(TEXT("travelling -Y is yaw -90"), ArrivalYawAt({ FVector(0, 0, 0), FVector(0, -10, 0) }, 1).Get(-999.0), -90.0, 1e-9);
	return true;
}

//------------------------------------------------------------------------------------------------
// A failed solve stops the two passes; a heading that moves between the solves is reported, not hidden.
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingTwoPassFailureTest, "TwoPass.FailureAndMovedHeading")
bool FRouteTimingTwoPassFailureTest::RunTest(const FString&)
{
	{
		auto Fails = [](const FTakePlan&, FSolvedPath&) { return false; };
		FTwoPassResult R;
		TestFalse(TEXT("a failed first solve fails"), PlanAndSolve(Take({ FaceYaw(90.0) }), Options(), Fails, R));
		TestEqual(TEXT("after one solve"), R.NumSolves, 1);
	}
	{
		int32 Calls = 0;
		auto Moves = [&Calls](const FTakePlan&, FSolvedPath& Out)
		{
			BaPath(Out);
			if (++Calls == 2)
			{
				Out.Points[0] = FVector(0, -300, 0); // pass 2 comes into m002 from another direction
			}
			return true;
		};
		FTwoPassResult R;
		TestTrue(TEXT("still succeeds"), PlanAndSolve(Take({ FaceYaw(90.0) }), Options(), Moves, R));
		TestEqual(TEXT("two solves"), R.NumSolves, 2);
		TestFalse(TEXT("flagged unstable"), R.bHeadingsStable);
		if (TestEqual(TEXT("one note"), R.Notes.Num(), 1))
		{
			TestTrue(TEXT("names the mark"), R.Notes[0].Contains(TEXT("m002")));
		}
	}
	return true;
}

//------------------------------------------------------------------------------------------------
// THE brief's case: [turn +90, idle 2, turn -90] plays turn, wait, turn back - three steps in authored order, never one summed turn.
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingPlaybackOrderTest, "Playback.TurnIdleTurnPlaysInOrder")
bool FRouteTimingPlaybackOrderTest::RunTest(const FString&)
{
	const FMarkPlan M = MidPlan({ Turn(90.0), Idle(2.0), Turn(-90.0) }, 10.0);
	TArray<FPlayStep> Steps;
	FString Refusal;
	TestTrue(TEXT("playable"), BuildPlaySteps(M, TestTurnRateDegS, Steps, Refusal));
	TestTrue(TEXT("no refusal"), Refusal.IsEmpty());
	if (TestEqual(TEXT("three steps"), Steps.Num(), 3))
	{
		TestEqual(TEXT("1: turn"), Steps[0].Kind, EPlayStep::Turn);
		TestNearlyEqual(TEXT("1: to 10 + 90"), Steps[0].TargetYawDeg, 100.0, 1e-9);
		TestNearlyEqual(TEXT("1: +90"), Steps[0].TurnDeg, 90.0, 1e-9);
		TestNearlyEqual(TEXT("1: 0.75 s"), Steps[0].BudgetSeconds, 0.75, 1e-9);
		TestEqual(TEXT("2: hold"), Steps[1].Kind, EPlayStep::Hold);
		TestNearlyEqual(TEXT("2: 2 s"), Steps[1].BudgetSeconds, 2.0, 1e-9);
		TestEqual(TEXT("3: turn"), Steps[2].Kind, EPlayStep::Turn);
		TestNearlyEqual(TEXT("3: back to 10"), Steps[2].TargetYawDeg, 10.0, 1e-9);
		TestNearlyEqual(TEXT("3: -90 (left)"), Steps[2].TurnDeg, -90.0, 1e-9);
		TestEqual(TEXT("each step names its beat"), Steps[2].BeatName, FString(TEXT("b003")));
		TestNearlyEqual(TEXT("the last target IS the plan's departure facing"), Steps.Last().TargetYawDeg, M.DepartureYawDeg.Get(-999.0), 1e-12);
	}
	TestNearlyEqual(TEXT("the steps fill exactly the hold the solver was fed"), SumBudgets(Steps), M.SolverHoldSeconds, 1e-9);
	return true;
}

//------------------------------------------------------------------------------------------------
// D16(5) per turn beat: the slack (duration - turn time) is stood BEFORE the turn; float noise never becomes a one-step hold.
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingPlaybackSlackTest, "Playback.TurnSlackIsHeldFirst")
bool FRouteTimingPlaybackSlackTest::RunTest(const FString&)
{
	TArray<FPlayStep> Steps;
	FString Refusal;
	TestTrue(TEXT("playable"), BuildPlaySteps(MidPlan({ Turn(90.0, 3.0) }, 0.0), TestTurnRateDegS, Steps, Refusal));
	if (TestEqual(TEXT("one step"), Steps.Num(), 1))
	{
		TestNearlyEqual(TEXT("the beat's 3 s"), Steps[0].BudgetSeconds, 3.0, 1e-9);
		TestNearlyEqual(TEXT("of which the turn is 0.75 s"), Steps[0].PlannedTurnSeconds, 0.75, 1e-9);
	}
	TestNearlyEqual(TEXT("hold before the turn = 3 - 0.75"), HoldBeforeTurnSeconds(3.0, 0.75), 2.25, 1e-12);
	TestEqual(TEXT("float noise is no hold"), HoldBeforeTurnSeconds(0.75, 0.75 - 1e-7), 0.0);
	TestEqual(TEXT("a turn longer than the budget holds nothing"), HoldBeforeTurnSeconds(0.75, 1.0), 0.0);

	// GenAnim's STOP {hold 3, turn 90} and the Route beats [idle 2.25, turn 90] play the same 3 s (doc 81's parity mapping).
	const FMarkPlan Parity = MidPlan({ Idle(3.0 - 90.0 / TestTurnRateDegS), Turn(90.0) }, 0.0);
	TestTrue(TEXT("parity take playable"), BuildPlaySteps(Parity, TestTurnRateDegS, Steps, Refusal));
	TestNearlyEqual(TEXT("= GenAnim's departure delay max(3, 0.75)"), SumBudgets(Steps), 3.0, 1e-9);
	return true;
}

//------------------------------------------------------------------------------------------------
// The driver turns the short way: 180 deg and more are split into chunks that each turn the AUTHORED way.
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingPlaybackSplitTest, "Playback.LargeTurnsAreSplit")
bool FRouteTimingPlaybackSplitTest::RunTest(const FString&)
{
	TArray<FPlayStep> Steps;
	FString Refusal;
	{
		// From 100, +180: a single target of -80 would read as -180 (left) to the driver.
		TestTrue(TEXT("180 playable"), BuildPlaySteps(MidPlan({ Turn(180.0, 2.0) }, 100.0), TestTurnRateDegS, Steps, Refusal));
		if (TestEqual(TEXT("180 -> two chunks"), Steps.Num(), 2))
		{
			TestNearlyEqual(TEXT("chunk 1 +90 to 190 = -170"), Steps[0].TargetYawDeg, -170.0, 1e-9);
			TestNearlyEqual(TEXT("chunk 2 lands on 280 = -80"), Steps[1].TargetYawDeg, -80.0, 1e-9);
			TestTrue(TEXT("both turn right"), Steps[0].TurnDeg > 0.0 && Steps[1].TurnDeg > 0.0);
			TestNearlyEqual(TEXT("the beat's 0.5 s slack rides on the first chunk"), Steps[0].BudgetSeconds, 0.75 + 0.5, 1e-9);
			TestNearlyEqual(TEXT("the second is its turn only"), Steps[1].BudgetSeconds, 0.75, 1e-9);
		}
	}
	{
		TestTrue(TEXT("-270 playable"), BuildPlaySteps(MidPlan({ Turn(-270.0) }, 0.0), TestTurnRateDegS, Steps, Refusal));
		if (TestEqual(TEXT("-270 -> two chunks"), Steps.Num(), 2))
		{
			TestNearlyEqual(TEXT("-135"), Steps[0].TurnDeg, -135.0, 1e-9);
			TestNearlyEqual(TEXT("to -135"), Steps[0].TargetYawDeg, -135.0, 1e-9);
			TestNearlyEqual(TEXT("to -270 = 90"), Steps[1].TargetYawDeg, 90.0, 1e-9);
			TestNearlyEqual(TEXT("2.25 s in total"), SumBudgets(Steps), 2.25, 1e-9);
		}
	}
	{
		TestTrue(TEXT("360 playable"), BuildPlaySteps(MidPlan({ Turn(360.0) }, 0.0), TestTurnRateDegS, Steps, Refusal));
		TestEqual(TEXT("360 -> three chunks (one 360 target would be discarded as 0)"), Steps.Num(), 3);
		TestNearlyEqual(TEXT("3 s"), SumBudgets(Steps), 3.0, 1e-9);
	}
	{
		TestTrue(TEXT("179 playable"), BuildPlaySteps(MidPlan({ Turn(179.0) }, 0.0), TestTurnRateDegS, Steps, Refusal));
		TestEqual(TEXT("179 stays one step"), Steps.Num(), 1);
	}
	return true;
}

//------------------------------------------------------------------------------------------------
// faceDirection: the step targets the face yaw; START uses the caller's (placed) yaw.
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingPlaybackFaceDirectionTest, "Playback.FaceDirection")
bool FRouteTimingPlaybackFaceDirectionTest::RunTest(const FString&)
{
	TArray<FPlayStep> Steps;
	FString Refusal;
	TestTrue(TEXT("playable"), BuildPlaySteps(MidPlan({ FaceYaw(-170.0) }, 170.0), TestTurnRateDegS, Steps, Refusal));
	if (TestEqual(TEXT("one step"), Steps.Num(), 1))
	{
		TestNearlyEqual(TEXT("the short way: +20"), Steps[0].TurnDeg, 20.0, 1e-9);
		TestNearlyEqual(TEXT("onto the face yaw"), Steps[0].TargetYawDeg, -170.0, 1e-9);
	}
	TArray<FMarkInput> Marks = Take({});
	Marks[0].Beats = { FaceYaw(45.0) };
	Marks[0].Beats[0].Name = TEXT("b001");
	Marks[0].ArrivalYawDeg = -45.0; // START: the slot's placed yaw (D16(3)), which the bake knows
	const FMarkPlan Start = PlanTake(Marks, Options()).Marks[0];
	TestTrue(TEXT("START playable"), BuildPlaySteps(Start, TestTurnRateDegS, Steps, Refusal));
	TestNearlyEqual(TEXT("START: from the placed -45 to 45 = +90"), Steps.Num() == 1 ? Steps[0].TurnDeg : -999.0, 90.0, 1e-9);
	return true;
}

//------------------------------------------------------------------------------------------------
// Refusals: montage beats (even with an authored duration), lookAt, moment, unresolved turns, a misplaced untilShotEnd. Each names
// the mark and the beat; none is ever played as a hold of its length or skipped.
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingPlaybackRefusalsTest, "Playback.Refusals")
bool FRouteTimingPlaybackRefusalsTest::RunTest(const FString&)
{
	TArray<FPlayStep> Steps;
	FString Refusal;
	auto Refuses = [&](const TCHAR* Label, const FMarkPlan& M, const TCHAR* MustContain)
	{
		const bool bOk = BuildPlaySteps(M, TestTurnRateDegS, Steps, Refusal);
		TestFalse(FString::Printf(TEXT("%s: refused"), Label), bOk);
		TestEqual(FString::Printf(TEXT("%s: no steps"), Label), Steps.Num(), 0);
		TestTrue(FString::Printf(TEXT("%s: reason '%s' contains '%s'"), Label, *Refusal, MustContain), Refusal.Contains(MustContain));
		TestTrue(FString::Printf(TEXT("%s: names the mark"), Label), Refusal.StartsWith(TEXT("mark m002 beat ")));
	};

	FBeatInput LookAround = Beat(TEXT("lookAround"));
	LookAround.DurationSeconds = 2.0; // "timed" - and still refused: holding still for 2 s would be a fake
	Refuses(TEXT("lookAround with a duration"), MidPlan({ Idle(1.0), LookAround }, 0.0), TEXT("montage"));
	// 2026-11-11 (sitOn S3): a sit anywhere but the GOAL's last beat needs stand-up (not built); stand-up itself is not built.
	Refuses(TEXT("sitOn mid-route"), MidPlan({ Beat(TEXT("sitOn")) }, 0.0), TEXT("stand-up"));
	Refuses(TEXT("standUp"), MidPlan({ Beat(TEXT("standUp")) }, 0.0), TEXT("not built yet"));
	Refuses(TEXT("lookAt"), MidPlan({ Beat(TEXT("lookAt")) }, 0.0), TEXT("S4"));
	Refuses(TEXT("moment"), MidPlan({ Beat(TEXT("moment")) }, 0.0), TEXT("island"));
	Refuses(TEXT("faceDirection, no arrival heading"), MidPlan({ FaceYaw(90.0) }, TOptional<double>()), TEXT("arriv"));
	FBeatInput Target = Beat(TEXT("turn"));
	Target.bAbsoluteTurn = true; // a target: FaceYawDeg unset
	Refuses(TEXT("turn toward a target"), MidPlan({ Target }, 0.0), TEXT("target"));
	Refuses(TEXT("relative turn, no arrival heading"), MidPlan({ Turn(90.0) }, TOptional<double>()), TEXT("arrival heading"));
	FBeatInput UntilEnd = Beat(TEXT("idle"));
	UntilEnd.bUntilShotEnd = true;
	Refuses(TEXT("untilShotEnd on a STOP"), MidPlan({ UntilEnd }, 0.0), TEXT("GOAL"));

	// Not refusals: an elastic idle in a moment-free take is 0 s (nothing to play); untilShotEnd as the GOAL's last beat stands.
	FBeatInput Elastic = Beat(TEXT("idle"));
	Elastic.bElastic = true;
	TestTrue(TEXT("elastic 0 s: playable"), BuildPlaySteps(MidPlan({ Elastic }, 0.0), TestTurnRateDegS, Steps, Refusal));
	TestEqual(TEXT("elastic 0 s: nothing to play"), Steps.Num(), 0);
	TArray<FMarkInput> Marks = Take({});
	Marks[2].Beats = { Idle(3.0), UntilEnd };
	Marks[2].Beats[0].Name = TEXT("b001");
	Marks[2].Beats[1].Name = TEXT("b002");
	const FMarkPlan Goal = PlanTake(Marks, Options()).Marks[2];
	TestTrue(TEXT("GOAL [idle 3, untilShotEnd]: playable"), BuildPlaySteps(Goal, TestTurnRateDegS, Steps, Refusal));
	TestEqual(TEXT("one hold; the untilShotEnd is the standing that follows"), Steps.Num(), 1);
	return true;
}

//------------------------------------------------------------------------------------------------
// Doc 84: a look-around with a resolved clip plays as ONE Montage step - a hold of max(authored, clip) carrying the clip - in authored
// order with the other beats; without a clip it is refused (never a hold of its length). The preview and the bake build these steps from
// the same plan, so the beat's offset / duration here are what both report.
//------------------------------------------------------------------------------------------------
ROUTE_TIMING_TEST(FRouteTimingPlaybackLookAroundTest, "Playback.LookAroundMontage")
bool FRouteTimingPlaybackLookAroundTest::RunTest(const FString&)
{
	FOptions O = Options();
	O.ResolveAnimClip = [](const FBeatInput& In, FBeatClip& OutClip, FString& OutWhyNot)
	{
		if (In.Kind != TEXT("lookAround"))
		{
			OutWhyNot = TEXT("not a look-around");
			return false;
		}
		OutClip.ObjectPath = In.Variant.IsEmpty() ? FString(TEXT("/Game/Anims/Default_LookAround.Default_LookAround")) : In.Variant;
		OutClip.Seconds = 3.2;
		OutClip.Source = TEXT("test");
		return true;
	};
	auto Plan = [&O](TArray<FBeatInput> Beats)
	{
		TArray<FMarkInput> Marks = Take(MoveTemp(Beats));
		Marks[1].ArrivalYawDeg = 0.0;
		return PlanTake(Marks, O).Marks[1];
	};
	TArray<FPlayStep> Steps;
	FString Refusal;

	// [lookAround] alone: one Montage step, budget = the clip, the mark holds it.
	const FMarkPlan Alone = Plan({ Beat(TEXT("lookAround")) });
	TestNearlyEqual(TEXT("alone: hold = the clip"), Alone.HoldSeconds, 3.2, 1e-9);
	TestFalse(TEXT("alone: a firm STOP, not epsilon"), Alone.bHoldEpsilon);
	TestTrue(TEXT("alone: playable"), BuildPlaySteps(Alone, TestTurnRateDegS, Steps, Refusal));
	if (TestEqual(TEXT("alone: one step"), Steps.Num(), 1))
	{
		TestTrue(TEXT("alone: a Montage step"), Steps[0].Kind == EPlayStep::Montage);
		TestNearlyEqual(TEXT("alone: budget"), Steps[0].BudgetSeconds, 3.2, 1e-9);
		TestNearlyEqual(TEXT("alone: clip seconds"), Steps[0].ClipSeconds, 3.2, 1e-9);
		TestEqual(TEXT("alone: the default clip"), Steps[0].ClipPath, FString(TEXT("/Game/Anims/Default_LookAround.Default_LookAround")));
	}

	// The variant overrides; authored slack is stood AFTER the clip (one step, budget = authored).
	FBeatInput Pinned = Beat(TEXT("lookAround"));
	Pinned.Variant = TEXT("/Game/Anims/Other.Other");
	Pinned.DurationSeconds = 5.0;
	TestTrue(TEXT("pinned: playable"), BuildPlaySteps(Plan({ Pinned }), TestTurnRateDegS, Steps, Refusal));
	if (TestEqual(TEXT("pinned: one step"), Steps.Num(), 1))
	{
		TestEqual(TEXT("pinned: the variant's clip"), Steps[0].ClipPath, FString(TEXT("/Game/Anims/Other.Other")));
		TestNearlyEqual(TEXT("pinned: budget = the authored 5 s"), Steps[0].BudgetSeconds, 5.0, 1e-9);
		TestNearlyEqual(TEXT("pinned: of which the clip 3.2 s"), Steps[0].ClipSeconds, 3.2, 1e-9);
	}

	// In authored order with the others: [turn +90, lookAround, idle 1] -> Turn, Montage, Hold; offsets add up.
	const FMarkPlan Mixed = Plan({ Turn(90.0), Beat(TEXT("lookAround")), Idle(1.0) });
	TestNearlyEqual(TEXT("mixed: the look-around starts after the 0.75 s turn"), Mixed.Beats[1].OffsetSeconds.Get(-1.0), 0.75, 1e-9);
	TestNearlyEqual(TEXT("mixed: the idle after the clip"), Mixed.Beats[2].OffsetSeconds.Get(-1.0), 3.95, 1e-9);
	TestNearlyEqual(TEXT("mixed: hold"), Mixed.HoldSeconds, 4.95, 1e-9);
	TestTrue(TEXT("mixed: playable"), BuildPlaySteps(Mixed, TestTurnRateDegS, Steps, Refusal));
	if (TestEqual(TEXT("mixed: three steps"), Steps.Num(), 3))
	{
		TestTrue(TEXT("mixed: turn first"), Steps[0].Kind == EPlayStep::Turn);
		TestTrue(TEXT("mixed: then the montage"), Steps[1].Kind == EPlayStep::Montage);
		TestTrue(TEXT("mixed: then the hold"), Steps[2].Kind == EPlayStep::Hold);
		TestNearlyEqual(TEXT("mixed: budgets sum to the hold"), SumBudgets(Steps), Mixed.HoldSeconds, 1e-9);
	}

	// No clip (no resolver): refused with the plan's reason, even with an authored duration (a hold of its length would be a fake).
	FBeatInput NoClip = Beat(TEXT("lookAround"));
	NoClip.DurationSeconds = 2.0;
	TestFalse(TEXT("no clip: refused"), BuildPlaySteps(MidPlan({ NoClip }, 0.0), TestTurnRateDegS, Steps, Refusal));
	TestTrue(TEXT("no clip: says no clip was resolved"), Refusal.Contains(TEXT("no animation clip was resolved")));

	// standUp stays refused even when a clip resolves (doc 84 step 9, S4/S5 - not built).
	FOptions Any = Options();
	Any.ResolveAnimClip = [](const FBeatInput&, FBeatClip& OutClip, FString&) { OutClip.ObjectPath = TEXT("/Game/A.A"); OutClip.Seconds = 2.0; return true; };
	TArray<FMarkInput> SitMarks = Take({ Beat(TEXT("standUp")) });
	SitMarks[1].ArrivalYawDeg = 0.0;
	TestFalse(TEXT("standUp with a clip: still refused"), BuildPlaySteps(PlanTake(SitMarks, Any).Marks[1], TestTurnRateDegS, Steps, Refusal));
	TestTrue(TEXT("standUp: says standing up is not built"), Refusal.Contains(TEXT("standing up")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
