// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreGenAnimSolver.h"
#include "Blocking/TheatreRouteInStride.h"
#include "Blocking/TheatreRouteTiming.h"
#include "Blocking/TheatreShotSimCommon.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Doc 103 (lead UAT 2026-11-03): pre-shot start + turn on arrival + the infeasible-leg refusal - the pure parts.
 *    Theatre.Route.InStride.StartSnap        SnapStartSeconds / DepartStep: unset / >= 0 -> 0; snapped to the step; clamped at -2 s
 *    Theatre.Route.InStride.Shift            ShiftSolveTimes moves marks and pieces; an exact no-op at 0
 *    Theatre.Route.InStride.PastMark         CheckPreShotSolve: mark 1 / a take-off before frame 1001 is refused; 0 start never is
 *    Theatre.Route.InStride.ArrivalOffset    ArrivalTurnLeadSeconds / ArrivalTurnOffsetDeg (the bake's offset schedule)
 *    Theatre.Route.InStride.PlanTurn         PlanTake with an onArrival turn: lead from the leg time, the beat keeps the rest, the solver
 *                                            gets the rest of the angle; no leg time = a standing turn; not first beat = ignored
 *    Theatre.Route.InStride.PlaySteps        BuildPlaySteps plays only the rest of the turn onto the same facing
 *    Theatre.Route.InStride.Infeasible       DescribeInfeasibleLeg: explicit walk at 14x refused with the sentence; auto / in-band not
 *    Theatre.Route.InStride.Fingerprint      WithRouteStridePart only when asked, last; "stride" is a CODE key
 *    Theatre.Route.InStride.StopRampAcrossPass  ApplyStopRampAcrossPass: the walk-around's PASS -> short GOAL is one braked walk (the
 *                                            bake's numbers within a frame); long legs / authored / pieces / mixed gaits untouched
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.InStride; Quit"
 */

namespace
{
	// Unique names: anonymous namespaces merge across a unity blob.
	TheatreRouteTiming::FBeatInput InStrideTurn(double Deg, bool bOnArrival)
	{
		TheatreRouteTiming::FBeatInput B;
		B.Name = TEXT("b001");
		B.Kind = TEXT("turn");
		B.TurnDegrees = Deg;
		B.bOnArrival = bOnArrival;
		return B;
	}

	TheatreGenAnimSolver::FGaitTable InStrideGaits()
	{
		TheatreGenAnimSolver::FGaitTable G;
		G.Rows[0] = { TEXT("walk"), 200.0, 300.0, 400.0 };
		G.Rows[1] = { TEXT("run"), 500.0, 500.0, 500.0 };
		G.Rows[2] = { TEXT("sprint"), 700.0, 456.6, 502.8 };
		G.RunFromCmS = 350.0;
		G.SprintFromCmS = 600.0;
		return G;
	}
}

#define INSTRIDE_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Theatre.Route.InStride." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

INSTRIDE_TEST(FRouteInStrideStartSnapTest, "StartSnap")
bool FRouteInStrideStartSnapTest::RunTest(const FString&)
{
	using namespace TheatreRouteInStride;
	const double Step = 1.0 / 72.0;
	TestEqual(TEXT("unset -> 0"), SnapStartSeconds(TOptional<double>(), Step), 0.0);
	TestEqual(TEXT("0 -> 0"), SnapStartSeconds(0.0, Step), 0.0);
	TestEqual(TEXT("positive -> 0"), SnapStartSeconds(0.3, Step), 0.0);
	TestEqual(TEXT("-0.5 on the 72 Hz grid = -36 steps"), SnapStartSeconds(-0.5, Step), -36.0 * Step);
	TestEqual(TEXT("-0.6 snaps to the nearest step (-43)"), DepartStep(SnapStartSeconds(-0.6, Step), Step), -43);
	TestEqual(TEXT("clamped at -2 s"), SnapStartSeconds(-9.0, Step), -144.0 * Step);
	TestEqual(TEXT("a tiny start snaps to 0, never positive"), SnapStartSeconds(-0.001, Step), 0.0);
	TestEqual(TEXT("depart step at 0 = 0"), DepartStep(0.0, Step), 0);
	TestEqual(TEXT("depart step -0.5 s = -36"), DepartStep(-36.0 * Step, Step), -36);
	return true;
}

INSTRIDE_TEST(FRouteInStrideShiftTest, "Shift")
bool FRouteInStrideShiftTest::RunTest(const FString&)
{
	TheatreGenAnimSolver::FSolveResult R;
	R.Marks.SetNum(2);
	R.Marks[0].ArrivalTimeSec = 0.0;
	R.Marks[0].DepartureTimeSec = 0.0;
	R.Marks[1].ArrivalTimeSec = 1.353;
	R.Marks[1].DepartureTimeSec = 2.517;
	R.TraversalPieces.SetNum(1);
	R.TraversalPieces[0].TakeOffTimeSec = 0.4;
	R.TraversalPieces[0].CrossingTimeSec = 0.6;
	R.TraversalPieces[0].LandingTimeSec = 0.9;
	const TheatreGenAnimSolver::FSolveResult Before = R;
	TheatreGenAnimSolver::ShiftSolveTimes(R, 0.0);
	TestTrue(TEXT("0: exactly nothing moves"), R.Marks[1].ArrivalTimeSec == Before.Marks[1].ArrivalTimeSec && R.TraversalPieces[0].LandingTimeSec == 0.9);
	TheatreGenAnimSolver::ShiftSolveTimes(R, -0.5);
	TestEqual(TEXT("START leaves at -0.5"), R.Marks[0].DepartureTimeSec, -0.5);
	TestEqual(TEXT("GOAL arrives 0.5 earlier"), R.Marks[1].ArrivalTimeSec, 0.853, 1e-12);
	TestEqual(TEXT("GOAL leaves 0.5 earlier"), R.Marks[1].DepartureTimeSec, 2.017, 1e-12);
	TestEqual(TEXT("piece take-off shifted"), R.TraversalPieces[0].TakeOffTimeSec, -0.1, 1e-12);
	TestEqual(TEXT("piece landing shifted"), R.TraversalPieces[0].LandingTimeSec, 0.4, 1e-12);
	return true;
}

INSTRIDE_TEST(FRouteInStridePastMarkTest, "PastMark")
bool FRouteInStridePastMarkTest::RunTest(const FString&)
{
	TheatreGenAnimSolver::FSolveResult R;
	R.Marks.SetNum(3);
	R.Marks[1].ArrivalTimeSec = 0.70;
	R.Marks[2].ArrivalTimeSec = 1.35;
	const TArray<FString> Names = { TEXT("m000"), TEXT("m001"), TEXT("m002") };
	TestTrue(TEXT("no pre-shot start: never refused"), TheatreRouteInStride::CheckPreShotSolve(R, Names).IsEmpty());
	TheatreGenAnimSolver::FSolveResult Shifted = R;
	TheatreGenAnimSolver::ShiftSolveTimes(Shifted, -0.5);
	TestTrue(TEXT("m001 at 0.20 s: fine"), TheatreRouteInStride::CheckPreShotSolve(Shifted, Names).IsEmpty());
	TheatreGenAnimSolver::FSolveResult Early = R;
	TheatreGenAnimSolver::ShiftSolveTimes(Early, -0.9);
	const FString Why = TheatreRouteInStride::CheckPreShotSolve(Early, Names);
	TestTrue(TEXT("m001 at -0.20 s: refused with the code"), Why.StartsWith(TheatreRouteInStride::GCodePastMark) && Why.Contains(TEXT("m001")));
	TheatreGenAnimSolver::FSolveResult Piece = Shifted;
	Piece.TraversalPieces.SetNum(1);
	Piece.TraversalPieces[0].ToMarkIndex = 1;
	Piece.TraversalPieces[0].TakeOffTimeSec = -0.05;
	TestTrue(TEXT("a take-off before the shot: refused"), TheatreRouteInStride::CheckPreShotSolve(Piece, Names).StartsWith(TheatreRouteInStride::GCodePastMark));
	return true;
}

INSTRIDE_TEST(FRouteInStrideArrivalOffsetTest, "ArrivalOffset")
bool FRouteInStrideArrivalOffsetTest::RunTest(const FString&)
{
	using namespace TheatreRouteInStride;
	TestEqual(TEXT("lead = the leg when the turn is longer"), ArrivalTurnLeadSeconds(1.164, 0.65), 0.65);
	TestEqual(TEXT("lead = the turn when the leg is longer"), ArrivalTurnLeadSeconds(0.5, 2.0), 0.5);
	TestEqual(TEXT("no leg: no lead"), ArrivalTurnLeadSeconds(1.0, 0.0), 0.0);
	const double Turn = -139.6, T = 139.6 / 120.0, Lead = 0.65;
	TestEqual(TEXT("before the window: 0"), ArrivalTurnOffsetDeg(Turn, T, Lead, -0.1), 0.0);
	TestEqual(TEXT("half the lead: the rate's share"), ArrivalTurnOffsetDeg(Turn, T, Lead, 0.325), -120.0 * 0.325, 1e-9);
	TestEqual(TEXT("at the arrival: the lead share"), ArrivalTurnOffsetDeg(Turn, T, Lead, Lead), Turn * Lead / T, 1e-9);
	TestEqual(TEXT("held after the arrival"), ArrivalTurnOffsetDeg(Turn, T, Lead, 5.0), Turn * Lead / T, 1e-9);
	TestEqual(TEXT("whole turn overlapped: the full angle"), ArrivalTurnOffsetDeg(90.0, 0.75, 0.75, 9.0), 90.0, 1e-9);
	return true;
}

INSTRIDE_TEST(FRouteInStridePlanTurnTest, "PlanTurn")
bool FRouteInStridePlanTurnTest::RunTest(const FString&)
{
	using namespace TheatreRouteTiming;
	FOptions O;
	O.TurnRateDegS = 120.0;
	TArray<FMarkInput> Marks;
	Marks.SetNum(2);
	Marks[0].Name = TEXT("m000");
	Marks[1].Name = TEXT("m001");
	Marks[1].Beats.Add(InStrideTurn(-120.0, true)); // 1.0 s standing

	// Pass 1 (no leg time yet): a standing turn, flagged.
	{
		const FTakePlan P = PlanTake(Marks, O);
		const FBeatPlan& B = P.Marks[1].Beats[0];
		TestTrue(TEXT("pass 1: flagged on arrival"), B.bOnArrival);
		TestEqual(TEXT("pass 1: no lead"), B.ArrivalLeadSeconds, 0.0);
		TestEqual(TEXT("pass 1: the whole turn standing"), B.DurationSeconds.Get(-1.0), 1.0, 1e-9);
		TestEqual(TEXT("pass 1: solver net turn = all of it"), P.Marks[1].NetTurnDeg, -120.0, 1e-9);
	}
	// Pass 2: the leg takes 0.6 s -> 0.6 s of the turn overlaps.
	Marks[1].ArrivalLegSeconds = 0.6;
	{
		const FTakePlan P = PlanTake(Marks, O);
		const FBeatPlan& B = P.Marks[1].Beats[0];
		TestEqual(TEXT("lead 0.6 s"), B.ArrivalLeadSeconds, 0.6, 1e-9);
		TestEqual(TEXT("-72 deg while arriving"), B.ArrivalLeadTurnDeg, -72.0, 1e-9);
		TestEqual(TEXT("0.4 s standing"), B.DurationSeconds.Get(-1.0), 0.4, 1e-9);
		TestEqual(TEXT("the hold is the rest"), P.Marks[1].HoldSeconds, 0.4, 1e-9);
		TestEqual(TEXT("solver gets the rest of the angle"), P.Marks[1].NetTurnDeg, -48.0, 1e-9);
		TestEqual(TEXT("the facing still ends on the whole turn"), B.FacingDeltaAfterDeg.Get(0.0), -120.0, 1e-9);
	}
	// The same take without onArrival: unchanged by the leg time.
	{
		TArray<FMarkInput> Plain = Marks;
		Plain[1].Beats[0].bOnArrival = false;
		const FTakePlan P = PlanTake(Plain, O);
		TestEqual(TEXT("standing turn untouched by a leg time"), P.Marks[1].Beats[0].DurationSeconds.Get(-1.0), 1.0, 1e-9);
		TestFalse(TEXT("not flagged"), P.Marks[1].Beats[0].bOnArrival);
	}
	// Not the first beat: ignored with the code.
	{
		TArray<FMarkInput> Second = Marks;
		FBeatInput Idle;
		Idle.Name = TEXT("b000");
		Idle.Kind = TEXT("idle");
		Idle.DurationSeconds = 0.5;
		Second[1].Beats.Insert(Idle, 0);
		const FTakePlan P = PlanTake(Second, O);
		TestEqual(TEXT("second beat: a standing turn"), P.Marks[1].Beats[1].ArrivalLeadSeconds, 0.0);
		TestTrue(TEXT("says why"), P.Marks[1].Beats[1].Reason.Contains(TheatreRouteInStride::GCodeArrivalTurnPlace));
	}
	return true;
}

INSTRIDE_TEST(FRouteInStridePlayStepsTest, "PlaySteps")
bool FRouteInStridePlayStepsTest::RunTest(const FString&)
{
	using namespace TheatreRouteTiming;
	FOptions O;
	O.TurnRateDegS = 120.0;
	TArray<FMarkInput> Marks;
	Marks.SetNum(2);
	Marks[0].Name = TEXT("m000");
	Marks[1].Name = TEXT("m001");
	Marks[1].ArrivalYawDeg = 62.0;
	Marks[1].ArrivalLegSeconds = 0.6;
	Marks[1].Beats.Add(InStrideTurn(-120.0, true));
	const FTakePlan P = PlanTake(Marks, O);
	TArray<FPlayStep> Steps;
	FString Refusal;
	TestTrue(TEXT("plays"), BuildPlaySteps(P.Marks[1], 120.0, Steps, Refusal));
	TestEqual(TEXT("one turn step"), Steps.Num(), 1);
	if (Steps.Num() == 1)
	{
		TestEqual(TEXT("turns the rest"), Steps[0].TurnDeg, -48.0, 1e-9);
		TestEqual(TEXT("onto the whole turn's facing"), Steps[0].TargetYawDeg, FMath::UnwindDegrees(62.0 - 120.0), 1e-9);
		TestEqual(TEXT("in the rest's time"), Steps[0].PlannedTurnSeconds, 0.4, 1e-9);
		TestEqual(TEXT("no slack"), Steps[0].BudgetSeconds, 0.4, 1e-9);
	}
	return true;
}

INSTRIDE_TEST(FRouteInStrideInfeasibleTest, "Infeasible")
bool FRouteInStrideInfeasibleTest::RunTest(const FString&)
{
	using namespace TheatreRouteInStride;
	const TheatreGenAnimSolver::FGaitTable G = InStrideGaits();
	TheatreGenAnimSolver::FLegResult Leg;
	Leg.GaitIndex = 0;
	Leg.bGaitExplicit = true;
	Leg.CruiseCmS = 2800.0;
	const TOptional<FString> Why = DescribeInfeasibleLeg(2, TEXT("m001"), TEXT("m002"), Leg, G);
	TestTrue(TEXT("explicit walk at 2800 cm/s: refused"), Why.IsSet());
	if (Why.IsSet())
	{
		TestEqual(TEXT("the sentence"), *Why, FString(TEXT("leg 2 (m001 -> m002) needs ~28.0 m/s; a walk tops out at ~3.5 m/s - add a pre-shot start, turn on arrival, or change the gait")));
	}
	Leg.CruiseCmS = 500.0; // 1.43x the walk band top: off-band but not refused
	TestFalse(TEXT("off-band but under 1.5x: not refused"), DescribeInfeasibleLeg(2, TEXT("a"), TEXT("b"), Leg, G).IsSet());
	Leg.CruiseCmS = 2800.0;
	Leg.bGaitExplicit = false;
	TestFalse(TEXT("auto legs stage, never refused here"), DescribeInfeasibleLeg(2, TEXT("a"), TEXT("b"), Leg, G).IsSet());
	Leg.bGaitExplicit = true;
	Leg.GaitIndex = 2;
	Leg.CruiseCmS = 1400.0; // sprint top = 980, 1.5x = 1470
	TestFalse(TEXT("sprint at 1400: not refused"), DescribeInfeasibleLeg(2, TEXT("a"), TEXT("b"), Leg, G).IsSet());
	Leg.CruiseCmS = 1500.0;
	TestTrue(TEXT("sprint at 1500: refused"), DescribeInfeasibleLeg(2, TEXT("a"), TEXT("b"), Leg, G).IsSet());
	return true;
}

INSTRIDE_TEST(FRouteInStrideFingerprintTest, "Fingerprint")
bool FRouteInStrideFingerprintTest::RunTest(const FString&)
{
	const FString Base = TEXT("genanim-fp/1;code=genanim-baker/2;engine=5.6;route=route-baker/12");
	TestEqual(TEXT("not asked: exact string"), TheatreGenAnim::WithRouteStridePart(Base, false), Base);
	const FString Stride = TheatreGenAnim::WithRouteStridePart(Base, true);
	TestEqual(TEXT("asked: appended last"), Stride, Base + TEXT(";stride=") + TheatreShotSim::GRouteStrideCodeVersion);
	TestTrue(TEXT("detected"), TheatreGenAnim::RouteFingerprintHasStride(Stride));
	TestFalse(TEXT("not on the base"), TheatreGenAnim::RouteFingerprintHasStride(Base));
	const TheatreGenAnim::FSolverDrift Bump = TheatreGenAnim::CompareSolverFingerprints(Base + TEXT(";stride=route-stride/0"), Stride);
	TestTrue(TEXT("a bump reads BAKE CODE CHANGED"), Bump.bDrift && Bump.bBakeCodeChanged);
	return true;
}

namespace
{
	/** The walk-around UAT's solve (cor sc_02 sh003, 2026-11-03 log): START -> PASS m002 (98 cm) -> GOAL m003 (119 cm), Neutral walk
	 *  200 / 548.5 / 73.2, times as Solve() gave them (leg 2 in its decelerate-only branch: "arrives" crossing the GOAL at ~150 cm/s). */
	TheatreGenAnimSolver::FSolveResult StopRampWalkAround(double InLastLegCm)
	{
		using namespace TheatreGenAnimSolver;
		FSolveResult R;
		R.Marks.SetNum(3);
		R.Marks[0].Kind = EMarkKind::Start;
		R.Marks[1].Kind = EMarkKind::Pass;
		R.Marks[2].Kind = EMarkKind::Goal;
		R.Legs.SetNum(3);
		for (int32 I = 1; I < 3; ++I)
		{
			R.Legs[I].GaitIndex = 0;
			R.Legs[I].CruiseCmS = 200.0;
		}
		R.Legs[1].RoundedLengthCm = 98.0;
		R.Legs[1].StartSpeedCmS = 0.0;
		R.Legs[1].EndSpeedCmS = 200.0;
		R.Legs[1].TravelSecondsSolved = 0.673;
		R.Legs[2].RoundedLengthCm = InLastLegCm;
		R.Legs[2].StartSpeedCmS = 200.0;
		R.Legs[2].TravelSecondsSolved = 0.681;
		R.Marks[1].ArrivalTimeSec = R.Marks[1].DepartureTimeSec = 0.673;
		R.Marks[2].ArrivalTimeSec = 1.354;
		R.Marks[2].DepartureTimeSec = 1.837;
		return R;
	}

	TheatreGenAnimSolver::FGaitTable StopRampNeutral()
	{
		TheatreGenAnimSolver::FGaitTable G = InStrideGaits();
		G.Rows[0] = { TEXT("walk"), 200.0, 548.5, 73.2 };
		return G;
	}
}

INSTRIDE_TEST(FRouteInStrideStopRampTest, "StopRampAcrossPass")
bool FRouteInStrideStopRampTest::RunTest(const FString&)
{
	using namespace TheatreGenAnimSolver;
	// The walk itself: a long walk from rest equals Solve()'s own trapezoid (accelerate, cruise, stop) exactly.
	double V = -1.0;
	double Peak = 0.0;
	TestEqual(TEXT("long walk = the trapezoid"), StopRampChainTimeSec(500.0, 500.0, 0.0, 200.0, 548.5, 73.2, V),
		SolveTrapezoidTimeSec(500.0, 0.0, 0.0, 200.0, 548.5, 73.2, Peak), 1e-9);
	TestEqual(TEXT("stops on the end"), V, 0.0, 1e-9);
	StopRampChainTimeSec(98.0, 217.0, 0.0, 200.0, 548.5, 73.2, V);
	TestEqual(TEXT("at the PASS it is on the ramp: sqrt(2 a d)"), V, FMath::Sqrt(2.0 * 73.2 * 119.0), 1e-9);
	StopRampChainTimeSec(0.0, 100.0, 300.0, 200.0, 548.5, 73.2, V);
	TestEqual(TEXT("a faster start drops onto the ramp"), V, FMath::Sqrt(2.0 * 73.2 * 100.0), 1e-9);

	// The UAT: the GOAL leg cannot stop from the PASS carry (200 > sqrt(2 x 73.2 x 119) = 132), so the chain is one walk of 217 cm.
	// Bake measured (rt_ad777de2, leaving at -0.5 s): m002 0.306 s, GOAL 2.069 s = 0.806 / 2.569 s from the departure.
	FSolveResult R = StopRampWalkAround(119.0);
	TestEqual(TEXT("one chain re-timed"), ApplyStopRampAcrossPass(R, StopRampNeutral()), 1);
	TestEqual(TEXT("PASS m002 on the ramp (bake 0.806 s)"), R.Marks[1].ArrivalTimeSec, 0.7892, 1e-3);
	TestEqual(TEXT("GOAL arrival (bake 2.569 s; was 1.354, crossing at 150 cm/s)"), R.Marks[2].ArrivalTimeSec, 2.5923, 1e-3);
	TestEqual(TEXT("GOAL keeps its hold after the new arrival"), R.Marks[2].DepartureTimeSec - R.Marks[2].ArrivalTimeSec, 0.483, 1e-9);
	TestEqual(TEXT("leg 2 = GOAL - PASS"), R.Legs[2].TravelSecondsSolved, R.Marks[2].ArrivalTimeSec - R.Marks[1].ArrivalTimeSec, 1e-9);
	TestEqual(TEXT("leg 2 carries in the ramp speed"), R.Legs[2].StartSpeedCmS, FMath::Sqrt(2.0 * 73.2 * 119.0), 1e-6);
	TestEqual(TEXT("leg 1 ends on it"), R.Legs[1].EndSpeedCmS, R.Legs[2].StartSpeedCmS, 1e-9);
	TestTrue(TEXT("says why"), R.Legs[2].Warnings.Num() == 1 && R.Legs[2].Warnings[0].Contains(TEXT("braked across the PASS")));
	ShiftSolveTimes(R, -0.5);
	TestEqual(TEXT("shifted: m002 after frame 1001 (no PRESHOT_PAST_MARK)"), R.Marks[1].ArrivalTimeSec, 0.2892, 1e-3);

	// Untouched: a last leg long enough to stop from the carry (Solve()'s answer is reachable).
	{
		FSolveResult Long = StopRampWalkAround(400.0);
		const FSolveResult Before = Long;
		TestEqual(TEXT("long GOAL leg: nothing re-timed"), ApplyStopRampAcrossPass(Long, StopRampNeutral()), 0);
		TestTrue(TEXT("long GOAL leg: times unchanged"), Long.Marks[2].ArrivalTimeSec == Before.Marks[2].ArrivalTimeSec && Long.Legs[2].Warnings.Num() == 0);
	}
	// Untouched: an authored travel time, a traversal piece, a different gait in the chain, a PASS with a hold.
	{
		FSolveResult T = StopRampWalkAround(119.0);
		T.Legs[2].bAuthoredTravel = true;
		TestEqual(TEXT("authored travel: not re-timed"), ApplyStopRampAcrossPass(T, StopRampNeutral()), 0);
		FSolveResult P = StopRampWalkAround(119.0);
		P.Legs[1].bHasTraversalPiece = true;
		TestEqual(TEXT("traversal piece: not re-timed"), ApplyStopRampAcrossPass(P, StopRampNeutral()), 0);
		FSolveResult G = StopRampWalkAround(119.0);
		G.Legs[1].GaitIndex = 1;
		TestEqual(TEXT("mixed gaits: not re-timed"), ApplyStopRampAcrossPass(G, StopRampNeutral()), 0);
		FSolveResult H = StopRampWalkAround(119.0);
		H.Marks[1].DepartureTimeSec += 0.25;
		TestEqual(TEXT("a PASS that holds: not re-timed"), ApplyStopRampAcrossPass(H, StopRampNeutral()), 0);
	}
	// A STOP chain moves every mark after it by its change; the leg after the STOP starts from rest and is not a chain.
	{
		FSolveResult S = StopRampWalkAround(119.0);
		S.Marks[2].Kind = EMarkKind::Stop;
		S.Marks.AddDefaulted();
		S.Marks[3].Kind = EMarkKind::Goal;
		S.Marks[3].ArrivalTimeSec = 5.0;
		S.Marks[3].DepartureTimeSec = 5.0;
		S.Legs.AddDefaulted();
		S.Legs[3].GaitIndex = 0;
		S.Legs[3].CruiseCmS = 200.0;
		S.Legs[3].RoundedLengthCm = 600.0;
		S.Legs[3].TravelSecondsSolved = 5.0 - 1.837;
		S.TraversalPieces.SetNum(1);
		S.TraversalPieces[0].ToMarkIndex = 3;
		S.TraversalPieces[0].TakeOffTimeSec = 3.0;
		TestEqual(TEXT("STOP chain re-timed once"), ApplyStopRampAcrossPass(S, StopRampNeutral()), 1);
		const double Delta = S.Marks[2].ArrivalTimeSec - 1.354;
		TestEqual(TEXT("the GOAL after it moves by the change"), S.Marks[3].ArrivalTimeSec, 5.0 + Delta, 1e-9);
		TestEqual(TEXT("a later piece moves too"), S.TraversalPieces[0].TakeOffTimeSec, 3.0 + Delta, 1e-9);
	}
	return true;
}

#undef INSTRIDE_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
