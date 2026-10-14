// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#include "Blocking/TheatreGenAnimSolveWorld.h"
#include "Blocking/TheatreGenAnimSolver.h"
#include "Blocking/TheatreRouteCrossing.h"
#include "Blocking/TheatreRouteTraversal.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Doc 89a slice X4: the planner's stitch of a traversal leg (TheatreGenAnimSolveWorld::StitchRouteWithTraversals) fed by the crossing
 *  (TheatreRouteCrossing) and timed by the solver's pieces (TheatreGenAnimSolver). PURE: a synthetic box, a flat ground function and an
 *  injected path finder standing in for the navmesh - it refuses any query that starts or ends over the box's footprint (the navmesh
 *  has a hole there), and records every query, so "the obstacle mark is never a query endpoint (never snapped)" is checked directly.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Traversal; Quit"
 */

namespace
{
	// No using-directive: anonymous namespaces merge across a unity blob. Every helper carries the TraversalPlanTest prefix.
	namespace TraversalPlanTestRC = TheatreRouteCrossing;
	namespace TraversalPlanTestSW = TheatreGenAnimSolveWorld;
	namespace TraversalPlanTestGS = TheatreGenAnimSolver;

	/** Flat ground at Z 0; the box's top is ground inside its footprint. */
	TraversalPlanTestRC::FGroundQuery TraversalPlanTestGround(const TraversalPlanTestRC::FObstacleBox& Box)
	{
		return [Box](const FVector& P) -> TOptional<double>
		{
			const FVector L = Box.BoxToWorld.InverseTransformPositionNoScale(P);
			if (FMath::Abs(L.X) <= Box.HalfExtentCm.X && FMath::Abs(L.Y) <= Box.HalfExtentCm.Y)
			{
				return Box.BoxToWorld.GetLocation().Z + Box.HalfExtentCm.Z;
			}
			return 0.0;
		};
	}

	struct FTraversalPlanTestFinder
	{
		TraversalPlanTestRC::FObstacleBox Box;
		/** Z the fake navmesh "snaps" every query's END to (added to the requested Z), so the stitch's exact-point rule is visible. */
		double EndSnapZ = 2.0;
		/** Z the fake navmesh snaps a query's START to when it starts over the footprint (the top was eroded / pruned): absolute. */
		TOptional<double> TopStartSnapsToZ;
		TArray<TPair<FVector, FVector>> Calls;
		/** Refuse queries whose end equals this point (attribution tests). */
		TOptional<FVector> RefuseEnd;
		TOptional<FVector> RefuseStart;

		bool OverFootprint(const FVector& P) const
		{
			const FVector L = Box.BoxToWorld.InverseTransformPositionNoScale(P);
			return FMath::Abs(L.X) <= Box.HalfExtentCm.X && FMath::Abs(L.Y) <= Box.HalfExtentCm.Y;
		}

		bool Find(const FVector& From, const FVector& To, TArray<FVector>& OutPoints, FString& OutError)
		{
			Calls.Emplace(From, To);
			if ((RefuseEnd.IsSet() && To.Equals(*RefuseEnd, 0.0)) || (RefuseStart.IsSet() && From.Equals(*RefuseStart, 0.0)))
			{
				OutError = TEXT("test: refused");
				return false;
			}
			FVector Start = From;
			if (OverFootprint(From))
			{
				if (!TopStartSnapsToZ.IsSet())
				{
					OutError = TEXT("test: the query starts over the obstacle (a navmesh hole)");
					return false;
				}
				Start.Z = *TopStartSnapsToZ;
			}
			if (OverFootprint(To))
			{
				OutError = TEXT("test: the query ends over the obstacle (a navmesh hole)");
				return false;
			}
			OutPoints = { Start, To + FVector(0, 0, EndSnapZ) };
			return true;
		}
	};

	TraversalPlanTestGS::FSolveParams TraversalPlanTestParams()
	{
		TraversalPlanTestGS::FSolveParams Params;
		Params.Gaits.Rows[0] = { TEXT("walk"), 200.0, 500.0, 100.0 };
		Params.Gaits.Rows[1] = { TEXT("run"), 500.0, 700.0, 300.0 };
		Params.Gaits.Rows[2] = { TEXT("sprint"), 700.0, 450.0, 500.0 };
		Params.Gaits.RunFromCmS = 350.0;
		Params.Gaits.SprintFromCmS = 600.0;
		Params.TurnRateDegS = 120.0;
		Params.CornerSettings = TheatreNavCornerRounding::FSettings();
		Params.CornerSettings.MinRadiusCm = 50.0f;
		Params.CornerSettings.LatAccelCmS2 = 600.0f;
		return Params;
	}

	/** The vault case: a 30 cm deep, 200 cm wide, 100 cm tall box, near face at X 585; P at the origin, O on the top, N past it. */
	struct FTraversalPlanTestVault
	{
		TraversalPlanTestRC::FCrossingInput In;
		TraversalPlanTestRC::FTraversalClipGeometry Clip;
		TraversalPlanTestRC::FCrossingResult Crossing;
		TraversalPlanTestSW::FTraversalLeg Leg;
		TArray<FVector> Marks;

