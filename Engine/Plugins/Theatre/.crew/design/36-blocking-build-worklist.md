# 36 — Procedural blocking: build worklist (Parts 0–3)

**Status: LIVE.** Created 2026-09-02 from the lead's three-part split, restructured on three findings.
This is a worklist, not a design record — the decisions live in briefs/ADRs 21–35 and ADR 32 A1. Where
this file and an ADR disagree, **the ADR wins**.

**Standing constraint: the lead owns ALL builds and visual QA. Agents never compile, not even to check.**

---

## The lead's split, and the three seams that moved

Original: **(1)** migrate GAS data into a new plugin → **(2)** animate a character on the nav path →
**(3)** transfer onto the USD character and payload it in. The shape is right — content foundation,
rehearsal, bake. Three things were in the wrong order:

1. **Part 1 committed 2.7 GB permanently before the audit that says how much is needed.** Resolved two
   ways: A1.1(ii) moves the payload to a submodule (so it never enters engine history at all), and the
   dependency audit moves to Part 0 (so the submodule carries an audited subset, not a blind 2.7 GB).
2. **Part 2 hid the largest unproven assumption.** ADR 32 D4 — polyline `FNavigationPath` through
   `RequestMove` — has **zero production mileage anywhere in the engine**, and D4 itself says so. It is
   testable *today* against shipped code with no GAS content at all. Learning it fails after the
   payload lands is the bad outcome. → **Part 0a.**
3. **The capture-space fix was in Part 3; it belongs to Part 2.** A1.3(c) moves capture to
   `RTS_ParentBoneSpace` at `TheatreWaypointTake.cpp:257` — that is rehearsal-recorder code. Landing it
   in Part 3 means Part 3 starts on world-space data and is wrong from frame one.

Two smaller: Part 3 merged a novel, silently-wrong-output half with a routine half (split into 3a/3b),
and **marks were not in the split at all** — deliberately deferred to Part 2's tail, since
`Theatre.NavProbe` already supplies paths and Part 2 needs no authoring UI to prove the mechanism.

---

## Part 0 — audit + spike. No content moved, no 2.7 GB committed.

| # | Item | Owner | State |
|---|---|---|---|
| 0a | **Polyline drive spike.** `Theatre.NavDrive`. | agent writes / lead builds | ✅ **COMPLETE 2026-09-03 — result below. Blocks Part 2 pending a lead decision.** |
| 0b | **Asset dependency audit** on `Characters/UEFN_Mannequin/` — which of the 7 missing plugins and which `PSD_*` tiers are actually reachable. | lead (editor reference viewer) | not started |

**0a must honour all six of D4's hard requirements** — each is a silent-failure mode, not a style
preference:
1. `Base = nullptr` passed explicitly (`BasedPosition.cpp:51-58` silently nulls/zeroes otherwise).
2. Bare `FNavigationPath` — never `FNavMeshPath` (empty `PathCorridor` flips `IsOnPath()` to always-false)
   and never `FMetaNavMeshPath` (requires a live `ANavigationData`).
3. **Validate before `RequestMove`.** An invalid path does not fail — it parks in
   `EPathFollowingStatus::Waiting` (`:450-462`), i.e. a silent hang that looks like "the character just
   stands there." `IsValid()` needs `PathPoints.Num() > 1`; reject a single-point polyline loudly.
4. Never set `CustomNavLinkId` — it is the sole reachability condition for unguarded `NavSys` derefs
   at `:930-943` / `:959-964`.
5. No `DestinationActor`; keep `FAIMoveRequest(GoalLocation)`. The goal-actor deref is
   `UpdatePathSegment` at `PathFollowingComponent.cpp:1053-1058`.
6. **Swap `UNavWalkingMode` → `UWalkingMode`** at `TheatreMoverComponent.cpp:19`. Not yet applied in
   shipped code. `UNavWalkingMode::GetNavData()` calls `World->GetNavigationSystem()`; with no NavSys
   its `BehaviorOffNavMesh` default sets `MoveRecord.SetDeltaSeconds(0.0f)` and the actor stands still
   forever with no error.

> **Requirement 6 is why the spike cannot skip it.** Without the swap the actor does not move, the
> spike reports "D4 does not work," and that verdict is **a false negative on the exact question the
> spike exists to answer.** Apply the swap as part of 0a, or the result is uninterpretable.

