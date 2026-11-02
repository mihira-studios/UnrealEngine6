# 82 - Beat playback in the character simulation + the preview's second pass

Status: RESEARCH + DESIGN written first (house rule), then implemented in the same run by unreal-engineer (opus), 2026-10-12.
NOT BUILT (the lead builds). No git. Supersedes doc 81's LD-5 refusal list where the lead's "no stopgaps" ruling applies
(stacked beats PLAY in authored order); doc 75's later "D1 beat schedule" is this work.

Every cite is file:line in the working tree as read on 2026-10-12. UNVERIFIED = read from source, not observed running.

---

## 1. Findings (research)

### 1.1 Can the nav driver play one standing action after another, from SimStep? YES, with no driver change.

| # | Finding | Evidence |
|---|---|---|
| R1 | `BeginStandingAction` fully re-initialises the action each call (hold, turn total, duration, pending flag, phase), so a second call after the first completed starts cleanly. | `TheatreNavDriverComponent.cpp:1158-1297` |
| R2 | A standing action owns the WHOLE frame including its last tick: when the hold runs out the tick returns `true` with phase `None` (no planar motion that tick); when the turn snaps onto its target the same. | `.cpp:1317-1336`, `:1350-1379`, owner test `:293-310` |
| R3 | Order inside one editor frame: PathFollowing -> driver tick (TG_PrePhysics) -> world post-tick (the session's skeleton -> `SimStep`). SimStep's "STANDING ACTIONS: note completion" sees phase `None` in the SAME frame the action ended. A `BeginStandingAction` issued there is ticked by the driver in the NEXT frame. | `TheatreGenAnimBaker.cpp:1563-1565` (PathFollowing before the driver), `:1790-1803` |
| R4 | Therefore chaining from the completion block leaves **no frame of planar motion between beats**, and is **tick-identical to the driver's own hold->turn hand-off** inside one action (hold ends tick k with phase -> Turn, turn first ticks k+1; chained: hold action ends tick k, next action begun in post-tick k, first ticks k+1). | R2 + R3 |
| R5 | The second `BeginStandingAction` starts at zero velocity, so `IsWithinSettleRange()` is false (`.cpp:1588`): no glide, the approach stop is cleared, velocity stays zero. Only the FIRST action at a mark can begin while gliding (unchanged behaviour). | `.cpp:1269-1274`, `:1586-1595` |
| R6 | Block detection: the ending action restores it inside the driver tick (`.cpp:1333`, `:1376`), the next Begin suppresses it again in the same post-tick, before PathFollowing ticks again (R3). PathFollowing never samples with it on between beats. | `.cpp:1278-1288`, `:1394-1410` |
| R7 | `UseMarkArrow` takes an absolute target yaw (`FacingYawDeg`) and turns the SHORT way from the live yaw; `RelativeDelta` resolves against the travel direction. The driver wraps every turn to (-180, 180] (`FindDeltaAngleDegrees`) and discards < 1 deg. | `.cpp:1180-1237` |
| R8 | **Route `turnDegrees` is any finite number** (`_route_take.py:578`), unlike GenAnim's [-180, 180] (`_gen_anim.py:915`). A 270 deg turn played as one driver action would turn 90 the OTHER way; 360 would be discarded as < 1 deg; an exact 180 can come out as -180 after the target yaw is unwound (e.g. facing 100, +180 -> target -80, `FindDeltaAngleDegrees(100, -80) = -180`). All three are silent (the timing in TheatreRouteTiming still says |deg| / rate). | R7 |
| R9 | GenAnim drives ONE `FTheatreNavAction` per mark through `BeginMarkAction` (D16(5): hold shortened by the predicted turn, driver runs hold THEN turn). Three call sites: START at step 0, via marks in the approach block, GOAL in `OnPathFinished`. | `TheatreGenAnimBaker.cpp:1492-1520`, `:1774-1783`, `:1852-1866`, `:1580-1586` |
| R10 | The solver's departure = arrival + max(hold, |net turn| / rate) (`TheatreGenAnimSolver.cpp:900-910`). A Route mark's `SolverHoldSeconds` already sums every beat incl. each turn's time, which is >= |net| / rate, so the solver's leave time is the plan's hold exactly. | TheatreRouteTiming.cpp `PlanTake` |
| R11 | The driven polyline does NOT depend on hold MAGNITUDES, only on each mark's STOP/PASS class (corner rounding keeps STOP sharp, rounds PASS; cruise depends on travel time, not hold). A mark with beats is always a STOP (`GStopEpsilonSeconds`), in both passes. So the arrival heading read from pass 1's polyline is pass 2's too. Checked at run time anyway (section 3.3). | `TheatreGenAnimSolver.cpp:855-879`, `TheatreRouteTiming.cpp` epsilon rule |
| R12 | The solver output carries no per-mark arrival facing except START (`FMarkResult::FacingYawAtArrivalDeg`, "only meaningful for index 0"). The heading must be read from `DrivenPoints` at the mark's driven index (`DrivenSourceIndex[D] == MarkWaypointIndex[I]`, the baker's `IndexDrivenMarks` rule). | `TheatreGenAnimSolver.h:187-191`, `TheatreGenAnimBaker.cpp:602-655` |

