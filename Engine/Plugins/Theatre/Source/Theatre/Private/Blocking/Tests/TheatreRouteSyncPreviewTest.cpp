// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreGenAnimSolver.h"
#include "Blocking/TheatreRouteSync.h"
#include "Blocking/TheatreRouteSyncPreview.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Tests for "Arrive with" in the solve PREVIEW (doc 94 slice S4, TheatreRouteSyncPreview): the payload's per-mark sync in, the
 *  preview JSON's per-mark sync out, and THE BUDGET - one verify on the planner, one correction only when a clip switched, never a
 *  loop (at most 3 planner calls per take, the plain one included). No world: the planner is a stub that solves the same straight
 *  courses as Theatre.Route.Sync.* with TheatreGenAnimSolver::Solve (test gait table: walk 200, run 500, sprint 700; run from 350,
 *  sprint from 600) and can lengthen the path on its verify calls to play a clip switch (doc 94 K1).
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Sync; Quit"
 */

#define ROUTE_SYNC_PREVIEW_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Theatre.Route.Sync." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
	// No using-directive: anonymous namespaces merge across a unity blob. Every helper carries the SyncPvTest prefix.
	namespace SyncPvTestGS = TheatreGenAnimSolver;
	namespace SyncPvTestRS = TheatreRouteSync;
	namespace SyncPvTestPV = TheatreRouteSyncPreview;

	constexpr double GSyncPvTestFrame = 1.0 / 24.0;

	struct FSyncPvTestMark
	{
		double X = 0.0;
		const TCHAR* Gait = TEXT("");
		double HoldSeconds = 0.0;
		bool bElastic = false;
	};

	SyncPvTestGS::FSolveParams SyncPvTestParams()
	{
		SyncPvTestGS::FSolveParams Params;
		Params.Gaits.Rows[0] = { TEXT("walk"), 200.0, 500.0, 100.0 };
		Params.Gaits.Rows[1] = { TEXT("run"), 500.0, 700.0, 300.0 };
		Params.Gaits.Rows[2] = { TEXT("sprint"), 700.0, 450.0, 500.0 };
		Params.Gaits.RunFromCmS = 350.0;
		Params.Gaits.SprintFromCmS = 600.0;
		Params.TurnRateDegS = 120.0;
		Params.CornerSettings = TheatreNavCornerRounding::FSettings();
		Params.CornerSettings.MinRadiusCm = 50.0f;
		Params.CornerSettings.LatAccelCmS2 = 600.0f;
		Params.bAutoGaitCarriesThroughPass = true; // a Route solve
		Params.bTimedLegMayCruiseBelowCarryIn = true; // route-baker/12, as every Route solve
		return Params;
	}

	/** Marks on a straight line along X, named m000, m001, ...; ExtraHoldM1 adds a hold at m001 (a verify that "switched a clip": time
	 *  the pure search did not see and no authored travel time can absorb - a longer path no longer works as the stand-in, because
	 *  since route-baker/12 an authored time is met whatever the leg's length or carry-in). */
	SyncPvTestRS::FFollowerSolve SyncPvTestFollower(const TArray<FSyncPvTestMark>& In, double ExtraHoldM1 = 0.0)
	{
		SyncPvTestRS::FFollowerSolve F;
		F.Params = SyncPvTestParams();
		for (int32 I = 0; I < In.Num(); ++I)
		{
			SyncPvTestGS::FMarkInput M;
			M.LocationUE = FVector(In[I].X, 0.0, 0.0);
			M.GaitName = In[I].Gait;
			M.HoldSeconds = In[I].HoldSeconds + (I == 1 ? ExtraHoldM1 : 0.0);
			F.Marks.Add(M);
			F.MarkWaypointIndex.Add(F.PathedPoints.Add(M.LocationUE));
			F.MarkHasElasticBeat.Add(In[I].bElastic);
			F.MarkNames.Add(FString::Printf(TEXT("m%03d"), I));
		}
		return F;
	}

	/** START 0 -> m001 1000 -> m002 2000 -> GOAL 3000, all auto: plain m002 at 10.2 s. */
	TArray<FSyncPvTestMark> SyncPvTestCourse()
	{
		return { { 0.0 }, { 1000.0 }, { 2000.0 }, { 3000.0 } };
	}

	/** One planner result: Follower's AUTHORED marks on its path, solved with Over applied (slack lands on the hold, as the timing plan's
	 *  elastic beats would put it). */
	SyncPvTestPV::FPlannerResult SyncPvTestPlan(const SyncPvTestRS::FFollowerSolve& Follower, const SyncPvTestPV::FOverrides* Over)
	{
		SyncPvTestPV::FPlannerResult Out;
		Out.Follower = Follower;
		TArray<SyncPvTestGS::FMarkInput> Fed = Follower.Marks;
		for (int32 I = 0; Over && I < Fed.Num(); ++I)
		{
			if (Over->bLegChanged.IsValidIndex(I) && Over->bLegChanged[I])
			{
				Fed[I].TravelSeconds = Over->TravelSeconds[I];
				Fed[I].GaitName = Over->GaitName[I];
			}
			if (Over->ElasticSlackSeconds.IsValidIndex(I))
			{
				Fed[I].HoldSeconds += Over->ElasticSlackSeconds[I];
			}
		}
		const SyncPvTestGS::FSolveResult R = SyncPvTestGS::Solve(Fed, Follower.PathedPoints, Follower.MarkWaypointIndex,
			TConstArrayView<float>(Follower.MaxWalkableRadiusCm), Follower.Params);
		Out.bOk = R.bOk;
		if (!R.bOk)
		{
			Out.Error = R.Warnings.Num() > 0 ? R.Warnings[0] : FString(TEXT("solve failed"));
			return Out;
		}
		for (const SyncPvTestGS::FMarkResult& M : R.Marks)
		{
			Out.ArrivalSeconds.Add(M.ArrivalTimeSec);
		}
		return Out;
	}

	SyncPvTestPV::FMarkSync SyncPvTestSync(int32 Mark, double LeaderArrive, double Offset = 0.0)
	{
		SyncPvTestPV::FMarkSync S;
		S.MarkIndex = Mark;
		S.MarkName = FString::Printf(TEXT("m%03d"), Mark);
		S.LeaderCharacter = TEXT("Manny1");
		S.LeaderTakePath = TEXT("/world/sc_02/takes/manny1_1_ab12cd34/rt_1a2b3c4d");
		S.LeaderMark = TEXT("m004");
		S.OffsetSeconds = Offset;
		S.LeaderArriveSeconds = LeaderArrive;
		S.Basis = TEXT("plan");
		return S;
	}

	/** The planner stub: verify call N (1-based) solves on Paths[min(N, last)]; every call is counted. */
	struct FSyncPvTestPlanner
	{
		TArray<SyncPvTestRS::FFollowerSolve> Paths;
		int32 Calls = 0;
		TArray<SyncPvTestPV::FOverrides> Seen;

		bool operator()(const SyncPvTestPV::FOverrides& Over, SyncPvTestPV::FPlannerResult& Out)
		{
			++Calls;
			Seen.Add(Over);
			Out = SyncPvTestPlan(Paths[FMath::Min(Calls, Paths.Num() - 1)], &Over);
			return Out.bOk;
		}
	};

	SyncPvTestPV::FResult SyncPvTestRun(FSyncPvTestPlanner& Planner, const TArray<SyncPvTestPV::FMarkSync>& Syncs)
	{
		const SyncPvTestPV::FPlannerResult Plain = SyncPvTestPlan(Planner.Paths[0], nullptr);
		SyncPvTestRS::FSyncOptions Options;
		Options.Fps = 24.0;
		auto Call = [&Planner](const SyncPvTestPV::FOverrides& Over, SyncPvTestPV::FPlannerResult& Out) { return Planner(Over, Out); };
		return SyncPvTestPV::Run(Plain, Syncs, Options, Call);
	}

	FString SyncPvTestStr(const TSharedRef<FJsonObject>& O, const TCHAR* Field)
	{
		FString S;
		O->TryGetStringField(Field, S);
		return S;
	}

	bool SyncPvTestIsNull(const TSharedRef<FJsonObject>& O, const TCHAR* Field)
	{
		const TSharedPtr<FJsonValue> V = O->TryGetField(Field);
		return V.IsValid() && V->IsNull();
	}
}

