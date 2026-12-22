# 89a - How a Route leg crosses its obstacle (vault / hurdle / mantle / climb)

Status: DESIGN ONLY (unreal-engineer, 2026-10-13). Nothing built, run or edited; no git. Resolves doc 89's top risk ("the path
planner walks around obstacles, so a leg never crosses its box"). Lead rulings 2026-10-13 appended to doc 89 (fall beat
last-of-last-mark, additive record fields, mantle->climb by height, shove waits) are taken as given. Line numbers read 2026-10-13.

> **SUPERSEDED IN PART (2026-10-13, slice X2 as built):** the lead changed the authoring model (doc 89, "AUTHORING CHANGE"):
> the traversal is a MARK ON THE OBSTACLE, stored as the leg event on the leg INTO that mark, always pinned
> (`cross_point` = the mark, `cross_direction` = square-on). Section 3.2's "straight line between the leg's two marks" is replaced by
> the approach (previous mark -> obstacle mark) and, for vault / hurdle, the exit (obstacle mark -> next mark). The rules, codes,
> storage mapping and the obstacle mark's time are in `Source/Theatre/Private/Blocking/TheatreRouteCrossing.h` (authoritative).

> **LEAD RULING (2026-10-13), recorded here:** obstacle size bands are guidelines - lead: *"these sizes should be a guideline and
> not a rule"*. As built (X2): vault / hurdle guideline height ~70-110 cm and depth up to ~60 cm, the climb's 275 cm top, and every
> clip's listed band are WARNINGS (`FCrossingGeometry::Warnings` / `FCrossingResult::Warnings`), never INVALID. The 150 cm
> mantle / climb split stays as the clip SELECTION (lead D4).

## Summary for the lead (plain language)

- **Why it is broken today.** Theatre builds its own walkable surface from the stage geometry, and a prop is part of it: its sides
  block, its top is a separate walkable patch. The path between two marks therefore goes around the box. On top of that, the build
  throws away every walkable patch not connected to the take's first and last mark - so the top of a climb box is deleted before any
  path is searched.
- **Recommended fix ("split the leg"):** a leg that carries a vault/hurdle/mantle is planned in three pieces: walk (normal path) to
  the take-off point in front of the obstacle -> the clip carries the character across/up -> walk (normal path) from the landing
  point to the mark. The take-off point, the landing point and the crossing are computed from the obstacle's box and the straight
  line between the leg's two marks, exactly as GASP's own traversal places its warp targets (the spikes already did this). No extra
  surface builds; the surface just also keeps the patch the landing point stands on.
- **When the event goes INVALID:** the straight line between the two marks misses the obstacle; it meets the obstacle too obliquely;
  the obstacle's height is outside every clip of that kind; a vault/hurdle obstacle is too deep to clear; a mantle/climb mark is not
  on the obstacle's top; the take-off or landing point is not on walkable ground. Each with its reason; the preview and the bake run
  the same function, so they agree.
- **Takes without events do not change** (GenAnim gate a0384c7a, every solo Route bake): the new code only runs for a leg that
  carries an event.
- **No lead decisions needed** - everything here is a two-way door (code, not data). The one number to know: "too oblique" defaults
  to 45 degrees between the line and the obstacle face (two-way, shown on the card).

---

## 1. How the planner builds and searches today (evidence)

| Step | Code | What it means for an obstacle |
|---|---|---|
| Gather | `TheatreGenAnimSolveWorld.cpp:169-178` -> `TheatreNavGeometry::GatherNavGeometry`; params: search box, agent, OBB fallback, `bIncludeCharacters` only (`TheatreNavGeometry.h:80`) | every stage prim's collision in the box is gathered; there is **no per-prim exclusion** |
| Area policy | `TheatreNavAreas.cpp:88-96`: Env / Prp walkable; Fol / Chr / Other / Unknown blocking (characters skipped earlier, `TheatreNavGeometry.cpp:961-966`) | a kit box (prop) is walkable on top and solid at its sides |
| Recast | own build, not `UNavigationSystemV1` (`TheatreNavRecast.cpp`); ledge + low-height filters (`:930-941`) | the box top is a separate walkable patch, 100+ cm above the floor, beyond `walkableClimb` |
| Mark-anchored pruning | anchors ONLY the START and GOAL marks (`TheatreNavRecast.cpp:886-904`, `PruneToAnchoredComponents(MakeArrayView(MarkAnchors, 2), ...)` `:968`); default on (`TheatreGenAnimSolveWorld.cpp:190`) | **the box top is deleted** unless START or GOAL stands on it; an intermediate mark on top cannot even snap |
| Detour | no off-mesh connections are supplied (`TheatreNavDetour.cpp:104-108`; the engine supports them: `Engine/Source/Runtime/Navmesh/Public/Detour/DetourNavMeshBuilder.h:108-111`, `Private/Detour/DetourNavMeshBuilder.cpp:317-365`) | nothing links the floor to the top or one side to the other |
| Path | `StitchRoute`: one `TheatreNavQuery::FindPath` per mark pair (`TheatreGenAnimSolveWorld.cpp:44-80`); `legPath direct` refused by the bake (`TheatreGenAnimBaker.cpp:1965-1968`) | the leg goes around the box; across a wall that splits the area it fails ("on the navmesh but not connected", `TheatreNavQuery.cpp:539`) |
| Solver | corner rounding validates shortcuts with `IsSegmentWalkable` (`TheatreGenAnimSolveWorld.cpp:268-273`) | a segment through the box would be rejected / bent |
| Preview | the same `BuildWorldNavmesh` + `SolveOnBuiltNavmesh` (`TheatreRouteSolvePreview.cpp:308, 318`) | anything changed in SolveWorld changes preview and bake together |

