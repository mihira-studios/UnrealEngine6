# 85 - Run-up research: a moving start inside the Route bake's pre-roll

Status: **RESEARCH ONLY** (unreal-engineer, opus, 2026-10-13). No code written, nothing built, no Unreal run, no git.
Inputs read: CHECKPOINT-2026-10-12-route-bakes, CHECKPOINT-2026-10-12-route-editor-timing, docs 81 (section 6 + C2e rows), 82,
64 (R5 / R6), 73 (A1, Q11), 69 (START beat rule), and the source cited below.

Line numbers are as read on 2026-10-13. **`TheatreGenAnimBaker.cpp` is being edited by another agent right now**; its cites also
name the function or log text. UNVERIFIED = read from source, never observed running. No web research (house rule).

---

## Summary for the lead (plain words)

**What a run-up is.** Today a Route bake starts the character standing on its START mark at the shot's first frame (the bake log
says "standing start (the run-up is later work)"). With a run-up, the character is already moving at the first frame: it spawns
behind START, runs up through the stored pre-roll, and crosses START at full speed exactly at frame 1001.

**Your rulings already cover the shape** (facing = the run-up direction; length = acceleration distance + 1.0 s at cruise, capped
to the pre-roll; frames before the shot are stored). What this research found:
- **The time cap almost never matters.** With the measured gait table, a full run-up takes 1.4 s (walk) to 2.5 s (sprint) - well
  inside the 5 s of stored pre-roll. What will actually shorten run-ups is walls and the edge of the walkable area.
- **A hidden trap: the navmesh is only built 5 m around the marks.** A run or sprint run-up is 6.8 m to 12.4 m long, so without a
  fix it would be cut short by the edge of the navmesh build area and reported as if a wall were there.
- **A second trap: the timeline never shows Route bakes as out of date when the bake code changes** (doc 81 finding F10). Every
  existing Route bake that starts standing would keep reading FRESH after run-ups land. That badge has to come first.
- **The determinism re-run would skip the run-up** as the pre-roll code is written today (it only acts on the capturing run).
- The engine side is all there: a navmesh "is this straight line walkable" test already exists, and the session already has a
  pre-roll hook the bake uses.

**Build order (one agent each; you build and test between):**
1. The "out of date" badge for Route takes when the bake code or settings change.
2. Navmesh built once per bake (not once per solve), with its area grown by the longest possible run-up.
3. The solver accepts "leg 1 starts already moving" (default off, so GenAnim and every existing caller are unchanged).
4. One shared run-up planner (direction, length, back-probe, shortening) used by the preview and the bake, so the preview's mark
   times match the bake's.
5. The bake runs the run-up: spawn behind START facing the run-up, start moving at the right pre-roll step, cross START at frame 1001.
6. Later, separately: walk-on (the run-out at the end), and run-up conflicts between characters (needs the island simulation).

**Decisions that need you: none are one-way.** Nothing here changes a stored format. Two readings of your rulings I took, cheap to
overrule: "capped to the pre-roll" means the stored 5 s (the 0.5 s warm-up before it stays motionless); and the run-up is a straight
line behind START (doc 64 also says the solver "routes the run-up on the navmesh", which could mean a curved run-up - I read your
"facing = run-up direction" ruling as straight).

---

## 0. Rulings in force

| Ruling | Source |
|---|---|
| START = where the character is at the shot's first frame; the solver works out the run-up behind it; if there is no room, shorten down to a rest start and report it on the card; never spawn inside geometry or off the navmesh | 64-R6 (`64-brief-shot-simulation.md:76-81`, `:125-133`); re-confirmed 73 (`73-addendum-lead-rulings-round5.md:19-20`) |
| Default heading = the route's first segment extended backwards; a card override ("enter from the left") later | `64-brief-shot-simulation.md:130-131` |
| Run-up only when START has no beats ("with any beat on START ... the run-up is empty") | ADR 69 (`69-ADR-route-marks-beats-leg-events-schema.md:96-98`) |
| Run-up facing = run-up direction; length = accel distance + 1.0 s cruise, capped to the pre-roll ("yes", "yes") | CHECKPOINT-2026-10-12-route-editor-timing, rulings |
| Pre-shot frames stored; cache = [shot start - 5 s, ...]; mark / beat times relative to the shot's first frame | same checkpoint; doc 81 LD-1 amended |
| The bake runs a 5.5 s pre-roll: 0.5 s unrecorded ABP warm-up, then 5 s stored | CHECKPOINT-2026-10-12-route-bakes, "flagged decisions" |
| Run-ups go through conflict detection (two run-ups can cross) | `64-brief-shot-simulation.md:132-133` - needs islands, later |
| Walk-on: last mark is a pass-through; post-roll keeps walking along the last heading; walk-on actors excluded from settle (Q11) | 73 (`:18`, `:118`); ADR 69 endBehavior row |

