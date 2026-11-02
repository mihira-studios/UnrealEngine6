# 91 - Jumps in Route takes: integration plan (jump down, jump across)

Status: PLAN ONLY (unreal-engineer, 2026-10-14). Nothing built, run or edited; no git. Line numbers read 2026-10-14.
Inputs: CLAUDE.md (choreoGRAPH, Traversals, Test conventions), CHECKPOINT-2026-10-13-traversals-jumps.md (UPDATE 2026-10-14),
docs 89 (rulings block), 89a, 90, 90a. Every claim about existing code carries `file:line` (paths under
`Source/Theatre/Private/Blocking/` unless stated; Python under `C:/dev/python/theatre_py/python/animlib/`).

---

## Summary for the lead (plain words)

- **The lead's test course breaks twice BEFORE it reaches the jump.** (1) A mark you walk to on a top you just mantled onto is
  treated as "up on an obstacle" and gets an automatic climb, which then fails ("the mark before is also on the box") - and the
  bake refuses any automatic traversal that fails. (2) Climbing from one box's top onto a taller box measures the climb from the
  floor, not from the top you stand on, so it can force the wrong clip. Step 1 below fixes both; without it the course never
  reaches the gap. Evidence in section 1.4.
- **"Automatic" means:** the leg's start and its mark are not joined by any walkable path, the leg starts up on a surface, and
  the mark is level with it or lower. Then: lower by a step or more = **drop** ("Leave by: drop"); level, with a dip in between =
  **jump** ("Leave by: jump"). A mark higher than where you stand, across a gap, is not offered (INVALID, plain reason). If a
  walk-around DOES exist, nothing automatic happens - the card only suggests "jump available" (written ruling, doc 89).
- **The jump is one fixed piece in the timing**, exactly like a vault clip: take-off point, flight time (a whole number of 1/72 s
  steps), landing point, entry speed = exit speed = the run-up speed. The preview draws the arc; the bake flies it with the jump
  owner the spike already proved (landing error 0.000 cm, A-vs-B identical).
- **Gap length is never INVALID.** Your rulings say sizes are guidelines and INVALID is only for what the bake cannot do; the
  bake can fly any arc. A high arc is amber ("this gap needs a run"), never a gait change and never a refusal.
- **Takes with no jump do not change** (GenAnim gate a0384c7a never reaches this code; a take whose marks are all reachable
  keeps today's builds and calls). One cost: the code version bump marks existing Route takes "BAKE CODE CHANGED" (soft badge).
- **Three things only you can decide** are at the end (two of them are confirmations of rulings I was told about but cannot find
  written down).

---

## 1. What "automatic" means, how it is detected, where it lives

### 1.1 What exists today (evidence)

| Fact | Where |
|---|---|
| Leaving a mantle / climb top is refused: "leaving a top is not offered (no climb-down)" | `TheatreGenAnimSolveWorld.cpp:192-207`; pinned by `Tests/TheatreRouteTraversalPlanTest.cpp:302-311` |
| A climb is detected per mark: "reachable" = a path **from START** ends within a step of the mark's surface; else the nearest walkable point **below**, within 150 cm, gives the rise | `TheatreRouteTraversal.cpp:498-506`, `:522-533`; rule `TheatreRouteDetect.cpp:87-98` |
| The detector runs on the first build, which keeps only START's and GOAL's walkable patches | `TheatreRouteTraversal.cpp:757-769`; pruning per doc 89a §1 |
| Auto requests: every mark the detector calls "up on an obstacle" gets an automatic mantle unless a stored event is on that leg | `TheatreRouteTraversal.cpp:581-601` |
| Rebuild keeps every mark's, take-off's and landing's patch, only when the take has a request | `TheatreRouteTraversal.cpp:771-779`, `:692-719` |
| A stored `jump` reaches the planner and is refused: "'jump' is not a traversal kind (vault, hurdle or mantle)" | `TheatreRouteTraversal.cpp:283-287` (`RC::ParseEventKind` knows three kinds, `TheatreRouteCrossing.h:62-67`) |
| `jump` is in the vocabulary, leg event only | `Content/Direction/direction_kinds.json:18`; `_route_take.py:171-176` |
| A stored jump is always pinned: crossPoint = the landing feet, crossDirection = take-off -> landing | `_route_take.py:612-639`; `add_route_event.py:27-32` |
| Not bakeable | `_route_bakeable.py:66-71` |
| Jump planners (pure): gap jump (momentum or launch rule), drop jump (landing derived) | `TheatreRouteJump.h:104-113` |
| Root owner: Begin / Step / EndLandingPulse / Abort; never hands back before touchdown | `TheatreRouteJump.h:162-203` |

### 1.2 The rule (per leg: S = where the leg starts, M = its mark)

S is the previous mark's ARRIVAL point (a mantle that lands past its mark arrives at its landing - `TheatreGenAnimSolveWorld.cpp:171-174`).

1. **Joined?** On a navmesh that keeps every mark's patch, a path S -> M exists whose first point is within a step (45 cm,
   `TheatreRouteDetect.h:34`) of S's surface and whose last point is within a step of M's surface -> **walk**, nothing automatic.
   (The Z check is the same guard the no-climb-down refusal uses, `TheatreGenAnimSolveWorld.cpp:200-201`: the navmesh snaps a
   point on a small top down to the floor.)
