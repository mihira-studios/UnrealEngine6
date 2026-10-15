# CHECKPOINT 2026-10-12 (night) — RESUME HERE

## UPDATE 2026-10-13 (lead build, log 04:54-05:04) — supersedes "Open findings" below
- Stop-creep fix + arrival rule PASSED: gate diff first differs at step 704 exactly; m004 arrive +0.01 fr; no STALL;
  determinism 0; READBACK 0.0081. **New gate md5 a0384c7a** (awaiting the lead's formal OK). Route bake OVERALL PASS
  (arrive -0.5 fr, beats +0.764/+2.778/leave +3.542, first beat == arrive). lookAround refusal PASS.
- choreoGRAPH tools (resolve_landmark, list_blocking_cast, 217 tools, x-mutation-scope) + dumb chat panel: two-character
  proposal PASS, Accept SAVED + Ctrl+Z restore PASS (post-Accept check skipped by the lead; accept log shows 2 layers),
  refusals PASS. Chat panel visuals: not yet confirmed.
- Finding: after the code-version bump both bakes still logged state FRESH (predicted SOLVER_DRIFT) -> bake-code change
  does not stale takes. Run-up groundwork agent investigating + building (doc 85 slices 1-3).
- Docs: 84 montage beats + target turns (3 lead decisions open), 85 run-up, 86 choreoGRAPH skills handoff (agents repo).
- Run-up groundwork PASSED (log 06:01-06:07): one out-of-date rule (CompareSolverFingerprints; BAKE CODE CHANGED badge;
  Route now SOLVER_DRIFT + reason, route-baker/3), Route navmesh built once +1240 cm, solver Leg1StartSpeedCmS (13/13
  solver tests). Gate CSV byte-identical a0384c7a; Route bake OVERALL PASS with the bigger navmesh (same 4.028 / +0.764 /
  +2.778 / +3.542); BA1 vector + second pass PASS. Group-drive creep (TheatreNavGroup.cpp ~1431-1448) NOT fixed - lead's call.
- LEAD RULINGS 2026-10-13: gate md5 **a0384c7a ACCEPTED** (replaces 5ec6733d); tool names resolve_landmark +
  list_blocking_cast ACCEPTED; doc 84 montage decisions ACCEPTED (stand spot derived from seat + clip; clip chosen at
  bake, recorded, `variant` overrides; seated validator rules now); group-drive creep fix "yes" (applied
  TheatreNavGroup.cpp, unbuilt); chat panel "behaved fine, but look sucked" -> always-expanded chat line in the
  choreoGRAPH tray styled like the existing chat, separate button pops out a history window, no expand animation.
  Lead: "for choreoGRAPH, i want to offload the planning bit to the agent itself" (edits to doc 86 not found on disk).
- 2026-10-13 later: lookAround bake PASSED (default v01 + variant v02; beat within 0.5 fr of preview; only FAIL was
  a check-script regex, fixed). 13 lookAround clips all playable, no root motion (lead to pick default/list).
  propose_ops / bakeable / history / read tags PASSED in UE. Chat: lead wants the line OUT of the tray, a header
  button opening its own small window (conversation + line, same look) - agent building.
  LEAD RULINGS: propose_ops require_integrity default True; lone stand-up = starts the shot seated; beat_clips.json
  change -> Route takes out of date; build M5 camera-take tools T1-T4 (with the review corrections) -> doc 87.
- TEST TARGET (lead 2026-10-13): cor **sc_02 sh002** (fresh, no takes/animation) for all further testing. One setting:
  .crew/scripts/test_target.py (rb_lib, ba1_preview_test, ba4_*, pc_propose_ops_check read it). The GenAnim gate
  stays on sh001 (scaler_1 genAnim_9d16accf, a0384c7a). ru_staleness.py is sh001-specific (one-off).
- VAULT/CLIMB/FALL (doc 89): lead PARKED F1; shove waits for the unified sim; D2 fall beat (last beat of last mark),
  D3 additive record fields, D4 mantle->climb by height ACCEPTED. Step 1 (tray + Event with obstacle pick) building.
  CORRECTION: vault/climb/fall passed only in console spikes, never in a GenAnim or Route take. Kill shot: the
  navmesh routes legs AROUND obstacles -> crossing design before any vault code.
- 2026-10-13 late: vault/hurdle = pass-through MARK ON THE OBSTACLE ("Pass by"), mantle/climb = mark on top
  ("Arrive by"); stored as a pinned leg event (no schema change). Posture/fall rules = validity (take INVALID with
  reason), never edit refusals. Open: vault/hurdle height+depth bands (vault INVALID until ruled).
- 2026-10-13 night, UNBUILT round: montage/fall lifted to TheatreRouteMontage (spike CSV refs climb 1dec78cd, fall
  f96095f2, vault bd88776a weak; x1_spike_md5.py); crossing TheatreRouteCrossing (sizes = guidelines -> warnings);
  solver traversal pieces incl. straddling the obstacle mark (cap 980 cm/s -> natural pace + late flag); tray Pass by /
  Arrive by + amber warnings + drag re-pin in one undo (apply_manual_route_edit steps=); posture + untilShotEnd +
  endBehavior rules = validity (readable INVALID, red reason in tray); beat_clips.json 'events' = spike Neutral clips
  (lead 'approved for now'). NEXT after the lead's test: X4 (planner/preview wiring + ONE shared obstacle reader +
  ONE traversal-facts source) then X5 (vault/mantle bake) + fall bake.