## 1. Where things stand (source)

| Piece | Today | Evidence |
|---|---|---|
| Route start | Standing start at START, measured slot yaw | baker StartRouteBake: "A standing start: the run-up (a moving start) is later work"; BEGIN log "standing start (the run-up is later work)" |
| Pre-roll range | `PreRollSeconds = 5.0 + 0.5`; `StoredPreRollSteps = 5 s / Dt`; `CacheStartFrame = shot start - 5 s`, checked | baker StartRouteBake, "Timing: the extended range" block; `GRouteAbpSettleSeconds`, baker `:337` |
| Session pre-roll hook | Called on every pre-roll world tick (Step < 0), after the off-dt check | `TheatreShotSimSession.cpp:375-384`; `TheatreShotSimSession.h` `PreRollStep` |
| Baker pre-roll handler | `SimPreRollStep`: GenAnim returns at once; Route captures one pose per stage frame of the stored part. **Returns early when the run is not capturing** (`!S.bCaptureFrames`) - i.e. on the determinism re-run | baker `SimPreRollStep` (`:2787-2823` at time of reading) |
| Move request | One polyline move at record step 0 (`RequestPolylineMove(Actor, Planned, ...)`), leg-1 speed `DrivenLegSpeedCmS[1]` | baker `SimStep`, "t = 0: the take starts" block |
| Path index readers | Three reads of `PathFollow->GetNextPathIndex()` (per-leg cruise / gait switch, cut-off position, "passed" test) index the solver's driven arrays directly | baker `SimStep` per-leg block; cut-off block; `MeasureMarks` "bPassed" |
| Solver leg-1 start speed | Always 0 ("the character starts the take at rest on the START mark") at THREE sites: pass 0, and both branches of the fixed-point loop (`I > 1 ? ... : 0.0`) | `TheatreGenAnimSolver.cpp:720-724`, `:803`, `:812` |
| Solver params | No start-speed field | `TheatreGenAnimSolver.h:194-238` |
| Trapezoid helper | `SolveTrapezoidTimeSec(L, V0, V1, C, aUp, aDown)` - takes V0 already | `TheatreGenAnimSolver.h:289-296` |
| Navmesh build | Rebuilt inside every `SolveOnWorldNavmesh` call; the handle is local and not returned | `TheatreGenAnimSolveWorld.cpp:102-225` (handle `:167`) |
| Navmesh area | Marks' bounding box + `Theatre.Nav.XYMarginCm` (default **500 cm**) | `TheatreGenAnimSolveWorld.cpp:86-100` |
| Straight-line walkability | `TheatreNavQuery::IsSegmentWalkable` (Detour raycast); `SnapPointToNavMesh`; `GetBoundaryClearanceCm` | `TheatreNavQuery.h:181-226` |
| Gait table (measured) | Neutral walk 200 / 548.5 / 73.2, run 500 / 701.5 / 297.5, sprint 700 / 456.6 / 502.8; Relaxed 165 / 398.7 / 56.4, 375 / 694.3 / 175.3, 585 / 548.3 / 288.2 (cruise cm/s, start accel, stop decel cm/s^2) | `TheatreNavDriverComponent.cpp:41-49` |
| Preview | Same solve, `StartYawDeg = 0` (placed yaw unknown), standing start | `TheatreRouteSolvePreview.cpp:331-336` |
| Route drift badge | Not derived: the Route projection gates on FRESH only | `TheatreRouteTake.cpp:704` (doc 81 F10) |
| Walk-on | Refused at bake; preview solves it as a stop and flags it; the range already supports the walk-on end rule | baker StartRouteBake "endBehavior walkOn"; `TheatreRouteSolvePreview.cpp:286-289`; `TheatreShotSimCommon.h:171-182` |

## 2. How a run-up works in the existing pre-roll

