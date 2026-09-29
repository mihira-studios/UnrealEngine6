// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreGenAnimSolver.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Tests for the PURE core of TheatreGenAnimSolver (doc 53 S11 / doc 51 rulings). No world, no navmesh,
 *  no UObject — every test builds a synthetic FGaitTable and a straight-through pathed polyline (marks
 *  passed as their own InPathedPoints, InMarkWaypointIndex = identity), exactly the "a test with no
 *  navmesh may pass the marks straight through" case the header documents.
 *
 *  Run: Session Frontend -> Automation -> Theatre.GenAnim.Solver, or
 *       -ExecCmds="Automation RunTests Theatre.GenAnim.Solver; Quit"
 */

namespace
{
	/** Round, easy-to-hand-check numbers — NOT the measured production table (TheatreNavDriverComponent.cpp
	 *  owns that; these tests exercise the solver's arithmetic, not the payload's gait profile). */
	TheatreGenAnimSolver::FGaitTable MakeTestGaitTable()
	{
		TheatreGenAnimSolver::FGaitTable Table;
		Table.Rows[0] = { TEXT("walk"), 200.0, 500.0, 100.0 };
		Table.Rows[1] = { TEXT("run"), 500.0, 700.0, 300.0 };
		Table.Rows[2] = { TEXT("sprint"), 700.0, 450.0, 500.0 };
		Table.RunFromCmS = 350.0;
		Table.SprintFromCmS = 600.0;
		return Table;
	}

	TheatreGenAnimSolver::FSolveParams MakeTestParams()
	{
		TheatreGenAnimSolver::FSolveParams Params;
		Params.Gaits = MakeTestGaitTable();
		Params.TurnRateDegS = 120.0;
		Params.CornerSettings = TheatreNavCornerRounding::FSettings();
		Params.CornerSettings.MinRadiusCm = 50.0f;
		Params.CornerSettings.LatAccelCmS2 = 600.0f;
		return Params;
	}

	/** START at origin plus N more marks, straight-through (no navmesh) — MarkWaypointIndex is identity. */
	void BuildIdentityPath(const TArray<FVector>& InMarkLocations, TArray<FVector>& OutPoints, TArray<int32>& OutIndex)
	{
		OutPoints = InMarkLocations;
		OutIndex.SetNum(InMarkLocations.Num());
		for (int32 I = 0; I < InMarkLocations.Num(); ++I)
		{
			OutIndex[I] = I;
		}
	}
}

//------------------------------------------------------------------------------------------------
// Blank travel -> the leg's gait at its natural (nominal) cruise.
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverBlankTravelTest,
	"Theatre.GenAnim.Solver.BlankTravelWalksAtNominal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverBlankTravelTest::RunTest(const FString& Parameters)
{
	TArray<TheatreGenAnimSolver::FMarkInput> Marks;
	Marks.Add({}); // START
	TheatreGenAnimSolver::FMarkInput Goal;
	Goal.LocationUE = FVector(2000.0, 0.0, 0.0);
	Marks.Add(Goal); // blank travel, auto gait -> Walk

	TArray<FVector> Points; TArray<int32> Index;
	BuildIdentityPath({ Marks[0].LocationUE, Marks[1].LocationUE }, Points, Index);

	const TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();
	const TheatreGenAnimSolver::FSolveResult Result = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);

	TestTrue(TEXT("solve ok"), Result.bOk);
	TestEqual(TEXT("gait is walk"), Result.Legs[1].GaitIndex, 0);
	TestTrue(TEXT("cruise is walk's nominal"), FMath::IsNearlyEqual(Result.Legs[1].CruiseCmS, 200.0, 0.01));

	double Peak = 0.0;
	const double Expected = TheatreGenAnimSolver::SolveTrapezoidTimeSec(2000.0, 0.0, 0.0, 200.0, 500.0, 100.0, Peak);
	TestTrue(
		FString::Printf(TEXT("travel time matches the trapezoid model directly (expected %.4f, got %.4f)"), Expected, Result.Legs[1].TravelSecondsSolved),
		FMath::IsNearlyEqual(Expected, Result.Legs[1].TravelSecondsSolved, 0.001));

	// Not simply length/cruise — the ramp must show up.
	TestTrue(TEXT("time is longer than the no-ramp naive length/cruise"), Result.Legs[1].TravelSecondsSolved > 2000.0 / 200.0);
	return true;
}

