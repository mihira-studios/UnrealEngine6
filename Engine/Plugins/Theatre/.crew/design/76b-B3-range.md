# 76b - B3 design: the sim range (2026-10-12)

Status: BUILT, not compiled (the lead builds). Sources: 75 (B3 row, B gate), 73-A1 + round 6 (Q11), 64 R5/R6, 66 section 6.2,
76 section 6.1 + the 2026-10-12 addendum. Scope: character, N = 1, `UTheatreGenAnimBaker` through `UTheatreShotSimSession`.
Islands are untouched.

## 1. What `first` and `last` mean

- **Time base.** `t = 0` is RECORD STEP 0 = the shot's first frame = `ShotStartFrame` (1001). Record step `3k` is stage frame
  `first + k`. Sim ticks before step 0 are the pre-roll (held in place, not recorded).
- **`first`** = the shot's first FRAME (64-R5/R6: "a shot starts at 1001"; the start mark is where the actor IS at that frame).
  It is not a mark.
- **`last`** = the shot's last FRAME = `UTheatreShots::EndFrame` (inclusive: sc_02 sh001 is 1001..1121, 121 frames inclusive, a 120-frame = 5.0 s span),
  in record time `LastSeconds = (EndFrame - ShotStartFrame) / fps`. 64-R5: "reach the stop point at least 5 seconds post the
  last frame". It is NOT the last mark's departure: a GenAnim mark has no authored frame, and a take whose move ends at 4 s of a
  10 s shot is exactly the "stops abruptly at the end of the sim" case R5 complains about.
- Read ONCE at StartBake (`Shot->GetEndFrame()`), like the start frame; an `EndFrame <= ShotStartFrame` is a loud StartBake
  refusal under the extended range (never a silent fallback).

## 2. Where the range is applied