**Instrument the spike with files and logs, not viewport observation.** ADR 33 D7 already established
that no navmesh debug-render path is confirmed working in `Theatre.exe`. Log `EPathFollowingStatus`
transitions, the `OnRequestFinished` result, and per-tick actor location; dump the traversed positions
alongside the existing gather/navmesh/path OBJ triple in `Saved/TheatreNav/`.

### 0a as written (2026-09-02) — files and shape

| File | Change |
|---|---|
| `Private/Blocking/TheatreNavDrive.{h,cpp}` | **NEW.** The spike. |
| `Private/Blocking/TheatreNavHarness.cpp` | +1 include, +1 `StashSolvedPath` call in `RunNavProbe`'s success branch. |
| `Private/Theatre.cpp`, `Public/Theatre.h` | Registers `Theatre.NavDrive` and `Theatre.NavDrive.Abort`. |
| `Private/Components/TheatreMoverComponent.cpp` | **`UNavWalkingMode` → `UWalkingMode`** (D4 req 6). |

**Two commands, not one, deliberately.** `Theatre.NavProbe` stashes its solved path; `Theatre.NavDrive`
consumes exactly that. A NavDrive that re-solved could diverge from the probe on any CVar, and a
movement failure would then be ambiguous between "the path is different" and "the driving is broken" —
the one thing this spike must answer unambiguously.

**Agent params are read from the solve's CVars, not the actor's constructor.** `ATheatreActor`
hard-codes `AgentRadius=50 / AgentHeight=50 / AgentStepHeight=20` (`TheatreActor.cpp:32-34`), and
`AgentHeight=50` is wrong by ~3x for a biped (ADR 32 D6). Driving a differently-sized agent than the
corridor was eroded for would produce clipping or a refusal that then gets blamed on D4. Overridden in
the spike; the real fix is D6's delete-the-literals.

**The command prints a one-line D4 VERDICT** — `NOT DRIVEN` / `PARTIAL` / `DRIVEN` — and on `NOT DRIVEN`
it names the two known non-D4 causes of that exact symptom so the result is not misread.

### 0a RESULT (2026-09-03, four build cycles) — the Mover simulation does not run here

Every run: `status=Moving`, then `EPathFollowingResult::Blocked` after ~4.4s, **0.00cm travelled**,
268 identical position samples.

| Link | Verified state |
|---|---|
| Nav path solve | ✅ 2 waypoints, 541cm, snap 3.7/0.0cm |
| Polyline `FNavigationPath` | ✅ built, `IsValid=true`, `Base=nullptr` |
| `UTheatrePathFollowingComponent` | ✅ **registered, TICKING, accepted the request, ran its FSM, block-detected correctly** |
| Liaison registration + `BeginPlay` | ✅ `owner=NavDriveProbe_0 outer=Mover registered=1 foundMoverComp=Mover netMode=0` |
| **Mover simulation stepping** | ❌ **NEVER** — `OnPreSimulationTick` never fires |
| `OnProduceInput` | ❌ never called |

