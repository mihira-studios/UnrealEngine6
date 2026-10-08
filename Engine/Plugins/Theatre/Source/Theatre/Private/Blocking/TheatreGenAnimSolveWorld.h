// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreGenAnimSolveWorld - the WORLD-FACING half of the GenAnimTake timing solve (doc 53 S11), extracted
// verbatim from TheatreGenAnimSolveSpike.cpp so the production baker and Theatre.GenAnim.SolveSpike run the
// SAME navmesh bake, the same per-leg FindPath stitching and the same CVar reads (OD6). The pure core stays in
// TheatreGenAnimSolver::Solve; this file owns everything CVar-shaped or navmesh-shaped:
//   1. ONE navmesh bake over the union of every mark (Theatre.Nav.Agent* / XYMarginCm / CellSizeCm / ...),
//      the same bake shape as TheatreNavGroup::RunNavGroupSolve and TheatreNavHarness::RunNavProbe.
//   2. Mark-to-mark FindPath, stitched exactly as TheatreNavGroup::SolveAgentRoute stitches its own legs.
//   3. The measured gait table (read once from UTheatreNavDriverComponent's statics), Theatre.Nav.Corner.*,
//      and the standing-turn rate handed to the pure solver.
// Nothing here logs: every result and failure comes back in FWorldSolveOutput for the caller's own category.
// =====================================================================================

#include "CoreMinimal.h"
#include "Blocking/TheatreGenAnimSolver.h"

class UWorld;

namespace TheatreGenAnimSolveWorld
{
	struct FWorldSolveOutput
	{
		bool bOk = false;

		/** On failure: "agent" / "gather" / "recast" / "detour" / "route" / "solve" - the stage that refused. */
		FString FailedStage;
		/** On failure: the stage's own message (for "solve", see Solved.Warnings). */
		FString Message;

		/** The union box the navmesh was baked over. */
		FBox SearchBox = FBox(ForceInit);

		int32 TrianglesGathered = 0;

		/** The stitched navmesh polyline and, parallel to the marks, each mark's index into it. */
		TArray<FVector> PathedPoints;
		TArray<int32> MarkWaypointIndex;

		/** Exactly what Solve() was called with (the gait table, corner settings, start yaw, turn rate). */
		TheatreGenAnimSolver::FSolveParams Params;
		int32 GaitStyleIndex = 0;

		TheatreGenAnimSolver::FSolveResult Solved;
	};

	/** The union-of-marks box, XY margin and Z band from Theatre.Nav.XYMarginCm / ZBelowCm / ZAboveCm. */
	FBox ComputeSearchBox(const TArray<TheatreGenAnimSolver::FMarkInput>& Marks);

	/**
	 * Bake + path + solve. InTurnRateDegS is the standing-turn rate the character that will DRIVE this schedule
	 * actually has (the baker passes its proxy class's driver value; the spike passes the C++ CDO's, as it always did).
	 */
	void SolveOnWorldNavmesh(UWorld* World, const TArray<TheatreGenAnimSolver::FMarkInput>& Marks, double StartYawDeg,
		double TurnRateDegS, const FBox& SearchBox, FWorldSolveOutput& Out);
}
