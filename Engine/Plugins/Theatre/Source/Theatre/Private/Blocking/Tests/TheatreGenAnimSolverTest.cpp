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

//------------------------------------------------------------------------------------------------
// "Leg 1 starts already moving" (FSolveParams::Leg1StartSpeedCmS, doc 85 - the run-up groundwork).
// Default 0 = the standing start; > 0 = leg 1 is a trapezoid from that speed; clamped above a
// natural-pace leg's cruise; refused with a beat on START or a bad value.
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverMovingStartTest,
	"Theatre.GenAnim.Solver.MovingStartLeg1",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverMovingStartTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("the option is OFF by default (standing start)"), TheatreGenAnimSolver::FSolveParams().Leg1StartSpeedCmS, 0.0);

	TArray<TheatreGenAnimSolver::FMarkInput> Marks;
	Marks.Add({}); // START
	TheatreGenAnimSolver::FMarkInput Goal;
	Goal.LocationUE = FVector(2000.0, 0.0, 0.0);
	Marks.Add(Goal); // blank travel, auto gait -> walk 200 cm/s, accel 500, decel 100
	TArray<FVector> Points; TArray<int32> Index;
	BuildIdentityPath({ Marks[0].LocationUE, Marks[1].LocationUE }, Points, Index);

	const TheatreGenAnimSolver::FSolveParams Standing = MakeTestParams();
	const TheatreGenAnimSolver::FSolveResult Rest = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Standing);

	// 1. Below cruise: leg 1 is the trapezoid from V0, and the GOAL arrives earlier than from rest.
	TheatreGenAnimSolver::FSolveParams Moving = MakeTestParams();
	Moving.Leg1StartSpeedCmS = 150.0;
	const TheatreGenAnimSolver::FSolveResult M = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Moving);
	TestTrue(TEXT("moving start: solve ok"), M.bOk);
	double Peak = 0.0;
	const double Expected = TheatreGenAnimSolver::SolveTrapezoidTimeSec(2000.0, 150.0, 0.0, 200.0, 500.0, 100.0, Peak);
	TestTrue(FString::Printf(TEXT("moving start: leg 1 = trapezoid from 150 cm/s (expected %.4f, got %.4f)"), Expected, M.Legs[1].TravelSecondsSolved),
		FMath::IsNearlyEqual(M.Legs[1].TravelSecondsSolved, Expected, 0.001));
	TestTrue(TEXT("moving start: reports the start speed used"), FMath::IsNearlyEqual(M.Legs[1].StartSpeedCmS, 150.0, 1e-9));
	TestFalse(TEXT("moving start: below cruise is not clamped"), M.Legs[1].bCarryInClamped);
	TestTrue(TEXT("moving start: the GOAL arrives earlier than from a standing start"), M.Marks[1].ArrivalTimeSec < Rest.Marks[1].ArrivalTimeSec);
	TestEqual(TEXT("moving start: START still arrives and leaves at t = 0"), M.Marks[0].DepartureTimeSec, 0.0);

	// 2. Above a natural-pace leg's cruise: capped at the cruise, flagged, warned in leg-1 words.
	TheatreGenAnimSolver::FSolveParams Fast = MakeTestParams();
	Fast.Leg1StartSpeedCmS = 400.0;
	const TheatreGenAnimSolver::FSolveResult F = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Fast);
	TestTrue(TEXT("above cruise: solve ok"), F.bOk);
	TestTrue(TEXT("above cruise: start speed capped at walk's 200 cm/s"), FMath::IsNearlyEqual(F.Legs[1].StartSpeedCmS, 200.0, 1e-9));
	TestTrue(TEXT("above cruise: bCarryInClamped"), F.Legs[1].bCarryInClamped);
	bool bLeg1Warning = false;
	for (const FString& W : F.Warnings)
	{
		bLeg1Warning |= W.StartsWith(TEXT("leg 1: the moving start"));
	}
	TestTrue(TEXT("above cruise: a 'leg 1: the moving start ...' warning, not the PASS carry-in one"), bLeg1Warning);

	// 3. Authored-time leg 1 from a moving start still hits its time.
	TArray<TheatreGenAnimSolver::FMarkInput> Timed = Marks;
	Timed[1].LocationUE = FVector(3000.0, 0.0, 0.0);
	Timed[1].TravelSeconds = 12.0;
	Timed[1].GaitName = TEXT("walk");
	TArray<FVector> TimedPoints; TArray<int32> TimedIndex;
	BuildIdentityPath({ Timed[0].LocationUE, Timed[1].LocationUE }, TimedPoints, TimedIndex);
	TheatreGenAnimSolver::FSolveParams TimedParams = MakeTestParams();
	TimedParams.Leg1StartSpeedCmS = 100.0;
	const TheatreGenAnimSolver::FSolveResult T = TheatreGenAnimSolver::Solve(Timed, TimedPoints, TimedIndex, TConstArrayView<float>(), TimedParams);
	TestTrue(TEXT("authored time: solve ok"), T.bOk);
	TestTrue(FString::Printf(TEXT("authored time: still 12.0 s from a 100 cm/s start (got %.4f)"), T.Legs[1].TravelSecondsSolved),
		FMath::IsNearlyEqual(T.Legs[1].TravelSecondsSolved, 12.0, 0.01));
	TestTrue(TEXT("authored time: starts at 100 cm/s"), FMath::IsNearlyEqual(T.Legs[1].StartSpeedCmS, 100.0, 1e-9));

	// 4. Refusals (only reachable with the option on).
	TArray<TheatreGenAnimSolver::FMarkInput> HeldStart = Marks;
	HeldStart[0].HoldSeconds = 1.0;
	TestFalse(TEXT("refused: a hold on START with a moving start"),
		TheatreGenAnimSolver::Solve(HeldStart, Points, Index, TConstArrayView<float>(), Moving).bOk);
	TestTrue(TEXT("the same held START solves from a standing start"),
		TheatreGenAnimSolver::Solve(HeldStart, Points, Index, TConstArrayView<float>(), Standing).bOk);
	TheatreGenAnimSolver::FSolveParams Negative = MakeTestParams();
	Negative.Leg1StartSpeedCmS = -10.0;
	TestFalse(TEXT("refused: a negative start speed"), TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Negative).bOk);
	return true;
}

//------------------------------------------------------------------------------------------------
// Traversal clip pieces (FSolveParams::TraversalPieces, doc 89a slice X3): walk to the take-off,
// a fixed-duration clip with fixed entry / exit speeds, walk from the landing to the mark.
//------------------------------------------------------------------------------------------------
namespace
{
	/** The shared straight scene: START (0,0,0) -> take-off (800,0,0) -> landing (1000,0,0) -> GOAL (2000,0,0), one leg.
	 *  Walk 200 cm/s, accel 500, decel 100 (MakeTestGaitTable): approach 0 -> 200 over 800 cm = 0.4 + 3.8 = 4.2 s; exit
	 *  200 -> 0 over 1000 cm = 4.0 + 2.0 = 6.0 s; with a 1.2 s clip the leg is 11.4 s. */
	void BuildStraightPieceScene(TArray<TheatreGenAnimSolver::FMarkInput>& OutMarks, TArray<FVector>& OutPoints, TArray<int32>& OutIndex)
	{
		OutMarks.Reset();
		OutMarks.Add({}); // START
		TheatreGenAnimSolver::FMarkInput Goal;
		Goal.LocationUE = FVector(2000.0, 0.0, 0.0);
		OutMarks.Add(Goal);
		OutPoints = { FVector(0.0, 0.0, 0.0), FVector(800.0, 0.0, 0.0), FVector(1000.0, 0.0, 0.0), FVector(2000.0, 0.0, 0.0) };
		OutIndex = { 0, 3 };
	}