- QUEUE (lead): X4 planning/preview (running) -> X5 vault/mantle bake -> fall bake -> JUMP spike (doc 89 end) -> F1 (parked).
- PAUSED by the lead (2026-10-13 late). Built+tested last: gate PASS, lookAround/drift/propose/M5 PASS, climb+fall spike
  MATCH, vault spike pose cols differ (player cols 717e82d5 match). UNBUILT since: clip ledge-offset fix, obstacle
  auto-pick + scale refusal, solver test 4.2 s, X4 (TheatreRouteTraversal/Detect: detect+suggest, auto climb,
  stitch/preview, shared obstacle reader), tray auto-climb pill + vault Accept (adds a mark on the box). RUNNING at
  pause: X5 vault/mantle bake agent. Then: one combined build+test list (preview, bake, tray), fall bake, jump spike.
- Leftover: paler_1 rt_46b6a172 (NEVER_BAKED, origin unknown), empty route files from the Ctrl+Z test.

Supersedes CHECKPOINT-2026-10-12-route-editor-timing.md as the resume point (its standing rules, rulings, backlog and
script list still apply; read it second). Full history: RUN-STATE-directed-blocking.md (tail). Nothing is committed.
The lead said "pause for now" after test results; no edits were made after that.

## Done since the previous checkpoint (all built by the lead)
| Item | State |
|---|---|
| Beat playback in the sim + second preview pass (doc 82) | PASSED: Route.Timing 20/20, BA1 vector, second pass (2 solves, face-direction timed) |
| Route bake record in theatre_py (new_route_artifact_path, record_route_bake, _skel_payload) | 472 pytest passed |
| Tray UI round 1 (bigger mark cards, compact beats, Advanced) + round 2 (no tray vertical scroll; per-card scroller for >1 beat; Unreal grid background; "choreoGRAPH" naming; tray 340 px) | lead: "choreoGRAPH looks good" |
| Route character bakes end to end (StartRouteBake on the one baker; Theatre.Route.Bake / .Cancel) | WORKS — see test results below |

## Route bake test results (log 16:50-16:58, cor sc_02 sh001, take /world/sc_02/takes/paler_1_77fc2c32/rt_cdfcfd7d)
- GenAnim gate: determinism 0.0000, READBACK 0.0122 cm, END OK. **md5 not seen in the log** (rb_csv_md5.py output
  missing) — re-confirm 5ec6733d.
