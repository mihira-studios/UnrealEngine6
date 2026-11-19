// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreGenAnimBaker.h"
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
	TestTrue(TEXT("sq01 is an ordinary sequence (the old sq01 guard is gone, lead 2026-11-10)"), RecordRefusal(G).IsEmpty());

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

/**
 *  Doc 100 G4 / doc 99 H3: a Follow Ground prop take's kinematic fingerprint carries ";ground=<GROUND_CODE_VERSION>", a held prop take's
 *  ";hold=<HOLD_CODE_VERSION>" (theatre_py _route_kinematic.fingerprint); both are CODE keys in CompareSolverFingerprints, so a bump reads
 *  BAKE CODE CHANGED naming the key, and a free prop / camera take (no such key on either side) never drifts.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteKinematicFingerprintCodeKeysTest, "Theatre.Route.Kinematic.FingerprintCodeKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteKinematicFingerprintCodeKeysTest::RunTest(const FString& /*Parameters*/)
{
	const FString Free = TEXT("code=route-kinematic/1 2026-10-23");
	TestFalse(TEXT("free prop / camera take: same string, no drift"), TheatreGenAnim::CompareSolverFingerprints(Free, Free).bDrift);

	static const TCHAR* const FeatureKeys[] = { TEXT("ground"), TEXT("hold"), TEXT("face"), TEXT("camfollow"), TEXT("convoy"),
		TEXT("clear"), TEXT("bank"), TEXT("tuck"), TEXT("upper"), TEXT("faceoff") }; // 2026-11-04: camera ground clearance (on by default), prop bank into turns (opt-in); 2026-11-05: convoy hairpin tuck; 2026-11-06: doc 108 upper-body driver (Route character takes with items / perform); 2026-11-17: prop face offset
	for (const TCHAR* Key : FeatureKeys)
	{
		const FString Was = FString::Printf(TEXT("%s;%s=route-%s/1 2026-11-03"), *Free, Key, Key);
		const FString Now = FString::Printf(TEXT("%s;%s=route-%s/2 2026-12-01"), *Free, Key, Key);
		const TheatreGenAnim::FSolverDrift Bumped = TheatreGenAnim::CompareSolverFingerprints(Was, Now);
		TestTrue(FString::Printf(TEXT("%s bump drifts"), Key), Bumped.bDrift);
		TestTrue(FString::Printf(TEXT("%s bump is BAKE CODE"), Key), Bumped.bBakeCodeChanged);
		TestTrue(FString::Printf(TEXT("%s bump names the key"), Key), Bumped.Reason.Contains(FString::Printf(TEXT("%s 'route-"), Key)));
		TestFalse(FString::Printf(TEXT("%s: same build, no drift"), Key), TheatreGenAnim::CompareSolverFingerprints(Was, Was).bDrift);

		// A take that gained / lost the feature since it was recorded (free -> ground, held -> free) is out of date as bake code too.
		const TheatreGenAnim::FSolverDrift Gained = TheatreGenAnim::CompareSolverFingerprints(Free, Was);
		TestTrue(FString::Printf(TEXT("%s gained: drifts as BAKE CODE"), Key), Gained.bDrift && Gained.bBakeCodeChanged);
	}

	// The kinematic code key still works beside them: a KINEMATIC_CODE_VERSION bump on a ground take names "code".
	const TheatreGenAnim::FSolverDrift Code = TheatreGenAnim::CompareSolverFingerprints(
		TEXT("code=route-kinematic/1 2026-10-23;ground=route-ground/1 2026-11-03"), TEXT("code=route-kinematic/2 2026-12-01;ground=route-ground/1 2026-11-03"));
	TestTrue(TEXT("code bump on a ground take: BAKE CODE"), Code.bDrift && Code.bBakeCodeChanged);
	TestTrue(TEXT("... naming code"), Code.Reason.Contains(TEXT("code 'route-kinematic/1")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
