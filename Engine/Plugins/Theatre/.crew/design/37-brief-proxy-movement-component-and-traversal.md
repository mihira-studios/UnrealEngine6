# 37 — Brief: proxy movement component + director-authored traversal

**Status: DRAFT, pending lead ratification.** Written 2026-09-03 from an ideation session held after the
Part 0a spike result. Scopes the component that replaces Mover as the proxy's driver, and the traversal
feature that was raised during that scoping.

This is a brief — problem, scope, decisions. The execution plan is `36-blocking-build-worklist.md`;
the decision record is ADRs 21–35 and ADR 32 Amendment A1. **Where this and an ADR disagree, the ADR
wins** until this brief is ratified and the affected ADRs are amended.

---

## Problem

The animation half of procedural blocking has **zero code**, and the two mechanisms it was designed on
have now both been refuted by measurement within 24 hours of each other.

| Date | Measurement | What it refuted |
|---|---|---|
| 2026-09-03 | Mover's simulation never steps in Theatre's non-PIE editor world. `OnPreSimulationTick` never fires; 0.00 cm travelled over 268 samples; four builds, four hypotheses eliminated. | **ADR 24** and **ADR 32 D4**'s shared premise that Mover runs here. `UTheatrePathFollowingComponent` worked fine — D4's mechanism is untested, not refuted. |
| 2026-09-03 | GAS AnimBPs **do** evaluate in a non-PIE editor world with `bUpdateAnimationInEditor` set (vanilla 5.8.2, `SandboxCharacter_CMC_ABP` and `SandboxCharacter_Mover_ABP`). | The fear that editor-world animation was PIE-coupled. **This is the green that unblocks the animation half.** |
| 2026-09-03 | Sustained smooth transform displacement of those same actors **never engages a walk cycle** — the pose responds slightly, then settles to idle and stays there while still moving. | **Option A** (kinematic transform interpolation, the retained fallback in worklist 36). Velocity is *published by the movement simulation*, never derived from observed transform deltas, so a transform-only driver yields a character sliding in idle. |

The third row is the one that shapes this brief. Something must **own and publish movement state**, not
merely move the actor. That is the component this brief scopes.

Two further facts frame it:

- **`ATheatreActor`'s Mover integration is a stale fork.** `UTheatreMoverComponent::InitializeComponent`
  is a hand-copy of the engine function with `!IsPreviewWorld()` swapped in, and every FSM line in it is
  commented out because `ModeFSM` **no longer exists on `UMoverComponent` in 5.8** — it moved to
  `UKinematicActorSimulation` (`KinematicActorSimulation.h:115`), and `CreateDefaultInputAndState` no
  longer exists anywhere in the Mover module. So movement modes are registered with nothing. This is a
  **fifth candidate for the 0a result that was never on the hypothesis list**; it predicts the
  mode-change symptoms but not the tick symptoms, so it is a partial explanation at best and is listed
  under open questions, not treated as a diagnosis.
- **Maintaining a Mover subclass has already cost silent breakage once.** That is the standing argument
  for owning the component rather than subclassing.

## Goals

1. A **Theatre-owned kinematic movement component** that:
   - ticks in Theatre's non-PIE editor world;
   - consumes the ADR 32 A1.2 **derived speed profile** (trapezoidal, peak not mean) as its input;
   - conforms the proxy to the ground;
   - writes the actor transform; **and, distinctly,**
   - **publishes movement state** — velocity, acceleration, ground/floor state, and trajectory — in the
     shape GAS's AnimBP reads. *This is the requirement the third measurement added, and it is the
     component's reason to exist.*
2. Implements **`INavMovementInterface`** so `UTheatrePathFollowingComponent` — the one link in the chain
   proven to work in an editor world — drives it. This is ADR 32 D4's ratified mechanism, preserved.
3. A **transform hand-off seam, present in v1**: an external driver (a root-motion traversal montage)
   owns the transform for a bounded interval and returns it with position and velocity continuity.
4. **Director-authored traversal** at GAS fidelity, delivered in v1.5 on the seam built in v1.

## Non-goals (explicitly out of scope)

- **Networking of any kind** — no rollback, no prediction, no rewind buffers, no `NetworkPrediction`.
  This is the simplification that makes the component tractable.
