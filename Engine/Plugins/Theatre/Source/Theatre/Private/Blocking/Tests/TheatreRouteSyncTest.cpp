// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreGenAnimSolver.h"
#include "Blocking/TheatreRouteSync.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Tests for the PURE "Arrive with" re-time (doc 94 slice S3, TheatreRouteSync; lead 2026-10-23): only the follower adapts, never faked
 *  timing; early -> an elastic beat on the anchor, else slower but never below a natural walk, else amber (no automatic wait); late ->
 *  faster within its gaits (explicit gait inside its own band, auto up to a natural sprint), else amber "... late at m002 even at a
 *  sprint"; authored travel never flexes; the sped-up gait carries on after a synced PASS (the one carry rule). No world: every course
 *  is a straight line solved by TheatreGenAnimSolver::Solve with the test gait table of the other solver tests:
 *    walk 200 cm/s (accel 500 / decel 100), run 500 (700 / 300), sprint 700 (450 / 500); run from 350, sprint from 600.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Sync; Quit"
 */

#define ROUTE_SYNC_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Theatre.Route.Sync." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
	// No using-directive: anonymous namespaces merge across a unity blob. Every helper carries the SyncTest prefix.
	namespace SyncTestGS = TheatreGenAnimSolver;
	namespace SyncTestRS = TheatreRouteSync;

	constexpr double GSyncTestFrame = 1.0 / 24.0;

	struct FSyncTestMark
	{
		double X = 0.0;
		const TCHAR* Gait = TEXT("");
		double HoldSeconds = 0.0;
		double TravelSeconds = -1.0;
		bool bElastic = false;
	};

	SyncTestGS::FSolveParams SyncTestParams()
	{
		SyncTestGS::FSolveParams Params;
		Params.Gaits.Rows[0] = { TEXT("walk"), 200.0, 500.0, 100.0 };
		Params.Gaits.Rows[1] = { TEXT("run"), 500.0, 700.0, 300.0 };
		Params.Gaits.Rows[2] = { TEXT("sprint"), 700.0, 450.0, 500.0 };
		Params.Gaits.RunFromCmS = 350.0;
		Params.Gaits.SprintFromCmS = 600.0;
		Params.TurnRateDegS = 120.0;
		Params.CornerSettings = TheatreNavCornerRounding::FSettings();
		Params.CornerSettings.MinRadiusCm = 50.0f;
		Params.CornerSettings.LatAccelCmS2 = 600.0f;
		Params.bAutoGaitCarriesThroughPass = true; // a Route solve (route-baker/11)
		Params.bTimedLegMayCruiseBelowCarryIn = true; // ... and route-baker/12 (TheatreGenAnimSolveWorld sets both on every Route solve)
		return Params;
	}

	/** Marks on a straight line along X (identity path: every mark is its own pathed point), named m000, m001, ... */
	SyncTestRS::FFollowerSolve SyncTestFollower(const TArray<FSyncTestMark>& In)
	{
		SyncTestRS::FFollowerSolve F;
		F.Params = SyncTestParams();
		for (int32 I = 0; I < In.Num(); ++I)
		{
			SyncTestGS::FMarkInput M;
			M.LocationUE = FVector(In[I].X, 0.0, 0.0);
			M.GaitName = In[I].Gait;
			M.HoldSeconds = In[I].HoldSeconds;
			M.TravelSeconds = In[I].TravelSeconds;
			F.Marks.Add(M);
			F.MarkWaypointIndex.Add(F.PathedPoints.Add(M.LocationUE));
			F.MarkHasElasticBeat.Add(In[I].bElastic);
			F.MarkNames.Add(FString::Printf(TEXT("m%03d"), I));
		}
		return F;
	}

	SyncTestGS::FSolveResult SyncTestSolve(const SyncTestRS::FFollowerSolve& F, const TArray<SyncTestGS::FMarkInput>& Marks)
	{
		return SyncTestGS::Solve(Marks, F.PathedPoints, F.MarkWaypointIndex, TConstArrayView<float>(), F.Params);
	}

	double SyncTestArrival(const SyncTestRS::FFollowerSolve& F, int32 Mark)
	{
		return SyncTestSolve(F, F.Marks).Marks[Mark].ArrivalTimeSec;
	}

	SyncTestRS::FSyncRequest SyncTestRequest(int32 Mark, double Target, const TCHAR* Leader = TEXT("Manny1"))
	{
		SyncTestRS::FSyncRequest R;
		R.MarkIndex = Mark;
		R.TargetArrivalSeconds = Target;
		R.LeaderName = Leader;
		return R;
	}

	SyncTestRS::FRetimeResult SyncTestRetime(const SyncTestRS::FFollowerSolve& F, const TArray<SyncTestRS::FSyncRequest>& Requests,
		const TCHAR* FollowerName = TEXT(""))
	{
		SyncTestRS::FSyncOptions Options;
		Options.Fps = 24.0;
		Options.FollowerName = FollowerName;
		return SyncTestRS::RetimeForSyncs(F, Requests, Options);
	}

	/** Every changed leg of every outcome was solved inside its gait's band, its time met (the "never fake timing" contract). */
	bool SyncTestAllLegsHonest(const SyncTestRS::FRetimeResult& R, const SyncTestGS::FGaitTable& Gaits, FString& OutWhy)
	{
		for (const SyncTestRS::FSyncOutcome& O : R.Syncs)
		{
			for (const SyncTestRS::FLegKnob& K : O.Legs)
			{
				if (!K.bChanged)
				{
					continue;
				}
				const SyncTestGS::FLegResult& L = R.Solved.Legs[K.MarkIndex];
				double Floor = 0.0;
				double Ceiling = 0.0;
				SyncTestRS::GaitSpeedLimits(Gaits, L.GaitIndex, Floor, Ceiling);
				const bool bOk = !L.bOutsideGaitBand && L.CruiseCmS >= Floor - SyncTestRS::GLimitToleranceCmS
					&& L.CruiseCmS <= Ceiling + SyncTestRS::GLimitToleranceCmS && FMath::Abs(L.TravelSecondsSolved - K.TravelSeconds) <= 0.003
					&& Gaits.ParseGaitName(K.GaitName) == L.GaitIndex;
				if (!bOk)
				{
					OutWhy = FString::Printf(TEXT("leg %d: gait %d at %.1f cm/s, %.4f s for %.4f s fed"), K.MarkIndex, L.GaitIndex, L.CruiseCmS,
						L.TravelSecondsSolved, K.TravelSeconds);
					return false;
				}
			}
		}
		return true;
	}

	/** START 0 -> m001 1000 -> m002 2000 -> m003 3000 (GOAL); gaits per leg. Plain all-auto: m001 5.2 s, m002 10.2 s, GOAL 16.2 s. */
	TArray<FSyncTestMark> SyncTestCourse(const TCHAR* Gait1 = TEXT(""), const TCHAR* Gait2 = TEXT(""), double Spacing = 1000.0)
	{
		return { { 0.0 }, { Spacing, Gait1 }, { 2.0 * Spacing, Gait2 }, { 3.0 * Spacing } };
	}
}