	TheatreGenAnimSolver::FTraversalPieceInput MakeTestPiece(int32 InToMark, int32 InTakeOff, int32 InLanding, double InDurationSec)
	{
		TheatreGenAnimSolver::FTraversalPieceInput Piece;
		Piece.ToMarkIndex = InToMark;
		Piece.TakeOffWaypointIndex = InTakeOff;
		Piece.LandingWaypointIndex = InLanding;
		Piece.SecondsToHandBack = InDurationSec;
		Piece.EntrySpeedCmS = 200.0; // walk's nominal: a walk vault entered at walking pace
		Piece.ExitSpeedCmS = 200.0;
		Piece.ClipGaitIndex = 0;
		Piece.Label = TEXT("test vault");
		return Piece;
	}

	bool AnyWarningContains(const TheatreGenAnimSolver::FSolveResult& InResult, const TCHAR* InText)
	{
		for (const FString& W : InResult.Warnings)
		{
			if (W.Contains(InText))
			{
				return true;
			}
		}
		return false;
	}
}

//------------------------------------------------------------------------------------------------
// Blank travel: walk (natural cruise) -> clip -> walk, timed piece by piece; off by default.
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverTraversalPieceBlankTravelTest,
	"Theatre.GenAnim.Solver.TraversalPieceBlankTravel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverTraversalPieceBlankTravelTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("no pieces by default"), TheatreGenAnimSolver::FSolveParams().TraversalPieces.Num(), 0);

	TArray<TheatreGenAnimSolver::FMarkInput> Marks; TArray<FVector> Points; TArray<int32> Index;
	BuildStraightPieceScene(Marks, Points, Index);

	const TheatreGenAnimSolver::FSolveResult Plain = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), MakeTestParams());
	TestTrue(TEXT("without a piece: solve ok"), Plain.bOk);
	TestFalse(TEXT("without a piece: the leg carries none"), Plain.Legs[1].bHasTraversalPiece);
	TestEqual(TEXT("without a piece: no piece results"), Plain.TraversalPieces.Num(), 0);

	TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();
	Params.TraversalPieces.Add(MakeTestPiece(1, 1, 2, 1.2));
	const TheatreGenAnimSolver::FSolveResult R = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);
	TestTrue(TEXT("solve ok"), R.bOk);
	const TheatreGenAnimSolver::FLegResult& Leg = R.Legs[1];
	TestTrue(TEXT("the leg carries the piece"), Leg.bHasTraversalPiece);
	TestFalse(TEXT("nothing infeasible here"), Leg.bInfeasible);

	double Peak = 0.0;
	const double ExpectedApproach = TheatreGenAnimSolver::SolveTrapezoidTimeSec(800.0, 0.0, 200.0, 200.0, 500.0, 100.0, Peak);
	const double ExpectedExit = TheatreGenAnimSolver::SolveTrapezoidTimeSec(1000.0, 200.0, 0.0, 200.0, 500.0, 100.0, Peak);
	TestTrue(FString::Printf(TEXT("approach = trapezoid 0 -> 200 cm/s over 800 cm, 4.2 s (expected %.4f, got %.4f)"), ExpectedApproach, Leg.ApproachSec),
		FMath::IsNearlyEqual(Leg.ApproachSec, ExpectedApproach, 1e-9) && FMath::IsNearlyEqual(ExpectedApproach, 4.2, 1e-6));
	TestTrue(FString::Printf(TEXT("exit = trapezoid 200 -> 0 cm/s over 1000 cm, 6.0 s (expected %.4f, got %.4f)"), ExpectedExit, Leg.ExitSec),
		FMath::IsNearlyEqual(Leg.ExitSec, ExpectedExit, 1e-9) && FMath::IsNearlyEqual(ExpectedExit, 6.0, 1e-6));
	TestTrue(TEXT("the clip's own duration"), FMath::IsNearlyEqual(Leg.PieceSec, 1.2, 1e-12));
	TestTrue(FString::Printf(TEXT("leg = approach + clip + exit = 11.4 s (got %.4f)"), Leg.TravelSecondsSolved),
		FMath::IsNearlyEqual(Leg.TravelSecondsSolved, 11.4, 1e-6));
	TestTrue(TEXT("GOAL arrives at 11.4 s"), FMath::IsNearlyEqual(R.Marks[1].ArrivalTimeSec, 11.4, 1e-6));
	TestTrue(TEXT("walked spans: 800 / 200 (clip) / 1000 cm"),
		FMath::IsNearlyEqual(Leg.ApproachLengthCm, 800.0, 1e-6) && FMath::IsNearlyEqual(Leg.PieceLengthCm, 200.0, 1e-6)
		&& FMath::IsNearlyEqual(Leg.ExitLengthCm, 1000.0, 1e-6));
	TestTrue(TEXT("takes off and lands at the clip's speeds"),
		FMath::IsNearlyEqual(Leg.TakeOffSpeedCmS, 200.0, 1e-9) && FMath::IsNearlyEqual(Leg.LandingSpeedCmS, 200.0, 1e-9));

	if (TestEqual(TEXT("one piece result"), R.TraversalPieces.Num(), 1))
	{
		const TheatreGenAnimSolver::FTraversalPieceResult& P = R.TraversalPieces[0];
		TestTrue(TEXT("hand-off at 4.2 s"), FMath::IsNearlyEqual(P.TakeOffTimeSec, 4.2, 1e-6));
		TestTrue(TEXT("reclaim at 5.4 s"), FMath::IsNearlyEqual(P.LandingTimeSec, 5.4, 1e-6));
		TestTrue(TEXT("take-off driven point is the take-off, unmoved"),
			R.DrivenPoints.IsValidIndex(P.TakeOffDrivenIndex) && R.DrivenPoints[P.TakeOffDrivenIndex].Equals(FVector(800.0, 0.0, 0.0), 0.0));
		TestTrue(TEXT("landing driven point is the landing, unmoved"),
			R.DrivenPoints.IsValidIndex(P.LandingDrivenIndex) && R.DrivenPoints[P.LandingDrivenIndex].Equals(FVector(1000.0, 0.0, 0.0), 0.0));
	}
	return true;
}

