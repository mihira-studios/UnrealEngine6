# CHECKPOINT 2026-10-23 (evening) — run-up / run-off, prop & camera takes, auto-carry; side-by-side step 1 written — RESUME HERE

Previous: `.crew/CHECKPOINT-2026-10-14-choreograph-group.md` (beta frozen 2026-10-15, Theatre-3.3.0 @ 4d49afe, PR #121).
Branch on disk: `TTR-561-choreoGRAPH-polish` (everything below is UNCOMMITTED - no git unless the lead asks).
Beta feedback: the lead handles it in a separate thread. Artist-machine issues (chi sc01 causeway, gandha tilt): disregard here.

## Built and PASSED on the lead's machine today (last build 15:35, log 16:01)
- Automation 148/148 (Theatre.Route incl. AutoGait / RunOffAcrossPass / Kinematic, Theatre.GenAnim 26).
- GenAnim gate sh001 byte-identical **a0384c7a** (covers the navmesh height fix and auto-carry).
- x5 mantle + vault: every check PASS, all hand-offs / hand-backs within a frame.
- trailer_1 course (sh002): RUN-UP m007 (sprint to 616 over 141 cm, +0.35 fr), touchdown 0.000 cm, RUN-OFF 608 -> 500 in 124 cm;
  leg 5->6 "run (auto, carried)"; m008 drop +0.41 fr (was +7.51). The drop lands 252 cm past the GOAL (ruling 2026-10-13: arrives
  at the landing, no walk back).
- Prop take (dirtester_1): Play preview GO, Record wrote a prop take. Camera take (camera1): recorded once.
- Add Marks click-to-place works. Cast picker one-shot + ghost-handle backstop in the build (not yet seen exercised in a log).

## In the batch, built (route-baker/11 2026-10-23)
- Run-up / run-off (route-baker/10), mark UX, prop/camera K1-K9 + 9 review fixes (CLAUDE.md status bullets).
- Navmesh: START/GOAL "prefer the larger component" only within walkableClimb of the anchor's top (TheatreNavRecast.cpp).
- Cast picker one-shot after a successful pick; a click on a mark handle stops the pick (TheatreBlockingMode.cpp ProcessPendingPick).
- Auto-carry (lead: "don't slow down unless the director tells it explicitly ... if the transition is on auto, then let it run
  along and get to the final mark faster"): `TheatreGenAnimSolver::AutoGaitCarriesThroughPass`, Route only, blank travel only;
  an explicit slower leg inside a run-off's reach slows at 502.8 (the bake resumes the run-off). Backups scratchpad\autocarry_base.
- Preview log line gives the reason instead of a bare "solve failed" (TheatreRouteEdit.cpp RunPreview).

## Written, NOT yet built / tested by the lead
1. **Camera aim fix (Python only, needs an editor restart):** a camera aiming at a character with several Route takes now uses the
   take whose recording plays (it read the first take by id, rt_2d1a4876 unrecorded, and refused trailer_1). `theatre_py
   animlib/_route_kinematic.py`; test `test_camera_aims_at_the_recorded_take_of_a_character_with_alternatives`; 71/71 pass under
   Python313. Backup scratchpad\aimpick_base.
2. **Side-by-side step 1 = doc 94 slice S7, baked clearance** + **landing-past-STOP/GOAL amber note** (lead: "yes to both").
   New: TheatreRouteClearance (pure), TheatreRouteClearanceService (editor subsystem: cast -> shown take per member, kept Play result
   else active recording via querylib.get_route_trajectory, cached per artifact), TheatreRouteLandingNote (pure, GMinOffMarkCm 50),
   setting UTheatreGenAnimSettings::RouteClearanceWarnCm = 68 (<= 0 off; "Route" category, no CVar, in no fingerprint - verified);
   card rows (STheatreBlockingActorTab), viewport alert line (TheatreRouteEdit DrawLines, ProximityColour), "Too close: ..." in the
   batch summary (TheatreBlockingBakeController). Tests Theatre.Route.Clearance.{Episodes,ShotRangeOnly,ThresholdSetting,
   SameCharacterNeverPaired,MarkSpanAndWords}, Theatre.Route.LandingNote.Describe. Backups scratchpad\s7_base.
   Agent's choices: row on the card of the mark the character is heading to (leg from preview times); viewport line only while a tab
   observes; a cut-off take is not checked past its stored frames; "within N cm" rounds up.
   Risk: kept result = proxy mesh world position, recording = artifact root joint - should agree; if not, a crossing warns only
   before or only after Record.

## Lead's test list for the next build (full blocks in the conversation of 2026-10-23; gate block = RUNSHEET-2026-10-12 block 1 +
## `Theatre.GenAnim.Bake.LegacyRange 1`, then ru_gate_diff.py)
1. `Automation RunTests Theatre.Route` + `Automation RunTests Theatre.GenAnim` - all pass incl. Clearance / LandingNote.
2. GenAnim gate sh001 -> a0384c7a.
3. Two crossing characters on sh002: Play -> one amber row on each card, one viewport line, "Too close" in the summary; Record ->
   warning survives, log `clearance: N close stretch(es) in the shot`, distance about the same; Route Clearance Warn Cm 0 -> gone.
4. trailer_1 m008 card before Play: "Warning: lands 2.5 m past m008 - set the leg into it to walk, or move the mark".
5. camera1 m003 Aim "Look at…" trailer_1, Play -> preview `ok`, camera turns to trailer_1.
6. Cast picker: pick a character -> picker stops; click a mark handle -> no toast, handle selected; pick the ground -> toast, stays on.

## Resolved today
- **Input-hash test failure = environmental.** USD 0.25 (rez OpenUSD-25.05 / 1.39.3) returns typeName "__AnyType__" for typeless
  `over` specs, USD 0.26 (editor 0.26.3; C:\Python\Python313 has 0.26.8) returns "" - `_route_shot.spec_tree` hashes it raw.
  Editor hashes unchanged. **Run theatre_py pytest with C:\Python\Python313\python, never the rez USD 25 builds** (memory
  reference_theatre_py_test_python). Offered, not applied: normalise "__AnyType__" -> "" in spec_tree (no-op under USD 26).

## Side-by-side traversal (current track, before fights) - plan `.crew/design/94-side-by-side-traversal-plan.md`
Lead decisions (doc 94 "Resolved 2026-10-23"): sync at named marks only; named leader, only the follower adapts; clearance = warning;
storage on the follower's mark (leader take, leader mark, offset); early follower = authored elastic beat, else slower (never below
natural walk), else AMBER (no automatic wait at a stop - main agent's amendment, lead "agree"); clearance 68 cm; sped-up gait carries
on after a synced pass. 3+ characters = more links (star / chain / per-mark leader), leaders solved first, loops not offered,
follower syncs to the leader's actual arrival; UI word "Arrive with", never "group" (groups join islands, which do not bake) -
MAIN AGENT's design, explained to the lead, not explicitly confirmed.
Order: S7 (written) -> **S1 next** (sync attributes on the follower's mark + set_route_mark_sync + proposal mirror, Python) -> S2 ->
S3 -> S4 (+S5) -> S6 -> S9; S8 after S4. ~8.5 agent-days total.

## Known open items
- A run -> walk change at a PASS with no run-off is still an instant speed change (preview and bake agree).
- Startup: assetlib asks the records API for table "asset_types" -> 400 "Unknown table" (asset browser empty); cv2 missing for
  CameraCalibrationML. Engine ensures at startup (EditorModeTools singleton, USD level-sequence ParentNode) - not Theatre.
- Route-row eye toggle stub; camera with no mesh may have no handle; Niepce guard disk-scan only; x5_rb_identical forced-reference;
  oblique traversal spike; long-jump falling loop; undo barrier for a whole Play/Record batch; tilted-character card warning (offered).
- Track 2 after side-by-side: fights (shared multi-character sim, directed contact, strikes from the lead's takedown catalogue).