### 2.1 Direction
- The direction of the first pathed segment out of START with at least 1 cm of 2D length, reversed (the same "usable segment" rule as
  `TheatreRouteTiming::ArrivalYawAt`, `TheatreRouteTiming.h:180-186`).
- It comes from the navmesh path, which does not depend on speeds or holds (doc 82 R11), so it is known from the first solve and
  does not move between passes.
- **Straight**, not navmesh-routed (see the summary). A curved run-up is a later, two-way option; nothing stored depends on it.

### 2.2 Length (your rule, in numbers)
`d = v^2 / (2a) + v x 1.0 s`, where `v` = leg 1's planned start speed (section 2.5) and `a` = leg 1's gait start acceleration.

| Gait (nominal cruise) | Neutral: length, time | Relaxed: length, time |
|---|---|---|
| Walk | 236.5 cm, 1.36 s | 199.1 cm, 1.41 s |
| Run | 678.2 cm, 1.71 s | 476.3 cm, 1.54 s |
| Sprint | 1236.6 cm, 2.53 s | 897.1 cm, 2.07 s |

The 5 s cap never binds at nominal cruise. It can only bind for an authored leg-1 time far above sprint (doc 51 D20 out-of-band),
and even 900 cm/s at sprint acceleration takes ~3 s. It stays in as a guard. **The binding limits are geometric** (2.3).

**Step snap (two-way, my default):** round the run-up time up to a whole number of 72 Hz steps by lengthening the cruise part
(at most one step, under 10 cm at sprint), so the move can start on an exact step and the model puts the character on START at
record step 0 with no rounding residual. Without it the residual is up to v x Dt / 2 = 4.9 cm at Neutral sprint, against D13's 5 cm.

### 2.3 Back-probe: where the proxy can spawn
- From START, along the reversed heading, find the longest clear distance up to `d`: the far point must snap onto the navmesh
  (`SnapPointToNavMesh`) and the straight segment back to START must be walkable (`IsSegmentWalkable`). The wrapper returns a bool
  only, so a fixed-iteration bisection (deterministic) finds the distance to about 1 cm.
- The navmesh is already eroded by the agent radius (40 cm at radius 34 / cell 10, `TheatreNavQuery.h` clearance note), so a walkable
  segment keeps the capsule off walls; no extra margin is needed.
- **Trap: the build area.** The navmesh covers the marks' box plus 500 cm. A run or sprint run-up leaves it, so the probe would stop
  at the edge of the build and report a "shortened" run-up that is really an artefact. Route bakes and the Route preview must grow the
  area by the longest run-up the gait table allows (Neutral sprint, 1237 cm). A leg-1 speed above sprint that still runs out of area
  gets its own warning ("run-up limited by the navmesh build area"), never the geometry one.
- **Characters are not in the navmesh** (`Theatre.Nav.IncludeCharacters` default 0, `TheatreGenAnimSolveWorld.cpp:136`), so a run-up
  can pass through another character standing on the stage. Two-way default: test the run-up segment against every other character
  slot's placement at shot start (capsule distance) and shorten in front of it with a warning. Moving characters and other run-ups:
  the island-era conflict detection (64-R6), later.
- Ground along the run-up: the driver's ground probe is stage-geometry only (73-A2), the same as on any leg.

### 2.4 Shortening, and the "longer than the pre-roll" case
- Use `d_used = min(d, d_clear, distance coverable in the stored 5 s)`.
- Shorten the 1.0 s cruise first; only when `d_used` is below the acceleration distance does the speed at START drop:
  `v0 = sqrt(2 a d_used)`. Then leg 1 is planned from `v0`, accelerating on after START.
- No room at all (d_used ~ 0): standing start on START, as today (64-R6 "down to starting from rest on the mark").
- Every shortening is a take warning naming the cause and the result: "run-up shortened to X cm by <wall | navmesh edge | character
  Y>; speed at the first frame Y of Z cm/s". The card shows record warnings already.

### 2.5 Solver and preview: keeping mark times relative to the first frame
- t = 0 stays the shot's first frame and START's arrive = leave = 0. What changes is leg 1: it starts at `v0` instead of 0, so
  every later mark arrives earlier than in a standing start, by design. Nothing about the time base moves.