//------------------------------------------------------------------------------------------------
// Authored travel: one cruise for both walks so approach + clip + exit hits the authored seconds.
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverTraversalPieceAuthoredTravelTest,
	"Theatre.GenAnim.Solver.TraversalPieceAuthoredTravelHitsTime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverTraversalPieceAuthoredTravelTest::RunTest(const FString& Parameters)
{
	TArray<TheatreGenAnimSolver::FMarkInput> Marks; TArray<FVector> Points; TArray<int32> Index;
	BuildStraightPieceScene(Marks, Points, Index);
	// 10 s leaves 8.8 s to walk 1800 cm: faster than the 10.2 s natural walk, so the cruise rises to ~239 cm/s - inside walk's
	// band and under the 1.4x "feet will slide" line.
	Marks[1].TravelSeconds = 10.0;
	Marks[1].GaitName = TEXT("walk");

	TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();
	Params.TraversalPieces.Add(MakeTestPiece(1, 1, 2, 1.2));
	const TheatreGenAnimSolver::FSolveResult R = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);
	TestTrue(TEXT("solve ok"), R.bOk);
	const TheatreGenAnimSolver::FLegResult& Leg = R.Legs[1];
	TestTrue(FString::Printf(TEXT("hits the authored 10.0 s (got %.4f)"), Leg.TravelSecondsSolved), FMath::IsNearlyEqual(Leg.TravelSecondsSolved, 10.0, 0.01));
	TestFalse(TEXT("not infeasible"), Leg.bInfeasible);
	TestTrue(FString::Printf(TEXT("cruise above the natural walk and the clip's entry speed (got %.1f)"), Leg.CruiseCmS), Leg.CruiseCmS > 200.0);
	TestTrue(TEXT("still takes off at the clip's entry speed"), FMath::IsNearlyEqual(Leg.TakeOffSpeedCmS, 200.0, 1e-9));

	// Round trip through the public trapezoid: the solved cruise reproduces 10 s with the clip in the middle.
	double Peak = 0.0;
	const double Approach = TheatreGenAnimSolver::SolveTrapezoidTimeSec(800.0, 0.0, 200.0, Leg.CruiseCmS, 500.0, 100.0, Peak);
	const double Exit = TheatreGenAnimSolver::SolveTrapezoidTimeSec(1000.0, 200.0, 0.0, Leg.CruiseCmS, 500.0, 100.0, Peak);
	TestTrue(FString::Printf(TEXT("round trip: %.4f + 1.2 + %.4f = 10 s"), Approach, Exit), FMath::IsNearlyEqual(Approach + 1.2 + Exit, 10.0, 0.01));
	TestTrue(TEXT("hand-off = approach time"), R.TraversalPieces.Num() == 1 && FMath::IsNearlyEqual(R.TraversalPieces[0].TakeOffTimeSec, Approach, 1e-6));
	return true;
}

//------------------------------------------------------------------------------------------------
// The clip makes the authored time impossible -> warn, flag, solve anyway (both directions).
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverTraversalPieceInfeasibleTest,
	"Theatre.GenAnim.Solver.TraversalPieceImpossibleTimeWarnsAndSolvesAnyway",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverTraversalPieceInfeasibleTest::RunTest(const FString& Parameters)
{
	TArray<TheatreGenAnimSolver::FMarkInput> Marks; TArray<FVector> Points; TArray<int32> Index;
	BuildStraightPieceScene(Marks, Points, Index);
	TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();
	Params.TraversalPieces.Add(MakeTestPiece(1, 1, 2, 1.2));

	// 1. Too short: the 1.2 s clip alone outlasts a 1.0 s leg. No pace can fix that, so the walks go at the NATURAL pace (never
	//    the sprint-plus search bound) and the leg arrives at the natural 11.4 s, 10.4 s late.
	{
		TArray<TheatreGenAnimSolver::FMarkInput> Short = Marks;
		Short[1].TravelSeconds = 1.0;
		Short[1].GaitName = TEXT("walk");
		const TheatreGenAnimSolver::FSolveResult R = TheatreGenAnimSolver::Solve(Short, Points, Index, TConstArrayView<float>(), Params);
		TestTrue(TEXT("too short: solve ok (warns, does not fail)"), R.bOk);
		TestTrue(TEXT("too short: flagged infeasible"), R.Legs[1].bInfeasible);
		TestTrue(TEXT("too short: the warning says the clip alone fills the time"), AnyWarningContains(R, TEXT("alone fills")));
		TestTrue(TEXT("too short: the warning says how late"), AnyWarningContains(R, TEXT("10.400s late")));
		TestTrue(FString::Printf(TEXT("too short: walks at walk's natural 200 cm/s (got %.3f)"), R.Legs[1].CruiseCmS), FMath::IsNearlyEqual(R.Legs[1].CruiseCmS, 200.0, 1e-9));
		TestFalse(TEXT("too short: no sliding-feet speed"), AnyWarningContains(R, TEXT("feet will slide")));
		TestTrue(FString::Printf(TEXT("too short: arrives at the natural 11.4 s (got %.4f)"), R.Marks[1].ArrivalTimeSec), FMath::IsNearlyEqual(R.Marks[1].ArrivalTimeSec, 11.4, 1e-6));
	}

	// 1a. Tiny remainder: 1.3 s leaves 0.1 s to walk 1800 cm - reachable only far above sprint's natural pace x1.4 (980 cm/s
	//     with this table), so the same rule applies: natural pace, 11.4 s, 10.1 s late, never a sprint-plus speed.
	{
		TArray<TheatreGenAnimSolver::FMarkInput> Tiny = Marks;
		Tiny[1].TravelSeconds = 1.3;
		Tiny[1].GaitName = TEXT("walk");
		const TheatreGenAnimSolver::FSolveResult R = TheatreGenAnimSolver::Solve(Tiny, Points, Index, TConstArrayView<float>(), Params);
		TestTrue(TEXT("tiny remainder: solve ok (warns, does not fail)"), R.bOk);
		TestTrue(TEXT("tiny remainder: flagged infeasible"), R.Legs[1].bInfeasible);
		TestTrue(TEXT("tiny remainder: the warning names the speed it would need"), AnyWarningContains(R, TEXT("would need a walk faster than 980 cm/s")));
		TestTrue(TEXT("tiny remainder: the warning says how late"), AnyWarningContains(R, TEXT("10.100s late")));
		TestTrue(FString::Printf(TEXT("tiny remainder: walks at walk's natural 200 cm/s (got %.3f)"), R.Legs[1].CruiseCmS), FMath::IsNearlyEqual(R.Legs[1].CruiseCmS, 200.0, 1e-9));
		TestFalse(TEXT("tiny remainder: no sliding-feet speed"), AnyWarningContains(R, TEXT("feet will slide")));
		TestTrue(FString::Printf(TEXT("tiny remainder: arrives at the natural 11.4 s (got %.4f)"), R.Marks[1].ArrivalTimeSec), FMath::IsNearlyEqual(R.Marks[1].ArrivalTimeSec, 11.4, 1e-6));

		TArray<TheatreGenAnimSolver::FMarkInput> TinyAuto = Tiny;
		TinyAuto[1].GaitName.Reset();
		const TheatreGenAnimSolver::FSolveResult A = TheatreGenAnimSolver::Solve(TinyAuto, Points, Index, TConstArrayView<float>(), Params);
		TestTrue(TEXT("tiny remainder, auto gait: walk at its natural pace"), A.bOk && A.Legs[1].GaitIndex == 0 && FMath::IsNearlyEqual(A.Legs[1].CruiseCmS, 200.0, 1e-9));
	}

	// 1b. The same with auto gait: still the natural pace (walk), not a staged-up sprint.
	{
		TArray<TheatreGenAnimSolver::FMarkInput> ShortAuto = Marks;
		ShortAuto[1].TravelSeconds = 1.0;
		const TheatreGenAnimSolver::FSolveResult R = TheatreGenAnimSolver::Solve(ShortAuto, Points, Index, TConstArrayView<float>(), Params);
		TestTrue(TEXT("too short, auto gait: solve ok"), R.bOk);
		TestEqual(TEXT("too short, auto gait: walk"), R.Legs[1].GaitIndex, 0);
		TestTrue(TEXT("too short, auto gait: natural 200 cm/s"), FMath::IsNearlyEqual(R.Legs[1].CruiseCmS, 200.0, 1e-9));
	}

	// 2. Too long: 20 s would need a walk slower than the clip's 200 cm/s entry - walked at the entry speed, arrives early.
	{
		TArray<TheatreGenAnimSolver::FMarkInput> Long = Marks;
		Long[1].TravelSeconds = 20.0;
		Long[1].GaitName = TEXT("walk");
		const TheatreGenAnimSolver::FSolveResult R = TheatreGenAnimSolver::Solve(Long, Points, Index, TConstArrayView<float>(), Params);
		TestTrue(TEXT("too long: solve ok (warns, does not fail)"), R.bOk);
		TestTrue(TEXT("too long: flagged infeasible"), R.Legs[1].bInfeasible);
		TestTrue(TEXT("too long: the warning says early"), AnyWarningContains(R, TEXT("early")));
		TestTrue(FString::Printf(TEXT("too long: cruise floored at the entry speed (got %.3f)"), R.Legs[1].CruiseCmS), FMath::IsNearlyEqual(R.Legs[1].CruiseCmS, 200.0, 1e-9));
		TestTrue(FString::Printf(TEXT("too long: arrives at the natural 11.4 s (got %.4f)"), R.Marks[1].ArrivalTimeSec), FMath::IsNearlyEqual(R.Marks[1].ArrivalTimeSec, 11.4, 1e-6));
	}
	return true;
}