// ---- the window and the limits -------------------------------------------------------------------------------------------------

ROUTE_SYNC_TEST(FTheatreRouteSyncWindowTest, "Window")
bool FTheatreRouteSyncWindowTest::RunTest(const FString&)
{
	// START, m001 PASS, m002 STOP (hold), m003 PASS, m004 PASS, m005 GOAL.
	const SyncTestRS::FFollowerSolve F = SyncTestFollower({ { 0.0 }, { 1000.0 }, { 2000.0, TEXT(""), 1.0 }, { 3000.0 }, { 4000.0 }, { 5000.0 } });
	const TArray<int32> None;
	TestEqual(TEXT("m005's window starts at the STOP m002"), SyncTestRS::FindWindowAnchor(F.Marks, 5, None), 2);
	TestEqual(TEXT("m004's too"), SyncTestRS::FindWindowAnchor(F.Marks, 4, None), 2);
	TestEqual(TEXT("m002 (the STOP itself) starts at START"), SyncTestRS::FindWindowAnchor(F.Marks, 2, None), 0);
	TestEqual(TEXT("m001 starts at START"), SyncTestRS::FindWindowAnchor(F.Marks, 1, None), 0);
	TestEqual(TEXT("an earlier synced PASS m003 is the anchor for m005"), SyncTestRS::FindWindowAnchor(F.Marks, 5, { 3 }), 3);
	TestEqual(TEXT("... and for m004"), SyncTestRS::FindWindowAnchor(F.Marks, 4, { 3 }), 3);
	TestEqual(TEXT("a synced mark AFTER it is not"), SyncTestRS::FindWindowAnchor(F.Marks, 4, { 5 }), 2);
	TestEqual(TEXT("START has no window"), SyncTestRS::FindWindowAnchor(F.Marks, 0, None), INDEX_NONE);
	TestEqual(TEXT("past the GOAL: none"), SyncTestRS::FindWindowAnchor(F.Marks, 6, None), INDEX_NONE);

	// A turn alone makes a STOP too (ClassifyMarkKind).
	SyncTestRS::FFollowerSolve Turned = SyncTestFollower({ { 0.0 }, { 1000.0 }, { 2000.0 }, { 3000.0 } });
	Turned.Marks[1].TurnDeltaDeg = 90.0;
	TestEqual(TEXT("a turn-only STOP anchors"), SyncTestRS::FindWindowAnchor(Turned.Marks, 2, None), 1);

	// The bands: walk [natural walk, run edge - 1], run [run edge, sprint edge - 1], sprint [sprint edge, natural sprint].
	double Lo = 0.0;
	double Hi = 0.0;
	SyncTestRS::GaitSpeedLimits(F.Params.Gaits, 0, Lo, Hi);
	TestTrue(FString::Printf(TEXT("walk: 200 .. 349 (%.1f .. %.1f)"), Lo, Hi), Lo == 200.0 && Hi == 349.0);
	SyncTestRS::GaitSpeedLimits(F.Params.Gaits, 1, Lo, Hi);
	TestTrue(FString::Printf(TEXT("run: 350 .. 599 (%.1f .. %.1f)"), Lo, Hi), Lo == 350.0 && Hi == 599.0);
	SyncTestRS::GaitSpeedLimits(F.Params.Gaits, 2, Lo, Hi);
	TestTrue(FString::Printf(TEXT("sprint: 600 .. 700, never the 1.4x line (%.1f .. %.1f)"), Lo, Hi), Lo == 600.0 && Hi == 700.0);
	return true;
}

ROUTE_SYNC_TEST(FTheatreRouteSyncMetWithinFrameTest, "MetWithinFrameIsUntouched")
bool FTheatreRouteSyncMetWithinFrameTest::RunTest(const FString&)
{
	const SyncTestRS::FFollowerSolve F = SyncTestFollower(SyncTestCourse());
	const SyncTestGS::FSolveResult Plain = SyncTestSolve(F, F.Marks);
	const double A = Plain.Marks[2].ArrivalTimeSec;
	for (const double Off : { 0.03, -0.04, 0.0 })
	{
		const SyncTestRS::FRetimeResult R = SyncTestRetime(F, { SyncTestRequest(2, A + Off) });
		if (!TestTrue(TEXT("solved"), R.bOk && R.Syncs.Num() == 1))
		{
			return false;
		}
		const SyncTestRS::FSyncOutcome& O = R.Syncs[0];
		TestTrue(FString::Printf(TEXT("%+.2f s off: met"), Off), O.Status == SyncTestRS::ESyncStatus::Met);
		TestEqual(TEXT("no leg touched"), O.Legs.Num(), 0);
		TestEqual(TEXT("no elastic slack"), O.ElasticSlackSeconds, 0.0);
		bool bSameMarks = R.Marks.Num() == F.Marks.Num();
		for (int32 I = 0; bSameMarks && I < F.Marks.Num(); ++I)
		{
			bSameMarks = R.Marks[I].TravelSeconds == F.Marks[I].TravelSeconds && R.Marks[I].GaitName == F.Marks[I].GaitName
				&& R.Marks[I].HoldSeconds == F.Marks[I].HoldSeconds;
		}
		TestTrue(TEXT("the marks are the authored ones"), bSameMarks);
		bool bSameTimes = R.Solved.Marks.Num() == Plain.Marks.Num();
		for (int32 I = 0; bSameTimes && I < Plain.Marks.Num(); ++I)
		{
			bSameTimes = R.Solved.Marks[I].ArrivalTimeSec == Plain.Marks[I].ArrivalTimeSec && R.Solved.Marks[I].DepartureTimeSec == Plain.Marks[I].DepartureTimeSec;
		}
		TestTrue(TEXT("solved bit for bit as today"), bSameTimes);
		TestEqual(TEXT("one solve: the plain one"), R.SolveCalls, 1);
		TestEqual(TEXT("the card"), O.Message, FString::Printf(TEXT("keeps up with Manny1: arrives %.2f s"), A));
	}
	return true;
}

// ---- late ----------------------------------------------------------------------------------------------------------------------

