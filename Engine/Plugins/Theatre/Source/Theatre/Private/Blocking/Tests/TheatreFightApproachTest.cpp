// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreFightMath.h"
#include "Blocking/TheatreFightPairs.h"
#include "Blocking/TheatreGenAnimSolveWorld.h"
#include "Blocking/TheatreRouteTiming.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Doc 95 "As built (no wait at contact)": the pure glue between the approach plan and the timing plan the preview and the bake both use.
 *    Theatre.Route.Timing.DepartureHold     FMarkInput::DepartureHoldSeconds: added to the mark's hold, beat offsets untouched, played as ONE
 *                                           Hold step (BeatIndex INDEX_NONE, kind "departureHold") after every beat; 0 = the plan as before.
 *    Theatre.Fight.Approach.DepartureFromPlan  DepartureMarksFromPlan (START / STOP / PASS, elastic, synced), ApplyDepartureDelay (elastic
 *                                           idle first, else a departure hold), DescribeDeparture (the card / log words).
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Timing.DepartureHold; Automation RunTests Theatre.Fight.Approach; Quit"
 */

namespace
{
	// No using-directive and unique names: anonymous namespaces merge across a unity blob.
	TheatreRouteTiming::FBeatInput FightApproachIdle(const TCHAR* Name, double Seconds, bool bElastic = false)
	{
		TheatreRouteTiming::FBeatInput B;
		B.Name = Name;
		B.Kind = TEXT("idle");
		B.bElastic = bElastic;
		if (Seconds > 0.0)
		{
			B.DurationSeconds = Seconds;
		}
		return B;
	}