//------------------------------------------------------------------------------------------------
// Authored travel solves cruise INCLUDING the accel/decel ramp — never length/travel.
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverAuthoredTravelTest,
	"Theatre.GenAnim.Solver.AuthoredTravelSolvesCruise",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverAuthoredTravelTest::RunTest(const FString& Parameters)
{
	TArray<TheatreGenAnimSolver::FMarkInput> Marks;
	Marks.Add({});
	TheatreGenAnimSolver::FMarkInput Goal;
	Goal.LocationUE = FVector(3000.0, 0.0, 0.0);
	// 12s, not the original 8s: rest-to-rest over 3000cm with walk's 500/100 cm/s^2 ramps cannot beat the
	// triangular profile, v = sqrt(3000 / (1/1000 + 1/200)) = 707 cm/s, t = 707/500 + 707/100 = 8.485s. An 8s
	// target is infeasible and the solver correctly clamped to 8.4853 (first real build, 2026-09-26). At 12s the
	// cruise solves to ~292.9 cm/s: inside walk's band and clearly not the naive 250.
	Goal.TravelSeconds = 12.0;
	Goal.GaitName = TEXT("walk"); // explicit, so this test is about the KINEMATICS, not staging
	Marks.Add(Goal);

	TArray<FVector> Points; TArray<int32> Index;
	BuildIdentityPath({ Marks[0].LocationUE, Marks[1].LocationUE }, Points, Index);

	const TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();
	const TheatreGenAnimSolver::FSolveResult Result = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);

	TestTrue(TEXT("solve ok"), Result.bOk);
	TestTrue(
		FString::Printf(TEXT("solved travel matches the authored 12.0s (got %.4f)"), Result.Legs[1].TravelSecondsSolved),
		FMath::IsNearlyEqual(Result.Legs[1].TravelSecondsSolved, 12.0, 0.01));

	// The naive length/travel answer (250 cm/s) ignores the ramp and must NOT be what was solved.
	const double NaiveCmS = 3000.0 / 12.0;
	TestTrue(TEXT("solved cruise is not the naive length/travel answer"), !FMath::IsNearlyEqual(Result.Legs[1].CruiseCmS, NaiveCmS, 1.0));

	// Round-trip: feeding the solved cruise back through the pure trapezoid model must reproduce 12.0s.
	double Peak = 0.0;
	const double RoundTrip = TheatreGenAnimSolver::SolveTrapezoidTimeSec(3000.0, 0.0, 0.0, Result.Legs[1].CruiseCmS, 500.0, 100.0, Peak);
	TestTrue(TEXT("round-trips through the trapezoid model"), FMath::IsNearlyEqual(RoundTrip, 12.0, 0.01));
	return true;
}

//------------------------------------------------------------------------------------------------
// Auto gait stages UP through the measured bands when the implied speed needs it.
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverAutoGaitStagingTest,
	"Theatre.GenAnim.Solver.AutoGaitStaging",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverAutoGaitStagingTest::RunTest(const FString& Parameters)
{
	// A long leg with a short authored travel implies a fast cruise — auto must stage past Walk.
	TArray<TheatreGenAnimSolver::FMarkInput> Marks;
	Marks.Add({});
	TheatreGenAnimSolver::FMarkInput Goal;
	Goal.LocationUE = FVector(4000.0, 0.0, 0.0);
	Goal.TravelSeconds = 6.0; // naive 667 cm/s, deep in Sprint territory
	Marks.Add(Goal); // GaitName blank -> auto

	TArray<FVector> Points; TArray<int32> Index;
	BuildIdentityPath({ Marks[0].LocationUE, Marks[1].LocationUE }, Points, Index);

	const TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();
	const TheatreGenAnimSolver::FSolveResult Result = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);

	TestTrue(TEXT("solve ok"), Result.bOk);
	TestTrue(TEXT("auto staged past Walk"), Result.Legs[1].GaitIndex > 0);
	TestTrue(TEXT("staged more than one attempt"), Result.Legs[1].GaitStagePasses > 1);
	TestTrue(
		TEXT("final classification agrees with the chosen gait"),
		Params.Gaits.ClassifySpeed(Result.Legs[1].CruiseCmS) == Result.Legs[1].GaitIndex || Result.Legs[1].GaitIndex == 2);
	return true;
}

