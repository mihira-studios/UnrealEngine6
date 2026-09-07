# 40 — Build order for the animation half, post-ABP-investigation

**Status: PLAN, pending ratification. Written 2026-09-04.** Consolidates what is left after docs 37, 38
and 39 plus the lead's 2026-09-04 editor pass. **Supersedes doc 38 §9's plan** wherever they differ;
38 remains authoritative for its C++ findings and its probe definitions P1–P6.

**Read first:** 39 (content/ABP), then 38 (C++), then 37 (scope). `00-INDEX.md` carries the status table.

---

## §0 — The one assumption this whole plan rests on

**A′'s precondition is STILL UNPROBED: does `UTheatrePathFollowingComponent` actually reach the
movement interface?** Every probe placed during the 0a spike sat downstream of the Mover break, so this
was never observed.

- If it holds, Stage C's driver is correct and Stage D validates it.
- If it fails, **Stage C's driver is wasted work and the fallback is option C (fork the liaison)** —
  because **option A is retired by measurement** (AnimBPs do not respond to transform displacement).

**It is still right to write the driver before probing.** Builds are the scarce resource — four went to
0a — and agent-written C++ costs none. Doc 38 bundles P1–P6 with the component into **one** build; that
ordering stands. What changes is that this risk is stated at the top of the plan rather than buried in a
worklist. **Do not let Stage C grow beyond what one build can validate.**

Second standing caveat: **Stage 1 (doc 38 items 1.1/1.2/1.3) has never compiled.** Stage C is being
written on top of three uncompiled edits, so the first build surfaces both sets of errors together.
Expected, not a surprise.

---

## Stage A — Zero-build decisions. Lead only, no editor, nothing blocked behind tooling.

| # | Item | Blocks |
|---|---|---|
| A1 | **✅ RULED 2026-09-07 — engine ramp + Mover's own integrator. Implemented.** ~~DR-1 — speed magnitude~~ `RequestDirectMove`'s magnitude is garbage by construction (`(CurrentTarget−CurrentLocation)/DeltaTime`, unclamped, and the ground clamp lived in the Mover sim A′ deletes). Only the *direction* is usable. **RULING: do not write a profile and do not bring the Mover simulation back — there was never a predicted speed to reclaim.** The Mover integrates speed from a settings asset every step via `UMovementUtils::ComputeVelocity` (`MovementUtils.cpp:35`), which its own header calls *"a collection of stateless static BP-accessible functions"* — `UWalkingMode` just copies `MaxSpeed`/`Acceleration`/`Deceleration`/`GroundFriction` out of a `UCommonLegacyMovementSettings` asset (`WalkingMode.cpp:95-117`) and calls it. So: **(1)** flip `bUseAccelerationForPaths = true` so PathFollowing hands over a unit direction PRE-SCALED by `SpeedPct` against the remaining braking distance (`PathFollowingComponent.cpp:1131-1149`) instead of the unscaled direct-move branch (`:1151-1160`); **(2)** feed that as intent to `ComputeVelocity` for accel/friction. PathFollowing owns the ramp shape, Mover's integrator owns the feel, the driver owns neither, and no new maths needs defending. `GetPathFollowingBrakingDistance` is **overridden to `v²/2a`** — derived per ADR 33 D12, and necessary because the interface default returns `MaxSpeed` *as a distance* (`NavMovementInterface.cpp:37-41`), i.e. 800cm at Mover's default, longer than the whole 541cm probe path. Settings stay as literals until the payload lands, then come from GAS's asset. | plan 2.5, Stage C1 |
| A2 | **DR-3 — AC-4 continuity tolerance.** Unpinned. ADR 33 D12's precedent is that tolerances are DERIVED, never chosen. | AC-4 acceptance |
| A3 | **DR-5 — D5's "measured obstacle dimensions", measured off what.** D3 and D5 contradict each other. Data point: `S_CharacterPropertiesForTraversal` (`Capsule, Mesh, MotionWarping, MovementMode, Gait, Speed`) does **not** carry obstacle dimensions. | mark-schema freeze, v1.5 traversal |
| A4 | ~~SEQUENCING — where does the new driver live?~~ **✅ RULED 2026-09-04: `ATheatreActor` (a plain `AActor`). No new `APawn`.** Consequences are folded into §1 below. | ~~Stage C~~ **resolved** |