		FTraversalPlanTestVault()
		{
			In.Prev = FVector(0, 0, 0);
			In.Mark = FVector(600, 0, 100);
			In.Next = FVector(1200, 0, 0);
			In.Kind = TraversalPlanTestRC::EEventKind::Vault;
			In.Obstacle.BoxToWorld = FTransform(FVector(600, 0, 50));
			In.Obstacle.HalfExtentCm = FVector(15, 100, 50);
			In.GroundZAt = TraversalPlanTestGround(In.Obstacle);
			In.AgentRadiusCm = 34.0;
			In.ObstacleName = TEXT("dirtester_test");
			Clip.TakeOffToLedgeCm = 150.0;
			Clip.LandingFromLedgeCm = 180.0;
			Clip.SecondsToLedge = 0.6;
			Clip.SecondsToHandBack = 1.5;
			Clip.MinHeightCm = 70.0;
			Clip.MaxHeightCm = 110.0;
			Clip.MaxClearDepthCm = 60.0;
			Clip.ClipPath = TEXT("/Test/Vault.Vault");
			Crossing = TraversalPlanTestRC::PlaceTakeOffAndLanding(In, TraversalPlanTestRC::ResolveCrossingGeometry(In), Clip);
			Leg.ToMarkIndex = 1;
			Leg.bStraddlesMark = true;
			Leg.TakeOffUE = Crossing.TakeOff;
			Leg.LandingUE = Crossing.Landing;
			Leg.SecondsToLedge = Clip.SecondsToLedge;
			Leg.SecondsToHandBack = Clip.SecondsToHandBack;
			Leg.EntrySpeedCmS = 150.0;
			Leg.ExitSpeedCmS = 150.0;
			Leg.ClipGaitIndex = 0;
			Leg.Label = TEXT("vault over dirtester_test");
			Marks = { In.Prev, In.Mark, *In.Next };
		}
	};
}

#define ROUTE_TRAVERSAL_PLAN_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Theatre.Route.Traversal." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

ROUTE_TRAVERSAL_PLAN_TEST(FRouteTraversalStitchVaultTest, "Stitch.StraightLegOverBox")
bool FRouteTraversalStitchVaultTest::RunTest(const FString&)
{
	const FTraversalPlanTestVault V;
	if (!TestTrue(FString::Printf(TEXT("crossing valid (%s)"), *TraversalPlanTestRC::Describe(V.Crossing)), V.Crossing.bValid))
	{
		return false;
	}
	TestTrue(TEXT("take-off 150 cm before the near face (585)"), V.Crossing.TakeOff.Equals(FVector(435, 0, 0), 1e-6));
	TestTrue(TEXT("landing 180 cm past the near face"), V.Crossing.Landing.Equals(FVector(765, 0, 0), 1e-6));

	FTraversalPlanTestFinder Finder;
	Finder.Box = V.In.Obstacle;
	const TArray<TraversalPlanTestSW::FTraversalLeg> Legs = { V.Leg };
	const TraversalPlanTestSW::FTraversalStitch S = TraversalPlanTestSW::StitchRouteWithTraversals(V.Marks, Legs,
		[&Finder](const FVector& A, const FVector& B, TArray<FVector>& Out, FString& Err) { return Finder.Find(A, B, Out, Err); });
	if (!TestTrue(FString::Printf(TEXT("stitched (%s)"), *S.Message), S.bOk))
	{
		return false;
	}
	// P (snapped by the first query: unchanged here), T exact, O exact, L exact, N snapped.
	if (!TestEqual(TEXT("points: P, take-off, O, landing, N"), S.Points.Num(), 5))
	{
		return false;
	}
	TestTrue(TEXT("[0] START"), S.Points[0].Equals(V.Marks[0], 0.0));
	TestTrue(TEXT("[1] the EXACT take-off (the query's +2 cm snap replaced)"), S.Points[1].Equals(V.Crossing.TakeOff, 0.0));
	TestTrue(TEXT("[2] the obstacle mark, AUTHORED (never snapped)"), S.Points[2].Equals(V.Marks[1], 0.0));
	TestTrue(TEXT("[3] the EXACT landing"), S.Points[3].Equals(V.Crossing.Landing, 0.0));
	TestTrue(TEXT("[4] GOAL as the query snapped it"), S.Points[4].Equals(V.Marks[2] + FVector(0, 0, 2), 0.0));
	TestTrue(TEXT("mark waypoints 0, 2, 4"), S.MarkWaypointIndex == TArray<int32>({ 0, 2, 4 }));
	if (TestEqual(TEXT("one piece"), S.Pieces.Num(), 1))
	{
		TestEqual(TEXT("take-off index"), S.Pieces[0].TakeOffWaypointIndex, 1);
		TestEqual(TEXT("landing index"), S.Pieces[0].LandingWaypointIndex, 3);
		TestTrue(TEXT("straddles the obstacle mark"), S.Pieces[0].bStraddlesMark);
		TestEqual(TEXT("piece on the leg into O"), S.Pieces[0].ToMarkIndex, 1);
		TestEqual(TEXT("take-off snap reported"), S.TakeOffSnapCm[0], 2.0, 1e-9);
	}
	// Exactly two navmesh queries: P -> take-off and landing -> N. None touches O, none crosses the box.
	if (TestEqual(TEXT("two queries"), Finder.Calls.Num(), 2))
	{
		TestTrue(TEXT("query 1 = P -> take-off"), Finder.Calls[0].Key.Equals(V.Marks[0], 0.0) && Finder.Calls[0].Value.Equals(V.Crossing.TakeOff, 0.0));
		TestTrue(TEXT("query 2 = landing -> N"), Finder.Calls[1].Key.Equals(V.Crossing.Landing, 0.0) && Finder.Calls[1].Value.Equals(V.Marks[2], 0.0));
	}
	for (const TPair<FVector, FVector>& Call : Finder.Calls)
	{
		TestFalse(TEXT("O is never a query endpoint"), Call.Key.Equals(V.Marks[1], 0.0) || Call.Value.Equals(V.Marks[1], 0.0));
	}

	// The solver times it: O = take-off + time to the ledge; the hand-back = take-off + the whole clip.
	TArray<TraversalPlanTestGS::FMarkInput> MarkInputs;
	for (const FVector& M : V.Marks)
	{
		TraversalPlanTestGS::FMarkInput In;
		In.LocationUE = M;
		MarkInputs.Add(In);
	}
	TraversalPlanTestGS::FSolveParams Params = TraversalPlanTestParams();
	Params.TraversalPieces = S.Pieces;
	const TraversalPlanTestGS::FSolveResult R = TraversalPlanTestGS::Solve(MarkInputs, S.Points, S.MarkWaypointIndex, TConstArrayView<float>(), Params);
	if (!TestTrue(FString::Printf(TEXT("solved (%s)"), R.Warnings.Num() ? *R.Warnings[0] : TEXT("")), R.bOk) || !TestEqual(TEXT("one piece result"), R.TraversalPieces.Num(), 1))
	{
		return false;
	}
	const TraversalPlanTestGS::FTraversalPieceResult& P = R.TraversalPieces[0];
	TestEqual(TEXT("O's arrival = take-off + SecondsToLedge"), R.Marks[1].ArrivalTimeSec, P.TakeOffTimeSec + 0.6, 1e-6);
	TestEqual(TEXT("O passes (arrive = leave)"), R.Marks[1].DepartureTimeSec, R.Marks[1].ArrivalTimeSec, 1e-9);
	TestEqual(TEXT("crossing time = O's arrival"), P.CrossingTimeSec, R.Marks[1].ArrivalTimeSec, 1e-9);
	TestEqual(TEXT("hand-back = take-off + SecondsToHandBack"), P.LandingTimeSec, P.TakeOffTimeSec + 1.5, 1e-6);
	TestTrue(TEXT("the driven polyline keeps the take-off exactly"), R.DrivenPoints.IsValidIndex(P.TakeOffDrivenIndex) && R.DrivenPoints[P.TakeOffDrivenIndex].Equals(V.Crossing.TakeOff, 0.0));
	TestTrue(TEXT("... and the landing"), R.DrivenPoints.IsValidIndex(P.LandingDrivenIndex) && R.DrivenPoints[P.LandingDrivenIndex].Equals(V.Crossing.Landing, 0.0));
	// "Over the box": between the take-off and the landing the driven polyline passes the obstacle mark on the top.
	bool bOverTheBox = false;
	for (int32 I = P.TakeOffDrivenIndex; I <= P.LandingDrivenIndex && R.DrivenPoints.IsValidIndex(I); ++I)
	{
		bOverTheBox |= R.DrivenPoints[I].Equals(V.Marks[1], 0.0);
	}
	TestTrue(TEXT("the driven polyline goes over the box through the authored obstacle mark"), bOverTheBox);
	return true;
}

