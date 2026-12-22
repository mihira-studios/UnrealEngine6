# ADR 35 — Path Generation: Comfort Margin, Waypoint Hygiene, and Deferred Curve Smoothing

**Status: PROPOSED, pending lead ratification.** Written 2026-08-27 against **measured data from real
probes**, not against reasoning — which is a first for this ADR family and the reason several of its
decisions differ from what the earlier notes proposed.

**Scope.** Everything that happens to a path *after* `findStraightPath` returns. Implements brief 21
**A8** (plausible human paths, not shortest paths). Depends on ADR 33 + A1/A2 (the solve), ADR 34 (the
geometry it runs over), and **ADR 32 D4** (the output contract and its consumer).

**Supersedes nothing.** It does, however, retire three candidate approaches recorded in the working
notes — see *Rejected alternatives*.

---

## Evidence base — measured 2026-08-27 from two post-substitution probe runs

Both runs are real bb3 `sq01` solves. `114049` is the long reference L (8,919 cm separation);
`114311` is the 788 cm obstacle-dense pair whose straight line is 69.6% off-mesh.

### E1 — Every waypoint sits at exactly 0.0 cm boundary clearance

Not "near" the boundary — **on** it, on both paths, at every waypoint. This is a structural property
of taut-line string-pulling, not bad luck: a taut line around a convex obstacle lies on the navmesh
boundary by construction. Since the boundary is already inset by `rcErodeWalkableArea` (agent radius
quantised to whole cells, 40 cm at radius 34 / cs 10), a 0 cm waypoint means the character's capsule
edge grazes the obstacle surface.

### E2 — The two A8 defects DO NOT co-occur, and that changes how each is gated

| | `114049` long L | `114311` cluttered |
|---|---|---|
| separation | 8,919 cm | 788 cm |
| straight line off-mesh | 17.0% | **69.6%** |
| detour | 18.1% | 6.8% |
| median clearance, longest segment | 341–418 cm | **16 cm** |
| shape | two dead-straight runs + one ~70° corner | hugs for its entire length |
| A8 defect exhibited | #2 (uninteresting) | #1 (hugging) |

99.6% of the long path's length (10,487 of 10,530 cm) is in its two straight runs. **The lead's
"hugging the periphery of holes" complaint is the cluttered regime; the "long straight lines"
complaint is the open regime. A single global knob serves neither.**

### E3 — Comfort-margin cost, measured

Interior waypoints pushed to a target boundary clearance, every sample re-validated on-mesh,
endpoints fixed:

| target clearance | long L | cluttered |
|---|---|---|
| +40 cm | +0.32% | +5.8% |
| +60 cm | +0.48% | **+10.2%** |
| +80 cm | +0.63% | +16.9% |
| +100 cm | +0.80% | +17.6% |
| +200 cm | +1.61% | +37.7% |

**This settles the cost question the lead raised.** Straight-ish paths — which is most of them — pay
under 1%. Obstacle-dense routes pay ~10% for a comfortable 60 cm. The earlier working-note fear of a
large time penalty was based on a **broken prototype** whose push direction was unsigned (see
*Rejected alternatives* 4); its +200% figure is an artefact and must not be quoted.

### E4 — The marks pin the minimum clearance, and no post-process can lift it

On the cluttered path, minimum clearance saturates at **20.0 cm** no matter how hard the interior is
pushed; on the long L it stays at **0.0 cm**. Those are the marks' own clearances — endpoints cannot
move, because a mark is a mark. Comfort margin governs the path *interior*; the terminal approach is
bounded by mark placement. Under the 2026-08-27 ruling that prim-origin marks are a harness artefact
this is expected, but it remains true for any mark a director places near an obstacle.

### E5 — Junk waypoints are systematic, and naive merging is unsafe

`findStraightPath` emits near-degenerate waypoints on both paths: a **42.4 cm** pair on the long L;
**36.1 cm** and **70.7 cm** pairs plus a **1.5°** turn on the cluttered one. Two distinct kinds of
junk — near-duplicate *by distance*, near-collinear *by angle* — and a merge pass needs both tests.