2. **Same surface, no navmesh** (a small top eroded away, `TheatreGenAnimSolveWorld.cpp:268-270`): the ground along the straight
   line S -> M never leaves S's surface by a step -> **walk straight on the top**, nothing automatic.
3. **Not joined, the line leaves S's surface** (first point where the ground under the line is a step or more below S's surface =
   the take-off edge):
   - M's surface a step or more **above** S's -> not a jump. If the line rises onto M's obstacle from S's own surface (no dip),
     it is a climb from the top (section 1.4); with a dip in between -> **INVALID `JUMP_UP_NOT_OFFERED`**.
   - M's surface a step or more **below** S's -> **drop** (step off, landing derived from the run-up speed, doc 90 §3.2 step 2).
     If the gap plan below would need a downward launch, the step-off already clears it: drop.
   - otherwise (level within a step) -> **jump across**: the landing edge = the first point after the take-off edge where the
     ground is back within a step of M's surface. None -> **INVALID `JUMP_NO_LANDING`**.
4. **Joined, but the straight line crosses a dip** (the walk-around exists) -> **suggestion only**: "jump available (150 cm gap;
   walking round adds 900 cm)". Accepting stores a pinned `jump` event (doc 89 written ruling; `_route_take.py:171-176`).

Precedence (one rule, in the request producer): a stored event on the leg wins; else an automatic jump/drop on a leg wins over an
automatic climb at the same mark (today the landing mark of a top-to-top jump would ALSO read "up on an obstacle" from the floor,
`TheatreRouteDetect.cpp:92-98`, and get a climb whose take-off on the floor cannot be walked to). One traversal per leg - the
solver's own rule (`TheatreGenAnimSolver.h:253-254`). A leg with two gaps: the first is jumped, the walk on from the landing then
fails with the existing `NO_PATH_FROM_LANDING` and its plain reason (add a mark between).

### 1.3 Where each part lives (one path for tray, preview and bake)

| Part | Home | Kind |
|---|---|---|
| World facts per leg: joined S -> M (with the Z check), S / M surface Z, the ground profile along S -> M (5 cm samples, then each edge refined by halving to 0.1 cm), a capsule-sweep query for the arc | `TheatreRouteTraversal` (new `ProbeJumpLeg`, beside `ProbeClimbAtMark` `:475`) | world, game thread |
| The decision (section 1.2): none / walk-on-top / drop / jump / not offered, edges, gap, drop height, fingerprint string | `TheatreRouteDetect` (new `DetectJump`, beside `DetectClimb`) | pure |
| Placement + validity: take-off, landing, the arc (via `PlanGapJump` / `PlanDropJump`), codes, warnings | `TheatreRouteJump` (new `ResolveJumpLeg` + `Codes`) | pure |
| The seam: auto jumps + stored jumps become `FTraversalRequest`s; precedence over climbs | `GatherTraversalRequests` (`TheatreRouteTraversal.cpp:581`); `ResolveItem` branches on `kind == jump` instead of `MakeCrossingInput` | world |
| Stitch / solve | `TheatreGenAnimSolveWorld` (section 2) | pure |

Not in `TheatreRouteCrossing`: it is obstacle-box geometry (faces, ledges, warp targets); a jump has no obstacle and no warp.