ROUTE_TRAVERSAL_PLAN_TEST(FRouteTraversalStitchMantleTest, "Stitch.MantleEndsOnTop")
bool FRouteTraversalStitchMantleTest::RunTest(const FString&)
{
	// A 100 cm tall, 200 cm deep box, near face at X 550; the mantle mark on its top.
	TraversalPlanTestRC::FCrossingInput In;
	In.Prev = FVector(0, 0, 0);
	In.Mark = FVector(680, 0, 100);
	In.Kind = TraversalPlanTestRC::EEventKind::Mantle;
	In.Obstacle.BoxToWorld = FTransform(FVector(650, 0, 50));
	In.Obstacle.HalfExtentCm = FVector(100, 100, 50);
	In.GroundZAt = TraversalPlanTestGround(In.Obstacle);
	In.AgentRadiusCm = 34.0;
	TraversalPlanTestRC::FTraversalClipGeometry Clip;
	Clip.TakeOffToLedgeCm = 120.0;
	Clip.LandingFromLedgeCm = 60.0;
	Clip.SecondsToLedge = 0.5;
	Clip.SecondsToHandBack = 1.8;
	Clip.MinHeightCm = 0.0;
	Clip.MaxHeightCm = 150.0;
	const TraversalPlanTestRC::FCrossingResult C = TraversalPlanTestRC::PlaceTakeOffAndLanding(In, TraversalPlanTestRC::ResolveCrossingGeometry(In), Clip);
	if (!TestTrue(FString::Printf(TEXT("crossing valid (%s)"), *TraversalPlanTestRC::Describe(C)), C.bValid))
	{
		return false;
	}
	// Lead ruling 2026-10-13: the landing (60 cm in) is SHORT of the mark (130 cm in) - the walk forward on the top is kept.
	TestFalse(TEXT("landing short of the mark: not the arrival"), C.Arrival.bLandingIsArrival);
	TestEqual(TEXT("... 70 cm short along the crossing"), C.Arrival.LandingPastMarkCm, -70.0, 1e-9);
	TraversalPlanTestSW::FTraversalLeg Leg;
	Leg.ToMarkIndex = 1;
	Leg.bStraddlesMark = false;
	Leg.bLandingIsArrival = C.Arrival.bLandingIsArrival; // as TheatreRouteTraversal's planner copies it
	Leg.TakeOffUE = C.TakeOff;
	Leg.LandingUE = C.Landing;
	Leg.SecondsToLedge = 0.5;
	Leg.SecondsToHandBack = 1.8;
	Leg.EntrySpeedCmS = 150.0;
	Leg.ExitSpeedCmS = 0.0;
	Leg.Label = TEXT("mantle over test box");
	const TArray<FVector> Marks = { In.Prev, In.Mark };
	FTraversalPlanTestFinder Finder;
	Finder.Box = In.Obstacle;
	const TArray<TraversalPlanTestSW::FTraversalLeg> Legs = { Leg };
	const TraversalPlanTestSW::FTraversalStitch S = TraversalPlanTestSW::StitchRouteWithTraversals(Marks, Legs,
		[&Finder](const FVector& A, const FVector& B, TArray<FVector>& Out, FString& Err) { return Finder.Find(A, B, Out, Err); });
	if (!TestTrue(FString::Printf(TEXT("stitched (%s)"), *S.Message), S.bOk) || !TestEqual(TEXT("P, take-off, landing, O"), S.Points.Num(), 4))
	{
		return false;
	}
	TestTrue(TEXT("landing on the top"), S.Points[2].Equals(C.Landing, 0.0) && FMath::IsNearlyEqual(C.Landing.Z, 100.0));
	TestTrue(TEXT("the mark itself, authored, after a straight walk on the top"), S.Points[3].Equals(In.Mark, 0.0));
	TestTrue(TEXT("... and that walk goes FORWARD along the crossing (+X)"), S.Points[3].X > S.Points[2].X);
	TestEqual(TEXT("one query only (P -> take-off): the walk on the top is not a navmesh query"), Finder.Calls.Num(), 1);
	TestTrue(TEXT("mark waypoints 0, 3"), S.MarkWaypointIndex == TArray<int32>({ 0, 3 }));
	TestTrue(TEXT("one-leg piece: T 1, L 2"), S.Pieces.Num() == 1 && S.Pieces[0].TakeOffWaypointIndex == 1 && S.Pieces[0].LandingWaypointIndex == 2 && !S.Pieces[0].bStraddlesMark);

	TArray<TraversalPlanTestGS::FMarkInput> MarkInputs;
	for (const FVector& M : Marks)
	{
		TraversalPlanTestGS::FMarkInput MI;
		MI.LocationUE = M;
		MarkInputs.Add(MI);
	}
	TraversalPlanTestGS::FSolveParams Params = TraversalPlanTestParams();
	Params.TraversalPieces = S.Pieces;
	const TraversalPlanTestGS::FSolveResult R = TraversalPlanTestGS::Solve(MarkInputs, S.Points, S.MarkWaypointIndex, TConstArrayView<float>(), Params);
	if (TestTrue(FString::Printf(TEXT("solved (%s)"), R.Warnings.Num() ? *R.Warnings[0] : TEXT("")), R.bOk) && TestEqual(TEXT("one piece result"), R.TraversalPieces.Num(), 1))
	{
		TestTrue(TEXT("O arrives after the hand-back (the walk on the top)"), R.Marks[1].ArrivalTimeSec > R.TraversalPieces[0].LandingTimeSec);
	}

	// Leaving the top: the next query starts on the ground below (the navmesh snapped O down) -> refused, never walked.
	const TArray<FVector> Three = { In.Prev, In.Mark, FVector(1200, 0, 0) };
	FTraversalPlanTestFinder Down;
	Down.Box = In.Obstacle;
	Down.TopStartSnapsToZ = 0.0;
	const TraversalPlanTestSW::FTraversalStitch NoWayDown = TraversalPlanTestSW::StitchRouteWithTraversals(Three, Legs,
		[&Down](const FVector& A, const FVector& B, TArray<FVector>& Out, FString& Err) { return Down.Find(A, B, Out, Err); });
	TestFalse(TEXT("a leg leaving a mantle top from the ground is refused"), NoWayDown.bOk);
	TestTrue(FString::Printf(TEXT("... saying so (%s)"), *NoWayDown.Message), NoWayDown.Message.Contains(TEXT("no climb-down")));
	TestEqual(TEXT("... not blamed on the traversal itself"), NoWayDown.FailedTraversal, static_cast<int32>(INDEX_NONE));
	return true;
}