### 1.2 Montage-driven beats (lookAround, sitOn, standUp, lookAt): a SEPARATE body of work -> refuse precisely

| # | Finding | Evidence |
|---|---|---|
| M1 | The only montage player is the spike harness `TheatreMontageSpike.cpp` (6316 lines), self-described "Throwaway. Delete once doc 66 section 7 has consumed the answer". The production pieces doc 77 made permanent are the pawn-state SEAM (`ATheatreCharacterProxy`, P1), the dual mesh (P2), visible-mesh capture (P3) - NOT the consumer. | `TheatreMontageSpike.cpp:168`; doc 77 section 1 |
| M2 | Playing a montage in the bake needs a MONTAGE mode in the character sim that does not exist: disable the driver tick while the montage owns the root, consume / apply root motion at the post-actor tick (live or kinematic), write the pawn seam every step, own the descent (P4), RECLAIM with a crossfade, auto-blend-out handling, and the hand-back to PathFollowing. None of it is in `TheatreShotSimSession` or the baker. | `TheatreMontageSpike.cpp:121-166`, `:91-119`; grep: no montage code in `TheatreShotSimSession.*` / `TheatreGenAnimBaker.cpp` |
| M3 | Even with a player, the beat's ASSET cannot be identified: providers are unbuilt (`direction_kinds.json` providers empty); only a `variant` that is an object path resolves, and only for timing. | `TheatreRouteSolvePreview.cpp:105-130` |
| M4 | `sitOn` / `standUp` also need places (seat slot geometry, MONTAGE E4) and the mark's location is null for a place-ref mark; `lookAt` is disabled until spike S4 (additive aim, not a root montage). | doc 81 section 4 table |

**Decision (as the brief ordered):** idle + every turn kind that can be resolved are implemented fully; montage-driven beats are
REFUSED with a precise per-beat reason by the one function that builds the play steps (`TheatreRouteTiming::BuildPlaySteps`). The Route
bake (next slice) must call it and refuse on its reason before the session begins. Never a hold of the beat's length in place of
the clip, never a skip.

What montage beats need (the separate work, in order): (1) a production MONTAGE mode in the character sim - lift the spike's
consumer (driver tick off, root-motion consume at post-actor tick, pawn seam, descent, RECLAIM crossfade, auto-blend-out off for
ragdoll-tagged montages) into the session/baker under the byte-identical gate; (2) beat -> montage asset resolution (providers
registry, or variant paths as the interim); (3) for sitOn / standUp, places (seat slots + warp targets, E4); (4) lookAt after S4 as
an additive aim layer, not a montage; (5) per-beat timing from the clip's real played length (blend-out included) fed back into
TheatreRouteTiming's resolver so preview and bake agree.

### 1.3 "Face a target" turns: NOT unblocked by the second pass (pushback on the brief)

