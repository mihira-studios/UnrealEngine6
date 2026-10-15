// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRouteSolvePreview - BA1 of the Blocking-agent brief (.crew/design/80-brief-blocking-agent.md,
// research + the field-by-field mapping in 80a-BA1-solve-preview-research.md).
//
// A READ-ONLY solve preview for a CHARACTER Route take's marks. It runs the same navmesh solve the GenAnim baker
// runs in StartBake (TheatreGenAnimSolveWorld::SolveOnWorldNavmesh -> TheatreGenAnimSolver::Solve) and nothing else:
// no proxy, no fixed-step clock, no FApp change, no file write, no undo transaction. Module-private: reached from
// Python only through UTheatreRouteSolvePreviewLibrary, and from the console as Theatre.Route.PreviewSolve.
//
// The input is the Route MARK SCHEMA AS DATA (what querylib.get_route_take returns per mark, UE world cm), so a caller
// can preview unsaved, in-memory marks. Beats are scheduled by TheatreRouteTiming (doc 81 C2c) - the SAME function the bake
// calls - which also yields the solver's (hold, turn). Result marks[].beats[] carry offset_seconds / duration_seconds
// (arrive-relative; null = unknown until baked) and every beat it cannot time is REPORTED, never dropped silently.
// =====================================================================================

#include "CoreMinimal.h"

namespace TheatreRouteSolvePreview
{
	/**
	 * InInputJson: {"stage_path": "<optional; when set the open stage actor must show it>",
	 *               "marks": [{name, location[3], travel_seconds|null, gait|null, leg_path|null, end_behavior|null,
	 *                          place_ref|null, beats:[{name, kind, duration_seconds|null, elastic, until_shot_end,
	 *                          turn_degrees|null, face_direction|null, target|null}], events:[{name, kind, obstacle_path, variant|null,
	 *                          pinned, cross_point[3]|null, cross_direction[3]|null}]}]}
	 *  Doc 89a X4: a take with events gets result.traversals[] (per event: valid/used, code + reason when ignored, class, clip,
	 *  take_off / landing points, take_off_seconds / crossing_seconds / landing_seconds, speeds) - absent for a take without one.
	 *
	 * Returns true when OutResultJson was produced - INCLUDING a solve that failed (result.ok == false, with
	 * failed_stage + message). Returns false only for malformed input / no editor, with OutMessage saying why.
	 * Game thread only (it bakes a navmesh from the editor world's geometry).
	 */
	bool Run(const FString& InInputJson, FString& OutResultJson, FString& OutMessage);

	/** Human-readable multi-line log of a Run() result (the console command's output). */
	void LogSummary(const FString& InResultJson);
}