**Take-off and landing points** (two-way defaults, the spike's own numbers, `TheatreJumpSpike.cpp:120-121`): take-off = 10 cm
before the take-off edge along the line, landing = 40 cm past the landing edge (agent radius 34 + 6). If S itself is already
past the take-off point, the take-off is S (never behind the leg's start - the baker's own refusal for a take-off behind,
`TheatreGenAnimBaker.cpp:1897-1913`).

**Build order** in `SolveRouteTake` (`TheatreRouteTraversal.cpp:757-779`): build 0 and the climb probe stay as they are. Only if
some mark is NOT reachable from START (the probe already knows, `:498-506`) does a second build keep every mark's patch, and the
jump probe and the "joined" test run on it. Then requests, plan, rebuild with take-off / landing anchors (existing). Cost: one
extra navmesh build, only for takes with an unreachable mark. A take whose marks are all reachable runs the exact same calls.

### 1.4 The two pre-existing breaks on the lead's course (fixed in step 1)

- **Walk on a top after a mantle.** The mark on the top is unreachable from START on build 0 (the top patch is pruned unless GOAL
  is on it), the nearest walkable below is the floor -> automatic mantle (`TheatreRouteDetect.cpp:92-98`) -> the crossing fails
  `STARTS_INSIDE` because the mark before is on the same box (`TheatreRouteCrossing.cpp:208-213`) -> the bake refuses every
  ignored traversal, automatic ones included (`TheatreGenAnimBaker.cpp:2416-2430`). Fix: rule 1/2 of 1.2 - a mark joined to its
  leg's start is walked, whatever START can reach.
- **Climb from a top onto a taller box.** The rise comes from the nearest walkable point on build 0 = the floor, and that class is
  FORCED on the crossing (`TheatreRouteTraversal.cpp:597`, `TheatreRouteCrossing.h:167-171`), while the crossing's own height
  is measured from the ground in front of the face (box 2's top). E.g. box 3 at 250 cm on box 2 at 150 cm: detector says climb
  (250), real rise 100 (a mantle). Fix: when S stands on a surface above the floor, the rise is M's surface minus S's surface.
  Unchanged for every leg that starts on the floor (all baked takes so far).

---

## 2. A jump as a solver piece; the preview

The solver piece is already generic (`TheatreGenAnimSolver.h:251-289`): fixed duration, entry / exit speed, take-off / landing
waypoints, one-leg form `W[M-1] <= T < L <= W[M]`. A jump fills it as:

| Piece field | Jump value |
|---|---|
| `bStraddlesMark` | false (the jump is on the leg INTO its landing mark; the mark is reached on the far side) |
| `SecondsToHandBack` | N x dt, dt = 1 / (24 x `GSubsteps`) = 1/72 s (`TheatreShotSimCommon.h:31`) - the planner reads this one constant |
| `SecondsToLedge` | 0 (nothing straddled) |
| `EntrySpeedCmS` = `ExitSpeedCmS` | the run-up speed v_in (momentum: no speed pop at take-off; exit = \|Vh\| after quantising, within 1-2 %) |
| `ClipGaitIndex` | the leg's gait (warn only - as for clips) |

**Flight time** (`TheatreRouteJump.h:17-24`): momentum rule T0 = distance / v_in (gap) or sqrt(2 x drop / g) (drop), rounded to
whole steps N, launch velocity solved so step N lands exactly. Flat-gap apex = g x d^2 / (8 v^2): the 40 cm amber line is
crossed at d = 0.571 x v, i.e. a take-off -> landing span over **114 cm at walk (200 cm/s), 286 cm at run (500 cm/s)** - about a
64 cm gap at walk, 236 cm at run, with the 10 + 40 cm insets. (Neutral speeds; the open gait-style decision changes them.)

**Run-up speed v_in** - the one circularity. First plan: the cruise of the gait authored on the leg into the landing mark (blank /
auto = walk), the same choice clips make. After the solve, the speed the walk actually reaches at the take-off is known
(`FLegResult::TakeOffSpeedCmS`, `ApproachLengthCm`, `StartSpeedCmS`, `TakeOffShortOfEntryPiece`, `TheatreGenAnimSolver.h:145,
183-201`): if it differs by more than 1 cm/s - a capped cruise, or a run-up too short to accelerate (reachable speed =
sqrt(start^2 + 2 x accel x approach)) - the jump is re-planned ONCE at that speed and the take re-solved (the existing gait /
approach re-selection loops, `TheatreRouteTraversal.h:35-41`). Still different after that = amber. A reachable speed of 0 (the
take-off IS a stop) = **INVALID `JUMP_NO_RUN_UP`** (both planners need momentum, `TheatreRouteJump.cpp:50-57, 130`).

**The legs around it** (`TheatreGenAnimSolveWorld.cpp:176-276`, the stitch):
- Into the take-off: today's navmesh query to the exact take-off point (`:227-238`); the take-off sits ~30 cm inside the agent-
  radius erosion, which the existing "exact take-off replaces the snapped end" rule already covers (`TakeOffSnapCm` is reported).
  On a top with no navmesh left (rule 2), a straight segment, as the mantle's top walk (`:266-275`).
- The no-climb-down refusal (`:192-207`) is skipped exactly when the leg out of the top carries a jump/drop. Otherwise it stays
  (the existing test keeps passing).
- Out of the landing: landing at or past the mark along the jump direction (1 cm tolerance, `GLandingIsArrivalToleranceCm`) =
  the mark's ARRIVAL (`:256-265`, the ruled mantle path, reused); short of it = a navmesh query landing -> mark (not the
  mantle's straight top walk: a drop lands on open ground).

**Decision string** (what the bake records and fingerprints, `TheatreRouteTraversal.cpp:881-894`):
`auto|jump|-|-|gap=150|drop=0|n=29|v=500|used` (class `jump` or `drop`). A changed gait, speed, N or edge flips it -> the take
reads out of date, as for climbs.

**Preview.** `ItemToJson` (`TheatreRouteTraversal.h:323`, emitted by `TheatreRouteSolvePreview.cpp:341-366`) gains a `jump` block:
class, gap_cm, drop_cm, entry_speed_cm_s, flight_seconds, steps, apex_cm, and `arc` = the feet at every 1/24 s plus the landing.
`UTheatreRouteEditService::DrawLines` (`TheatreRouteEdit.cpp:2561-2631`) draws the arc instead of the straight take-off -> landing
segment of the polyline (amber when the item carries the needs-a-run warning, red + reason when INVALID).

---

## 3. The bake drives the jump owner

All inside the existing Route-bake traversal machinery - no second baker, no second lock.

1. **Prepare** (`PrepareRouteTraversals`, `TheatreGenAnimBaker.cpp:1863-1929`): a jump item loads no montage and no warp targets;
   it keeps its `FJumpPlan` (N, landing, v_in). The "take-off behind the walk-in" refusal (`:1897-1913`) applies unchanged.
2. **Hand-off** (`:4097-4166`): the same half-step rule (`TRM::ReachedHandOff`, `:4116`). On that step the feet are up to half a
   step off the planned take-off. The arc is **re-solved from the actual feet with the PLANNED N** (new pure
   `TheatreRouteJump::ReplanFromTakeOff`): the landing stays exact, the flight time stays N x dt, so preview and bake time the
   jump identically. (The spike re-plans from the actual SPEED, `TheatreJumpSpike.cpp:955-966` - right for a spike, wrong for a
   bake: N could change by a step between preview and bake.) Then `FJumpOwner::Begin` with seam InAir, landing pulse on,
   forecast on (the spike's passing config, `TheatreRouteJump.h:130-140`); it releases the driver itself.
3. **Flight**: one `Owner.Step()` per sim step, in the slot the clip consumer uses today (`:3975-3996`). `bIgnorePathFinished`
   as for clips. Contact steps and ground misses counted (never corrected, `TheatreRouteJump.h:36-38`).
4. **Touchdown** (step N): the owner hands the root back with no velocity reset; the baker then runs the walk-on block that today
   follows a clip's hand-back (`:4019-4095`: arrival at the landing, GOAL on the landing, or the rest of the path). That block is
   lifted into one function both callers use - no change for clips (proved by the vault / mantle checks). Landing pulse ends after
   1 fetch (the spike's passing value). `Abort()` on every exit path (cancel, cut-off, error).
5. **Determinism**: the arc is closed form in the plan, the step index and the hand-off feet; the hand-off step is a function of
   the deterministic walk-in. The bake's existing A-vs-B root check covers it; the spike already measured 0.
6. **Record rows** (additive; doc 89 D3 accepted "additive bake-record fields for events"). Same `theatre:route:bake:traversal:*`
   row per mark (`_route_bake_records.py:107-129`, written at `TheatreGenAnimBaker.cpp:5270-5290`):
   - `kind` = `jump`, `class` = `jump` | `drop` (the D4 pattern: one authored word, the geometry picks what plays);
   - `cross_point` = the landing, `cross_direction` = take-off -> landing (the stored-jump pin convention, `_route_take.py:612-639`);
   - `obstacle_path` and `clip` ABSENT for jump rows (today both are required path strings, `_route_bake_records.py:497-499`);
     `height_cm` optional for jump rows;
   - new optional numbers: `gap_cm`, `drop_cm`, `flight_steps`, `flight_seconds`, `apex_cm`, `take_off_speed_cm_s` (planned),
     `hand_off_speed_cm_s` (measured), `touchdown_vz_cm_s`, `landing_error_cm` (measured), `contact_steps`.
   Readers that predate them ignore them; the Python validator must accept them in the same change as the C++ writer (it refuses
   unknown keys, `:466-468`).
7. **Code version**: `GRouteCodeVersion` -> `route-baker/6` (`TheatreShotSimCommon.h:58`), per the hand-bump convention.

Log line (the check script's grep key, as `TRAVERSAL ... PLAYED`): planned vs measured take-off / touchdown in frames, landing
error, hand-off speed vs v_in, contact steps, and - when frames are captured - the ABP's picks around take-off / touchdown (the
spike's reader), log only.

---

## 4. Validity

INVALID = the bake literally cannot do it (CLAUDE.md, Traversals). The item is reported with code + plain sentence, the leg is
solved plain for the preview, the bake refuses (`TheatreGenAnimBaker.cpp:2416-2430`, unchanged).

| Code | When | Card sentence (example) |
|---|---|---|
| `JUMP_UP_NOT_OFFERED` | across a dip, the mark's surface is a step or more above where the leg starts | "m006 is 80 cm higher than m005, across a gap - jumping up is not offered: move the mark" |
| `JUMP_NO_LANDING` | level case: the ground never comes back to the mark's height along the line | "no ground at m006's height between m005 and m006 to land on" |
| `NO_ROOM_TO_LAND` (existing code) | the landing point has no ground at the mark's surface (box too narrow; a drop carried past the far edge) | "the drop carries the character 280 cm out, past the edge of box_4: slow the leg or move the mark" |
| `JUMP_ARC_BLOCKED` | a capsule sweep (radius - 2 cm) along the arc, every step, hits stage geometry (a ceiling, a lip the arc is too flat for) | "the jump hits /world/.../beam_1 at 0.31 s" |
| `JUMP_NO_RUN_UP` | the run-up speed at the take-off is 0 | "m005 stops right at the edge: move it at least N cm back, or make it a pass" |
| `JUMP_FLIGHT_TOO_LONG` | flight over 4 s (`GMaxFlightSeconds`, `TheatreRouteJump.h:67`) - a typo guard, ~78 m drop | "a 5.2 s fall is not a jump" |
| `NOT_PINNED` / `PIN_STALE` (existing) | stored jump only: pin missing / no longer within 1 cm, 1 deg of what the marks give | existing wording |
| `SEVERAL_EVENTS`, `NO_PATH_TO_TAKE_OFF`, `NO_PATH_FROM_LANDING` (existing) | as today | as today |

Amber (warnings, never refusals):
- **highest point over ~40 cm**: "this gap needs a run (highest point 122 cm at walk): set the leg into m006 to run" - names the
  leg, because the jump uses the gait of the leg INTO the landing mark, not the leg before it. Already running or sprinting:
  "this gap is long for a run (highest point 95 cm)".
- highest point over ~128 cm (Mover's 500 cm/s launch apex, `TheatreRouteJump.h:58-59`): "higher than any jump the animation set
  was made for".
- drop over 275 cm (the climb guideline top reused, doc 90 §4): "a 320 cm drop - a heavy landing".
- take-off more than 45 deg off square to the edge: information only. NOT INVALID: the crossing's 45 deg rule exists because a
  clip warps to ONE face (`TheatreRouteCrossing.h:99-102`); a jump has no face and no warp, and its edge comes from the line, so it
  cannot flip sides.
- bake only: hand-off speed more than 5 % off v_in (a visible speed change at take-off).

---

## 5. Bakeable flip and the tray card

- `_route_bakeable.py:66-71`: `jump` -> `True`, note: "plays a ballistic jump between the take-off and the landing the planner
  derives (stored: the pinned landing); a jump the planner reports INVALID refuses the bake with its reason". Same change:
  `tests/test_route_bakeable.py`, `add_route_event.py:30-32` docstring ("does not play a jump yet" goes), and `theatre_tools.json`
  regenerated deliberately (CLAUDE.md: the mtime check cannot be trusted).
- Card text (`STheatreBlockingActorTab.cpp:1405-1452`, the Pass by / Arrive by helpers): a pill on the card of the mark the
  character LEAVES (S), read from the next mark's preview traversal:
  - "Leave by: jump (auto, 150 cm gap)" / "Leave by: drop (auto, 120 cm down)";
  - stored: "Leave by: jump (accepted)";
  - suggestion (later step): "jump available (150 cm gap; walking round adds 900 cm)" + Accept;
  - amber / INVALID lines under it, exactly where the traversal warnings sit today (`:1165`).
  The landing mark's card says nothing new (its pill stays "walk" unless it is also a mantle/vault mark).

---

## 6. Build order

Each step is one agent, one build, small. The lead builds and runs; agents never build.

| # | Step | Files | Automation tests | The lead's check |
|---|---|---|---|---|
| 1 | **Legs that start on a top** (section 1.4): joined-from-start test on an every-mark build, walk-on-the-top rule, rise from the start surface | `TheatreRouteDetect.{h,cpp}`, `TheatreRouteTraversal.{h,cpp}` | `Theatre.Route.Detect.WalkOnTop`, `.ClimbFromTop` (pure); existing `Theatre.Route.*` unchanged | gate (sh001) md5 a0384c7a; x5 mantle + vault checks unchanged; rb identical; NEW course take on sh002 up to "walk on its top" + "climb the taller box": preview has no traversal on the walk mark, the climb reads mantle/climb by the top-to-top rise, bake passes (also the held-movement-input test the checkpoint is waiting for) |
| 2 | **Jump decision + placement, pure** | `TheatreRouteDetect` (`DetectJump`), `TheatreRouteJump` (`ResolveJumpLeg`, `ReplanFromTakeOff`, `Codes`) | `Theatre.Route.Jump.Detect.*` (drop; level gap; gap to a lower box that a step-off clears -> drop; one it does not -> gap; jump-up refused; joined -> none; same surface -> walk; two dips -> first only); `Theatre.Route.Jump.Resolve.*` (insets; take-off at S when S is past it; apex warnings at walk / run; landing off surface; blocked arc via injected sweep; no run-up; replan lands exactly with N kept) | automation only |
| 3 | **Planning + preview**: probe, requests + precedence, stored-jump branch (replaces the "not a traversal kind" refusal), stitch (skip no-climb-down on a jump leg, landing arrival / query), speed re-plan once, decision string, preview JSON + arc | `TheatreRouteTraversal.{h,cpp}`, `TheatreGenAnimSolveWorld.{h,cpp}`, `TheatreRouteSolvePreview.cpp` | stitch tests with an injected path finder (pure): jump leg off a mantle top is stitched; the existing no-climb-down test still refuses a leg WITHOUT a jump; solver piece times = N x dt; landing-as-arrival | gate md5; no-jump preview JSON identical to a reference taken before step 1; course take on sh002: preview prints the jump block (a `py` script prints it) |
| 4 | **Tray + viewport**: Leave-by pill, amber / INVALID lines, arc drawing | `STheatreBlockingActorTab.cpp`, `TheatreRouteEdit.{h,cpp}` | none (UI) | by hand on sh002: pill text, arc, change the jump leg's gait walk <-> run and watch the amber line come and go |
| 5a | **Records + bakeable (Python)** - parallel with 4 | `_route_bake_records.py`, `record_route_bake.py`, `_route_bakeable.py`, `add_route_event.py`, tests, `theatre_tools.json` | pytest: jump row round trip, old records read unchanged, bakeable table pinned | none |
| 5b | **The bake** (after 3 and 5a): prepare, hand-off with fixed-N replan, flight, touchdown, shared walk-on block, landing pulse, aborts, rows, log, `route-baker/6` | `TheatreGenAnimBaker.cpp`, `TheatreShotSimCommon.h` | existing `Theatre.Route.Jump.*`, `Theatre.Route.Montage.*` unchanged | gate md5; x5 vault + mantle checks unchanged; rb identical; NEW `jc_course_bake.py` / `jc_course_check.py` on sh002: take-off and touchdown within 1 frame of the preview, landing error <= 1 cm, 0 contact steps, A-vs-B root 0, ABP start / land picks in the log, whole course baked end to end |
| 6 | **Jump suggestion + Accept** (walk-around exists) - not needed for the test | `TheatreRouteTraversal.cpp` (Finish, beside the vault probe `:863-880`), tray | pure suggestion tests | by hand |

Before step 1's check: **sh002 has no course.** The checkpoint already says the 98 cm `dirtester_1` cannot test a walk on a top.
The course needs: a vault box, a deep mantle box (~120 cm, 300+ cm deep), a taller climb box beside it (~250 cm), a gap
(~150 cm), a landing box at about the climb box's height. Placing them writes the stage - your call: place them yourself, or
approve a setup script that adds kit cubes to the shot's edits layer (it would print every prim it adds and save nothing until
you say so). Scripts read `test_target.py` as always.

Two-way defaults taken (say if any is wrong): take-off 10 cm / landing 40 cm insets; 5 cm profile + 0.1 cm halving; the
extra build only for takes with an unreachable mark; landing-as-arrival extended from mantle tops to every jump landing (no walk
back after a jump either); amber lines at ~40 cm and ~128 cm apex and 275 cm drop; the 5 % hand-off speed warning; landing pulse 1;
sweep radius agent - 2 cm; the code version bump.

---

## 7. Decisions that are yours (one-way doors), with my recommendation

1. **Please confirm two rulings I was given but cannot find written** (CLAUDE.md, the checkpoint and the doc 89 / 89a / 90 / 90a
   rulings blocks do not have them; the checkpoint still lists the first as OPEN): (a) the flight rule is "distance / entry speed"
   (horizontal speed kept from the approach), not a fixed 500 cm/s launch; (b) a highest point over ~40 cm is an amber "this gap
   needs a run" warning. Both shape every baked jump's recorded decision, so changing them later reads every jump take out of
   date. **Recommend: confirm both as stated** - the spike shows momentum is the only rule with no speed pop at take-off, and
   the run numbers (0.40 s, 20 cm on 2 m) look like a running leap, not a hop.
2. **Jump across where a walk-around exists.** The written ruling (doc 89, 2026-10-13 late) makes jump-across automatic only
   where there is no walk-around, and a suggestion otherwise. I was told "jump-across is automatic (2026-10-14)" without that
   condition. If you meant every gap, walking round stops being the default for gaps. **Recommend: keep the written rule**
   (automatic only with no walk-around, suggest otherwise) - it matches "walk-around is the default", and your test course
   (top to top) is automatic either way.
3. **Bake-record shape for jumps.** Stored words that readers keep forever: `kind` `jump` with `class` `jump` | `drop`, no
   `obstacle_path` / `clip` on a jump row, `cross_point` = the landing, plus the new numbers in 3.6. **Recommend: yes** - it is the
   D3 "additive fields" pattern and the D4 "one word, geometry picks" pattern you already accepted; "drop" is never authored.

Not decided here: the gait style (Neutral vs Relaxed) changes every jump's speed and apex - the checkpoint's open item stands.

## Resolved after this plan was written (main agent, 2026-10-14)
- D1: both rulings are written in CLAUDE.md (Traversals): flight rule = distance / entry speed; apex > ~40 cm = amber "this gap
  needs a run", never a gait change (lead: "yes, i'm fine with the run not walk warning").
- D2: keep the written rule (doc 89 2026-10-13 late, doc 90 option B): automatic jump-across only where there is no walk-around;
  the lead's 2026-10-14 "jump across should be automatic" answered a recommendation worded exactly that way.
- D3: main-agent default (two-way, additive per the accepted D3 pattern): yes.