The brief groups "face a direction" and "face a target" as "unknown because the preview has no arrival heading". That is true for
faceDirection only. A target turn's angle needs the TARGET'S POSITION AT THE MOMENT OF ARRIVAL; nothing resolves it today
(`TheatreRouteTiming::PlanBeat`, reason "only a world knows"). The cheap resolution - the target prim's generated component at the
stage's current time, gated by `UsdUtils::HasAnimatedTransform` (`USDConversionUtils.h:231`) - is silently wrong for the commonest
target, another character: a baked character's motion lives in its SkelAnimation root joint (OW4), not in xform ops, so it reads as
static and the yaw would point where it STOOD, with no error. `place:` targets need places (E). So target turns stay "duration
unknown until baked" in the preview and are REFUSED by `BuildPlaySteps` ("target position at arrival is not resolved"). Needs a
lead call: a time-aware target resolver (another character's bake sampled at the arrival time; places) is its own small slice.

---

## 2. Design: where the beat queue lives

```
TheatreRouteTiming (pure, Theatre.Route.Timing.* tests)
  PlanTake(marks)                      the schedule (unchanged arithmetic)
  PlanAndSolve(marks, solve callback)  NEW: solve -> arrival headings -> re-plan -> re-solve iff the solver inputs changed
  ArrivalYawAt(points, index)          NEW: the ONE arrival-heading rule (preview + bake)
  BuildPlaySteps(mark plan)            NEW: a mark's beats -> ordered Hold / Turn steps, or a precise refusal
  HoldBeforeTurnSeconds(budget, turn)  NEW: D16(5) per step (hold then turn), float-noise snap

UTheatreGenAnimBaker (the ONE character baker, LD-6)
  FTheatreGenAnimBakeRun::MarkQueues   NEW, per TAKE: per mark, what the character plays on arrival, in order. Filled by the take
                                        adapter at StartBake. GenAnim: exactly ONE entry per mark = "the solver's action" (D16(5)
                                        BeginMarkAction, unchanged). Route (next slice): BuildPlaySteps' Hold / Turn steps.
  FSimRun::ActiveQueueEntry            NEW, per RUN: the queue cursor (run 1 replays the same queue from its own cursor)
  BeginMarkQueue / ContinueMarkQueue   NEW: start a mark's queue at its arrival; in "STANDING ACTIONS: note completion", start the
                                        next entry in the same post-tick (R4); the mark is left only when the queue is exhausted
  BeginPlayStep                        NEW: one Hold / Turn step -> one FTheatreNavAction (UseMarkArrow to the planned absolute yaw;
                                        hold = budget - live turn time, then the turn: D16(5), ADR 69 "D16(5) preserved exactly")
```

Deviation from the brief's "probably in the per-run sim state": the queue CONTENT is per take (run 0 and the determinism re-run must
play the same beats; it is filled once at StartBake from the snapshot), the CURSOR is per run. Two-way.

### 2.1 Turn steps carry an ABSOLUTE target yaw (the plan's facing after the beat)

Each turn step's target = `FBeatPlan::FacingYawAfterDeg` (arrival yaw + the sequential deltas; for faceDirection the face yaw). So
the character's facing after the last beat IS `FMarkPlan::DepartureYawDeg` by construction (to float precision: the driver stores
yaw as float). `BuildPlaySteps` refuses a turn whose facing is unknown (arrival yaw unset). The arrival yaw the bake feeds the plan:
START = the measured placed yaw (D16(3), `R->StartActorYawDeg`); every other mark = `ArrivalYawAt(DrivenPoints, mark's driven
index)` - the same function the preview uses (requirement: one timing semantic).

### 2.2 Turns of 180 deg or more are split (R8)

A turn step is at most 179 deg in magnitude; a larger authored turn becomes `n = ceil(|deg| / 179)` equal chunks in the authored
direction, so the driver's shortest-way rule always turns the authored way. 180 -> 2 x 90; 270 -> 2 x 135; 360 -> 3 x 120. Timing is
unchanged (|deg| / rate in total; chunks chain with no gap, R4). Visible consequence: the ABP sees two (or more) consecutive
standing turns instead of one long one. Alternative (not taken): a signed-direction field on `FTheatreNavAction` + driver change -
touches the GenAnim path. Two-way.

### 2.3 What a beat becomes

| Beat (plan Timing) | Play steps |
|---|---|
| idle, timed d > 0 | Hold d |
| idle, timed 0 (elastic, chip-free take) | none |
| idle untilShotEnd (OpenEnded), the GOAL's last beat | none: the character stands through the rest of the sim range (C69-1) |
| turn, timed (relative, or faceDirection with a known arrival yaw) | Turn chunk(s); the beat's slack (duration - turn time) is held BEFORE the first chunk |
| turn toward a target / no arrival yaw / no turn rate (UnknownUntilBaked) | REFUSED (reason from the plan, naming mark + beat) |
| lookAround / sitOn / standUp (any timing) | REFUSED: montage playback not built (section 1.2) |
| lookAt, moment, unknown kind (NotTimed) | REFUSED (S4 / islands / unknown kind) |
| untilShotEnd not the GOAL's last beat | REFUSED (the validator already forbids it) |

---

## 3. Why GenAnim stays byte-identical (md5 5ec6733d under LegacyRange 1)