//------------------------------------------------------------------------------------------------
// A standing turn happens INSIDE the hold; a turn longer than the hold extends it and warns.
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverTurnInsideHoldTest,
	"Theatre.GenAnim.Solver.TurnInsideHoldExtendsAndWarns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverTurnInsideHoldTest::RunTest(const FString& Parameters)
{
	TArray<TheatreGenAnimSolver::FMarkInput> Marks;
	Marks.Add({});
	TheatreGenAnimSolver::FMarkInput Stop;
	Stop.LocationUE = FVector(1000.0, 0.0, 0.0);
	Stop.HoldSeconds = 0.5;       // 0.5s hold
	Stop.TurnDeltaDeg = 90.0;     // at 120 deg/s that is 0.75s — longer than the hold
	Marks.Add(Stop);
	TheatreGenAnimSolver::FMarkInput Goal;
	Goal.LocationUE = FVector(1000.0, 1000.0, 0.0);
	Marks.Add(Goal);

	TArray<FVector> Points; TArray<int32> Index;
	BuildIdentityPath({ Marks[0].LocationUE, Marks[1].LocationUE, Marks[2].LocationUE }, Points, Index);

	const TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();
	const TheatreGenAnimSolver::FSolveResult Result = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);

	TestTrue(TEXT("solve ok"), Result.bOk);
	TestEqual(TEXT("mark 1 classifies as STOP"), static_cast<int32>(Result.Marks[1].Kind), static_cast<int32>(TheatreGenAnimSolver::EMarkKind::Stop));

	const double ExpectedTurnDurationSec = 90.0 / 120.0; // 0.75s
	TestTrue(TEXT("turn duration computed from the rate"), FMath::IsNearlyEqual(Result.Marks[1].TurnDurationSec, ExpectedTurnDurationSec, 0.001));

	const double ExpectedDeparture = Result.Marks[1].ArrivalTimeSec + ExpectedTurnDurationSec; // max(0.5, 0.75)
	TestTrue(
		FString::Printf(TEXT("departure extended to the turn duration (expected %.3f, got %.3f)"), ExpectedDeparture, Result.Marks[1].DepartureTimeSec),
		FMath::IsNearlyEqual(Result.Marks[1].DepartureTimeSec, ExpectedDeparture, 0.001));

	bool bFoundWarning = false;
	for (const FString& W : Result.Warnings)
	{
		if (W.Contains(TEXT("longer than the authored hold")))
		{
			bFoundWarning = true;
		}
	}
	TestTrue(TEXT("a warning names the extension"), bFoundWarning);
	return true;
}

//------------------------------------------------------------------------------------------------
// STOP marks split velocity to zero and stay SHARP. PASS marks (identical geometry) get rounded.
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverStopStaysSharpTest,
	"Theatre.GenAnim.Solver.StopStaysSharpPassRounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverStopStaysSharpTest::RunTest(const FString& Parameters)
{
	const FVector A(0.0, 0.0, 0.0), B(1000.0, 0.0, 0.0), C(1000.0, 1000.0, 0.0);
	const TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();

	// STOP corner: hold > 0 at B.
	{
		TArray<TheatreGenAnimSolver::FMarkInput> Marks;
		Marks.Add({});
		TheatreGenAnimSolver::FMarkInput Stop; Stop.LocationUE = B; Stop.HoldSeconds = 1.0;
		Marks.Add(Stop);
		TheatreGenAnimSolver::FMarkInput Goal; Goal.LocationUE = C;
		Marks.Add(Goal);

		TArray<FVector> Points; TArray<int32> Index;
		BuildIdentityPath({ A, B, C }, Points, Index);
		const TheatreGenAnimSolver::FSolveResult Result = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);

		TestTrue(TEXT("solve ok (stop)"), Result.bOk);
		TestEqual(TEXT("no rounding was inserted for a STOP corner"), Result.DrivenPoints.Num(), Points.Num());
	}

	// PASS corner: same geometry, no hold/turn at B.
	{
		TArray<TheatreGenAnimSolver::FMarkInput> Marks;
		Marks.Add({});
		TheatreGenAnimSolver::FMarkInput Pass; Pass.LocationUE = B;
		Marks.Add(Pass);
		TheatreGenAnimSolver::FMarkInput Goal; Goal.LocationUE = C;
		Marks.Add(Goal);

		TArray<FVector> Points; TArray<int32> Index;
		BuildIdentityPath({ A, B, C }, Points, Index);
		const TheatreGenAnimSolver::FSolveResult Result = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);

		TestTrue(TEXT("solve ok (pass)"), Result.bOk);
		TestEqual(TEXT("mark 1 classifies as PASS"), static_cast<int32>(Result.Marks[1].Kind), static_cast<int32>(TheatreGenAnimSolver::EMarkKind::Pass));
		TestTrue(TEXT("rounding inserted arc samples for a PASS corner"), Result.DrivenPoints.Num() > Points.Num());
	}
	return true;
}

