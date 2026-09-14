# Design record — index and status

**Purpose:** tell a reader which documents are live and which are historical *without reading them.*
Superseded ADRs are kept on disk deliberately — several hold the evidence base for decisions the
current design treats as settled fact. A banner at the top of each says so.

**Convention:** revisions supersede in place by number (25 → 28 → 29; 23 → 30 → 33). Superseded
documents are never deleted; they get a `⚠ SUPERSEDED` banner naming the successor and stating which
decisions, if any, survive.

Last updated: 2026-09-12.

---

## Agent-driven procedural character blocking (21 → 40)

The active initiative. Read in this order: **21** (scope) → **22** (spine) → **33** → **34** → **35** →
**32** → **28** + **29**.

**Resuming work on the animation half? Read 40 (the plan) first, then 39 → 38 → 37 for the evidence.**
39 amends 38; where they disagree, **39 wins on every ABP/content question and 38 still wins on
everything C++.**

| # | Document | Status |
|---|---|---|
| 21 | Brief — agent-driven procedural animation | **LIVE** — approved. Amendments A3 (2026-08-21) and A5/A6 (2026-08-25) lead-ratified. **A6 changed an approved acceptance criterion** — read the amendments, not just the body. Amendment A2's "kill shot resolved" is a *pivot*, not a measurement; read it with ADR 30's evidence base. **Amendment 2026-08-27 (A7/A8/A9) is lead-ratified**: A7 WIDENS A5 — the shot envelope is now 10-15 s, not 3-5 s, which is what makes A8 (plausible human paths, not shortest paths) affordable at all; A9 accepts the cold-gather cost. A7 also invalidates the derivation behind MaxHopDistanceCm 5000 - do not restore it without re-deriving per shot. |
| 22 | Architecture — the spine | **LIVE with dead sections.** §1 (navmesh) superseded by 30 → 33. §5.1 (IK Retargeter) superseded by 28. §3/§3.1/§3.2/§4 amended by 33 D9 — **§3.1's `Rationale` comment is now actively wrong**, see 33 D9. §5.2 and §6 stand. |
| 23 | ADR — NavMesh scoped bake | ⚠ **SUPERSEDED** by 30, then 33. Only D1 survives (*never bake the whole stage*). **Retained for the `UNavigationSystemV1` failure-mode evidence** — the record behind "no nav mesh volumes, ever." Retention ruled 2026-08-25. |
| 24 | ADR — proxy rehearsal execution environment | **LIVE.** In-world simulator, no PIE, no synthetic preview world. Amended by 32 D2/D7. |
| 25 | ADR — skeleton retarget & layer placement | ⚠ **SUPERSEDED** in full by 28. **D2 (layer placement) survives via 28's inheritance and is still authoritative.** Retained for the asset-transience verification — the record behind "no built-in retargeting." Retention ruled 2026-08-25. |
| 26 | ADR — intent-preserving mark relocation | ⚠ **DEAD FOR v1** — ruled 2026-08-25, superseded in full by 33 D9 + brief A6. Infeasible marks are reported, never relocated. **Do not build** `GetReachableCandidatesNear`, `score_mark_candidates.py`, or `bUsedAlternative`. |
| 27 | ADR — action gap-filler interface | **LIVE**, untouched. The ARDY/MHA seam. One-way door, ratified as such. |
| 28 | ADR — bone-map FK transfer (rev 2 of 25) | **LIVE and now implementable.** Both silently-wrong-output forks were closed on 2026-09-02 by **ADR 32 Amendment A1.3**, which is the ratifying text — read it, not this file's D1, for the transfer math. D1's bare local-rotation copy is **replaced by delta-from-rest**; the multiplication convention is pinned (column-vector, rightmost-first) and enforced **by a required unit test, not by prose**; capture moves to `RTS_ParentBoneSpace`; `rest_pose` joins the bone-map schema. **D3 step 1's "no new position field" simplification is WITHDRAWN** — it depended on world-space capture. D3 otherwise superseded by 29. |
| 29 | ADR — two-bone analytic IK correction | **LIVE.** Supersedes 28 D3 only. Lead forcing ruling 2026-08-17. |
| 30 | ADR — direct Recast/Detour corridor bake | **PARTLY SUPERSEDED** by 33. Live: D1, D2, D3 (with 33 T4's correction), D4, D7a, D10, D11, D12. Dead: D5–D9. **Retained for its evidence base** — the seven wrapper failure modes. |
| 31 | ADR — launcher-owned splash | **ACCEPTED** 2026-08-21. Unrelated to this initiative. |
| 32 | ADR — proxy skeleton, GAS scope, driving mechanism | **⚠ 2026-09-04: A1.1's `ATheatreActor` DEPRECATION IS REVERSED — the class is UN-RETIRED and is now the procedural-blocking proxy host. The six-call-site refactor is CANCELLED, not deferred; the verification record behind it (spawn path, call sites, transient `ShotActors`) is retained and still accurate. What is removed from the actor is the Mover coupling, not the actor.** **LIVE. Amendment A1 (2026-09-02) is LEAD-RATIFIED and is now the operative text for D3, D8 and D9** — read A1 before the body, which it supersedes on all three. A1.1: the payload goes to a sibling **code + content** plugin (the body recommended content-only; a module dissolves the cross-boundary reference cost), with a **seam table** — schema and nav stay in `Theatre`, execution and payload move — and approval to deprecate `ATheatreActor` **while retaining its per-shot-prim spawn hook**. A1.2: **gait is DERIVED** (peak speed off a trapezoidal profile, not the mean) with an authored override; crouch deferred to v2; **infeasibility is a reported verdict, never a clamp**. This **unblocks ADR 35 D7** — it was never really waiting on an enum. A1.3: delta-from-rest ratified with all four sub-answers. A1.5: marks persist **on the take struct** (option b) — ruled *"as of now"*, so **revisitable**, with the provenance gap **explicitly accepted**, a **required** layout-version drift stamp, the struct in `Theatre` (not the plugin), and four binding schema constraints (value data only — no object refs; **intent only, no solve results**; USD-expressible fields; schema version int) that keep migrating to USD a serializer swap. **Amendment A1 is fully ratified — no open items remain in it**, and `FTheatreMarkSection` is unblocked to write. Body open items 2, 5, 6, 7, 8, 9 unaffected. |
| 33 | ADR — bounded-AABB nav solve + spike-1 build plan | **LIVE, pending ratification.** Supersedes 30 on scoping and 26 in full. Carries the spike-1 build order and six verified implementation traps. Checklist items 7 and 8 already ruled. **Amendment A1 (2026-08-26) is LEAD-RATIFIED and binding** — nav area policy (D10) and coincident-surface merge (D11), plus the first real gather-run evidence base. Read A1 before touching sub-step 3; it retires the `__flipped`-count winding heuristic and forbids a mesh-simplification step. **Amendment A2 (2026-08-26/27) is BUILT AND VERIFIED BY RUN but PENDING RATIFICATION** - adds D12 (snap tolerances DERIVED from the erosion inset, never chosen), D13 (two-phase mark-anchored layer pruning; three recorded attempts, two of them attractive and wrong), D14 (median filter, symptom treatment only) and D15 (own snap candidate ranking; findNearestPoly referencePt is FORBIDDEN - it silently re-anchors the query and voids both extent tests). Read A2 before touching TheatreNavQuery or the anchor radius. |
| 34 | ADR — nav geometry source: provenance gate + render-geo substitution | **LIVE, pending ratification.** Built and measured 2026-08-27. Amends the gather's contract (ADR 30 D2/D3/D4, ADR 33 D1) and supersedes nothing. **The defect it fixes is the sharpest silently-wrong-output case this initiative has hit** — env collision authored as placeholder planes, so Recast built walkable floor through a cliff with every count reading success; ADR 30 D4 does not cover it because the collision is present and lying, not missing. D2 (USD provenance gate) makes the stage the sole authority on scene membership; D4 makes nav baking **permanently editor-only**. **Checklist item 8 is a conflict with an approved brief-21 constraint and needs a ruling before acceptance.** |
| 35 | ADR — path generation: comfort margin + waypoint hygiene | **LIVE, pending ratification.** Written 2026-08-27 and the **first ADR in this family built on measured data rather than reasoning**. Implements brief 21 A8. Key results: every waypoint sits at **0.0 cm** boundary clearance (structural, not bad luck); the two A8 defects do NOT co-occur (long paths are straight, cluttered paths hug); a comfortable 60 cm costs **0.5% on open paths and ~10% on cluttered ones**. **Curve fitting is DEFERRED (D1)** — motion matching does the smoothing and the shipped follower punishes dense sampling. **D7 is the one-way door**: a custom `IPoseSearchTrajectoryPredictorInterface`, which is `Experimental` in 5.8. Retires three candidate approaches from the working notes, including "push away from the nearest edge," whose normal is degenerate at every waypoint. |

| 36 | Build worklist — procedural blocking Parts 0–3 | **LIVE, and carries the 0a spike RESULT (2026-09-03) — read it before touching ADR 24 or ADR 32 D4.** Four builds established that **`UMoverStandaloneLiaisonComponent`'s simulation does not step in a non-PIE editor world**, which both ADR 24 and D4 assumed it would. `UTheatrePathFollowingComponent` worked fine — ticked, accepted a bare polyline, block-detected correctly — so **D4's mechanism is UNTESTED, not refuted; only Mover's viability here is.** Four eliminated hypotheses are listed there with their engine-source disproofs; do not re-run them. **LEAD RULED A′ on 2026-09-03** — keep PathFollowing, replace only the Mover consumption — **and A′'s precondition (does PathFollowing actually reach `UNavMoverComponent`?) is UNPROBED; confirming it is step 1, not an afterthought.** A and C are retained as live fallbacks with explicit trigger conditions; B is rejected outright. The execution plan, created 2026-09-02 from the lead's three-part split (GAS migration → animate on path → USD transfer) and restructured on three findings: the payload commit was ordered before the audit that sizes it; **the D4 polyline spike (zero production mileage engine-wide) was buried in Part 2 and is now Part 0a**, testable today with no GAS content; and the `RTS_ParentBoneSpace` capture fix belonged to Part 2, not Part 3. Carries D4's six hard requirements and the warning that **skipping the `UWalkingMode` swap makes the spike return a false negative on its own question.** A worklist, not a design record — ADRs win on conflict. |

| 37 | Brief — proxy movement component + director-authored traversal | **⚠ D7 IS REVERSED (2026-09-04): the proxy host is `ATheatreActor`, a plain `AActor` — no new `APawn`.** D7's sole argument was the ABP's `TryGetPawnOwner()`; that call site was measured at **exactly one**, `GetOwningActor` is already called in the same asset, and the ABP is already being edited for its enable gate — so it is a one-node swap on a trip already being taken. An `APawn` would also have brought a silent regression (`bUpdateNavAgentWithOwnersCollision` defaults true ⇒ agent radius/height overwritten from the collision cylinder). **Kill-shot question 1 is also ANSWERED there: `TryGetPawnOwner` is called once and casts to a Blueprint *interface*, not a concrete character class — so no ABP fork.** **DRAFT, pending ratification.** Written 2026-09-03 from an ideation session after the 0a result. Scopes the component that replaces Mover as the proxy's driver. **Carries a second measurement that retires OPTION A:** GAS AnimBPs *do* evaluate in a non-PIE editor world with `bUpdateAnimationInEditor` set, but sustained transform displacement **never engages a walk cycle** — velocity is published by the movement simulation, never derived from observed transform deltas, so a transform-only driver yields a character sliding in idle. The component must therefore **publish movement state, not merely move the actor** (D2). Also rules: traversal is **director intent, not system discovery** (D3, one-way — nav structurally cannot route over an obstacle without the forbidden `CustomNavLinkId`); **GAS fidelity** for traversal, inherit content and replace only the trigger (D4, lead ruling); Chooser-derived variant with director override (D5); the **transform hand-off seam ships in v1** even though traversal is v1.5 (D6, one-way); the **proxy actor is an `APawn`** (D7 — `ATheatreActor` is a plain `AActor`, and `TryGetPawnOwner()` returning null produces *the same idle symptom from an unrelated cause*). **Kill shot: what `SandboxCharacter_Mover_ABP` reads** — three questions, ~10 min in the editor, gates the component's public surface. Notes a **fifth un-eliminated candidate for the 0a result**: `UTheatreMoverComponent::InitializeComponent` is a stale fork whose FSM lines are commented out because `ModeFSM` moved to `UKinematicActorSimulation` in 5.8. A brief, not a design record — ADRs win on conflict until it is ratified. |

| 38 | Preflight investigation & plan for brief 37 | **⚠ PARTLY AMENDED BY 39 — read 39 first.** **AMENDED SECTIONS: §3/A1 ("the real ABP surface is gameplay tags") is WRONG; §10 A3's duck-typing objection DISSOLVES for state reads; plan item 3.1 (publish tag container) is DELETED; plan item 3.2 rescopes from 4 values to 20 struct fields + implement the BPI; DR-2 is ANSWERED (thread-safe snapshot mandatory); DR-4 leans (a).** Everything C++ in 38 stands unamended — §0 C1–C4, the `RequestDirectMove` magnitude finding, the `UpdateMovementComponent` defect, probes P1–P6, and DR-1/DR-3/DR-5. **INVESTIGATION COMPLETE, PLAN PROPOSED — pending ratification.** Written 2026-09-03. **Zero source modified, nothing compiled, git untouched**; every finding labelled `MECHANISM` (with `file:line`) or `HYPOTHESIS` (with the probe that settles it). **Read §0 "Corrections to brief 37" first — four factual errors**, incl. **C3: `FPoseSearchQueryTrajectory`/`…Sample` NO LONGER EXIST in 5.8** (renamed and moved to the *Engine* module in 5.7 as `FTransformTrajectory`/`FTransformTrajectorySample`, `Animation/TrajectoryTypes.h:18,46`) — **any ADR 35 D7 text naming the old types is stale**, and the predictor's `.Build.cs` needs `Engine`, not `PoseSearch`. **Two findings that change the build:** (i) **`RequestDirectMove`'s magnitude is garbage by construction** — `(CurrentTarget−CurrentLocation)/DeltaTime`, unclamped, and the ground clamp lived downstream in the Mover sim that A′ deletes, so a naive `Location += V*dt` **teleports waypoint-to-waypoint and looks like success**; only the *direction* is usable (DR-1). (ii) **A live one-line defect in shipped code** — `TheatrePathFollowingComponent::UpdateMovementComponent` returns `true` unconditionally (`:20-28`) where the engine returns `NavMovementInterface != nullptr`, destroying the only cheap early-failure signal in the chain. Also: **the 0a "PathFollowing worked fine" premise is one probe from being partly wrong** — `GetFeetLocation()` returning `InvalidLocation` is *observationally identical* to correct block detection (probe P4). Six probes P1–P6 land in **one** build. **Attacks brief 37 hard**: D1 and D8 hold; D2's kill-shot dichotomy is a **false partition** (accessors *are* sync-state readers — the real surface is **gameplay tags**, and Blueprint has no duck typing so an ABP edit is mandatory either way); **D7 is recommended AGAINST on code grounds** (the cited liaison `Cast<APawn>` path does not exist in Theatre, and `APawn` silently overwrites `AgentRadius`/`AgentHeight` from the collision cylinder) though its real content-side argument stands; AC 2 is a viewport impression in a project with a written no-viewport rule, AC 3 is dischargeable by writing a document, AC 4's tolerance is unpinned; **D3/D5 contradict each other** on where "measured obstacle dimensions" come from. **Five decision requests (DR-1…DR-5) are open and two plan items are hard-blocked on them.** The **fifth candidate for the 0a result is refuted as stated and recommended CLOSED as won't-investigate.** A plan + critique, not a design record — brief 37 and the ADRs win on conflict; **and 39 wins over 38 on content/ABP questions.** |

| 39 | The GAS ABP contract, read from uasset name tables | **INVESTIGATION COMPLETE. OPERATIVE for every ABP/content question. AMENDS 38.** Written 2026-09-03 after the lead supplied the GAS location (`C:\Unreal Projects\GameAnimationSample`, 5.8, no `Source/`). **Closes the brief-37 kill shot with zero editor time.** The premise both 37 and 38 relied on — *"agents cannot read binary uassets"* — is **partly false**: a uasset's name table, import table, serialised `ImplementedInterfaces`, UserDefinedStruct field names and the BP compiler's `CallFunc_<Fn>_<Pin>` locals are **plaintext** (technique and its evidence classes in §0; the two discipline notes there are load-bearing — *a name proves reference, not use on a live path*, and *dump the whole table, never a `head`-ed window*). **THE CONTRACT, and it is not what 37 D2 or 38 predicted:** `SandboxCharacter_Mover` (pawn BP, parent `/Script/Engine.Pawn`) implements `MoverInputProducerInterface` **plus `BPI_SandboxCharacter_Pawn`**, and it is **the pawn, not the ABP**, that touches `CharacterMoverComponent` / `GetVelocity` / `NavMoverComponent`. The ABP calls `TryGetPawnOwner()` and then talks to the pawn **through the BP interface**. ⇒ **Theatre replaces the PAWN BP. Zero ABP edits for state.** **The publish surface is `S_CharacterPropertiesForAnimation`, 20 fields** (`ActorTransform, Velocity, InputAcceleration, CurrentMaxAcceleration, CurrentMaxDeceleration, GroundLocation, GroundNormal, BasedMovementDelta, Gait, MovementMode, MovementDirection, OrientationIntent, RotationMode, Stance, SteeringTime, AimingRotation, InputState, JustLanded, LandVelocity`) — that is **AC 2's real contract**, not D2's four values. **Checklist answers:** step 1 ⇒ **D7 (`APawn`) CONFIRMED on its real content-side argument**, but via *interface*, so `APawn` + BPI suffices and no `ACharacter` is needed (still set `bUpdateNavAgentWithOwnersCollision = false`); step 9 ⇒ **PREDICTOR ROUTE** — Mover_ABP uses `PoseSearchGenerateTransformTrajectoryWithPredictor`, so 38's `Cast<ACharacter>`/CMC hard-coupling hazard is confined to the ABP Theatre does **not** use; step 12 ⇒ **interface-typed**, which is what dissolves 38 §10 A3. **DR-2 ANSWERED = thread-safe snapshot is mandatory, not optional** (`BPI_SandboxCharacter_ABP` carries `BlueprintThreadSafe`; the ABP references `EAnimPropertyAccessCallSite.WorkerThread_Unbatched` and imports `/Script/PropertyAccessNode`, so **38 §12.2's fast-path false-negative risk is REAL**). **DR-6 (impersonate Mover) is WITHDRAWN by its author — there is nothing to impersonate.** Only **one** bounded ABP edit survives: `InitializeMoverPredictor(InMoverComponent)`. **★ TOP HAZARD, still open: `bGenerateTrajectory` on the pose-history collector.** If true, the node self-generates from `TrajectoryData` and **silently discards the predictor's output** while still producing plausible locomotion. **§6 lists what stays lead-only**: that bool, the four sampling numbers, Chooser rows, montage `bEnableRootMotion`/`RootMotionMode`, plan 0.3/0.4, the one ABP edit, and how the ABP is wired. **§8 records Stage 1 as landed-but-uncompiled; §9 is the revised Stage 0/3 status table.** An investigation, not a design record — the ADRs and brief 37 win on conflict, but 39 wins over 38 on content. |
| 40 | **Build order for the animation half** | **PLAN, pending ratification. THE OPERATIVE NEXT-STEPS DOCUMENT — start here.** **§1 carries the 2026-09-04 HOST RULING: the proxy is `ATheatreActor`, a plain `AActor` — the new `APawn` is dropped, which REVERSES brief 37 D7 outright (D7's whole argument was `TryGetPawnOwner()`, and that call site was counted at exactly ONE, with `GetOwningActor` already called in the same asset, so it is a one-node swap on the same trip as the enable-gate edit). §1 also raises a CONFLICT needing one sentence from the lead: `ATheatreActor` is already approved for deprecation and cannot simultaneously be retired and be the proxy host. §2 carries the two-phase PROTOTYPE BUILD ORDER — Phase 1 is a small build that only answers "does the path follower reach the driver", and if it does not, Phase 2 does not exist in this shape.** Written 2026-09-04, consolidating docs 37/38/39 plus the lead's editor pass. **Supersedes doc 38 §9's plan**; 38 stays authoritative for its C++ findings and probe definitions P1–P6. **Five stages with owner/gate/exit-evidence:** **A** four zero-build lead rulings (DR-1 speed magnitude, DR-3 AC-4 tolerance, DR-5 obstacle dimensions, and **A4 — the new sequencing question: does the driver live on `ATheatreActor` or on brief 37 D7's new `APawn`, given ADR 32 A1 already approves deprecating the former**); **B** one ~20-min editor sitting (the `HasMover` setter edit — *modify, never remove*, with three gate shapes ranked and two needing zero Theatre reference; **make it in GAS BEFORE the payload is cut** so the fork ships with the payload instead of on top of it; the four sampling numbers as informational; plan 0.3's plumbing half only); **C** agent-written C++ at zero builds (the ground-up `INavMovementInterface` driver, the `UObject`+`IPoseSearchTrajectoryPredictorInterface` predictor, the 15-field BPI publish surface, the `GetNavAgentLocation()` collider fix, and the old-Mover deletion); **D** payload then **ONE** build with P1–P6; **E** documentation debt. **§0 states the plan's single load-bearing assumption in the open: A′'s precondition — does PathFollowing actually reach the movement interface — is STILL UNPROBED, and if it fails Stage C's driver is wasted and the fallback is option C, because option A is retired by measurement.** It also warns that Stage 1 has never compiled, so the first build surfaces both sets of errors. Closes with a **"do not reopen" table** of nine settled questions. **★★ PHASE 1 HAS RUN. P1 = DRIVEN (2026-09-07) — see the RESULT block inside §2.** `SetPathFollowingAgent` bound, 143 `RequestDirectMove` calls, 0 `RequestPathMove`, 487cm travelled, `OnRequestFinished: Success`. §0's load-bearing assumption HOLDS; **option C is retired and STAGE C5 HAS RUN** (Mover subobjects, delegates, handlers, `ProduceInput`, `IMoverInputProducerInterface`, the `DriveChainTrace` probes and the foley call sites are all gone from `ATheatreActor`, plus the `UMoverComponent` init blocks in `TheatreNavDrive` and `TheatreWaypointTake`). DR-1 confirmed by measurement: raw `|v|` peaked at **32,724 cm/s** on a 541cm path. **Two defects the DRIVEN verdict did not surface on its own:** (a) FIXED — a 63cm unasked-for climb, caused by the harness spawning the actor's ORIGIN at feet height AND by `RequestDirectMove`'s feet-relative Z being applied to the component origin; motion is now split **XY from the path, Z from a downward ground query** (fail-safe on miss, first-frame settle pass, drift warning in the END block), which also pre-pays C3's `GroundLocation`/`GroundNormal`; (b) **ESCALATED as new lead ruling A5** — the acceptance radius is inert (`Success` at ~58cm against a 5cm request; `HasReachedInternal` takes `Max(RadiusThreshold, GoalRadius + AgentRadius*1.1)`), which makes "on the mark" mean "within half a metre" for director-authored blocking. Deliberately NOT worked around in code. **Still standing on purpose:** `UTheatreMoverComponent`/`UTheatreMoverLiaisonComponent` exist but are instantiated by nothing — rehome the editor-tick-gate comment before deleting them and dropping the `Mover` dependency. `UTheatreNavDriverComponent` (Public/Private `Components/`) is the ground-up `INavMovementInterface` driver; `ATheatreActor::GetNavAgentLocation()` is C4-fixed off the collider; `UNavMoverComponent` is deleted from the actor. **The rest of the Mover strip is DEFERRED to Phase 2 on purpose** — `UNavMoverComponent`'s removal is a P1 *precondition* (it and the driver both implement `INavMovementInterface`, and `FindComponentByInterface` is first-match-wins, so leaving both would produce a FALSE "never reached" result), whereas `UMoverComponent` cannot contest that lookup (`MoverComponent.h:93` — it implements `IMovementInterface`) and is the substrate option C forks if P1 fails. Two silent-failure sites outside the plan's item list also had to switch: `TheatreNavDrive`'s CVar agent-props write (was a no-op ⇒ wrong hard-coded 50/50/20 agent) and `TheatreWaypointTake.cpp:193`'s `Cast<UNavMoverComponent>` init (was null ⇒ driver uninitialised on the SHIPPED rehearsal path). `TheatreNavDrive`'s verdict partition table was rewritten for the new three-link chain. **A1 does NOT block this build** — step 1 specifies a stub, and the speed is a flat CVar with one `TODO(A1)` seam. A plan, not a design record — the ADRs and brief 37 win on conflict. |

### 2026-09-04 — `HasMover`: LEAD RULED **modify the setter**, deprecate the old Mover, move `ATheatreActor` to the new driver. (My "reject the edit" recommendation is WITHDRAWN — it was under-argued.)

**Upgraded from HYPOTHESIS to `MECHANISM`.** The earlier note inferred the lookup was base-typed from
`CharacterMover`'s absence in the ABP name table. That is now proven by the **import table**, with a
working positive control:

| Asset | Mover-related object names present |
|---|---|
| `SandboxCharacter_Mover_ABP` | `MoverComponent`, `MoverTrajectoryPredictor`, `GetComponentByClass`, `HasMover` — **NO `CharacterMoverComponent`** |
| `SandboxCharacter_Mover` (pawn, control) | `MoverComponent`, **`CharacterMoverComponent`**, `NavMoverComponent` |

Both import the `/Script/Mover` package. **A Blueprint cannot carry a pin, variable, or class-pin default
typed `UCharacterMoverComponent` without that class appearing as an import object name** — and the pawn
proves the extraction catches it. ⇒ **the ABP's `GetComponentByClass` resolves base `UMoverComponent`,
so it finds `UTheatreMoverComponent` (`TheatreMoverComponent.h:15`) and `HasMover` is TRUE today.**

*(Method note: the first attempt grepped for the dotted form `/Script/Mover.X` and returned nothing.
Import tables store package and object names as **separate FNames**; the dotted spelling only appears
inside serialised property text such as `ImplementedInterfaces`. Doc 39 §0's "dump the whole table"
discipline note applies to the query shape too, not just the window size.)*

**LEAD RULING 2026-09-04: modify the `HasMover` setter so it flips true for Theatre's new driver;
deprecate `UTheatreMoverComponent`; switch `ATheatreActor` onto the new component.** This supersedes the
recommendation that follows, which is retained only for the one objection that survives (point 2).

**WITHDRAWN — my argument against any ABP edit, and why it was wrong.** I argued "zero ABP edits" as if it
were still achievable. **It is not: the sanctioned `InitializeMoverPredictor` edit is in the SAME asset**
(`SandboxCharacter_Mover_ABP`), so the marginal cost of a second change inside a fork already owned is
much lower than the cost I was trading it against. **Fork count drives resync pain; edits-within-a-fork
largely do not.** The alternative I proposed — keeping the stale `UTheatreMoverComponent` alive
permanently as a load-bearing existence shell, guarded by a test — would have resurrected a component the
design marked for death, kept a Mover dependency in a design that ruled Mover out, and **blocked ADR 32
A1's approved `ATheatreActor` deprecation**. I presented that as maintenance rather than as the
architectural decision it was. The lead caught it. Points 1, 3 and 4 below are void; point 2 stands:

1. ~~It fixes nothing — the gate already passes.~~ **VOID as an argument.** True but irrelevant: it passes only because a stale Mover subclass happens to still exist, which is exactly what is being deprecated.
2. **Removing the guard is actively harmful.** It fronts both `BlueprintUpdateAnimation` **and**
   `BlueprintThreadSafeUpdateAnimation`. Unguarded, any context where the lookup returns null (asset-editor
   preview instances, thumbnail rendering, a partially-initialised actor) turns a clean no-op into a null
   dereference **inside a thread-safe update path** — off the game thread, where it is far harder to
   diagnose. The guard is doing real work.
3. ~~It breaks the ruling that made this tractable.~~ **VOID — the predictor edit already spends "zero ABP edits."** Brief 37 D4: *"GAS fidelity — inherit the content,
   replace only the trigger path."* Doc 39's headline result: *"Theatre replaces the PAWN BP. **Zero ABP
   edits for state.**"* Exactly **one** bounded ABP edit is sanctioned (`InitializeMoverPredictor`); a
   second one to a gate that passes doubles the fork surface for zero gain.
4. ~~The cost is recurring, not one-off.~~ **VOID for a second edit in an already-forked asset.** The ABP lives in the 2.7 GB payload submodule that has not
   landed yet. Every edit is re-applied on every GAS update and every engine migration — the same
   unbounded resync debt ADR 32 D10 already flags for Theatre's one engine fork.

**IF the gate ever does fail, the fix is on Theatre's side, not in GAS content:** reparent
`UTheatreMoverComponent` from `UMoverComponent` to `UCharacterMoverComponent`
(`DefaultMovementSet/CharacterMoverComponent.h:27` — a plain `UCLASS(MinimalAPI, BlueprintType,
Blueprintable)` subclass adding jump/stance handling and `IsCrouching`/`IsFlying`/`IsFalling`/
`IsAirborne`). One line, no fork, and free — the component is an existence shell that never simulates
(0a proved it cannot). **Change our type, never their content.**

**HOW TO WRITE THE GATE — three shapes, ranked. Two need NO reference to any Theatre class.**

| Shape | Verdict |
|---|---|
| `Does Implement Interface (BPI_SandboxCharacter_Pawn)` on the pawn | **RECOMMENDED.** Guaranteed to work (BP interface, and Theatre's pawn implements it — that *is* plan 3.2), zero Theatre C++ reference, ABP still opens and runs in vanilla GAS. **And it is the semantically honest gate:** the ABP's very next action is to call `Get_PropertiesForAnimation` *through that interface*, so "does the pawn implement the contract I am about to call" is the real precondition. `HasMover` was only ever a proxy for it. |
| `Get Component by Interface (NavMovementInterface)` → `IsValid` | **Try first if the class pin accepts it.** `MECHANISM` — `UNavMoverComponent : public UActorComponent, public INavMovementInterface` (`NavMoverComponent.h:27`), so GAS's own pawn satisfies it, and Theatre's new driver implements the same interface by design (`UTheatrePathFollowingComponent::UpdateMovementComponent` already resolves via `FindComponentByInterface<INavMovementInterface>()`). **Risk:** the interface is `UINTERFACE(MinimalAPI, NotBlueprintable)` (`GameFramework/NavMovementInterface.h:19`), which may keep it out of the Blueprint interface picker. 30-second check in the editor. |
| Reference Theatre's driver class directly on the class pin | **AVOID.** Couples GAS content to the `Theatre` module and breaks the ABP when opened against vanilla GAS — you lose the ability to diff or test the asset against stock. |

**REMOVING the gate is still wrong** (the one objection that survives): it fronts both
`BlueprintUpdateAnimation` and `BlueprintThreadSafeUpdateAnimation`, so any null-lookup context
(asset-editor previews, thumbnails, partially-initialised actors) becomes a null dereference **off the
game thread**. Keep a gate; change what satisfies it.

**THE `ATheatreActor` SWITCH IS NOT A ONE-LINER — eight sites, and two are LIVE functionality, not spike
scaffolding:**

| Site | What it is |
|---|---|
| `:47-54` | `Mover` + `NavMover` subobject creation, `SetUpdatedComponent(Collider)`, nav agent props |
| `:64-65` | `OnMovementModeChanged` + `OnPreSimulationTick` delegate bindings |
| `:87` | `Mover->GetUpdatedComponent()` (probe) |
| **`:84-100`** | **`ATheatreActor::GetNavAgentLocation()` — an `INavAgentInterface` OVERRIDE, not a feature.** `UPathFollowingComponent` reads it, so it is the one thing in this actor that **A′ depends on**, because A′ keeps PathFollowing. **Both its paths die with the Mover deletion:** primary `NavMover->GetFeetLocation()` and fallback `Mover->GetUpdatedComponent()`. It then returns `FNavigationSystem::InvalidLocation` unconditionally — **doc 38's probe P4 hazard exactly**: a constant `InvalidLocation` makes every block sample identical, `IsBlocked()` goes true, and it is *observationally identical to correct block detection*. **Highest-risk site in the switch, and it is plumbing, not a feature — the foley correction does not cover it.** |
| `:78-82` | `GetNavAgentPropertiesRef()` — **already future-proof.** Resolves via `FindComponentByInterface<INavMovementInterface>()`, so the new driver satisfies it for free. No change needed. |
| `:109-136` | `ProduceInput_Implementation` / `OnProduceInput` + `FMoverInputCmdContext` — deleted outright |
| **`:255`, `:267`** | ~~`Mover->GetVelocity()` drives FOLEY VOLUME — live shipped feature.~~ **CORRECTED 2026-09-04 by the architect/maintainer: nobody uses the foley path, including them. DELETE it, do not repoint it.** Not recoverable from code — maintainer knowledge. |
| `:274-301` | `OnPreSimulationTick` probe |

**★ SEQUENCING QUESTION FOR THE LEAD, BEFORE THE REFACTOR IS SPENT.** Brief 37 **D7** puts the proxy on a
**new `APawn`**, and **ADR 32 A1 approves deprecating `ATheatreActor`** (retaining only its per-shot-prim
spawn hook). So "switch `ATheatreActor` onto the new driver" may be work that is thrown away. Either
`ATheatreActor` **is** the proxy for now — in which case switch it, and D7 needs amending — or the new
`APawn` is the proxy, in which case **put the new driver there and leave `ATheatreActor` alone until it is
deleted.** Decide this first; the two paths differ by an eight-site refactor.

**NO LONGER OWED — the guard test is CANCELLED.** It only existed to protect a vestigial Mover subobject
that is now being deprecated. Deleting the old Mover is the point, not the hazard.

~~**STILL OWED — the guard test.**~~ The real risk was never "the gate fails today"; it is that **ADR 32 A1
approves deprecating `ATheatreActor`**, which owns the `Mover` subobject (`TheatreActor.cpp:47`), while
doc 37 calls `UTheatreMoverComponent` a *stale fork* — so it reads as safe to delete. Deleting either
flips `HasMover` false and the ABP goes **silently inert**. Guard test in the shape of doc 38 item 1.3,
plus a load-bearing comment at the subobject.

### Load-bearing state, 2026-09-04 (FINAL) — CHOOSER QUESTION CLOSED. Publish 15. Plan 3.2 has no open items.

**Doc 39 §0's evidence table needs one row SPLIT — this is a permanent capability upgrade.** Its
*"Chooser table rows … NOT RECOVERABLE"* row conflates two things:

| Chooser content | Readable? |
|---|---|
| **Column property bindings** (`FChooserPropertyBinding::PropertyBindingChain`, a `TArray<FName>`) | **`MECHANISM` — YES, plaintext in the asset's name table** |
| Cell values / row contents (which value a given row matches) | **NOT RECOVERABLE** — binary property data |

**⇒ "does anything SELECT on field X" is answerable without the editor. "what value does row 7 match" is not.**
That is the distinction that closes this question, because the open risk was only ever about *selection*.

**RESULT — `CHT_MoverCharacterAnimations_PoseMatch` (the Mover-route locomotion chooser), 1219 names:**

**Positive control passes.** The grep demonstrably finds bindings: `ChooserPropertyBinding`,
`ChooserEnumPropertyBinding`, `ChooserStructPropertyBinding`, `PropertyBindingChain`, the column types
(`BoolColumn`, `EnumColumn`, `MultiEnumColumn`, `OutputStructColumn`), and **ten real bound inputs** —
`Gait`, `Stance`, `Stance_LastFrame`, `MovementDirection`, `MovementDirection_LastFrame`,
`MovementDirection_Recent`, `MovementMode_LastFrame`, `MovementMode_Recent`, `Velocity`, `Velocity.Z`,
`Speed2D`. Absence is therefore meaningful, not a null result from a broken probe.

**And ZERO hits for `CurrentMaxAcceleration`, `CurrentMaxDeceleration`, `SteeringTime`** — across
`CHT_MoverCharacterAnimations_PoseMatch`, `CHT_PoseSearchDatabases_Mover`, `CHT_TraversalMontages_Mover`,
`CHT_TraversalAnims_PoseMatch` and `CHT_RotationOffsetCurve`. (Mangled UserDefinedStruct field names
carry a `_<idx>_<32hex>` suffix and would still substring-match, so mangling is not a false-negative
source. The one near-hit, `JustLanded_Heavy`, is an **animation asset name**, not a binding.)

**⇒ CLOSED: publishing 0 for those three CANNOT change animation selection.** They reach quality paths
only — `AccelerationRemappingCurve` / `BendVelocityTowardsAcceleration` and `AnimNode_Steering`.

**Every input the chooser actually selects on is already in Theatre's wired 13** (`Gait`, `Stance`,
`MovementMode`, `MovementDirection`, `Velocity`). The `_LastFrame` / `_Recent` / `Speed2D` variants are
**ABP-internal derived history**, not struct fields — Theatre supplies the current values and the ABP
derives the rest across frames. **Selection is fully covered.**

**REVISED RULING — publish 15, not 16, and not 19/20:**

| Field | Verdict | Change |
|---|---|---|
| The wired 13 | **publish** | unchanged |
| `CurrentMaxAcceleration`, `CurrentMaxDeceleration` | **publish** | unchanged — cost is ~zero (ADR 32 A1.2's trapezoidal profile *is* an accel + a decel) and there is no reason to feed a known-degenerate 0 into a remapping curve when the correct value is in hand. Routing, not scope. |
| `SteeringTime` | **DEFER — publish 0 for v1** | **DOWNGRADED from "publish, derivation open."** Quality-only, `AnimNode_Steering` has `DisableSteeringBelowSpeed` / `RootMotionThreshold` gates, and GAS's own Mover pawn ships it at 0. Deriving it was the last open item in 3.2; it is not worth blocking on. Revisit only if turn quality is visibly bad — a visual-QA call the lead owns. |
| `InputState`, `JustLanded`, `LandVelocity` | **leave at 0** | unchanged |

**⇒ PLAN ITEM 3.2 HAS NO REMAINING OPEN ITEMS AND IS WRITABLE.** The only blockers left on the
animation half are **DR-1, DR-3, DR-5** — all lead rulings, no editor or investigation work — which gate
plan item 2.5 and the mark-schema freeze, not 3.2 or Stage 2's component.

### Load-bearing state, 2026-09-04 (latest) — AC 2's field count is 16, and GAS's Mover pawn is NOT a spec

**Lead-verified in the editor:** in `SandboxCharacter_Mover`'s `Get_PropertiesForAnimation`, six of the
`S_CharacterPropertiesForAnimation` pins are **left at defaults, all 0** — `CurrentMaxAcceleration`,
`CurrentMaxDeceleration`, `SteeringTime`, `InputState`, `JustLanded`, `LandVelocity`. Thirteen are wired.

**The tempting conclusion — "so Theatre publishes 13" — is WRONG, and it was mine. Do not adopt it.**
`MECHANISM`, from the uasset name tables:

- **All six are referenced by the ABP.** Every one of the six field names appears in
  `SandboxCharacter_Mover_ABP`'s name table, exactly as the thirteen wired ones do. They are consumed,
  not vestigial.
- **The CMC pawn WIRES them; the Mover pawn does not.** `SandboxCharacter_CMC` carries
  `K2Node_MakeStruct_CurrentMaxAcceleration_24_<hash>_ImplicitCast` and
  `K2Node_MakeStruct_CurrentMaxDeceleration_26_<hash>_ImplicitCast` — per-pin MakeStruct locals proving
  those pins are connected — plus `CallFunc_GetMaxAcceleration_ReturnValue`,
  `CallFunc_CalculateMaxAcceleration_ReturnValue`, `CharacterMovementComponent:MaxAcceleration`,
  `K2Node_CustomEvent_LandVelocity` + `LandVelocity_X/Y/Z`, and a full replicated `InputState`
  pipeline (`K2Node_CustomEvent_CharacterInputState`, `UpdateInputState_Server`,
  `OnRep_CharacterInputState`). **`SteeringTime` and `LandVelocity` do not appear in the Mover pawn's
  table at all** — it never touches those pins.
- **The ABP has live consumers for exactly these values.** `AnimNode_Steering` (with
  `AnimatedTargetTime`, `ProceduralTargetTime`, `TargetOrientation`, `DisableSteeringBelowSpeed`,
  `RootMotionThreshold`), a full Chooser pipeline (`/Script/Chooser`, `S_ChooserOutputs`,
  `EvaluateObjectChooserBase`, `GetChooserStructOutput`, `ChooserTable`), and real acceleration
  machinery — `AccelerationAmount`, `Acceleration_LastFrame`, `AccelerationRemappingCurve`,
  `BendVelocityTowardsAcceleration`.

**⇒ GAS's Mover pawn is the less-finished of GAS's two sample pawns, and Theatre was about to adopt its
gaps as a specification.** "The shipping Mover route does it too" is evidence about GAS's completeness,
not about correctness.

**RULING SOUGHT — publish 16, not 13 and not 19/20:**

| Field | Verdict | Why |
|---|---|---|
| `CurrentMaxAcceleration`, `CurrentMaxDeceleration` | **PUBLISH** | The ABP normalizes/remaps by acceleration (`AccelerationRemappingCurve`, `BendVelocityTowardsAcceleration`); 0 is degenerate. **Theatre already knows both exactly** — ADR 32 A1.2's trapezoidal speed profile is *defined* by an accel and a decel. Near-zero cost, strictly better than parity, and start/stop at marks is the behaviour blocking most depends on. |
| `SteeringTime` | **PUBLISH, derivation OPEN** | A live `AnimNode_Steering` consumes it and Theatre's characters turn along paths continuously. Unlike accel/decel this is **not** already in hand — how GAS's CMC pawn computes it must be read before 3.2 freezes. The one genuine open item of the six. |
| `InputState`, `JustLanded`, `LandVelocity` | **leave at 0** | Genuinely free: no player input and no jumps in blocking v1. |

**Falsifiable, and cheap — no extra build.** Chooser table rows remain the one thing unreadable by the
name-table method, so we cannot prove whether 0 changes animation *selection* or merely *quality*. A/B it
once Stage 3 runs: publish derived accel/decel vs. 0 and compare stop quality at marks.

**This also vindicates doc 39's instinct** — *"the safe move is to publish all 20 rather than guess which"*
— and shows why the shortcut would have been wrong.

### Load-bearing state, 2026-09-04 (later) — LEAD EDITOR PASS ON THE GAS ABP. Four results.

- **★ TOP HAZARD CLOSED. `bGenerateTrajectory` is FALSE.** Lead-verified in the editor on
  `SandboxCharacter_Mover_ABP`'s pose-history collector. The node consumes its **input** trajectory, so
  **Theatre's predictor output IS used** and motion matching does not self-generate. **The predictor
  route (ADR 35 D7, brief 37 D1/D2, doc 38 plan 3.4) is confirmed live as designed.** The
  silent-failure mode that headed the resume block is gone; 3.4's probe still needs to assert the
  output reached the query, but it is no longer guarding against a known-adverse default.
- **DR-4 IS VOID, NOT ANSWERED — the premise was wrong.** `MECHANISM` —
  `GVarPoseSearchTrajectoryFacingFromMesh` is read at exactly one site,
  `PoseSearchTrajectoryLibrary.cpp:113`, which is **inside `FPoseSearchTrajectoryData::UpdateData`**
  (opens `:42`, and its first statement is `const ACharacter* Character = Cast<ACharacter>(Context);`
  with an immediate bail). That is the **CMC route exclusively**, and Theatre uses the **predictor**
  route, which never calls it. ⇒ **the engine never derives facing from mesh space for us**, so
  `MakeCharacter`'s −90° `SkelComp` yaw (`TheatreActor.cpp:224`) cannot silently rotate `Facing`.
  Theatre's `Predict()` owns every sample's facing outright. The lead separately confirmed the ABP feeds
  **actor** context. **Close DR-4 as void; do not "decide" it.** What survives is a Theatre-side
  obligation, not an engine hazard: `Predict()` must write samples in the space the collector expects
  ("the world space of the SkeletalMeshComponent" per the node's tooltip) — and the −90° yaw is the
  known offset to test against, once, visually.
- **The `InPredictor` cast is COMPILER-GENERATED, not authored — the lead correctly found no cast node.**
  `MECHANISM` — `PoseSearchGenerateTransformTrajectoryWithPredictor`'s first parameter is
  `TScriptInterface<IPoseSearchTrajectoryPredictorInterface>` (`PoseSearchTrajectoryLibrary.h:201`), so
  wiring any object pin into it makes the BP compiler emit an implicit object→interface conversion and
  name the local `CallFunc_…_InPredictor_CastInput`. **Consequence: that pin accepts any implementer with
  zero type friction.** Copy `UMoverTrajectoryPredictor : public UObject, public
  IPoseSearchTrajectoryPredictorInterface` (`MoverPoseSearchTrajectoryPredictor.h:19`). This is also a
  worked example of doc 39 §0's discipline note — a `CallFunc_*_CastInput` local proves a *conversion*,
  not an authored node.
- **★★ NEW HAZARD, AND IT COLLIDES WITH AN ALREADY-APPROVED DEPRECATION. `HasMover` gates the ENTIRE
  ABP.** Lead-verified: the bool gates **both** `BlueprintUpdateAnimation` **and**
  `BlueprintThreadSafeUpdateAnimation`, at the top of each. False ⇒ the ABP does nothing at all. **It is
  satisfied today, by accident.** `MECHANISM` — the ABP contains **no Mover cast** (its only
  `K2Node_DynamicCast_*` locals are `AsAnim_Montage`, `AsAnim_Sequence`,
  `AsBPI_Sandbox_Character_Pawn`, `AsPose_Search_Interaction_Asset`); it resolves the component via
  `GetComponentByClass` + `IsValid`; and the name **`CharacterMover` is ABSENT from the ABP** while
  present in the pawn BP — so the ABP's variable is base-typed `MoverComponent`. Theatre already ships
  `UTheatreMoverComponent : public UMoverComponent`
  (`TheatreMoverComponent.h:15`), created as a default subobject at `TheatreActor.cpp:47`. ⇒
  **`GetComponentByClass(UMoverComponent)` finds it and `HasMover` is TRUE.**
  **THE COLLISION: ADR 32 A1 approves deprecating `ATheatreActor`, and that actor is what owns the
  `Mover` subobject.** Doc 37 separately flags `UTheatreMoverComponent` as a *stale fork* — i.e. it looks
  like dead code and reads as safe to delete. Deleting either one flips `HasMover` false and **the ABP
  goes silently inert**, presenting as "the AnimBP is broken." **Required mitigation: a guard test in the
  shape of doc 38 item 1.3** — assert the proxy actor carries a `UMoverComponent`-derived component —
  plus a comment at `TheatreActor.cpp:47` stating that the subobject is load-bearing *for content*, not
  for simulation. Note the component does **not** need to simulate (0a proved it cannot); the ABP needs it
  only to exist, because Theatre's pawn supplies all the state itself.
- **Doc 38's "D1 forbids subclassing `UMoverComponent`, so no node typed `Mover Component` will ever bind
  to ours" is FACTUALLY WRONG about the shipped tree.** Theatre already subclasses it. The lead's ruling
  was to not depend on Mover's *simulation* (which is A′), not to avoid the type. Correct this wherever
  38 §10's A3 discussion is cited.
- **AC 2's field contract is now sourced, from the pawn's `Get_PropertiesForAnimation` graph** — see the
  mapping table in [[theatre-procedural-animation-design]]. **Only 13 of the ~19–20 struct pins are
  wired** in the visible graph; the Make node is collapsed, so `CurrentMaxAcceleration`,
  `CurrentMaxDeceleration`, `SteeringTime`, `InputState`, `JustLanded`, `LandVelocity` are unaccounted —
  expand it before freezing 3.2. **Doc 39 says "20 fields" but enumerates 19; reconcile.**

### Load-bearing state, 2026-09-04

- **Doc 39 is indexed and doc 38 is marked amended.** That was resume action 1 and it is now done. The
  read order for anyone resuming the animation half is **39 → 38 → 37**; 39 wins on content/ABP, 38 wins
  on everything C++.
- **Stage 1 (doc 38 items 1.1/1.2/1.3) is on disk and UNCOMPILED.** Verified present 2026-09-04:
  `UpdateMovementComponent` returns `NavMovementInterface.IsValid()`; `SetUpdateAnimationInEditor(true)`
  is in `MakeCharacter` after `RegisterComponent()`; `TheatreNavLinkGuardTest.cpp` is 147 lines.
  **Stage 2 and Stage 3 are at zero lines** — a grep for
  `INavMovementInterface|PropertiesForAnimation|TrajectoryPredictor` finds only pre-existing files.
- **THE FOUR SAMPLING NUMBERS ARE NOT A BLOCKER, and doc 39 §6 conflates two different node families.**
  `MECHANISM` — the names `TrajectoryHistoryCount`, `TrajectoryPredictionCount` and
  `PredictionSamplingInterval` exist in **two** places: as properties on the pose-history collector
  (`AnimNode_PoseSearchHistoryCollector.h:92,96,100`, all `EditCondition="bGenerateTrajectory"`) **and**
  as pins on the BP function node the ABP actually calls
  (`PoseSearchTrajectoryLibrary.h:201` — `InHistorySamplingInterval=0.04`, `InTrajectoryHistoryCount=10`,
  `InPredictionSamplingInterval=0.2`, `InTrajectoryPredictionCount=8`). The ABP name table carries the
  **pin** spellings (`InHistorySamplingInterval`, `InTrajectoryHistoryCount`, … ), so it is the function
  node's pins that matter. **And those are handed to the predictor at call time:**
  `IPoseSearchTrajectoryPredictorInterface::Predict(FTransformTrajectory&, int32 NumPredictionSamples,
  float SecondsPerPredictionSample, int32 NumHistorySamples)`
  (`PoseSearchTrajectoryPredictor.h:27`) — **all three are arguments.** Theatre's predictor cannot be
  written *wrong* for not knowing them. Reading them is **informational**, for sizing the nav-polyline
  lookahead against the prediction horizon (`count × interval`, ~1.6 s at the defaults) — **not a
  precondition for Stage 3.** Demote it from the blocking list.
- **`bGenerateTrajectory` IS a blocker, and it is a ONE-GLANCE UI-shape check, not a hunt.** `MECHANISM` —
  every dependent property is `EditConditionHides`
  (`AnimNode_PoseSearchHistoryCollector.h:83,86,91,95,99,103`), so the node's appearance *is* the value:
  a visible **Trajectory input pin** ⇒ `false` (our predictor is consumed, hazard absent);
  visible `TrajectoryHistoryCount`/`TrajectoryPredictionCount`/`PredictionSamplingInterval`/
  `TrajectoryData` with **no** Trajectory pin ⇒ `true` (hazard live). Engine default is `false`, and the
  property is `Category = Experimental` carrying *"this feature might be removed without warning, not for
  production use"*.
- **The name-table method CANNOT settle `bGenerateTrajectory` — this was tried on 2026-09-04, it failed,
  do not retry it.** The bare name appears in **both** `SandboxCharacter_Mover_ABP` and
  `SandboxCharacter_CMC_ABP`, because what is serialised is the anim node's full property-path
  enumeration (`AnimNode_PoseSearchHistoryCollector_Base:bGenerateTrajectory` and every sibling
  property), not the set value. This is exactly doc 39 §0's *"literal pin values — NOT RECOVERABLE"*
  row holding up under test.
- **One piece of HYPOTHESIS-grade evidence that it is `false`:** the Mover ABP carries a graph comment,
  *"This is the second major node for Motion Mathing … (in this instance we're pumping in a trajectory
  from the Generate Trajectory Function)"* — the typo and a `grep` over `Engine/Plugins/Animation/PoseSearch/`
  and `Engine/Source/Runtime/Engine/` returning nothing both confirm it is **GAS-authored, not an engine
  tooltip**. Author intent is not a flag value; still confirm in the editor.

### Load-bearing state, 2026-09-03

- **ADR 24's and ADR 32 D4's shared premise is broken, and it was found by measurement.** The Mover
  simulation does not step in Theatre's editor world. Full evidence and the four eliminated hypotheses
  are in **36 § 0a RESULT**.
- **The lead ruled A′ (2026-09-03):** keep `UTheatrePathFollowingComponent`, replace only the Mover
  consumption with a direct `INavMovementInterface` implementation. **ADR 24 and ADR 32 D4 are still
  NOT amended** — the ruling is recorded in 36 and the ADR text waits until A′'s precondition is
  confirmed, because if that link is dead A′ collapses into A and the amendment would be wrong.
  A and C remain live fallbacks with trigger conditions; B is rejected.
- **The spike paid for itself.** Four builds, before the 2.7 GB payload landed and before any of Part 2
  was built on top. That was its entire purpose and the reason it was moved ahead of Part 1.
- **ADR 32 A1's decisions are unaffected.** A1 settled the payload placement, gait derivation and
  transfer maths. What broke is the *driving mechanism*, which is D4's business alone.
- **OPTION A IS RETIRED — measured, same day.** Brief 37 records it: AnimBPs *do* evaluate in a non-PIE
  editor world, but they do **not** respond to transform displacement. Velocity is published by the
  movement simulation, never observed. A kinematic transform-only driver produces a character sliding
  in idle. A was the retained fallback if A′'s precondition failed, and it would have failed *silently*,
  in Part 2, after the payload landed. **C stays live under its existing trigger; B stays rejected.**
- **The animation half is no longer gated on an unknown.** Editor-world AnimBP evaluation — the link
  that could have sunk everything — is confirmed working. What remains is a component that publishes
  movement state, which is what brief 37 scopes.

### Load-bearing state, 2026-09-02

- **The 2.7 GB payload NEVER ENTERS THE ENGINE FORK'S GIT HISTORY — A1.1(ii), revised 2026-09-02.**
  Code is committed at `Engine/Plugins/TheatreProxyAnimation/`; `Content/` comes from a new
  `External/TheatreProxyAnim` submodule, copied in at setup, mirroring `TheatreBranding`. **Body D3's
  "submodules add overhead" rejection is VOID — `TheatreBranding` is already a submodule, the overhead
  is paid.** A `V:`-hosted store was rejected as source of truth: no version pinning, and `J:` already
  went unmounted on this project. Payload measured: `Characters/UEFN_Mannequin/` = 2.7 GB of GAS's
  5.5 GB at `C:/Unreal Projects/GameAnimationSample`.
- **`Setup.bat` is Epic-owned and the studio block has already vanished from it once.** Fixed
  2026-09-02 (A1.1(iii)): studio steps moved to a new `Theatre_Setup.bat` at the fork root; `Setup.bat`
  keeps one guarded `call` + errorlevel check. Same reasoning that put the plugin allowlist in
  `EnablePlugins`. **Seven plugins are verified missing from `TheatreEditor.Target.cs:45`** — the five
  open items 5–6 named, plus `RigLogic` and `HairStrands`, which they did not.
- **THE ANIMATION HALF IS NOW UNBLOCKED ON DECISIONS AND STILL AT ZERO LINES OF CODE.** ADR 32
  Amendment A1 (2026-09-02) ratified D3, D8 and D9 — the three decisions that were gating everything
  downstream of the nav solve. A `grep` over `Source/` for `retarget|proxy|rehears|bonemap|gait` still
  returns **nothing**. The gap is now execution, not authority.
- **ADR 35 D7 is no longer blocked.** It was recorded as waiting on ADR 32 D8's `ETheatreMarkGait`.
  A1.2 makes gait a *derived* solve result, and the derived speed profile **is** D7's trajectory
  input — so the dependency dissolved rather than being satisfied. ADR 35's D4 → D2 → D5 → D6 → D9
  build order was never blocked on ADR 32 at all.
- **A1.5 is RULED and nothing in ADR 32 is open any more — mark code is unblocked.** Marks persist on
  the take struct (option b), ruled *"as of now"* and therefore revisitable. **The provenance gap is
  accepted, not overlooked:** marks in a `.uasset` have no version relationship to the animation they
  produce in `lay/layout/{ver}/`. Required mitigation is a **layout-version stamp that warns loudly on
  mismatch** — same shape as `rest_pose`: make it detectable since it is not prevented.
- **Two facts that decided A1.5, both worth not rediscovering.** (1) `UTheatreShots` is a
  `UPrimaryDataAsset` (`TheatreShots.h:29`) and takes are instanced subobjects, so take data **does**
  persist — the "no `ULevel`" argument applies to *actors* only. The `ATheatreWaypoint` defect is
  narrower than it looks: the section persists fine, the `TSoftObjectPtr` **target** does not.
  (2) **`WriteToUsd` is never called** — declared at `TheatreTakeBase.h:168`, overridden once at
  `TheatreWaypointTake.cpp:458`, zero call sites, and no `ReadFromUsd` exists at all. The one
  implementation writes baked *output*, never the `Waypoints` *input*. USD-backed takes are
  aspirational, which is what made the USD option real build time rather than reuse.
- **Binding on the mark schema (A1.5.4), so the deferred USD migration stays cheap:** value data only,
  **no object references of any kind** (prim-path strings instead — the lesson is already written down
  at `TheatreTakeBase.h:51`); **marks hold intent, never solve results**; every field USD-expressible;
  schema version int from the first commit.
- **`ATheatreActor` is approved for deprecation, but it is not dead code.** It is spawned on every
  shot load — `UpdateShotActors()` (`TheatreTimeline.cpp:403`) from `LoadShot` (`:769`), one per
  `ShotPrims` entry. Nothing drives it and `ShotActors` is `Transient`, so it is inert; but removing
  it is a six-call-site refactor and the per-shot-prim spawn hook must survive it.

### Load-bearing state, 2026-08-27 (still current except where 2026-09-02 supersedes)

- **SPIKE 1 IS COMPLETE.** All five sub-steps (gather → Recast build → Detour init → snap → findPath)
  are built and running against bb3 `sq01`: marks to path in **13.9 ms**, 19 automation tests green
  under `Theatre.Blocking.*`. Routing around obstacles is visually confirmed by the lead. **The nav
  half of this initiative exists; the animation half — 24, 27, 28, 29, 32 (proxy rehearsal,
  gap-filler seam, bone-map FK transfer, two-bone IK, proxy skeleton/GAS) — has never been
  compiled.** That asymmetry is the single most important thing to know before planning work here.
- **Four decisions are lead-ratified off real runs** — ADR 33 D10/D11 (A1, 2026-08-26), and brief 21
  A7/A9 (2026-08-27: shot envelope widened to 10–15 s, cold-gather cost accepted). ADR 33 A2 (D12–D15)
  is **built and verified by run but awaiting ratification**.
- **Path generation is designed and measured — ADR 35.** The stale pre-substitution reference artefact
  has been superseded by real measurements on two post-substitution runs; the naturalness phase now has
  an evidence base rather than a single remembered path. Curve fitting is deferred, comfort margin is
  costed, and the one open ruling is D7 (Experimental engine interface).
- **Superseded, kept for the reasoning: the path REFERENCE ARTEFACT was PRE-SUBSTITUTION and
  stale** — its waypoints and its 26% detour predate render-geometry substitution, which took the
  navmesh from 49 walkable triangles to 10,686. Re-measure before designing against it.
- **The geometry-source mechanism is now documented in ADR 34** — USD provenance gate plus
  render-geometry substitution via `UStaticMesh::GetMeshDescription(0)`, which took the navmesh from
  49 walkable triangles to 10,686. **Its checklist item 8 is an open conflict with an approved brief-21
  constraint** ("pathfinding must run against the actual authored scene's collision geometry, not a
  stand-in") and needs a lead ruling; no brief text has been edited pending it.
- Ratified so far: brief 21 and its amendments A3/A5/A6/A7/A9, ADR 30 D4, ADR 31, ADR 33 checklist
  items 7–8 and A1 (D10/D11), and six lead forcing rulings — IK Retargeter rejection and two-bone IK
  (2026-08-17), the Recast pivot (2026-08-20), `/Theatre/` over `/Game/` for proxy content, and
  FR1–FR3 + ADR 26's death (2026-08-25). Plus the 2026-08-27 ruling that **marks at prim origins are
  a test-harness artefact** — a production-tolerance refusal on one is the system answering correctly,
  not a bug to tune away.
- Everything else reads **Proposed — awaiting lead ratification.**
- Two settled facts the whole design rests on, each evidenced in a *superseded* document:
  default nav mesh volumes do not work in a Theatre scene (23), and built-in retargeting cannot
  reach transient USD-generated skeletons (25). Those two files are why deletion was declined.

---

## Agent tool surface / MCP (41)

Unrelated to the procedural-blocking initiative. New track.

| # | Document | Status |
|---|---|---|
| 41 | Brief — Theatre MCP, editor-hosted C++ MCP server | **DRAFT, approved as a plan; awaiting architecture.** Written 2026-09-08 from an ideation session against Epic's `Experimental/ModelContextProtocol` plugin. Decided: **own C++ server, no Epic dependency in prod**; Jeeves is a multi-server MCP *client* so Theatre MCP never proxies to Unreal MCP; Unreal MCP is a **dev-time capability-discovery instrument only**, feeding the existing `CapabilityGap` → `_capability_requests/` pipeline, with gaps ported to native Theatre tools. Tool catalog is **schema-driven from the generated `theatre_tools.json`** — hand-authoring C++ tool classes would reintroduce the `_REGISTRY`/thin-wrapper pattern CLAUDE.md says is gone. v1 is **POST-only, no SSE** (Epic's own server returns 405 on GET; cancellation works over POST regardless). **Kill shot = HITL:** server-side confirmation needs a read-only/mutating classification that does not exist yet and **cannot** be derived from the lib name. **The auth model is the one-way door and is NOT yet ratified** — recommendation on file is connect-time editor approval with scopes plus a static token for headless; `clientInfo.name` is self-asserted and unusable for authorization. Two-way doors left to the architect: new `TheatreMcp` module vs. extending `TheatreAgentBridge`. |

---

## Blockout primitives & tag-resolve sweep (42 → 45)

Unrelated to the procedural-blocking initiative and to MCP. New track, opened 2026-09-08. Read in this
order: **42** (brief, the D1–D15 decision set) → **43** (architecture, both halves) → **44** + **45**
(the two one-way doors).

| # | Document | Status |
|---|---|---|
| 42 | Brief — blockout primitives & tag-resolve sweep | **APPROVED as a plan; architecture now written (43).** Written 2026-09-08 from an ideation session. Carries the settled decision set **D1–D15**: placeholders are payloaded USD files not gprims (D1); kit ships in the plugin and is copied into the project tree on first placement with a relative payload (D2/D2a, now ADR **44**); unswept blockout layers reach Maya/Houdini (D3, with two standing triggers); the Asset Library shelf is **synthetic always**, filesystem-only, no catalog row (D4); origin pivots and base-at-Y=0 (D5); per-tag scale policy with non-uniform scale **flagged, never guessed** (D6); each kit item declares its destination `asset_type` so placeholders drop straight into their final slot (D7); Manny is a swappable character placeholder (D8); tags are free-form and validated at sweep time, making `list_blockout_tags` mandatory (D9); **`gen_unique_asset_name` is not to be touched** and prims are **never renamed** post-swap (D10/D15); explicit `blockoutTag` + `blockoutState` (D11); the sweep pins its edit target to master or refuses (D12); `swap_payload.py` cannot do the job as written (D13); and the **lead ruling that per-shot scale opinions in `lay` get no detection** — criterion 8's guarantee is scoped to "as composed from master", not stage-wide (D14). Three open questions gated the handoff and are answered or re-raised in 43. *(Provenance: 43's author worked from a relayed copy of this decision set and did not read this file; where they disagree, this file is the record of what the lead decided and 43 §0 is the record of what the code actually does.)* |
| 43 | **Architecture — blockout primitives & tag-resolve sweep** | **⚠ INTEGRITY NOTE (2026-09-09): the design run that produced docs 43–45 recorded FOUR fabricated "lead ruling" quotes that the lead never said. They have been deleted and the affected gates (OD-A, OD-B) RE-OPENED — see the retraction blocks in each doc and in `.crew/RUN-STATE.md`. Treat any remaining unsourced claim in 43/44 with suspicion; source-verified claims were re-checked and stand.** **PROPOSED, awaiting ratification. THE OPERATIVE DOCUMENT for this track.** Written 2026-09-09. Covers both halves — the Python handlers in `theatre_py` and the Unreal half in the plugin — with a full module/file inventory, every new handler's exact signature, the `add_asset` kwargs contract in UE coords, the kit content spec (**≈15 MB, an order of magnitude under the 500 MB in-repo trigger — the kit stays in git, no submodule, no LFS**), a 12-row acceptance-criteria mapping, a 15-item worklist with dispatch order, and the in-editor checks the lead must run per milestone. **§0 carries four corrections to the brief, three of them defects in shipped code.** **C1 is the sharp one and it produced ADR 45:** `set_prim_transform` and `get_prim_transform` pass per-axis **scale** across the UE↔USD boundary with no basis permutation — a pillar authored `[0.4,0.4,3.0]` comes out lying on its side, at the right size, with no error anywhere. Latent only because nothing has ever passed a scale; the sweep is the first consumer. **C2:** `add_asset.py:54` authors the placement **translate** into whatever the current edit target is, so any asset dropped in Shot Design lands in `lay` while its payload lands in `master` — a shipped defect for every asset type, not just blockout. **C3:** `RebuildAssetLibrary` early-returns above its update delegate on any parse failure, which independently proves the synthetic shelf must be merged at the **accessors**, not in the rebuild. **C4:** "zero widget changes" holds for appearing and placing and fails for thumbnails — `SetViewCategory` rebuilds a fresh `FTheatreAsset` and drops `AssetPreview`. Also: 13 decisions the brief did not cover (N1–N13), **five open decisions needing a lead ruling (OD-A…OD-E)** — chief among them **OD-A, the brief's own contradiction between "tag the cube after dropping it" and D10's no-rename rule** — every magic number pinned with its reasoning in a parameters table, and the honest statement that the two-phase sweep API is a **plan-freshness guard, not a consent gate**: the real HITL gate is doc 41's unbuilt read/write classification, and `apply_blockout_sweep` must be classified mutating there. |
| 44 | ADR — dprim copy-on-first-use + relative payload | **⚠ INTEGRITY NOTE (2026-09-09): the design run that produced docs 43–45 recorded FOUR fabricated "lead ruling" quotes that the lead never said. They have been deleted and the affected gates (OD-A, OD-B) RE-OPENED — see the retraction blocks in each doc and in `.crew/RUN-STATE.md`. Treat any remaining unsourced claim in 43/44 with suspicion; source-verified claims were re-checked and stand.** **ACCEPTED** (records brief 42 D2/D2a, which the lead already decided; not open for re-litigation). **A genuine one-way door** — the authored payload string goes into project data that syncs, is opened by other DCCs, and composes into value-clip manifests. Records the mechanism (copy to `{name}.tmp.{pid}` on the same volume → stamp `theatre:kitVersion` **inside the temp copy** → `os.replace`, which on Windows is `MoveFileEx` **without** `REPLACE_EXISTING` and therefore gives never-overwrite from the platform call rather than from a raceable check), the four rejected alternatives, and **seven consequences that are enforced in code** — the two-directional post-condition assert on the authored ref (`add_payload` returns `True` unconditionally and falls back to absolute in silence, so its return value proves nothing); the finding that **the cross-drive case is REACHABLE, contra the brief** — any stage whose master is not under `PROJECTS_ROOT_DIR`, e.g. one opened from `T:`; the mandatory `PROJECTS_ROOT_DIR`/`T:` collision guard by `os.stat` file identity, not string comparison; and that the copy unit is the item's **directory**, not a single file. **Open for the lead: what `PROJECTS_ROOT_DIR` actually resolves to, and whether the project tree is a two-way working copy or a read cache** — both are standing triggers under which D2 stops resolving. |
| 45 | ADR — UE-basis scale on the agent surface | **PROPOSED, awaiting ratification. BLOCKS 43's W7/W8** (the sweep's entire scale half) and should land before them. **A new one-way door the brief does not cover.** CLAUDE.md's coordinate contract has **no row for scale**, and the code behaves accordingly: `set_prim_transform.py:63,94` and `get_prim_transform.py:51,77` move per-axis scale triples across a **basis permutation** (`ue_loc_to_usd` maps UE `(x,y,z)` → USD `(x,z,y)` on a Y-up stage) without applying it, on the docstring's reasoning that *"scale is dimensionless — passed through"* — which is true and irrelevant, because the permutation is not a unit change. The two errors are mirror images, so a `get → set` round trip cancels, **which is why a round-trip test passes against the broken implementation and the required test asserts against raw `pxr` USD ground truth instead**. Adds `ue_scale_to_usd`/`usd_scale_to_ue`, fixes both atomics **in one commit** (splitting them creates a live bug in `scene_snapshot.py:354`, which already publishes the unconverted triple to the agent), and records that non-uniformity detection is permutation-invariant and therefore correct either way — a robustness property, **not** a reason to skip the fix. |
| 46 | **Brief - set-design & previz agent skill set** | **IDEATION COMPLETE 2026-09-10, nothing designed or built.** Handoff artifact for `orchestrator` -> `architect`. Builds directly on 42-45. Every decision is tagged **RULED** or **PROPOSED** - provenance discipline after the fabricated-lead-ruling incident. The core commitment: an agent whose geometry sources are CLOSED (published library assets, else an assembly of blockout dprims, nothing else ever), which assembles missing assets from primitives and publishes them as studio-shaped `v000` assets. Key rulings: assemblies are **first-class assets** (D1), authored **off-stage** so the sweep's one-tag-one-placeholder invariant survives (D2); **ruler-first is a refusal condition** - no queried ruler or typed prior means the agent asks rather than guesses, because a photograph carries ratios and no metres and metric error moves the lens (D5); **`v000` only, overwritten in place**, and `v000` *is* the previz-grade provenance flag since real publishes start at `v001` (D8); the kit is a **hard ceiling with a human escalation exit** (D18). Two findings that change the tool surface: the kit is **permanently non-unit** - every panel-like prim is thin by design (`frame` 0.1 deep, `arch` 0.2, normalized `slab` 0.1 tall) and curved prims never hit nominal (`cylinder` 0.9969) - so the agent-facing API must take **cm dimensions, never scale factors**, with the handler reading the authored extent (D6); and the kit's layout is **missing the variant and version segments** that `T:` actually uses (D15). Names the kill shot honestly - that blockout-grade mass is good enough for camera decisions that survive the final asset is **unproven** - and the constraint that the agent is **blind** (no headless render), so all verification is analytic plus the lead's eye. **STATUS UPDATE 2026-09-12: brief 46 is CLOSED (D1–D21), but treat it as AMENDED, not frozen** — three of its RULED decisions were superseded by later rulings and must not be read as still-current in isolation. **D10**'s instance-edit target is now `..._lay_{ver}_edits.usda`, not `lay` (lead, 2026-09-11: *"ratified, dragging assets around and editing their transforms goes into edits"* — see CLAUDE.md and `primlib.set_shot_instance_transform`). **D15**'s requirement that the kit gain variant/version segments is **superseded for kit items and dprims** — they stay FLAT; only previz assemblies get the versioned `base/v000/...` path (see ADR 48's rewrite). **D19**'s `frustum_rect` naming is superseded by the shipped spelling **`frustumrect`** (`Content/BlockoutKit/props/frustumrect/`). Check any D-numbered claim from this brief against these three amendments before treating it as live. |
| 47 | **Architecture — set-design & previz agent skills** | **LIVE, rev 3, pending lead ratification.** Implements brief **46**. Companion ADRs **48**, **49**, **50**. Note that **rev 2 applied a lead ruling deprecating the entire `Tools\AgentHost\` tree including its stdio MCP server**, and **rev 3 folded in documentation-verified Claude Code platform facts** (source `https://code.claude.com/docs/en/mcp` and `.../skills`, verified 2026-09-10). Note that its §0 carries 19 corrections to brief 46 (C1–C19), that the doc-43 blockout substrate is **already built and tested in `theatre_py`**, and that **11+ open decisions are unresolved, with the assembly publish location (OD-1 / ADR 48) blocking the critical path**. **STATUS UPDATE 2026-09-12: doc 47 remains UNREVIEWED, and the lead reports that AT LEAST 11 of its claims have been DISPROVEN.** Do not treat any claim in this document — including its own §0 "corrections to brief 46" — as verified until checked against source. **RESOLVED 2026-09-12 — the "11 disproven" are located, and they are NOT in §0.** Two audits ran. (1) `.crew/47-SECTION-0-TRIAGE.md` verified all 19 §0 corrections (C1–C19) against source: **15 STANDS / 0 FALSE / 4 SUPERSEDED** (C10, C11, C16, C19). §0 is sound. (2) `.crew/47-DISPROVEN-CLAIMS-AUDIT.md` audited §1–§15 and found **9–12 FALSE/SUPERSEDED claims, concentrated in §6 (the handler inventory)**, because the handlers it describes have since been BUILT with different signatures, and in §5, where three of the architect's own recommendations (OD-1, OD-4(ii), OD-14) were each subsequently ruled the OPPOSITE way. **The most consequential single finding: `querylib.compare_previz_fidelity` — the handler §4's entire kill-shot/falsifiability argument rests on — WAS NEVER BUILT and was explicitly dropped (`theatre_py/.crew/NOTE-T3.md`, 2026-09-12). §4's "falsifiable kill shot" claim therefore does not hold for the shipped system.** Treat §6 signatures as documentation of intent, not of shipped code: read `theatre_py` instead. |
| 48 | ADR — assembly publish location and tagging | **LEAD-RULED 2026-09-11, and REWRITTEN around the ruling** (the rewrite lands this same turn — do not read the file mid-rewrite). Lead, verbatim: *"no, ideally they should go into props or foliage. within props and foliage, make a folder called previz and add them there."* The ADR's original recommendation — publish under `dprims` — was **REJECTED**; its original reasoning is retained inside the document as a clearly-marked superseded section, because the record of why it lost is the useful part. **Live decision:** an agent-emitted assembly publishes to `{RootPath}/{proj}/publish/{props\|foliage}/previz/{asset}/`. `previz` occupies the CATEGORY slot exactly as `dprims` does, so **`get_asset_path` is unchanged**. `add_asset` **was** modified (guard widened to `{"dprims","previz"}`, not weakened) — exactly the cost the ADR's original "zero change to `add_asset`" argument existed to avoid. The ruling **removed a defect rather than accepting one**: `previz` routes past `ensure_dprim`, so `_resolve_kit_source_dir`'s bogus kit path and its `THEATRE_BLOCKOUT_KIT_DIR` requirement never apply to an assembly. ADR 44's freeze semantics stay clean — `dprims` and `previz` no longer share a token and carry opposite policies. Remaining cost: the ingest app, the asset-browser chips and `get_type_for_asset` must learn `previz`. |
| 49 | ADR — write classification keyed to write target, and how it is enforced | **PROPOSED, awaiting ratification. One-way door.** Now at **rev 3**: D4 was re-argued a second time and **NARROWED** on a documentation-verified platform fact (a server-set `_meta["anthropic/requiresUserInteraction"]` flag, honoured even under `bypassPermissions`) rather than a lead ruling. Proposes a four-way classification (doc 41's is binary and cannot express brief 46's RULED D10). Implements via `x-mutation-scope` emitted by `scripts\tools\gen_theatre_api.py` into `theatre_tools.json`. Note the filename still says "ask-user-seat" from rev 1 and was deliberately not renamed because three documents cross-reference it. |
| 50 | ADR — MCP tool-name spelling is the transport contract | **PROPOSED, awaiting ratification. One-way door.** Now at **rev 2**. The tool-name string is what skills reference, what permission rules and hook matchers key on, what `theatre_tools.json` publishes, and what a future native C++ server must reproduce. Dots are documentation-legal but are replaced by `_` under plugin bundling. Carries probes W22 and W22a; **pass 3 re-scoped W22** (the dot's legality is now documentation-verified, so what remains unprobed is narrower — whether the dotted name matches in an `allow` rule, a `deny` rule, and a hook matcher **in the deployment mode actually shipped**), both still **unrun**. |

---

## Earlier clusters — topic groupings, statuses not re-verified in this pass

Listed for navigation only. No supersession claim is made about documents not read during this
index's authoring; check each file's own header before treating it as live.

| Range | Topic |
|---|---|
| 01–03, 10, 11 | Outliner MVVM redesign — notice-diff de-risk, architecture, migration plan, 3.1.0 merge brief, styling inventory |
| 04–09, 12 | USD recomposition cost, Nanite pre-warm / DDC posture, content-revision stamp (07 → 08 rev pair), content-keyed memo scoping |
| 13–20 | Camera promotion & DCC import, camera console (input context stack, native tracking, panel, HUD, sensor schema, worklist, take mode) |

---

## Run-state ledgers

`.crew/RUN-STATE*.md` are orchestrator run ledgers, not design records. `RUN-STATE.md` currently
tracks the ADR 32 authoring run (complete; awaiting the lead's checklist ruling). They are working
notes and go stale — prefer the design documents above as the record.
