// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreRouteButtons.h"
#include "Blocking/TheatreRouteSyncPreview.h"
#include "Blocking/TheatreShotSimCommon.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Doc 94 slice S6: the "Arrive with" BAKE's pure parts. The leader's number from the bake snapshot (a PLAYING, FRESH recording or a
 *  plain refusal), what the bake does with the preview's verdict (refuse / amber warning / nothing), the measured-vs-target warning,
 *  and the fingerprint rule (";sync=" only on synced takes, a CODE key; unsynced Route and GenAnim strings unchanged). The re-time itself
 *  is Theatre.Route.Sync.* (S3 / S4) - the bake runs that same code.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Sync.Bake; Automation RunTests Theatre.Route.Sync.Fingerprint; Automation RunTests Theatre.ShotSim.CompareFingerprints; Quit"
 */

namespace
{
	// No using-directive: anonymous namespaces merge across a unity blob. Every helper carries the SyncBkTest prefix.
	namespace SyncBkTestPV = TheatreRouteSyncPreview;

	/** get_route_take's marks[], parsed from JSON text (the snapshot's resolved sync rows). */
	TArray<TSharedPtr<FJsonValue>> SyncBkTestMarks(const FString& Json)
	{
		TArray<TSharedPtr<FJsonValue>> Out;
		FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Json), Out);
		return Out;
	}

	/** Three marks; m003 arrives with Manny1's m002 (+0.5 s), the leader row's fields spliced in. */
	FString SyncBkTestTake(const FString& LeaderFields)
	{
		return FString::Printf(TEXT("[{\"name\":\"m001\",\"sync\":null},{\"name\":\"m002\",\"sync\":null},")
			TEXT("{\"name\":\"m003\",\"sync\":{\"leader_take_id\":\"0f0e\",\"leader_mark\":\"m002\",\"offset_seconds\":0.5,")
			TEXT("\"leader_take_path\":\"/world/sc_02/takes/manny1/rt_1a2b3c4d\",\"leader_character\":\"Manny1\",%s}}]"), *LeaderFields);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteSyncBakeLeaderNumberTest, "Theatre.Route.Sync.Bake.LeaderNumber",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreRouteSyncBakeLeaderNumberTest::RunTest(const FString& Parameters)
{
	TArray<SyncBkTestPV::FMarkSync> Syncs;
	FString Refusal;

	// Playing + FRESH + reached: the recorded number, basis "recorded", the offset kept separate (target = leader + offset in Run).
	TestTrue(TEXT("fresh playing leader accepted"), SyncBkTestPV::BakeSyncsFromSnapshot(SyncBkTestMarks(SyncBkTestTake(
		TEXT("\"leader_state\":\"FRESH\",\"leader_playing\":true,\"leader_recorded_arrive_seconds\":3.2,\"problems\":[]"))), TEXT("Manny2"), Syncs, Refusal));
	if (TestEqual(TEXT("one synced mark"), Syncs.Num(), 1))
	{
		TestEqual(TEXT("mark index"), Syncs[0].MarkIndex, 2);
		TestEqual(TEXT("mark name"), Syncs[0].MarkName, FString(TEXT("m003")));
		TestTrue(TEXT("leader number"), Syncs[0].LeaderArriveSeconds.IsSet() && FMath::IsNearlyEqual(Syncs[0].LeaderArriveSeconds.GetValue(), 3.2));
		TestEqual(TEXT("offset"), Syncs[0].OffsetSeconds, 0.5);
		TestEqual(TEXT("basis"), Syncs[0].Basis, FString(TEXT("recorded")));
		TestFalse(TEXT("never 'not playing' in a bake"), Syncs[0].bLeaderNotPlaying);
	}
	TestTrue(TEXT("no refusal"), Refusal.IsEmpty());

	// Never recorded: "record Manny1 first".
	TestFalse(TEXT("never recorded refused"), SyncBkTestPV::BakeSyncsFromSnapshot(SyncBkTestMarks(SyncBkTestTake(
		TEXT("\"leader_state\":\"NEVER_BAKED\",\"leader_playing\":false,\"leader_recorded_arrive_seconds\":null,\"problems\":[]"))), TEXT("Manny2"), Syncs, Refusal));
	TestTrue(TEXT("names both and says what to do"), Refusal.Contains(TEXT("Manny2 arrives with Manny1 at m003")) && Refusal.Contains(TEXT("record Manny1 first")));
	TestEqual(TEXT("refused -> nothing out"), Syncs.Num(), 0);

	// Recorded but another take plays: the 5.5 sentence, never re-aimed.
	TestFalse(TEXT("not the playing take refused"), SyncBkTestPV::BakeSyncsFromSnapshot(SyncBkTestMarks(SyncBkTestTake(
		TEXT("\"leader_state\":\"FRESH\",\"leader_playing\":false,\"leader_recorded_arrive_seconds\":null,\"problems\":[]"))), TEXT("Manny2"), Syncs, Refusal));
	TestTrue(TEXT("5.5 sentence"), Refusal.Contains(TEXT("which is not the one playing")) && Refusal.Contains(TEXT("rt_1a2b3c4d")));

	// Playing but STALE (edited since recorded): the preview would use the plan - the bake refuses rather than disagree with it.
	TestFalse(TEXT("stale leader refused"), SyncBkTestPV::BakeSyncsFromSnapshot(SyncBkTestMarks(SyncBkTestTake(
		TEXT("\"leader_state\":\"STALE\",\"leader_playing\":true,\"leader_recorded_arrive_seconds\":3.2,\"problems\":[]"))), TEXT("Manny2"), Syncs, Refusal));
	TestTrue(TEXT("says out of date"), Refusal.Contains(TEXT("out of date (STALE)")));

	// Playing, FRESH, cut off before the leader mark.
	TestFalse(TEXT("unreached leader mark refused"), SyncBkTestPV::BakeSyncsFromSnapshot(SyncBkTestMarks(SyncBkTestTake(
		TEXT("\"leader_state\":\"FRESH\",\"leader_playing\":true,\"leader_recorded_arrive_seconds\":null,\"problems\":[]"))), TEXT("Manny2"), Syncs, Refusal));
	TestTrue(TEXT("says never reached"), Refusal.Contains(TEXT("never reached m002")));

	// A SYNC_* problem: its own sentence (backstop - get_route_take already reads it not bakeable).
	TestFalse(TEXT("problem refused"), SyncBkTestPV::BakeSyncsFromSnapshot(SyncBkTestMarks(SyncBkTestTake(
		TEXT("\"leader_state\":\"FRESH\",\"leader_playing\":true,\"leader_recorded_arrive_seconds\":3.2,\"problems\":[{\"code\":\"SYNC_BROKEN\",\"mark\":\"m003\",\"detail\":\"that mark no longer exists\"}]"))),
		TEXT("Manny2"), Syncs, Refusal));
	TestTrue(TEXT("problem detail"), Refusal.Contains(TEXT("mark m003: that mark no longer exists")));

	// An unsynced take: nothing, no refusal.
	TestTrue(TEXT("unsynced accepted"), SyncBkTestPV::BakeSyncsFromSnapshot(SyncBkTestMarks(TEXT("[{\"name\":\"m001\",\"sync\":null},{\"name\":\"m002\"}]")),
		TEXT("Manny2"), Syncs, Refusal));
	TestEqual(TEXT("unsynced -> no syncs"), Syncs.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteSyncBakeVerdictTest, "Theatre.Route.Sync.Bake.Verdict",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreRouteSyncBakeVerdictTest::RunTest(const FString& Parameters)
{
	auto Outcome = [](const TCHAR* Mark, SyncBkTestPV::EStatus Status, const TCHAR* Message)
	{
		SyncBkTestPV::FMarkOutcome O;
		O.Sync.MarkName = Mark;
		O.Status = Status;
		O.Message = Message;
		return O;
	};
	TArray<FString> Warnings;
	FString Refusal;
	SyncBkTestPV::FResult Met;
	Met.Marks.Add(Outcome(TEXT("m003"), SyncBkTestPV::EStatus::Met, TEXT("arrives with Manny1")));
	TestTrue(TEXT("met bakes"), SyncBkTestPV::BakeVerdict(Met, Warnings, Refusal));
	TestEqual(TEXT("met: no warning"), Warnings.Num(), 0);

	SyncBkTestPV::FResult Amber;
	Amber.Marks.Add(Outcome(TEXT("m003"), SyncBkTestPV::EStatus::Late, TEXT("0.40 s late at m003 even at a sprint")));
	Amber.Notes.Add(TEXT("Arrive with: the correction pass chose the same pace; the planner's residual stands"));
	TestTrue(TEXT("amber bakes"), SyncBkTestPV::BakeVerdict(Amber, Warnings, Refusal));
	TestTrue(TEXT("amber is a warning"), Warnings.Contains(TEXT("arrive with: mark m003: 0.40 s late at m003 even at a sprint")));
	TestEqual(TEXT("notes are warnings"), Warnings.Num(), 2);

	for (const SyncBkTestPV::EStatus S : { SyncBkTestPV::EStatus::Refused, SyncBkTestPV::EStatus::Broken, SyncBkTestPV::EStatus::NotPlaying })
	{
		SyncBkTestPV::FResult Bad;
		Bad.Marks.Add(Outcome(TEXT("m002"), SyncBkTestPV::EStatus::Met, TEXT("ok")));
		Bad.Marks.Add(Outcome(TEXT("m003"), S, TEXT("re-timing m003 could not be planned")));
		TestFalse(FString::Printf(TEXT("%s refuses"), SyncBkTestPV::LexToString(S)), SyncBkTestPV::BakeVerdict(Bad, Warnings, Refusal));
		TestEqual(TEXT("refusal names the mark"), Refusal, FString(TEXT("mark m003: re-timing m003 could not be planned")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteSyncBakeMeasuredTest, "Theatre.Route.Sync.Bake.MeasuredVsTarget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreRouteSyncBakeMeasuredTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("exact"), SyncBkTestPV::DescribeBakedArrival(TEXT("m005"), 3.2, 3.2, 24.0).IsEmpty());
	TestTrue(TEXT("within a frame late"), SyncBkTestPV::DescribeBakedArrival(TEXT("m005"), 3.2, 3.2 + 1.0 / 24.0, 24.0).IsEmpty());
	TestTrue(TEXT("within a frame early"), SyncBkTestPV::DescribeBakedArrival(TEXT("m005"), 3.2, 3.2 - 1.0 / 24.0, 24.0).IsEmpty());
	TestEqual(TEXT("late"), SyncBkTestPV::DescribeBakedArrival(TEXT("m005"), 3.2, 3.28, 24.0), FString(TEXT("arrived 0.08 s late at m005 (aimed for 3.20 s)")));
	TestEqual(TEXT("early"), SyncBkTestPV::DescribeBakedArrival(TEXT("m005"), 3.2, 3.0, 24.0), FString(TEXT("arrived 0.20 s early at m005 (aimed for 3.20 s)")));
	TestEqual(TEXT("not reached"), SyncBkTestPV::DescribeBakedArrival(TEXT("m005"), 3.2, TOptional<double>(), 24.0),
		FString(TEXT("never reached m005 (aimed for 3.20 s): the take was cut off")));
	TestTrue(TEXT("fps <= 0 = 24"), SyncBkTestPV::DescribeBakedArrival(TEXT("m005"), 3.2, 3.24, 0.0).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteSyncFingerprintKeyTest, "Theatre.Route.Sync.FingerprintKeyOnlyWhenSynced",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreRouteSyncFingerprintKeyTest::RunTest(const FString& Parameters)
{
	const FString Route = TheatreGenAnim::ComputeRouteSolverFingerprint(false);
	const FString WithTraversals = TheatreGenAnim::ComputeRouteSolverFingerprintWithTraversals(false, true, { TEXT("m003=stored|vault") });
	TestEqual(TEXT("unsynced Route: exactly the old string"), TheatreGenAnim::WithRouteSyncPart(Route, false), Route);
	TestEqual(TEXT("unsynced with traversals: unchanged"), TheatreGenAnim::WithRouteSyncPart(WithTraversals, false), WithTraversals);
	TestFalse(TEXT("the Route base never carries sync"), TheatreGenAnim::RouteFingerprintHasSync(Route) || TheatreGenAnim::RouteFingerprintHasSync(WithTraversals));
	TestFalse(TEXT("GenAnim never carries sync"), TheatreGenAnim::ComputeSolverFingerprint().Contains(TEXT(";sync=")));

	const FString Synced = TheatreGenAnim::WithRouteSyncPart(WithTraversals, true);
	TestEqual(TEXT("synced: the part LAST"), Synced, WithTraversals + TEXT(";sync=") + TheatreShotSim::GRouteSyncCodeVersion);
	TestTrue(TEXT("detected"), TheatreGenAnim::RouteFingerprintHasSync(Synced));
	TestEqual(TEXT("traversal decisions still parse"), TheatreGenAnim::RouteFingerprintTraversalDecisions(Synced),
		TheatreGenAnim::RouteFingerprintTraversalDecisions(WithTraversals));
	TestFalse(TEXT("same build: no drift"), TheatreGenAnim::CompareSolverFingerprints(Synced, Synced).bDrift);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreShotSimCompareFingerprintsSyncTest, "Theatre.ShotSim.CompareFingerprints.SyncIsCodeKey",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreShotSimCompareFingerprintsSyncTest::RunTest(const FString& Parameters)
{
	const FString Base = TEXT("genanim-fp/1;code=genanim-baker/2;engine=5.6;route=route-baker/12;speed=200");
	const TheatreGenAnim::FSolverDrift Bumped = TheatreGenAnim::CompareSolverFingerprints(Base + TEXT(";sync=route-sync/1 a"), Base + TEXT(";sync=route-sync/2 b"));
	TestTrue(TEXT("a sync bump drifts"), Bumped.bDrift);
	TestTrue(TEXT("... as BAKE CODE"), Bumped.bBakeCodeChanged);
	TestTrue(TEXT("... naming sync"), Bumped.Reason.Contains(TEXT("sync")));
	TestFalse(TEXT("absent on both sides: no change (unsynced Route, GenAnim)"), TheatreGenAnim::CompareSolverFingerprints(Base, Base).bDrift);
	const TheatreGenAnim::FSolverDrift Setting = TheatreGenAnim::CompareSolverFingerprints(Base + TEXT(";sync=route-sync/1 a"),
		TEXT("genanim-fp/1;code=genanim-baker/2;engine=5.6;route=route-baker/12;speed=250;sync=route-sync/1 a"));
	TestTrue(TEXT("a setting change on a synced take drifts"), Setting.bDrift);
	TestFalse(TEXT("... and is NOT bake code"), Setting.bBakeCodeChanged);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteSyncBakeOrderTest, "Theatre.Route.Sync.Bake.LeadersFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreRouteSyncBakeOrderTest::RunTest(const FString& Parameters)
{
	// The map GatherCast builds from each chosen take's depends_on: Manny2 follows Manny1, Manny3 follows Manny2 (a chain).
	const FString M1 = TEXT("/world/sc_02/chr/Manny1"), M2 = TEXT("/world/sc_02/chr/Manny2"), M3 = TEXT("/world/sc_02/chr/Manny3");
	TMap<FString, TArray<FString>> LeadersOf;
	LeadersOf.Add(M2, { M1 });
	LeadersOf.Add(M3, { M2 });
	TestTrue(TEXT("chain, follower selected: leaders first"), TheatreRouteButtons::OrderCast({ M3, M2, M1 }, M3, LeadersOf) == TArray<FString>({ M1, M2, M3 }));
	TestTrue(TEXT("no map: the old order"), TheatreRouteButtons::OrderCast({ M3, M2, M1 }, M3) == TArray<FString>({ M3, M2, M1 }));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
