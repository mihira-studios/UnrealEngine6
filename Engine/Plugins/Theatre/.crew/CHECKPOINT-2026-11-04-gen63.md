# CHECKPOINT 2026-11-04 (evening, PAUSED by lead) - gen63 sc01 desert features - RESUME HERE

Deadline Fri 2026-11-06. Scope: vehicles (P1-P4), props in hand (C3), walk-around UAT fix. Nothing committed (no git), branch
TTR-561-Prop-Anim-Polish. Lead paused work 2026-11-04 ~16:30: "record where it is and stop it, we'll resume from where we left off".

## Built + verified today (editor build 2026-11-04 ~15:20; automation 313/313)
- GenAnim gate: NEW reference **5bc2920f** ACCEPTED by lead (replaces a0384c7a) after the stop-decel change - first 9.81 s identical,
  end 0.01 cm, final stop 0.28 s (was 1.39 s). Script `.crew/scripts/ru_gate_diff.py` + `runup_gate_reference_5bc2920f.csv`.
- Gait table (doc 104 APPLIED): Neutral stop decel walk 800, run 1660, sprint 1660 (lead ruling). Trial CVars
  `Theatre.GaitTrial.StopDecel*CmS2` REMOVED 2026-11-04 evening (after the lead's commit; uncommitted). Every character take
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

## 2026-11-04 late
Lead committed both repos. Trial CVars stripped (NavDriver .h/.cpp, 3 refusals in GenAnimBaker). Release note:
.crew/RELEASE-NOTES-gen63-2026-11-04.md (internal PENDING comment at the end). Agents running: convoy loop warning, upgrader gaps
(shot-root offer + legacy-matrix preview parity), e2e scripts onto add_asset/add_camera. Then: review, lead build + test block,
code-review pass before the next commit.
Lead ruling: "cap the catch-up loop, drop frames instead" -> TheatreTimeline::Tick jumps to the due frame (one real step) unless
NeedsEveryFrame() (camera / VCam recording or countdown, or a waypoint capture's FrameExactHold). Unbuilt.
Landed: convoy loop warning (_route_follows.lateral_loop_warning; 2997 pass); e2e scripts placed via add_asset (e2e_place.py, README).
Upgrader gaps landed (shot-root offer via AUsdStageActor OnStageChanged hook + Theatre.SceneFormat.MasterResolution test; preview
parity proven, no code). Found: mirrored (negative-scale) prop loses its mirror when animated - parked, doc 105.
Code review (high) 8 findings -> fixed 6: e2e_place saves edit target + checks set_prim_transform; c15 fixed names; NeedsEveryFrame
= waypoint hold only (camera/VCam sample at OnEndFrame); jump broadcasts (JumpFrom, Cur) + float guard; SceneFormat Shutdown guard;
dropped-frame counter removed. Kept (by choice): explicit offer call in OpenUsdStage (belt and braces if Theatre.exe world type is
not Editor). Next: lead build + run_tests_gate.ps1 (results tests_1104c / gate_1104c) + live checks.

## 2026-11-05 morning
Lead built (Rider) + ran automation + gate in editor: 314/314 (incl. Theatre.SceneFormat.MasterResolution), gate 5bc2920f OVERALL PASS.
Lead live checks: sh003 playback smooth (no scene heavy enough to exercise frame dropping; the stall was the day/night cycle, lead to
look deeper later); upgrade offer NOT exercised (all test data already format 2); convoy loop warning -> lead testing in sc_05, WAIT
for the lead's review. Then commit (plugin + theatre_py together).
Convoy hairpin TUCK (lead: "allow the cars to either slow down a lot ... or cross over and settle back"; main agent picked tuck-in,
no cross-over): theatre_py _route_follows (offset narrows through tight bends, inside >= ~30-40% speed, outside <= 2x, 15 deg crab ramps,
curvature over +-50 cm), fingerprint `;tuck=route-tuck/1 2026-11-05` on every follower with lateral != 0; C++ CodeKeys + test FeatureKeys
gained "tuck" (UNBUILT). 3019 pass. Doc 101 section 4. Lead played it in sc_05: "this looks good!".
OPEN (agent running): Record makes its own prop take stale (needed 3 Records). Cause chain proven in the log: drag of a prop the scene
manifest lists (has a take in another shot) is KEPT AS A MATRIX (TheatreTakeOffsetWriteBack) -> Record 1 can't upgrade (edits unsaved)
-> Record 2 upgrades -> rest-matrix bits move inputHash each time. Second cause for Record 1 staleness still unknown.
Stale-after-record FIXED (agent, theatre_py, 3022 pass): (A) read_footprint used ComputeUntransformedBound -> inflated box for a
rotated Default rest, which flipped as layers changed -> footprint hash moved (now resetXformStack on the side stage + world bound;
identity / 90-deg rests byte-identical; affected ground/bank props whose rest is non-90 read STALE once - incl. sc_05 p3_* v003);
(B) the matrix->TRS upgrade ran inside save_animation AFTER the hash -> now record_route_kinematic_take upgrades first, re-snapshots,
hands the prep through primlib._take_trs_upgrade.prepared_ahead. New tests test_route_record_reads_fresh_legacy_matrix.py (10).
C++ (main agent, UNBUILT): TheatreTakeOffsetWriteBack RewriteStockMatrixAsTrs keeps the matrix for a manifest-listed prim ONLY when
master's own order lists a matrix (MasterListsMatrix, = python master_was_matrix); else writes T/O/S. Play of a never-recorded take
shows no lane by design (a "previewed" bar would be a new feature).
LEAD RULING 2026-11-05: choreoGRAPH agent may set up PROP + CAMERA routes (lifts 2026-10-12 "characters only"): "now. by film industry
standards, i needed this last year". Running: python agent (proposal mirrors for follow / bank / camera follow / clearance / aim,
propose_ops handles + integrity, theatre_tools.json regen, new skill choreograph-vehicles-cameras) + unreal agent (ghost preview /
tray proposal display for props, cameras, followers). Agent still never writes, bakes, records or accepts.
Gizmo LOCAL mode (lead ask): World/Local toggle - bus ITheatreViewportService Get/SetGizmoCoordSpace, toolbar button after Scale
(FAppStyle RelativeCoordinateSystem_World/_Local), Ctrl+` toggles World<->Local only (STheatreViewport::OnCycleCoordinateSystem),
FTheatreViewportClient::GetWidgetCoordSystem override (last target component's quat; avoids GLevelEditorModeTools ensure), starts
LOCAL each launch (lead 2026-11-05). Write-back unaffected (reads final transform). Prop local axes = rig frame (+Y forward), not red X. UNBUILT.
Ghost proposals C++ for props/cameras/followers + plain-words setting lines: done, UNBUILT; python contract sent to the proposal agent.
Agents-repo prompt given to lead (context cast/selected widened to props/cameras); editor BuildContext change waits for the host.

## 2026-11-05 ~11:30 - ALL VERIFIED, ready to commit
Lead build 11:05: automation 314/314, gate 5bc2920f OVERALL PASS. sc_05 sh002: p3 drag wrote T/O/S (no "kept as a matrix"), ONE Record
(4 takes incl. camera1, camera1 upgraded before the hash) -> no "input hash moved"; agent propose_ops on props + preview rows OK
(lead: "agent passed too"); gizmo Local default OK. Lead commits plugin + theatre_py together.
DONE 2026-11-05: host work landed (lead); editor BuildContext now sends all cast bodies (UNBUILT). WAS NEXT: agents-repo host work (lead's agent: context cast/selected bodies via list_blocking_cast(bodies=...), validator, prompt Limits,
skill offer, AGENT_REFUSED); THEN Theatre editor BuildContext sends props/cameras in cast/selected/take (STheatreBlockingChatLine.cpp
BuildContext, drop the "/chr/" filters) - only after the host ships. Doc 107 phase A (character beats) after that.
