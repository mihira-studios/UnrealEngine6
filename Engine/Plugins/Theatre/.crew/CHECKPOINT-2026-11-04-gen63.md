# CHECKPOINT 2026-11-04 (evening, PAUSED by lead) - gen63 sc01 desert features - RESUME HERE

Deadline Fri 2026-11-06. Scope: vehicles (P1-P4), props in hand (C3), walk-around UAT fix. Nothing committed (no git), branch
TTR-561-Prop-Anim-Polish. Lead paused work 2026-11-04 ~16:30: "record where it is and stop it, we'll resume from where we left off".

## Built + verified today (editor build 2026-11-04 ~15:20; automation 313/313)
- GenAnim gate: NEW reference **5bc2920f** ACCEPTED by lead (replaces a0384c7a) after the stop-decel change - first 9.81 s identical,
  end 0.01 cm, final stop 0.28 s (was 1.39 s). Script `.crew/scripts/ru_gate_diff.py` + `runup_gate_reference_5bc2920f.csv`.
- Gait table (doc 104 APPLIED): Neutral stop decel walk 800, run 1660, sprint 1660 (lead ruling). Trial CVars
  `Theatre.GaitTrial.StopDecel*CmS2` kept (Play only; need `Theatre.Route.Take.Refresh` after setting). Every character take
  reads SOLVER CHANGED until re-recorded.
- choreoGRAPH: props/cameras with Route takes load on Enter; + Add lists them (lead tested OK).
- Follows pills (convoy + follow camera tray UI, Capture offset, console twins `Theatre.Blocking.Follow.*` / `CamFollow.*`):
  built, lead tested OK.
- Scene format 2 + in-product upgrader (doc 105): stamp `theatre:sceneFormat` in master customLayerData, "Upgrade it?" notice on
  open, backups in `{seq}/.theatre_backup/`, re-record upgrades animated prims. sc_02 upgraded (stamp only).
- Transform convention: add_asset declares default identity orient + valueless scale in master; static drags write
  translate/orient/scale (TheatreTakeOffsetWriteBack RewriteStockMatrixAsTrs) EXCEPT gprims, cameras, lights and prims the scene
  manifest lists (keep the stock matrix).
- Playback freeze fixed: TheatreLevelEnvironment SyncSky ran a whole-world mesh/material scan on every playback step (Monday's
  lighting merge) -> `SyncSkyIfChanged` (only when the dome state changes). Profiler scopes Theatre::SyncSky / SetSkyMesh.
- Camera bodies: visible in Set Design AND inside a shot, hidden only in Shot Design's scene view
  (`UTheatreStatics::RefreshCameraBodyVisibility`, on mode switch + shot load/unload). Was a Monday-merge regression.
- add_camera saves master (lead ruling). gen63 spreadsheet U:\gen63\gen63_sc01_timeline.xlsx has a Status 2026-11-04 column.

## RESUMED + DONE (2026-11-04 evening): clearance + banking built and verified
Reviewed (clearance: dilation + triangular kernel, never below the needed lift; bank: atan(a.right/g), roll about the tyre
contact line). Build clean; automation 313/313; gate 5bc2920f PASS; theatre_py 2987 passed / 1 pre-existing fail. Lead's
checklist given (sc_05: cam_p4follow0130 re-record + clearance pill; vehicle_1 bank). Waiting on the lead's visual check.