ROUTE_SYNC_TEST(FTheatreRouteSyncLateSpeedsUpTest, "LateSpeedsUp")
bool FTheatreRouteSyncLateSpeedsUpTest::RunTest(const FString&)
{
	const SyncTestRS::FFollowerSolve F = SyncTestFollower(SyncTestCourse());
	const double Plain2 = SyncTestArrival(F, 2);
	TestTrue(FString::Printf(TEXT("plain m002 at 10.2 s (%.4f)"), Plain2), FMath::IsNearlyEqual(Plain2, 10.2, 1e-6));

	// 2 s behind: a faster walk does it.
	const SyncTestRS::FRetimeResult R = SyncTestRetime(F, { SyncTestRequest(2, Plain2 - 2.0) });
	if (!TestTrue(TEXT("solved"), R.bOk && R.Syncs.Num() == 1))
	{
		return false;
	}
	const SyncTestRS::FSyncOutcome& O = R.Syncs[0];
	TestTrue(TEXT("met"), O.Status == SyncTestRS::ESyncStatus::Met);
	TestTrue(FString::Printf(TEXT("arrives within a frame of 8.2 s (%.4f)"), O.ArrivalSeconds), FMath::Abs(O.ArrivalSeconds - 8.2) <= GSyncTestFrame);
	TestEqual(TEXT("the window is START -> m002"), O.AnchorMarkIndex, 0);
	TestEqual(TEXT("two flexible legs"), O.Legs.Num(), 2);
	for (const SyncTestRS::FLegKnob& K : O.Legs)
	{
		TestTrue(FString::Printf(TEXT("leg %d is fed a shorter time (%.3f < %.3f)"), K.MarkIndex, K.TravelSeconds, K.PlainTravelSeconds),
			K.bChanged && K.TravelSeconds < K.PlainTravelSeconds);
		TestTrue(FString::Printf(TEXT("leg %d walks faster than 200 (%.1f)"), K.MarkIndex, K.CruiseCmS), K.CruiseCmS > 200.0 + 1.0);
	}
	FString Why;
	TestTrue(TEXT("every leg honest (in band, time met)"), SyncTestAllLegsHonest(R, F.Params.Gaits, Why));
	if (!Why.IsEmpty())
	{
		AddError(Why);
	}
	TestTrue(TEXT("the leg after the window is untouched"), R.Marks[3].TravelSeconds < 0.0 && R.Marks[3].GaitName.IsEmpty());

	// 5 s behind: past the walk's band - the legs stage up to a run (the lowest gait that walks the time).
	const SyncTestRS::FRetimeResult Big = SyncTestRetime(F, { SyncTestRequest(2, Plain2 - 5.0) });
	if (TestTrue(TEXT("solved (5 s)"), Big.bOk && Big.Syncs.Num() == 1))
	{
		TestTrue(TEXT("5 s: met"), Big.Syncs[0].Status == SyncTestRS::ESyncStatus::Met);
		TestTrue(TEXT("5 s: both legs run"), Big.Solved.Legs[1].GaitIndex == 1 && Big.Solved.Legs[2].GaitIndex == 1);
		TestTrue(TEXT("5 s: fed as an explicit run"), Big.Marks[1].GaitName == TEXT("run") && Big.Marks[2].GaitName == TEXT("run"));
		FString BigWhy;
		TestTrue(TEXT("5 s: every leg honest"), SyncTestAllLegsHonest(Big, F.Params.Gaits, BigWhy));
		if (!BigWhy.IsEmpty())
		{
			AddError(BigWhy);
		}
	}
	return true;
}

ROUTE_SYNC_TEST(FTheatreRouteSyncCarryTest, "SpedUpGaitCarriesOn")
bool FTheatreRouteSyncCarryTest::RunTest(const FString&)
{
	// Lead 9.4 "agree": the gait B was sped up to carries on past the synced PASS m002 - through the ONE carry rule, inside the solver.
	const SyncTestRS::FFollowerSolve F = SyncTestFollower(SyncTestCourse());
	const SyncTestRS::FRetimeResult R = SyncTestRetime(F, { SyncTestRequest(2, SyncTestArrival(F, 2) - 5.0) });
	if (!TestTrue(TEXT("solved"), R.bOk && R.Syncs.Num() == 1 && R.Syncs[0].Status == SyncTestRS::ESyncStatus::Met))
	{
		return false;
	}
	TestTrue(TEXT("the leg into m002 runs"), R.Solved.Legs[2].GaitIndex == 1);
	TestTrue(TEXT("the leg out of m002 is still blank auto (not touched by the sync)"), R.Marks[3].TravelSeconds < 0.0 && R.Marks[3].GaitName.IsEmpty());
	TestTrue(TEXT("... and carries the run at its natural 500"), R.Solved.Legs[3].bGaitCarried && R.Solved.Legs[3].GaitIndex == 1
		&& FMath::IsNearlyEqual(R.Solved.Legs[3].CruiseCmS, 500.0, 1e-6));

	// The same course with the carry rule off would walk out of m002: the carry is the rule's, not the sync's.
	SyncTestRS::FFollowerSolve Off = F;
	Off.Params.bAutoGaitCarriesThroughPass = false;
	const SyncTestRS::FRetimeResult ROff = SyncTestRetime(Off, { SyncTestRequest(2, SyncTestArrival(Off, 2) - 5.0) });
	TestTrue(TEXT("rule off: the leg out of m002 walks"), ROff.bOk && ROff.Solved.Legs[3].GaitIndex == 0 && !ROff.Solved.Legs[3].bGaitCarried);
	return true;
}