//------------------------------------------------------------------------------------------------
// PASS corner radius (from the SOLVED speed) converges within the fixed-point pass budget.
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverCornerRadiusConvergesTest,
	"Theatre.GenAnim.Solver.CornerRadiusFixedPointConverges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverCornerRadiusConvergesTest::RunTest(const FString& Parameters)
{
	TArray<TheatreGenAnimSolver::FMarkInput> Marks;
	Marks.Add({});
	TheatreGenAnimSolver::FMarkInput Pass;
	Pass.LocationUE = FVector(2000.0, 0.0, 0.0); // PASS: no hold, no turn
	Marks.Add(Pass);
	TheatreGenAnimSolver::FMarkInput Goal;
	Goal.LocationUE = FVector(2000.0, 2000.0, 0.0);
	Goal.TravelSeconds = 5.0; // authored — so a length change from rounding forces a re-solve
	Marks.Add(Goal);

	TArray<FVector> Points; TArray<int32> Index;
	BuildIdentityPath({ Marks[0].LocationUE, Marks[1].LocationUE, Marks[2].LocationUE }, Points, Index);

	TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();
	Params.MaxRadiusFixedPointPasses = 3;
	Params.RadiusConvergeToleranceCmS = 1.0;

	const TheatreGenAnimSolver::FSolveResult Result = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);

	TestTrue(TEXT("solve ok"), Result.bOk);
	TestTrue(TEXT("leg into the goal converged"), Result.Legs[2].bRadiusFixedPointConverged);
	TestTrue(TEXT("converged within the pass budget"), Result.Legs[2].RadiusFixedPointPasses <= Params.MaxRadiusFixedPointPasses);
	TestTrue(TEXT("the 90deg corner was actually rounded"), Result.DrivenPoints.Num() > Points.Num());
	return true;
}

//------------------------------------------------------------------------------------------------
// An unreachable authored travel time warns and still returns a usable, non-NaN answer.
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverInfeasibleWarnsTest,
	"Theatre.GenAnim.Solver.InfeasibleWarnsAndSolvesAnyway",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverInfeasibleWarnsTest::RunTest(const FString& Parameters)
{
	TArray<TheatreGenAnimSolver::FMarkInput> Marks;
	Marks.Add({});
	TheatreGenAnimSolver::FMarkInput Goal;
	Goal.LocationUE = FVector(5000.0, 0.0, 0.0);
	Goal.TravelSeconds = 0.05; // 5000cm in 0.05s: ~100,000 cm/s — nothing in the table gets close
	Marks.Add(Goal);

	TArray<FVector> Points; TArray<int32> Index;
	BuildIdentityPath({ Marks[0].LocationUE, Marks[1].LocationUE }, Points, Index);

	const TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();
	const TheatreGenAnimSolver::FSolveResult Result = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);

	TestTrue(TEXT("solve ok (warns, does not fail)"), Result.bOk);
	TestTrue(TEXT("leg flagged infeasible"), Result.Legs[1].bInfeasible);
	TestTrue(TEXT("a warning was recorded"), Result.Legs[1].Warnings.Num() > 0 || Result.Warnings.Num() > 0);
	TestTrue(TEXT("cruise is finite"), FMath::IsFinite(Result.Legs[1].CruiseCmS));
	TestTrue(TEXT("travel time is finite"), FMath::IsFinite(Result.Legs[1].TravelSecondsSolved));
	return true;
}