ROUTE_TRAVERSAL_PLAN_TEST(FRouteTraversalLandingIsArrivalTest, "Stitch.MantleLandingPastMarkIsArrival")
bool FRouteTraversalLandingIsArrivalTest::RunTest(const FString&)
{
	// Lead ruling 2026-10-13 ("yes, treat landing as arrival"), the sc_02 shape: the walk mantle lands ~64 cm onto the top while the mark
	// sits ~49 cm in. The same 100 cm tall, 200 cm deep box as Stitch.MantleEndsOnTop (near face X 550); the mark 49 cm in.
	TraversalPlanTestRC::FCrossingInput In;
	In.Prev = FVector(0, 0, 0);
	In.Mark = FVector(599, 0, 100);
	In.Kind = TraversalPlanTestRC::EEventKind::Mantle;
	In.Obstacle.BoxToWorld = FTransform(FVector(650, 0, 50));
	In.Obstacle.HalfExtentCm = FVector(100, 100, 50);
	In.GroundZAt = TraversalPlanTestGround(In.Obstacle);
	In.AgentRadiusCm = 34.0;
	TraversalPlanTestRC::FTraversalClipGeometry Clip;
	Clip.TakeOffToLedgeCm = 120.0;
	Clip.LandingFromLedgeCm = 64.0;
	Clip.SecondsToLedge = 0.5;
	Clip.SecondsToHandBack = 1.8;
	Clip.MinHeightCm = 0.0;
	Clip.MaxHeightCm = 150.0;
	const TraversalPlanTestRC::FCrossingResult C = TraversalPlanTestRC::PlaceTakeOffAndLanding(In, TraversalPlanTestRC::ResolveCrossingGeometry(In), Clip);
	if (!TestTrue(FString::Printf(TEXT("crossing valid (%s)"), *TraversalPlanTestRC::Describe(C)), C.bValid))
	{
		return false;
	}
	TestTrue(TEXT("landing 64 cm in, mark 49 cm in: the landing is the arrival"), C.Arrival.bLandingIsArrival);
	TestEqual(TEXT("... 15 cm past the mark"), C.Arrival.LandingPastMarkCm, 15.0, 1e-9);
	TestTrue(TEXT("... the card says so"), C.Warnings.ContainsByPredicate([](const FString& W) { return W.StartsWith(TEXT("arrives at the landing, 15 cm past the mark")); }));

	TraversalPlanTestSW::FTraversalLeg Leg;
	Leg.ToMarkIndex = 1;
	Leg.bStraddlesMark = false;
	Leg.bLandingIsArrival = C.Arrival.bLandingIsArrival; // as TheatreRouteTraversal's planner copies it
	Leg.TakeOffUE = C.TakeOff;
	Leg.LandingUE = C.Landing;
	Leg.SecondsToLedge = 0.5;
	Leg.SecondsToHandBack = 1.8;
	Leg.EntrySpeedCmS = 150.0;
	Leg.ExitSpeedCmS = 190.0; // the walk mantle's: a walk back from this was the snap
	Leg.Label = TEXT("mantle over test box");
	const TArray<TraversalPlanTestSW::FTraversalLeg> Legs = { Leg };

	// The stitch: NO walk on the top - the mark's waypoint IS the landing; no point is ever put at the authored mark.
	const TArray<FVector> Marks = { In.Prev, In.Mark };
	FTraversalPlanTestFinder Finder;
	Finder.Box = In.Obstacle;
	const TraversalPlanTestSW::FTraversalStitch S = TraversalPlanTestSW::StitchRouteWithTraversals(Marks, Legs,
		[&Finder](const FVector& A, const FVector& B, TArray<FVector>& Out, FString& Err) { return Finder.Find(A, B, Out, Err); });
	if (!TestTrue(FString::Printf(TEXT("stitched (%s)"), *S.Message), S.bOk) || !TestEqual(TEXT("P, take-off, landing - nothing after the landing"), S.Points.Num(), 3))
	{
		return false;
	}
	TestTrue(TEXT("[2] the EXACT landing"), S.Points[2].Equals(C.Landing, 0.0));
	TestTrue(TEXT("the mark's waypoint IS the landing (0, 2)"), S.MarkWaypointIndex == TArray<int32>({ 0, 2 }));
	TestTrue(TEXT("one-leg piece: T 1, L 2 == the mark's waypoint"), S.Pieces.Num() == 1 && S.Pieces[0].TakeOffWaypointIndex == 1 && S.Pieces[0].LandingWaypointIndex == 2);
	for (const FVector& P : S.Points)
	{
		TestFalse(TEXT("no waypoint at the authored mark (no walk back to it)"), P.Equals(In.Mark, 1.0));
	}
	TestEqual(TEXT("one query only (P -> take-off)"), Finder.Calls.Num(), 1);

	// The solver: the mark arrives AT the hand-back, with no walk after the clip and no "too short to stop" (there is no walk to stop).
	TArray<TraversalPlanTestGS::FMarkInput> MarkInputs;
	for (const FVector& M : Marks)
	{
		TraversalPlanTestGS::FMarkInput MI;
		MI.LocationUE = M;
		MarkInputs.Add(MI);
	}
	TraversalPlanTestGS::FSolveParams Params = TraversalPlanTestParams();
	Params.TraversalPieces = S.Pieces;
	const TraversalPlanTestGS::FSolveResult R = TraversalPlanTestGS::Solve(MarkInputs, S.Points, S.MarkWaypointIndex, TConstArrayView<float>(), Params);
	if (TestTrue(FString::Printf(TEXT("solved (%s)"), R.Warnings.Num() ? *R.Warnings[0] : TEXT("")), R.bOk) && TestEqual(TEXT("one piece result"), R.TraversalPieces.Num(), 1))
	{
		TestEqual(TEXT("the GOAL arrives at the hand-back (= the landing time)"), R.Marks[1].ArrivalTimeSec, R.TraversalPieces[0].LandingTimeSec, 1e-9);
		TestEqual(TEXT("... no walk after the clip"), R.Legs[1].ExitSec, 0.0, 1e-12);
		TestFalse(TEXT("... no 'too short to stop' warning"), R.Warnings.ContainsByPredicate([](const FString& W) { return W.Contains(TEXT("too short to stop")); }));
		TestEqual(TEXT("the landing is the GOAL's driven point"), R.TraversalPieces[0].LandingDrivenIndex, R.DrivenPoints.Num() - 1);
		TestTrue(TEXT("... and the driven path ends ON the landing, not at the authored mark"), R.DrivenPoints.Last().Equals(C.Landing, 0.0));
	}

	// A leg OUT of a mark arrived at its landing starts at the landing, never at the authored mark (a second mark on the top).
	const TArray<FVector> Three = { In.Prev, In.Mark, FVector(700, 0, 100) };
	TArray<TPair<FVector, FVector>> Calls;
	const TraversalPlanTestSW::FTraversalStitch S3 = TraversalPlanTestSW::StitchRouteWithTraversals(Three, Legs,
		[&Calls](const FVector& A, const FVector& B, TArray<FVector>& Out, FString&)
		{
			Calls.Emplace(A, B);
			Out = { A, B };
			return true;
		});
	TestTrue(FString::Printf(TEXT("stitched with a mark after it on the top (%s)"), *S3.Message), S3.bOk);
	TestTrue(TEXT("mark waypoints 0, 2 (the landing), 3"), S3.MarkWaypointIndex == TArray<int32>({ 0, 2, 3 }));
	for (int32 I = 1; I < Calls.Num(); ++I)
	{
		TestTrue(FString::Printf(TEXT("query %d (after the clip) starts at the landing"), I), Calls[I].Key.Equals(C.Landing, 0.0));
	}
	for (const FVector& P : S3.Points)
	{
		TestFalse(TEXT("no waypoint at the authored mark"), P.Equals(In.Mark, 1.0));
	}
	return true;
}