ROUTE_SYNC_TEST(FTheatreRouteSyncLateEvenAtSprintTest, "LateEvenAtSprint")
bool FTheatreRouteSyncLateEvenAtSprintTest::RunTest(const FString&)
{
	// 30 m legs: a natural sprint is each leg's fastest (over 10 m, run at 599 with its better accel beats it - see LateSpeedsUp).
	const SyncTestRS::FFollowerSolve F = SyncTestFollower(SyncTestCourse(TEXT(""), TEXT(""), 3000.0));
	const double Target = SyncTestArrival(F, 2) - 100.0;

	// The reference: both legs at a natural sprint.
	TArray<SyncTestGS::FMarkInput> Sprint = F.Marks;
	Sprint[1].GaitName = TEXT("sprint");
	Sprint[2].GaitName = TEXT("sprint");
	const double AtSprint = SyncTestSolve(F, Sprint).Marks[2].ArrivalTimeSec;

	const SyncTestRS::FRetimeResult R = SyncTestRetime(F, { SyncTestRequest(2, Target) }, TEXT("Manny2"));
	if (!TestTrue(TEXT("solved"), R.bOk && R.Syncs.Num() == 1))
	{
		return false;
	}
	const SyncTestRS::FSyncOutcome& O = R.Syncs[0];
	TestTrue(TEXT("late"), O.Status == SyncTestRS::ESyncStatus::Late);
	TestTrue(FString::Printf(TEXT("the shortfall is what a natural sprint leaves (%.4f vs %.4f)"), O.LateSeconds, AtSprint - Target),
		FMath::Abs(O.LateSeconds - (AtSprint - Target)) <= 0.01);
	TestTrue(TEXT("every leg at its limit"), O.bAllLegsAtLimit);
	for (const SyncTestRS::FLegKnob& K : O.Legs)
	{
		TestTrue(FString::Printf(TEXT("leg %d sprints at 700, never faster (%.2f)"), K.MarkIndex, K.CruiseCmS),
			K.GaitIndex == 2 && K.CruiseCmS <= 700.0 + SyncTestRS::GLimitToleranceCmS && K.CruiseCmS >= 700.0 - SyncTestRS::GLimitToleranceCmS);
	}
	TestEqual(TEXT("the card names the shortfall"), O.Message, FString::Printf(TEXT("Manny2 is %.2f s late at m002 even at a sprint"), O.LateSeconds));
	TestEqual(TEXT("the follower's own card"), SyncTestRS::DescribeOutcome(O, FString()), FString::Printf(TEXT("%.2f s late at m002 even at a sprint"), O.LateSeconds));
	TestEqual(TEXT("status word"), FString(SyncTestRS::LexToString(O.Status)), FString(TEXT("late")));
	return true;
}

ROUTE_SYNC_TEST(FTheatreRouteSyncExplicitGaitTest, "ExplicitGaitStaysInBand")
bool FTheatreRouteSyncExplicitGaitTest::RunTest(const FString&)
{
	// Explicit run: capped below sprint's edge (599), never driven off its band ("hit the time, warn" is never used by a sync).
	{
		const SyncTestRS::FFollowerSolve F = SyncTestFollower(SyncTestCourse(TEXT("run"), TEXT("run")));
		const SyncTestRS::FRetimeResult R = SyncTestRetime(F, { SyncTestRequest(2, SyncTestArrival(F, 2) - 1.0) });
		if (!TestTrue(TEXT("run: solved"), R.bOk && R.Syncs.Num() == 1))
		{
			return false;
		}
		const SyncTestRS::FSyncOutcome& O = R.Syncs[0];
		TestTrue(TEXT("run: late"), O.Status == SyncTestRS::ESyncStatus::Late);
		for (const SyncTestRS::FLegKnob& K : O.Legs)
		{
			TestTrue(FString::Printf(TEXT("run: leg %d still a run, under 600 (%.1f)"), K.MarkIndex, K.CruiseCmS),
				K.GaitIndex == 1 && K.CruiseCmS <= 599.0 + SyncTestRS::GLimitToleranceCmS && !R.Solved.Legs[K.MarkIndex].bOutsideGaitBand);
			TestTrue(TEXT("run: fed as run"), !K.bChanged || K.GaitName == TEXT("run"));
		}
		TestTrue(TEXT("run: the card says run"), O.Message.EndsWith(TEXT("even at a run")));
	}
	// Explicit walk: capped below run's edge (349).
	{
		const SyncTestRS::FFollowerSolve F = SyncTestFollower(SyncTestCourse(TEXT("walk"), TEXT("walk")));
		const SyncTestRS::FRetimeResult R = SyncTestRetime(F, { SyncTestRequest(2, SyncTestArrival(F, 2) - 5.0) });
		if (!TestTrue(TEXT("walk: solved"), R.bOk && R.Syncs.Num() == 1))
		{
			return false;
		}
		const SyncTestRS::FSyncOutcome& O = R.Syncs[0];
		TestTrue(TEXT("walk: late"), O.Status == SyncTestRS::ESyncStatus::Late);
		for (const SyncTestRS::FLegKnob& K : O.Legs)
		{
			TestTrue(FString::Printf(TEXT("walk: leg %d still a walk, under 350 (%.1f)"), K.MarkIndex, K.CruiseCmS),
				K.GaitIndex == 0 && K.CruiseCmS <= 349.0 + SyncTestRS::GLimitToleranceCmS);
		}
		TestTrue(TEXT("walk: the card says walk"), O.Message.EndsWith(TEXT("even at a walk")));
	}
	// Explicit walk, early: it may not walk slower than a natural walk - amber, nothing changed.
	{
		const SyncTestRS::FFollowerSolve F = SyncTestFollower(SyncTestCourse(TEXT("walk"), TEXT("walk")));
		const double Plain = SyncTestArrival(F, 2);
		const SyncTestRS::FRetimeResult R = SyncTestRetime(F, { SyncTestRequest(2, Plain + 2.0) });
		if (TestTrue(TEXT("walk early: solved"), R.bOk && R.Syncs.Num() == 1))
		{
			const SyncTestRS::FSyncOutcome& O = R.Syncs[0];
			TestTrue(TEXT("walk early: early"), O.Status == SyncTestRS::ESyncStatus::Early);
			TestTrue(FString::Printf(TEXT("walk early: 2 s early (%.4f)"), O.EarlySeconds), FMath::IsNearlyEqual(O.EarlySeconds, 2.0, 1e-3));
			TestEqual(TEXT("walk early: the card"), O.Message, FString(TEXT("2.00 s early at m002 even at a walk - nowhere to wait")));
			TestTrue(TEXT("walk early: no leg changed"), !O.Legs.ContainsByPredicate([](const SyncTestRS::FLegKnob& K) { return K.bChanged; }));
		}
	}
	return true;
}

