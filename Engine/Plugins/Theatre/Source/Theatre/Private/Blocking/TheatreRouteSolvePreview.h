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
	 *  Doc 94 S4 ("Arrive with"): a synced mark also carries sync: {leader_character, leader_take_path, leader_mark, offset_seconds,
	 *  leader_arrive_seconds|null, basis "recorded"|"plan"|null, leader_not_playing, problem_code|null, problem|null, unavailable|null}
	 *  - the leader's number resolved by theatre_py (querylib/_route_sync_preview.py) - and the input may carry sync_stats {leader_preview_ms,
	 *  leader_previews, leader_cache_hits}. Such a take is re-timed in memory (TheatreRouteSyncPreview: at most 2 planner calls after
	 *  the plain one) and gets marks[].sync (OutcomeToJson), a top-level sync summary and sync_note; legs[].travel_source "sync" on a
	 *  flexed leg. A take with no synced mark gets exactly the pre-S4 result.
	 *  Doc 95 (directed contact): a paired beat carries pair: {role, kind, direction, entry, variant (the VICTIM's intent on both roles),
	 *  partner_take_path, partner_mark, partner_beat, partner_character, and on an attacker leader_clip_start_seconds|null,
	 *  leader_derived_attacker {location[3], yaw_deg}|null, leader_unavailable|null} (theatre_py _route_solve_preview._payload_pair), and
	 *  the input carries "character" + "start_yaw_deg" (the slot's placed yaw) for such a take. The result's marks[].beats[] then carry
	 *  pair: {role, clip_id, label, strike, contact_seconds_real, hits_real [{strike, seconds}], partner_take_path, partner_mark,
	 *  partner_beat, derived_attacker {location, yaw_deg}|null, status ok|amber|refused, message, wait_seconds (attacker only, null when
	 *  unknown), and (doc 95 "As built (no wait at contact)", additive, attacker only) departure_delay_seconds (null when unknown, 0 = none)
	 *  + departure_mark (the mark it leaves later, null when none) + departure_elastic (true = the delay is stood in that mark's elastic idle)}; "_real" = SHOT seconds (the victim's clip start + clip seconds / rate).
	 *  An early attacker's last leg is slowed (lead Q2), the rest of its slack is stood BEFORE it leaves its previous stop (that stop's
	 *  elastic idle first), and the take is re-solved once (legs[].travel_source "pair", pair_slowed on a slowed leg). wait_seconds is now
	 *  the LAST-RESORT stand at the contact mark (0 normally; amber over TheatreFight::GArrivalOnTimeSeconds). A ONE-mark take whose START
	 *  ends in a paired beat is previewed without a solve (standing_take true); every other one-mark take is still refused.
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