Lead 2026-11-04 late: follow camera + clearance "fine". Banking + faceTravel + Follow Ground: "built a brand new shot and manually
placed the routes in it; worked". The sc_05 vehicle_1 mess was the g5h6 test box (long along X; props face rig +Y) plus two takes;
`e2e/fix_vehicle1_forward.py` is optional now. Per-prop front / frame offset: NOT BUILT (lead 2026-11-04: "don't build the correction ... we won't have this issue again, and
this is an overcorrection"). Lead said real vehicles face +X; main agent flagged that faceTravel will drive a +X asset sideways
unless the asset is authored/re-exported +Y forward - lead owns that. RESOLVED: lead checked - Maya Y-up assets face +Z = USD Z =
Theatre rig forward, so Maya-authored vehicles/props already match. Only a non-Maya asset (UE-native/Fab, +X forward) would not.

## (was) IN PROGRESS when paused: camera terrain clearance (default ON) + bike banking (opt-in) - agent STOPPED mid-run
Lead: "it went under the ground in quite a few places" / "banking for bikes, yeah build it. let it be an opt-in feature".
State at stop (all written, NOT built, NOT reviewed by the main agent):
- Python (C:\dev\python\theatre_py\python): new animlib/_route_clearance.py, _route_bank.py, set_route_bank.py,
  set_route_camera_clearance.py; edited _route_kinematic.py (fingerprint `;clear=` on every camera take with clearance on,
  `;bank=` on banked props), _route_camfollow.py, _route_follows.py, _route_shot.py, _route_take.py, record_route_kinematic_take.py,
  apply_manual_route_edit.py, querylib/get_route_take.py, preview_route_kinematic.py.
- Tests: new tests/test_route_clearance.py, test_route_bank.py; edited camfollow/follow/hold/ground_hash/face_heading tests.
  **Main agent ran the related files after the stop: 162 passed.** Full theatre_py suite NOT run after these changes.
- C++ (unbuilt, unreviewed): TheatreShotSimCommon.cpp (CodeKeys), Tests/TheatreRouteKinematicTest.cpp, TheatreRouteEdit.h/.cpp,
  STheatreBlockingActorTab.h/.cpp (tray toggles), TheatreBlockingFollowConsole.cpp (console twins).
- Docs: 100 (banking as-built), 102 (clearance as-built), CLAUDE.md bullets.
- Unknown: whether the agent finished the C++ tray/console pieces and its final self-review; no report was delivered.
RESUME: (1) read the diffs of the files above (esp. C++ for compile errors and the clearance filter / bank pivot choices),
(2) run the full theatre_py suite, (3) build TheatreEditor (editor closed), automation + gate (5bc2920f must hold - these
features don't touch GenAnim), (4) hand the lead a check list on sc_05 (cam_p4follow0130 over dunes; a banked vehicle).
Consequence to tell the lead: every existing camera take reads BAKE CODE CHANGED once (clearance is on by default).

## Planned next (doc 107, character performance beats - lead answers recorded there)
Phase A ~7 working days (corrected after lead challenge): shove + fall = takedown catalogue entries (hours); bench sit/stand
(spiked; resolve the seat place for bakes, ~0.5 d); slow walk = per-leg Relaxed (~0.5 d; gait style is one global CVar today);
look beat (head aim offset, 1-1.5 d); procedural gestures (Control Rig arm IK + finger curls, 4-5 d). Phase B needs Lyra + a Fab
pack on disk (lead getting both): retarget pipeline, upper-body layer -> rifle. Phase C: punch/kick, knock-back slide, clip gestures.

## Still open (from the "what remains" list)
- Lead checks: clearance/banking (after build), Follows full pass, visual pass (tray pills, ground path, turn-on-arrival feet),
  re-record characters (stop decel) + cameras (clearance).
- Main agent: convoy loop warning (lateral > turn radius); e2e scripts onto the real Add path; upgrader offers only on scene
  open (not direct shot-root open); kinematic preview of a legacy-matrix prop skips the re-record prep.
- Needs a lead ruling: playback catch-up loop spirals when a step costs > ~41 ms (cap steps vs recording needing every step).
- Parked: ABP strafe while IsArrivalTurning() (trailer_1's foot slide - not the decel); camera line-of-sight; Niepce moves get no
  clearance; Capture-grip / discard-nudge undo gaps.
- theatre_tools.json regenerates on open; take the merged version when combining branches. Nothing committed.

## Scripts (one-off, superseded by the upgrader; keep for reference)
.crew/scripts/unattended/e2e/: cleanup_sc05.py, convert_matrix_to_trs.py, retrofit_master_orient.py, restore_master_matrix.py,
probe_dirty_layers.py, probe_cameras.py, check_drag_trs.py. Unattended runs: run_plan.ps1 -Plan <json> [-Scope sc_05];
run_tests_gate.ps1 (automation + gate).
