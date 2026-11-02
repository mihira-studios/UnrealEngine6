// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreGenAnimSolveWorld.h"
#include "Blocking/TheatreGenAnimSolver.h"
#include "Blocking/TheatreRouteJump.h"
#include "Blocking/TheatreRouteTraversal.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Route-baker/11 (lead 2026-10-23) - PURE, no world:
 *    Theatre.Route.AutoGait.*        an AUTO, blank-travel leg out of a PASS mark keeps the gait it arrives with (Route solves only,
 *                                    FSolveParams::bAutoGaitCarriesThroughPass; TheatreGenAnimSolver::AutoGaitCarriesThroughPass is the
 *                                    one rule, TheatreRouteTraversal::InitialLegGaits the planner's use of it). Off = GenAnim, unchanged.
 *    Theatre.Route.RunOffAcrossPass.* a run-off inside its reach crosses a PASS mark into an EXPLICIT slower leg and slows at the run-off
 *                                    decel to THAT leg's cruise - the solver's per-walk model, and the bake's resume rule
 *                                    (TheatreRouteJump::RunOffResumesOnLeg) stepped the way the bake samples it.
 *  The test gait table of the other solver tests: walk 200 / 500 / 100, run 500 / 700 / 300, sprint 700 / 450 / 500.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.AutoGait; Automation RunTests Theatre.Route.RunOffAcrossPass; Quit"
 */

#define ROUTE_AUTO_GAIT_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Theatre.Route." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
	// No using-directive: anonymous namespaces merge across a unity blob. Every helper carries the AutoGaitTest prefix.
	namespace AutoGaitTestGS = TheatreGenAnimSolver;
	namespace AutoGaitTestSW = TheatreGenAnimSolveWorld;

	constexpr double GAutoGaitTestDt = 1.0 / 72.0;
	/** Neutral sprint's measured stop decel - the run-off's rate (as TheatreRouteJumpLegTest). */
	constexpr double GAutoGaitTestRunOffCmS2 = 502.8;

	AutoGaitTestGS::FSolveParams AutoGaitTestParams(bool bCarry)
	{
		AutoGaitTestGS::FSolveParams Params;
		Params.Gaits.Rows[0] = { TEXT("walk"), 200.0, 500.0, 100.0 };
		Params.Gaits.Rows[1] = { TEXT("run"), 500.0, 700.0, 300.0 };
		Params.Gaits.Rows[2] = { TEXT("sprint"), 700.0, 450.0, 500.0 };
		Params.Gaits.RunFromCmS = 350.0;
		Params.Gaits.SprintFromCmS = 600.0;
		Params.TurnRateDegS = 120.0;
		Params.CornerSettings = TheatreNavCornerRounding::FSettings();
		Params.CornerSettings.MinRadiusCm = 50.0f;
		Params.CornerSettings.LatAccelCmS2 = 600.0f;
		Params.bAutoGaitCarriesThroughPass = bCarry;
		return Params;
	}

	struct FAutoGaitTestMark
	{
		double X = 0.0;
		const TCHAR* Gait = TEXT("");
		double HoldSeconds = 0.0;
		double TravelSeconds = -1.0;
	};

	/** Marks on a straight line (identity path: every mark is its own pathed point). */
	AutoGaitTestGS::FSolveResult AutoGaitTestSolve(const TArray<FAutoGaitTestMark>& In, bool bCarry)
	{
		TArray<AutoGaitTestGS::FMarkInput> Marks;
		TArray<FVector> Points;
		TArray<int32> Index;
		for (const FAutoGaitTestMark& M : In)
		{
			AutoGaitTestGS::FMarkInput MI;
			MI.LocationUE = FVector(M.X, 0.0, 0.0);
			MI.GaitName = M.Gait;
			MI.HoldSeconds = M.HoldSeconds;
			MI.TravelSeconds = M.TravelSeconds;
			Index.Add(Points.Add(MI.LocationUE));
			Marks.Add(MI);
		}
		return AutoGaitTestGS::Solve(Marks, Points, Index, TConstArrayView<float>(), AutoGaitTestParams(bCarry));
	}

	/** START (0, top 250) -> m1 at M1X (gait Gait1, a PASS) -> the GOAL at GoalX (gait Gait2); a jump on leg 1 takes off at 600, lands
	 *  at 800 at 615 cm/s and runs off at 502.8 in the sprint gait (TheatreRouteJumpLegTest's run-off course, with authored gaits). */
	AutoGaitTestGS::FSolveResult AutoGaitTestSolveRunOff(double M1X, const TCHAR* Gait1, double GoalX, const TCHAR* Gait2, bool bCarry,
		AutoGaitTestSW::FTraversalStitch& OutStitch)
	{
		const TArray<FVector> Locations = { FVector(0, 0, 250), FVector(M1X, 0, 250), FVector(GoalX, 0, 250) };
		AutoGaitTestSW::FTraversalLeg Leg;
		Leg.ToMarkIndex = 1;
		Leg.bJump = true;
		Leg.TakeOffUE = FVector(600, 0, 250);
		Leg.LandingUE = FVector(800, 0, 250);
		Leg.SecondsToHandBack = 41.0 * GAutoGaitTestDt;
		Leg.EntrySpeedCmS = 200.0;
		Leg.ExitSpeedCmS = 615.0;
		Leg.ClipGaitIndex = INDEX_NONE;
		Leg.Label = TEXT("jump to m1");
		Leg.RunOffDecelCmS2 = GAutoGaitTestRunOffCmS2;
		Leg.RunOffGaitIndex = 2;
		const TArray<AutoGaitTestSW::FTraversalLeg> Legs = { Leg };
		OutStitch = AutoGaitTestSW::StitchRouteWithTraversals(Locations, Legs,
			[](const FVector& A, const FVector& B, TArray<FVector>& Out, FString&) { Out = { A, B }; return true; });
		TArray<AutoGaitTestGS::FMarkInput> Marks;
		const TCHAR* Gaits[3] = { TEXT(""), Gait1, Gait2 };
		for (int32 I = 0; I < 3; ++I)
		{
			AutoGaitTestGS::FMarkInput MI;
			MI.LocationUE = Locations[I];
			MI.GaitName = Gaits[I];
			Marks.Add(MI);
		}
		AutoGaitTestGS::FSolveParams Params = AutoGaitTestParams(bCarry);
		Params.TraversalPieces = OutStitch.Pieces;
		return AutoGaitTestGS::Solve(Marks, OutStitch.Points, OutStitch.MarkWaypointIndex, TConstArrayView<float>(), Params);
	}
}