| A5 | **✅ RULED 2026-09-07 — EXACT MARKS. Implemented.** ~~acceptance radius is inert~~ The P1 run finished `Success` with the agent's feet ~58cm from the path endpoint against a 5cm request: `HasReachedInternal` takes `Max(RadiusThreshold, GoalRadius + AgentRadius * 1.1)` and the box collider's ~48cm radius swallows it. Marks are the point of director-authored blocking (brief 37 D3), so "on the mark" currently means "within half a metre". Options: `EPathFollowingReachMode::ExactLocation`, shrink the collider, or accept ~50cm and write it down. One probe on `CurrentAcceptanceRadius` closes the unexplained last ~5cm. **Factor in before ruling (measured 2026-09-07): the driver tracks COLLISION geometry while PathFollowing's reach tests run against the NAVMESH-derived path, and the two differ by half a Recast cell height** — the verification run acquired ground 2.52cm below the waypoint at `ch 5.00`, i.e. exactly `ch/2`. Invisible at today's ~58cm slop; at a tightened 5cm tolerance it is a fixed ~2.5cm bias that presents as "marks are consistently a bit low". **CORRECTION to that concern: it does NOT affect mark accuracy.** `HasReachedInternal`'s distance test is `ToGoal.SizeSquared2D()` — **2D only** — and its separate height test allows `GoalHalfHeight + AgentHalfHeight * 1.05` (~75cm for our agent). A 2.5cm Z bias is nowhere near that window, so it never enters the reach decision. And snapping feet to COLLISION rather than to the navmesh is the more correct choice regardless: collision is the visible ground the character must look planted on; the navmesh is an abstraction of it. No action needed. **RULING (lead, 2026-09-07): exact marks, no matter what.** Implemented as an override of `UTheatrePathFollowingComponent::RequestMove` that forces `bReachTestIncludesAgentRadius` and `bReachTestIncludesGoalRadius` false on every request. **Note the lever is NOT `EPathFollowingReachMode::ExactLocation`** — that enum only reaches the standalone `HasReached()` helpers (`:1174`, `:1214`), never the per-tick `HasReachedDestination` (`:1260-1262`); and it is not the constructor either, because `RequestMove` overwrites both flags from the incoming `FAIMoveRequest` (`:435-436`). **Couples into A1:** see A1's row — exact marks make deceleration mandatory. | mark accuracy, AC-4 |

| A6 | **NEW 2026-09-07 — is Mover's deceleration right for CINEMATICS?** `DecelerationCmS2 = 4000` is Mover's game-feel default (~4g). At a 200cm/s cruise that is a **5cm / ~25ms braking distance** — full walk to dead stop inside two frames, which will read as a snap on camera. A visible ~75cm decel needs ~267 cm/s², **15x softer**. The tension is real: softening diverges from the numbers GAS's gait choosers were authored against, and that content has not landed. **Now console-iterable without a build** via `Theatre.Nav.DriverDecelCmS2` — dial it and watch `brakeDist` in the trace. Deferred until the payload lands and the stop transitions can actually be watched. | look, not correctness |

**Exit evidence:** three remaining rulings (**A2/A3/A6**) recorded in brief 37's amendment block. A1, A4 and A5 are ruled and implemented.

**Consequence of A1 that will show up in the next run:** `ShouldStopMovementOnPathFinished` returns
FALSE while `bUseAccelerationForPaths` is true (`PathFollowingComponent.cpp:623-626`), so the engine no
longer calls `StopMovementImmediately` on completion. The driver hard-stops on stale requests instead
of decaying under deceleration — deliberately, because coasting costs a further `v²/2a` of travel PAST
the mark, which is the whole tolerance A5 just bought.

#### A5 → A1: exact marks make deceleration MANDATORY, and there is a ready-made lever

With the agent-radius term gone, the reach test is the requested radius (5cm) and nothing else. At the
Phase-1 stub speed of 200 cm/s that is 3.3cm per frame at 60fps, so the agent can still land inside the
ball. **At a realistic walk speed it cannot:** Mover's own default `MaxSpeed` is 800 cm/s
(`CommonLegacyMovementSettings.h:63`) = 13.3cm per frame, which steps straight over a 5cm ball every
frame. Termination then falls through to `HasReachedCurrentTarget`'s `SegmentDot < 0` overshoot test
(`PathFollowingComponent.cpp:1295-1300`), which stops the actor **past** the mark. Exact marks and a
constant speed are mutually exclusive.

**The engine already computes the deceleration ramp — we are on the branch that throws it away.**
Setting `NavMovementProperties.bUseAccelerationForPaths = true` moves `FollowPathSegment` onto the
`RequestPathMove` branch (`:1131-1149`), which hands over a **unit** direction already scaled by
`SpeedPct` as it approaches the path end, derived from `CachedBrakingDistance`. The
`RequestDirectMove` branch we are on now applies **no** such scaling (`:1151-1160`).
`UTheatreNavDriverComponent::RequestPathMove` already keeps that magnitude as a throttle, so the ramp
would be consumed the moment the flag flips.

Caveat to size first: `INavMovementInterface::GetPathFollowingBrakingDistance` returns **`MaxSpeed`
as a distance** unless `bUseFixedBrakingDistanceForPaths` is set (`NavMovementInterface.cpp:37-41`).
At 800 that is an 800cm braking distance — longer than the entire 541cm probe path. Use
`SetFixedBrakingDistance` rather than accepting that default.