ROUTE_TRAVERSAL_PLAN_TEST(FRouteTraversalStitchAttributionTest, "Stitch.FailureAttribution")
bool FRouteTraversalStitchAttributionTest::RunTest(const FString&)
{
	const FTraversalPlanTestVault V;
	const TArray<TraversalPlanTestSW::FTraversalLeg> Legs = { V.Leg };
	{
		FTraversalPlanTestFinder Finder;
		Finder.Box = V.In.Obstacle;
		Finder.RefuseEnd = V.Crossing.TakeOff;
		const TraversalPlanTestSW::FTraversalStitch S = TraversalPlanTestSW::StitchRouteWithTraversals(V.Marks, Legs,
			[&Finder](const FVector& A, const FVector& B, TArray<FVector>& Out, FString& Err) { return Finder.Find(A, B, Out, Err); });
		TestFalse(TEXT("take-off unreachable: fails"), S.bOk);
		TestEqual(TEXT("... blamed on traversal 0"), S.FailedTraversal, 0);
		TestFalse(TEXT("... at the take-off"), S.bFailedFromLanding);
	}
	{
		FTraversalPlanTestFinder Finder;
		Finder.Box = V.In.Obstacle;
		Finder.RefuseStart = V.Crossing.Landing;
		const TraversalPlanTestSW::FTraversalStitch S = TraversalPlanTestSW::StitchRouteWithTraversals(V.Marks, Legs,
			[&Finder](const FVector& A, const FVector& B, TArray<FVector>& Out, FString& Err) { return Finder.Find(A, B, Out, Err); });
		TestFalse(TEXT("no path on from the landing: fails"), S.bOk);
		TestEqual(TEXT("... blamed on traversal 0"), S.FailedTraversal, 0);
		TestTrue(TEXT("... from the landing"), S.bFailedFromLanding);
	}
	{
		// Malformed: a straddle into the last mark has no leg out.
		TraversalPlanTestSW::FTraversalLeg Bad = V.Leg;
		Bad.ToMarkIndex = 2;
		FTraversalPlanTestFinder Finder;
		Finder.Box = V.In.Obstacle;
		const TArray<TraversalPlanTestSW::FTraversalLeg> BadLegs = { Bad };
		const TraversalPlanTestSW::FTraversalStitch S = TraversalPlanTestSW::StitchRouteWithTraversals(V.Marks, BadLegs,
			[&Finder](const FVector& A, const FVector& B, TArray<FVector>& Out, FString& Err) { return Finder.Find(A, B, Out, Err); });
		TestFalse(TEXT("straddling the GOAL is refused"), S.bOk);
	}
	return true;
}

