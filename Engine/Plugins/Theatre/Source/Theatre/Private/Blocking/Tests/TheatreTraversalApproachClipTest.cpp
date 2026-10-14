// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreBeatClips.h"
#include "Blocking/TheatreGenAnimSolver.h"
#include "Blocking/TheatreRouteCrossing.h"
#include "Blocking/TheatreRouteTraversal.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  2026-10-13, the sc_02 sh002 mantle that never handed off: THE APPROACH <-> CLIP RULE. The solver measures whether the walk to a
 *  take-off can accelerate to its clip's entry speed (FLegResult::TakeOffShortOfEntryPiece); TheatreRouteTraversal::WantsStandingClip
 *  turns that into "re-select for gait stand"; TheatreBeatClips::SelectTraversalClip then picks the class's stand clip. SolveRouteTake
 *  (the preview's and the bake's one solve) chains exactly these three - this test chains them the same way, without a world.
 *  PURE: no asset, no navmesh.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Traversal.ApproachClip; Quit"
 */

namespace
{
	// Unique prefix: anonymous namespaces merge across a unity blob (TheatreGenAnimSolverTest.cpp has its own MakeTestParams).
	const TCHAR* GApproachClipTestList = TEXT(R"json({"schemaVersion": 1, "notes": "test",
		"beats": {"lookAround": {"clips": ["/Mount/Idle/Break_A.Break_A"]}},
		"events": {
			"mantle": {"clips": [
				{"path": "/Mount/Mantle/Mantle_walk.Mantle_walk", "gait": "walk", "minHeightCm": 0, "maxHeightCm": 150},
				{"path": "/Mount/Mantle/Mantle_run.Mantle_run", "gait": "run", "minHeightCm": 0, "maxHeightCm": 150},
				{"path": "/Mount/Mantle/Mantle_stand.Mantle_stand", "gait": "stand", "minHeightCm": 0, "maxHeightCm": 150}]},
			"climb": {"clips": [
				{"path": "/Mount/Climb/Climb_any.Climb_any", "gait": "any", "minHeightCm": 150, "maxHeightCm": 275}]}}})json");

	TheatreGenAnimSolver::FSolveParams ApproachClipTestParams()
	{
		TheatreGenAnimSolver::FSolveParams Params;
		Params.Gaits.Rows[0] = { TEXT("walk"), 200.0, 500.0, 100.0 };
		Params.Gaits.Rows[1] = { TEXT("run"), 500.0, 700.0, 300.0 };
		Params.Gaits.Rows[2] = { TEXT("sprint"), 700.0, 450.0, 500.0 };
		Params.Gaits.RunFromCmS = 350.0;
		Params.Gaits.SprintFromCmS = 600.0;
		Params.TurnRateDegS = 120.0;
		Params.CornerSettings.MinRadiusCm = 50.0f;
		Params.CornerSettings.LatAccelCmS2 = 600.0f;
		return Params;
	}

	/** START (0,0,0) standing -> take-off (TakeOffX,0,0) -> landing (TakeOffX + 200,0,0) -> GOAL (2000,0,0): one leg with a mantle-like
	 *  piece entered at EntryCmS (walk: 200 cm/s cruise, 500 cm/s2 start accel). */
	TheatreGenAnimSolver::FSolveResult ApproachClipTestSolve(double TakeOffX, double EntryCmS)
	{
		TArray<TheatreGenAnimSolver::FMarkInput> Marks;
		Marks.Add({}); // START
		TheatreGenAnimSolver::FMarkInput Goal;
		Goal.LocationUE = FVector(2000.0, 0.0, 0.0);
		Marks.Add(Goal);
		const TArray<FVector> Points = { FVector::ZeroVector, FVector(TakeOffX, 0.0, 0.0), FVector(TakeOffX + 200.0, 0.0, 0.0), FVector(2000.0, 0.0, 0.0) };
		const TArray<int32> Index = { 0, 3 };
		TheatreGenAnimSolver::FTraversalPieceInput Piece;
		Piece.ToMarkIndex = 1;
		Piece.TakeOffWaypointIndex = 1;
		Piece.LandingWaypointIndex = 2;
		Piece.SecondsToHandBack = 1.6;
		Piece.EntrySpeedCmS = EntryCmS;
		Piece.ExitSpeedCmS = 190.0;
		Piece.ClipGaitIndex = 0;
		Piece.Label = TEXT("test mantle");
		TheatreGenAnimSolver::FSolveParams Params = ApproachClipTestParams();
		Params.TraversalPieces.Add(Piece);
		return TheatreGenAnimSolver::Solve(Marks, Points, Index, TConstArrayView<float>(), Params);
	}

	/** The chain SolveRouteTake runs: the gait the item's clip is (re-)selected for, then the selection. */
	FString ApproachClipTestChosenClip(const TheatreBeatClips::FTraversalClipList& List, const TheatreGenAnimSolver::FLegResult& Leg,
		const FString& Gait, FString& OutGaitUsed)
	{
		OutGaitUsed = TheatreRouteTraversal::WantsStandingClip(Leg, /*PieceIndex=*/0, Gait, FString()) ? FString(TheatreRouteTraversal::GStandGait) : Gait;
		TheatreBeatClips::FTraversalClipEntry Entry;
		FString How, WhyNot;
		TArray<FString> Warnings;
		return TheatreBeatClips::SelectTraversalClip(List, TheatreRouteCrossing::ETraversalClass::Mantle, OutGaitUsed, 100.0, FString(), Entry, How, WhyNot, Warnings)
			? Entry.ObjectPath : FString();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreTraversalApproachClipShortVsLongTest,
	"Theatre.Route.Traversal.ApproachClip.ShortApproachTakesStandClipLongKeepsWalk",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreTraversalApproachClipShortVsLongTest::RunTest(const FString& Parameters)
{
	TheatreBeatClips::FTraversalClipList List;
	FString Error;
	if (!TestTrue(FString::Printf(TEXT("test list parses (%s)"), *Error), TheatreBeatClips::ParseTraversalClips(GApproachClipTestList, TEXT("t.json"), List, Error)))
	{
		return false;
	}

	// SHORT: 20 cm from rest to 197 cm/s needs 197^2 / (2 x 500) = 38.8 cm at walk's start accel - the sc_02 case in miniature.
	{
		const TheatreGenAnimSolver::FSolveResult R = ApproachClipTestSolve(20.0, 197.0);
		TestTrue(TEXT("short: solve ok"), R.bOk);
		const TheatreGenAnimSolver::FLegResult& Leg = R.Legs[1];
		TestEqual(TEXT("short: the solver flags piece 0 as unreachable at its entry speed"), Leg.TakeOffShortOfEntryPiece, 0);
		FString Gait;
		const FString Clip = ApproachClipTestChosenClip(List, Leg, TEXT("walk"), Gait);
		TestEqual(TEXT("short: re-selected for gait stand"), Gait, FString(TEXT("stand")));
		TestEqual(TEXT("short: the stand mantle clip"), Clip, FString(TEXT("/Mount/Mantle/Mantle_stand.Mantle_stand")));
	}
	// LONG: 800 cm is plenty.
	{
		const TheatreGenAnimSolver::FSolveResult R = ApproachClipTestSolve(800.0, 197.0);
		TestTrue(TEXT("long: solve ok"), R.bOk);
		const TheatreGenAnimSolver::FLegResult& Leg = R.Legs[1];
		TestEqual(TEXT("long: nothing flagged"), Leg.TakeOffShortOfEntryPiece, static_cast<int32>(INDEX_NONE));
		FString Gait;
		const FString Clip = ApproachClipTestChosenClip(List, Leg, TEXT("walk"), Gait);
		TestEqual(TEXT("long: gait unchanged"), Gait, FString(TEXT("walk")));
		TestEqual(TEXT("long: the walk mantle clip"), Clip, FString(TEXT("/Mount/Mantle/Mantle_walk.Mantle_walk")));
	}
	// The boundary: exactly the distance the accel needs (+ the solver's 0.5 cm slack) is reachable.
	{
		const double NeedCm = 197.0 * 197.0 / (2.0 * 500.0);
		TestEqual(TEXT("boundary: just reachable"), ApproachClipTestSolve(NeedCm + 0.25, 197.0).Legs[1].TakeOffShortOfEntryPiece, static_cast<int32>(INDEX_NONE));
		TestEqual(TEXT("boundary: just short"), ApproachClipTestSolve(NeedCm - 1.0, 197.0).Legs[1].TakeOffShortOfEntryPiece, 0);
	}
	// A clip entered from a standstill is never "too short" (nothing to accelerate to) - the stand clip's own leg.
	TestEqual(TEXT("entry 0: never flagged"), ApproachClipTestSolve(20.0, 0.0).Legs[1].TakeOffShortOfEntryPiece, static_cast<int32>(INDEX_NONE));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreTraversalApproachClipGuardsTest,
	"Theatre.Route.Traversal.ApproachClip.Guards",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreTraversalApproachClipGuardsTest::RunTest(const FString& Parameters)
{
	using TheatreRouteTraversal::WantsStandingClip;
	TheatreGenAnimSolver::FLegResult Flagged;
	Flagged.TakeOffShortOfEntryPiece = 2;
	Flagged.TakeOffSpeedCmS = 197.0;          // route-baker/9: the tolerance reads these two -
	Flagged.ReachableTakeOffSpeedCmS = 100.0; // 51 % of the entry: far outside it, so the swap stands
	TestTrue(TEXT("flagged piece, walk, no variant -> stand"), WantsStandingClip(Flagged, 2, TEXT("walk"), FString()));
	TestFalse(TEXT("another piece's flag is not this item's"), WantsStandingClip(Flagged, 1, TEXT("walk"), FString()));
	TestFalse(TEXT("an unused item (no piece) never"), WantsStandingClip(Flagged, INDEX_NONE, TEXT("walk"), FString()));
	TestFalse(TEXT("already stand: no loop"), WantsStandingClip(Flagged, 2, TEXT("Stand"), FString()));
	TestFalse(TEXT("the event names its clip: the director's choice wins"), WantsStandingClip(Flagged, 2, TEXT("walk"), TEXT("Mantle_walk")));
	TestFalse(TEXT("nothing flagged"), WantsStandingClip(TheatreGenAnimSolver::FLegResult(), 0, TEXT("walk"), FString()));

	// Route-baker/9 (relayed lead ruling 2026-10-14, "tolerate ~15%"): a running clip reachable to >= 85 % of its entry is kept. The
	// evidence: the sc_02 sh002 run mantle played at 448 of 500 cm/s (10.4 % under) and landed 2.01 cm from plan.
	{
		TheatreGenAnimSolver::FLegResult Run;
		Run.TakeOffShortOfEntryPiece = 0;
		Run.TakeOffSpeedCmS = 500.0;
		Run.ReachableTakeOffSpeedCmS = 448.0;
		TestFalse(TEXT("448 / 500 (89.6 %): the run clip is kept"), WantsStandingClip(Run, 0, TEXT("run"), FString()));
		Run.ReachableTakeOffSpeedCmS = 426.0;
		TestFalse(TEXT("426 / 500 (85.2 %): kept"), WantsStandingClip(Run, 0, TEXT("run"), FString()));
		Run.ReachableTakeOffSpeedCmS = 424.0;
		TestTrue(TEXT("424 / 500 (84.8 %): swapped for the stand clip"), WantsStandingClip(Run, 0, TEXT("run"), FString()));
	}

	// No stand clip for the class: the stand selection falls back to "any" - SolveRouteTake reads that (Entry.Gait != stand) as "no stand
	// clip listed" and keeps the clip it had, with a warning.
	TheatreBeatClips::FTraversalClipList List;
	FString Error;
	if (TestTrue(TEXT("test list parses"), TheatreBeatClips::ParseTraversalClips(GApproachClipTestList, TEXT("t.json"), List, Error)))
	{
		TheatreBeatClips::FTraversalClipEntry Entry;
		FString How, WhyNot;
		TArray<FString> Warnings;
		TestTrue(TEXT("climb for stand: selects something"), TheatreBeatClips::SelectTraversalClip(List, TheatreRouteCrossing::ETraversalClass::Climb,
			TheatreRouteTraversal::GStandGait, 200.0, FString(), Entry, How, WhyNot, Warnings));
		TestEqual(TEXT("climb for stand: the 'any' clip, not a stand clip"), Entry.Gait, FString(TEXT("any")));
	}

	// The shipped list carries a stand mantle (the content the rule relies on for the sc_02 case).
	TheatreBeatClips::FTraversalClipList Shipped;
	if (TestTrue(FString::Printf(TEXT("shipped beat_clips.json loads (%s)"), *Error), TheatreBeatClips::LoadTraversalClips(Shipped, Error)))
	{
		TheatreBeatClips::FTraversalClipEntry Entry;
		FString How, WhyNot;
		TArray<FString> Warnings;
		TestTrue(TEXT("shipped: a mantle clip for stand"), TheatreBeatClips::SelectTraversalClip(Shipped, TheatreRouteCrossing::ETraversalClass::Mantle,
			TheatreRouteTraversal::GStandGait, 100.0, FString(), Entry, How, WhyNot, Warnings));
		TestEqual(TEXT("shipped: it is the stand clip"), Entry.Gait, FString(TEXT("stand")));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