- New `FSolveParams` field: leg 1's start speed (default 0 = byte-identical for GenAnim and every existing caller). **All three
  carry-in sites must read it for leg 1** (`TheatreGenAnimSolver.cpp:720-724`, `:803`, `:812`). Missing one would let the first
  fixed-point pass silently put leg 1 back on a standing start whenever leg 1 has an authored time.
- Circularity, resolved: the run-up speed is leg 1's cruise, and an authored-time leg's cruise depends on its start speed. Seed leg 1
  with a speed above any cruise; the existing carry-in clamp already caps it at the leg's own solved cruise
  (`TheatreGenAnimSolver.cpp:440-475`), and the solver reports the clamped value back in `Legs[1].StartSpeedCmS`. That value is `v`.
- Order inside one bake (and identically in the preview): solve with "leg 1 starts at its cruise" -> plan the run-up (2.1-2.4) on
  the same navmesh -> if shortened below the acceleration distance, solve again from `v0` -> the doc 82 heading pass as today. The
  run-up plan is frozen after the first solve (the path does not move), so the heading pass cannot disturb it.
- **One planner for both.** The preview must run the same back-probe on the same grown navmesh, or a shortened run-up would give the
  bake different mark times than the preview showed. The planner lives next to `SolveOnWorldNavmesh` and needs the navmesh handle,
  which today dies inside that function: build the navmesh once per preview / bake and solve several times on it (also saves a
  rebuild per pass).
- The preview gains: START facing = the run-up heading (today it assumes 0), the run-up origin, length, speed at the first frame and
  any shortening, for the tray to draw.

### 2.6 Spawning and driving inside the pre-roll
- **Spawn** at the run-up origin's feet, facing the run-up heading (ruled), gait forced to leg 1's gait. The slot's placed yaw is not
  used (doc 81 LD-3). The cache format is unaffected: the root joint is written relative to the slot's static placement
  (`TheatreGenAnimCacheWriter.cpp:657-687`), wherever the proxy started.
- **Warm-up:** the first 0.5 s stays motionless (unrecorded ABP settle). Then the character stands at the origin in stored frames
  until the run-up starts at pre-roll step `-N` (N = run-up time / Dt, an integer after the step snap); it is cut so N never reaches
  into the warm-up (that is the cap, read as "the stored 5 s").
- **The move:** one polyline, `[origin] + DrivenPoints`, collinear with the first segment so no corner is rounded at START. Rejected:
  a separate run-up move handing over to the main move at START - the driver shapes an approach stop at the end of every move.
- **Index bookkeeping:** the solver's arrays stay as they are; the prepended point exists only at the PathFollowing boundary. One helper
  maps PathFollowing's next-path index to the solver's driven index (minus one) and all three readers go through it (section 1 row
  "Path index readers"); the run-up segment's speed / gait = leg 1's.
- **Step 0:** must NOT issue the move (already moving) and must bind the path-finished delegate at the pre-roll move instead.
- **Determinism re-run:** the run-up must be issued on run 1 too. Today `SimPreRollStep` returns before doing anything on a non-capturing
  run, so issuing the move there as written would leave run 1 standing - a determinism failure in the best case. The issue must
  come before the capture early-out.

### 2.7 Measurement
- START is a passage, not a stop: at record step 0 the root must be within 5 cm of START (D13) and the ground speed within a band of
  `v0` (two-way: 5%); otherwise a take warning naming the miss. START's record row stays arrive = leave = 0.0 s.
- The residual between the model (continuous trapezoid) and the driver's per-tick integration is unknown until the first run. If it
  is above 5 cm, the fix is to start the move from a dry integration of the driver's own ramp (two-way, later).

### 2.8 Determinism
- The back-probe (bisection), the navmesh build and the solve are deterministic for the same stage; the run-up plan is computed once
  at StartRouteBake and replayed by run 1 (with the 2.6 fix).
- The move starts on an integer step; the 0.001 cm root gate covers the run-up because pre-roll steps are simulated in both runs (they
  are not recorded into the root track, but every recorded step after them depends on them).
- GenAnim never enters any of it: the solver field defaults to 0, `SimPreRollStep` returns at once for GenAnim, the navmesh area
  change is Route-only.

### 2.9 Staleness and the fingerprint
- The run-up changes what a re-bake produces for every Route take whose START has no beats. The Route fingerprint gets a run-up token
  (lead-in, step snap, character test, area growth) and `GRouteCodeVersion` is bumped (`ComputeRouteFingerprint`, baker).