// ---- the budget ----------------------------------------------------------------------------------------------------------------

ROUTE_SYNC_PREVIEW_TEST(FTheatreRouteSyncVerifyOnceTest, "VerifyOnce")
bool FTheatreRouteSyncVerifyOnceTest::RunTest(const FString&)
{
	const SyncPvTestRS::FFollowerSolve Base = SyncPvTestFollower(SyncPvTestCourse());
	const double Plain2 = SyncPvTestPlan(Base, nullptr).ArrivalSeconds[2];
	TestTrue(FString::Printf(TEXT("plain m002 at 10.2 s (%.4f)"), Plain2), FMath::IsNearlyEqual(Plain2, 10.2, 1e-6));

	// 1. Already met within a frame: the pure re-time changes nothing, so NO planner call (the plain solve is the preview).
	{
		FSyncPvTestPlanner P;
		P.Paths = { Base };
		const SyncPvTestPV::FResult R = SyncPvTestRun(P, { SyncPvTestSync(2, Plain2 + 0.02) });
		TestEqual(TEXT("met within a frame: no planner call"), P.Calls, 0);
		TestEqual(TEXT("... reported: the plain solve"), R.ReportedCall, 0);
		TestTrue(TEXT("... met"), R.Marks.Num() == 1 && R.Marks[0].Status == SyncPvTestPV::EStatus::Met);
	}

	// 2. Late by 2 s, the planner agrees with the pure search: ONE verify, met.
	{
		FSyncPvTestPlanner P;
		P.Paths = { Base };
		const SyncPvTestPV::FResult R = SyncPvTestRun(P, { SyncPvTestSync(2, Plain2 - 2.0) });
		TestEqual(TEXT("agreeing planner: one verify"), P.Calls, 1);
		TestEqual(TEXT("... counted"), R.PlannerCalls, 1);
		TestEqual(TEXT("... reported: the verify"), R.ReportedCall, 1);
		TestFalse(TEXT("... no correction"), R.bCorrected);
		if (TestTrue(TEXT("... one outcome"), R.Marks.Num() == 1))
		{
			const SyncPvTestPV::FMarkOutcome& O = R.Marks[0];
			TestTrue(TEXT("... met"), O.Status == SyncPvTestPV::EStatus::Met && O.RetimeStatus == TEXT("met"));
			TestTrue(FString::Printf(TEXT("... on the target 8.2 s (%.4f)"), O.ArriveSeconds.Get(0.0)), FMath::Abs(O.ArriveSeconds.Get(0.0) - 8.2) <= GSyncPvTestFrame);
			TestTrue(TEXT("... own pace kept for the card"), FMath::IsNearlyEqual(O.OwnPaceArriveSeconds.Get(0.0), Plain2, 1e-9));
			TestEqual(TEXT("... the card"), O.Message, FString::Printf(TEXT("keeps up with Manny1: arrives %.2f s"), O.ArriveSeconds.Get(0.0)));
		}
		TestTrue(TEXT("... the verify was fed in-memory knobs on the window's legs only"),
			P.Seen.Num() == 1 && P.Seen[0].bLegChanged.Num() == 4 && !P.Seen[0].bLegChanged[0] && !P.Seen[0].bLegChanged[3]
			&& (P.Seen[0].bLegChanged[1] || P.Seen[0].bLegChanged[2]));
	}

	// 3. The verify "switched a clip" (0.5 s at m001 the pure search never saw) and missed by more than a frame: ONE correction from the
	//    verify's path, ONE more verify on it - met. Two planner calls after the plain one: three in all. (0.5 s early, not 2 s: after
	//    the stop at m001 only the leg into m002 can flex, and from rest it cannot win back 2 s.)
	{
		FSyncPvTestPlanner P;
		P.Paths = { Base, SyncPvTestFollower(SyncPvTestCourse(), 0.5) };
		const SyncPvTestPV::FResult R = SyncPvTestRun(P, { SyncPvTestSync(2, Plain2 - 0.5) });
		TestEqual(TEXT("clip switch: verify + correction verify"), P.Calls, 2);
		TestTrue(TEXT("... corrected, reported: the second verify"), R.bCorrected && R.ReportedCall == 2);
		TestTrue(TEXT("... met"), R.Marks.Num() == 1 && R.Marks[0].Status == SyncPvTestPV::EStatus::Met);
		TestTrue(TEXT("... the correction fed faster legs than the first verify"), P.Seen.Num() == 2 && !P.Seen[1].SameAs(P.Seen[0]));
	}

	// 4. The correction's verify moves again (the clip keeps switching): NO third call - the residual is reported in plain words.
	{
		FSyncPvTestPlanner P;
		P.Paths = { Base, SyncPvTestFollower(SyncPvTestCourse(), 0.5), SyncPvTestFollower(SyncPvTestCourse(), 3.0) };
		const SyncPvTestPV::FResult R = SyncPvTestRun(P, { SyncPvTestSync(2, Plain2 - 0.5) });
		TestEqual(TEXT("never a loop: two planner calls at most"), P.Calls, 2);
		TestEqual(TEXT("... counted"), R.PlannerCalls, 2);
		if (TestTrue(TEXT("... one outcome"), R.Marks.Num() == 1))
		{
			// Which way the residual falls depends on how the stub's longer path meets the corrected (authored) times - the property
			// under test is "no third call, the miss said plainly", either way.
			const SyncPvTestPV::FMarkOutcome& O = R.Marks[0];
			const bool bLate = O.Status == SyncPvTestPV::EStatus::Late;
			const double Miss = bLate ? O.LateSeconds : O.EarlySeconds;
			TestTrue(FString::Printf(TEXT("... amber, missed by over a frame (%s %.3f s)"), bLate ? TEXT("late") : TEXT("early"), Miss),
				(bLate || O.Status == SyncPvTestPV::EStatus::Early) && Miss > GSyncPvTestFrame);
			TestEqual(TEXT("... said plainly"), O.Message,
				FString::Printf(TEXT("arrives %.2f s %s at m002: a traversal clip changes at this pace (re-checked once)"), Miss,
					bLate ? TEXT("late") : TEXT("early")));
		}
	}

	// 5. Two synced marks on one take: still one verify for the take (the budget is per take, not per mark).
	{
		FSyncPvTestPlanner P;
		P.Paths = { Base };
		const double Plain1 = SyncPvTestPlan(Base, nullptr).ArrivalSeconds[1];
		const SyncPvTestPV::FResult R = SyncPvTestRun(P, { SyncPvTestSync(2, Plain2 - 1.0), SyncPvTestSync(1, Plain1 - 0.5) });
		TestEqual(TEXT("two syncs: one verify"), P.Calls, 1);
		TestTrue(TEXT("... in mark order, both met"), R.Marks.Num() == 2 && R.Marks[0].Sync.MarkIndex == 1 && R.Marks[1].Sync.MarkIndex == 2
			&& R.Marks[0].Status == SyncPvTestPV::EStatus::Met && R.Marks[1].Status == SyncPvTestPV::EStatus::Met);
	}

	// 6. Early with an elastic beat on the anchor: the slack is handed to the planner as ElasticSlackSeconds (the timing plan's elastic
	//    beats), never as a hold and never as a leg change.
	{
		const SyncPvTestRS::FFollowerSolve Elastic = SyncPvTestFollower({ { 0.0 }, { 1000.0, TEXT(""), 0.001, true }, { 2000.0, TEXT("run") }, { 3000.0 } });
		const double PlainE = SyncPvTestPlan(Elastic, nullptr).ArrivalSeconds[2];
		FSyncPvTestPlanner P;
		P.Paths = { Elastic };
		const SyncPvTestPV::FResult R = SyncPvTestRun(P, { SyncPvTestSync(2, PlainE + 1.5) });
		TestEqual(TEXT("elastic: one verify"), P.Calls, 1);
		TestTrue(FString::Printf(TEXT("... fed 1.5 s of slack at m001 (%.4f)"), P.Seen.Num() ? P.Seen[0].ElasticSlackSeconds[1] : -1.0),
			P.Seen.Num() == 1 && FMath::IsNearlyEqual(P.Seen[0].ElasticSlackSeconds[1], 1.5, 1e-3) && !P.Seen[0].bLegChanged.Contains(true));
		TestTrue(TEXT("... met, the wait on the card"), R.Marks.Num() == 1 && R.Marks[0].Status == SyncPvTestPV::EStatus::Met
			&& FMath::IsNearlyEqual(R.Marks[0].ElasticWaitSeconds, 1.5, 1e-3) && R.Marks[0].Message.Contains(TEXT("waits 1.50 s at m001")));
	}

	// 7. Nothing to re-time: a problem, no leader number - shown, NO planner call.
	{
		FSyncPvTestPlanner P;
		P.Paths = { Base };
		SyncPvTestPV::FMarkSync Broken = SyncPvTestSync(2, Plain2 - 2.0);
		Broken.ProblemCode = TEXT("SYNC_BROKEN");
		Broken.Problem = TEXT("mark m002 arrives with Manny1's m004, but that mark no longer exists in Manny1's take");
		SyncPvTestPV::FMarkSync NoNumber = SyncPvTestSync(1, 0.0);
		NoNumber.LeaderArriveSeconds.Reset();
		NoNumber.Basis.Reset();
		NoNumber.Unavailable = TEXT("Manny1's plan could not be predicted (route: no path), so this mark keeps its own pace");
		const SyncPvTestPV::FResult R = SyncPvTestRun(P, { Broken, NoNumber });
		TestEqual(TEXT("problems: no planner call"), P.Calls, 0);
		TestTrue(TEXT("... broken / refused with their sentences"), R.Marks.Num() == 2
			&& R.Marks[0].Status == SyncPvTestPV::EStatus::Refused && R.Marks[0].Message == NoNumber.Unavailable && !R.Marks[0].TargetSeconds.IsSet()
			&& R.Marks[1].Status == SyncPvTestPV::EStatus::Broken && R.Marks[1].Message == Broken.Problem && R.Marks[1].RetimeStatus.IsEmpty());
	}

	// 8. Leader take not the one playing (doc 94 5.5): re-timed against that take anyway, amber, the re-time's verdict kept.
	{
		FSyncPvTestPlanner P;
		P.Paths = { Base };
		SyncPvTestPV::FMarkSync S = SyncPvTestSync(2, Plain2 - 2.0);
		S.bLeaderNotPlaying = true;
		const SyncPvTestPV::FResult R = SyncPvTestRun(P, { S });
		TestEqual(TEXT("not playing: still one verify"), P.Calls, 1);
		TestTrue(TEXT("... status not_playing, retime met"), R.Marks.Num() == 1 && R.Marks[0].Status == SyncPvTestPV::EStatus::NotPlaying
			&& R.Marks[0].RetimeStatus == TEXT("met"));
		TestTrue(TEXT("... the note leads the card"), R.Marks.Num() == 1 && R.Marks[0].Message.StartsWith(
			TEXT("follows Manny1's take rt_1a2b3c4d, which is not the one playing - its times are from that take; keeps up with Manny1")));
	}
	return true;
}