ROUTE_SYNC_TEST(FTheatreRouteSyncAuthoredTravelTest, "AuthoredTravelNeverFlexed")
bool FTheatreRouteSyncAuthoredTravelTest::RunTest(const FString&)
{
	// m001 has an authored 6 s (the director's word); only the blank leg into m002 flexes.
	{
		TArray<FSyncTestMark> Course = SyncTestCourse();
		Course[1].TravelSeconds = 6.0;
		const SyncTestRS::FFollowerSolve F = SyncTestFollower(Course);
		const SyncTestRS::FRetimeResult R = SyncTestRetime(F, { SyncTestRequest(2, SyncTestArrival(F, 2) - 1.0) });
		if (!TestTrue(TEXT("solved"), R.bOk && R.Syncs.Num() == 1))
		{
			return false;
		}
		TestTrue(TEXT("met"), R.Syncs[0].Status == SyncTestRS::ESyncStatus::Met);
		TestTrue(TEXT("the authored 6 s is untouched"), R.Marks[1].TravelSeconds == 6.0 && R.Marks[1].GaitName.IsEmpty());
		TestTrue(TEXT("only the blank leg flexed"), R.Syncs[0].Legs.Num() == 1 && R.Syncs[0].Legs[0].MarkIndex == 2 && R.Syncs[0].Legs[0].bChanged);
		TestTrue(TEXT("m001 still arrives at 6 s"), FMath::IsNearlyEqual(R.Solved.Marks[1].ArrivalTimeSec, 6.0, 0.002));
	}
	// Every leg into m002 authored: nothing can flex - amber, said plainly.
	{
		TArray<FSyncTestMark> Course = SyncTestCourse();
		Course[1].TravelSeconds = 6.0;
		Course[2].TravelSeconds = 5.0;
		const SyncTestRS::FFollowerSolve F = SyncTestFollower(Course);
		const SyncTestRS::FRetimeResult R = SyncTestRetime(F, { SyncTestRequest(2, 10.0) });
		if (!TestTrue(TEXT("all authored: solved"), R.bOk && R.Syncs.Num() == 1))
		{
			return false;
		}
		const SyncTestRS::FSyncOutcome& O = R.Syncs[0];
		TestTrue(TEXT("all authored: late"), O.Status == SyncTestRS::ESyncStatus::Late);
		TestTrue(TEXT("all authored: nothing flexible"), O.bNoFlexibleLeg && O.Legs.Num() == 0);
		TestEqual(TEXT("all authored: the card"), O.Message, FString(TEXT("can't adjust: every leg into m002 has a set travel time (1.00 s late)")));
		TestTrue(TEXT("all authored: travel untouched"), R.Marks[1].TravelSeconds == 6.0 && R.Marks[2].TravelSeconds == 5.0);
	}
	return true;
}

// ---- early ---------------------------------------------------------------------------------------------------------------------

ROUTE_SYNC_TEST(FTheatreRouteSyncEarlyElasticTest, "EarlyElasticFirst")
bool FTheatreRouteSyncEarlyElasticTest::RunTest(const FString&)
{
	// START -> m001 (a STOP: one elastic beat, the timing plan's epsilon hold) -> m002 run -> m003 run (synced) -> GOAL. The run legs COULD
	// slow down; the director's elastic beat is used first and no leg changes.
	const SyncTestRS::FFollowerSolve F = SyncTestFollower({ { 0.0 }, { 1000.0, TEXT(""), 0.001, -1.0, true }, { 2000.0, TEXT("run") },
		{ 3000.0, TEXT("run") }, { 4000.0 } });
	const double Plain = SyncTestArrival(F, 3);
	const SyncTestRS::FRetimeResult R = SyncTestRetime(F, { SyncTestRequest(3, Plain + 1.5) });
	if (!TestTrue(TEXT("solved"), R.bOk && R.Syncs.Num() == 1))
	{
		return false;
	}
	const SyncTestRS::FSyncOutcome& O = R.Syncs[0];
	TestTrue(TEXT("met"), O.Status == SyncTestRS::ESyncStatus::Met);
	TestEqual(TEXT("anchored at the STOP m001"), O.AnchorMarkIndex, 1);
	TestTrue(FString::Printf(TEXT("the elastic beat absorbs 1.5 s (%.6f)"), O.ElasticSlackSeconds), FMath::IsNearlyEqual(O.ElasticSlackSeconds, 1.5, 1e-3));
	TestTrue(TEXT("on m001's hold"), FMath::IsNearlyEqual(R.Marks[1].HoldSeconds, 0.001 + O.ElasticSlackSeconds, 1e-12)
		&& FMath::IsNearlyEqual(R.ElasticSlackSeconds[1], O.ElasticSlackSeconds, 1e-12));
	TestTrue(TEXT("no leg changed"), O.Legs.Num() == 0 && R.Marks[2].TravelSeconds < 0.0 && R.Marks[3].TravelSeconds < 0.0
		&& R.Marks[2].GaitName == TEXT("run") && R.Marks[3].GaitName == TEXT("run"));
	TestTrue(FString::Printf(TEXT("arrives on the target (%.4f)"), O.ArrivalSeconds), FMath::Abs(O.ArrivalSeconds - (Plain + 1.5)) <= 1e-3);
	TestEqual(TEXT("the card"), O.Message, FString::Printf(TEXT("keeps up with Manny1: arrives %.2f s, waits %.2f s at m001"), O.ArrivalSeconds, O.ElasticSlackSeconds));

	// Late is never absorbed by an elastic beat (it can only add time): the legs speed up instead.
	const SyncTestRS::FRetimeResult Late = SyncTestRetime(F, { SyncTestRequest(3, Plain - 0.5) });
	TestTrue(TEXT("late: no slack"), Late.bOk && Late.Syncs.Num() == 1 && Late.Syncs[0].ElasticSlackSeconds == 0.0 && Late.Marks[1].HoldSeconds == 0.001);
	return true;
}