//------------------------------------------------------------------------------------------------
// START facing = the slot's placed yaw; a turn authored on START itself is relative to it.
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverStartFacingTest,
	"Theatre.GenAnim.Solver.StartFacing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverStartFacingTest::RunTest(const FString& Parameters)
{
	TArray<TheatreGenAnimSolver::FMarkInput> Marks;
	TheatreGenAnimSolver::FMarkInput Start;
	Start.TurnDeltaDeg = 30.0; // a turn authored on START itself
	Marks.Add(Start);
	TheatreGenAnimSolver::FMarkInput Goal;
	Goal.LocationUE = FVector(1000.0, 0.0, 0.0);
	Marks.Add(Goal);

	TArray<FVector> Points; TArray<int32> Index;
	BuildIdentityPath({ Marks[0].LocationUE, Marks[1].LocationUE }, Points, Index);

	TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();
	Params.StartYawDeg = 45.0;

	const TheatreGenAnimSolver::FSolveResult Result = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);

	TestTrue(TEXT("solve ok"), Result.bOk);
	TestTrue(TEXT("arrival facing is the placed yaw"), FMath::IsNearlyEqual(Result.Marks[0].FacingYawAtArrivalDeg, 45.0, 0.001));
	TestTrue(TEXT("departure facing is placed yaw + the relative turn"), FMath::IsNearlyEqual(Result.Marks[0].FacingYawAtDepartureDeg, 75.0, 0.001));
	return true;
}

//------------------------------------------------------------------------------------------------
// doc 51 D20(1): a gait-gap leg (no self-consistent gait anywhere within the staging budget) picks
// the NEAREST-band gait, still hits the authored travel time exactly, flags bOutsideGaitBand, and
// warns. Reuses the exact (1000cm leg, this gait table) reference point the shipped staging-loop
// comment in TheatreGenAnimSolver.cpp documents as having "no consistent gait anywhere from roughly
// 3.1s to 5.4s" (Run's own profile at 4.0s on this same leg solves to 285 cm/s, which reclassifies
// as Walk -- an oscillation that never climbs to Sprint within the 3-stage budget). UNVERIFIED AT
// WRITE TIME (no builds in this pass): if that documented gap does not hold exactly at T=4.0s, this
// test fails LOUDLY on the bOutsideGaitBand assertion rather than silently passing for the wrong
// reason -- see the unreal-engineer's report for this caveat.
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverGaitGapNearestBandTest,
	"Theatre.GenAnim.Solver.GaitGapPicksNearestBandAndHitsTime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverGaitGapNearestBandTest::RunTest(const FString& Parameters)
{
	TArray<TheatreGenAnimSolver::FMarkInput> Marks;
	Marks.Add({}); // START
	TheatreGenAnimSolver::FMarkInput Goal;
	Goal.LocationUE = FVector(1000.0, 0.0, 0.0);
	Goal.TravelSeconds = 4.0; // documented gap window for this leg/table is ~3.1-5.4s
	Marks.Add(Goal); // GaitName blank -> auto

	TArray<FVector> Points; TArray<int32> Index;
	BuildIdentityPath({ Marks[0].LocationUE, Marks[1].LocationUE }, Points, Index);

	const TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();
	const TheatreGenAnimSolver::FSolveResult Result = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);
	TestTrue(TEXT("solve ok"), Result.bOk);

	// Cross-validate against the SAME public primitives Solve()'s fallback uses internally, rather
	// than a hand-derived magic number -- correct as long as Solve() and this test both call
	// SolveCruiseForTravelTimeSec/SelectNearestBandGait, which is the point of exposing them.
	const double UpperBoundCmS = 4.0 * Params.Gaits.Rows[2].NominalCruiseCmS;
	double ExpectedCandidates[3];
	bool bConverged = false;
	for (int32 G = 0; G < 3; ++G)
	{
		ExpectedCandidates[G] = TheatreGenAnimSolver::SolveCruiseForTravelTimeSec(
			1000.0, 0.0, 0.0, 4.0, Params.Gaits.Rows[G].StartAccelCmS2, Params.Gaits.Rows[G].StopDecelCmS2,
			UpperBoundCmS, 0.001, 60, bConverged);
	}
	double ExpectedDistance = 0.0;
	const int32 ExpectedGait = TheatreGenAnimSolver::SelectNearestBandGait(Params.Gaits, ExpectedCandidates, ExpectedDistance);

	TestTrue(TEXT("leg genuinely has no self-consistent gait (this test's whole premise)"), Result.Legs[1].bOutsideGaitBand);
	TestTrue(TEXT("leg flagged infeasible (D4 warn-and-solve-anyway)"), Result.Legs[1].bInfeasible);
	TestEqual(TEXT("nearest-band gait matches an independent SelectNearestBandGait computation"), Result.Legs[1].GaitIndex, ExpectedGait);
	TestTrue(
		FString::Printf(TEXT("cruise matches the independently-solved candidate (expected %.3f, got %.3f)"), ExpectedCandidates[ExpectedGait], Result.Legs[1].CruiseCmS),
		FMath::IsNearlyEqual(Result.Legs[1].CruiseCmS, ExpectedCandidates[ExpectedGait], 0.5));
	TestTrue(
		FString::Printf(TEXT("authored 4.0s travel is still hit exactly (got %.4f)"), Result.Legs[1].TravelSecondsSolved),
		FMath::IsNearlyEqual(Result.Legs[1].TravelSecondsSolved, 4.0, 0.01));

	bool bFoundWarning = false;
	for (const FString& W : Result.Warnings)
	{
		if (W.Contains(TEXT("no gait fits")) || W.Contains(TEXT("independently hits")))
		{
			bFoundWarning = true;
		}
	}
	TestTrue(TEXT("a card-readable warning was recorded"), bFoundWarning);
	return true;
}

