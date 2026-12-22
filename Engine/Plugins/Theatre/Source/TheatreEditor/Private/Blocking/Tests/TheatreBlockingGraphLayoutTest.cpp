// Copyright Mihira Visual Labs Pvt Ltd.

#include "Misc/AutomationTest.h"

#include "../TheatreBlockingGraphLayout.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  PURE tests for choreoGRAPH's graph layout (doc 98 G0): x is time, a lane keeps its marks in route order and apart, ties become one band
 *  per leader mark, links to unknown marks are left out, lanes collapse past the limit (focus + tied lanes stay open) without moving x,
 *  lane order follows the ties, and the ruler step. No world, no Python, no widgets.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Blocking.Graph; Quit"
 */

namespace
{
	using namespace TheatreBlockingGraph;

	FString GraphPrim(int32 N) { return FString::Printf(TEXT("/world/sc_02/chr/Manny%d"), N); }

	FLaneInput GraphLane(int32 N, const TArray<TOptional<double>>& Arrivals)
	{
		FLaneInput Lane;
		Lane.Prim = GraphPrim(N);
		for (int32 i = 0; i < Arrivals.Num(); ++i)
		{
			FMarkInput& Mark = Lane.Marks.AddDefaulted_GetRef();
			Mark.Name = i == 0 ? TEXT("start") : FString::Printf(TEXT("m%03d"), i);
			Mark.ArriveSeconds = Arrivals[i];
		}
		return Lane;
	}

	TheatreBlockingTies::FTieLink GraphLink(TheatreBlockingTies::ETieKind Kind, int32 Follower, const TCHAR* FollowerMark, int32 Leader, const TCHAR* LeaderMark)
	{
		TheatreBlockingTies::FTieLink L;
		L.Kind = Kind;
		L.FollowerPrim = GraphPrim(Follower);
		L.FollowerTake = L.FollowerPrim + TEXT("_take");
		L.FollowerMark = FollowerMark;
		L.LeaderPrim = GraphPrim(Leader);
		L.LeaderTake = L.LeaderPrim + TEXT("_take");
		L.LeaderMark = LeaderMark;
		return L;
	}