ROUTE_TRAVERSAL_PLAN_TEST(FRouteTraversalNoTraversalTest, "Stitch.NoTraversalIsThePlainStitch")
bool FRouteTraversalNoTraversalTest::RunTest(const FString&)
{
	// With no traversal every leg is one query mark -> mark, the first leg keeps its leading point and later legs drop theirs - the
	// plain stitch's rule (SolveOnBuiltNavmesh still calls the plain stitch itself when it is handed no traversal).
	const TArray<FVector> Marks = { FVector(0, 0, 0), FVector(500, 0, 0), FVector(500, 400, 0) };
	TArray<TPair<FVector, FVector>> Calls;
	const TraversalPlanTestSW::FTraversalStitch S = TraversalPlanTestSW::StitchRouteWithTraversals(Marks, TArray<TraversalPlanTestSW::FTraversalLeg>(),
		[&Calls](const FVector& A, const FVector& B, TArray<FVector>& Out, FString&)
		{
			Calls.Emplace(A, B);
			Out = { A, (A + B) * 0.5, B };
			return true;
		});
	TestTrue(TEXT("stitched"), S.bOk);
	TestEqual(TEXT("two queries, mark -> mark"), Calls.Num(), 2);
	TestEqual(TEXT("5 points (shared mark not doubled)"), S.Points.Num(), 5);
	TestTrue(TEXT("mark waypoints 0, 2, 4"), S.MarkWaypointIndex == TArray<int32>({ 0, 2, 4 }));
	TestEqual(TEXT("no pieces"), S.Pieces.Num(), 0);
	return true;
}

ROUTE_TRAVERSAL_PLAN_TEST(FRouteTraversalAnchorsTest, "Plan.ExtraAnchors")
bool FRouteTraversalAnchorsTest::RunTest(const FString&)
{
	TArray<TheatreRouteTraversal::FMarkFacts> Marks;
	for (const FVector& L : { FVector(0, 0, 0), FVector(600, 0, 100), FVector(1200, 0, 0) })
	{
		TheatreRouteTraversal::FMarkFacts F;
		F.Location = L;
		Marks.Add(F);
	}
	TheatreRouteTraversal::FTakeTraversalPlan Plan;
	TestEqual(TEXT("no event: no extra anchors (the two-anchor build, unchanged)"), TheatreRouteTraversal::ExtraAnchors(Plan, Marks).Num(), 0);

	const FTraversalPlanTestVault V;
	Plan.bTakeHasEvents = true;
	TheatreRouteTraversal::FTakeTraversal& Item = Plan.Items.AddDefaulted_GetRef();
	Item.Event.MarkIndex = 1;
	Item.bUsed = true;
	Item.bStraddlesMark = true;
	Item.Leg = V.Leg;
	const TArray<FVector> Anchors = TheatreRouteTraversal::ExtraAnchors(Plan, Marks);
	TestEqual(TEXT("START, GOAL, take-off, landing - not the straddled obstacle mark"), Anchors.Num(), 4);
	TestFalse(TEXT("the vault mark (never walked to) is not anchored"), Anchors.Contains(Marks[1].Location));
	TestTrue(TEXT("take-off anchored"), Anchors.Contains(V.Crossing.TakeOff));
	TestTrue(TEXT("landing anchored"), Anchors.Contains(V.Crossing.Landing));

	Item.bUsed = false; // an IGNORED traversal: its mark is walked to plainly, so it is anchored; its points are not
	const TArray<FVector> Ignored = TheatreRouteTraversal::ExtraAnchors(Plan, Marks);
	TestEqual(TEXT("ignored traversal: the three marks only"), Ignored.Num(), 3);

	Item.bUsed = true;
	const TArray<TraversalPlanTestSW::FTraversalLeg> Legs = TheatreRouteTraversal::UsedLegs(Plan);
	TestTrue(TEXT("used legs carry the piece index"), Legs.Num() == 1 && Plan.Items[0].PieceIndex == 0);
	return true;
}