// ---- the JSON ------------------------------------------------------------------------------------------------------------------

ROUTE_SYNC_PREVIEW_TEST(FTheatreRouteSyncPreviewJsonTest, "PreviewJson")
bool FTheatreRouteSyncPreviewJsonTest::RunTest(const FString&)
{
	// In: the payload's per-mark sync (theatre_py _route_sync_preview.payload_one), null on unsynced marks.
	auto Mark = [](const TCHAR* Name, const TSharedPtr<FJsonObject>& Sync)
	{
		const TSharedRef<FJsonObject> M = MakeShared<FJsonObject>();
		M->SetStringField(TEXT("name"), Name);
		if (Sync.IsValid())
		{
			M->SetObjectField(TEXT("sync"), Sync);
		}
		else
		{
			M->SetField(TEXT("sync"), MakeShared<FJsonValueNull>());
		}
		return TSharedPtr<FJsonValue>(MakeShared<FJsonValueObject>(M));
	};
	const TSharedRef<FJsonObject> In = MakeShared<FJsonObject>();
	In->SetStringField(TEXT("leader_character"), TEXT("Manny1"));
	In->SetStringField(TEXT("leader_take_path"), TEXT("/world/sc_02/takes/manny1_1_ab12cd34/rt_1a2b3c4d"));
	In->SetStringField(TEXT("leader_mark"), TEXT("m004"));
	In->SetNumberField(TEXT("offset_seconds"), 0.5);
	In->SetNumberField(TEXT("leader_arrive_seconds"), 3.2);
	In->SetStringField(TEXT("basis"), TEXT("recorded"));
	In->SetBoolField(TEXT("leader_not_playing"), false);
	In->SetField(TEXT("problem_code"), MakeShared<FJsonValueNull>());
	In->SetField(TEXT("problem"), MakeShared<FJsonValueNull>());
	In->SetField(TEXT("unavailable"), MakeShared<FJsonValueNull>());
	const TArray<TSharedPtr<FJsonValue>> Marks = { Mark(TEXT("m001"), nullptr), Mark(TEXT("m002"), nullptr), Mark(TEXT("m005"), In) };
	TArray<SyncPvTestPV::FMarkSync> Syncs;
	FString Error;
	if (!TestTrue(TEXT("parses"), SyncPvTestPV::ParseMarkSyncs(Marks, Syncs, Error) && Syncs.Num() == 1))
	{
		return false;
	}
	const SyncPvTestPV::FMarkSync& S = Syncs[0];
	TestTrue(TEXT("index / name from the mark"), S.MarkIndex == 2 && S.MarkName == TEXT("m005"));
	TestTrue(TEXT("leader fields"), S.LeaderCharacter == TEXT("Manny1") && S.LeaderMark == TEXT("m004") && S.OffsetSeconds == 0.5
		&& S.LeaderArriveSeconds.IsSet() && S.LeaderArriveSeconds.GetValue() == 3.2 && S.Basis == TEXT("recorded") && !S.bLeaderNotPlaying
		&& S.Problem.IsEmpty() && S.Unavailable.IsEmpty());
	{
		const TSharedRef<FJsonObject> M = MakeShared<FJsonObject>();
		M->SetNumberField(TEXT("sync"), 1.0);
		TArray<TSharedPtr<FJsonValue>> One;
		One.Add(MakeShared<FJsonValueObject>(M));
		TArray<SyncPvTestPV::FMarkSync> Unused;
		TestFalse(TEXT("a sync that is not an object is refused"), SyncPvTestPV::ParseMarkSyncs(One, Unused, Error));
	}

	// Out: marks[i].sync - every key, nulls where unknown.
	SyncPvTestPV::FMarkOutcome Late;
	Late.Sync = S;
	Late.Status = SyncPvTestPV::EStatus::Late;
	Late.RetimeStatus = TEXT("late");
	Late.TargetSeconds = 3.7;
	Late.ArriveSeconds = 4.1;
	Late.OwnPaceArriveSeconds = 5.0;
	Late.LateSeconds = 0.4;
	Late.Message = TEXT("0.40 s late at m005 even at a sprint");
	const TSharedRef<FJsonObject> J = SyncPvTestPV::OutcomeToJson(Late);
	const TArray<FString> Keys = { TEXT("status"), TEXT("retime_status"), TEXT("message"), TEXT("target_seconds"), TEXT("basis"), TEXT("late_seconds"),
		TEXT("early_seconds"), TEXT("arrive_seconds"), TEXT("own_pace_arrive_seconds"), TEXT("elastic_wait_seconds"), TEXT("leader_character"),
		TEXT("leader_take_path"), TEXT("leader_mark"), TEXT("offset_seconds"), TEXT("leader_arrive_seconds"), TEXT("problem_code") };
	for (const FString& Key : Keys)
	{
		TestTrue(FString::Printf(TEXT("key %s present"), *Key), J->HasField(Key));
	}
	TestEqual(TEXT("exactly those keys"), J->Values.Num(), Keys.Num());
	TestEqual(TEXT("status"), SyncPvTestStr(J, TEXT("status")), FString(TEXT("late")));
	TestEqual(TEXT("retime_status"), SyncPvTestStr(J, TEXT("retime_status")), FString(TEXT("late")));
	TestEqual(TEXT("basis"), SyncPvTestStr(J, TEXT("basis")), FString(TEXT("recorded")));
	TestEqual(TEXT("message"), SyncPvTestStr(J, TEXT("message")), Late.Message);
	TestEqual(TEXT("target_seconds"), J->GetNumberField(TEXT("target_seconds")), 3.7);
	TestEqual(TEXT("late_seconds"), J->GetNumberField(TEXT("late_seconds")), 0.4);
	TestEqual(TEXT("early_seconds"), J->GetNumberField(TEXT("early_seconds")), 0.0);
	TestEqual(TEXT("leader_arrive_seconds"), J->GetNumberField(TEXT("leader_arrive_seconds")), 3.2);
	TestEqual(TEXT("offset_seconds"), J->GetNumberField(TEXT("offset_seconds")), 0.5);
	TestTrue(TEXT("problem_code null"), SyncPvTestIsNull(J, TEXT("problem_code")));

	SyncPvTestPV::FMarkOutcome Broken;
	Broken.Sync = S;
	Broken.Sync.LeaderArriveSeconds.Reset();
	Broken.Sync.Basis.Reset();
	Broken.Sync.ProblemCode = TEXT("SYNC_BROKEN");
	Broken.Status = SyncPvTestPV::EStatus::Broken;
	Broken.Message = TEXT("... that mark no longer exists ...");
	const TSharedRef<FJsonObject> JB = SyncPvTestPV::OutcomeToJson(Broken);
	TestEqual(TEXT("broken: status"), SyncPvTestStr(JB, TEXT("status")), FString(TEXT("broken")));
	TestTrue(TEXT("broken: unknowns are null, never 0"), SyncPvTestIsNull(JB, TEXT("retime_status")) && SyncPvTestIsNull(JB, TEXT("target_seconds"))
		&& SyncPvTestIsNull(JB, TEXT("basis")) && SyncPvTestIsNull(JB, TEXT("arrive_seconds")) && SyncPvTestIsNull(JB, TEXT("leader_arrive_seconds")));
	TestEqual(TEXT("broken: the code"), SyncPvTestStr(JB, TEXT("problem_code")), FString(TEXT("SYNC_BROKEN")));

	// The status vocabulary (the tray's S5 matches on these strings).
	TestEqual(TEXT("vocabulary"), FString(SyncPvTestPV::LexToString(SyncPvTestPV::EStatus::Met)) + TEXT(",")
		+ SyncPvTestPV::LexToString(SyncPvTestPV::EStatus::Late) + TEXT(",") + SyncPvTestPV::LexToString(SyncPvTestPV::EStatus::Early) + TEXT(",")
		+ SyncPvTestPV::LexToString(SyncPvTestPV::EStatus::Refused) + TEXT(",") + SyncPvTestPV::LexToString(SyncPvTestPV::EStatus::NotPlaying) + TEXT(",")
		+ SyncPvTestPV::LexToString(SyncPvTestPV::EStatus::Broken), FString(TEXT("met,late,early,refused,not_playing,broken")));

	// The summary block.
	SyncPvTestPV::FResult Result;
	Result.Marks = { Late };
	Result.PlannerCalls = 2;
	Result.PureSolveCalls = 40;
	Result.bCorrected = true;
	SyncPvTestPV::FLeaderStats Leaders;
	Leaders.LeaderPreviewMs = 312.0;
	Leaders.LeaderPreviews = 1;
	const TSharedRef<FJsonObject> Sum = SyncPvTestPV::SummaryToJson(Result, Leaders, 820.0);
	TestTrue(TEXT("summary"), Sum->GetNumberField(TEXT("synced_marks")) == 1.0 && Sum->GetNumberField(TEXT("planner_calls")) == 2.0
		&& Sum->GetBoolField(TEXT("corrected")) && Sum->GetNumberField(TEXT("retime_ms")) == 820.0 && Sum->GetNumberField(TEXT("leader_preview_ms")) == 312.0
		&& Sum->GetNumberField(TEXT("leader_previews")) == 1.0 && Sum->GetNumberField(TEXT("leader_cache_hits")) == 0.0 && Sum->HasField(TEXT("notes")));
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	const TSharedRef<FJsonObject> Stats = MakeShared<FJsonObject>();
	Stats->SetNumberField(TEXT("leader_preview_ms"), 12.5);
	Stats->SetNumberField(TEXT("leader_previews"), 2);
	Stats->SetNumberField(TEXT("leader_cache_hits"), 1);
	Root->SetObjectField(TEXT("sync_stats"), Stats);
	SyncPvTestPV::FLeaderStats Parsed;
	SyncPvTestPV::ParseLeaderStats(Root, Parsed);
	TestTrue(TEXT("sync_stats parse"), Parsed.LeaderPreviewMs == 12.5 && Parsed.LeaderPreviews == 2 && Parsed.LeaderCacheHits == 1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
