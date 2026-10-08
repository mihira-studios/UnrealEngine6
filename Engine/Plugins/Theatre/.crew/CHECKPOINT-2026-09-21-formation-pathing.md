# CHECKPOINT 2026-09-21 — Group formation pathing: BUILT, MEASURED, WORKING

**Everything below was measured on a live bb3 sq02 stage, driven end to end.** 16 runs, ~18 builds,
all in one session. Incremental build is ~15s; the editor takes ~90s to a usable stage. Nothing is
committed to git.

**The lead granted build-and-run authority for this task only** — it is not a standing change to the
"lead owns builds and visual QA" rule ([[feedback_user_owns_builds_and_visual_qa]]).

---

## The problem

N characters walking abreast round a corner all solve the SAME taut polyline and collapse to single
file. Measured baseline on bb3 sq02: **12 shared waypoints at 0.0cm apart** — not "near", identical.
Cross-track retained through the corner: **0–1%**.

## The result

| | baseline | final |
|---|---|---|
| cross-track retained at the corner | 0–3.2cm (**0–1%**) | 234.5cm (**74%**) |
| shared waypoints | 12 @ 0.0cm | **none within 50cm** |
| path reversals | — | **0** |
| segments failing validation unrepaired | — | **0** |
| sharpest turn | — | **63–64°** |
| mark accuracy (5.0cm acceptance) | 0.1 / 1.3 / **5.0**cm | **1.1 / 1.2 / 0.4cm** |
| vertical error | one character **+180cm** | **−0.0cm ×3** |
| reference route clearance | 0.0cm | **60.0cm** |

Also settled: **ADR 30 open item 4 — `PersistentLineBatcher` DOES render in Theatre.exe.** Paths draw
as persistent debug lines. The viewport is now a usable instrument alongside the OBJ dumps.

---

## What was built

All behind `Theatre.Nav.Group.Formation` (**default 0**), so nothing on the shipped path changed.

**ADR 35 D2 + D4 — `PushForComfort`, `MergeJunkWaypoints`.** D2 conditions the reference route before
anything is projected onto it. Direction is SEARCHED (24 directions), radius is the OUTER loop so the
first acceptable candidate is automatically the smallest displacement, every candidate D5-validated on
BOTH adjacent segments. D4 merge runs BEFORE the push, two tests (distance AND angle), failed drops
kept. **D2 is what unblocked everything** — five defects being patched one by one simply stopped
happening because their cause stopped existing.

**Formation layer.** Centroid reference route, band allocation, lateral shortfall → longitudinal
stagger, D5 re-validation throughout, lag resolved by re-sampling the reference at the shifted arc.

**Arrive-together pacing** (`Theatre.Nav.Group.PaceToSlowest`, default 1) — ADR 35 D7's speed-profile
term in the form a proxy drive needs it.

**Harness** — `Theatre.NavMark{Add,FromPrim,Nudge,List,Clear}`, `Theatre.NavGroup{FromWorld,Solve,
Drive,ClearDraw}`, `Theatre.NavDeferred <sec> <cmd>`, viewport path drawing, three Detour primitives
(`SnapPointToNavMesh`, `IsSegmentWalkable`, `GetBoundaryClearanceCm`).

**Character exclusion from the driver's ground query** (`GroundIgnoredActors/Components`).

---

## Eight findings that each cost a run — do not re-learn

1. **`Theatre.Nav.XYMarginCm` default 500 is too small.** The bake box is the AABB of the MARKS plus
   the margin. A 12m detour needs the margin to reach it, or the bake clips the obstacle mid-span and
   returns a plausible wrong answer. bb3 sq02 needs **1600**.
2. **"Characters are not ground" lives in TWO places.** The nav gather excludes them by prim category;
   the driver's ground query is a SEPARATE physics trace that also needs them excluded. Missing the
   second put every proxy on its own Manny's head (**+180.6cm**) and let one climb another and walk
   12m at head height. Character components live on MANY actors — scan every actor and resolve via
   `AUsdStageActor::GetSourcePrimPath`.
3. **The comfort margin must be RELATIVE to the reference.** ADR 35 E1: a taut path lies ON the
   navmesh boundary, ~0cm clearance. Demanding 60cm of an offset FROM that line empties the acceptable
   set in both directions and every character collapses onto the reference. Floor =
   `min(margin, clearance the reference already has)`.