**How the spikes passed.** `TheatreMontageSpike.cpp` builds no surface at all (no `FindPath` / `BuildWorldNavmesh` in it): the
character walks a straight line x0 -> x1, the box is spawned ON that line, centred `boxat` cm along it, its depth along the leg
(`TheatreMontageSpike.cpp:39-44`, its top comment), and the clip's warp targets come from the box by GASP's own rule - FrontLedge on the near top edge, its normal
facing the actor, X of the warp rotation pointing INTO the obstacle; BackLedge / BackFloor from the far edge and the clip's
`Distance_From_Ledge` curve (`:1422-1429`). The hand-off happens while walking at the clip's entry speed when the root-to-FrontLedge
distance equals the clip's root displacement to the FrontLedge window end (`:46-47`). The climb box was attached to the stage actor
only because it was transient (`AttachClimbBoxToStage`, `TheatreMontageSpike.cpp:56-58` (top comment)); a real stage prim is stage ground already
(`TheatreGround.h:20-27`).

---

## 2. Options

| | (a) Exclude the obstacle from the build | (b) Split the leg: path -> clip segment -> path (RECOMMENDED) | (c) Off-mesh link across the obstacle | (d) Gather a "cut" through the obstacle |
|---|---|---|---|---|
| What | gather skips the event's obstacle prim | take-off and landing points derived from the box; the leg = FindPath(prev mark -> take-off) + clip segment + FindPath(landing -> mark) | supply `dtOffMeshLinkCreateParams` at the derived take-off/landing; FindPath uses the link | carve a corridor in the box's collision |
| Build cost | one extra build per take (two navmeshes: other legs must still avoid the box) | none extra; pruning keeps one more patch | none extra, but the build data changes | engine-style geometry editing |
| Mantle / climb (end on top) | **impossible**: the top is gone with the box | works if the pruning keeps the landing's patch (section 3.3) | works only with the same pruning change (links do not connect heightfield patches) | n/a |
| Determinism | fine | fine (pure geometry on fixed inputs) | fine (Detour is deterministic) | fine |
| Preview = bake | yes | yes (one function) | yes | yes |
| Crossing / INVALID | path ∩ box: the path may skirt the box's footprint - no reliable "does it cross" | explicit, from geometry (section 3.2) | the link IS the crossing; validity still needs (b)'s geometry to place it | unclear |
| What the bake drives | one polyline straight through where the box is - the follower walks into the box until the clip starts | approach polyline, clip, then a NEW move from the landing (the drive already re-requests per segment pattern exists: GOAL action after `OnRequestFinished`) | path contains the link segment; the follower would try to walk it | n/a |
| GenAnim / no-event takes | unchanged if skipped only with events | unchanged | build data changes only with events | - |
| Verdict | rejected (kills mantle/climb, second build) | **chosen** | rejected: needs all of (b)'s geometry anyway, plus a build-data change, for no gain | rejected |

(c) would only pay off for multi-obstacle routing (letting the planner CHOOSE to vault). That is H1's "offers" (needs `traversal.json`,
not started) - out of scope; (b) leaves room for it.

---

## 3. The chosen design: split the leg