ROUTE_TRAVERSAL_PLAN_TEST(FRouteTraversalWalkAfterHandBackTest, "WalkAfterHandBackCarriesExitSpeed")
bool FRouteTraversalWalkAfterHandBackTest::RunTest(const FString&)
{
	// Route-baker/9 (relayed lead ruling 2026-10-14, "carry the speed"): the walk after a hand-back starts at the traversal's exit
	// speed - the planner feeds it to the solver and the bake seeds the driver with the same number (capped at the legs' cruise).
	TestEqual(TEXT("clip: its exit speed"), TheatreRouteTraversal::WalkAfterHandBackStartCmS(190.0), 190.0);
	TestEqual(TEXT("jump: its exit speed"), TheatreRouteTraversal::WalkAfterHandBackStartCmS(636.0), 636.0);
	TestEqual(TEXT("never negative"), TheatreRouteTraversal::WalkAfterHandBackStartCmS(-1.0), 0.0);

	// The logged evidence (TheatreEditor.log 2026-10-14 10:24, run 1, route-baker/7): measured walk = 200 cm/s, start accel 548.5,
	// stop decel 73.2 (TheatreNavDriverComponent.cpp GRows[0][0]). The bake restarted from rest after the mantle and took 0.597 s for
	// the 84.2 cm to the climb's hand-off; the preview modelled the walk from the mantle's 190 cm/s. From rest reproduces the bake
	// within a sim step; the drift was the difference (~4 frames). /9 makes the bake drive the 190 cm/s model: expect ~0.421 s.
	double Peak = 0.0;
	const double FromRest = TheatreGenAnimSolver::SolveTrapezoidTimeSec(84.2, 0.0, 200.0, 200.0, 548.5, 73.2, Peak);
	const double Carried = TheatreGenAnimSolver::SolveTrapezoidTimeSec(84.2, 190.0, 200.0, 200.0, 548.5, 73.2, Peak);
	constexpr double Step = 1.0 / 72.0;
	TestTrue(FString::Printf(TEXT("from rest reproduces the /7 bake's 0.597 s within a step (%.4f s)"), FromRest), FMath::Abs(FromRest - 0.597) <= Step);
	TestTrue(FString::Printf(TEXT("the carried model: 0.421 s (%.4f s)"), Carried), FMath::Abs(Carried - 0.4214) <= 1e-3);
	TestTrue(FString::Printf(TEXT("the logged drift ~4 frames at 24 fps is the difference (%.2f frames)"), (FromRest - Carried) * 24.0),
		FMath::Abs((FromRest - Carried) * 24.0 - 4.10) <= 0.5);
	return true;
}

ROUTE_TRAVERSAL_PLAN_TEST(FRouteTraversalWalkAfterHandBackIntoStopTest, "WalkAfterHandBackIntoStopCapsAtStopRamp")
bool FRouteTraversalWalkAfterHandBackIntoStopTest::RunTest(const FString&)
{
	// Route-baker/9 review fix (2026-10-14, "carried speed into a STOP"): when the first driven point after a hand-back is a STOP / GOAL,
	// the carried speed is capped at the stop ramp sqrt(2 a d) - the bake's seed and the solver's exit walk read the one curve.
	// sc_02 sh002 numbers: run stop decel 297.5, a run mantle landing 35.6 cm short of its STOP top, exit 500 cm/s.
	const double Ramp = FMath::Sqrt(2.0 * 297.5 * 35.6); // 145.54 cm/s
	TestEqual(TEXT("500 cm/s into a STOP 35.6 cm ahead: the stop ramp's 145.5 cm/s"), TheatreRouteTraversal::WalkAfterHandBackIntoStopCmS(500.0, 297.5, 35.6), Ramp, 1e-9);
	TestEqual(TEXT("... the solver's own curve, to the bit"), TheatreRouteTraversal::WalkAfterHandBackIntoStopCmS(500.0, 297.5, 35.6),
		TheatreGenAnimSolver::StopRampSpeedCapCmS(35.6, 297.5));
	// The walk mantle's 190 cm/s, walk stop decel 73.2: a STOP 1000 cm on allows 382.6 cm/s - the carried speed is unchanged.
	TestEqual(TEXT("a far STOP: the carried speed as it was"), TheatreRouteTraversal::WalkAfterHandBackIntoStopCmS(190.0, 73.2, 1000.0), 190.0);
	// ... 3 cm on (the walk onto a landing that is a STOP 1+ cm away): 21.0 cm/s.
	TestEqual(TEXT("a STOP 3 cm on: 21.0 cm/s"), TheatreRouteTraversal::WalkAfterHandBackIntoStopCmS(190.0, 73.2, 3.0), FMath::Sqrt(2.0 * 73.2 * 3.0), 1e-9);
	TestEqual(TEXT("ON the STOP: nothing carried"), TheatreRouteTraversal::WalkAfterHandBackIntoStopCmS(190.0, 73.2, 0.0), 0.0);
	TestEqual(TEXT("never negative"), TheatreRouteTraversal::WalkAfterHandBackIntoStopCmS(-5.0, 73.2, 50.0), 0.0);
	// The cap is exactly what stops ON the mark: v^2 / 2a == d.
	TestEqual(TEXT("the capped speed stops in exactly d"), (Ramp * Ramp) / (2.0 * 297.5), 35.6, 1e-9);
	return true;
}