- **Movement-mode FSM.** v1 is `Normal` stance only; crouch is deferred to v2 per A1.2. Idle/walk/run are
  motion-matching pose selection driven by speed, not movement modes.
- **Wall sliding / collision response.** Recast already eroded the corridor by agent radius. If the proxy
  clips a wall, the *path* is wrong and that must be visible, not papered over by movement.
- **Automatic traversal discovery.** No obstacle tagging, no ledge authoring in USD, no off-mesh nav
  links, and **never `CustomNavLinkId`** (ADR 32 D4 requirement 4 — it is the sole reachability condition
  for unguarded `NavSys` derefs at `PathFollowingComponent.cpp:930-943` / `:959-964`, and Theatre has no
  navigation system by design).
- **Curve fitting** (ADR 35 D1) and **lateral variance** (ADR 35 D8) — deliberate non-work in v1.
- **PIE.** Rejected outright, not deferred (ADR 24).
- **Foot-slide elimination.** This is a blocking deliverable; final animation is a downstream animator
  task. Accepted explicitly so it is not discovered in a review.

## Users & key scenarios

**Primary user: the director**, in Theatre.exe, in a blocking session.

1. **Walk a path.** Director places marks (position + time). System solves a walkable path, derives a
   speed profile from path length ÷ time, and the proxy rehearses it with motion-matched locomotion in
   the live editor world. Approve → retarget and bake onto the production character in USD.
2. **Traverse an obstacle.** Director places a **traverse mark** on an obstacle. The path is solved as two
   segments with an authored bridge between them; the proxy plays a warped root-motion traversal.
   Variant (vault / mantle / hurdle / climb) is chosen by the GAS Chooser from measured obstacle
   dimensions, with an explicit director override.
3. **Infeasible route.** Marks with no walkable route between them produce a **reported verdict**, never
   an invented traversal and never a silently clamped timing.

## Constraints

- **Runtime.** `Theatre.exe` is an Editor target that skips `EditorInit()`. Non-PIE editor world, no
  `UNavigationSystemV1`, no `ANavMeshBoundsVolume` ever, USD stage as the scene source.
- **The lead owns all builds and visual QA. Agents never compile, not even to check.**
- **GAS ships zero C++.** `C:/Unreal Projects/GameAnimationSample` has no `Source/` directory. Locomotion
  and traversal are entirely content — Blueprints, AnimBPs, Chooser tables, montages. These are binary
  uassets: **agents cannot read, diff, or review them, so all ABP and Chooser work is lead-only editor
  work.** Plan it that way or it stalls.
- **Payload.** `External/TheatreProxyAnim` submodule carrying the 0b-audited subset, copied in at setup,
  gitignored at the copy target, never in engine git history (A1.1(ii)). Measured full size 2.7 GB.
- **Seam.** Dependency direction is `TheatreProxyAnimation` → `Theatre`, never the reverse. Schema, nav
  and USD bake stay in `Theatre`; proxy actor, gait solver, bone-map/FK/IK and the payload move out.
- **Seven plugins verified absent** from `TheatreEditor.Target.cs:45`: `AnimationLocomotionLibrary`,
  `AnimationLayering`, `Locomotor`, `CurveExpression`, `GameplayInteractions`, `RigLogic`, `HairStrands`.
- **No `Config/` directory exists in the plugin**, so `UTheatreStageSettings::SimulationAnimBlueprintClass`
  (`TheatreStageSettings.h:57`, `UPROPERTY(Config)`) resolves to `None` and `MakeCharacter` calls
  `SetAnimInstanceClass(None)`. Nothing animates in Theatre today regardless of any other fix.

## Key decisions & rationale