//------------------------------------------------------------------------------------------------
// Take-off and landing stay SHARP (they would be rounded without the piece); other corners still round.
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverTraversalPieceSharpTest,
	"Theatre.GenAnim.Solver.TraversalPieceTakeOffAndLandingStaySharp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverTraversalPieceSharpTest::RunTest(const FString& Parameters)
{
	// START -> navmesh corner (1000,0) -> take-off (1000,600) -> landing (1600,600) -> GOAL (1600,1600): 90 deg at all three
	// interior points, none of them a mark.
	const FVector TakeOff(1000.0, 600.0, 0.0), Landing(1600.0, 600.0, 0.0);
	TArray<TheatreGenAnimSolver::FMarkInput> Marks;
	Marks.Add({});
	TheatreGenAnimSolver::FMarkInput Goal;
	Goal.LocationUE = FVector(1600.0, 1600.0, 0.0);
	Marks.Add(Goal);
	const TArray<FVector> Points = { FVector(0.0, 0.0, 0.0), FVector(1000.0, 0.0, 0.0), TakeOff, Landing, Goal.LocationUE };
	const TArray<int32> Index = { 0, 4 };

	auto ContainsExactly = [](const TArray<FVector>& InPoints, const FVector& InPoint)
	{
		return InPoints.ContainsByPredicate([&InPoint](const FVector& P) { return P.Equals(InPoint, 0.0); });
	};

	const TheatreGenAnimSolver::FSolveResult Plain = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), MakeTestParams());
	TestTrue(TEXT("without a piece: solve ok"), Plain.bOk);
	TestFalse(TEXT("without a piece: the take-off corner is rounded away (this test's premise)"), ContainsExactly(Plain.DrivenPoints, TakeOff));

	TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();
	Params.TraversalPieces.Add(MakeTestPiece(1, 2, 3, 1.0));
	const TheatreGenAnimSolver::FSolveResult R = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);
	TestTrue(TEXT("solve ok"), R.bOk);
	TestTrue(TEXT("the take-off survives unmoved"), ContainsExactly(R.DrivenPoints, TakeOff));
	TestTrue(TEXT("the landing survives unmoved"), ContainsExactly(R.DrivenPoints, Landing));
	if (TestEqual(TEXT("one piece result"), R.TraversalPieces.Num(), 1))
	{
		const TheatreGenAnimSolver::FTraversalPieceResult& P = R.TraversalPieces[0];
		TestTrue(TEXT("reported take-off index"), R.DrivenPoints.IsValidIndex(P.TakeOffDrivenIndex) && R.DrivenPoints[P.TakeOffDrivenIndex].Equals(TakeOff, 0.0));
		TestTrue(TEXT("reported landing index"), R.DrivenPoints.IsValidIndex(P.LandingDrivenIndex) && R.DrivenPoints[P.LandingDrivenIndex].Equals(Landing, 0.0));
		TestTrue(TEXT("landing after take-off in the driven polyline"), P.LandingDrivenIndex > P.TakeOffDrivenIndex);
	}

	int32 CornerOneSamples = 0;
	for (const int32 Source : R.DrivenSourceIndex)
	{
		CornerOneSamples += (Source == 1) ? 1 : 0;
	}
	TestTrue(TEXT("the navmesh corner before the take-off is still rounded"), CornerOneSamples > 1);
	const double ApproachStraight = 1000.0 + 600.0;
	TestTrue(FString::Printf(TEXT("approach length is the ROUNDED one (straight %.0f, got %.1f)"), ApproachStraight, R.Legs[1].ApproachLengthCm),
		R.Legs[1].ApproachLengthCm < ApproachStraight - 1.0 && R.Legs[1].ApproachLengthCm > ApproachStraight - 100.0);
	TestTrue(TEXT("exit length unrounded (landing is sharp, GOAL is the end)"), FMath::IsNearlyEqual(R.Legs[1].ExitLengthCm, 1000.0, 1e-6));
	TestTrue(TEXT("the log says why the piece corners are sharp"), AnyWarningContains(R, TEXT("traversal piece on leg 1")));
	TestFalse(TEXT("and does not blame the navmesh for them"), AnyWarningContains(R, TEXT("could NOT be rounded")));
	return true;
}