**Measured trap:** dropping the long path's 42.4 cm near-duplicate takes the polyline **off-mesh** at
the corner. The working notes predicted this ("collapsing the pair shifts the corner by up to 43 cm");
it is now confirmed, not predicted.

### E6 — Densifying before pushing costs 2–3× the length for the same clearance

Long L at a 100 cm target: **+225 cm** densified versus **+84 cm** pushing the merged waypoints only.
Densification tracks a curving corridor better above ~150 cm targets and is not worth its cost below
that.

---

## Verified engine facts — read from source this session, not recalled

Each cost a real check and each changes a decision. **Per standing project convention nothing here has
been compiled; these are static reads.**

**V1 — The output contract is a sparse polyline, and its consumer already exists.** ADR 32 D4:
`MakeShared<FNavigationPath>(Polyline, /*Base=*/nullptr)` into
`UTheatrePathFollowingComponent::RequestMove`, consumed at `TheatreWaypointTake.cpp:287`. There is no
curve type anywhere in that path.

**V2 — Intermediate path points are consumed with essentially ZERO tolerance.**
`PathFollowingComponent.cpp:952` sets `CurrentAcceptanceRadius = PathPointAcceptanceRadius` for every
non-final point, which is `GET_AI_CONFIG_VAR(PathfollowingRegularPathPointAcceptanceRadius)` (`:899`).
`UAISystem`'s constructor sets `AcceptanceRadius = 5.f` and **never sets that property**
(`AISystem.cpp:25-27`), and no shipped ini assigns it — so it is **0.0**. The reach test is
`HasReachedInternal(..., CurrentAcceptanceRadius, 0.05f)` (`:1309`) — 5% of agent radius — plus a
`SegmentDot < 0` plane crossing (`:1297-1302`). The ~60 cm figure ADR 32 D6.3 derives applies to the
**final** point only (`:949-950` → `GetFinalAcceptanceRadius`).

**V3 — The follower advances ONE segment per update.** `:1076-1080` —
`HasReachedCurrentTarget → OnSegmentFinished(); SetNextMoveSegment();` with **no loop**. So if sample
spacing is below the distance the character covers in one tick (≈2.5 cm at 150 cm/s and 60 fps, ≈5 cm
at 30 fps), the follower falls one point behind per tick and its steering target sits *behind* the
character. **Dense sampling is actively harmful with this consumer, and the floor is set by per-tick
travel, not by the acceptance radius.**

**V4 — Motion matching's trajectory is pluggable, and by default it does NOT know the future path.**
`IPoseSearchTrajectoryPredictorInterface::Predict(FTransformTrajectory&, NumPredictionSamples, SecondsPerPredictionSample, NumHistorySamples)`
(`PoseSearchTrajectoryPredictor.h:27`), driven via
`UPoseSearchTrajectoryLibrary::PoseSearchGenerateTransformTrajectoryWithPredictor`. The default path
extrapolates from current velocity and acceleration
(`FPoseSearchTrajectoryData::FDerived::Velocity/Acceleration`,
`UpdatePrediction_SimulateCharacterMovement`). **Both the interface and that entry point are marked
`Experimental` in 5.8** — `UE_EXPERIMENTAL(5.8, ...)` appears on the interface itself.

---

## Decision

### D1 — The output stays a SPARSE POLYLINE. Curve fitting is DEFERRED, not rejected

No quadratic/cubic/NURBS fit in v1.

**Three independent reasons, and the third alone is sufficient:**

1. **Motion matching already does the smoothing, with better material than a spline.** The realised
   motion is composed from captured clips, so a polyline corner comes out as a real human turn. A
   spline would be interpolating geometry that the animation system then overrides anyway.
2. **The consumer punishes dense sampling** (V2/V3). A sampled curve is a dense polyline, and below
   per-tick travel the follower lags. Paying for smoothing and getting steering lag is the worst
   outcome available.
3. **A spline through the current waypoints is unsafe by construction.** Every waypoint is at 0 cm
   clearance (E1), so *any* bulge leaves the navmesh immediately. Curve fitting only becomes safe
   *after* D2 has bought clearance — so even if we build it, it is strictly downstream of D2.