// ---- rule 1: the auto-gait carry ---------------------------------------------------------------------------------------------

ROUTE_AUTO_GAIT_TEST(FRouteAutoGaitRuleTest, "AutoGait.OneRule")
bool FRouteAutoGaitRuleTest::RunTest(const FString&)
{
	using AutoGaitTestGS::EMarkKind;
	TestTrue(TEXT("auto after a PASS, blank travel: carries"), AutoGaitTestGS::AutoGaitCarriesThroughPass(true, EMarkKind::Pass, TEXT(""), -1.0));
	TestTrue(TEXT("\"auto\" and an unknown name are auto too"), AutoGaitTestGS::AutoGaitCarriesThroughPass(true, EMarkKind::Pass, TEXT("AUTO"), -1.0)
		&& AutoGaitTestGS::AutoGaitCarriesThroughPass(true, EMarkKind::Pass, TEXT("amble"), -1.0));
	TestFalse(TEXT("rule off (GenAnim): never"), AutoGaitTestGS::AutoGaitCarriesThroughPass(false, EMarkKind::Pass, TEXT(""), -1.0));
	TestFalse(TEXT("after START: no"), AutoGaitTestGS::AutoGaitCarriesThroughPass(true, EMarkKind::Start, TEXT(""), -1.0));
	TestFalse(TEXT("after a STOP: no"), AutoGaitTestGS::AutoGaitCarriesThroughPass(true, EMarkKind::Stop, TEXT(""), -1.0));
	TestFalse(TEXT("an explicit gait: no (it is the director's word)"), AutoGaitTestGS::AutoGaitCarriesThroughPass(true, EMarkKind::Pass, TEXT("walk"), -1.0)
		|| AutoGaitTestGS::AutoGaitCarriesThroughPass(true, EMarkKind::Pass, TEXT("Run"), -1.0));
	TestFalse(TEXT("an authored time: no (staged as before)"), AutoGaitTestGS::AutoGaitCarriesThroughPass(true, EMarkKind::Pass, TEXT(""), 4.0));
	return true;
}