### 3.1 Obstacle box
The obstacle prim's oriented box in UE world: the union of the local bounds of every primitive component the stage actor generated
under `obstacle_path` (`AUsdStageActor::GetGeneratedComponent` / the component's prim path), expressed in the obstacle prim's frame.
Top Z = box top; base Z = stage ground traced under the take-off point (`TheatreGround::TraceStageGround`). Height = top - ground.
C++, game thread, one function (`TheatreRouteCrossing::Resolve`), used by the preview and the bake.

### 3.2 The crossing (R69-1 "derived", pinned only when the director pins it)
Inputs: the leg's previous mark P and destination mark M (authored locations), the obstacle box, the event kind, its clip facts.
1. Line P->M (horizontal). Entry face = the first box side face the line enters. **No hit = INVALID "the leg from P to M no longer
   crosses <obstacle>"** (moving a mark off-line flips it, the H1 acceptance).
2. `cross_direction` = minus the entry face's outward normal (horizontal) - GASP's FrontLedge rule (spike `:1422-1425`), so the clip
   always meets the face square-on even when the marks are a little oblique. Angle between line and that direction > 45 deg = INVALID
   "too oblique" (two-way default; GASP itself warps any angle, but a heavily skewed warp is a visible slide).
3. `cross_point` = the line's hit point on the entry face's TOP edge (FrontLedge location).
4. Height check against the kind's clips (clip table in `beat_clips.json`, doc 89 step 2): vault / hurdle: the clip's band; mantle:
   GASP's split, Mantle 0-150 cm, Climb 150-275 cm (`CHECKPOINT-2026-10-10...` B.1; lead ruling D4: mantle picks climb by height).
   Outside every band = INVALID with the measured height.
5. Depth (along `cross_direction`): vault / hurdle need BackLedge within the clip's reach (the clip's `Distance_From_Ledge` curve, as
   the spike reads it, `:376-377`); too deep = INVALID "too deep to vault (X cm) - use mantle". Mantle / climb: M must be ON the top
   face (inside the top footprint, Z within tolerance of the top) - else INVALID "a mantle ends on top of <obstacle>: place the mark
   on it" (climb-over is not offered).
