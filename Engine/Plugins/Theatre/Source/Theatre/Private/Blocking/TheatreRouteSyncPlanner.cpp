// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteSyncPlanner.h"

#include "HAL/PlatformTime.h"

namespace TheatreRouteSyncPlanner
{
	void FollowerFromRoute(const TheatreRouteTraversal::FRouteSolveResult& Route, const TArray<TheatreGenAnimSolver::FMarkInput>& AuthoredMarks,
		const TArray<TheatreRouteTiming::FMarkInput>& AuthoredTimingMarks, const TheatreRouteTiming::FOptions& TimingOptions,
		TheatreRouteSyncPreview::FPlannerResult& Out)
	{
		Out = TheatreRouteSyncPreview::FPlannerResult();
		if (!Route.bOk)
		{
			Out.Error = FString::Printf(TEXT("%s: %s"), *Route.FailedStage, *Route.Message);
			return;
		}
		const int32 N = AuthoredMarks.Num();
		TArray<TheatreRouteTiming::FMarkInput> Timing = AuthoredTimingMarks;
		for (int32 I = 0; I < N && I < Timing.Num(); ++I)
		{
			Timing[I].ElasticSlackSeconds = 0.0;
			if (Route.TwoPass.ArrivalYawDeg.IsValidIndex(I))
			{
				Timing[I].ArrivalYawDeg = Route.TwoPass.ArrivalYawDeg[I];
			}
		}
		const TheatreRouteTiming::FTakePlan Plan = TheatreRouteTiming::PlanTake(Timing, TimingOptions);
		TheatreRouteSync::FFollowerSolve& F = Out.Follower;
		F.Marks = AuthoredMarks;
		for (int32 I = 0; I < N; ++I)
		{
			if (Plan.Marks.IsValidIndex(I))
			{
				F.Marks[I].HoldSeconds = Plan.Marks[I].SolverHoldSeconds;
				F.Marks[I].TurnDeltaDeg = Plan.Marks[I].NetTurnDeg;
				F.MarkNames.Add(Plan.Marks[I].Name);
			}
			F.MarkHasElasticBeat.Add(Timing.IsValidIndex(I) && TheatreRouteTiming::MarkAbsorbsSlack(Timing[I]));
		}
		F.PathedPoints = Route.Solve.PathedPoints;
		F.MarkWaypointIndex = Route.Solve.MarkWaypointIndex;
		F.MaxWalkableRadiusCm = Route.Solve.MaxWalkableRadiusCm;
		F.Params = Route.Solve.Params;

		// ---- Doc 129 ("Loosen a group"): what the reference solve removes. The Loose part of each hold is measured on the timing plan itself
		// (the same marks re-planned WITHOUT the Loose delays), never subtracted by hand: a STOP whose beats add no time keeps its epsilon
		// hold, so the reference stops there exactly as the take would with no delay. Pace: the stock table the solve's was paced from.
		// A take without a Loose value sets nothing here (no second plan): the re-time is then bit for bit what it was.
		double MaxDelaySeconds = 0.0;
		bool bAnyDelay = false;
		for (int32 I = 0; I < N && I < Timing.Num(); ++I)
		{
			if (Timing[I].LooseDepartureSeconds > 0.0)
			{
				bAnyDelay = true;
				MaxDelaySeconds = FMath::Max(MaxDelaySeconds, Timing[I].LooseDepartureSeconds);
			}
		}
		if (bAnyDelay)
		{
			TArray<TheatreRouteTiming::FMarkInput> Unloosened = Timing;
			for (TheatreRouteTiming::FMarkInput& M : Unloosened)
			{
				M.DepartureHoldSeconds = FMath::Max(0.0, M.DepartureHoldSeconds - M.LooseDepartureSeconds);
				M.LooseDepartureSeconds = 0.0;
			}
			const TheatreRouteTiming::FTakePlan RefPlan = TheatreRouteTiming::PlanTake(Unloosened, TimingOptions);
			F.LooseDelaySeconds.Init(0.0, N);
			for (int32 I = 0; I < N; ++I)
			{
				if (Plan.Marks.IsValidIndex(I) && RefPlan.Marks.IsValidIndex(I))
				{
					F.LooseDelaySeconds[I] = FMath::Max(0.0, Plan.Marks[I].SolverHoldSeconds - RefPlan.Marks[I].SolverHoldSeconds);
				}
			}
		}
		F.StockGaits = Route.Solve.StockGaits;
		if (F.IsLoosened())
		{
			F.LooseCapSeconds = TheatreRouteSync::LooseCapSeconds(MaxDelaySeconds, Route.Solve.PacePercent.Get(0.0));
		}
		for (const TheatreGenAnimSolver::FMarkResult& M : Route.Solve.Solved.Marks)
		{
			Out.ArrivalSeconds.Add(M.ArrivalTimeSec);
		}
		Out.bOk = true;
	}