//------------------------------------------------------------------------------------------------
// SelectNearestBandGait: an exact tie in band distance keeps the LOWER gait index. Hand-picked
// synthetic cruises, no bisection -- fully deterministic, no dependency on this file's gait table.
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverNearestBandTieTest,
	"Theatre.GenAnim.Solver.NearestBandTieKeepsLowerGait",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverNearestBandTieTest::RunTest(const FString& Parameters)
{
	TheatreGenAnimSolver::FGaitTable Gaits = MakeTestGaitTable(); // RunFromCmS=350, SprintFromCmS=600
	// Walk(0): 400 cm/s is 50 cm/s above RunFromCmS(350)      -> distance 50
	// Run(1):  400 cm/s is inside [350, 600)                  -> distance 0
	// Sprint(2): 1000 cm/s is inside [600, inf)                -> distance 0
	// Run and Sprint TIE at distance 0 -- must resolve to Run (the lower index).
	const double Candidates[3] = { 400.0, 400.0, 1000.0 };
	double BestDistance = -1.0;
	const int32 Best = TheatreGenAnimSolver::SelectNearestBandGait(Gaits, Candidates, BestDistance);

	TestEqual(TEXT("tie resolves to the lower gait index (Run, not Sprint)"), Best, 1);
	TestTrue(TEXT("the winning distance is 0 (genuinely inside its band)"), FMath::IsNearlyEqual(BestDistance, 0.0, 0.001));

	// Sanity: Walk alone (no tie) correctly reports its own out-of-band distance.
	double WalkOnlyDistance = TheatreGenAnimSolver::GaitBandDistanceCmS(Gaits, 0, 400.0);
	TestTrue(TEXT("GaitBandDistanceCmS(Walk, 400) == 50"), FMath::IsNearlyEqual(WalkOnlyDistance, 50.0, 0.001));
	return true;
}