ROUTE_AUTO_GAIT_TEST(FRouteAutoGaitAfterPassTest, "AutoGait.AfterAPassInheritsTheArrivingGait")
bool FRouteAutoGaitAfterPassTest::RunTest(const FString&)
{
	// START -> m1 (explicit run, a PASS) -> m2 (auto, a PASS) -> GOAL (auto): both auto legs carry run, transitively, at run's cruise.
	const TArray<FAutoGaitTestMark> Course = { { 0.0 }, { 1000.0, TEXT("run") }, { 2000.0 }, { 3000.0 } };
	const AutoGaitTestGS::FSolveResult R = AutoGaitTestSolve(Course, true);
	if (!TestTrue(TEXT("solved"), R.bOk))
	{
		return false;
	}
	TestTrue(TEXT("leg 1: explicit run, not carried"), R.Legs[1].GaitIndex == 1 && R.Legs[1].bGaitExplicit && !R.Legs[1].bGaitCarried);
	TestTrue(TEXT("leg 2: auto, carries run at 500"), R.Legs[2].GaitIndex == 1 && R.Legs[2].bGaitWasAuto && R.Legs[2].bGaitCarried
		&& FMath::IsNearlyEqual(R.Legs[2].CruiseCmS, 500.0));
	TestTrue(TEXT("leg 3: carries the carried run (transitive)"), R.Legs[3].GaitIndex == 1 && R.Legs[3].bGaitCarried && FMath::IsNearlyEqual(R.Legs[3].CruiseCmS, 500.0));
	TestTrue(TEXT("leg 2 carries its 500 cm/s through m1 (no slow-down, no carry-in clamp)"), FMath::IsNearlyEqual(R.Legs[2].StartSpeedCmS, 500.0) && !R.Legs[2].bCarryInClamped);
	TestFalse(TEXT("no carry-in clamp warning anywhere"), R.Warnings.ContainsByPredicate([](const FString& W) { return W.Contains(TEXT("carry-in from the previous leg")); }));
	// The driven speeds / gaits the bake reads follow the carried leg.
	TestTrue(TEXT("the GOAL's driven point is driven at run 500"), FMath::IsNearlyEqual(R.DrivenLegSpeedCmS.Last(), 500.0f) && R.DrivenLegGaitIndex.Last() == 1);
	// Leg 2: 1000 cm at 500 from 500 = 2.0 s exactly.
	TestTrue(FString::Printf(TEXT("leg 2 takes 2.0 s (%.6f)"), R.Legs[2].TravelSecondsSolved), FMath::IsNearlyEqual(R.Legs[2].TravelSecondsSolved, 2.0, 1e-9));
	return true;
}

