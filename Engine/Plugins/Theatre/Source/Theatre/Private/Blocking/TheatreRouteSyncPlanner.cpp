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