6. Take-off point T = FrontLedge root target minus the clip's root displacement to the FrontLedge window end, along `cross_direction`
   (the spike's hand-off rule, `:46-47`). Landing point L = where the clip's root ends: vault / hurdle from BackFloor; mantle / climb
   the clip's modelled stop on the top (the climb-top early-stop model, PASSED 3a-3c, `RUN-STATE:1274`). T and L must snap to the
   navmesh (same snap extents) - else INVALID "no room to take off / land".
7. A pinned event (`pinned`, `cross_point`, `cross_direction` authored) skips 1-3 and uses the pin; 4-6 still apply.

All of it is deterministic arithmetic on authored data, box bounds and clip facts. The derived values are written into the bake
record (lead ruling D3, additive) - never into the route file for an unpinned event (`_route_take.py:604-613`).

### 3.3 Planning with it
- `StitchRoute` (`TheatreGenAnimSolveWorld.cpp:44-80`) gains one kind of leg: for an event leg it stitches FindPath(P -> T), then a
  **clip segment** T -> L (no FindPath; flagged so corner rounding and `IsSegmentWalkable` never touch it), then FindPath(L -> M).
- **Pruning keeps every mark and every landing point's patch** (`PruneToAnchoredComponents` already takes an array view, `:968`) -
  ONLY when the take has an event; otherwise the two-anchor call is unchanged, so no-event builds are byte-identical. (Today an
  intermediate mark standing on a raised patch fails for the same reason; this does not fix that in general - out of scope.)
- **Solver timing**: the clip segment is a fixed piece - duration = clip time from hand-off to RECLAIM, entry speed = the clip's
  walk-in speed, exit speed = the clip's out speed (clip facts). The pure solver (`TheatreGenAnimSolver`) needs a node type with a
  given arrival / departure speed instead of a stop (today only `Leg1StartSpeedCmS` exists for leg 1, `TheatreGenAnimSolveWorld.h:98-101`).
  Pure code, unit-testable without a world.
- **Run-up growth** (+1240 cm around the marks, doc 85): T and L lie between P and M or within the obstacle's footprint, so they are
  inside the marks' box already; the Z band (`Theatre.Nav.ZAboveCm` default 500, `TheatreGenAnimSolveWorld.cpp:103-104`) covers a
  275 cm climb. No interplay beyond that.

### 3.4 Baking with it
The drive requests the approach polyline P->T (existing `RequestPolylineMove`); at T the montage player (doc 89 step 2's lift) takes
the root with the warp targets from 3.2; at RECLAIM a new move L->M (the GOAL-action-after-`OnRequestFinished` pattern,
`TheatreGenAnimBaker.cpp:2903-2955`, already re-enters the driver mid-route). Mantle / climb land on a stage prim, which the ground
probe accepts (`TheatreGround.h:20-27`); the descent rule (spike P4) lands vault / hurdle on the floor.

### 3.5 Kinds
| Kind | Landing | Clip source | Status |
|---|---|---|---|
| vault | far floor (BackFloor) | walk / run vault by gait | spike G-S1V PASSED |
| hurdle | far floor | hurdle_walk | **no spike run** - bake refuses until one passes (two-way) |
| mantle (<= 150 cm) | on top | Mantle_1_0 set by gait | S1C-P1..P3 + climb-top fix PASSED |
| mantle -> climb (150-275 cm) | on top | high_walk | S1C-P1..P5 PASSED |

### 3.6 GenAnim gate (a0384c7a) and solo Route bakes
Every change is entered only when a leg carries an event: the stitch loop's default branch, the two-anchor prune and the solver's
stop nodes are untouched otherwise. GenAnim marks cannot carry events. Proof each slice: the gate md5 on sh001 and a no-event solo
Route bake on sc_02 sh002 byte-identical to a reference CSV taken before the first slice.

---

## 4. Slices (replace doc 89 steps 2 / 4 / 5), one agent each

Ownership notes: the tray "+ Event" UI is another agent's (TheatreEditor); `TheatreShotSimCommon.cpp` and `_route_posture.py` are
another agent's until they land - none of these slices touch them.

| # | Slice | Agent / model | Owns | After | Acceptance |
|---|---|---|---|---|---|
| X1 | **Montage player lift** (doc 89 step 2): root-motion consumer, warp adapter, warp targets from a box + face, hand-off, P4 descent, RECLAIM, get-up consumer -> production `Blocking/TheatreRouteMontage.{h,cpp}`; spikes call it | unreal-engineer, opus | `TheatreRouteMontage.*`, `TheatreMontageSpike.*`, `TheatreRagdollSpike.cpp` | - | spike S1V / S1C / G1 numbers unchanged; gate md5; solo Route CSV identical |
| X2 | **Crossing function** (pure where possible): obstacle box from the stage actor, 3.2 steps 1-7, INVALID reasons; clip facts for traversal clips (`TheatreBeatClips` + `beat_clips.json` event section) | unreal-engineer, opus | new `TheatreRouteCrossing.*`, `TheatreBeatClips.*`, `beat_clips.json` | parallel with X1 | automation tests on synthetic boxes: square, oblique 30/60 deg, miss, too high, too deep, mark not on top, pin |
| X3 | **Solver clip node**: given arrival / departure speeds and a fixed-duration fixed-displacement segment | unreal-engineer, sonnet | `TheatreGenAnimSolver.{h,cpp}` + tests | parallel with X1/X2 | existing 13 solver tests unchanged; new node tests |
| X4 | **Planning**: stitch with the clip segment, N-anchor pruning when events exist, preview reports crossing / take-off / landing / INVALID | unreal-engineer, opus | `TheatreGenAnimSolveWorld.*`, `TheatreNavRecast.cpp` (prune call only), `TheatreRouteSolvePreview.cpp`, `TheatreRouteTiming.*` | X2, X3 | preview on sc_02 sh002 vault and climb boxes; drag a mark off-line -> INVALID; gate md5; no-event preview identical |
| X5 | **Bake vault / mantle / climb** (doc 89 step 5): drive split + montage player + record rows (with X6) + lift the event refusal for vault / mantle; `_route_bakeable.py` flipped in the same change | unreal-engineer, opus | `TheatreGenAnimBaker.cpp` | X1, X4, X6 | doc 89 T3 / T4; gate md5; solo Route CSV identical |
| X6 | **Record fields** (D3, additive): event begin / end seconds, clip, derived crossing; `record_route_bake` / `_route_bake_records` / readers | python-engineer, sonnet | `_route_bake_records.py`, `record_route_bake.py`, `get_route_take.py`, `_route_bakeable.py`, tests | parallel with X1-X4 | pytest round trip; old records read unchanged |
| X7 | **Viewport crossing display** (doc 89 step 4's tray half): take-off, crossing, landing drawn on the leg; red + reason when INVALID | unreal-engineer, sonnet | `TheatreRouteEdit.cpp` drawing only (coordinate with the "+ Event" agent on `TheatreRouteEdit.h`) | X4 | lead visual on sh002 |

X5 and the doc 89 fall-bake slice both own `TheatreGenAnimBaker.cpp`: run them one after the other (fall first is fine - it needs
only X1).

## 5. Lead decisions
None one-way. Two-way defaults taken: square-on crossing direction from the obstacle face (GASP's rule) with a 45 deg obliqueness
limit; hurdle refused until a spike run passes; pruning anchors extended only for takes with events; derived crossing recorded in
the bake record, never in the route file.