- Route bake: v001 written + activated, FRESH, outcome complete, 464 frames 881..1344 (120 pre-shot), READBACK PASS
  0.067 cm, time origin aligned incl. frames 881-1000 (so USD skel playback DOES play pre-start-frame samples — risk closed).
  7/7 timing rows. Stop left at planned yaw +0.000; goal ended at 180 (face -X). Determinism 0.0000.
- Cancel (both immediate and ~6 s in): PASS, nothing written, clock restored, no proxy left.
- lookAround refusal: **did not run** (no `rb_refusal_lookaround.py` command in this log). Re-run.

## Open findings (awaiting the lead)
1. **Check-script bug (test-only):** `.crew/scripts/rb_lib.py:95` bake_section stops at the first line containing
   "=== Route.Bake END" — which matches rb_playback_bake.py's own hint line ("When '=== Route.Bake END' appears..."). Fix:
   require "LogTheatreGenAnimBake" on the END line. Causes the false FAILs: beat lines / LEFT lines / READBACK / END OK.
2. **Stop-mark creep (pre-existing, shared with GenAnim):** the character stalls ~5 cm short of a STOP at ~4 cm/s and
   creeps ~2 s to rest; the first standing action waits for rest. Route stop held 5.57 s vs planned 3.5 s; arrive +46
   frames vs prediction. Same in the GenAnim gate bake (m004 STOP +43 frames) — so it is baked into md5 5ec6733d. Fixing it
   changes the gate md5 -> lead's call. Code: approach/stall block TheatreGenAnimBaker.cpp ~2937-2980 (GViaStallSpeedCmS /
   GViaStallDistCm), standing action completion ~2899.
3. **Record inconsistency:** beat b003's begin is recorded at dispatch (3.944 s, the stall step) but the mark's measured
   arrive is at rest (5.986 s) — a beat begins before its mark arrives. Needs one rule for "arrival" (dispatch step vs
   rest step) applied to both mark and beat rows. Two-way door; recommend fixing together with 2.

## Bake agent's flagged decisions (accepted by default, two-way)
- Pre-roll 5.5 s: 0.5 s unrecorded ABP warm-up, then 5 s stored (cache starts exactly at shot start - 5 s).
- Leave-yaw check is against the PLANNED arrival heading (+-0.01 deg).
- A goal whose last beat is untilShotEnd leaves at the end of the sim.
- Known gap: a stop whose beats all take 0 s has nothing to play -> may not fully stop.
- Agent slip: one read-only `git diff --stat` on theatre_py (hung, changed nothing).
- Not covered by a test: /exec during a Route bake; cut-off at the cap (no short-shot test take).

## Files changed in the Route bake work (md5 first 8)
TheatreGenAnimBaker.cpp c547ca57, TheatreGenAnimBaker.h 96e66491, TheatreShotSimSession.h caa0661c,
TheatreShotSimSession.cpp c091c0b9, TheatreRouteTake.h bc0a1426 (comment), theatre_py querylib/get_route_take.py f833d1a9
(adds shot_end_frame). Pre-edit copies: scratchpad routebake_base. Scripts: .crew/scripts/rb_lib.py, rb_playback_bake.py,
rb_playback_check.py, rb_refusal_lookaround.py, rb_cancel.py, rb_csv_md5.py. Test blocks: in the bake agent's report
(each = the RUNSHEET CVar block + one `py` line; test 1 adds LegacyRange 1 + Take.List + the gate Bake line).

## NEXT (on the lead's go)
1. Fix rb_lib.py:95; re-run test 2's check + the refusal test + md5 confirm (short, no new bakes needed except refusal).
2. Lead rules on the stop creep (2) and the arrival rule (3).
3. Then, as ruled earlier: montage beats (real montage mode, clip choice, places, lookAt), target resolver for face-target
   turns, GenAnim record adopting the new format + cut-off, the blocking agent itself (prompt, tools, prompt bar,
   regenerate theatre_tools.json, landmark-miss fallback), proposal replay cost, run-up (research then build).
4. Test leftover added: paler_1_77fc2c32/rt_cdfcfd7d with a v001 Route bake (active).
