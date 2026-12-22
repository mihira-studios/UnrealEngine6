// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRouteSyncPlanner - "Arrive with" on the REAL planner, shared by the solve preview and the Route bake (doc 94 S4 + S6).
//
// ONE implementation (doc 94 5.2: "recomputed by preview and bake from the same inputs by the same function"):
//   TheatreRouteSolvePreview::Run and UTheatreGenAnimBaker::StartRouteBake both call Retime() right after their plain
//   TheatreRouteTraversal::SolveRouteTake. Retime runs TheatreRouteSyncPreview::Run (the pure re-time + the call budget) with the planner
//   bound to SolveRouteTake on a copy of the caller's request, the in-memory travel / gait / elastic slack applied, and hands back the
//   REPORTED solve plus exactly what it was fed - the bake's determinism re-run and its record need the fed marks, the preview its legs.
//
// What differs between the two callers is ONLY the leader's number and what is done with an amber / refused verdict:
//   - the preview's number comes from theatre_py (querylib/_route_sync_preview.py: recorded if the leader plays FRESH, else its plan);
//   - the bake's number is the leader's PLAYING, FRESH recording and nothing else (TheatreRouteSyncPreview::BakeSyncsFromSnapshot), and
//     the bake refuses what the preview only shows (TheatreRouteSyncPreview::BakeVerdict).
// Not pure (navmesh solves): its pure parts are TheatreRouteSyncPreview::Run (Theatre.Route.Sync.VerifyOnce) and TheatreRouteSync.
// Game thread only (SolveRouteTake bakes a navmesh from the editor world).
// =====================================================================================

#include "CoreMinimal.h"

#include "Blocking/TheatreGenAnimSolver.h"
#include "Blocking/TheatreRouteSync.h"
#include "Blocking/TheatreRouteSyncPreview.h"
#include "Blocking/TheatreRouteTiming.h"
#include "Blocking/TheatreRouteTraversal.h"

namespace TheatreRouteSyncPlanner
{
	/**
	 * One planner result reduced to what the arrive-with re-time needs - the AUTHORED solver marks (travel / gait as the route file says)
	 * with SLACK-FREE holds (the final plan re-planned with the arrival headings this solve read and no elastic slack: ElasticSlackSeconds
	 * lives only in the timing marks a verify is fed), on this solve's path / pieces / radii. (Moved verbatim from TheatreRouteSolvePreview.cpp.)
	 */
	void FollowerFromRoute(const TheatreRouteTraversal::FRouteSolveResult& Route, const TArray<TheatreGenAnimSolver::FMarkInput>& AuthoredMarks,
		const TArray<TheatreRouteTiming::FMarkInput>& AuthoredTimingMarks, const TheatreRouteTiming::FOptions& TimingOptions,
		TheatreRouteSyncPreview::FPlannerResult& Out);

	struct FRetimed
	{
		/** The verdict per synced mark, the budget spent, which planner call is reported (0 = the plain solve, nothing re-timed). */
		TheatreRouteSyncPreview::FResult Sync;
		/** What the REPORTED solve was fed: Request.SolverMarks / TimingMarks with the reported overrides applied (== the request's when
		 *  Sync.ReportedCall == 0). The bake's FBakeMark / determinism re-run read these, never the authored ones. */
		TArray<TheatreGenAnimSolver::FMarkInput> FedSolverMarks;
		TArray<TheatreRouteTiming::FMarkInput> FedTimingMarks;
		double RetimeMs = 0.0;
	};

	/** Request with Overrides applied (the leg INTO mark i gets TravelSeconds[i] / GaitName[i]; mark i's elastic beats absorb
	 *  ElasticSlackSeconds[i]). The one place the knobs meet a planner request. */
	TheatreRouteTraversal::FRouteSolveRequest ApplyOverrides(const TheatreRouteTraversal::FRouteSolveRequest& Request, const TheatreRouteSyncPreview::FOverrides& Overrides);

	/**
	 * THE re-time on the planner. Preconditions: InOutRoute is SolveRouteTake(Request) and bOk; Syncs non-empty (an unsynced take never
	 * calls this, so it stays byte for byte what it was). At most 2 SolveRouteTake calls here (doc 94 5.2 step 5, per take). On return
	 * InOutRoute is the REPORTED solve (unchanged when Out.Sync.ReportedCall == 0).
	 */
	void Retime(const TheatreRouteTraversal::FRouteSolveRequest& Request, TheatreRouteTraversal::FRouteSolveResult& InOutRoute,
		const TArray<TheatreRouteSyncPreview::FMarkSync>& Syncs, const TheatreRouteSync::FSyncOptions& Options, FRetimed& Out);
}