ROUTE_AUTO_GAIT_TEST(FRouteAutoGaitAfterStartOrStopTest, "AutoGait.AfterStartOrStopKeepsItsOwnChoice")
bool FRouteAutoGaitAfterStartOrStopTest::RunTest(const FString&)
{
	// After START: leg 1 auto = walk (nothing to carry).
	{
		const AutoGaitTestGS::FSolveResult R = AutoGaitTestSolve({ { 0.0 }, { 1000.0 } }, true);
		TestTrue(TEXT("after START: walk, not carried"), R.bOk && R.Legs[1].GaitIndex == 0 && !R.Legs[1].bGaitCarried);
	}
	// After a STOP (m1 run with a hold): the auto leg out of it walks, as before.
	{
		const AutoGaitTestGS::FSolveResult R = AutoGaitTestSolve({ { 0.0 }, { 1000.0, TEXT("run"), 1.0 }, { 2000.0 } }, true);
		TestTrue(TEXT("after a STOP: walk at 200, not carried"), R.bOk && R.Legs[2].GaitIndex == 0 && !R.Legs[2].bGaitCarried
			&& FMath::IsNearlyEqual(R.Legs[2].CruiseCmS, 200.0));
	}
	// After a PASS but with an authored time: staged exactly as with the rule off.
	{
		const AutoGaitTestGS::FSolveResult On = AutoGaitTestSolve({ { 0.0 }, { 1000.0, TEXT("run") }, { 2000.0, TEXT(""), 0.0, 2.5 } }, true);
		const AutoGaitTestGS::FSolveResult Off = AutoGaitTestSolve({ { 0.0 }, { 1000.0, TEXT("run") }, { 2000.0, TEXT(""), 0.0, 2.5 } }, false);
		TestTrue(TEXT("authored time: not carried"), On.bOk && !On.Legs[2].bGaitCarried);
		TestTrue(TEXT("authored time: the same staged solve as with the rule off"), Off.bOk && On.Legs[2].GaitIndex == Off.Legs[2].GaitIndex
			&& On.Legs[2].CruiseCmS == Off.Legs[2].CruiseCmS && On.Marks.Last().ArrivalTimeSec == Off.Marks.Last().ArrivalTimeSec);
	}
	// An explicit walk after a PASS stays walk.
	{
		const AutoGaitTestGS::FSolveResult R = AutoGaitTestSolve({ { 0.0 }, { 1000.0, TEXT("run") }, { 2000.0, TEXT("walk") } }, true);
		TestTrue(TEXT("explicit walk after a PASS: walk"), R.bOk && R.Legs[2].GaitIndex == 0 && !R.Legs[2].bGaitCarried);
	}
	return true;
}

ROUTE_AUTO_GAIT_TEST(FRouteAutoGaitOffIsUnchangedTest, "AutoGait.RuleOffIsTheGenAnimSolve")
bool FRouteAutoGaitOffIsUnchangedTest::RunTest(const FString&)
{
	// GenAnim never sets the flag: with it off the auto leg after the PASS walks (today's choice) and the whole result is the one a
	// default FSolveParams (no flag member touched) gives - bit for bit. (The gate itself, sh001 md5 a0384c7a, is the lead's run.)
	const TArray<FAutoGaitTestMark> Course = { { 0.0 }, { 1000.0, TEXT("run") }, { 2000.0 }, { 3000.0 } };
	const AutoGaitTestGS::FSolveResult Off = AutoGaitTestSolve(Course, false);
	TArray<AutoGaitTestGS::FMarkInput> Marks;
	TArray<FVector> Points;
	TArray<int32> Index;
	for (const FAutoGaitTestMark& M : Course)
	{
		AutoGaitTestGS::FMarkInput MI;
		MI.LocationUE = FVector(M.X, 0.0, 0.0);
		MI.GaitName = M.Gait;
		Index.Add(Points.Add(MI.LocationUE));
		Marks.Add(MI);
	}
	AutoGaitTestGS::FSolveParams Default;
	Default.Gaits = AutoGaitTestParams(false).Gaits;
	Default.TurnRateDegS = 120.0;
	Default.CornerSettings = AutoGaitTestParams(false).CornerSettings;
	const AutoGaitTestGS::FSolveResult Plain = AutoGaitTestGS::Solve(Marks, Points, Index, TConstArrayView<float>(), Default);
	if (!TestTrue(TEXT("both solved"), Off.bOk && Plain.bOk))
	{
		return false;
	}
	TestTrue(TEXT("off: leg 2 walks, not carried"), Off.Legs[2].GaitIndex == 0 && !Off.Legs[2].bGaitCarried && !Off.Legs[3].bGaitCarried);
	bool bSame = Off.DrivenPoints == Plain.DrivenPoints && Off.DrivenLegSpeedCmS == Plain.DrivenLegSpeedCmS && Off.DrivenLegGaitIndex == Plain.DrivenLegGaitIndex
		&& Off.Warnings == Plain.Warnings;
	for (int32 I = 0; I < Off.Marks.Num(); ++I)
	{
		bSame &= Off.Marks[I].ArrivalTimeSec == Plain.Marks[I].ArrivalTimeSec && Off.Marks[I].DepartureTimeSec == Plain.Marks[I].DepartureTimeSec;
	}
	TestTrue(TEXT("off = the default solve, bit for bit"), bSame);
	return true;
}