- **But the Route projection derives no drift badge** (`TheatreRouteTake.cpp:704`, doc 81 F10): those bakes would keep reading FRESH,
  silently, including the test leftover paler_1 `rt_cdfcfd7d` v001. The badge must land first (step 1).

### 2.10 Walk-on (later, same shape at the other end)
- Solver: the last mark becomes a pass (arrives at cruise, timed at closest approach like a PASS); the preview already labels it.
- Sim: extend the polyline straight along the last heading for the post-roll distance, with the same probe as the run-up (one shared
  "straight extension" function). If blocked, the character stops short of the obstacle and the take warns.
- Range: already implemented (walk-on excluded from settle, ends at last + 5 s; `TheatreShotSimCommon.h:171-182`).
- Unlike the run-up, the extension can be long (up to 5 s x cruise = 35 m at sprint), so the navmesh area growth is larger; consider
  capping the extension at the hard cap's time and warning beyond the build area.

## 3. Slices (one agent each)

| # | What | Who / model | Depends | Acceptance (the lead runs) |
|---|---|---|---|---|
| RU1 | Route drift badge: derive SOLVER_DRIFT for Route takes from the record's fingerprint vs the current Route fingerprint; activation gate unchanged (FRESH) | unreal-engineer, sonnet | - | an existing Route bake reads SOLVER_DRIFT after a `GRouteCodeVersion` bump in a test build; GenAnim gate md5 5ec6733d |
| RU2 | Navmesh built once per bake / preview with several solves on it; Route-only area growth by the longest run-up | unreal-engineer, sonnet | - | preview numbers unchanged (`ba1_preview_test.py` 4.048 / 6.798 / 2.75 / 9.799); GenAnim gate md5 |
| RU3 | Solver: leg-1 start speed parameter at all three carry-in sites, default 0 | unreal-engineer, sonnet | - | automation: default = byte-identical results on the existing solver tests; seeded leg 1 = trapezoid from V0; authored-time leg clamps and reports |
| RU4 | Shared run-up planner (direction, length, step snap, back-probe, character test, shortening, warnings) + preview output | unreal-engineer, **opus** | RU2, RU3 | preview on an open floor: run-up length per section 2.2; wall 50 cm behind START: shortened with the wall named; character behind START: shortened with the character named |
| RU5 | Bake: spawn at origin, pre-roll move (run 0 and run 1), index helper, step-0 change, START passage measurement, fingerprint token | unreal-engineer, **opus** | RU1, RU4, the stop-creep / arrival rulings | doc 81 C2e tests: root within 5 cm of START at step 0, speed within 5%, GOAL arrival vs preview within 1 frame, no visible acceleration at frame 1001 (lead visual), wall case, START-with-a-beat take byte-identical to today, determinism 0.0000, md5 5ec6733d, sc_01 neighbour clips unchanged |
| RU6 | Walk-on | unreal-engineer, opus | RU5 | later |

RU1-RU3 touch disjoint files and can run in parallel. RU5 touches the baker, so it waits for the agent editing it now.

## 4. Lead decisions

No one-way doors: no stored format, schema or record attribute changes (shortening is reported through the existing warnings; the
run-up lives in the fingerprint). Two readings taken, flagged so they can be overruled cheaply:
1. "Capped to the pre-roll" = the stored 5 s; the 0.5 s warm-up never moves. (Practically moot: section 2.2.)
2. The run-up is a straight line behind START, shortened by obstacles, rather than a navmesh-routed curve.

A future card override ("enter from the left", 64-R6) would be a new take attribute: that one will be a one-way door when it comes.

## 5. Two-way defaults (reversible)

1. Step snap of the run-up time (section 2.2).
2. Shorten cruise before acceleration; no minimum other than "no room = standing start".
3. Static character slots tested against the run-up segment.
4. START passage tolerances: 5 cm, speed within 5%.
5. Run-up area growth bounded by the gait table's longest run-up; beyond it a distinct warning.

## 6. Not verified

- Driver integration residual at START (model vs per-tick ramp).
- That the ABP shows a steady stride at frame 1001 after accel + 1.0 s (doc 81 C2e test 2 measures it).
- That PathFollowing issued during the pre-roll behaves as at step 0 (no code path found that forbids it; not run).
- That collinear prepending never triggers corner rounding at START (expected from the rounding rule, not run).
