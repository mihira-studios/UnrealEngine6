# CHECKPOINT 2026-10-23 (evening) — run-up / run-off, prop & camera takes, auto-carry; side-by-side step 1 written — RESUME HERE

## LATEST (2026-10-23 late evening) - read this block first
- **Step 1 + landing note BUILT and PASSED** (log 18:58): automation 154/154 incl. Theatre.Route.Clearance.* and
  LandingNote.Describe; gate a0384c7a; paler_1 / scaler_1 "within 63 cm at 2.2 s" on Play AND the same on Record (kept result
  and recording agree - the risk is closed); lead checked the cards visually. Camera look-at on trailer_1 (Python fix) NOT yet seen
  in a log since the restart - one Play on camera1 still to do.
- **Scene-root pollution (found by the lead):** quitting the editor INSIDE sh002 left `sc_02_scene.usda` SAVED with sh002's lay
  sublayered (+ its takes and edits); next session sh001's lay went in UNDER it (enter_shot only strips scene_clips), so sh002's
  camera1 / trailer_1 animation played in sh001. Lead cleaned the file by hand. **Agent RUNNING** (backups scratchpad\shotguard_base):
  (1) enter_shot strips any other shot's `_lay_vNNN.usda` (one shared helper with exit_shot) + toast; (2) opening the scene cleans
  a polluted root in memory + toast; (3) lead chose **option (a)**: quitting / leaving Shot Design while inside a shot runs the
  normal exit_shot first (save edits, refresh the clip, root back to [scene_clips, master]) - agent first finds what saved the root.
  **Guards WRITTEN, UNBUILT** (agent report): the root was poisoned BEFORE every kept log (ORPHANED "references 2 layers" in sh001
  from 08:35 UTC on); quit-time savers ruled out here (USDCore.ini ShowSaveLayersDialogWhenClosing=NeverSave); most likely writer =
  `UTheatreTimeline::SaveScene` (Save button inside a shot saves the dirty root). Built: `stagelib/_shot_root_guard.py` (one lay
  matcher), enter_shot / enter_shot_design strip + `[shot-guard]` warning + toast (`UTheatreStatics::ShowUserNotice`), exit_shot_design
  strips, `save_root_layer` + SaveScene refuse a SCENE root carrying a shot lay (shot roots legitimately sublayer their lay),
  `UTheatreTimeline::LeaveShotBeforeStageChange` from the launcher (`LeaveShotForEditorShutdown`, TheatreEditorRun.cpp), from
  TheatreOpenUsdStage, and an OnPreStageChanged backstop. 18 new pytest pass; full suite 2425/1 (old kit-item failure). Backups
  scratchpad\shotguard_base. OPEN: `UTheatreShots::GetShotLayoutLayerPath` returns the FIRST lay - while polluted, sh001 takes may
  have been written into sh002's lay (paler_1 / camera1 route files exist under BOTH sh001 and sh002 takes dirs) - audit; offer to
  fix a poisoned file on disk; Set Design unguarded; NeverSave for all projects; ExitToSceneView should call the new function.
  Audit done by main agent: each shot's lay references only its own shot's take files - no cross-written takes.
  **Lead 2026-10-24:** on-disk fix NOT needed (file fixed by hand); YES NeverSave shipped for every project; YES guard Set Design
  entry; YES GetShotLayoutLayerPath matches by shot name. Round 2 WRITTEN, UNBUILT (backups scratchpad\shotguard2_base):
  new `Engine/Config/BaseUSDCore.ini` ([/Script/USDClasses.UsdProjectSettings] ShowSaveLayersDialogWhenClosing=NeverSave - every
  process on this engine; a project DefaultUSDCore.ini or a per-user Saved USDCore.ini can still override); exit_shot_design (= Set
  Design entry) warns + toasts; TheatreOpenUsdStage heals a polluted root on open (other SetRootLayer callers not covered);
  `UTheatreStatics::GetShotLayBaseName` (one C++ lay-name rule) + GetShotLayoutLayerPath matches `{seq}_{shot}_lay_vNNN` or returns
  "" (callers' Python handlers not audited for an empty path); `UTheatreTimeline::ExitCurrentShot` shared by ExitToSceneView and the
  quit path. Pytest 23/23.
- **Enter a shot = free perspective view, WRITTEN, UNBUILT** (lead: "when we enter a shot, can we switch to the default
  perspective camera"): `STimelineOutliner.cpp` - Construct calls `ActivateCameraForShot(..., bPilot=false)` then
  `ClearPilotActor()` (skipped while the Camera Console or a VCam session owns the pilot; restores the pre-pilot free view);
  `HandleStoreSelectionChanged` ignores Programmatic selections (it re-piloted a tick later). P still toggles; eye icon / make
  active still pilot. Backups scratchpad\enterview_base. Watch: anything that relied on a programmatic camera selection piloting.
  Lead checks: enter sh002 from scene view -> free view, camera selected; P toggles; eye icon pilots; switch shots while piloted ->
  free view back; Camera Console keeps its pilot across a shot switch; PIP inset still shows.
- 2026-10-24: lead built round 1+2 guards + perspective view: 154/154, gate a0384c7a, quit inside sh002 -> `[shot-guard] ... left
  the shot first`, scene root untouched on disk (still 10-23 18:58, master only), sh002 edits + clip written at quit. Lead skipped
  the remaining manual checks ("start with the rest"): reopen->sh001, Save button inside a shot, perspective view, picker, camera
  look-at - all unverified in logs.
- **Side-by-side started 2026-10-24:** S1+S2 (Python: sync attrs on the follower's mark, set_route_mark_sync + proposal mirror,
  dependency link + hash token, problem codes, not-bakeable entry; backups scratchpad\s1s2_base) and S3 (pure C++ TheatreRouteSync
  re-time function + Theatre.Route.Sync.* tests; scratchpad\s3_base) - BOTH WRITTEN. S1/S2: attrs theatre:route:sync:{leaderTakeId
  (string GUID), leaderMark (token), offsetSeconds (double, 0 never written)}; bake-record theatre:route:bake:sync:leaderArriveSeconds
  (S6 writes it); tools set_route_mark_sync (write-stage) + propose_set_route_mark_sync (proposal), 226 tools; dependency kind
  syncMark; hash token {"sync":[followerMark, leaderTakeId, leaderMark, leader recorded arrival|null]}, unsynced hashes pinned
  byte-identical; codes SYNC_BROKEN / _SAME_CHARACTER / _NOT_CHARACTER / _ON_START / _IN_ISLAND / _NOT_BAKED_YET (live now: a synced
  take is unbakeable until S6); LEADER_CHANGED state; pytest 2470/1 old; doc 94 section 12 "as built". S3: TheatreRouteSync.{h,cpp}
  RetimeForSyncs + 14 Theatre.Route.Sync.* tests (unbuilt). OPEN QUESTION to the lead: early auto followers usually end amber (can't
  go below natural walk) - main agent recommends the amber card telling the director to add a wait / slow a leg.
  Then S4 (+S5) -> S6 -> S9; S8 after S4.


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

## 2026-10-24 later - rulings + agents running
- Lead: early followers on auto stay AMBER ("yep let them be amber").
- Lead wants MULTI-CHARACTER authoring (select N characters, click = a side-by-side row of marks, leader picked in the tray,
  move-together while selected, director chooses sync every mark vs stops/goal only). Recorded in doc 94 section 13. It was NOT in
  the plan (section 4.4 had only the per-mark pill); I said so to the lead.
- Running: S4 preview wiring agent (backups scratchpad\s4_base, writes doc 94 section 14) and a research/design agent for the
  multi-character UX (doc 94 section 15, no code). S5 (tray) will be re-planned from section 15.
- Lead: group editing + solving is a BETA BLOCKER; the tray UI/UX may be redesigned (quote in doc 94 section 13). Design agent's
  scope widened to the whole tray (cast view, row edits, Play/Record for a group, what "group solve" means without contact).
- Lead: beta = "side by side plus group editing, fights after".
- Lead (revised): fights in beta too; side by side + group editing written TODAY, lead sends takedown catalogue tomorrow morning,
  "we complete this by tomorrow". Fight v1 research agent running -> doc 95 (hypothesis: no shared sim; sync + paired beat).
- Group-editing design landed: doc 94 section 15 (Cast view, rows, 10 slices). Q1-Q3 taken as MY calls per its recommendations
  (travel time leader only; Play/Record still every dirty take, selected first; Cast view replaces the Scene placeholder).
- Running: S4 (preview), group slices 1+2 + OrderCast leaders-first (scratchpad\group12_base), Python row-sync atomic +
  sync_basis (scratchpad\rowsync_base, doc 94 section 16). Waiting on S4: group slices 4/6 (seams in TheatreRouteEdit), S6 bake.
- Group slices 1+2 + OrderCast WRITTEN (unbuilt): TheatreRouteRow (Public header), shell-state group fields + mode wrappers,
  OrderCast(Cast, SelectedTab, LeadersOf map, Group). Agent's pushback ACCEPTED (mine): a "leaders of" map instead of bake_order,
  because bake_order is a total order and would kill the selected-first tie rule. LEFT OPEN: the Route projection
  (TheatreRouteTake.cpp) keeps no dependency_edges, so the caller passes an empty map -> Play/Record order unchanged until wired
  (do it with S6/S9). Tests: Theatre.Blocking.Group.SelectionRules, Theatre.Route.Row.* (8), Theatre.Route.Buttons.OrderLeadersFirst.
  Do NOT hand the lead a build until S4 lands (it is mid-edit in TheatreRouteEdit.*).
- S4 preview WRITTEN (doc 94 s14; Python picks leader time in querylib/_route_sync_preview.py, C++ TheatreRouteSyncPreview
  re-times; <=3 planner calls per take; view fields FTheatreRouteMarkView::Sync / FollowedBy). Python row-sync atomic + sync_basis
  WRITTEN (doc 94 s16, 2514 pass / 1 known). I changed STOPS_KINDS to include GOAL_PASS (walk-on goal is the goal; MINE).
- Fights: doc 95 written + lead answers recorded at its top (ragdoll yes; early attacker slows then waits, contact only;
  standing takedowns last beat only). Catalogue = `pairs` in beat_clips.json (id,label,strike,psia,direction,entry,
  contactSeconds,victimEnds,attackerEnds; optional offsetOverride).

---
## 2026-10-24 (late) - build block handed over; lead: "agree on all three, go"
- Lead agreed the main agent's calls: (1) under "stops", a walk-on goal (GOAL_PASS) counts as the goal and syncs;
  (2) a takedown is anchored on the victim (attacker placed from the victim; a standing victim's start mark can't be synced/moved).
- Build block given: tests Theatre.Route.Sync+Theatre.Route.Row+Theatre.Blocking.Group+Theatre.Route.Buttons, then gate (md5 a0384c7a).
- Next wave launched in HOLD mode (read + draft in scratchpad only) until the lead says "compiled":
  group slice 4 (UTheatreRouteGroupService + build row + seams S-A/S-B/S-C), S6 (bake synced takes), fights C0 probe + C2 pure.
- Backups at go time: scratchpad\wave3_base\.

## 2026-10-24 (evening) - first test run: 34/39 pass, GenAnim gate PASS a0384c7a. Fixes (unbuilt), backups scratchpad\fix_base\:
- Theatre.Blocking.Group.SelectionRules: TryParseSyncPolicy used FString == (case-insensitive) -> CaseSensitive Equals (TheatreRouteRow.cpp).
- EarlySlowsNeverBelowWalk + TwoSyncsInMarkOrder: ROOT CAUSE solver - BisectCruiseForFixedV1 / BisectCruiseEndingAtOwnCruise floored the
  cruise search at the carry-in V0, so a TIMED leg after a faster PASS could never be slower than the carry-in (untimed legs drop instantly).
  New FSolveParams::bTimedLegMayCruiseBelowCarryIn (Route only, set in TheatreGenAnimSolveWorld with the carry flag) -> route-baker/12 (MY call).
- ExplicitGaitStaysInBand (walk early): SyncMeasureSpan's plain snap only widened; now snaps an edge within 10 ms onto plain both ways.
- VerifyOnce case 4: test assumed the residual is late; the stub's longer path with authored times lands early. Test now accepts either way.

## 2026-10-25 - wave 3 applied (lead: "apply all the drafts now ... my decision"), agent builds + runs itself (lead, "next couple of sessions", cor sc_02 sh003)
- Applied: slice 4 build row (S-C seam kept but NOT switched on until slice 6 - MY call), S6 synced bake (C++ by main agent; Python by a
  python-engineer agent; leader-arrival compare with a 1e-6 s tolerance - MY call), fights C0 probe + C2 maths. Backups scratchpad\wave3_base\.
- New console: Theatre.Shell.ShotDesign [0|1], Theatre.Shot.Load <shot> (TheatreEditor.cpp, same code as the clicks).
- Unattended runs: .crew/scripts/agent_driver.py + a plan JSON; boot via UE_PYTHONPATH=<dir with init_unreal.py> (NOT -ExecutePythonScript:
  the Python plugin QUITS the editor when that script returns). Theatre.exe faults in stock shutdown (GLevelEditorModeTools) after QUIT - harmless.
- Run 1 results: 80/82 tests pass; GenAnim gate PASS a0384c7a (determinism 0.0000 cm); fight probe L1 L3 L4 L5 PASS:
  ragdoll runs + records in the editor world (victim pelvis drops 72 cm, rest at ragdoll step 141, recorder ratio 1.008).
  OFFSET: model "gasp" (role Origin, GASP's own) is RIGHT - attacker 91.4 cm behind, closest hand_l->spine_03 22 cm at attacker clip 1.03 s;
  "track" puts the hand 108 cm away. The kill-shot worry (attacker spawns inside the victim) is closed.
  L2 "advance error" was the takedown montages' authored RateScale 1.2 (GASP pace): clip time = 1.2 x real time. Catalogue contactSeconds
  must say which clock (MY default: clip seconds, as the probe reports). Probe check fixed to expect RateScale.
- Failures fixed (rebuild + rerun pending): Fight.Pose.BehindTheVictim (FRotator::RotateVector's approximate SinCos, ~1e-7; now exact
  sin/cos), Route.Sync.VerifyOnce clip-switch stub (a longer path no longer misses since route-baker/12 honours authored times; stub now adds
  a hold at m001 on verify).

## 2026-10-25 (later) - wave 4 built + combined unattended run PASSED (main agent builds/runs, lead authorised)
- Lead: "yes go ahead with the batch plan". Wave 4 (4 agents): Cast view + Arrive-with pill + viewport Shift-click (doc 94 17a);
  row drag / row edits / row vault + Theatre.Route.Row.* console (17b); Play/Record closure, re-check, Record reuse, skipped
  leader (17c); fights C1 theatre_py `paired` beat (doc 95 "As built (C1)", 2610 pytest pass, tools.json 231). Main agent added
  console twins Theatre.Blocking.Play / Theatre.Blocking.Record (TheatreBlockingBakeController.cpp). Group contract block in
  TheatreRouteGroup.h written by the main agent first so cast view + rows ran in parallel.
- Combined run (scratchpad plan_combined.json via run_plan.ps1 + agent_driver): 242/242 automation tests (Theatre.Route,
  Theatre.Blocking, GenAnim.Solver, Fight, ShotSim.CompareFingerprints); GenAnim gate sh001 a0384c7a PASS; sh003: 2 rows of 3
  built, Play simulated leader first, followers on "simulated" basis, Record reused ALL three Play results, all FRESH; leader
  m005 moved + re-recorded -> followers STALE ['LEADER_CHANGED'] only (no INPUT_CHANGED: lossless seconds confirmed); second Play
  ran followers only; row gait/travel/beat/re-lay/move/change-leader/delete each one undo step.
- Found: (1) Cast cells have no predicted arrival / late badge (group service reads authored views only); (2) several unrecorded
  takes -> choice falls back to take-id order (Activate refuses NEVER_BAKED) - MY call: newest unrecorded wins; (3) change leader
  leaves row travel time on the old leader. Wave 5 agents: fixes (1)-(3) (doc 94 17d) + slice 10 skill/docs.
- Fights: catalogue due from the lead ("gimme a couple of hours"); contactSeconds = clip seconds (MY call, rate 1.2); C2 timing
  for `paired`, C3 preview/tray (derived attacker pose + PAIR_MARK_STALE), C4a/b bake, C5 ragdoll remain. C4a: a victim take whose
  only beat is a takedown on START must be allowed to bake (MY call; today TAKE_RULES refuse < 2 marks).

## 2026-10-25 (evening) - FIGHTS BAKE END TO END; group editing complete (main agent builds/runs unattended on sh003)
- Wave 5 (Cast view predicted arrivals, newest-unrecorded-take = LEAD AGREED "agree on newest unrecorded take wins, go", change
  leader carries the row travel time) + slice 10 (skill/docs) built and passed the sh003 combined run.
- Catalogue: the lead's 12 takedowns (CSV -> scratchpad csv_to_pairs.py) in Content/Direction/beat_clips.json "pairs.takedown";
  new optional `hits` list (main agent); right-side stand times corrected by the lead (1.15, 1.97). TheatreBeatClips accepts the
  "pairs" section (shape only; BeatClipListHash unchanged).
- Fights C2 (TheatreFightPairs, paired timing, preview `pair` block with derived_attacker / wait_seconds / one-mark victim), C3 tray
  (Takedown... / Attack... / Place-Re-place / card lines; main agent added PairJson / PreviewPairJson plumbing in TheatreRouteEdit),
  C4a victim bake, C4b attacker bake (aim from the victim's recording, pinned to the same play step, start correction), C5 ragdoll
  at the clip's TriggerRagdoll notify, paired flipped bakeable. Verified on sh003: victim clip 3.014 s (planned 3.000), ragdoll
  determinism 0.000 cm / 0.000 deg across two Records, attacker clip on the SAME step 217, correction 0.08 cm, all FRESH; 258 tests;
  GenAnim gate a0384c7a. Main-agent compile fixes: missing namespace brace (TheatreFightMath.h), Yaw shadow, `PI` macro clash;
  OffsetMatchesProbe now suppresses LOGGED errors (a broken TheatreLocomotion StateTree logs on first load).
- Open: (1) Play/Record batch with a pair not yet run end to end; (2) folded-victim pelvis can leave mesh bounds (read-back
  bounds-out, seen once before ragdoll); (3) the lead's visual sitting (Shift-click in Theatre.exe, Cast view, row drag feel,
  preview round hitch ~0.3-1 s per member, takedown look); (4) test_target.SHOT is now sh003 (lead gave sh003 for agent runs).
- 17:10: Play/Record with a pair verified: Play = victim then attacker against the kept victim (same step); Record reused BOTH
  ("paler_1 (as played), trailer_1 (as played)") after the C4b reuse fix (KeptOnProjection: a basis-simulated kept result asks the
  would-be hash once when a leader is mid-commit). 259 tests; gate a0384c7a. NEXT: the lead's visual sitting; then the open list above.

## 2026-10-25 (night) - lead feedback round fixed + verified (21:23 run)
- Lead feedback: cast on open, ties UX, bounds, attacker standing before the punch, tray cards leaking / no scroll / dropdowns /
  verbose text, takedown placement in one action + side from the attacker, agent tools for takedowns.
- Built + verified on sh003: playback bounds (TheatrePlaybackBounds, skin margin 18 cm from vertices, Theatre.PlaybackBounds 0/1);
  cast on Enter = all characters with Route takes; ties chips + lane labels + viewport tie lines (Theatre.Blocking.Ties.*); tray
  round 2 (status in header, compact pill row, takedown block first, resizable 460 default, one-mark victim preview, short wording)
  + cleanups (no "modeled", compact empty cards, no nearest marker); contact mark locked + Attack from side picker + auto re-place;
  attacker approach = slow, leave later (departure delay), arrival trim (floor 80% walk - main agent's call, lead not ruled), arrive
  FACING via an implicit approach point (route-pair/4): sh003 right takedown: turn 0, stood 0 steps, clip on victim's step, correction
  1.63 cm; proposal previews resolve a proposed victim (exact late/early before Accept); querylib.list_pair_catalogue (232 tools) +
  skill recipe; pair_agent_recipe.py 6/6 with exact timing. 279 tests; gate a0384c7a.
- Leftovers on sh003 from tests: an open agent proposal (scaler_1 -> paler_1, Reject it), Bro_1 syncs to paler_1's OLD take
  rt_4873297d (island problem), extra stray takes. Main-agent edit made before backup: STheatreBlockingActorTab "modeled" line
  (undo note in scratchpad wave11_base\main_cleanup\NOTE.txt).
- Lead 2026-10-25: "keep the 80% walk; the 115 deg turn is acceptable." (recorded in doc 95). Bro_1 cleanup requested.
- 2026-10-25 late: Bro_1 cleaned (its link to paler_1's old take cleared, recorded). Post-beta plan written: .crew/design/96-procedural-reactions-block-plan.md (IK "block" reactions; 1-day spike first; Q1-Q3 open for the lead).
- Lead on doc 96 Q1-Q3: "agree with all three recommendations" (previz bar; truncate takedowns at first hit; block only, flinch next). Recorded in doc 96.

================================================================================================================================
## RESUME HERE (written 2026-10-25 end of day, for 2026-10-26)
================================================================================================================================
STATE: the beta scope (lead 2026-10-24: "side by side plus group editing ... fights ... we complete this by tomorrow") is BUILT and
passed unattended editor runs on cor sc_02 sh003. Last full run 21:23: 279 automation tests, GenAnim gate sh001 md5 a0384c7a,
pair_agent_recipe.py 6/6. NOTHING IS COMMITTED (no git unless the lead asks). Branch TTR-561-choreoGRAPH-polish.

What exists (as-built sections are the ledger):
- Side by side "Arrive with" + group editing: doc 94 sections 12-17d + "As built (ties + cast on open)". Cast view (lanes, ties chips,
  Together header), + Row, row drag / edits / change leader (carries travel time), viewport tie lines, cast on Enter = every
  character with a Route take, Play / Record leaders first with re-check + Record reuse (KeptOnProjection fix).
- Takedowns: doc 95 As built C1, C2, C3, C4a, C4b, C4b reuse fix, C5, tray layout + takedown setup, tray round 2, no wait at
  contact, arrive facing + proposal victim, Lead rulings (evening). Catalogue = the lead's 12 entries in
  Content/Direction/beat_clips.json "pairs.takedown" (+ optional hits); only stand bakes. Victim ragdoll at the clip notify.
- Agent: querylib.list_pair_catalogue (232 tools), skill choreograph-multi-character recipe (exact timing in proposals).
- Playback bounds: TheatrePlaybackBounds (Theatre.PlaybackBounds 0/1), skin margin from vertices (18 cm on Manny).
- Unattended tooling now in the repo: .crew/scripts/unattended/ (README there).

LEAD RULINGS today (verbatim, already recorded in docs 94/95/96): "agree on newest unrecorded take wins, go"; "keep the 80% walk;
the 115 deg turn is acceptable."; the visible pre-punch wait "definitely not acceptable" -> leave later + arrive facing; doc 96
(procedural block, post-beta): "agree with all three recommendations".

OPEN / NEXT:
1. Lead's visual sitting on sh003 (he opened it once; cards / ties / takedown were his feedback round, all addressed). On open:
   REJECT the leftover agent proposal (green ghost scaler_1, "scaler_1 walks to paler_1 and punches him in the face").
2. Not seen by the lead yet: viewport tie lines in a crowd, the tray resize grip, Shift-click selection in Theatre.exe, the
   walk-in 115 deg turn on screen (ruled acceptable in principle).
3. Known small items: pair_agent_recipe.py's "gap 3" INFO wording is stale (timing is now exact); out-of-date for an attacker reads
   INPUT_CHANGED, not a "victim moved" reason; Theatre.Blocking.Play/Record console twins added by the main agent in
   TheatreBlockingBakeController.cpp; Theatre.Blocking.Tab added in TheatreBlockingMode.cpp.
4. Post-beta: doc 96 procedural "block" (1-day spike first); walk / run takedowns (catalogue has them, PAIR_ENTRY_NOT_STAND);
   CLAUDE.md "Several characters" section was written before the ties / tray / approach rounds - refresh it.
5. The main agent's build/run permission is "for the next couple of sessions" from 2026-10-25 - re-confirm with the lead.
- 2026-10-26 morning: lead test on sc_02 sh004 - choreoGRAPH agent stopped: the /exec bridge dropped the Python error text (RunDispatch returned empty), so the agent could not see "no open Blocking proposal" and never opened one. FIXED in TheatreAgentBridge.cpp (error = last traceback line in the ok=false reply; backup scratchpad wave12_base). UNBUILT - the lead builds. Also: hand-started mihira_agents.server needs THEATRE_TOOLS_JSON (launcher sets it).