ROUTE_SYNC_TEST(FTheatreRouteSyncEarlySlowsTest, "EarlySlowsNeverBelowWalk")
bool FTheatreRouteSyncEarlySlowsTest::RunTest(const FString&)
{
	// START -> m001 explicit run (PASS) -> m002 auto (carries run; synced) -> GOAL. No elastic beat: the legs slow down.
	const SyncTestRS::FFollowerSolve F = SyncTestFollower({ { 0.0 }, { 1000.0, TEXT("run") }, { 2000.0 }, { 3000.0 } });
	const double Plain = SyncTestArrival(F, 2);

	// 0.5 s early: a slower pace does it.
	{
		const SyncTestRS::FRetimeResult R = SyncTestRetime(F, { SyncTestRequest(2, Plain + 0.5) });
		if (!TestTrue(TEXT("solved"), R.bOk && R.Syncs.Num() == 1))
		{
			return false;
		}
		const SyncTestRS::FSyncOutcome& O = R.Syncs[0];
		TestTrue(TEXT("met by slowing"), O.Status == SyncTestRS::ESyncStatus::Met);
		TestTrue(TEXT("both legs fed longer times"), O.Legs.Num() == 2 && O.Legs[0].bChanged && O.Legs[1].bChanged
			&& O.Legs[0].TravelSeconds > O.Legs[0].PlainTravelSeconds && O.Legs[1].TravelSeconds > O.Legs[1].PlainTravelSeconds);
		TestTrue(FString::Printf(TEXT("the explicit run stays a run (%.1f)"), R.Solved.Legs[1].CruiseCmS), R.Solved.Legs[1].GaitIndex == 1
			&& R.Solved.Legs[1].CruiseCmS >= 350.0 - SyncTestRS::GLimitToleranceCmS);
		TestEqual(TEXT("no hold added"), R.Marks[1].HoldSeconds, 0.0);
		FString Why;
		TestTrue(TEXT("every leg honest"), SyncTestAllLegsHonest(R, F.Params.Gaits, Why));
		if (!Why.IsEmpty())
		{
			AddError(Why);
		}
	}
	// 100 s early: every leg at its floor - the run at its band's floor, the auto leg at a natural walk - then amber.
	{
		const SyncTestRS::FRetimeResult R = SyncTestRetime(F, { SyncTestRequest(2, Plain + 100.0) }, TEXT("Manny2"));
		if (!TestTrue(TEXT("floor: solved"), R.bOk && R.Syncs.Num() == 1))
		{
			return false;
		}
		const SyncTestRS::FSyncOutcome& O = R.Syncs[0];
		TestTrue(TEXT("floor: early"), O.Status == SyncTestRS::ESyncStatus::Early);
		TestTrue(TEXT("floor: every leg at its limit"), O.bAllLegsAtLimit);
		TestTrue(FString::Printf(TEXT("floor: the run at 350 (%.1f)"), R.Solved.Legs[1].CruiseCmS),
			R.Solved.Legs[1].GaitIndex == 1 && FMath::Abs(R.Solved.Legs[1].CruiseCmS - 350.0) <= SyncTestRS::GLimitToleranceCmS);
		TestTrue(FString::Printf(TEXT("floor: the auto leg at a natural walk, never slower (%.1f)"), R.Solved.Legs[2].CruiseCmS),
			R.Solved.Legs[2].GaitIndex == 0 && R.Solved.Legs[2].CruiseCmS >= 200.0 - SyncTestRS::GLimitToleranceCmS
			&& R.Solved.Legs[2].CruiseCmS <= 200.0 + SyncTestRS::GLimitToleranceCmS);
		TestTrue(FString::Printf(TEXT("floor: shortfall = target - arrival (%.4f)"), O.EarlySeconds),
			FMath::IsNearlyEqual(O.EarlySeconds, Plain + 100.0 - O.ArrivalSeconds, 1e-9));
		TestEqual(TEXT("floor: the card"), O.Message, FString::Printf(TEXT("Manny2 is %.2f s early at m002 even at a walk - nowhere to wait"), O.EarlySeconds));
		TestTrue(TEXT("floor: no wait added anywhere"), R.Marks[0].HoldSeconds == 0.0 && R.Marks[1].HoldSeconds == 0.0 && R.Marks[2].HoldSeconds == 0.0);
	}
	return true;
}

ROUTE_SYNC_TEST(FTheatreRouteSyncEarlyNoWaitTest, "EarlyNoWaitAdded")
bool FTheatreRouteSyncEarlyNoWaitTest::RunTest(const FString&)
{
	// Lead 9.2 (amended): with no elastic beat the solver never lengthens a hold on its own - not at a STOP, not at START.
	{
		const SyncTestRS::FFollowerSolve F = SyncTestFollower({ { 0.0 }, { 1000.0, TEXT(""), 1.0 }, { 2000.0 }, { 3000.0 } });
		const SyncTestRS::FRetimeResult R = SyncTestRetime(F, { SyncTestRequest(2, SyncTestArrival(F, 2) + 1.0) });
		TestTrue(TEXT("STOP, no elastic: early, amber"), R.bOk && R.Syncs.Num() == 1 && R.Syncs[0].Status == SyncTestRS::ESyncStatus::Early);
		TestTrue(TEXT("STOP, no elastic: its hold is the authored 1 s"), R.Marks[1].HoldSeconds == 1.0 && R.ElasticSlackSeconds[1] == 0.0);
		TestTrue(TEXT("STOP, no elastic: 1 s early at a natural walk"), R.Syncs.Num() == 1 && FMath::IsNearlyEqual(R.Syncs[0].EarlySeconds, 1.0, 1e-3));
	}
	// A moving START holds no beat (doc 85): even flagged elastic, it never waits.
	{
		SyncTestRS::FFollowerSolve F = SyncTestFollower({ { 0.0, TEXT(""), 0.0, -1.0, true }, { 1000.0 }, { 2000.0 } });
		F.Params.Leg1StartSpeedCmS = 150.0;
		const SyncTestRS::FRetimeResult R = SyncTestRetime(F, { SyncTestRequest(1, SyncTestArrival(F, 1) + 1.0) });
		TestTrue(TEXT("moving START: early, amber"), R.bOk && R.Syncs.Num() == 1 && R.Syncs[0].Status == SyncTestRS::ESyncStatus::Early);
		TestTrue(TEXT("moving START: no hold"), R.Marks[0].HoldSeconds == 0.0 && R.ElasticSlackSeconds[0] == 0.0);
	}
	// A PASS anchor (an earlier synced mark) cannot wait: a wait would make it a STOP, a different motion.
	{
		const SyncTestRS::FFollowerSolve F = SyncTestFollower({ { 0.0 }, { 1000.0, TEXT(""), 0.0, -1.0, true }, { 2000.0 }, { 3000.0 } });
		const SyncTestRS::FRetimeResult R = SyncTestRetime(F, { SyncTestRequest(1, SyncTestArrival(F, 1)), SyncTestRequest(2, SyncTestArrival(F, 2) + 1.0) });
		TestTrue(TEXT("PASS anchor: two outcomes"), R.bOk && R.Syncs.Num() == 2);
		if (R.Syncs.Num() == 2)
		{
			TestEqual(TEXT("PASS anchor: m001 anchors m002"), R.Syncs[1].AnchorMarkIndex, 1);
			TestTrue(TEXT("PASS anchor: early, amber"), R.Syncs[1].Status == SyncTestRS::ESyncStatus::Early);
			TestTrue(TEXT("PASS anchor: no hold"), R.Marks[1].HoldSeconds == 0.0 && R.Syncs[1].ElasticSlackSeconds == 0.0);
		}
	}
	return true;
}

// ---- several syncs, clips, refusals, words -------------------------------------------------------------------------------------