	TSet<FString> AllLanes(const TArray<FLaneInput>& Lanes)
	{
		TSet<FString> Out;
		for (const FLaneInput& Lane : Lanes)
		{
			Out.Add(Lane.Prim);
		}
		return Out;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreBlockingGraphTimeTest, "Theatre.Blocking.Graph.Layout.TimeIsX",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreBlockingGraphTimeTest::RunTest(const FString& /*Parameters*/)
{
	const FLayoutParams P;
	const TArray<FLaneInput> Lanes = { GraphLane(1, { 0.0, 4.0, 6.5, 10.0 }) };
	const FLayout L = Compute(Lanes, {}, AllLanes(Lanes), P);

	TestEqual(TEXT("one lane"), L.Lanes.Num(), 1);
	TestEqual(TEXT("four nodes"), L.Nodes[0].Num(), 4);
	TestEqual(TEXT("START at time 0"), L.Nodes[0][0].TopLeft.X, P.LeftMargin);
	TestEqual(TEXT("m001 at 4 s"), L.Nodes[0][1].TopLeft.X, TimeToX(4.0, P));
	TestEqual(TEXT("m002 at 6.5 s"), L.Nodes[0][2].TopLeft.X, TimeToX(6.5, P));
	TestTrue(TEXT("all at their prediction"), L.Nodes[0][1].bAtPrediction && L.Nodes[0][2].bAtPrediction && L.Nodes[0][3].bAtPrediction);
	TestEqual(TEXT("three edges"), L.Edges.Num(), 3);
	TestEqual(TEXT("edge leaves the node before"), L.Edges[0].From.X, L.Nodes[0][0].Right());
	TestEqual(TEXT("edge reaches the node"), L.Edges[0].To.X, L.Nodes[0][1].TopLeft.X);
	TestEqual(TEXT("node centred in its lane"), L.Nodes[0][1].Centre().Y, L.Lanes[0].Top + P.LaneHeight * 0.5f);
	TestEqual(TEXT("width reaches the last node"), L.Size.X, TimeToX(10.0, P) + P.NodeWidth + P.RightMargin);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreBlockingGraphOrderTest, "Theatre.Blocking.Graph.Layout.KeepsRouteOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreBlockingGraphOrderTest::RunTest(const FString& /*Parameters*/)
{
	const FLayoutParams P;
	// m001 is predicted only 0.5 s after START, m002 has no prediction, m003 is predicted far out.
	const TArray<FLaneInput> Lanes = { GraphLane(1, { 0.0, 0.5, TOptional<double>(), 30.0 }) };
	const FLayout L = Compute(Lanes, {}, AllLanes(Lanes), P);

	const float Step = P.NodeWidth + P.MinNodeGap;
	TestEqual(TEXT("too close: pushed right"), L.Nodes[0][1].TopLeft.X, P.LeftMargin + Step);
	TestFalse(TEXT("pushed = not at its prediction"), L.Nodes[0][1].bAtPrediction);
	TestEqual(TEXT("no prediction: right after its predecessor"), L.Nodes[0][2].TopLeft.X, P.LeftMargin + 2.f * Step);
	TestFalse(TEXT("no prediction = not at a prediction"), L.Nodes[0][2].bAtPrediction);
	TestEqual(TEXT("far prediction kept"), L.Nodes[0][3].TopLeft.X, TimeToX(30.0, P));
	TestTrue(TEXT("far prediction is at its prediction"), L.Nodes[0][3].bAtPrediction);

	const FLayout Empty = Compute({ GraphLane(2, {}) }, {}, { GraphPrim(2) }, P);
	TestEqual(TEXT("a lane that did not read has no nodes"), Empty.Nodes[0].Num(), 0);
	TestEqual(TEXT("and no edges"), Empty.Edges.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreBlockingGraphBandsTest, "Theatre.Blocking.Graph.Layout.Bands",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreBlockingGraphBandsTest::RunTest(const FString& /*Parameters*/)
{
	using TheatreBlockingTies::ETieKind;
	const FLayoutParams P;
	const TArray<FLaneInput> Lanes = {
		GraphLane(1, { 0.0, 4.0, 10.0 }),
		GraphLane(2, { 0.0, 2.0, 4.0, 9.6 }),
		GraphLane(3, { 0.0, 4.4, 9.0 }),
		GraphLane(4, { 0.0, 5.0, 9.0 }),
	};
	const TArray<TheatreBlockingTies::FTieLink> Links = {
		GraphLink(ETieKind::ArriveWith, 2, TEXT("m002"), 1, TEXT("m001")),
		GraphLink(ETieKind::ArriveWith, 3, TEXT("m001"), 1, TEXT("m001")),
		GraphLink(ETieKind::Takedown, 3, TEXT("m002"), 4, TEXT("m002")),
		GraphLink(ETieKind::ArriveWith, 4, TEXT("m009"), 1, TEXT("m001")),
	};
	const FLayout L = Compute(Lanes, Links, AllLanes(Lanes), P);

	TestEqual(TEXT("two bands: one Together, one takedown"), L.Bands.Num(), 2);
	const FTieBand& Together = L.Bands[0];
	TestTrue(TEXT("Together"), Together.Kind == ETieKind::ArriveWith);
	TestEqual(TEXT("both followers share the leader's band"), Together.Links.Num(), 2);
	TestTrue(TEXT("lanes 1-3"), Together.Lanes == TArray<int32>({ 0, 1, 2 }));
	TestEqual(TEXT("band starts before the earliest member"), Together.TopLeft.X, TimeToX(4.0, P) - P.BandPad);
	TestEqual(TEXT("band ends after the latest member (Manny3, 4.4 s)"), Together.TopLeft.X + Together.Size.X,
		TimeToX(4.4, P) + P.NodeWidth + P.BandPad);
	TestEqual(TEXT("band spans from lane 1's top"), Together.TopLeft.Y, L.Lanes[0].Top + 2.f);
	TestEqual(TEXT("to lane 3's bottom"), Together.TopLeft.Y + Together.Size.Y, L.Lanes[2].Top + L.Lanes[2].Height - 2.f);

	const FTieBand& Takedown = L.Bands[1];
	TestTrue(TEXT("takedown band"), Takedown.Kind == ETieKind::Takedown);
	TestEqual(TEXT("victim leads"), Takedown.LeaderPrim, GraphPrim(4));
	TestTrue(TEXT("lanes 3-4"), Takedown.Lanes == TArray<int32>({ 2, 3 }));

	TestTrue(TEXT("a link to a missing mark is not drawn"), L.Unplaced == TArray<int32>({ 3 }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreBlockingGraphCollapseTest, "Theatre.Blocking.Graph.Layout.Collapse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreBlockingGraphCollapseTest::RunTest(const FString& /*Parameters*/)
{
	using TheatreBlockingTies::ETieKind;
	FLayoutParams P;
	TArray<FLaneInput> Lanes;
	TArray<FString> Cast;
	for (int32 N = 1; N <= 8; ++N)
	{
		Lanes.Add(GraphLane(N, { 0.0, 3.0 + N, 9.0 + N }));
		Cast.Add(GraphPrim(N));
	}
	const TArray<TheatreBlockingTies::FTieLink> Links = { GraphLink(ETieKind::ArriveWith, 6, TEXT("m001"), 4, TEXT("m001")) };
	const TheatreBlockingTies::FTieGraph Ties = TheatreBlockingTies::ComputeGraph(Cast, Links);

	const TSet<FString> Open = ExpandedLanes(Lanes, Ties, { GraphPrim(4) }, P);
	TestEqual(TEXT("focus + its tied lane"), Open.Num(), 2);
	TestTrue(TEXT("Manny4 open"), Open.Contains(GraphPrim(4)));
	TestTrue(TEXT("Manny6 (tied) open"), Open.Contains(GraphPrim(6)));

	const TSet<FString> NoFocus = ExpandedLanes(Lanes, Ties, {}, P);
	TestEqual(TEXT("no focus: the first six"), NoFocus.Num(), P.MaxExpandedLanes);

	P.MaxExpandedLanes = 8;
	TestEqual(TEXT("under the limit: every lane"), ExpandedLanes(Lanes, Ties, { GraphPrim(4) }, P).Num(), 8);
	P.MaxExpandedLanes = 6;

	const FLayout L = Compute(Lanes, Links, Open, P);
	TestTrue(TEXT("Manny1 collapsed"), L.Lanes[0].bCollapsed);
	TestEqual(TEXT("collapsed height"), L.Lanes[0].Height, P.CollapsedLaneHeight);
	TestFalse(TEXT("Manny4 open"), L.Lanes[3].bCollapsed);
	TestTrue(TEXT("a dot on a collapsed lane"), L.Nodes[0][1].Size == FVector2f(P.DotSize, P.DotSize));
	TestEqual(TEXT("dots keep the time x"), L.Nodes[0][1].TopLeft.X, TimeToX(4.0, P));
	TestEqual(TEXT("lanes stack"), L.Lanes[1].Top, P.CollapsedLaneHeight + P.LaneGap);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreBlockingGraphLaneOrderTest, "Theatre.Blocking.Graph.LaneOrderAndRuler",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreBlockingGraphLaneOrderTest::RunTest(const FString& /*Parameters*/)
{
	using TheatreBlockingTies::ETieKind;
	const TArray<FString> Cast = { GraphPrim(1), GraphPrim(2), GraphPrim(3), GraphPrim(4) };
	// Manny4 leads Manny2: they sit together, the leader first; the untied keep cast order after them.
	const TArray<TheatreBlockingTies::FTieLink> Links = { GraphLink(ETieKind::ArriveWith, 2, TEXT("m001"), 4, TEXT("m001")) };
	const TheatreBlockingTies::FTieGraph Ties = TheatreBlockingTies::ComputeGraph(Cast, Links);
	TestEqual(TEXT("tied first, leader leading, then the rest"), FString::Join(LaneOrder(Cast, Ties), TEXT(",")),
		FString::Join(TArray<FString>({ GraphPrim(4), GraphPrim(2), GraphPrim(1), GraphPrim(3) }), TEXT(",")));

	TestEqual(TEXT("90 px/s: 1 s ticks"), RulerStepSeconds(90.f), 1.0);
	TestEqual(TEXT("20 px/s: 5 s ticks"), RulerStepSeconds(20.f), 5.0);
	TestEqual(TEXT("0.5 px/s: capped at 60 s"), RulerStepSeconds(0.5f), 60.0);
	return true;
}

#endif