**What would reopen it:** the proxy rehearsal looking wrong on a corner *after* D2 and D7 are in. That
is a measurement, not a preference, and it is cheap to take.

**Door: two-way.** Adding a fit later changes one stage's output, not the contract — D1 keeps the
contract at "polyline of `FNavPathPoint`", which is what V1 already consumes.

### D2 — Comfort margin: push INTERIOR waypoints, and SEARCH the direction

For each interior waypoint whose clearance is below the target margin, find the on-mesh position
achieving the margin **with the smallest displacement**, by searching directions and radii. Endpoints
are marks and never move.

**The direction MUST be searched, not derived, and this is the single most important implementation
note in this ADR.** Every waypoint sits exactly *on* a boundary edge (E1), so the analytic
"away from the nearest boundary" normal is **degenerate and unsigned** there — half the pushes go
straight off the mesh. A prototype built on the analytic normal produced clearance that got *worse*
with margin (median 34.7 cm unpushed → 26.5 cm at a 200 cm target) and inflated length by up to 207%.
Both symptoms were the bug, not the problem. **If a future reader sees clearance falling as margin
rises, this is why.**

**Smallest displacement, not largest clearance,** is the selection rule: displacement is what added
length is made of, and E3's costs depend on it.

**Do not densify first.** Push the merged waypoints (E6). Densification is a fallback for corridors
that curve too hard to track, gated on a target above ~150 cm.

### D3 — The margin is expressed as clearance BEYOND the erosion inset, and derived

`Theatre.Nav.ComfortMarginCm`. The navmesh boundary is already `ceil(AgentRadiusCm / CellSizeCm) *
CellSizeCm` inside the true obstacle (40 cm at 34/10 — the same quantity ADR 33 D12 derives for the
snap tolerance), so a margin of M means the capsule passes **M cm clear of the obstacle surface**. The
number is therefore directly interpretable in human terms rather than being a tuning constant.

**The derivation, once the proxy runs:** `M ≥ expected root-motion deviation + desired visual
clearance`. The deviation term exists because motion matching moves the character by clip root motion,
which has no knowledge of the corridor (V4) — see D7. Until the proxy has been measured, M ships as a
cvar **with this derivation recorded in the header**, defaulting to 60 cm on E3's evidence that 60 cm
costs 0.5% on open paths and ~10% on cluttered ones.

**Do not reuse the snap tolerance as the comfort margin.** They share a derivation input and answer
different questions — one asks "is this mark on the navmesh", the other "how far from the rock should
the character walk". Separate cvars sharing a default, exactly as ADR 33 A1 ruled for
`SurfaceFuseToleranceCm` versus `walkableClimb`.

### D4 — Waypoint hygiene: two tests, not one, and both re-validated

Drop a waypoint that is either **near-duplicate by distance** (below `MinWaypointSeparationCm`) or
**near-collinear by angle** (turn below `MinWaypointTurnDeg`). E5 shows both kinds occur in real
output, and an angle test alone misses the 42.4 cm pair while a distance test alone misses the 1.5°
turn.

**Every drop is re-validated.** Removing a waypoint moves the line, by up to the separation dropped,
and E5 measured that taking the long L off-mesh at its corner. A drop that fails validation is
**kept** — junk geometry is better than an off-mesh path.

Run the merge **before** D2's push, so the push operates on real corners rather than on
near-duplicates whose individual positions are meaningless.

### D5 — Every geometric edit is raycast-re-validated, with a defined fallback

`dtNavMeshQuery::raycast` on each modified segment. On failure: reduce the edit (smaller push, keep
the waypoint) and retry, then fall back to the unmodified geometry for that span. **Never emit an
unvalidated edit.** Report per-solve how many edits were reduced or reverted — a path that silently
declined to be comfortable must not read as a comfortable path.

This is the guard that keeps D2 and D4 from being able to produce a path that clips through geometry,
which is the failure class this initiative has been built to exclude.

### D6 — Report terminal clearance separately from interior clearance

Because the marks pin the minimum (E4), a single "minimum clearance" number attributes a mark-placement
limitation to the path generator. Two numbers: minimum clearance over the interior, and the clearance
at each mark. Per this family's standing reporting rule, a count is only diagnostic next to its
complement.