//------------------------------------------------------------------------------------------------
// A leg that already reaches a self-consistent gait through ordinary staging is UNCHANGED: never
// flagged bOutsideGaitBand, and the D20(1) fallback path is never exercised for it.
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverSelfConsistentUnchangedTest,
	"Theatre.GenAnim.Solver.SelfConsistentLegNeverFlagged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverSelfConsistentUnchangedTest::RunTest(const FString& Parameters)
{
	// Blank travel (Test 1's scenario): trivially self-consistent, auto -> Walk at its own nominal.
	TArray<TheatreGenAnimSolver::FMarkInput> Marks;
	Marks.Add({});
	TheatreGenAnimSolver::FMarkInput Goal;
	Goal.LocationUE = FVector(2000.0, 0.0, 0.0);
	Marks.Add(Goal);

	TArray<FVector> Points; TArray<int32> Index;
	BuildIdentityPath({ Marks[0].LocationUE, Marks[1].LocationUE }, Points, Index);

	const TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();
	const TheatreGenAnimSolver::FSolveResult Result = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);

	TestTrue(TEXT("solve ok"), Result.bOk);
	TestFalse(TEXT("a trivially self-consistent leg is never flagged out-of-band"), Result.Legs[1].bOutsideGaitBand);
	TestFalse(TEXT("and never marked infeasible"), Result.Legs[1].bInfeasible);
	return true;
}

//------------------------------------------------------------------------------------------------
// DrivenLegGaitIndex is parallel to DrivenLegSpeedCmS and, at every driven point, equal to the
// GaitIndex of the leg that point's source index resolves to (two legs, two different EXPLICIT
// gaits, so the array must actually vary leg-to-leg -- not a constant fill).
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverDrivenLegGaitIndexTest,
	"Theatre.GenAnim.Solver.DrivenLegGaitIndexParallelToSpeed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverDrivenLegGaitIndexTest::RunTest(const FString& Parameters)
{
	TArray<TheatreGenAnimSolver::FMarkInput> Marks;
	Marks.Add({}); // START

	TheatreGenAnimSolver::FMarkInput Stop; // leg 1: explicit walk, STOP (hold) so it stays sharp
	Stop.LocationUE = FVector(1000.0, 0.0, 0.0);
	Stop.HoldSeconds = 0.3;
	Stop.GaitName = TEXT("walk");
	Marks.Add(Stop);

	TheatreGenAnimSolver::FMarkInput Goal; // leg 2: explicit run
	Goal.LocationUE = FVector(1000.0, 3000.0, 0.0);
	Goal.GaitName = TEXT("run");
	Marks.Add(Goal);

	TArray<FVector> Points; TArray<int32> Index;
	BuildIdentityPath({ Marks[0].LocationUE, Marks[1].LocationUE, Marks[2].LocationUE }, Points, Index);

	const TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();
	const TheatreGenAnimSolver::FSolveResult Result = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);

	TestTrue(TEXT("solve ok"), Result.bOk);
	TestEqual(TEXT("leg 1 is walk"), Result.Legs[1].GaitIndex, 0);
	TestEqual(TEXT("leg 2 is run"), Result.Legs[2].GaitIndex, 1);

	TestEqual(TEXT("DrivenLegGaitIndex is parallel to DrivenLegSpeedCmS"), Result.DrivenLegGaitIndex.Num(), Result.DrivenLegSpeedCmS.Num());
	TestEqual(TEXT("DrivenLegGaitIndex is parallel to DrivenPoints"), Result.DrivenLegGaitIndex.Num(), Result.DrivenPoints.Num());

	bool bSawWalk = false, bSawRun = false;
	for (int32 D = 0; D < Result.DrivenPoints.Num(); ++D)
	{
		const int32 Source = Result.DrivenSourceIndex.IsValidIndex(D) ? Result.DrivenSourceIndex[D] : D;
		// Same leg-membership rule DrivenLegSpeedCmS itself was built with: everything up to and
		// including the mark-1 waypoint index is leg 1, the rest is leg 2 (only 2 legs here).
		const int32 ExpectedLeg = (Source <= Index[1]) ? 1 : 2;
		const uint8 ExpectedGait = static_cast<uint8>(Result.Legs[ExpectedLeg].GaitIndex);
		TestEqual(FString::Printf(TEXT("driven point %d gait matches its leg"), D), Result.DrivenLegGaitIndex[D], ExpectedGait);
		bSawWalk |= (ExpectedGait == 0);
		bSawRun |= (ExpectedGait == 1);
	}
	TestTrue(TEXT("both gaits actually appear (not a constant fill)"), bSawWalk && bSawRun);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
