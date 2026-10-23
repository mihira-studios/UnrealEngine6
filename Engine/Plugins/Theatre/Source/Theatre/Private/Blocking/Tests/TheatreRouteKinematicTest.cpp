// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreRouteKinematic.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  The guards in front of a prop / camera Route take's Record (doc 93 K4): pure, no world, no Python.
 *
 *  Run: Session Frontend -> Automation -> Theatre.Route.Kinematic, or
 *       -ExecCmds="Automation RunTests Theatre.Route.Kinematic; Quit"
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteKinematicGuardsTest, "Theatre.Route.Kinematic.Guards",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteKinematicGuardsTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreRouteKinematic;

	FRecordGuards Ok;
	Ok.bHasShot = true;
	Ok.TakePath = TEXT("/world/sc_02/takes/bench_3fa91c02/rt_0123abcd");
	TestTrue(TEXT("all clear -> no refusal"), RecordRefusal(Ok).IsEmpty());

	FRecordGuards G = Ok;
	G.TakePath.Reset();
	TestTrue(TEXT("empty take path refused"), RecordRefusal(G).Contains(TEXT("no take path")));

	G = Ok;
	G.TakePath = TEXT("/world/sq01/takes/bench_3fa91c02/rt_0123abcd");
	TestTrue(TEXT("sq01 refused"), RecordRefusal(G).Contains(TEXT("sq01")));

	G = Ok;
	G.bHasShot = false;
	TestTrue(TEXT("no shot refused"), RecordRefusal(G).Contains(TEXT("no current shot")));

	G = Ok;
	G.bTimelinePlaying = true;
	TestTrue(TEXT("playing refused"), RecordRefusal(G).Contains(TEXT("playing")));

	G = Ok;
	G.bBakeRunning = true;
	G.RunningBakeTake = TEXT("/world/sc_02/takes/hero_1/rt_aa");
	TestTrue(TEXT("a running character bake refuses, naming its take"), RecordRefusal(G).Contains(TEXT("hero_1")));

	G = Ok;
	G.bAgentTurnActive = true;
	G.AgentTurnWho = TEXT("ViewportAgentChat x1");
	TestTrue(TEXT("an open agent turn refuses"), RecordRefusal(G).Contains(TEXT("agent turn")));

	G = Ok;
	G.bTimelinePlaying = true;
	G.bBakeRunning = true;
	TestTrue(TEXT("first broken rule wins (playing before bake)"), RecordRefusal(G).Contains(TEXT("playing")));

	// K8: inside the bar's batch the running "bake" IS the batch - not a refusal; a transaction always is.
	G = Ok;
	G.bBakeRunning = true;
	G.bFromBatch = true;
	TestTrue(TEXT("the batch itself is no refusal"), RecordRefusal(G).IsEmpty());
	G = Ok;
	G.bTransactionOpen = true;
	TestTrue(TEXT("an open transaction refuses (the session layer is never written inside one)"), RecordRefusal(G).Contains(TEXT("transaction")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteKinematicBatchOrderTest, "Theatre.Route.Kinematic.BatchOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteKinematicBatchOrderTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreRouteKinematic;
	const TArray<FString> In = { TEXT("cam"), TEXT("chrA"), TEXT("prop"), TEXT("chrB"), TEXT("unknown") };
	const TMap<FString, int32> Rank = { { TEXT("cam"), 2 }, { TEXT("chrA"), 0 }, { TEXT("prop"), 1 }, { TEXT("chrB"), 0 } };
	const TArray<FString> Want = { TEXT("chrA"), TEXT("chrB"), TEXT("unknown"), TEXT("prop"), TEXT("cam") };
	TestEqual(TEXT("characters (their order kept), then props, then cameras"), OrderForBatch(In, Rank), Want);
	const TArray<FString> OnlyCharacters = { TEXT("b"), TEXT("a") };
	TestEqual(TEXT("an all-character batch is unchanged"), OrderForBatch(OnlyCharacters, TMap<FString, int32>()), OnlyCharacters);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
