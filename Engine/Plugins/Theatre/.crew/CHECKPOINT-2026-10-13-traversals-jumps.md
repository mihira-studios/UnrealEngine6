# CHECKPOINT 2026-10-13 (night) — RESUME HERE

## UPDATE 2026-10-14 (morning)
- Built + verified: mantle hand-back fix (bake 8.986 s vs preview 8.992 s, -0.14 fr; hand-off -0.48 fr); vault unchanged (OVERALL
  PASS); Route.Montage + Clips.Traversal 10/10; jump spike after the doc 90a Blueprint edit: J-P1 PASS (walk, run, launch), the ABP's
  chooser (BlendStack, not motion matching) picks Jump_F_Start_* / Jump_F_Land_* itself. Run J-P2 "FAIL" = the 146 cm walk-on brakes
  at once, so the chooser rightly picks Land_Stand (test geometry, not the ABP). No fall loop is ever picked - needs the lead's eyes.
- Flight numbers on the 2 m gap: walk momentum 1.00 s / apex 122.5 cm; walk launch 1.01 s / 125.9 cm; run momentum 0.40 s / 19.9 cm.
- Lead ruling "absolutely": hold movement input through a mantle / climb whose top mark is a PASS. WRITTEN, UNBUILT (driver
  SetHeldInputDirection, ModelTraversalStop/ReadTraversalFacts/ResolveTraversal flag, baker hand-off, route-baker/5, test
  Theatre.Route.Montage.Content.StandMantleHeldInput). Untestable on dirtester_1 (98 cm top) - needs a bigger obstacle on sh002.

## UPDATE 2026-10-14 (evening)
- Built + verified on the lead's machine: whole course plays (vault/hurdle, mantle walk+run, climb from a top, gap jump carry, 350 cm
  drop; landing errors 0.000 cm; PLAYBACK GO). Open defects (agent investigating): bake drifts +4 fr per leg starting on a top
  (jump +7.7..+20 fr); hurdle hands back 38 cm short at Z 10.3.
- Lead: "All of it" - choreoGRAPH agent to current rulings: agents repo rewrite + theatre_py skills/raycast read tag/preview
  pass-through (python agent); tray chat -> Jeeves (unreal agent). AFTER the drift fix: C++ vault suggestion gains "accept"
  {insert_before_mark, mark_location, event{kind, obstacle_path, cross_point, cross_direction, pinned}} (contract fixed by main agent).

## UPDATE 2026-10-14 (afternoon) — ONE build in progress (lead: "one build, keep going"), nothing built
- Written: held input (route-baker/5); legs from a top (doc 91 step 1); Play slices 1-2 (doc 92); Python jump records (doc 91 5a).
- Written too: Play slices 3-5 (batch, Record, drop rules); jump steps 2-4 (planner/preview/tray).
- DONE: jump 5b written (route-baker/6); the jump bakeable flip RE-APPLIED in theatre_py (131 tests pass). Two code reviews
  running (non-baker, baker); then triage + the lead's build.

Supersedes CHECKPOINT-2026-10-12-route-bakes.md (its top UPDATE blocks are history; read it second for older rulings).
Nothing is committed (no git unless the lead asks). The lead builds and runs everything; agents never build.

## Standing rules (lead)
- Agents never build/run Unreal; the lead builds and does visual QA. Reviewers report only; triage + ASK before applying.
- No git. Never invent lead rulings/quotes. bb3 sq01 off-limits. Never edit cam_<scope>.
- Full pasteable command blocks (the RUNSHEET CVar block + the command), never deltas. Plain words, no slice codes.
- Test shot: cor **sc_02 sh002** via `.crew/scripts/test_target.py`. GenAnim gate stays on **sh001**
  (scaler_1 genAnim_9d16accf, **md5 a0384c7a**, `ru_gate_diff.py`). rb_lib now refuses if the entered shot != SHOT.
- Never raise SystemExit in editor-run scripts (can take the editor down) — use RuntimeError.

## Verified on lead builds today
- Stop-creep fix + arrival rule; gate a0384c7a ACCEPTED. Run-up groundwork (BAKE CODE CHANGED out-of-date rule,
  route-baker/3, navmesh +1240 cm). lookAround bakes (13 idle-break clips; beat_clips.json). choreoGRAPH tools
  (resolve_landmark, list_blocking_cast, propose_ops all-or-nothing + require_integrity, bakeable, history, read tags).
  M5 camera-take tools T1-T4 (M5 ALL OK; doc 87). Climb/fall spike CSVs MATCH after the montage lift (vault spike pose
  columns differ from the stale 10-10 ref; player columns 717e82d5 match).
- **Stored VAULT Route bake PASSED** (sh002, dirtester_1): hand-off -0.23 fr, landing +0.10 fr, determinism 0, readback
  0.074 cm. No-traversal Route bake identical to pre-X5 over all 889 common rows (different takes; script now matches by take).
- Automatic MANTLE bake FAILED once (stop mark too close; take-off behind it; hand-off never fired) -> fixed, UNBUILT.