	TheatreRouteTraversal::FRouteSolveRequest ApplyOverrides(const TheatreRouteTraversal::FRouteSolveRequest& Request, const TheatreRouteSyncPreview::FOverrides& Over)
	{
		TheatreRouteTraversal::FRouteSolveRequest Fed = Request;
		for (int32 I = 0; I < Fed.SolverMarks.Num(); ++I)
		{
			if (Over.bLegChanged.IsValidIndex(I) && Over.bLegChanged[I])
			{
				Fed.SolverMarks[I].TravelSeconds = Over.TravelSeconds[I];
				Fed.SolverMarks[I].GaitName = Over.GaitName[I];
			}
			if (Over.ElasticSlackSeconds.IsValidIndex(I) && Fed.TimingMarks.IsValidIndex(I))
			{
				Fed.TimingMarks[I].ElasticSlackSeconds = Over.ElasticSlackSeconds[I];
			}
			// Doc 129 leader-departure rule: the Loose delay this synced STOP still needs (a cut <= 0, never below the delay itself).
			if (Over.LooseDelayAdjustSeconds.IsValidIndex(I) && Over.LooseDelayAdjustSeconds[I] != 0.0 && Fed.TimingMarks.IsValidIndex(I))
			{
				TheatreRouteTiming::FMarkInput& TM = Fed.TimingMarks[I];
				const double Cut = FMath::Max(Over.LooseDelayAdjustSeconds[I], -TM.LooseDepartureSeconds);
				TM.DepartureHoldSeconds = FMath::Max(0.0, TM.DepartureHoldSeconds + Cut);
				TM.LooseDepartureSeconds += Cut;
			}
		}
		return Fed;
	}

	void Retime(const TheatreRouteTraversal::FRouteSolveRequest& Request, TheatreRouteTraversal::FRouteSolveResult& InOutRoute,
		const TArray<TheatreRouteSyncPreview::FMarkSync>& Syncs, const TheatreRouteSync::FSyncOptions& Options, FRetimed& Out)
	{
		Out = FRetimed();
		Out.FedSolverMarks = Request.SolverMarks;
		Out.FedTimingMarks = Request.TimingMarks;
		const double T0 = FPlatformTime::Seconds();

		TheatreRouteSyncPreview::FPlannerResult Plain;
		FollowerFromRoute(InOutRoute, Request.SolverMarks, Request.TimingMarks, Request.TimingOptions, Plain);
		TheatreRouteTraversal::FRouteSolveResult Verified[2];
		TheatreRouteSyncPreview::FOverrides FedWith[2];
		int32 NumVerified = 0;
		auto Planner = [&](const TheatreRouteSyncPreview::FOverrides& Over, TheatreRouteSyncPreview::FPlannerResult& PlannerOut) -> bool
		{
			if (NumVerified >= 2)
			{
				PlannerOut.Error = TEXT("planner budget spent (doc 94 5.2: never a loop)");
				return false;
			}
			const TheatreRouteTraversal::FRouteSolveRequest Fed = ApplyOverrides(Request, Over);
			FedWith[NumVerified] = Over;
			TheatreRouteTraversal::FRouteSolveResult& Slot = Verified[NumVerified++];
			TheatreRouteTraversal::SolveRouteTake(Fed, Slot);
			FollowerFromRoute(Slot, Request.SolverMarks, Request.TimingMarks, Request.TimingOptions, PlannerOut);
			return PlannerOut.bOk;
		};
		Out.Sync = TheatreRouteSyncPreview::Run(Plain, Syncs, Options, Planner);
		if (Out.Sync.ReportedCall > 0)
		{
			// The re-timed take is what the caller reports / bakes (its legs, times, path and traversals) - and what it was fed.
			const int32 Slot = Out.Sync.ReportedCall - 1;
			InOutRoute = MoveTemp(Verified[Slot]);
			const TheatreRouteTraversal::FRouteSolveRequest Fed = ApplyOverrides(Request, FedWith[Slot]);
			Out.FedSolverMarks = Fed.SolverMarks;
			Out.FedTimingMarks = Fed.TimingMarks;
		}
		Out.RetimeMs = (FPlatformTime::Seconds() - T0) * 1000.0;
	}
}