ROUTE_SYNC_TEST(FTheatreRouteSyncTwoSyncsTest, "TwoSyncsInMarkOrder")
bool FTheatreRouteSyncTwoSyncsTest::RunTest(const FString&)
{
	// START -> m001 -> m002 (synced) -> m003 -> m004 (synced) -> GOAL, 10 m apart, all auto. Requests given out of order.
	const SyncTestRS::FFollowerSolve F = SyncTestFollower({ { 0.0 }, { 1000.0 }, { 2000.0 }, { 3000.0 }, { 4000.0 }, { 5000.0 } });
	const double Plain2 = SyncTestArrival(F, 2);
	const double Plain4 = SyncTestArrival(F, 4);
	TestTrue(FString::Printf(TEXT("plain: m002 10.2 s, m004 20.2 s (%.4f, %.4f)"), Plain2, Plain4),
		FMath::IsNearlyEqual(Plain2, 10.2, 1e-6) && FMath::IsNearlyEqual(Plain4, 20.2, 1e-6));
	const double Target2 = Plain2 - 2.0;
	const double Target4 = Plain4 - 3.0;
	const SyncTestRS::FRetimeResult R = SyncTestRetime(F, { SyncTestRequest(4, Target4, TEXT("Manny3")), SyncTestRequest(2, Target2) });
	if (!TestTrue(TEXT("solved, two outcomes"), R.bOk && R.Syncs.Num() == 2))
	{
		return false;
	}
	TestTrue(TEXT("solved in mark order"), R.Syncs[0].MarkIndex == 2 && R.Syncs[1].MarkIndex == 4);
	TestEqual(TEXT("m002's window starts at START"), R.Syncs[0].AnchorMarkIndex, 0);
	TestEqual(TEXT("m004's window starts at the synced m002"), R.Syncs[1].AnchorMarkIndex, 2);
	TestTrue(TEXT("both met"), R.Syncs[0].Status == SyncTestRS::ESyncStatus::Met && R.Syncs[1].Status == SyncTestRS::ESyncStatus::Met);
	TestTrue(FString::Printf(TEXT("m002 on its target (%.4f vs %.4f)"), R.Solved.Marks[2].ArrivalTimeSec, Target2),
		FMath::Abs(R.Solved.Marks[2].ArrivalTimeSec - Target2) <= GSyncTestFrame);
	TestTrue(FString::Printf(TEXT("m004 on its target (%.4f vs %.4f)"), R.Solved.Marks[4].ArrivalTimeSec, Target4),
		FMath::Abs(R.Solved.Marks[4].ArrivalTimeSec - Target4) <= GSyncTestFrame);
	TestTrue(TEXT("each window flexes only its own legs"), R.Syncs[0].Legs.Num() == 2 && R.Syncs[0].Legs[0].MarkIndex == 1 && R.Syncs[0].Legs[1].MarkIndex == 2
		&& R.Syncs[1].Legs.Num() == 2 && R.Syncs[1].Legs[0].MarkIndex == 3 && R.Syncs[1].Legs[1].MarkIndex == 4);
	TestTrue(TEXT("the second card names its own leader"), R.Syncs[1].Message.StartsWith(TEXT("keeps up with Manny3")));
	TestTrue(TEXT("the GOAL leg is untouched"), R.Marks[5].TravelSeconds < 0.0 && R.Marks[5].GaitName.IsEmpty());
	FString Why;
	TestTrue(TEXT("every leg honest"), SyncTestAllLegsHonest(R, F.Params.Gaits, Why));
	if (!Why.IsEmpty())
	{
		AddError(Why);
	}
	return true;
}

ROUTE_SYNC_TEST(FTheatreRouteSyncClipTest, "ClipTimeFixedAndEntryIsAFloor")
bool FTheatreRouteSyncClipTest::RunTest(const FString&)
{
	// START 0 -> m001 2000 (PASS) -> GOAL 3000; a 1.2 s vault on leg 1 takes off at 800, lands at 1000 (one-leg form).
	auto Scene = [](double EntryCmS, const TCHAR* Gait)
	{
		SyncTestRS::FFollowerSolve F = SyncTestFollower({ { 0.0 }, { 2000.0, Gait }, { 3000.0 } });
		F.PathedPoints = { FVector(0.0, 0.0, 0.0), FVector(800.0, 0.0, 0.0), FVector(1000.0, 0.0, 0.0), FVector(2000.0, 0.0, 0.0), FVector(3000.0, 0.0, 0.0) };
		F.MarkWaypointIndex = { 0, 3, 4 };
		SyncTestGS::FTraversalPieceInput Piece;
		Piece.ToMarkIndex = 1;
		Piece.TakeOffWaypointIndex = 1;
		Piece.LandingWaypointIndex = 2;
		Piece.SecondsToHandBack = 1.2;
		Piece.EntrySpeedCmS = EntryCmS;
		Piece.ExitSpeedCmS = EntryCmS;
		Piece.Label = TEXT("test vault");
		F.Params.TraversalPieces = { Piece };
		return F;
	};

	// A walk vault, 2 s late: the walks speed up, the clip keeps its 1.2 s.
	{
		const SyncTestRS::FFollowerSolve F = Scene(200.0, TEXT(""));
		const double Plain = SyncTestArrival(F, 1);
		TestTrue(FString::Printf(TEXT("plain m001 at 10.4 s (%.4f)"), Plain), FMath::IsNearlyEqual(Plain, 10.4, 1e-6));
		const SyncTestRS::FRetimeResult R = SyncTestRetime(F, { SyncTestRequest(1, Plain - 2.0) });
		if (!TestTrue(TEXT("walk vault: solved"), R.bOk && R.Syncs.Num() == 1))
		{
			return false;
		}
		TestTrue(TEXT("walk vault: met"), R.Syncs[0].Status == SyncTestRS::ESyncStatus::Met);
		TestTrue(TEXT("walk vault: the clip time is fixed"), R.Solved.Legs[1].bHasTraversalPiece && FMath::IsNearlyEqual(R.Solved.Legs[1].PieceSec, 1.2, 1e-12));
		TestTrue(TEXT("walk vault: the walks are faster"), R.Solved.Legs[1].CruiseCmS > 200.0 + 1.0);
	}
	// A running vault (entry 450) on an explicit run, far too early: the run slows to the clip's entry speed, not to its band's 350.
	{
		const SyncTestRS::FFollowerSolve F = Scene(450.0, TEXT("run"));
		const SyncTestRS::FRetimeResult R = SyncTestRetime(F, { SyncTestRequest(1, SyncTestArrival(F, 1) + 50.0) });
		if (!TestTrue(TEXT("run vault: solved"), R.bOk && R.Syncs.Num() == 1))
		{
			return false;
		}
		TestTrue(TEXT("run vault: early, amber"), R.Syncs[0].Status == SyncTestRS::ESyncStatus::Early);
		TestTrue(FString::Printf(TEXT("run vault: never under the clip's 450 (%.1f)"), R.Solved.Legs[1].CruiseCmS),
			R.Solved.Legs[1].CruiseCmS >= 450.0 - SyncTestRS::GLimitToleranceCmS && R.Solved.Legs[1].CruiseCmS <= 450.0 + 5.0);
		TestTrue(TEXT("run vault: the clip time is fixed"), FMath::IsNearlyEqual(R.Solved.Legs[1].PieceSec, 1.2, 1e-12));
	}
	return true;
}