	TheatreRouteTiming::FMarkInput FightApproachMark(const TCHAR* Name, TArray<TheatreRouteTiming::FBeatInput> Beats = {})
	{
		TheatreRouteTiming::FMarkInput M;
		M.Name = Name;
		M.ArrivalYawDeg = 0.0;
		M.Beats = MoveTemp(Beats);
		return M;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRouteTimingDepartureHoldTest, "Theatre.Route.Timing.DepartureHold",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRouteTimingDepartureHoldTest::RunTest(const FString&)
{
	const TheatreRouteTiming::FOptions Options;
	{
		// START [idle 1 s] + a 0.5 s departure delay: hold 1.5, the idle still starts on arrival, then the departure hold is the last step.
		TArray<TheatreRouteTiming::FMarkInput> Marks = { FightApproachMark(TEXT("m001"), { FightApproachIdle(TEXT("b001"), 1.0) }), FightApproachMark(TEXT("m002")) };
		const TheatreRouteTiming::FTakePlan Before = TheatreRouteTiming::PlanTake(Marks, Options);
		Marks[0].DepartureHoldSeconds = 0.5;
		const TheatreRouteTiming::FTakePlan Plan = TheatreRouteTiming::PlanTake(Marks, Options);
		TestTrue(TEXT("hold = beats + departure"), FMath::IsNearlyEqual(Plan.Marks[0].HoldSeconds, 1.5, 1e-12) && FMath::IsNearlyEqual(Plan.Marks[0].SolverHoldSeconds, 1.5, 1e-12));
		TestTrue(TEXT("recorded on the mark"), Plan.Marks[0].DepartureHoldSeconds == 0.5 && Before.Marks[0].DepartureHoldSeconds == 0.0);
		TestTrue(TEXT("the beat's own schedule is untouched"), Plan.Marks[0].Beats[0].OffsetSeconds.Get(-1.0) == 0.0 && Plan.Marks[0].Beats[0].DurationSeconds.Get(-1.0) == 1.0);
		TArray<TheatreRouteTiming::FPlayStep> Steps;
		FString Refusal;
		TestTrue(TEXT("plays"), TheatreRouteTiming::BuildPlaySteps(Plan.Marks[0], 120.0, Steps, Refusal));
		TestTrue(TEXT("[idle, departure hold]"), Steps.Num() == 2 && Steps[0].BeatIndex == 0 && Steps[0].BudgetSeconds == 1.0);
		if (Steps.Num() == 2)
		{
			TestTrue(TEXT("the departure hold: no beat, its own kind, 0.5 s"), Steps[1].Kind == TheatreRouteTiming::EPlayStep::Hold && Steps[1].BeatIndex == INDEX_NONE
				&& Steps[1].BeatKind == TheatreRouteTiming::GDepartureHoldKind && Steps[1].BudgetSeconds == 0.5);
		}
		TArray<TheatreRouteTiming::FPlayStep> BeforeSteps;
		TestTrue(TEXT("without it: exactly the old steps"), TheatreRouteTiming::BuildPlaySteps(Before.Marks[0], 120.0, BeforeSteps, Refusal) && BeforeSteps.Num() == 1
			&& FMath::IsNearlyEqual(Before.Marks[0].HoldSeconds, 1.0, 1e-12));
	}
	{
		// A START with no beats: the departure hold is its only step (the bake then plays START's queue at t = 0).
		TArray<TheatreRouteTiming::FMarkInput> Marks = { FightApproachMark(TEXT("m001")), FightApproachMark(TEXT("m002")) };
		Marks[0].DepartureHoldSeconds = 0.25;
		const TheatreRouteTiming::FTakePlan Plan = TheatreRouteTiming::PlanTake(Marks, Options);
		TArray<TheatreRouteTiming::FPlayStep> Steps;
		FString Refusal;
		TestTrue(TEXT("a bare START holds 0.25 s"), FMath::IsNearlyEqual(Plan.Marks[0].SolverHoldSeconds, 0.25, 1e-12)
			&& TheatreRouteTiming::BuildPlaySteps(Plan.Marks[0], 120.0, Steps, Refusal) && Steps.Num() == 1 && Steps[0].BudgetSeconds == 0.25);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFightApproachFromPlanTest, "Theatre.Fight.Approach.DepartureFromPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFightApproachFromPlanTest::RunTest(const FString&)
{
	// START, PASS, STOP [elastic idle], GOAL (the contact mark).
	TArray<TheatreRouteTiming::FMarkInput> Marks = {
		FightApproachMark(TEXT("m001")),
		FightApproachMark(TEXT("m002")),
		FightApproachMark(TEXT("m003"), { FightApproachIdle(TEXT("b001"), 0.0, /*bElastic=*/true) }),
		FightApproachMark(TEXT("m004")) };
	const TheatreRouteTiming::FTakePlan Plan = TheatreRouteTiming::PlanTake(Marks, TheatreRouteTiming::FOptions());
	const TArray<TheatreFight::FDepartureMarkInfo> Infos = TheatreFightPairs::DepartureMarksFromPlan(Plan, Marks, { 1 });
	TestEqual(TEXT("one row per mark"), Infos.Num(), 4);
	if (Infos.Num() == 4)
	{
		TestTrue(TEXT("START / PASS / STOP can hold"), Infos[0].bCanHold && !Infos[1].bCanHold && Infos[2].bCanHold);
		TestTrue(TEXT("the elastic idle is seen"), !Infos[0].bElastic && Infos[2].bElastic);
		TestTrue(TEXT("the synced mark is seen"), Infos[1].bSynced && !Infos[2].bSynced);
		const TheatreFight::FDepartureStop Stop = TheatreFight::FindDepartureStop(Infos, 3, false);
		TestTrue(TEXT("the attacker leaves m003 later, in its elastic idle"), Stop.MarkIndex == 2 && Stop.bElastic && Stop.Name == TEXT("m003"));
	}

	TheatreFight::FApproachPlan Approach;
	TArray<TheatreRouteTiming::FMarkInput> Fed = Marks;
	TestFalse(TEXT("no delay: nothing applied"), TheatreFightPairs::ApplyDepartureDelay(Approach, Fed));
	TestTrue(TEXT("no delay: no words"), TheatreFightPairs::DescribeDeparture(Approach).IsEmpty());

	Approach.DepartureDelaySec = 0.4;
	Approach.DepartureMarkIndex = 2;
	Approach.DepartureMarkName = TEXT("m003");
	Approach.bDepartureElastic = true;
	TestTrue(TEXT("elastic: applied"), TheatreFightPairs::ApplyDepartureDelay(Approach, Fed));
	TestTrue(TEXT("elastic: the idle absorbs it"), Fed[2].ElasticSlackSeconds == 0.4 && Fed[2].DepartureHoldSeconds == 0.0);
	TestEqual(TEXT("elastic words"), TheatreFightPairs::DescribeDeparture(Approach), FString(TEXT("waits 0.40 s longer in its idle at m003")));
	const TheatreRouteTiming::FTakePlan Absorbed = TheatreRouteTiming::PlanTake(Fed, TheatreRouteTiming::FOptions());
	TestTrue(TEXT("elastic: the stop's hold grows by the delay"), FMath::IsNearlyEqual(Absorbed.Marks[2].HoldSeconds, Plan.Marks[2].HoldSeconds + 0.4, 1e-9));

	Fed = Marks;
	Approach.DepartureMarkIndex = 0;
	Approach.DepartureMarkName = TEXT("m001");
	Approach.bDepartureElastic = false;
	TestTrue(TEXT("hold: applied"), TheatreFightPairs::ApplyDepartureDelay(Approach, Fed));
	TestTrue(TEXT("hold: on START"), Fed[0].DepartureHoldSeconds == 0.4 && Fed[0].ElasticSlackSeconds == 0.0);
	TestEqual(TEXT("START words"), TheatreFightPairs::DescribeDeparture(Approach), FString(TEXT("leaves its start (m001) 0.40 s later")));
	Approach.DepartureMarkIndex = 9;
	TestFalse(TEXT("an index off the take: nothing applied"), TheatreFightPairs::ApplyDepartureDelay(Approach, Fed));
	return true;
}

// ---- Doc 95 "As built (arrive facing + proposal victim)" ---------------------------------------------------------------------------
//   Theatre.Fight.Facing.ApproachMath       ApproachDistanceCm (half the leg, clamped 60..100), ApproachPointFor (behind, opposite the yaw),
//                                           PlanarCornerDeg.
//   Theatre.Fight.Facing.OnTimeStand        ArrivalOnTimeSteps / IsArrivalStandOnTime: the 2-step margin + 0.06 s (sh003's 5 steps on time).
//   Theatre.Fight.Facing.MakeContactApproach  the attacker beat's mark + the derived yaw -> the request; START / no yaw / no attacker.
//   Theatre.Fight.Facing.Stitch             StitchRouteWithTraversals with an approach (injected straight-line queries): used (the final
//                                           segment heads along the derived yaw), refused (snap, bent straight, doubling back) = the plain leg,
//                                           no approach = the plain points.

namespace
{
	TheatreRouteTiming::FBeatInput FightFacingAttacker(TOptional<double> YawDeg)
	{
		TheatreRouteTiming::FBeatInput B;
		B.Name = TEXT("b001");
		B.Kind = TEXT("paired");
		B.PairRole = TEXT("attacker");
		B.PairTargetYawDeg = YawDeg;
		return B;
	}

	/** Straight-line "navmesh": every query is [From, To], except the hooks below. */
	struct FFightFacingFinder
	{
		FVector SnapVia = FVector::ZeroVector;     // added to a query's END when it ends at Via
		FVector Via = FVector(FLT_MAX);
		bool bBendViaToMark = false;              // the query from (snapped) Via returns 3 points
		bool Find(const FVector& From, const FVector& To, TArray<FVector>& Out, FString& Err) const
		{
			Out.Reset();
			const bool bToVia = To.Equals(Via, 1e-6);
			Out.Add(From);
			if (bBendViaToMark && From.Equals(Via + SnapVia, 1e-6))
			{
				Out.Add((From + To) * 0.5 + FVector(0.0, 30.0, 0.0));
			}
			Out.Add(bToVia ? To + SnapVia : To);
			return true;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFightFacingApproachMathTest, "Theatre.Fight.Facing.ApproachMath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFightFacingApproachMathTest::RunTest(const FString&)
{
	TestEqual(TEXT("a short leg: the floor"), TheatreFight::ApproachDistanceCm(40.0), TheatreFight::GApproachMinCm);
	TestEqual(TEXT("half the leg"), TheatreFight::ApproachDistanceCm(150.0), 75.0);
	TestEqual(TEXT("a long leg: the cap"), TheatreFight::ApproachDistanceCm(1000.0), TheatreFight::GApproachMaxCm);
	const FVector C(300.0, 0.0, 12.0);
	TestTrue(TEXT("yaw 0 looks +X: the point is at -X"), TheatreFight::ApproachPointFor(C, 0.0, 100.0).Equals(FVector(200.0, 0.0, 12.0), 1e-9));
	TestTrue(TEXT("yaw 90 looks +Y: the point is at -Y, Z kept"), TheatreFight::ApproachPointFor(C, 90.0, 100.0).Equals(FVector(300.0, -100.0, 12.0), 1e-9));
	TestTrue(TEXT("straight on: 0 deg"), FMath::IsNearlyEqual(TheatreFight::PlanarCornerDeg(FVector(0, 0, 0), FVector(100, 0, 0), FVector(200, 0, 50)), 0.0, 1e-6));
	TestTrue(TEXT("a right angle"), FMath::IsNearlyEqual(TheatreFight::PlanarCornerDeg(FVector(0, 0, 0), FVector(100, 0, 0), FVector(100, 100, 0)), 90.0, 1e-6));
	TestTrue(TEXT("doubling back: 180"), FMath::IsNearlyEqual(TheatreFight::PlanarCornerDeg(FVector(0, 0, 0), FVector(100, 0, 0), FVector(50, 0, 0)), 180.0, 1e-6));
	TestEqual(TEXT("a degenerate segment: 0"), TheatreFight::PlanarCornerDeg(FVector(0, 0, 0), FVector(0, 0, 0), FVector(50, 0, 0)), 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFightFacingOnTimeStandTest, "Theatre.Fight.Facing.OnTimeStand",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFightFacingOnTimeStandTest::RunTest(const FString&)
{
	const double Dt = 1.0 / 72.0; // 24 fps x 3 substeps
	TestEqual(TEXT("the 2-step margin + floor(0.06 s / dt) = 6 at 72 Hz"), TheatreFight::ArrivalOnTimeSteps(Dt), 6);
	TestTrue(TEXT("sh003's 5 steps (0.069 s) are on time"), TheatreFight::IsArrivalStandOnTime(5, Dt));
	TestTrue(TEXT("6 steps are on time"), TheatreFight::IsArrivalStandOnTime(6, Dt));
	TestFalse(TEXT("7 steps are the last resort"), TheatreFight::IsArrivalStandOnTime(7, Dt));
	TestEqual(TEXT("no step: 0"), TheatreFight::ArrivalOnTimeSteps(0.0), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFightFacingMakeContactApproachTest, "Theatre.Fight.Facing.MakeContactApproach",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFightFacingMakeContactApproachTest::RunTest(const FString&)
{
	TArray<TheatreGenAnimSolver::FMarkInput> Solver;
	Solver.AddDefaulted(2);
	Solver[0].LocationUE = FVector(0.0, 0.0, 0.0);
	Solver[1].LocationUE = FVector(300.0, 0.0, 0.0);
	TheatreGenAnimSolveWorld::FLegApproach A;
	FString Why;
	{
		TArray<TheatreRouteTiming::FMarkInput> Marks = { FightApproachMark(TEXT("m001")), FightApproachMark(TEXT("m002"), { FightApproachIdle(TEXT("b000"), 1.0) }) };
		Marks[1].Beats.Add(FightFacingAttacker(90.0));
		TestTrue(TEXT("an attacker beat with a derived yaw: an approach"), TheatreFightPairs::MakeContactApproach(Marks, Solver, A, Why));
		TestEqual(TEXT("  into its mark"), A.ToMarkIndex, 1);
		TestTrue(TEXT("  100 cm behind it, opposite +Y"), A.ViaUE.Equals(FVector(300.0, -100.0, 0.0), 1e-9));
		TestTrue(TEXT("  with the TheatreFight limits"), A.MaxSnapCm == TheatreFight::GApproachMaxSnapCm && A.MaxCornerDeg == TheatreFight::GApproachMaxCornerDeg);
	}
	{
		TArray<TheatreRouteTiming::FMarkInput> Marks = { FightApproachMark(TEXT("m001")), FightApproachMark(TEXT("m002"), { FightFacingAttacker(TOptional<double>()) }) };
		TestFalse(TEXT("no derived yaw yet: none"), TheatreFightPairs::MakeContactApproach(Marks, Solver, A, Why));
		TestTrue(TEXT("  and says why"), Why.Contains(TEXT("not known yet")));
	}
	{
		TArray<TheatreRouteTiming::FMarkInput> Marks = { FightApproachMark(TEXT("m001"), { FightFacingAttacker(0.0) }), FightApproachMark(TEXT("m002")) };
		TestFalse(TEXT("on START: none"), TheatreFightPairs::MakeContactApproach(Marks, Solver, A, Why));
		TestTrue(TEXT("  and says why"), Why.Contains(TEXT("START")));
	}
	{
		TArray<TheatreRouteTiming::FMarkInput> Marks = { FightApproachMark(TEXT("m001")), FightApproachMark(TEXT("m002"), { FightApproachIdle(TEXT("b001"), 1.0) }) };
		TestFalse(TEXT("no attacker beat: none"), TheatreFightPairs::MakeContactApproach(Marks, Solver, A, Why));
		TestTrue(TEXT("  and nothing to say"), Why.IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFightFacingStitchTest, "Theatre.Fight.Facing.Stitch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFightFacingStitchTest::RunTest(const FString&)
{
	namespace SW = TheatreGenAnimSolveWorld;
	const TArray<FVector> Marks = { FVector(0.0, 0.0, 0.0), FVector(300.0, 0.0, 0.0) };
	SW::FLegApproach A;
	A.ToMarkIndex = 1;
	A.ViaUE = FVector(300.0, -100.0, 0.0); // the contact mark wants to face +Y (yaw 90)
	A.MaxSnapCm = TheatreFight::GApproachMaxSnapCm;
	A.MaxCornerDeg = TheatreFight::GApproachMaxCornerDeg;
	const TArray<SW::FLegApproach> Approaches = { A };
	auto Stitch = [&](const FFightFacingFinder& F, TConstArrayView<SW::FLegApproach> With)
	{
		return SW::StitchRouteWithTraversals(Marks, TConstArrayView<SW::FTraversalLeg>(),
			[&F](const FVector& From, const FVector& To, TArray<FVector>& Out, FString& Err) { return F.Find(From, To, Out, Err); },
			TConstArrayView<bool>(), TConstArrayView<FString>(), With);
	};

	FFightFacingFinder Plain;
	Plain.Via = A.ViaUE;
	const SW::FTraversalStitch None = Stitch(Plain, TConstArrayView<SW::FLegApproach>());
	TestTrue(TEXT("no approach: the plain two points"), None.bOk && None.Points.Num() == 2 && None.Approaches.Num() == 0);

	const SW::FTraversalStitch Used = Stitch(Plain, Approaches);
	if (!TestTrue(FString::Printf(TEXT("stitched (%s)"), *Used.Message), Used.bOk && Used.Approaches.Num() == 1))
	{
		return false;
	}
	TestTrue(TEXT("used"), Used.Approaches[0].bUsed && Used.Approaches[0].WhyNot.IsEmpty());
	TestTrue(TEXT("START, the approach point, the mark"), Used.Points.Num() == 3 && Used.Points[1].Equals(A.ViaUE, 1e-9) && Used.Points[2].Equals(Marks[1], 1e-9));
	TestTrue(TEXT("the mark is the last point"), Used.MarkWaypointIndex.Num() == 2 && Used.MarkWaypointIndex[0] == 0 && Used.MarkWaypointIndex[1] == 2);
	if (Used.Points.Num() == 3)
	{
		const FVector Final = (Used.Points[2] - Used.Points[1]).GetSafeNormal2D();
		TestTrue(TEXT("the final straight heads along the derived yaw (+Y)"), Final.Equals(FVector(0.0, 1.0, 0.0), 1e-9));
	}
	TestTrue(TEXT("the turn at the approach point (atan: 108.4 deg)"), FMath::IsNearlyEqual(Used.Approaches[0].CornerDeg, 108.43494882, 1e-6));

	FFightFacingFinder Off = Plain;
	Off.SnapVia = FVector(0.0, -20.0, 0.0);
	const SW::FTraversalStitch Snapped = Stitch(Off, Approaches);
	TestTrue(TEXT("snapped 20 cm: not used, the plain leg"), Snapped.bOk && !Snapped.Approaches[0].bUsed && Snapped.Points.Num() == 2
		&& Snapped.Approaches[0].WhyNot.Contains(TEXT("off the walkable area")));

	FFightFacingFinder Bent = Plain;
	Bent.bBendViaToMark = true;
	const SW::FTraversalStitch Blocked = Stitch(Bent, Approaches);
	TestTrue(TEXT("a bent straight: not used, the plain leg"), Blocked.bOk && !Blocked.Approaches[0].bUsed && Blocked.Points.Num() == 2
		&& Blocked.Approaches[0].WhyNot.Contains(TEXT("blocked")));

	SW::FLegApproach Back = A;
	Back.ViaUE = FVector(400.0, 0.0, 0.0); // facing -X: the walk would pass the mark and turn 180 deg
	FFightFacingFinder BackFinder;
	BackFinder.Via = Back.ViaUE;
	const TArray<SW::FLegApproach> BackApproaches = { Back };
	const SW::FTraversalStitch Doubled = Stitch(BackFinder, BackApproaches);
	TestTrue(TEXT("doubling back: not used, the plain leg"), Doubled.bOk && !Doubled.Approaches[0].bUsed && Doubled.Points.Num() == 2
		&& Doubled.Approaches[0].WhyNot.Contains(TEXT("double back")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