//------------------------------------------------------------------------------------------------
// Malformed pieces are refused (bOk false), a well-formed one is not.
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverTraversalPieceRefusalTest,
	"Theatre.GenAnim.Solver.TraversalPieceRefusesMalformed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverTraversalPieceRefusalTest::RunTest(const FString& Parameters)
{
	TArray<TheatreGenAnimSolver::FMarkInput> Marks; TArray<FVector> Points; TArray<int32> Index;
	BuildStraightPieceScene(Marks, Points, Index);

	auto SolveWith = [&](const TArray<TheatreGenAnimSolver::FTraversalPieceInput>& InPieces)
	{
		TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();
		Params.TraversalPieces = InPieces;
		return TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params).bOk;
	};

	TestTrue(TEXT("well formed: accepted"), SolveWith({ MakeTestPiece(1, 1, 2, 1.2) }));
	TestTrue(TEXT("take-off ON the previous mark and landing ON the mark: accepted"), SolveWith({ MakeTestPiece(1, 0, 3, 1.2) }));
	TestFalse(TEXT("leg 0 (START has no leg in)"), SolveWith({ MakeTestPiece(0, 1, 2, 1.2) }));
	TestFalse(TEXT("leg past the GOAL"), SolveWith({ MakeTestPiece(2, 1, 2, 1.2) }));
	TestFalse(TEXT("take-off == landing"), SolveWith({ MakeTestPiece(1, 2, 2, 1.2) }));
	TestFalse(TEXT("landing before take-off"), SolveWith({ MakeTestPiece(1, 2, 1, 1.2) }));
	TestFalse(TEXT("landing outside the leg"), SolveWith({ MakeTestPiece(1, 1, 4, 1.2) }));
	TestFalse(TEXT("zero duration"), SolveWith({ MakeTestPiece(1, 1, 2, 0.0) }));
	TestFalse(TEXT("two pieces on one leg"), SolveWith({ MakeTestPiece(1, 1, 2, 1.2), MakeTestPiece(1, 1, 2, 1.2) }));
	TheatreGenAnimSolver::FTraversalPieceInput Negative = MakeTestPiece(1, 1, 2, 1.2);
	Negative.EntrySpeedCmS = -1.0;
	TestFalse(TEXT("negative entry speed"), SolveWith({ Negative }));
	TheatreGenAnimSolver::FTraversalPieceInput LateCrossing = MakeTestPiece(1, 1, 2, 1.2);
	LateCrossing.SecondsToLedge = 1.5;
	TestFalse(TEXT("crossing time past the clip's end"), SolveWith({ LateCrossing }));
	TheatreGenAnimSolver::FTraversalPieceInput StraddleGoal = MakeTestPiece(1, 1, 2, 1.2);
	StraddleGoal.bStraddlesMark = true;
	StraddleGoal.SecondsToLedge = 0.5;
	TestFalse(TEXT("straddling the GOAL (no leg out of it)"), SolveWith({ StraddleGoal }));
	return true;
}

//------------------------------------------------------------------------------------------------
// A piece on leg 2 leaves leg 1 bit-for-bit as it was (a leg without a piece is solved as before).
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverTraversalPieceOtherLegUntouchedTest,
	"Theatre.GenAnim.Solver.TraversalPieceLeavesOtherLegsUnchanged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverTraversalPieceOtherLegUntouchedTest::RunTest(const FString& Parameters)
{
	// START -> PASS mark (1000,0), authored 6 s so the corner fixed point re-solves it -> GOAL (1000,2000) with a piece on the
	// straight second leg: take-off (1000,800), landing (1000,1000).
	TArray<TheatreGenAnimSolver::FMarkInput> Marks;
	Marks.Add({});
	TheatreGenAnimSolver::FMarkInput Pass;
	Pass.LocationUE = FVector(1000.0, 0.0, 0.0);
	Pass.TravelSeconds = 6.0;
	Marks.Add(Pass);
	TheatreGenAnimSolver::FMarkInput Goal;
	Goal.LocationUE = FVector(1000.0, 2000.0, 0.0);
	Marks.Add(Goal);
	const TArray<FVector> Points = { FVector(0.0, 0.0, 0.0), Pass.LocationUE, FVector(1000.0, 800.0, 0.0), FVector(1000.0, 1000.0, 0.0), Goal.LocationUE };
	const TArray<int32> Index = { 0, 1, 4 };

	const TheatreGenAnimSolver::FSolveResult Plain = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), MakeTestParams());
	TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();
	Params.TraversalPieces.Add(MakeTestPiece(2, 2, 3, 1.2));
	const TheatreGenAnimSolver::FSolveResult R = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);

	TestTrue(TEXT("both solve"), Plain.bOk && R.bOk);
	TestEqual(TEXT("leg 1 cruise identical"), R.Legs[1].CruiseCmS, Plain.Legs[1].CruiseCmS);
	TestEqual(TEXT("leg 1 time identical"), R.Legs[1].TravelSecondsSolved, Plain.Legs[1].TravelSecondsSolved);
	TestEqual(TEXT("leg 1 rounded length identical"), R.Legs[1].RoundedLengthCm, Plain.Legs[1].RoundedLengthCm);
	TestEqual(TEXT("leg 1 end speed identical"), R.Legs[1].EndSpeedCmS, Plain.Legs[1].EndSpeedCmS);
	TestEqual(TEXT("PASS mark arrival identical"), R.Marks[1].ArrivalTimeSec, Plain.Marks[1].ArrivalTimeSec);
	TestFalse(TEXT("leg 1 carries no piece"), R.Legs[1].bHasTraversalPiece);
	TestTrue(TEXT("leg 2 carries the piece"), R.Legs[2].bHasTraversalPiece);
	TestTrue(TEXT("leg 2's approach starts at the PASS carry-out"), FMath::IsNearlyEqual(R.Legs[2].StartSpeedCmS, FMath::Min(R.Legs[1].EndSpeedCmS, R.Legs[2].CruiseCmS), 1e-9));
	TestTrue(TEXT("GOAL arrival = PASS departure + leg 2"),
		FMath::IsNearlyEqual(R.Marks[2].ArrivalTimeSec, R.Marks[1].DepartureTimeSec + R.Legs[2].TravelSecondsSolved, 1e-9));
	TestTrue(TEXT("hand-off = PASS departure + leg 2's approach"),
		R.TraversalPieces.Num() == 1 && FMath::IsNearlyEqual(R.TraversalPieces[0].TakeOffTimeSec, R.Marks[1].DepartureTimeSec + R.Legs[2].ApproachSec, 1e-9));
	return true;
}