ROUTE_AUTO_GAIT_TEST(FRouteAutoGaitPlannerTest, "AutoGait.PlannerPlansTheCarriedGait")
bool FRouteAutoGaitPlannerTest::RunTest(const FString&)
{
	// The gait a traversal on each leg is FIRST planned for (a jump's speed, a clip's selection) - the same rule, from the marks alone.
	auto Facts = [](const TCHAR* Gait, int32 Beats, double Travel = -1.0)
	{
		TheatreRouteTraversal::FMarkFacts F;
		F.AuthoredGait = Gait;
		F.NumBeats = Beats;
		F.TravelSeconds = Travel;
		return F;
	};
	// START, m1 run (PASS), m2 auto (PASS), m3 auto (a STOP: beats), m4 auto, m5 auto with an authored time after the PASS m4.
	const TArray<TheatreRouteTraversal::FMarkFacts> Marks = { Facts(TEXT(""), 0), Facts(TEXT("run"), 0), Facts(TEXT(""), 0), Facts(TEXT("auto"), 2),
		Facts(TEXT(""), 0), Facts(TEXT(""), 0, 3.0) };
	const TArray<FString> G = TheatreRouteTraversal::InitialLegGaits(Marks);
	if (!TestEqual(TEXT("one per mark"), G.Num(), Marks.Num()))
	{
		return false;
	}
	TestEqual(TEXT("leg 1: run"), G[1], FString(TEXT("run")));
	TestEqual(TEXT("leg 2: carries run"), G[2], FString(TEXT("run")));
	TestEqual(TEXT("leg 3 (into the STOP, after a PASS): carries run"), G[3], FString(TEXT("run")));
	TestEqual(TEXT("leg 4 (out of the STOP): walk"), G[4], FString(TEXT("walk")));
	TestEqual(TEXT("leg 5 (authored time): walk, the first plan as before"), G[5], FString(TEXT("walk")));
	return true;
}

// ---- rule 2: the run-off across a PASS into an explicit slower leg ------------------------------------------------------------