| # | Decision | Door | Rationale |
|---|---|---|---|
| **D1** | **Write a Theatre-owned movement component. Do not subclass Mover.** | Two-way, but expensive to reverse | The existing subclass is already a stale fork that broke silently across an engine version. Owning it removes an upstream to drift from. Networking is the bulk of Mover's complexity and is not needed. |
| **D2** | **Kinematic driving + explicitly published movement state.** The component writes the transform *and* publishes velocity / acceleration / ground state / trajectory as first-class values. | One-way (defines the public surface) | Measured: AnimBPs do not respond to transform displacement. A1.2's derived speed profile already *is* the velocity — this is routing, not new computation. |
| **D3** | **Traversal is director intent, not system discovery.** A traverse mark, not an inferred obstacle. | **One-way** (mark schema) | Nav structurally cannot route over an obstacle without off-mesh links, which need `CustomNavLinkId`, which is forbidden here. USD env has no ledge annotation and ADR 34 established its collision frequently lies. And a director does not want the system deciding their character vaults something. |
| **D4** | **GAS fidelity for traversal**, not a generic warped vault. Inherit the content; replace only the trigger path. | Two-way | **Lead ruling.** Placeholder-quality traversal gets reviewed as placeholder. The content ports as uassets; what cannot port is GAS's player-input → trace → tagged-obstacle → Chooser trigger, which the mark replaces. |
| **D5** | **Chooser picks the traversal variant from measured obstacle dimensions; the director can override.** | Two-way | Structurally identical to A1.2's ruling (`Speed` derived, override available) — reuses a ratified pattern. Keeps the mark schema at one action value plus an optional override, inside A1.5.4's constraints. The alternative — a director-facing enum of five variants — puts animation selection into a directing tool and ages badly. |
| **D6** | **The transform hand-off seam ships in v1**, even though traversal is v1.5. | **One-way** | Nearly free to design in; a rewrite to retrofit onto a component that assumes it owns the transform. |
| **D7** | ~~The proxy actor is an `APawn`.~~ **REVERSED 2026-09-04 — THE PROXY HOST IS `ATheatreActor`, A PLAIN `AActor`. No new pawn class, and `ATheatreActor` is UN-RETIRED (ADR 32's deprecation approval is void).** | Two-way, and it was exercised | **The original argument — that gameplay AnimBPs enter through `TryGetPawnOwner()`, which returns null on a non-Pawn and drops the graph to idle — was correct but is no longer load-bearing.** Measured in the ABP on 2026-09-04: that call site appears **exactly once** (no `_ReturnValue_1`/`_2` compiler locals), and **`GetOwningActor` is already called in the same asset**. Since the ABP is already being edited for its enable gate, this is a **one-node swap on a trip already being taken** — `TryGetPawnOwner` → `GetOwningActor`, cast to `BPI_SandboxCharacter_Pawn`. With the sole pawn requirement gone, an `APawn` bought nothing and cost two things: a greenfield class, and a **silent regression** — `APawn` defaults `bUpdateNavAgentWithOwnersCollision` true, so `UpdateNavAgent()` **overwrites `AgentRadius`/`AgentHeight` from the collision cylinder**. Also void: the premise that A1.1's seam "makes the proxy a greenfield class, so this costs nothing." **What survives:** the driver is a *component*, so it needs only `GetOwner()` and is host-agnostic by construction — it drives pawns and actors alike, which was the lead's stated preference. Theatre contains no pawn cast, no `AController` and no `AAIController`, so nothing else ever wanted a pawn; and the engine path-follower's pawn cast was **already** overridden to be actor-scoped, deliberately. **Knock-ons:** stripping the Mover coupling from `ATheatreActor` is mandatory, not optional, and `GetNavAgentLocation()` must be repointed at the collider. See `40-plan-animation-half-build-order.md` §1. |
| **D8** | **v1 reports "no walkable route"; it never invents a traversal to bridge one.** | Two-way | The topological analogue of A1.2's "infeasible = reported verdict, never clamped." |
| **D9** | **Option A is retired as a fallback.** | — | Refuted by measurement (see Problem, row 3). Option C (fork the liaison) remains live under its existing trigger; option B (PIE) stays rejected. |

## Risks & open questions

**KILL SHOT — what does `SandboxCharacter_Mover_ABP` actually read?** It sizes the entire animation half
and fixes the component's public surface. Three specific questions, ~10 minutes in the editor, **ahead of
writing any component code**:

1. ~~Does it call `TryGetPawnOwner()`, and does it cast to a *specific* character class?~~ **ANSWERED 2026-09-04: yes, exactly once — and it casts to a Blueprint *interface* (`BPI_SandboxCharacter_Pawn`), not a concrete character class. So no fork is needed, and D7 is REVERSED to `ATheatreActor` (see the decision table).**
2. What does it read for speed / velocity / acceleration / ground state — direct component accessors, or
   a cached sync-state struct pulled out of `UMoverComponent`? **Accessors ⇒ a small adapter. Sync-state
   structs ⇒ the "no networking, so it's simpler" premise takes a real haircut, because that query
   surface is large for reasons unrelated to netcode.**
3. What feeds the motion-matching node's trajectory input? That is ADR 35 D7's exact insertion point.

That GAS ships **two** AnimBPs — one per movement backend — is the evidence that this coupling is
explicit and backend-specific. Theatre is introducing a third backend.

**Other open items, in rough priority:**

- **A′'s precondition is still unprobed** — does `UTheatrePathFollowingComponent` actually reach
  `UNavMoverComponent` (`RequestPathMove` / `RequestDirectMove`)? Every probe placed so far sits
  downstream of the Mover break. Grep confirms no such probe exists in the tree.
- **Root motion in a non-PIE editor world is unprobed.** A montage can evaluate perfectly and move
  nothing if no component consumes its root motion. Distinct from "does the graph tick." Now the new
  component's responsibility, so it is a design input rather than a blocker — but it must be on the list.
- **`SimulationAnimBlueprintClass` is unset and there is no `Config/`.** Worklist Part 1.6 / ADR 32 open
  item 7. This moves from housekeeping to **critical path**: creating `Config/DefaultTheatre.ini` and
  pointing it at a stock mannequin AnimBP confirms the Theatre-world half **with no GAS payload at all**.
- **The stale Mover fork** (`ModeFSM` / `CreateDefaultInputAndState`) is an un-eliminated fifth candidate
  for the 0a result. Cheap to falsify; do not treat as diagnosed.
- **0b's audit now has to include the traversal content chain** — Chooser tables, montages, and
  `GameplayInteractions` reachability. The audited subset will be materially larger than a
  locomotion-only one.
- **Mark ordering constraint.** `SetUpdateAnimationInEditor(true)` is called in `BeginPlay`
  (`TheatreActor.cpp:68-71`) but `SkelComp` is created in `MakeCharacter` (`:210`). The legacy path gets
  the order right (`TheatreWaypointTake.cpp:165` then `:200`); the 0a spike actor never calls
  `MakeCharacter` at all. **The new drive path must preserve that order or the flag is a silent no-op.**
- **Provenance gap on marks** — accepted per A1.5, mitigated by the required layout-version drift stamp.
  Do not re-litigate without new information.

## Acceptance criteria

**v1**

1. The proxy walks a solved path in `Theatre.exe` at the A1.2-derived speed profile, with motion-matched
   locomotion visibly changing with speed — not idle, not a fixed clip.
2. The component publishes velocity, acceleration, ground state and trajectory, and the AnimBP is
   demonstrably reading them (pose changes when the profile changes).
3. `UTheatrePathFollowingComponent` drives the component through `INavMovementInterface`, or A′ is
   formally abandoned in favour of a recorded alternative.
4. The transform hand-off seam exists and is exercised by a test that takes and returns control with
   position and velocity continuity — **even though no traversal ships in v1**.
5. Capture is in `RTS_ParentBoneSpace` (`TheatreWaypointTake.cpp:257`) — A1.3(c), an exit criterion.
6. Marks with no walkable route produce a reported verdict, not a silent partial path.
7. No `CustomNavLinkId` is set anywhere.

**v1.5**

8. A director-placed traverse mark produces a GAS-fidelity traversal, variant selected by Chooser from
   measured obstacle dimensions, with a working director override.
9. Transform continuity across the traversal is visually clean at blocking fidelity.

## Suggested next step

**Do not write component code yet.** Two zero-build investigations gate it, both available today:

1. **The three ABP questions** above (lead, editor, ~10 min). Fixes the component's public surface.
2. **`Config/DefaultTheatre.ini` + a stock mannequin AnimBP in `Theatre.exe`** — confirms editor-world
   animation in the *right world*, with no GAS payload.

Then, in one build rather than two: the A′ precondition probe folded into the first component build,
with a ticker-driven direct-apply fallback behind a CVar so the build lands motion whichever way the
probe answers.

**Disciplines:** Unreal (component, pawn, seam, probe) → lead-only content work (ABP inspection, Chooser,
montages, payload audit) → Python/USD (Part 3b landing, existing machinery).