GenAnim marks are a single {hold, turn}: a queue of length one whose only entry is "the solver's action". Read the diff:

1. **Same driver calls, same arguments.** Each of the three call sites (START step 0, via mark, GOAL in OnPathFinished) now calls
   `BeginMarkQueue(..., <the same action>, <the same travel direction expression>)`, whose first and only entry calls
   `BeginMarkAction` with exactly those arguments. `BeginMarkAction` is untouched (same D16(5) float math, same log text).
2. **Same order, same step.** The completion block first asks `ContinueMarkQueue`, which for a one-entry queue returns `false`
   after an integer compare (`entry + 1 >= 1`) - no driver call, no state change - and then runs the pre-existing block verbatim.
3. **Nothing else moves.** No new CVar (the fingerprint enumerates CVars), no solver input change, no new log line on the GenAnim
   path, no change to measurement / CSV / finalize. The new state (`MarkQueues`, `ActiveQueueEntry`) is read only by the queue
   functions.

The new Route-only code (`BeginPlayStep`, multi-entry continuation) is unreachable from a GenAnim bake: `MarkQueues` holds only
solver-action entries for GenAnim.

---

## 4. The preview's second pass

`TheatreRouteSolvePreview::Run` now calls `TheatreRouteTiming::PlanAndSolve`:

1. plan (no arrival yaws) -> solve;
2. read every non-PASS mark's arrival heading from the solved driven polyline (`ArrivalYawAt`; START stays unknown in the preview:
   the placed yaw is the bake's, the preview assumes 0 as before);
3. re-plan with them (faceDirection turns now have an angle, a duration and a facing; relative turns gain absolute facings);
4. re-solve ONLY if a solver input changed (some mark's `SolverHoldSeconds` / `NetTurnDeg`). A relative-only take (the BA1 take) is
   solved once - its numbers cannot move;
5. pass 2's headings are re-read and compared with pass 1's; a move > 1e-6 deg is reported as a warning (R11 says it cannot happen;
   if it does, the turn times are from pass 1).

Read-only as before (two navmesh solves at most, no proxy, no clock, no write). New result fields (additive): `solve_passes`
(1|2), per mark `arrival_yaw_deg` (null when unknown).

---

## 5. Tests

Automation (no world) `Theatre.Route.Timing.*`: the 11 existing + TwoPass.* (faceDirection timed in pass 2 with two solves;
relative-only = one solve; heading walks back past short segments; solve failure stops; a moved heading is reported) and
Playback.* (`[turn +90, idle 2, turn -90]` -> Turn 100 / Hold 2 / Turn 10 with budgets summing to the hold; slack held before the
turn; >= 180 split in the authored direction; faceDirection step; every refusal; GenAnim shape parity).

Live (lead): GenAnim gate bake (md5 5ec6733d), the automation, `ba1_preview_test.py` (4.048 / 6.798 / 2.75 PASS, solve_passes 1;
new section 2c: the same marks AS DATA with a face-direction turn at b -> solve_passes 2, turn timed from the arrival heading,
departure yaw 90, PASS - read-only, nothing saved).

Next slice ("Route bakes end to end") must add the live playback test: a Route take on one character with a STOP carrying
`[turn +90, idle 2, turn -90]` and a GOAL carrying `[turn faceDirection]`; bake with verify; check the log's per-beat lines
(turn starts at arrive, hold starts ~0.75 s later, second turn ~2.75 s after arrival, leave ~3.5 s after arrival, within 1 frame
each), the root yaw at leave == arrival yaw (+-0.01 deg), the GOAL's final yaw == the face direction, READBACK PASS, and a refusal
run on a take with a lookAround beat (`REFUSED: ... montage ...`, nothing written).

## 6. Decisions taken here (two-way unless stated)

1. Queue content per take, cursor per run (section 2).
2. Turn steps target absolute yaws from the plan (2.1).
3. Split at 179 deg (2.2).
4. A turn beat's slack is held before the turn (ADR 69 "D16(5) preserved exactly"; matches GenAnim, so the next slice's parity test
   is meaningful).
5. A D16(5) hold remainder below `GHoldSnapSeconds = 1e-4 s` is 0: it can only be float noise between the plan's double and the
   driver's float turn time, and any positive hold costs one whole 1/72 s step (the driver ticks a hold down by dt).
6. Target turns refused, not resolved (1.3) - needs a lead call.
7. The preview re-solves only when a solver input changed (4).