ROUTE_SYNC_TEST(FTheatreRouteSyncRefusedTest, "RefusedRequests")
bool FTheatreRouteSyncRefusedTest::RunTest(const FString&)
{
	const SyncTestRS::FFollowerSolve F = SyncTestFollower(SyncTestCourse());
	const double Plain2 = SyncTestArrival(F, 2);
	const SyncTestRS::FRetimeResult R = SyncTestRetime(F, { SyncTestRequest(9, 1.0), SyncTestRequest(2, Plain2), SyncTestRequest(0, 1.0),
		SyncTestRequest(2, Plain2 - 1.0) });
	if (!TestTrue(TEXT("solved, four outcomes"), R.bOk && R.Syncs.Num() == 4))
	{
		return false;
	}
	TestTrue(TEXT("START: refused"), R.Syncs[0].MarkIndex == 0 && R.Syncs[0].Status == SyncTestRS::ESyncStatus::Refused
		&& R.Syncs[0].Message.Contains(TEXT("START")));
	TestTrue(TEXT("the first sync on m002 is solved (met as it is)"), R.Syncs[1].MarkIndex == 2 && R.Syncs[1].Status == SyncTestRS::ESyncStatus::Met);
	TestTrue(TEXT("a second sync on m002: refused, nothing changed for it"), R.Syncs[2].MarkIndex == 2 && R.Syncs[2].Status == SyncTestRS::ESyncStatus::Refused
		&& R.Syncs[2].Legs.Num() == 0 && R.Marks[2].TravelSeconds < 0.0);
	TestTrue(TEXT("out of range: refused"), R.Syncs[3].MarkIndex == 9 && R.Syncs[3].Status == SyncTestRS::ESyncStatus::Refused);

	// A follower whose own solve fails is not ok (one mark is not a route).
	SyncTestRS::FFollowerSolve Bad = SyncTestFollower({ { 0.0 } });
	TestFalse(TEXT("a broken follower solve is reported"), SyncTestRetime(Bad, {}).bOk);
	return true;
}

ROUTE_SYNC_TEST(FTheatreRouteSyncWordsTest, "Words")
bool FTheatreRouteSyncWordsTest::RunTest(const FString&)
{
	SyncTestRS::FSyncOutcome O;
	O.MarkName = TEXT("m005");
	O.AnchorMarkName = TEXT("m003");
	O.LeaderName = TEXT("Manny1");
	O.Status = SyncTestRS::ESyncStatus::Met;
	O.ArrivalSeconds = 3.2;
	TestEqual(TEXT("met"), SyncTestRS::DescribeOutcome(O, FString()), FString(TEXT("keeps up with Manny1: arrives 3.20 s")));
	O.ElasticSlackSeconds = 1.2;
	TestEqual(TEXT("met by an elastic wait"), SyncTestRS::DescribeOutcome(O, FString()), FString(TEXT("keeps up with Manny1: arrives 3.20 s, waits 1.20 s at m003")));
	O.ElasticSlackSeconds = 0.0;
	O.LeaderName.Reset();
	TestEqual(TEXT("met, no leader name"), SyncTestRS::DescribeOutcome(O, FString()), FString(TEXT("on time at m005: arrives 3.20 s")));

	SyncTestRS::FLegKnob Sprinting;
	Sprinting.GaitIndex = 2;
	SyncTestRS::FLegKnob Walking;
	Walking.GaitIndex = 0;
	O.Status = SyncTestRS::ESyncStatus::Late;
	O.LateSeconds = 0.4;
	O.bAllLegsAtLimit = true;
	O.Legs = { Walking, Sprinting };
	TestEqual(TEXT("late at the limit: the fastest gait reached"), SyncTestRS::DescribeOutcome(O, TEXT("B")), FString(TEXT("B is 0.40 s late at m005 even at a sprint")));
	// The gait named is the fastest ALLOWED, not the one reached: two auto legs that ended in a walk and a run still read "a sprint" (a
	// sprint was tried and was no faster); only legs the director pinned to a run read "a run".
	SyncTestRS::FLegKnob RunningAuto;
	RunningAuto.GaitIndex = 1;
	O.Legs = { Walking, RunningAuto };
	TestEqual(TEXT("late, auto legs: the fastest allowed"), SyncTestRS::DescribeOutcome(O, FString()), FString(TEXT("0.40 s late at m005 even at a sprint")));
	SyncTestRS::FLegKnob ExplicitRun;
	ExplicitRun.GaitIndex = 1;
	ExplicitRun.AuthoredGaitIndex = 1;
	O.Legs = { ExplicitRun };
	TestEqual(TEXT("late, an explicit run"), SyncTestRS::DescribeOutcome(O, FString()), FString(TEXT("0.40 s late at m005 even at a run")));
	O.Legs = { Walking, Sprinting };
	O.LateSeconds = 0.046;
	TestEqual(TEXT("a shortfall just over a frame never prints as 0.0"), SyncTestRS::DescribeOutcome(O, FString()), FString(TEXT("0.05 s late at m005 even at a sprint")));
	O.bAllLegsAtLimit = false;
	O.LateSeconds = 0.1;
	TestEqual(TEXT("late, not every leg at its limit"), SyncTestRS::DescribeOutcome(O, FString()), FString(TEXT("0.10 s late at m005 - the nearest pace its gaits allow")));
	O.Status = SyncTestRS::ESyncStatus::Early;
	O.EarlySeconds = 0.6;
	O.bAllLegsAtLimit = true;
	TestEqual(TEXT("early at the limit: the slowest gait reached"), SyncTestRS::DescribeOutcome(O, FString()), FString(TEXT("0.60 s early at m005 even at a walk - nowhere to wait")));
	O.Legs.Reset();
	O.bNoFlexibleLeg = true;
	TestEqual(TEXT("nothing may flex"), SyncTestRS::DescribeOutcome(O, FString()), FString(TEXT("can't adjust: every leg into m005 has a set travel time (0.60 s early)")));
	TestEqual(TEXT("nothing may flex, follower named"), SyncTestRS::DescribeOutcome(O, TEXT("B")), FString(TEXT("B can't adjust: every leg into m005 has a set travel time (0.60 s early)")));
	O.Status = SyncTestRS::ESyncStatus::Refused;
	O.RefusedReason = TEXT("why");
	TestEqual(TEXT("refused: the reason"), SyncTestRS::DescribeOutcome(O, FString()), FString(TEXT("why")));
	TestEqual(TEXT("status words"), FString(SyncTestRS::LexToString(SyncTestRS::ESyncStatus::Met)) + SyncTestRS::LexToString(SyncTestRS::ESyncStatus::Early)
		+ SyncTestRS::LexToString(SyncTestRS::ESyncStatus::Refused), FString(TEXT("metearlyrefused")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