---

---

## §1 — HOST DECISION: `ATheatreActor`. Ruled 2026-09-04. Read this before Stage C.

**The proxy is `ATheatreActor`, a plain `AActor`.** The new `APawn` is dropped.

**Why this is now the cheap option.** The only real cost of a plain actor was that the animation
Blueprint calls `TryGetPawnOwner()`, which returns null on a non-pawn and drops the character into idle —
a symptom shared with several unrelated failures, so it is expensive to diagnose. That call site was
counted: **it appears exactly once** (no `_ReturnValue_1`/`_2` variants in the ABP's compiler locals), and
`GetOwningActor` is **already called elsewhere in the same asset**. So it is a one-node swap —
`TryGetPawnOwner` → `GetOwningActor`, cast to `BPI_SandboxCharacter_Pawn` — in the same asset, on the same
trip as the enable-gate edit.

**What this decision buys:**
- The driver is a **component**; it only ever needs `GetOwner()`, so it is host-agnostic by construction
  and will drive pawns and actors alike.
- The engine path-follower's pawn cast was **already** overridden to be actor-scoped, deliberately and
  with a comment saying so. Nothing to do.
- The pawn route's silent regression is avoided outright: `APawn` defaults
  `bUpdateNavAgentWithOwnersCollision` true, which **overwrites agent radius and height from the collision
  cylinder**. Not our problem any more.
- Theatre contains no pawn cast, no `AController` and no `AAIController`, so nothing else wanted a pawn.

**Both consequences are now RESOLVED (2026-09-04), not pending:**

1. **Brief 37 D7 is REVERSED, and the reversal is written into the brief.** Its decision row now reads
   `ATheatreActor`, with the measurement that killed the pawn argument and the two things an `APawn`
   would have cost. Kill-shot question 1 in that brief is also marked answered: `TryGetPawnOwner` is
   called once and casts to a Blueprint *interface*, not a concrete character class, so **no ABP fork**.
2. **`ATheatreActor` IS UN-RETIRED.** ADR 32's deprecation approval is reversed in place, with a banner.
   **The six-call-site refactor is CANCELLED, not deferred** — `UpdateShotActors`, `AddActor`,
   `GetActorForPrim`, `UTheatreShots::AddTheatreActor`, `ShotActors` and the `TheatreWaypointTake.cpp`
   `Simulator` spawn all stay as they are. The per-shot-prim spawn hook is no longer something to
   "retain through a refactor"; it just keeps working on the class that already owns it. ADR 32's
   verification record behind the old approval (spawn path, call sites, transient `ShotActors`) is
   **retained and still accurate** — only the disposition changed.

**What is removed from `ATheatreActor` is the Mover coupling, not the actor.**

**Also settled by this:** Stage C5 (strip the old Mover from `ATheatreActor`) is **no longer skippable** —
it was conditional on A4 going the other way. And C4's `GetNavAgentLocation()` fix is mandatory.

---

## §2 — PROTOTYPE BUILD ORDER. Two builds, not one.

**Deviation from Stage D, deliberately.** Stage D bundles everything into one build. For the prototype,
Phase 1 is a small build whose answer determines whether Phase 2 exists in this shape at all — so it is
worth paying for separately. Four builds already went into discovering the current approach.

### Phase 1 — prove the character moves (small build)

1. **Movement driver, stub version** — a Theatre component implementing the nav-movement interface, on
   `ATheatreActor`. Logs every call the path follower makes to it. Naive motion, no tuning, no publishing.
2. **Fix feet location** — compute it from the collider instead of the old Mover chain, so "blocked" means
   blocked rather than "the ground is invisible."
3. **Strip the old Mover** — subobjects, agent props, both delegates, the input-producer path and its
   interface on the class declaration, the simulation-tick probes, and the dead foley velocity calls.
4. **Build and probe. The first question is: does the path follower actually reach the driver?**
   **If no, stop.** Do not tune, do not proceed to Phase 2 — the approach itself changes, and the fallback
   is forking the liaison, because the transform-only route is retired by measurement.

#### ⚠ AMENDMENT, 2026-09-07 — Phase 1 as BUILT deviates from steps 1–3 above. Two changes.

Stage C Phase 1 is written and on disk. It does **not** match this plan in two places, both deliberate:

**1. Step 3's Mover strip is DEFERRED to Phase 2, except for `UNavMoverComponent`, which is now a
step-4 PRECONDITION rather than tidying.**

`UNavMoverComponent : public UActorComponent, public INavMovementInterface`
(`NavMoverComponent.h:27`), and the already-landed `UTheatrePathFollowingComponent::UpdateMovementComponent`
resolves the driver via `Actor->FindComponentByInterface<INavMovementInterface>()` — **first match in
component order wins**, and `NavMover` was constructed before anything we add. Leaving it in place
binds PathFollowing to the dead Mover path; the new driver hears nothing; the run reports "the path
follower never reached the driver." **That is §0's stop-condition, produced by component ordering
rather than by the mechanism — a false refutation on the single build that exists to test the
assumption.** So `NavMover` is deleted, and the driver carries a runtime guard that logs loudly if
anything else ever wins that lookup.

The *rest* of the strip is held back. Step 3 demolishes the Mover, step 4 then asks whether the
approach works at all, and §0's stated fallback if it does not is **option C — fork the liaison**,
which needs a Mover to fork. Verified safe to keep: `UMoverComponent : public UActorComponent, public
IMovementInterface` (`MoverComponent.h:93`) — **not** `INavMovementInterface` — so it cannot contest
the binding, and its simulation demonstrably never steps here (doc 36). Cost of keeping it is one
build's worth of dead subobject; cost of deleting it early is reverting a deliberate demolition under
the worst possible circumstances. **Stage C5 runs in Phase 2, once P1 is green.**

**2. Two sites outside the plan's item list needed the same switch, and both would have failed
silently.**

- `TheatreNavDrive.cpp` wrote the CVar-supplied agent radius/height into `NavMover->NavAgentProps`.
  With `NavMover` gone that block is a no-op and the agent silently keeps the hard-coded 50/50/20
  (ADR 32 D6's wrong numbers) — driving an agent the corridor was not eroded for. Now writes to the
  driver, and **refuses the run** if the driver is absent.
- `TheatreWaypointTake.cpp:193` initialised the nav component via `Cast<UNavMoverComponent>(...)`.
  That cast now returns null: no branch, no log, driver left uninitialised **on the shipped rehearsal
  path** while the spike harness kept working. Re-resolved through the interface.

`TheatreNavDrive`'s verdict partition table was rewritten for the new three-link chain — the old one
partitioned Mover links that are no longer in the path, which would have aimed the next diagnosis at
components that cannot be the cause.

**Still blocked on A1, and correctly so:** the driver's speed is a flat CVar with a single `TODO(A1)`
seam. **A1 does not block this build** — §2 step 1 specifies a stub — so it is not on the critical
path to the P1 answer.

---

#### ✅ RESULT, 2026-09-07 — PHASE 1 IS **CLOSED**. P1 IS **DRIVEN**. §0's assumption HOLDS.

**Verification run after the two fixes below: `ground query: 142 hit / 0 missed`, no `VERTICAL DRIFT` warning, first ground correction −2.5cm, feet spawned at `21651.81` against a waypoint of `21651.815`.** The ground query resolved on every tick of the run, the phantom climb is gone, and the spawn lands on the mark rather than half an agent-height under it. **Phase 1 needs no further builds.** Everything blocking Phase 2 is now a lead ruling: **A1** (speed profile) and **A5** (acceptance radius).

`Theatre.NavProbe` + `Theatre.NavDrive`, one build. Evidence:

```
[NavDriver] SetPathFollowingAgent(valid) — PathFollowing has BOUND to this driver.
[NavDriver] *** P1 ANSWERED *** First RequestDirectMove: raw=V(17999.86,-26999.78,4235.09) (|v|=32724.9, discarded)
RequestDirectMove : 143 calls        RequestPathMove : 0 calls
travelled 487.2cm    OnRequestFinished: Success
```

**Consequences, all now settled rather than pending:**

- **Option C is retired.** It was the only reason the Mover subobject survived Phase 1, so
  **Stage C5 has RUN** (2026-09-07) — subobjects, delegates, handlers, `ProduceInput`,
  `IMoverInputProducerInterface`, the `DriveChainTrace` CVar and both per-link probes, and the foley
  call sites, all gone from `ATheatreActor`. The `UMoverComponent` init blocks in `TheatreNavDrive`
  and `TheatreWaypointTake` went with them. Net effect on the log: ~140 `LogMover` warnings per run
  removed.
- **DR-1's premise is confirmed by measurement, not inference.** Raw `|v|` peaked at **32,724 cm/s**
  on a 541cm path. A naive consumption teleports; the discard is load-bearing.
- **The direct-move branch is the one in play** — 143 / 0.

**Two defects the "DRIVEN" verdict did not surface on its own. Both are now fixed or escalated.**

**(a) FIXED — the agent climbed 63cm nobody asked for.** Every logged direction carried a constant
`Z=+0.13` on a path whose endpoints differ by 1.4cm. Two causes, compounding:

1. `TheatreNavDrive` spawned the actor at the path waypoint. Waypoints are at **feet** height and
   `ATheatreActor`'s root is its collider, so the collider's *centre* landed at feet height and the
   feet were buried `AgentHeight/2` below the navmesh. Fixed: agent CVars are read and validated
   **before** the spawn, and the spawn is lifted by `AgentHeightCm * 0.5`.
2. `RequestDirectMove`'s vector is computed **feet-relative** and was being applied to the component
   **origin**, so its Z term could never resolve — it just accumulated. Fixed: **motion is now split.
   XY from the path, Z from an actual downward ground query**, and the incoming Z is discarded along
   with the magnitude.

The ground query is not a patch over the spawn bug — `GroundLocation` and `GroundNormal` are two of
C3's fifteen publish fields, so the driver had to resolve ground regardless. It is a complex-collision
line trace with an explicit **fail-safe: on a miss the driver holds Z and logs it loudly**, so a world
without queryable collision degrades to the old behaviour instead of into a new bug, and the log says
which world you are in. First-frame "settle" pass probes a taller window so a badly placed actor is
rescued in one frame rather than drifting toward the surface all run. `TheatreNavDrive`'s END block now
prints ground hit/miss and warns on **unaccounted vertical drift** — the metric that would have caught
this on the first run instead of by hand.

**(b) ESCALATED — OPEN LEAD DECISION: the acceptance radius does nothing.** The run reported
`Success` with the agent's feet **~58cm (2D)** from the path endpoint against a **5cm** requested
acceptance radius. `UPathFollowingComponent::HasReachedInternal` uses
`Max(RadiusThreshold, GoalRadius + AgentRadius * MinAgentRadiusPct)` with `MinAgentRadiusPct = 1.1`
(`PathFollowingComponent.cpp:136, 1446`); the box collider yields an agent radius near 48cm, so the
requested 5cm is a `Max` loser. That accounts for the order of magnitude but **not** the last ~5cm —
~~one targeted probe settles the remainder~~ **✅ EXPLAINED 2026-09-07 — and my arithmetic was wrong, not the engine's.** The live `HasReachedInternal` is **additive**, not a `Max`: `RadiusThreshold + GoalRadius + AgentRadius*Multiplier` (`PathFollowingComponent.cpp:1329`). So pre-A5 the radius was `5 + 0 + 48.08*1.1` = **57.9cm** against a measured **57.7cm** — exact, nothing unexplained. The `Max(...)` form I quoted lives in `DebugReachTest` (`:1446`), which is not on the live path. Post-A5 the same formula gives `5 + 0 + 0` = **5cm**.

This is a product decision, not tuning. Brief 37 D3 makes traversal **director intent**, and marks are
the point — "reached the mark" currently means "within about half a metre of it". Three options:
`EPathFollowingReachMode::ExactLocation` (zeroes the agent-radius term), shrink the collider, or accept
~50cm and write it into the ADR. **Deliberately not worked around in code**; the two call sites that
feed it (`ATheatreActor::GetMoveGoalReachTest`, `UTheatreNavDriverComponent::GetSimpleCollisionCylinder`)
carry pointers to this block.

**Left standing on purpose:** `UTheatreMoverComponent` and `UTheatreMoverLiaisonComponent` still exist
on disk and are now **instantiated by nothing**. C5's item list scopes to `ATheatreActor` sites, and
deleting the classes would also orphan the editor-tick-gate note in
`TheatreMoverLiaisonComponent.cpp` that `TheatrePathFollowingComponent.cpp` points at. Rehome that
comment first, then delete the four files and drop the `Mover` module dependency.

**One observation, recorded and NOT acted on.** The pre-C5 run showed the liaison ticking
(`tickEnabled=1 tickInEditor=1 begunPlay=1`) and the Mover emitting a per-frame
"simulation start location disagrees" warning — yet neither `[OnProduceInput]` nor `[PreSimTick]`
printed once, with the trace CVar defaulting on. Something in the Mover ran per-frame while the
simulation proper did not. That is either Stage 1's `bTickInEditor` partially reviving it or a sync
path outside the sim. **Not investigated — it is moot now that C5 has deleted it, and A-prime is
already proven simpler.** Doc 36's "the simulation does not step" should be read as *pre-Stage-1*.

---

#### RUN 2, 2026-09-07 — A1's ramp half unverified, A5 unmeasurable. **Both failures were in my instruments.**

`RequestPathMove: 160 / RequestDirectMove: 0`, speed ramped `66.7 → 200`, `brakeDist 5.0cm`,
`ground 160 hit / 0 missed`, no vertical drift. **The branch flip, the integrator and the derived
braking distance all work.** Two apparent failures, neither real:

- **"Throttle stuck at 1.00."** An artefact of the 1Hz rate limit. PathFollowing only scales the
  throttle inside the braking distance (`:1136-1146`), and that window is `v²/2a` = **5cm** — about
  1.5 frames, ~25ms of a 2.4s run. The trace could not sample it. **My diagnostic was mis-sized, not
  the ramp.** Fixed: any frame with throttle < 1.0 now logs unconditionally, outside the rate limit.
- **"Remaining to goal: 65.5cm."** The harness measured **centre-to-goal in 3D**
  (`GDrive.Trace.Add(Actor->GetActorLocation())`), and the collider centre sits `AgentHeight/2` = 72cm
  above the feet, so that figure is almost entirely the half-height. The engine's own test is
  **feet, 2D, additive** (`:1325-1329`). Working the geometry back from the logged ground heights puts
  the feet within a few cm of the mark — **A5 very likely landed and the metric could not see it.**
  Fixed: the END block now reports `MARK (feet, 2D)` against the acceptance radius and derives an
  `ON MARK` / `MISSED` verdict from it, with a three-way diagnosis on a miss.

**Pattern, third time: an aggregate metric hid the truth.** `travelled`/`remaining` are 3D and hid the
63cm climb; `remaining` is centre-relative and hid mark accuracy. **Measure what the mechanism
measures** — the reach test's own quantity, not a convenient proxy for it.

Also added: `Theatre.Nav.DriverAccelCmS2` / `DriverDecelCmS2`, so A6's deceleration question is
console-iterable rather than one build per guess.

---

### Phase 2 — make it animate (second build)

5. **Speed profile** — accelerate / cruise / decelerate along the path. The path follower yields a usable
   direction only, so this supplies the actual speed. **Needs ruling A1.**
6. **Trajectory predictor** — an object that fills in where the character will be over roughly the next
   1.6 seconds, read straight off the path.
7. **State publisher** — implement the character Blueprint interface, 15 fields, thread-safe.
8. **Two edits to the animation Blueprint, one trip, made in the sample project BEFORE the content is
   copied** so the changes travel with the copy: (a) the enable gate, so it accepts our driver;
   (b) `TryGetPawnOwner` → `GetOwningActor`. While in there, confirm nothing immediately downstream of
   that node is pawn-typed.
9. **Land the config file and the 2.7 GB mannequin content.**
10. **Build, and drive a character between two marks.**

**Blocked on the lead:** step 5 needs A1. Steps 1–4 and 6–10 are writable now.

## Stage B — ONE editor sitting, ~20 min. Lead. Two items are 30-second checks.

| # | Item |
|---|---|
| B1 | **★ The `HasMover` setter edit.** Find where the bool is set (likely `BlueprintInitializeAnimation` or `OnBecomeRelevant`, via `GetComponentByClass` + `IsValid`). **Modify it; do NOT remove the gate** — it fronts both `BlueprintUpdateAnimation` and `BlueprintThreadSafeUpdateAnimation`, so unguarded a null lookup becomes a null deref **off the game thread**. Shapes ranked: (1) `Does Implement Interface (BPI_SandboxCharacter_Pawn)` — recommended, guaranteed, zero Theatre reference, still runs in vanilla GAS, and semantically honest since the ABP's next act is to call that interface; (2) `Get Component by Interface (NavMovementInterface)` → `IsValid` — try first, since `UNavMoverComponent : public UActorComponent, public INavMovementInterface` (`NavMoverComponent.h:27`) means GAS's own pawn satisfies it too, **but** the interface is `UINTERFACE(MinimalAPI, NotBlueprintable)` (`GameFramework/NavMovementInterface.h:19`) and may not appear in the BP picker; (3) referencing Theatre's driver class — **avoid**, couples GAS content to the `Theatre` module and breaks the asset against stock GAS. |
| B2 | **★ Make this edit IN GAS, BEFORE the payload is cut.** The payload is a copy of GAS content. Editing GAS first means the fork ships *with* the payload instead of being re-applied on top of it. Same for the `InitializeMoverPredictor` edit once Stage C2 exists. |
| B3 | **The four sampling numbers — informational only.** Read the four pins on `Pose Search Generate Trajectory (using Predictor)`. Not a precondition: they arrive as **arguments** to `Predict(…, NumPredictionSamples, SecondsPerPredictionSample, NumHistorySamples)` (`PoseSearchTrajectoryPredictor.h:27`). Wanted purely to size the nav lookahead against the prediction horizon (`count × interval`, ≈1.6 s at defaults). |
| B4 | **Plan 0.3, plumbing half only.** Create `Config/DefaultTheatre.ini` — **the directory does not exist** and there is no such file anywhere in the tree — section `[/Script/Theatre.TheatreStageSettings]`, key `SimulationAnimBlueprintClass`. Verify a non-`None` value in Project Settings → Theatre → Theatre Stage Settings → Simulation. **Claim nothing about animation from this**: `MakeCharacter` feeds the *USD character's* mesh (`TheatreWaypointTake.cpp:165`) and the GAS ABP wants the UEFN mannequin skeleton, which has not landed. This tests the ini and the null-`TSubclassOf` probe, nothing more. |

**Exit evidence:** the ABP diff; a screenshot of the setter's new gate; the four numbers; a Project Settings screenshot.

---

## Stage C — Theatre C++. Agent-writable, zero builds. **A4 is ruled (§1); C1 still needs A1 for magnitude.**

| # | Item |
|---|---|
| C1 | **The driver.** Theatre-owned component implementing `INavMovementInterface`. **Ground-up — NOT a `UMoverComponent` subclass.** Must **publish movement state** (velocity / acceleration / ground / trajectory), not merely move the actor — brief 37 D2, forced by the measurement that retired option A. Magnitude comes from A1's ruling; only `RequestDirectMove`'s *direction* is usable. |
| C2 | **✅ WRITTEN 2026-09-07 (uncompiled).** `UTheatreTrajectoryPredictor`, `Public/Private Animation/`. **The predictor.** `UObject` + `IPoseSearchTrajectoryPredictorInterface`. Copy the engine's shape (`MoverPoseSearchTrajectoryPredictor.h:19`). All five interface methods are mandatory and **C++ only** — a Blueprint cannot implement it. **`.Build.cs` needs `Engine`, not `PoseSearch`** (doc 38 C3: the types were renamed and moved in 5.7 to `FTransformTrajectory` / `FTransformTrajectorySample`, `Animation/TrajectoryTypes.h:18,46`). The consuming pin is `TScriptInterface<>`, so it binds with no type friction. **AS BUILT, three deviations:** (i) **`.Build.cs` needs BOTH `Engine` AND `PoseSearch`** — this row said "Engine, not PoseSearch", which is right about `FTransformTrajectory` but wrong about the interface, which lives in the PoseSearch plugin's runtime module (`PoseSearch/PoseSearchTrajectoryPredictor.h`). Already in `TheatreEditor.Target.cs`'s `EnablePlugins`, and now also in `Theatre.uplugin`. (ii) **It predicts off the PATH, not a sim rollout** — per §2 step 6. The engine's `UMoverTrajectoryPredictor` calls `GetPredictedTrajectory` to roll the simulation forward; we have no simulation and do not need one, because the nav solve already handed us the future. Strictly better here: constant-velocity extrapolation predicts walking through the wall at every corner, and trajectory CURVATURE is exactly what motion matching selects turn animations on. It sub-steps at 60Hz through the SAME `UMovementUtils::ComputeVelocity` and the same accel/decel the driver uses, and mirrors PathFollowing's deceleration rule *including* its straight-line-to-path-end approximation — matching reality beats being independently correct. (iii) **ORIENTATION HAD TO BE ADDED TO THE DRIVER**, and it was not in this plan: nothing turned the actor (the driver only ever called `AddWorldOffset`), so facing was a constant while velocity rotated. Motion matching reads facing against velocity, so a north-moving east-facing character reads as STRAFING and would select a side-step cycle for an entire walk — C2 cannot be correct without it. Yaw only, rate-limited through Mover's own `ComputeAngularVelocity` at Mover's own 500 deg/s. **Pitch/roll are pinned to zero deliberately**: `GetFeetLocation` derives feet from `Bounds.BoxExtent.Z`, and a box rotated in pitch grows its axis-aligned Z extent — the feet would move without the actor moving, feeding a phantom correction into the ground query and a phantom offset into every reach test. |
| C3 | **The publish surface — implement `BPI_SandboxCharacter_Pawn`, fill 15 fields.** Sources are tabled in the memory checkpoint. Wired 13 + `CurrentMaxAcceleration` + `CurrentMaxDeceleration` (free — A1.2's profile *is* an accel and a decel, and 0 is degenerate into `AccelerationRemappingCurve` / `BendVelocityTowardsAcceleration`). `SteeringTime`, `InputState`, `JustLanded`, `LandVelocity` stay 0. **DR-2 is answered: a thread-safe snapshot is MANDATORY** — `BlueprintThreadSafe`, `WorkerThread_Unbatched`, `/Script/PropertyAccessNode`. |
| C4 | **`ATheatreActor::GetNavAgentLocation()` — delete the Mover dependency, don't move it.** Both its paths (`NavMover->GetFeetLocation()` and the `Mover->GetUpdatedComponent()` fallback) die with the Mover removal, after which it returns `FNavigationSystem::InvalidLocation` unconditionally — **doc 38 probe P4's hazard exactly**: a constant `InvalidLocation` makes every block sample identical, `IsBlocked()` goes true, and it is *observationally identical to correct block detection*. Compute feet from `GetCollider()` directly. `GetNavAgentPropertiesRef()` (`:78-82`) already resolves via `FindComponentByInterface<INavMovementInterface>()` and needs **no change**. |
| C5 | **Deprecate the old Mover path** (lead ruling 2026-09-04). Delete the `Mover` + `NavMover` subobjects and agent props (`:47-54`), the two delegate bindings (`:64-65`), `ProduceInput_Implementation` / `OnProduceInput` / `FMoverInputCmdContext` (`:109-136`), the `OnPreSimulationTick` / `OnMovementModeChanged` handlers and probes (`:274-301`), and `IMoverInputProducerInterface` from the class declaration (`TheatreActor.h:51`). **Also delete the foley velocity call sites (`:255`, `:267`) — do NOT port them**; the architect confirmed 2026-09-04 that nothing uses the foley path. Net negative line count. **No longer skippable — A4 ruled `ATheatreActor`, so the strip is mandatory (§1).** |
| C6 | The navlink guard test is already landed (item 1.3). **The `HasMover` guard test is CANCELLED** — it only protected the vestigial Mover subobject that C5 deletes. |

**Exit evidence:** code on disk, every engine API cited with `file:line`. No build.

---

## Stage D — Payload, then ONE build. Lead.

| # | Item |
|---|---|
| D1 | **Plan 0.4 — payload audit** via the reference viewer, extended to the traversal chain. Then land `External/TheatreProxyAnim` (2.7 GB, submodule, mirroring `TheatreBranding`; **never into the engine fork's git history** — ADR 32 A1.1(ii)). |
| D2 | **ONE build:** Stage 1 (1.1/1.2/1.3, still uncompiled) + all of Stage C + probes **P1–P6** from doc 38. |
| D3 | **★ P1 first: does PathFollowing reach the driver?** §0's assumption. Probe `RequestPathMove` / `RequestDirectMove`. **If this fails, stop — do not tune. Fall to option C (fork the liaison); option A is retired.** |
| D4 | **P4:** confirm `GetNavAgentLocation()` returns a valid location, so "block detected" is not "feet were garbage for 4.4 s." |
| D5 | **Assert the predictor's output reached the query**, not merely that `Predict()` ran. `bGenerateTrajectory` is confirmed FALSE so the known-adverse default is gone, but the assertion is still the right shape. |

**Exit evidence:** the `D4 VERDICT` partition table from `TheatreNavDrive`, plus travelled distance > 0.

Working probe pair (open ground, ~541 cm, no snap accommodation needed):
`Theatre.NavProbe -57650 129200 21655.5 -57350 128750 21650.4`, agent CVars first — radius 34 / height 144 / climb 35 / slope 44.

---

## Stage E — Documentation debt. Agent-writable, no build.

- Amend **brief 37**: D2's field list (4 → **15**, each with its source), D7 confirmed-via-interface, DR-2/DR-4 closures, AC 2's real contract.
- Amend **ADR 24** and **ADR 32 D4** with the A′ ruling — *after* D3 confirms the precondition, per the standing note that amending before confirmation would record the wrong thing.
- Amend **ADR 35 D7**: the stale `FPoseSearchQueryTrajectory` type names (doc 38 C3).
- Apply doc 38's **C1–C4**.
- **Reconcile doc 39's "20 fields" against its own 19-name enumeration.**

---

## What is CLOSED — do not reopen

| Question | Result |
|---|---|
| `bGenerateTrajectory` | **FALSE.** Predictor output is consumed. Route confirmed. |
| DR-4 (actor root vs visual component) | **VOID.** `GVarPoseSearchTrajectoryFacingFromMesh` is read only inside `UpdateData` (`PoseSearchTrajectoryLibrary.cpp:113`), which is `Cast<ACharacter>`-gated ⇒ CMC route only. Theatre owns facing. |
| The four sampling numbers | **Not a precondition.** Arguments to `Predict()`. |
| Does anything SELECT on accel / decel / steering? | **NO.** Zero chooser column bindings across all five Mover-route chooser tables, with a passing positive control. Quality paths only. |
| `HasMover` — satisfiable? | **NO LONGER — this row went stale on 2026-09-07.** It read "yes today" because the base `UMoverComponent` lookup found `UTheatreMoverComponent`. **C5 deleted that subobject.** `GetComponentByClass(UMoverComponent)` now returns null, `HasMover` is FALSE, and per the INDEX's own hazard note the ABP goes **silently inert**. **B1 is therefore a HARD BLOCKER on anything animating, not an ordering nicety.** It was always going to become one — the lead ruling anticipated exactly this — but the plan never marked the moment it flipped. |
| Does the ABP cast to `UCharacterMoverComponent`? | **No.** Absent from the ABP's import table; present in the pawn's (positive control). |
| Can the name-table method read `bGenerateTrajectory`? | **No.** Tried and failed — present in both ABPs because it is the property-path enumeration. Do not retry. |
| Can it read chooser **column bindings**? | **Yes** — `PropertyBindingChain` is plaintext FNames. **Cell values, no.** |
| Editor-world AnimBP evaluation | **Works** with `bUpdateAnimationInEditor`. Transform displacement alone does **not** drive locomotion — hence C1 must publish state. |
| The `InPredictor` cast | Compiler-generated from a `TScriptInterface<>` param. There is no node to find. |