### D7 — Feed the solved path to motion matching through a CUSTOM PREDICTOR, never by densifying

Implement `IPoseSearchTrajectoryPredictorInterface` (V4) and supply the **solved path** as the future
trajectory, sampled at the schema's `SecondsPerPredictionSample`. Do **not** achieve the same effect by
densifying the polyline handed to the follower — V3 makes that a steering-lag bug.

**Why this matters more than it looks.** The default predictor extrapolates from current velocity, so
the character **cannot anticipate a corner**: it arrives, the desired direction rotates, and the turn
is played reactively. Worse, motion matching's natural corner behaviour begins turning toward the
*inside* of the turn — and at a taut-line corner **the obstacle is on the inside**, because that is
what made the corner. So the default configuration steers the character into the object it was already
grazing at 0 cm clearance. **This is why D2 is safety-critical rather than cosmetic, and why "motion
matching will smooth it" is not a substitute for D2.**

**Door: one-way-ish, and flagged as such.** It couples Theatre to an `Experimental` UE interface
(`UE_EXPERIMENTAL(5.8, "Experimental pose search function, API may change in the future")`) on an
engine pinned at 5.8.0 with, per brief 21 §Constraints, zero cushion. The fallback — accept the
default velocity predictor and carry a larger D3 margin to absorb the deviation — must stay viable, so
**D2's margin must never be tuned down on the assumption that D7 is in place.**

**LEAD RULING 2026-08-27: the Experimental dependency is ACCEPTED.** Evaluation follows; it was run
after the ruling and does not reopen it.

#### D7 evaluation — verified from engine source 2026-08-27

**Verdict: viable, and materially cheaper than this ADR assumed, with one design correction.**

**V5 — A working reference implementation exists in the plugin Theatre already depends on.**
`UMoverTrajectoryPredictor` (`Mover/Public/MoverPoseSearchTrajectoryPredictor.h`) implements the
interface against `UMoverComponent`. Theatre drives the proxy through Mover
(`TheatreMoverComponent`, ADR 32), so this is not an analogous example — it is the class our
predictor either subclasses or stands beside.

**V6 — Epic exposes a public static helper explicitly for external composition.**
`static void UMoverTrajectoryPredictor::Predict(UMoverComponent&, FTransformTrajectory&, NumPredictionSamples, SecondsPerPredictionSample, NumHistorySamples, MoverSamplingInterval, bDisableGravity)`
— commented *"Share code in static helper functions so we can call it from AnimNext, which doesn't
support interfaces."* **This is the design: delegate to Epic's helper, then correct the tail from the
path.** We do not reimplement Mover prediction.

**V7 — The trajectory is WORLD SPACE.** Samples are written from
`MoverComponent.GetPredictedTrajectory(...)[i].Transform.GetLocation()` with no space conversion, so
solved path points go in directly. `FTransformTrajectorySample` is `{FQuat Facing, FVector Position,
float TimeInSeconds}` (`Engine/Public/Animation/TrajectoryTypes.h:18`); history is `t < 0`, the
current sample is `t == 0`, predictions are `t > 0`.

**V8 — Epic's own prediction is an IDEAL projection, not a simulation.** `UMoverComponent.h:541-542`:
*"projecting ideal movement without doing full simulation and collision."* This materially lowers the
bar for D7 — the baseline we are replacing already ignores collision and walks straight through a
corner, so a path-derived tail is not competing with a high-fidelity forecast.

**Three traps, each of which would fail silently:**

1. **`Predict` is a NO-OP if the trajectory array is not pre-sized.** It requires
   `Samples.Num() == NumHistorySamples + 1 + NumPredictionSamples` and, on mismatch, logs a `Warning`
   and **leaves the trajectory untouched** — motion matching then runs on a stale or zeroed
   trajectory with no error. Pre-size and assert, never trust the warning to be seen.
2. **Index convention is positional, not searched.** History `[0 .. NumHistorySamples-1]`, current
   `[NumHistorySamples]`, predictions `[NumHistorySamples+1 ..]`. Writing predictions from index 0
   compiles and produces a trajectory that describes the past.