//------------------------------------------------------------------------------------------------
// Lead ruling 2026-10-13: a vault / hurdle is a pass-through MARK ON THE OBSTACLE. The piece straddles
// it - take-off on the leg in, landing on the leg out; the mark is crossed mid-clip.
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverTraversalPieceStraddleTest,
	"Theatre.GenAnim.Solver.TraversalPieceStraddlesPassMark",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverTraversalPieceStraddleTest::RunTest(const FString& Parameters)
{
	// START (0,0) -> take-off (900,0) -> obstacle PASS mark (1000,0) -> landing (1100,0) -> GOAL (2000,0). A 1.2 s clip that
	// crosses the mark 0.5 s after the take-off. Walk 200 cm/s, accel 500, decel 100 (MakeTestGaitTable).
	TArray<TheatreGenAnimSolver::FMarkInput> Marks;
	Marks.Add({});
	TheatreGenAnimSolver::FMarkInput Obstacle;
	Obstacle.LocationUE = FVector(1000.0, 0.0, 0.0);
	Marks.Add(Obstacle);
	TheatreGenAnimSolver::FMarkInput Goal;
	Goal.LocationUE = FVector(2000.0, 0.0, 0.0);
	Marks.Add(Goal);
	const TArray<FVector> Points = { FVector(0.0, 0.0, 0.0), FVector(900.0, 0.0, 0.0), Obstacle.LocationUE, FVector(1100.0, 0.0, 0.0), Goal.LocationUE };
	const TArray<int32> Index = { 0, 2, 4 };

	TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();
	TheatreGenAnimSolver::FTraversalPieceInput Vault = MakeTestPiece(1, 1, 3, 1.2);
	Vault.bStraddlesMark = true;
	Vault.SecondsToLedge = 0.5;
	Params.TraversalPieces.Add(Vault);

	double Peak = 0.0;

	// 1. Blank travel: approach 0 -> 200 over 900 cm = 0.4 + 4.3 = 4.7 s; the mark at 4.7 + 0.5 = 5.2 s; landing at 5.9 s;
	//    then 200 -> 0 over 900 cm = 3.5 + 2.0 = 5.5 s -> GOAL at 11.4 s.
	{
		const TheatreGenAnimSolver::FSolveResult R = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);
		TestTrue(TEXT("blank: solve ok"), R.bOk);
		if (!R.bOk || !TestEqual(TEXT("blank: one piece result"), R.TraversalPieces.Num(), 1))
		{
			return false;
		}
		const TheatreGenAnimSolver::FTraversalPieceResult& P = R.TraversalPieces[0];
		TestTrue(TEXT("blank: the result says straddling"), P.bStraddlesMark);
		TestTrue(FString::Printf(TEXT("blank: take-off at 4.7 s (got %.4f)"), P.TakeOffTimeSec), FMath::IsNearlyEqual(P.TakeOffTimeSec, 4.7, 1e-6));
		TestTrue(FString::Printf(TEXT("blank: the obstacle mark = take-off + crossing time = 5.2 s (got %.4f)"), R.Marks[1].ArrivalTimeSec),
			FMath::IsNearlyEqual(R.Marks[1].ArrivalTimeSec, P.TakeOffTimeSec + 0.5, 1e-9) && FMath::IsNearlyEqual(R.Marks[1].ArrivalTimeSec, 5.2, 1e-6));
		TestTrue(TEXT("blank: CrossingTimeSec is the mark's arrival"), FMath::IsNearlyEqual(P.CrossingTimeSec, R.Marks[1].ArrivalTimeSec, 1e-9));
		TestTrue(TEXT("blank: landing = take-off + the whole clip"), FMath::IsNearlyEqual(P.LandingTimeSec, P.TakeOffTimeSec + 1.2, 1e-9));
		TestTrue(TEXT("blank: leg in ends inside the clip"), R.Legs[1].bEndsInsideClip && !R.Legs[1].bStartsInsideClip);
		TestTrue(TEXT("blank: leg out starts inside the clip"), R.Legs[2].bStartsInsideClip && !R.Legs[2].bEndsInsideClip);
		TestTrue(TEXT("blank: leg in = approach + 0.5 s of clip"), FMath::IsNearlyEqual(R.Legs[1].PieceSec, 0.5, 1e-12)
			&& FMath::IsNearlyEqual(R.Legs[1].TravelSecondsSolved, R.Legs[1].ApproachSec + 0.5, 1e-12));
		TestTrue(TEXT("blank: leg out = the remaining 0.7 s of clip + the exit walk"), FMath::IsNearlyEqual(R.Legs[2].HeadClipSec, 0.7, 1e-12)
			&& FMath::IsNearlyEqual(R.Legs[2].TravelSecondsSolved, 0.7 + R.Legs[2].ExitSec, 1e-12));
		const double ExpectedExit = TheatreGenAnimSolver::SolveTrapezoidTimeSec(900.0, 200.0, 0.0, 200.0, 500.0, 100.0, Peak);
		TestTrue(FString::Printf(TEXT("blank: the next leg walks from the landing at the clip's exit speed (expected %.4f, got %.4f)"), ExpectedExit, R.Legs[2].ExitSec),
			FMath::IsNearlyEqual(R.Legs[2].ExitSec, ExpectedExit, 1e-9) && FMath::IsNearlyEqual(R.Legs[2].LandingSpeedCmS, 200.0, 1e-9));
		TestTrue(TEXT("blank: GOAL = landing + exit walk = 11.4 s"),
			FMath::IsNearlyEqual(R.Marks[2].ArrivalTimeSec, P.LandingTimeSec + R.Legs[2].ExitSec, 1e-9) && FMath::IsNearlyEqual(R.Marks[2].ArrivalTimeSec, 11.4, 1e-6));
		TestTrue(TEXT("blank: the obstacle mark itself survives unrounded"),
			R.DrivenPoints.ContainsByPredicate([&Obstacle](const FVector& V) { return V.Equals(Obstacle.LocationUE, 0.0); }));
		TestFalse(TEXT("blank: nothing infeasible"), R.Legs[1].bInfeasible || R.Legs[2].bInfeasible);
	}

	// 2. Authored travel on BOTH legs: 4.2 s into the obstacle mark (= approach 3.7 s + 0.5 s of clip) and 5.6 s out of it
	//    (= 0.7 s of clip + a 4.9 s walk from the landing). Each leg solves its own cruise; both stay under the 1.4x-nominal
	//    "feet will slide" line every leg is held to: leg in ~269 cm/s (1.35x walk), leg out ~246 cm/s (1.23x). (4.0 s in
	//    would need a 3.5 s approach = ~295 cm/s = 1.47x walk - correctly flagged, so it is not this test's feasible case.)
	{
		TArray<TheatreGenAnimSolver::FMarkInput> Timed = Marks;
		Timed[1].TravelSeconds = 4.2;
		Timed[1].GaitName = TEXT("walk");
		Timed[2].TravelSeconds = 5.6;
		Timed[2].GaitName = TEXT("walk");
		const TheatreGenAnimSolver::FSolveResult R = TheatreGenAnimSolver::Solve(Timed, Points, Index, TConstArrayView<float>(), Params);
		TestTrue(TEXT("timed: solve ok"), R.bOk);
		if (!R.bOk || R.TraversalPieces.Num() != 1)
		{
			return false;
		}
		const TheatreGenAnimSolver::FTraversalPieceResult& P = R.TraversalPieces[0];
		TestTrue(FString::Printf(TEXT("timed: the obstacle mark at the authored 4.2 s (got %.4f)"), R.Marks[1].ArrivalTimeSec), FMath::IsNearlyEqual(R.Marks[1].ArrivalTimeSec, 4.2, 0.01));
		TestTrue(FString::Printf(TEXT("timed: take-off 0.5 s before it (got %.4f)"), P.TakeOffTimeSec), FMath::IsNearlyEqual(P.TakeOffTimeSec, R.Marks[1].ArrivalTimeSec - 0.5, 1e-9));
		TestTrue(TEXT("timed: leg in sped up above the natural walk"), R.Legs[1].CruiseCmS > 200.0);
		TestTrue(FString::Printf(TEXT("timed: leg out takes the authored 5.6 s (got %.4f)"), R.Legs[2].TravelSecondsSolved), FMath::IsNearlyEqual(R.Legs[2].TravelSecondsSolved, 5.6, 0.01));
		TestTrue(TEXT("timed: GOAL = obstacle mark + 5.6 s"), FMath::IsNearlyEqual(R.Marks[2].ArrivalTimeSec, R.Marks[1].DepartureTimeSec + R.Legs[2].TravelSecondsSolved, 1e-9));
		TestTrue(TEXT("timed: the leg out starts at the landing (no carry-in, clip exit speed)"),
			FMath::IsNearlyEqual(R.Legs[2].StartSpeedCmS, 0.0, 1e-12) && FMath::IsNearlyEqual(R.Legs[2].LandingSpeedCmS, 200.0, 1e-9));
		TestTrue(TEXT("timed: GOAL = landing + exit walk"), FMath::IsNearlyEqual(R.Marks[2].ArrivalTimeSec, P.LandingTimeSec + R.Legs[2].ExitSec, 1e-9));
		TestFalse(TEXT("timed: nothing infeasible"), R.Legs[1].bInfeasible || R.Legs[2].bInfeasible);
	}

	// 3. Refusals specific to straddling.
	{
		TArray<TheatreGenAnimSolver::FMarkInput> Held = Marks;
		Held[1].HoldSeconds = 1.0; // a STOP mark cannot be passed by a clip
		TestFalse(TEXT("refused: straddling a mark with a hold"), TheatreGenAnimSolver::Solve(Held, Points, Index, TConstArrayView<float>(), Params).bOk);

		TheatreGenAnimSolver::FSolveParams NotPast = MakeTestParams();
		TheatreGenAnimSolver::FTraversalPieceInput Short = Vault;
		Short.LandingWaypointIndex = 2; // lands ON the mark - that is the one-leg form, not a straddle
		NotPast.TraversalPieces.Add(Short);
		TestFalse(TEXT("refused: a straddle whose landing is not past the mark"), TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), NotPast).bOk);

		TheatreGenAnimSolver::FSolveParams OneLegPast = MakeTestParams();
		TheatreGenAnimSolver::FTraversalPieceInput Unflagged = Vault;
		Unflagged.bStraddlesMark = false; // indices straddle the mark but the piece does not say so - refused, not reinterpreted
		OneLegPast.TraversalPieces.Add(Unflagged);
		TestFalse(TEXT("refused: one-leg piece landing past its mark"), TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), OneLegPast).bOk);
	}
	return true;
}