ROUTE_AUTO_GAIT_TEST(FRouteRunOffAcrossPassSolverTest, "RunOffAcrossPass.SolverEndsAtTheSlowerLegsCruise")
bool FRouteRunOffAcrossPassSolverTest::RunTest(const FString&)
{
	// Leg 1 run (500): landing 615 at 800, run off to 500 in (615^2 - 500^2) / (2 x 502.8) = 127.53 cm, then 500 to the PASS m1 at 1000.
	// Leg 2 EXPLICIT walk (200): the reach (615^2 / (2 x 502.8) = 376.1 cm > 200 from the landing) carries the run-off into it - from 500
	// down to 200 in (500^2 - 200^2) / (2 x 502.8) = 208.83 cm, 0.5967 s - then walk's 1391.17 cm and its 2.0 s stop onto the GOAL.
	AutoGaitTestSW::FTraversalStitch S;
	const AutoGaitTestGS::FSolveResult R = AutoGaitTestSolveRunOff(1000.0, TEXT("run"), 2800.0, TEXT("walk"), true, S);
	if (!TestTrue(FString::Printf(TEXT("solved (%s)"), R.Warnings.Num() ? *R.Warnings[0] : TEXT("")), S.bOk && R.bOk))
	{
		return false;
	}
	const double A = GAutoGaitTestRunOffCmS2;
	TestTrue(FString::Printf(TEXT("leg 1 runs off 615 -> 500 over 127.53 cm (%.4f)"), R.Legs[1].RunOffLengthCm), R.Legs[1].bHasRunOff
		&& FMath::IsNearlyEqual(R.Legs[1].RunOffLengthCm, (615.0 * 615.0 - 500.0 * 500.0) / (2.0 * A), 1e-6) && FMath::IsNearlyEqual(R.Legs[1].EndSpeedCmS, 500.0, 1e-6));
	const AutoGaitTestGS::FLegResult& L2 = R.Legs[2];
	const double XRo2 = (500.0 * 500.0 - 200.0 * 200.0) / (2.0 * A);
	TestTrue(TEXT("leg 2 is explicit walk"), L2.GaitIndex == 0 && L2.bGaitExplicit && !L2.bGaitCarried);
	TestTrue(FString::Printf(TEXT("leg 2 runs off from its own 500 to ITS cruise 200 over 208.83 cm (%.4f)"), L2.RunOffLengthCm), L2.bHasRunOff
		&& FMath::IsNearlyEqual(L2.RunOffStartSpeedCmS, 500.0, 1e-6) && FMath::IsNearlyEqual(L2.RunOffEndSpeedCmS, 200.0, 1e-6)
		&& FMath::IsNearlyEqual(L2.RunOffLengthCm, XRo2, 1e-6) && FMath::Abs(XRo2 - 208.83) < 0.01);
	TestTrue(FString::Printf(TEXT("leg 2 takes 0.5967 + 6.9559 + 2.0 s (%.6f)"), L2.TravelSecondsSolved),
		FMath::IsNearlyEqual(L2.TravelSecondsSolved, (500.0 - 200.0) / A + (1800.0 - XRo2 - 200.0) / 200.0 + 2.0, 1e-6));
	TestEqual(TEXT("the reach runs to the GOAL"), R.TraversalPieces[0].RunOffEndDrivenIndex, R.DrivenPoints.Num() - 1);

	// The same course with leg 2 on AUTO: it carries run (rule 1) - no slowing at all, nothing to run off.
	AutoGaitTestSW::FTraversalStitch SAuto;
	const AutoGaitTestGS::FSolveResult RA = AutoGaitTestSolveRunOff(1000.0, TEXT("run"), 2800.0, TEXT(""), true, SAuto);
	TestTrue(TEXT("auto leg 2: carries run at 500, no run-off"), RA.bOk && RA.Legs[2].bGaitCarried && RA.Legs[2].GaitIndex == 1
		&& FMath::IsNearlyEqual(RA.Legs[2].CruiseCmS, 500.0) && !RA.Legs[2].bHasRunOff);
	return true;
}