4. **A point-wise clearance check CANNOT detect "wrong side of a wall".** An offset can be on the
   navmesh with excellent clearance and be on the far carriageway. The worst defect of the session —
   the inner character drove straight through the median. Raycast from the reference TO the candidate:
   **walkable destination does not imply reachable offset.**
5. **A lagging character is at a DIFFERENT PLACE ON THE PATH**, not displaced along the local tangent.
   Those are the same thing only while the tangent is constant, and at a corner it rotates 90° between
   stations 30cm apart. Re-sample the reference at the shifted arc.
6. **An index into one array is not an index into another.** The D5 repair derived a waypoint's arc
   from `Stations[Index]` where Index was a WAYPOINT index. Adding via-point insertion silently broke
   that alignment and dragged points to arbitrary arcs — a 180° reversal.
7. **Smoothing then clamping is a NO-OP for anyone riding the limit.** `Clamp` hands back the raw,
   jittery band edge, so the inner two characters came out as clean arcs while the OUTER one stayed
   ragged for several runs. Fix: **erode the BAND itself** (min for the upper edge, max for the lower,
   3-station window) then re-place everyone inside it. Erosion not averaging — an average could widen
   the band past what the corridor allows.
8. **Hygiene needs a HAIRPIN GUARD.** D4's tests validate that a drop stays on-mesh but not what it
   does to the TURN ANGLE. Removing a vertex hands its rotation to its neighbours: dropping 18
   waypoints pushed the sharpest turn 85° → 103° and created two reversals. With the guard
   (`Theatre.Nav.MaxTurnAfterDropDeg` 70): 20 dropped AND sharpest turn fell to **64°**.

---

## Open, in priority order

1. **Interpenetration when the formation INVERTS.** Stress-tested with jumbled goals: structural
   criteria all passed (0 reversals, 0 unrepaired, sharpest turn 63°, marks within 1.2cm) but the
   measured closest approach during the drive was **18.7cm** against a 68cm agent diameter — they walk
   through each other. **Not a tuning miss: band allocation places characters IN ORDER, and an
   inverting formation has no stable order to preserve.** Fix is a pairwise, timed yield through the
   crossing window (detect the pair and the swap arc — both already computed — assign a deterministic
   yield order seeded from mark identity per D8, apply a SUSTAINED longitudinal offset). Half a day.
   **Ask first whether directors actually place inverting marks** — the inversion WARNING may be the
   right answer instead of simulating the swap.
2. **The ABSOLUTE (equal-speed) cross-track profile is unreliable and currently un-guarded.** Once
   path lengths diverge on a doubling-back route it compares points on OPPOSITE LEGS of the U and
   reported 775cm of "cross-track" against an authored 316cm. It was quoted as a headline ("84% at
   equal speed") in runs where it happened to be plausible. **Trust the NORMALISED profile only**, and
   guard the absolute one on longest/shortest path ratio.
3. **The inversion warning has a false positive** — it tests only the SIGN, so a character near the
   group centreline (slot −16cm → +7cm) trips it. Needs a magnitude threshold.
4. **Cross-track is bounded by the corner's real width, not by the code.** ~74% may be the correct
   answer for this geometry: three characters 320cm abreast cannot round a turn that tight and stay
   abreast. Judge by eye, not by pushing the number.
5. **Nothing is committed to git.**

---

## Method lesson — this recurred SEVEN times and it is the most transferable thing here

Every "fixed" claim that turned out wrong was validated against a **proxy** for the property, never
the property itself:

- total spread could not tell abreast from single file;
- monotonic effective arc could not see scattered geometry;
- segment validation fired but did not repair;
- a 90° reversal threshold passed an 84° kink;
- aggregate cross-track improved while ONE character stayed visibly broken;
- the absolute profile printed a confident number under exactly the conditions that break it;
- identical results to five significant figures across runs with different inputs were investigated as
  a solver bug rather than recognised as impossible (two editors were writing one log).

**The lead's screenshots were the oracle every time, and were right before the numbers were.** The
structural reason: these metrics measure the GROUP; a human eye measures the WORST MEMBER. When a
metric says clean and a human says broken, **the metric is the suspect** — ask for the picture rather
than defending the number.