ROUTE_TRAVERSAL_PLAN_TEST(FRouteTraversalSuggestedPassAcceptTest, "SuggestedPassAccept")
bool FRouteTraversalSuggestedPassAcceptTest::RunTest(const FString&)
{
	// 2026-10-14 (choreoGRAPH contract): the vault suggestion's Accept is computed ONCE (ComputeSuggestedPassAccept) for the tray's Accept
	// and the preview's "suggestion.accept"; these pin its pure parts. Box: 30 deep (X 485..515), 120 wide, top at Z 100.
	namespace RC = TheatreRouteCrossing;
	RC::FObstacleBox Box;
	Box.BoxToWorld = FTransform(FVector(500.0, 0.0, 50.0));
	Box.HalfExtentCm = FVector(15.0, 60.0, 50.0);
	const FVector From(0.0, 0.0, 0.0);
	const FVector To(1000.0, 0.0, 0.0);

	FVector At;
	TestTrue(TEXT("the straight leg crosses the footprint"), TheatreRouteTraversal::SuggestedPassMarkLocation(Box, From, To, At));
	TestTrue(FString::Printf(TEXT("the new mark: the crossing's midpoint, on the top (%s)"), *At.ToString()), At.Equals(FVector(500.0, 0.0, 100.0), 1e-6));
	FVector Off;
	TestFalse(TEXT("a leg beside the box: no crossing"), TheatreRouteTraversal::SuggestedPassMarkLocation(Box, FVector(0, 200, 0), FVector(1000, 200, 0), Off));

	// The pin: the crossing's PinPoint / PinDirection (the obstacle mark, square-on) - the fallback without a geometry.
	RC::FCrossingInput In;
	In.Prev = From;
	In.Mark = At;
	In.Next = To;
	In.Kind = RC::EEventKind::Vault;
	In.Obstacle = Box;
	In.GroundZAt = [Box](const FVector& P) -> TOptional<double>
	{
		const FVector L = Box.BoxToWorld.InverseTransformPositionNoScale(P);
		return (FMath::Abs(L.X) <= Box.HalfExtentCm.X && FMath::Abs(L.Y) <= Box.HalfExtentCm.Y) ? 100.0 : 0.0;
	};
	In.AgentRadiusCm = 34.0;
	const RC::FCrossingGeometry G = RC::ResolveCrossingGeometry(In);
	TestTrue(FString::Printf(TEXT("geometry valid (%s %s)"), *G.Code, *G.Reason), G.bValid);
	FVector Point, Dir;
	TheatreRouteTraversal::SuggestedPassPin(&G, From, At, Point, Dir);
	TestTrue(TEXT("pin point = the crossing's (the new mark)"), Point.Equals(G.PinPoint, 0.0) && Point.Equals(At, 1e-6));
	TestTrue(TEXT("pin direction = the crossing's, into the box"), Dir.Equals(G.PinDirection, 0.0) && Dir.Equals(FVector(1, 0, 0), 1e-9));
	TheatreRouteTraversal::SuggestedPassPin(nullptr, FVector(0, 0, 0), FVector(300, 400, 100), Point, Dir);
	TestTrue(TEXT("no geometry: the mark and the straight approach"), Point.Equals(FVector(300, 400, 100), 0.0) && Dir.Equals(FVector(0.6, 0.8, 0.0), 1e-9));

	// The JSON the agent reads: exactly the contract's keys, the tray's values.
	TheatreRouteTraversal::FSuggestedPassAccept A;
	A.InsertBeforeMark = TEXT("m004");
	A.MarkLocation = At;
	A.CrossPoint = At;
	A.CrossDirection = FVector(1.0, 0.0, 0.25); // a stray Z is written 0, as the tray writes it
	const TSharedRef<FJsonObject> J = TheatreRouteTraversal::SuggestedPassAcceptToJson(A, TEXT("/world/sc_02/prp/block_1"));
	TestEqual(TEXT("insert_before_mark"), J->GetStringField(TEXT("insert_before_mark")), FString(TEXT("m004")));
	const TArray<TSharedPtr<FJsonValue>>& Loc = J->GetArrayField(TEXT("mark_location"));
	TestTrue(TEXT("mark_location [500, 0, 100]"), Loc.Num() == 3 && Loc[0]->AsNumber() == 500.0 && Loc[2]->AsNumber() == 100.0);
	const TSharedPtr<FJsonObject> Ev = J->GetObjectField(TEXT("event"));
	if (TestTrue(TEXT("event object"), Ev.IsValid()))
	{
		TestEqual(TEXT("kind"), Ev->GetStringField(TEXT("kind")), FString(TEXT("vault")));
		TestEqual(TEXT("obstacle_path"), Ev->GetStringField(TEXT("obstacle_path")), FString(TEXT("/world/sc_02/prp/block_1")));
		TestTrue(TEXT("pinned"), Ev->GetBoolField(TEXT("pinned")));
		const TArray<TSharedPtr<FJsonValue>>& D = Ev->GetArrayField(TEXT("cross_direction"));
		TestTrue(TEXT("cross_direction [1, 0, 0]"), D.Num() == 3 && D[0]->AsNumber() == 1.0 && D[2]->AsNumber() == 0.0);
		TestEqual(TEXT("cross_point"), Ev->GetArrayField(TEXT("cross_point")).Num(), 3);
		TestEqual(TEXT("exactly five event keys"), Ev->Values.Num(), 5);
	}
	TestEqual(TEXT("exactly three accept keys"), J->Values.Num(), 3);
	return true;
}

#undef ROUTE_TRAVERSAL_PLAN_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
