# CHECKPOINT 2026-10-12 (late) — RESUME HERE

Supersedes CHECKPOINT-2026-10-12-ragdoll-spike-B2-S4.md as the resume point. Full history: RUN-STATE-directed-blocking.md
(tail). Nothing is committed (no git unless the lead asks).

## Standing rules (lead)
- The lead builds and does visual QA; agents never build. Reviewers report only; Claude triages and asks before applying.
- Full pasteable command blocks, never deltas. A pasted console block runs in ONE frame.
- Never invent lead rulings/quotes. bb3 sq01 off-limits. Never edit cam_<scope>.
- **No slice / decision codes in messages to the lead** (LD-1, C3, X10...): say what the thing is in plain words.
- The lead does not want long spike re-runs; keep tests short. Prefer `py "<script>"` over multi-line Python pastes.
- UE Python: import is `from scripts.theatre_dispatch import theatre_dispatch`. A `bool` UFUNCTION with out-params comes
  back as outs only (None on false) - theatre_py utils/ue_bridge._bool_and_outs handles it.

## Verified today (all on lead builds, cor sc_02 sh001 unless noted)
| Area | State |
|---|---|
| Ragdoll production path, get-up, two-launch determinism | PASSED (R1-REG, G1, G5; G1 identical across launches) |
| Climb-top early-stop model | PASSED (3a/3b/3c) |
| Shot-sim session lift (B2 S3-S7) + CR2 review + CR2 fixes | PASSED; md5 5ec6733d throughout |
| Sim range (B3) + review top-up fixes | PASSED legacy (md5 5ec6733d) + extended on sc_01 sh003 (neighbour clips unchanged). B GATE CLOSED |
| Route take projection + arc repair on load | PASSED (ensure_route_arcs / ensure_direction_arc wired) |
| Solve preview (BA1) | PASSED (4.048 / 6.798 / hold 2.75 / 9.799) |
| Landmark list (BA2), faceOffset helper (A6) | DONE (pytest 9 / 175 passed) |
| Agent proposal layer: model (BA3a) + ghosts/tray/undo (BA3b) | PASSED incl. visuals (ghosts, path, tray, Accept/Reject, Ctrl+Z/Y) |
| AgentBridge /exec open-transaction gate | written + built (no dedicated test) |
| Activation moved out of GenAnim (TheatreCharacterActivation) | PASSED (md5 5ec6733d, "activated (D8)") |
| Shared per-beat timing (TheatreRouteTiming) | 11/11 automation tests PASS; preview script re-run pending (script fixed to pick its own take) |
| Manual beat/mark editor in the Blocking tray | PASSED: gait, add idle/turn, reorder, length edit, handle drag, undo/redo, refusal. Edits 20-60 ms, preview ~75 ms |
| W0 Waypoint goldens | captured + committed by the lead |

## Lead rulings today (verbatim where quoted)
- Stage collision: point instancers (BG foliage) excluded.
- Blocking agent: "ghost marks", multi-character in v1 ("actually, include multi characters in v1 of the agent"), "no
  bakes", "characters only", hand-edit ghosts OK, agent edits BLOCKS not takes, beats + events + marks. Undo on Accept: yes.
- Route props face local +Y along travel ("confirmed"; Waypoint's Face Path points +X - measured on dirtester_1).
- Hard cap: take is CUT OFF mid-route and written ("i prefer the take to be cut off mid route").
- Pre-shot frames: STORED, symmetric ("let's store keys pre 1001 ... symmetric"). Cache = sim range = [shot start - 5 s,
  max(shot end + 5 s, settle) capped at shot end + 15 s]. Mark/beat times stay relative to the shot's first frame.
  Claude default (two-way): only extended-range bakes (all Route bakes; GenAnim with LegacyRange 0).
- "not reached" format: take-level outcome complete|cutOff + cut-off time; unreached marks carry no times ("ok").
- Run-up facing = run-up direction; run-up length = accel distance + 1.0 s cruise, capped to the pre-roll ("yes", "yes").
- No stopgaps: stacked beats play in authored order; the beat schedule is part of the Route character work.
- One character baker with two take adapters ("accepted") - all bake locks are keyed on UTheatreGenAnimBaker.
- Manual edits apply immediately with normal Ctrl+Z / Ctrl+Y ("yes, apply immediately").
- AgentBridge transaction fix: "yes". Extended-range pre-roll unrecorded: superseded by the pre-shot-frames ruling.

## NEXT (proposed to the lead, awaiting "go")
1. Beat playback in the simulation (character plays each mark's beats in authored order via TheatreRouteTiming), with a
   second preview pass that times face-direction / face-target turns from the solved path's arrival direction.
2. Route bake record in Python in the ruled format (cache frames incl. pre-shot, outcome, unreached marks without times,
   shot length at bake time for staleness) + docstring fix.
3. Route bakes end to end on the baker (parity vs GenAnim, readback, activation, cancels, bake lock).
4. Run-up: research pass, then build. 5. Walk-on (later).
Also queued: cut-off mid-route (B3b) + shot-length staleness (same record-format work as 2); BA4 the blocking agent itself
(prompt, tools, prompt bar, regenerate theatre_tools.json, landmark-miss fallback); proposal replay cost; tray tidy.
Optional, lead to say: pick older bake versions on activation.

## Open / backlog
- UTheatreShots::SetEndFrame hard-codes 24 fps (pre-existing; extended range refuses non-24 stages meanwhile).
- ActivateTake rollback cannot restore the previously active payload (pre-existing, ticketed).
- test_author_kit_item.py::test_generated_item_structurally_matches_real_cube fails (likely pre-existing, unconfirmed).
- Older lead decisions: get-up rest rule doc71 vs GASP; SNAPSHOT HOLD threshold; CLAUDE.md "94 tools" -> 179+.
- Test leftovers on disk (sc_02 sh001): Route takes camera1_ce193748 (C1), paler_1 rt_9a0aa86f (BA1), rt_0e8a1138
  (proposal + manual-editor tests); Cal_1 sc_01 sh003 carries an extended-range bake (drift badge under LegacyRange 1).
- Production TODOs: disable montage auto blend-out on the production path; previous-pose capture (with the ragdoll fall work).
- Lead-owned: M1 / SP3 / SP4 (doc 79).

## Test scripts (.crew/scripts/)
ba1_preview_test.py (preview vector; picks its own 3-mark [idle, turn] take), b3_clip_snapshot.py (neighbour-clip check),
ba3b_a_open.py / ba3b_b_second.py / ba3b_check.py (proposal), re1_dump.py / re2_refusal.py / re3_roundtrip.py (manual editor).
Gate bake block: RUNSHEET-2026-10-12.md block 1 + `Theatre.GenAnim.Bake.LegacyRange 1` -> md5 5ec6733d.
Pose floor: scratchpad pose_floor.py with the engine Python 3.11 + usd-core wheel (v019 reference, 0.046939 deg).

## Design docs written today
76b (sim range), 79 (lead steps), 80 (blocking agent brief), 80a (solve preview research), 80b (proposal layer),
81 (Route character body; lead rulings block at the top).