**Finding: `UMoverStandaloneLiaisonComponent`'s simulation does not step in a non-PIE editor world**,
despite clean registration, clean `BeginPlay` and all init preconditions holding. **ADR 24 ("in-world
simulator, no PIE") and ADR 32 D4 both assumed it would.**

**Do not overstate it.** `UTheatrePathFollowingComponent` *worked* — ticked, accepted a bare polyline,
drove its FSM, returned a correct verdict. **D4's actual mechanism is UNTESTED, not refuted.** Only
Mover's viability here is refuted. That distinction is what makes A′ possible.

#### Four hypotheses eliminated — each cost a build, do not re-run

All were static engine-source reads. This is precisely the failure mode the project already documented
("instrument before hypothesising"), repeated four times.

1. `UNavWalkingMode` → `UWalkingMode` — applied, no change. **Keep it** (D4 req 6 is still correct).
2. `bTickInEditor` unset — `ExecuteTickHelper` (`Actor.h:4886`) ORs in
   `MyOwner->ShouldTickIfViewportsOnly()`, which `ATheatreActor` overrides to true
   (`TheatreActor.h:66`). Gate was always open. Same reason the liaison's hard-coded
   `/*bTickInEditor=*/ false` at `MoverStandaloneLiaison.cpp:528/555/583` is satisfied anyway.
3. Liaison Outered to the Mover component — `OwnerPrivate = GetTypedOuter<AActor>()`
   (`ActorComponent.cpp:545`) walks the chain. Census confirms it is reachable from the actor.
4. `BeginPlay` not dispatched in a non-PIE world — `DispatchBeginPlay` has no world-type gate
   (`Actor.cpp:4749`); the spike calls it and the probe confirms it ran.

#### LEAD RULING 2026-09-03: **A′**. A and C stay live as fallbacks.

**A′ — CHOSEN.** Keep `UTheatrePathFollowingComponent`; replace only the Mover consumption with a
minimal Theatre `INavMovementInterface` component that applies motion directly. Preserves ADR 32 D4's
ratified mechanism (polyline `FNavigationPath` through `RequestMove`) and keeps the one component in
the chain proven to work in an editor world.

> **A′ RESTS ON ONE UNPROBED LINK — confirm it before writing anything.** Does PathFollowing actually
> reach `UNavMoverComponent` (`RequestPathMove` / `RequestDirectMove`)? Every probe placed so far sits
> *downstream* of the Mover break, so this was never observed. A cheap probe on that call is the
> precondition for the entire option. **This is step 1 of A′, not an afterthought.**

**Fallbacks are retained deliberately, each with the trigger that makes it correct.** A′ was chosen on
an unverified premise; recording only the winner would leave the next reader with nothing when that
premise fails, and the four eliminated hypotheses above show what rediscovery costs here.

| Option | Trigger that makes it the right call |
|---|---|
| ~~**A**~~ — ~~drop PathFollowing too; interpolate along the polyline from the A1.2 derived speed profile~~ | **RETIRED 2026-09-03 (late) BY MEASUREMENT — do not fall back to it.** GAS AnimBPs *do* evaluate in a non-PIE editor world (`bUpdateAnimationInEditor`), but **sustained transform displacement never engages a walk cycle** — the pose settles to idle while the actor is still moving. Velocity is *published by the movement simulation*, never derived from observed transform deltas, so a transform-only driver yields a character **sliding along the path in idle**. Its stated upside ("loses only physics and ground conforming, which blocking arguably does not need") was wrong: it also loses the movement state the AnimBP reads. **What survives:** the 60 Hz editor ticker is still proven and is the right fallback *tick source*. What does not survive is "just write the transform." See brief **37** D2 and D9. |
| **C** — fork the liaison to force its three custom tick functions to run | **Something later in the animation half genuinely needs Mover** — physics response, ground conforming, or GAS movement modes driving motion matching in a way a direct driver cannot reproduce. Precedent exists (the `!IsPreviewWorld()` fork D10 calls load-bearing) but it is unbounded engine-resync debt. **Do not enter speculatively.** |
| **B** — accept PIE | **Never.** Rejected, not deferred: contradicts ADR 24 outright, and Theatre opens a USD stage with no ULevel. |

#### Spike assets — reusable under any option, none obsolete

`Theatre.NavDrive` / `Theatre.NavDrive.Abort`; path stashed from `Theatre.NavProbe` rather than
re-solved; `D4 VERDICT` partition table; traced-vs-planned OBJ dump; probes `[OnProduceInput]`,
`[PreSimTick]`, `[Liaison::BeginPlay]`, component census; `Theatre.Nav.DriveChainTrace` (defaults to 1
while this is open). The verdict logic and instrumentation apply to any driving mechanism.

**Exit criteria — MET.** D4 answered with evidence. The byte count for Part 1 still needs 0b.

---

## Part 1 — plugin + payload

1. Create `Engine/Plugins/TheatreProxyAnimation/` — **code + content** plugin (A1.1), module depends on
   `Theatre`, never the reverse.
2. Create the `External/TheatreProxyAnim` submodule + `tools/apply_proxy_anim.ps1`, mirroring
   `TheatreBranding` / `apply_branding.ps1`. Carries the **0b-audited subset**, not a blind 2.7 GB.
3. Wire step 2 of `Theatre_Setup.bat` (placeholder comment already in place). ✅ *`Theatre_Setup.bat`
   itself is DONE — A1.1(iii).*
4. **Gitignore `Engine/Plugins/TheatreProxyAnimation/Content/`.**
5. Add whatever 0b requires to `EnablePlugins` in
   `Engine/Source/Programs/TheatreEditor/Source/TheatreEditor.Target.cs:45`. **Seven candidates are
   verified absent** (none is `EnabledByDefault`, so `bAllowEnginePluginsEnabledByDefault=true` does not
   rescue them): `AnimationLocomotionLibrary`, `AnimationLayering`, `Locomotor`, `CurveExpression`,
   `GameplayInteractions` — the five ADR 32 open items 5–6 named — **plus `RigLogic` and `HairStrands`,
   which it did not.** Confirmed already present: `MovieSceneAnimMixer`, `DrawDebugLibrary`,
   `PoseSearch`, `Chooser`, `Mover`, `ChaosMover`, `MotionWarping`, `SmartObjects`, `NetworkPrediction`,
   `AnimationWarping`. *This closes the target-side half of open items 5–6; the asset-dependency half is
   0b.*
6. Create `Engine/Plugins/Theatre/Config/DefaultTheatre.ini` — **none exists today** (ADR 32 open item
   7), so every D7 proxy setting is unset at runtime.
7. **Verify deliberately that building with `Content/` absent fails LOUDLY**, not as an empty cook.

**Exit criteria.** Proxy spawns with a working AnimBP in `Theatre.exe`.

---

## Part 2 — rehearsal

1. `UWalkingMode` swap (if not already done in 0a) + `PlayerInputState` wiring into `OnProduceInput`
   (D5/D10). `PlayerInputState` exists at `TheatreActor.h:111-112` and is never read.
2. ADR 35 build order: **D4 → D2 → D5 → D6 → D9**. D2's push direction is **SEARCHED, not derived** —
   every waypoint sits at 0.0 cm clearance so the analytic normal is degenerate; getting this wrong
   makes clearance *worse* as margin rises (measured +207% length). **D1 (no curve fitting) and D8 (no
   lateral variance) are deliberate non-work in v1.**
3. **Gait/speed solver (A1.2)** — derived, on the **post-comfort-margin** length. Peak speed off a
   trapezoidal profile, not the mean. Infeasible → reported verdict, never clamped. `Speed` derived,
   `Stance` authored (v1: `Normal` only, crouch deferred), plus an explicit override.
4. ADR 35 **D7** hybrid predictor (`IPoseSearchTrajectoryPredictorInterface`, `Experimental` in 5.8 —
   dependency already accepted). **No longer blocked**: A1.2 makes the speed profile derived, and that
   profile *is* D7's trajectory input.
5. **`RTS_ParentBoneSpace` capture fix** at `TheatreWaypointTake.cpp:257` — **exit criterion, not
   optional.** Also: A1.3(c) withdrew ADR 28 D3 step 1's "no new position field" simplification, which
   depended on world-space capture.
6. **Marks, at the tail:** `FTheatreMarkSection` per A1.5 — on the take struct, struct defined in
   `Theatre`, **required layout-version drift stamp**, and A1.5.4's four constraints (value data only /
   no object refs; intent only, never solve results; USD-expressible fields; schema version int).