//------------------------------------------------------------------------------------------------
// Route-baker/9 (main agent 2026-10-14): a slowdown into a take-off that cannot reach the clip's entry speed is timed along the
// bake's take-off speed cap, across the exit walk to a PASS and the approach - the sc_02 sh002 run-3 course (run mantle landing
// 35.6 cm short of m005, then 89.3 cm to a walk climb entered at 200 cm/s; run = 500 cm/s, start accel 701.5, stop decel 297.5).
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverTakeOffCapTest,
	"Theatre.GenAnim.Solver.TraversalPieceSlowdownFollowsTakeOffCap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverTakeOffCapTest::RunTest(const FString& Parameters)
{
	constexpr double Au = 701.5, Ad = 297.5, Run = 500.0, Entry = 200.0, ExitCm = 35.6, ApproachCm = 89.3;
	double Peak = 0.0;
	// The /7 - /9 preview: 500 cm/s to m005, then a slowdown that never gets near 200 (444 cm/s at the take-off): 0.260 s.
	const double Old = TheatreGenAnimSolver::SolveTrapezoidTimeSec(ExitCm, Run, Run, Run, Au, Ad, Peak)
		+ TheatreGenAnimSolver::SolveTrapezoidTimeSec(ApproachCm, Run, Entry, Run, Au, Ad, Peak);
	TestTrue(FString::Printf(TEXT("the old model: 0.260 s (%.4f)"), Old), FMath::IsNearlyEqual(Old, 0.2605, 0.002));
	// The bake: onto the cap sqrt(200^2 + 2 x 297.5 x d) at the hand-back (338 cm/s at 124.9 cm), braking down it to 200 at the take-off.
	double End = 0.0;
	const double CappedExit = TheatreGenAnimSolver::SolveCappedWalkTimeSec(ExitCm, Run, Run, Au, Ad, Entry, ApproachCm, End);
	TestTrue(FString::Printf(TEXT("the exit walk ends ON the cap: 305 cm/s (%.2f)"), End), FMath::IsNearlyEqual(End, FMath::Sqrt(Entry * Entry + 2.0 * Ad * ApproachCm), 1e-6));
	const double New = CappedExit + TheatreGenAnimSolver::SolveTrapezoidTimeSec(ApproachCm, End, Entry, Run, Au, Ad, Peak);
	TestTrue(FString::Printf(TEXT("the capped model: ~0.464 s, the bake's ~0.465 s (%.4f)"), New), FMath::IsNearlyEqual(New, 0.4642, 0.003));
	// = the closed form along the whole cap curve: (sqrt(v1^2 + 2 a d) - v1) / a over 124.9 cm.
	TestTrue(TEXT("= (sqrt(v1^2 + 2 a d) - v1) / a"), FMath::IsNearlyEqual(New, (FMath::Sqrt(Entry * Entry + 2.0 * Ad * (ExitCm + ApproachCm)) - Entry) / Ad, 1e-6));
	// Where the cap does not bind it is the plain profile: a walk far from the take-off accelerates and cruises as before.
	const double Free = TheatreGenAnimSolver::SolveCappedWalkTimeSec(1000.0, 0.0, Run, Au, Ad, Entry, 2000.0, End);
	TestTrue(TEXT("unbound: the trapezoid's time"), FMath::IsNearlyEqual(Free, TheatreGenAnimSolver::SolveTrapezoidTimeSec(1000.0, 0.0, Run, Run, Au, Ad, Peak), 1e-9));

	// Through Solve(): START -> m1 PASS (a mantle-like piece lands 35.6 cm short of it) -> m2 GOAL (a climb-like piece 89.3 cm after m1).
	TArray<TheatreGenAnimSolver::FMarkInput> Marks;
	Marks.Add({});
	TheatreGenAnimSolver::FMarkInput M1;
	M1.LocationUE = FVector(1000.0, 0.0, 0.0);
	M1.GaitName = TEXT("run");
	Marks.Add(M1);
	TheatreGenAnimSolver::FMarkInput M2;
	M2.LocationUE = FVector(2000.0, 0.0, 0.0);
	M2.GaitName = TEXT("run");
	Marks.Add(M2);
	const TArray<FVector> Points = { FVector::ZeroVector, FVector(700.0, 0, 0), FVector(1000.0 - ExitCm, 0, 0), FVector(1000.0, 0, 0),
		FVector(1000.0 + ApproachCm, 0, 0), FVector(1289.3, 0, 0), FVector(2000.0, 0, 0) };
	const TArray<int32> Index = { 0, 3, 6 };
	TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();
	Params.Gaits.Rows[1] = { TEXT("run"), Run, Au, Ad };
	TheatreGenAnimSolver::FTraversalPieceInput Mantle;
	Mantle.ToMarkIndex = 1;
	Mantle.TakeOffWaypointIndex = 1;
	Mantle.LandingWaypointIndex = 2;
	Mantle.SecondsToHandBack = 0.732;
	Mantle.EntrySpeedCmS = Run;
	Mantle.ExitSpeedCmS = Run;
	Params.TraversalPieces.Add(Mantle);
	TheatreGenAnimSolver::FTraversalPieceInput Climb;
	Climb.ToMarkIndex = 2;
	Climb.TakeOffWaypointIndex = 4;
	Climb.LandingWaypointIndex = 5;
	Climb.SecondsToHandBack = 2.973;
	Climb.EntrySpeedCmS = Entry;
	Climb.ExitSpeedCmS = 96.0;
	Params.TraversalPieces.Add(Climb);
	const TheatreGenAnimSolver::FSolveResult R = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);
	if (TestTrue(TEXT("solve ok"), R.bOk) && TestEqual(TEXT("two pieces"), R.TraversalPieces.Num(), 2))
	{
		const double Between = R.TraversalPieces[1].TakeOffTimeSec - R.TraversalPieces[0].LandingTimeSec;
		TestTrue(FString::Printf(TEXT("landing -> next take-off follows the cap: %.4f s (expected %.4f)"), Between, New), FMath::IsNearlyEqual(Between, New, 1e-6));
		TestTrue(TEXT("carried into m2's leg at the cap speed"), FMath::IsNearlyEqual(R.Legs[2].StartSpeedCmS, FMath::Sqrt(Entry * Entry + 2.0 * Ad * ApproachCm), 1e-6));
	}
	return true;
}