3. **`GetPredictedTrajectory` returns the CURRENT state as element 0**, not the first prediction
   (`MoverComponent.h:542`, and Epic's own comment `// IMPORTANT! The first sample returned is
   actually the current state`). Off-by-one here shifts the whole trajectory one sample into the past.

**The design correction — a path is geometry; a trajectory is TIME-PARAMETERISED.** To emit samples at
`SecondsPerPredictionSample` we must know how fast the character will be moving at each station, which
means a **speed profile**, not just a polyline. Its inputs already exist as decisions elsewhere: the
mark's gait (ADR 32 D8's `ETheatreMarkGait`) and the shot duration (D9 above). **Pure path
substitution without a speed profile is worse than the default predictor**, because it would tell
motion matching "you will be at X in 0.4 s" when the Mover will not put the character there — and the
default at least stays self-consistent with the Mover.

**Therefore D7 is HYBRID, not a replacement:** take Epic's Mover prediction for the near term, where it
is accurate and self-consistent, and blend to the path-derived trajectory over the far term, where the
Mover is blind to the corner. The blend horizon is a tunable; the near-term anchor is what keeps the
trajectory physically honest.

**Accepted cost, stated because it is not free.** The predictor is supplied to
`UPoseSearchTrajectoryLibrary::PoseSearchGenerateTransformTrajectoryWithPredictor`, which is called
from the AnimBP. Theatre's proxy AnimBP is currently Epic's `SandboxCharacter_Mover_ABP` (ADR 32 D7),
which we do not own — so D7 **requires a Theatre-owned AnimBP** derived from it. ADR 32 D7's
`ProxyAnimBlueprintClass` setting is already the hook, so this is a content task with an existing
landing site rather than a new mechanism.

### D8 — Lateral variance (A8 defect 2) is DEFERRED until the proxy has been watched

Do not build a meander in v1.

**Reason:** motion matching will not reproduce a perfectly straight line anyway — clip selection
varies — so some of A8 defect 2 may arrive free. Whether that reads as "interesting" or as "noise" is
a QA judgement that costs one look at the proxy and cannot be settled by argument. Building a
deliberate meander first risks stacking synthetic variance on top of natural variance.

**Requirements recorded now, for when it is built** (they are cheap to state and expensive to retrofit):

- Amplitude **capped by measured clearance** at each station, not a global constant.
- **Arc-length parameterised**, or it bunches on short segments.
- **Wavelength** long enough to read as drift rather than weaving — an amplitude without a wavelength
  is not a specification.
- **Gated on segment length**, so E2's 788 cm cluttered case receives none.
- **Deterministic**, seeded from shot + mark identity — never wall-clock, frame number, or call order.
  A take that differs between runs breaks re-shoots, and this is the requirement most likely to be
  lost in implementation.

### D9 — Added length is REPORTED, never enforced; shot duration becomes a solve argument

Emit added-length-versus-straight-line on every solve.

**The enforcement half is withdrawn deliberately.** An earlier framing made this a budget gate against
`(v_max × duration) − shortest_path`. The lead's push-back retired it: length accrues in proportion to
*turning*, a straight solve has no interior waypoints to push and therefore adds nothing, and E3
confirms the open-path cost at under 1%. There is no budget crisis to police.

**What survives on its own justification:** brief 21 A7 invalidated `MaxHopDistanceCm`'s derivation
(`10 m/s × 5 s`) by widening the envelope to 10–15 s, and the FR3 feasibility gate needs a real
duration. **Duration becomes a required argument on the solve** — ADR 33 D3's "arguments without
defaults, never literals" pattern — so the gate and the report derive from one number per shot rather
than a global constant. This is not justified by naturalness and must not be argued for on those
grounds.

---

## Rejected alternatives

1. **Inflate the pathing radius above the physical radius** (working-note candidate 1). Rejected: it
   changes reachability, closing gaps a person would use, and it cannot distinguish "keep clear of this
   rock" from "this doorway is now impassable". D2 changes the line through the corridor without
   changing the corridor.
2. **Corridor steering with lookahead instead of waypoint following** (candidate 3). Rejected for v1:
   it replaces the output contract V1 already consumes and ADR 32 D4 just ratified. D7 gets most of the
   benefit — lookahead over the real future path — without touching the contract.
3. **"Push each waypoint away from the nearest navmesh edge"** as literally specified in the working
   notes. Rejected: E1 makes the nearest-edge normal degenerate at every waypoint. Superseded by D2's
   searched direction.
4. **A pure upper bound on comfort from the free-space measurement.** An early measurement reported
   190–237 cm of achievable clearance and saturated its own ±200 cm search. That figure ignores whether
   a shifted path stays *connected*, so it is an upper bound on a quantity nobody can spend. E3's
   validated numbers supersede it.

## Why one-way

- **D7 is the only genuine one-way door** — a dependency on an `Experimental` engine interface, with
  D3's margin as the stated fallback.
- **D1's contract** (polyline of `FNavPathPoint`) is already ratified by ADR 32 D4; this ADR keeps it,
  and keeping it is what makes D1 and D8 cheap to revisit.
- D2, D3, D4, D5, D6, D9 are two-way: cvars, report fields, and one post-process stage.

## Open items

1. **`M`'s deviation term is unmeasured.** D3's derivation needs one number — how far root motion
   deviates from the requested trajectory — and it cannot be obtained before the proxy walks a path.
   Until then M is 60 cm on E3's evidence, which is a defensible default and not a measurement.
2. **D7's sampling rate must match the schema's `SecondsPerPredictionSample`**, which is a property of
   the `PSD_*` databases in the 2.73 GB library whose placement is ADR 32 D3 — still the primary open
   decision of that ADR. D7 cannot be finished before D3 lands.
3. **The semicircle repro is still unexercised** (carried from ADR 33 A2 open item 4). It needs one
   mark at an object origin and one on open ground. D2 is the mechanism that should remove it, so this
   is now D2's acceptance test as well as A2's.
4. **E4's terminal-clearance limit has no product answer.** A director placing a mark 20 cm from a rock
   gets a path that starts 20 cm from a rock. Reporting it (D6) is honest but not a fix; whether the UI
   should warn at mark-placement time is a product question, and brief 21 A1 forbids exposing nav
   internals to do it.
5. **Neither probe pair is a production walk-and-talk.** Brief A7 asks for ~1,500–2,500 cm with both
   marks on open navmesh and a real obstacle on the straight line; the record still has an 8,919 cm run
   and a 788 cm run. D2's cost curve between those two regimes is interpolated, not measured.

## Ratification checklist for the lead

1. [ ] **D1** — sparse polyline; curve fitting deferred with a stated reopening test. Accepts that
       smoothing comes from motion matching rather than geometry in v1.
2. [ ] **D2** — comfort margin on interior waypoints, direction searched, smallest displacement, no
       pre-densification.
3. [ ] **D3** — margin expressed beyond the erosion inset, derivation recorded, 60 cm default,
       separate cvar from the snap tolerance.
4. [ ] **D4** — two-test waypoint hygiene, merge before push, failed drops kept.
5. [ ] **D5** — raycast re-validation on every edit with a reported fallback.
6. [ ] **D6** — terminal clearance reported separately from interior clearance.
7. [x] **D7** — custom `IPoseSearchTrajectoryPredictorInterface`. **RULED 2026-08-27: the Experimental
       dependency is ACCEPTED.** Evaluation (V5–V8 above) was run after the ruling and confirms it is
       viable: a reference implementation exists in Mover, Epic exposes a public static helper for
       exactly this composition, and Epic's own prediction is an ideal projection rather than a
       simulation. Two items follow from the evaluation and are **new, unratified**: D7 becomes
       **hybrid** (Mover near-term, path far-term) rather than a replacement, and it requires a
       **speed profile** plus a **Theatre-owned proxy AnimBP**.
8. [ ] **D8** — lateral variance deferred pending a look at the proxy, requirements recorded.
9. [ ] **D9** — added length reported not enforced; shot duration becomes a required solve argument.

> **Ratification record:** _pending._