ROUTE_AUTO_GAIT_TEST(FRouteRunOffAcrossPassBakeRuleTest, "RunOffAcrossPass.BakeResumesAtThePass")
bool FRouteRunOffAcrossPassBakeRuleTest::RunTest(const FString&)
{
	using TheatreRouteJump::FRunOffStepInput;
	using TheatreRouteJump::FRunOffStepResult;
	// 1. The resume rule itself.
	TestTrue(TEXT("a later, slower leg inside the reach: resumes"), TheatreRouteJump::RunOffResumesOnLeg(1, 2, true, 500.0, 200.0));
	TestFalse(TEXT("the same leg: no"), TheatreRouteJump::RunOffResumesOnLeg(2, 2, true, 500.0, 200.0));
	TestFalse(TEXT("past the reach: no"), TheatreRouteJump::RunOffResumesOnLeg(1, 2, false, 500.0, 200.0));
	TestFalse(TEXT("at / under the new leg's cruise: no (its ordinary walk)"), TheatreRouteJump::RunOffResumesOnLeg(1, 2, true, 200.0, 200.0)
		|| TheatreRouteJump::RunOffResumesOnLeg(1, 2, true, 450.0, 500.0));

	// 2. Stepped the way the bake samples it (one tick ahead, 1/72 s, the walk riding max(leg cruise, curve)): the landing (x 0) at 615,
	//    leg 1 run 500 to the PASS at x 200, leg 2 walk 200, GOAL far. Section 1 ends at leg 1's cruise ~127.5 cm in; section 2 resumes at
	//    the PASS from ~500 and ends at walk's 200 ~208.8 cm past it - the solver's numbers, each within one step's walk.
	const double A = GAutoGaitTestRunOffCmS2;
	double X = 0.0;
	double V = 615.0;
	double SectionStartX = 0.0;
	double SectionV0 = 615.0;
	bool bActive = true;
	bool bDormant = false;
	int32 SectionLeg = 1;
	TArray<double> EndX;
	double ResumeV = -1.0;
	for (int32 K = 0; K < 5000 && EndX.Num() < 2; ++K)
	{
		const int32 Leg = X < 200.0 ? 1 : 2;
		const double LegCmS = Leg == 1 ? 500.0 : 200.0;
		if (bDormant && TheatreRouteJump::RunOffResumesOnLeg(SectionLeg, Leg, true, V, LegCmS))
		{
			bDormant = false;
			bActive = true;
			SectionStartX = X;
			SectionV0 = V;
			ResumeV = V;
		}
		SectionLeg = Leg;
		double Drive = LegCmS;
		if (bActive)
		{
			FRunOffStepInput In;
			In.CapCmS = FMath::Sqrt(FMath::Max(0.0, SectionV0 * SectionV0 - 2.0 * A * (X - SectionStartX + V * GAutoGaitTestDt)));
			In.LegCmS = LegCmS;
			const FRunOffStepResult Out = TheatreRouteJump::RunOffStep(In);
			if (Out.bEnd)
			{
				EndX.Add(X - SectionStartX);
				bActive = false;
				bDormant = true;
			}
			else
			{
				Drive = FMath::Max(LegCmS, In.CapCmS);
			}
		}
		V = Drive;
		X += V * GAutoGaitTestDt;
	}
	if (!TestEqual(TEXT("two sections"), EndX.Num(), 2))
	{
		return false;
	}
	const double XRo1 = (615.0 * 615.0 - 500.0 * 500.0) / (2.0 * A);
	const double XRo2 = (500.0 * 500.0 - 200.0 * 200.0) / (2.0 * A);
	TestTrue(FString::Printf(TEXT("section 1 ends %.2f cm in (solver %.2f)"), EndX[0], XRo1), FMath::Abs(EndX[0] - XRo1) <= 615.0 * GAutoGaitTestDt + 1e-6);
	TestTrue(FString::Printf(TEXT("section 2 resumes at the PASS at leg 1's 500 (%.2f)"), ResumeV), FMath::IsNearlyEqual(ResumeV, 500.0, 1e-9));
	TestTrue(FString::Printf(TEXT("section 2 ends %.2f cm past its start (solver %.2f)"), EndX[1], XRo2), FMath::Abs(EndX[1] - XRo2) <= 500.0 * GAutoGaitTestDt + 1e-6);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