## Lead rulings today (doc 89 end + doc 86/88/89/90 rulings blocks)
- choreoGRAPH chat: a header button opens its own small window (styled like the viewport pill); placeholder, will go to Jeeves.
- Agents repo plans; Theatre compiles via propose_ops (all-or-nothing, require_integrity default True); bakeable per kind;
  proposal history; skills split (domain skills in theatre_py/skills, behaviour in the agents repo).
- F1 (multi-character island sim) PARKED; shove waits for it.
- Traversals: mark ON the obstacle; WALK AROUND by default; vault/hurdle DETECT AND SUGGEST (Accept adds a mark on the box);
  mark ON TOP = AUTOMATIC mantle/climb (nothing stored); stored event = override; sizes are GUIDELINES (amber warnings);
  mantle->climb by height (150 cm split, D4); landing at/past the top mark = ARRIVAL (no walk back); hurdle BAKEABLE.
- `fall` beat: last beat of the last mark only (validity); not bakeable yet.
- Validity, not edit blocks: posture/ordering rules (sit/stand, starts-seated, untilShotEnd-on-GOAL, endBehavior-last,
  fall-last) make the take INVALID with a reason; never refuse the edit.
- Jumps: jump-down AUTOMATIC; the lead makes the Blueprint in-air edit (doc 90a); `jump` ADDED to the vocabulary now
  (leg event, always pinned to the landing; not bakeable; never a beat).
- Misnamed take files: "rename properly" (script + C++ retarget).

## UNBUILT — the lead's next build (test list = the coordinator's last message in the session; summary)
1. Gate (sh001) + ru_gate_diff. 2. Automation: Theatre.GenAnim.Solver, Theatre.Route (crossing, traversal plan, approach
   clip, jump rules...). 3. sh002: rb_playback_bake/check + x5_rb_identical. 4. x5_vault_bake/check mantle (standing clip
   re-selection or a quick plain refusal). 5. x5_vault_bake/check vault (unchanged). 6. Tray by hand (auto mantle pill,
   vault Accept, fall). 7. sh001: Blueprint edit (doc 90a) then `Automation RunTests Theatre.Route.Jump` and
   `Theatre.GenAnim.JumpSpike 266.4 541.2 15 573.2 1214.6 15` (+ chain=montage, gait=run, flight=launch; traj=path only
   if J-P2 fails). 8. Fresh editor on cor, no shot entered: `rename_misnamed_takes.py` dry run, then `apply <seq>/<shot>`
   per shot (sc_02 with `noreflatten`), then dry run again = nothing to do. 9. Re-enter sh001, jump spike again (cross-launch).
- Contents: mantle hand-off fix + standing-clip-on-short-approach (TheatreGenAnimBaker, TheatreRouteTraversal, Solver);
  landing-as-arrival (TheatreRouteCrossing::ResolveTopArrival, SolveWorld, Baker, Preview); stitch fix
  (MarkWaypointIndex[0]=0, compile review); fall vocabulary + tray "+ Beat fall" + PlanBeat fall branch; jump seam
  (proxy InAir/JustLanded/LandVelocity getters, predictor arc branch, TheatreRouteJump owner, TheatreJumpSpike,
  TheatreJumpArc.h) + `jump` vocabulary; waypoint/anim take path retarget (UTheatreCameraTakeLibrary::RetargetTakeFile;
  coordinator fixed its ForEachObjectWithPackage flag arg); DCC naming fix in theatre_py (shot_layout_shape,
  save_animation, import_camera_animation); docs (CLAUDE.md choreoGRAPH section, skills, doc 86).

## Open decisions for the lead
- Jump flight rule: distance / entry speed (doc 90; Relaxed walk 179 cm apex, run 20 cm) vs fixed 500 cm/s launch —
  decide after the spike prints both.
- Gait style: speeds default Neutral (`Theatre.Nav.Gait.Style 0`) while the ABP uses GASP's Relaxed set — switching
  changes the gate md5.

## Next (after the lead's test)
- Jump integration: jump-down / jump-across detectors (lift "no climb-down"), a jump traversal piece in SolveWorld, the
  bake driving FJumpOwner, record rows, bakeable flip, tray "Leave by: drop" / "jump available".
- Fall bake (ragdoll at the reaction notify, rest, hold; determinism window 0.5 cm / 1 deg designed in doc X1 report).
- Vault suggestion should carry its pin (agents repo can then accept without the preview round-trip) — TheatreRouteTraversal.
- Minor (compile review): unity-build `using namespace` leaks (TheatreRouteTimingTest.cpp:23-27, TheatreGenAnimBaker.cpp:430);
  cache CheckTraversal per card; one obstacle-path resolver for tray + planner; landing within 1 cm of O -> clearer error.
- F1 (parked): research doc 88; decisions D1-D4 recommended (bake whole island; all-or-nothing activation; one shared
  range; detect = bake warning).
- Backlog (older): SetEndFrame hard-codes 24 fps; ActivateTake rollback limit; test_author_kit_item failure; leftover
  test takes on sc_02 sh001/sh002.

## Docs written today
84 montage beats, 85 run-up, 86 (+ agents-repo response, Theatre response, rulings, handoff, Theatre build sections),
87 M5 camera takes build, 88 F1 island research, 89 + 89a traversals (rulings block at the end of 89), 90 jump research,
90a jump Blueprint pin sheet; reviews/2026-10-13-compile-review.md.