| Piece | Where | Under the legacy range |
|---|---|---|
| Types + arithmetic (`FShotSimRange`, `ResolveSteps`, `ResolveEndStep`, `HardCapReached`) | `TheatreShotSimCommon.h` (moved out of the session header: pure, testable without UHT) | defaults == today |
| Pre-roll steps | session `Begin`: `Config.Range.ResolveSteps(Dt).PreRollSteps` (`Config.PreRollSteps` removed: one source of truth) | `Max(1, RoundToInt(GPreRollSeconds / Dt))`, the pre-B3 expression |
| End step, settle, walk-on, cap | baker `SimStep` (the settle predicate is the driver's state, so it stays client-side), calling the SAME range resolved against the SAME `Dt` | `S.EndStep == S.SettleEndStep`, abort cap unchanged |
| Range choice | baker `StartBake`, from `Theatre.GenAnim.Bake.LegacyRange` | |

## 3. Semantics per mode

**Legacy (`Legacy()`; CVar `Theatre.GenAnim.Bake.LegacyRange 1`).** Byte-for-byte the pre-B3 baker: 0.5 s pre-roll;
`EShotSimSettleRule::LegacyCharacterGoalSettle` (after the GOAL action, ground speed < 0.5 cm/s for 0.5 s, end on the next
stage frame); `EShotSimHardCapRule::LegacyAbortAtTwicePredictedPlus10` (ABORT, samples discarded, same text).

**Extended (`Extended(LastSeconds)`; CVar 0).**
- Pre-roll `GRangePreRollSeconds` = 5.0 s, UNRECORDED (see section 5: this is the half of "first - 5 s" that needs no write-side change).
- `PostRollOrSettle`: end step = `max(settleEnd, MinEndStep)` where `MinEndStep` = last + 5 s rounded UP to a stage frame.
  Settled early -> the character idles to last + 5 s. Settled late -> the settle wins (73-A1: "if the animation simming goes on
  longer, let it"). The settle predicate is the legacy N = 1 character one (goal done + still 0.5 s); "no montage / ragdoll /
  get-up" joins it with the members work (C2), not here.
- **Q11 (walk-on).** A walk-on member is excluded from settle: `ResolveEndStep` returns `MinEndStep` from step 0. GenAnim marks
  carry no `endBehavior` (START / PASS / STOP / GOAL), so `bWalkOn` is a constant false today; the rule is implemented and unit-tested
  in the pure function, and Route C2 feeds the flag. A walk-on's end (last + 5 s) is always before the cap, so it never trips it.
- `EndWithWarningAtLastPlus15`: when the end is still undecided at `HardCapStep` (last + 15 s, frame-aligned), the sim ENDS keeping
  its samples and `R.Warnings` gets "hard cap: the take did not settle by last frame + 15s ..." (run 0 only; also a Warning log line).
  **Deviation from 73-A1's literal "not an abort", on purpose:** if the character has not reached its GOAL by the cap
  (`!bGoalDone`) the bake still ABORTS, with the cause. Writing a take cut off mid-route would skip the director's remaining marks,
  and `MeasureMarks` already refuses that later ("the authored stop was never reached"), just with a worse message and after more work.
  This is a two-way door (one branch). BEGIN also warns up front when the predicted take is longer than the cap.
- Hard-cap seconds printed on the existing "solve:" line = last + 15 under the extended range, 2 x predicted + 10 under the legacy.
- New log line after "solve:": `sim range: LEGACY ...` or `sim range: EXTENDED ...` (pre-roll, last frame / step, min end step, cap step).

## 4. The CVar, its default, and the fingerprint

`Theatre.GenAnim.Bake.LegacyRange`, **default 1 (legacy)**. Justification:
1. The B gate and the "pre-B2 take must not show SOLVER_DRIFT" check need the legacy path; with default 1 nothing changes for any user until someone flips it.
2. The extended range delivers HALF of the ruling today (the end side and an unrecorded warm-up). The half that changes what the
   artist sees (stored frames before `first`, the run-up) is stopped on a write-side change (section 5). Flipping every bake to
   a half-delivered range, with a longer take bar, before the lead has run block 3, is the wrong order.
3. Flipping the default is one line (`ECVF` default in `TheatreShotSimCommon.cpp`) - but it shows every take baked under the other value as SOLVER_DRIFT (the fingerprint differs), and B3b + the shot-length staleness fix (CR2 top-up #1) must land first. Extended also requires a 24 fps stage (EndFrame is computed at 24 fps).

Fingerprint (`ComputeSolverFingerprint` enumerates every `Theatre.GenAnim.*` CVar): the new CVar is EXCLUDED by name (as
`VerifyRootDeterminism` is) - otherwise its mere existence adds a line to every take's fingerprint and flips every pre-B3 take to
SOLVER_DRIFT. Instead a `range=ext/5/5/15` part is appended LAST, only when the extended range is on. Consequences: legacy
fingerprint byte-identical; a take baked extended is FRESH while the CVar is 0 and shows the soft SOLVER_DRIFT badge when it is back at 1
(and vice versa) - the correct signal. `GCodeVersion` is NOT bumped (no legacy semantics changed).

## 5. What the extended range stores - and the one thing it does NOT do (STOP item)

The cache keeps `StartTimeCode = ShotStartFrame` and one frame per 3 record steps. So under the extended range:
- **End side:** the cache is LONGER (frames past the shot's last frame, `end_frame` recorded = `first + frames - 1`). No schema, no
  start-frame, no format change - a take has always been allowed to run past the shot (a late settle did it already).
- **Start side:** the 5 s pre-roll is held in place and not recorded. Frames BEFORE `first` (and the run-up behind the start mark,
  64-R6, which needs the solver) are NOT stored. Storing them means `Params.StartTimeCode < ShotStartFrame` and
  `record_gen_anim_bake start_frame < shot_start`, which `TheatreGenAnimTake.cpp` turns into the take's timeline bar and
  `BakedFrameCount`, and the readback / verify frame mapping. That is a one-way-ish data change. **NOT DONE; needs a lead ruling**
  (together with the run-up solver, which is what makes those frames worth storing: with a hold-in-place pre-roll they would be the
  actor standing on the start mark).

## 6. Why the extended range is invisible to neighbouring shots (the B gate's second clause)

Verified by reading, then checkable by block 3 of the run sheet:
1. A shot's value clip is `{shot}/clip/{seq}_{shot}_clip.usda`, written by `stagelib.flatten_stage_for_clip`, which calls
   `_clip_trim.trim_layer_to_shot(flat, shot_start, shot_end)` (lead ruling 2026-10-08, "THE TAKE KEEPS EVERYTHING; THE CLIP STORES
   ONLY THE SHOT"): every time-sampled attribute is cut to `[shot_start, shot_end]` with exact samples AT both edges. Post-roll
   samples are dropped; the clip never holds a sample outside its own shot. (This is why no write-side change is needed for the end side.)
2. The scene's `times` / `active` windows are authored by `add_shot_clip` / `update_master_clips` from the shot window C++ passes
   (`shot_start`, `shot_end`, master offsets), never from a take's or cache's extent. A longer cache cannot move any window.
3. Neighbours: shot N+1's window starts one frame after shot N's closing time (per-index gap); shot N's clip holds nothing past its own end.
Residual, stated: the intermediate re-flattens (activate / deactivate / save) use `shot_window_from_root` (the shot ROOT layer's
start/endTimeCode, "NOT refreshed when a shot's duration changes in UE"). If a shot was lengthened in UE without that refresh, the
trim window is the OLD one - pre-existing, but with a longer cache it would drop more. Block 3 prints the clip's sample range so it shows.
Other visible consequence (not a clip-window issue): `TheatreGenAnimTake.cpp:586` makes the take's timeline bar `[BakeStart, BakeEnd]`,
so under the extended range the bar runs past the shot's end by the post-roll.

## 7. CR2 items folded in

- (a) `FShotSimConfig::Range` added; `Config.PreRollSteps` removed (derived from the range).
- (b) `CompleteSimulation` now does `UnhookWorldTick(); RestoreClock();` before `Phase = Complete` / `OnSimulationComplete`. Both
  callers destroy the last proxy first. The "fixed time step restored to ..." line moved from the baker's Finalize (first statement,
  one core tick after the simulation ended) into the session's `CompleteSimulation`, right after the final "[run N] done" line.
  Relative order with every other bake line is unchanged (nothing logs between the two points). It stays exactly once per bake:
  `RestoreClock` acts only while the clock is engaged, so the baker's finalize `StopSimulation` (kept as an idempotent guard) and
  `End()` find it already restored. Cancel/abort paths still restore through `StopSimulation`, unchanged.
- (c) `FShotSimRun`'s `Range` / `ProgressFraction` / `ProgressPhase` / `StartWall` placeholders deleted (B3 does not use them).

## 8. Tests

`Theatre.GenAnim.ShotSimRange.*` (`Tests/TheatreShotSimRangeTest.cpp`): legacy resolves to the pre-B3 numbers; extended steps
(360 / 720 / 1440 at 72 Hz for a 5 s shot, frame-aligned, rounded up); settle early / late / never; walk-on ignores settle and ends
before the cap; cap fires at exactly last + 15 s; `Validate` refuses nonsense. Bake-level behaviour is the lead's run sheet.