**Exit criteria.** Character walks a solved path at a derived gait; capture is in the right space.

---

## Part 3a — transfer (the risky half)

Split from 3b deliberately: this half is novel and silently-wrong-output-prone, and merging it with
routine USD work lets it hide.

1. **Write the multiplication-order unit test FIRST** (A1.3(b)): rest 90° about X, current 90° about Y,
   assert the hand-computed result. The test is the pin, not the comment. Convention is column-vector /
   rightmost-first; UE's `operator*` reverses, and inside USD `GfMatrix4d` is row-vector while `GfQuat`
   is Hamilton — three chances to be wrong, all of which compile.
2. Bone-map JSON utility + `rest_pose` field. **Both skeletons are A-pose (confirmed), so
   delta-from-rest is exact for this pairing** — which *raises* the test's importance, since a wrong
   order now yields subtly wrong animation rather than an obvious explosion.
3. Delta-from-rest FK transfer (ADR 28 D1 as amended). **Orient-constrain down the chain,
   parent-constrain at the root ONLY** — the utility must not expose per-joint translation constraints.
4. Two-bone analytic IK correction (ADR 29).

## Part 3b — USD landing (the routine half)

Author to the lay layer, payload, manifest — per the existing skel-binding split (master owns static
binding, lay is payload-only, scene_clips is pure ClipsAPI) and the mandatory manifest filtering.
Largely existing machinery.

---

## Open, carried

- ADR 32 body open items **2** (the D4 spike — Part 0a *is* this), **5–6** (asset half, Part 0b),
  **7** (no `Config/`, Part 1.6), **8** (`.crew/orgbrain/` absent — infrastructure drift), **9**
  (inherited ADR 30 items).
- ADR 35's four measurement gaps, chiefly **no production walk-and-talk probe pair** (~1500–2500 cm,
  both marks on open navmesh, a real obstacle on the straight line) — D2 should be tuned on it, and the
  cost curve between the 788 cm and 8919 cm regimes is interpolated until it exists.