//------------------------------------------------------------------------------------------------
// Route-baker/9 review fix (2026-10-14, "carried speed into a STOP"): an exit walk from a hand-back into a STOP / GOAL that is too
// short to stop from the clip's exit speed drops onto the stop ramp sqrt(2 a d) - the speed the bake now seeds
// (TheatreRouteTraversal::WalkAfterHandBackIntoStopCmS) - and arrives AT REST, instead of arriving still moving.
// sc_02 sh002 numbers: a run mantle (exit 500 cm/s) landing 35.6 cm short of a GOAL top; run = 500 cm/s, accel 701.5, decel 297.5.
//------------------------------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreGenAnimSolverExitIntoStopTest,
	"Theatre.GenAnim.Solver.TraversalPieceExitIntoStopFollowsStopRamp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreGenAnimSolverExitIntoStopTest::RunTest(const FString& Parameters)
{
	constexpr double Au = 701.5, Ad = 297.5, Run = 500.0, ExitCm = 35.6;
	const double Ramp = TheatreGenAnimSolver::StopRampSpeedCapCmS(ExitCm, Ad);
	TestTrue(FString::Printf(TEXT("the stop ramp at 35.6 cm: 145.5 cm/s (%.2f)"), Ramp), FMath::IsNearlyEqual(Ramp, FMath::Sqrt(2.0 * Ad * ExitCm), 1e-12));
	TestTrue(TEXT("the ramp floors its decel at 1 and its distance at 0"), FMath::IsNearlyEqual(TheatreGenAnimSolver::StopRampSpeedCapCmS(-3.0, 297.5), 0.0, 1e-12)
		&& FMath::IsNearlyEqual(TheatreGenAnimSolver::StopRampSpeedCapCmS(50.0, 0.0), 10.0, 1e-12));

	double Peak = 0.0;
	// The old model: the trapezoid's decelerate-only fallback - 0.073 s, arriving at 478 cm/s.
	const double Old = TheatreGenAnimSolver::SolveTrapezoidTimeSec(ExitCm, Run, 0.0, Run, Au, Ad, Peak);
	TestTrue(FString::Printf(TEXT("the old model arrived still moving (%.1f cm/s)"), Peak), Peak > 400.0);
	// The new model: onto the ramp at the hand-back, braking down it to rest ON the mark: sqrt(2 d / a) = 0.489 s.
	const double Expected = FMath::Sqrt(2.0 * ExitCm / Ad);

	// START (0,0,0) -> take-off (700) -> landing (964.4) -> GOAL (1000), one leg, a one-leg piece landing short of the GOAL.
	TArray<TheatreGenAnimSolver::FMarkInput> Marks;
	Marks.Add({});
	TheatreGenAnimSolver::FMarkInput Goal;
	Goal.LocationUE = FVector(1000.0, 0.0, 0.0);
	Goal.GaitName = TEXT("run");
	Marks.Add(Goal);
	const TArray<FVector> Points = { FVector::ZeroVector, FVector(700.0, 0, 0), FVector(1000.0 - ExitCm, 0, 0), FVector(1000.0, 0, 0) };
	const TArray<int32> Index = { 0, 3 };
	TheatreGenAnimSolver::FSolveParams Params = MakeTestParams();
	Params.Gaits.Rows[1] = { TEXT("run"), Run, Au, Ad };
	TheatreGenAnimSolver::FTraversalPieceInput Mantle;
	Mantle.ToMarkIndex = 1;
	Mantle.TakeOffWaypointIndex = 1;
	Mantle.LandingWaypointIndex = 2;
	Mantle.SecondsToHandBack = 0.732;
	Mantle.EntrySpeedCmS = Run;
	Mantle.ExitSpeedCmS = Run;
	Mantle.ClipGaitIndex = 1;
	Params.TraversalPieces.Add(Mantle);
	const TheatreGenAnimSolver::FSolveResult R = TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);
	if (TestTrue(TEXT("solve ok"), R.bOk) && TestEqual(TEXT("one piece"), R.TraversalPieces.Num(), 1))
	{
		const TheatreGenAnimSolver::FLegResult& Leg = R.Legs[1];
		TestTrue(FString::Printf(TEXT("the exit walk follows the stop ramp: %.4f s (expected %.4f, the old %.4f)"), Leg.ExitSec, Expected, Old),
			FMath::IsNearlyEqual(Leg.ExitSec, Expected, 1e-6));
		TestTrue(FString::Printf(TEXT("... and arrives AT REST (%.4f cm/s)"), Leg.EndSpeedCmS), FMath::IsNearlyEqual(Leg.EndSpeedCmS, 0.0, 1e-6));
		TestTrue(TEXT("the GOAL = hand-back + that walk"), FMath::IsNearlyEqual(R.Marks[1].ArrivalTimeSec, R.TraversalPieces[0].LandingTimeSec + Expected, 1e-6));
		TestTrue(TEXT("still flagged: the clip's exit speed cannot be carried into the stop (the warning names the ramp's speed)"),
			Leg.bInfeasible && AnyWarningContains(R, TEXT("too short to stop")) && AnyWarningContains(R, TEXT("stop ramp")));
	}

	// A STOP far enough to stop from the exit speed: the trapezoid, to the bit (BuildStraightPieceScene: 1000 cm from 200 cm/s at 100).
	{
		TArray<TheatreGenAnimSolver::FMarkInput> FarMarks; TArray<FVector> FarPoints; TArray<int32> FarIndex;
		BuildStraightPieceScene(FarMarks, FarPoints, FarIndex);
		TheatreGenAnimSolver::FSolveParams Far = MakeTestParams();
		Far.TraversalPieces.Add(MakeTestPiece(1, 1, 2, 1.2));
		const TheatreGenAnimSolver::FSolveResult F = TheatreGenAnimSolver::Solve(FarMarks, FarPoints, FarIndex, TConstArrayView<float>(), Far);
		TestTrue(TEXT("far: unchanged trapezoid"), F.bOk && FMath::IsNearlyEqual(F.Legs[1].ExitSec,
			TheatreGenAnimSolver::SolveTrapezoidTimeSec(1000.0, 200.0, 0.0, 200.0, 500.0, 100.0, Peak), 1e-12));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
