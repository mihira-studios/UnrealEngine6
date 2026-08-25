# RUN-STATE — ADR 32: GAS adoption + proxy-skeleton + driving-mechanism synthesis

Orchestrator run ledger. Tier: HARD. Rewritten after each completed step.
Last updated: 2026-08-24 (session 2, after API-limit kill of session 1) — STEP 4 partially redone by
orchestrator directly; GAS content sweep re-dispatched. Steps 1-3 findings RECONCILED (see
"SESSION-2 RECONCILIATION" at the bottom — one step-2 finding was overturned).
Target repo: C:\dev\UnrealEngine\Engine\Plugins\Theatre | Engine = UE 5.8.0 | Branch Theatre-3.2.0
Task: write new ADR(s) formalizing three post-ADR-30 decisions: (1) proxy skeleton = UEFN_Mannequin,
(2) narrow GAS migration scope, (3) driving-mechanism synthesis. Plus amend ADR 25/28 for the skeleton decision.

## Numbering
**Next free ADR number is 32, NOT 31.** `.crew/design/31-ADR-launcher-owned-splash.md` already exists
(Accepted 2026-08-21). The task brief said "next is 31" — wrong.

## Phase status
| # | Step | Owner | Status |
|---|---|---|---|
| 1 | Read ADR 21-30 design record; locate every "Manny" site | orchestrator | **DONE** |
| 2 | Verify Theatre-side source claims (proxy actor, Mover, PathFollowing, settings) | orchestrator | **DONE** |
| 3 | Verify UE engine AI/PathFollowing/StateTree plumbing | subagent (sonnet) | **DONE** |
| 4 | Verify GAS content, plugin allowlist, .uplugin dep tree | subagent (sonnet), REDISPATCHED session 2 | **DONE** |
| 4b | Re-verify step-2 Theatre-side claims by direct source read | orchestrator | **DONE** — see reconciliation |
| 5 | Author ADR 32 + ADR 25/28 amendments | subagent (architect, opus) | IN FLIGHT |

## VERIFIED FINDINGS — Theatre side (orchestrator, direct source reads)

1. **`UTheatrePathFollowingComponent` ALREADY EXISTS.**
   `Source/Theatre/Public/Components/TheatrePathFollowingComponent.h:14` — `UPathFollowingComponent`
   subclass whose entire body overrides `UpdateMovementComponent` to
   `SetNavMovementInterface(Actor->FindComponentByInterface<INavMovementInterface>())`
   (`Private/Components/TheatrePathFollowingComponent.cpp:7-15`). It already solves
   PathFollowingComponent <-> Mover binding. Neither ADR 30 nor the task brief mentions it.

2. **`TheatreWaypointTake.cpp:287` already calls `PathFollowComp->RequestMove(MoveRequest, OutPath)`**
   with an EXTERNALLY SUPPLIED `FNavPathSharedPtr`. Completion via `OnRequestFinished` lambda
   (`:265`), per-frame bone capture via `OnTheatreTimeChanged` (`:237-262`). Today `OutPath` comes from
   `NavSys->FindPathSync` (`:224`); with no NavSys, `OutPath` stays invalid and the call silently
   does nothing. Substituting Theatre's corridor polyline replaces ONE variable.

3. **`ATheatreActor` already carries the full component set.** `Public/Actors/TheatreActor.h:51`
   — `: AActor, INavAgentInterface, IMoverInputProducerInterface`. Constructor
   (`Private/Actors/TheatreActor.cpp:18-37`) creates `UBoxComponent` Collider (root),
   `UTheatreMoverComponent`, `UNavMoverComponent`, `UTheatrePathFollowingComponent`.

4. **ADR 30 D5 IS FACTUALLY WRONG about agent parameters.** D5 says agentRadius/agentHeight come from
   "the rehearsal proxy's capsule component ... never invented." There is NO capsule — the proxy roots
   on a `UBoxComponent`. And `TheatreActor.cpp:32-34` HARD-CODES
   `NavAgentProps.AgentRadius = 50; AgentHeight = 50; AgentStepHeight = 20`.
   `AgentHeight = 50` for a biped is wrong by ~3x vs `BaseEngine.ini`'s 144. These feed ADR 30's
   corridor-erosion math (`W - agentRadius - 2*cs`, `W_MIN = agentRadius + 4*cs`) and Recast's
   `walkableHeight` directly => silently-wrong walkable geometry. MUST be corrected in ADR 32.

5. **`UTheatreMoverComponent` registers exactly ONE mode and its FSM registration is COMMENTED OUT.**
   `Private/Components/TheatreMoverComponent.cpp:19` — `MovementModes.Add(DefaultModeNames::Walking,
   CreateDefaultSubobject<UNavWalkingMode>(...))` (still `UNavWalkingMode`, ADR 30's required swap to
   `UWalkingMode` NOT yet applied). Lines 62-63, 76, 83, 91-92: `ModeFSM->ClearAllMovementModes()`,
   `RegisterMovementMode`, `RegisterGlobalTransition`, `SetDefaultMode`, `QueueNextMode` are ALL
   commented out. No `Falling` mode registered anywhere.
   => GAS's `Content/Blueprints/MovementModes/` folder HAS NO WORKING LANDING SITE today. The
   folder-as-a-unit decision is fine; its prerequisite is unrecorded.

6. **`ATheatreActor::PlayerInputState` is the pre-existing analogue of GAS's `Set_CharacterInputState`,
   and it is UNWIRED.** `TheatreActor.h:111-112` exposes `FPlayerInputState` with
   `bWantsToSprint/bWantsToWalk/bWantsToStrafe/bWantsToAim/bWantsToCrouch` (`:21-40`). But
   `OnProduceInput` (`TheatreActor.cpp:91-157`) NEVER reads it — hard-codes
   `ControlRotation = FRotator::ZeroRotator` (`:97`), `SuggestedMovementMode = NAME_None` (`:152`),
   `bOrientRotationToMovement = true` (`:134`). `TheatreActor.cpp:196` has a commented-out
   `//if (PlayerInputState.bWantsToJump)`.
   => This unwired field, NOT an AIController, is the actual missing link for driving GAS's
   Chooser/Motion-Matching gait selection.

7. **`OnProduceInput` already consumes nav-movement output.** `TheatreActor.cpp:103-106` —
   `NavMoverComponent->ConsumeNavMovementData(CachedMoveInputIntent, CachedMoveInputVelocity)`,
   then favors velocity over intent (`:110-118`). This is the far end of
   `UNavMoverComponent::RequestDirectMove`/`RequestPathMove`. The loop is already closed.

8. **`SimulationAnimBlueprintClass` is a single global config property and cannot serve two skeletons.**
   `Public/TheatreStageSettings.h:41-42` — `UPROPERTY(EditAnywhere, Config, Category = Simulation)
   TSubclassOf<UAnimInstance> SimulationAnimBlueprintClass;`. Consumed at
   `TheatreActor.cpp:177` in `MakeCharacter`. `TheatreWaypointTake.cpp:165` calls
   `MakeCharacter(SkelComp->GetSkeletalMeshAsset())` with the PRODUCTION character's mesh.
   AnimBPs are skeleton-bound, so one global pointer cannot serve both a `UEFN_Mannequin`-bound GAS ABP
   and a production skeleton. `UTheatreStageSettings` also has NO proxy-skeletal-mesh property at all.
   The plugin ships no `Config/` directory, so this property is unset by default.

9. **`MakeCharacter` hard-codes a per-skeleton forward-axis correction.**
   `TheatreActor.cpp:176` — `SkelComp->SetRelativeRotation(FRotator(0.0f, -90.0f, 0.0f))`. Cannot be
   correct for both a Maya-convention production rig and `UEFN_Mannequin`.

10. **Today's shipped simulator is NOT a proxy at all** — `TheatreWaypointTake.cpp:165` simulates on the
    PRODUCTION character's own skeletal mesh, needing zero retarget. Adopting a distinct proxy skeleton
    is what makes ADR 28/29's retarget hop necessary in the first place.

11. **MIGRATION DESTINATION: GAS content must land in `/Theatre/`, NOT `/Game/`.**
    `TheatreStageSettings.h:30-37` documents that the standalone shell REPOINTS the `/Game` mount to
    `<PackagesRoot>/<MVL_PROJECT>/Content` per show, and plugin code hardcodes `/Game/sequences/...`
    (`TheatreTimeline.cpp:442-443, 603`). `/Game` is per-show DATA, not shared tooling.
    `Theatre.uplugin:13` has `"CanContainContent": true` and `Content/` already holds
    `MvlVCamHUD.uasset` + `MvlVCamActor.uasset`, so `/Theatre/...` is a live, precedented mount.
    Item 2's migration scope never addressed this.

12. **`FTheatreMarkSection` (ADR 22 §3.1) carries no gait/stance and no acceptance-radius field.**
    Fields are `MarkLocation`, `DesiredFacing`, `ActionId`, `TargetPrimPath` + solve results. GAS's
    Motion Matching needs a gait/stance intent per leg. Schema gap.

## VERIFIED FINDINGS — the "Manny" question

13. **CORRECTION TO THE TASK BRIEF: ADR 25/28 never flag "which skeleton Manny actually is" as an open
    item.** ADR 25's two named open items were (a) IKRig `.uplugin` allowlist membership and
    (b) `FIKRetargetProcessor` execution-path reachability — BOTH declared moot by ADR 28's
    Verification section. A grep of all of `.crew/design/21`-`30` for
    `Manny|manny|Quinn|proxy_rig|SK_Mannequin|SKM_` shows the proxy skeleton's identity is
    NEVER named, NEVER flagged and NEVER questioned anywhere. It is an unstated assumption, not a
    tracked open item.

14. **ADR 28 D1's mechanism DOES implicitly assume something about "Manny" that fails for
    `UEFN_Mannequin`. This is the load-bearing item-1 finding.** D1 specifies a BARE per-frame local
    rotation copy with NO rest-basis alignment term. That is only correct if proxy and production joint
    local frames agree. They do not:
    - `C:\dev\python\theatre_py\python\querylib\get_prim_basis_vectors.py:76-79` still HARD-CODES
      non-camera prims to the Maya rig convention (`forward=+Y, right=-X, up=+Z`), with the ratifying
      memory note stating a `+X`-forward UE game rig must be fixed IN THE ASSET — impossible for an
      Epic-authored skeleton whose Motion Matching data is bound to it.
    - `TheatreActor.cpp:176`'s hard-coded `-90` yaw (finding 9).
    ADR 29 D3 step 4 already half-concedes this ("joint local rotation axis convention ... differs by
    rig/DCC export") but D1 has no matching term.
    PROPOSED FIX (needs lead ratification, do NOT apply silently): delta-from-rest transfer,
    `local_char[j][t] = rest_char[j] * (rest_proxy[j]^-1 * local_proxy[j][t])`.
    Honest limit: exact only when both rest poses are the same semantic pose (A-pose vs T-pose
    difference is absorbed as deviation-from-own-rest, which is usually but not always what is wanted).
    - Mitigating fact, state fairly: the proxy never becomes a USD prim, so
      `get_prim_basis_vectors` is never called on it. The conflict is confined to the UE-side
      proxy->production rotation transfer, not to the USD basis tool.

## VERIFIED FINDINGS — engine side (subagent, cross-checked by orchestrator)

15. **The engine already ships a polyline path constructor. CONFIRMED by orchestrator directly.**
    `Engine/Source/Runtime/NavigationSystem/Public/NavigationData.h:86` —
    `NAVIGATIONSYSTEM_API FNavigationPath(const TArray<FVector>& Points, AActor* Base = NULL);`
    Impl `Private/NavigationPath.cpp:43-68`; calls `MarkReady()` at `:58`; fills
    `PathPoints[i] = FNavPathPoint(*BasedPoint)` at `:66`.
    `IsValid()` (`NavigationData.h:94-96`) = `bIsReady && PathPoints.Num() > 1 && bUpToDate`.
    **`NavigationDataUsed` is never consulted** => zero `ANavigationData` needed. Exact fit for
    ADR 30 D7's `straight` waypoint polyline.

16. **Pass `Base = nullptr` explicitly. Verified trap.** `FBasedPosition::Set`
    (`Engine/Private/BasedPosition.cpp:49-73`): with a null base, `Position = InPosition` (`:71`) and
    `operator*` returns `Position` (`:46`) — an exact identity round-trip. With a NON-null base, `:58`
    SILENTLY DROPS the base if the base actor's root component is `EComponentMobility::Static`, and
    `:51-56` silently drops the base for any point that `IsNearlyZero()` — producing a partially-based
    path. Passing the USD stage actor would also make waypoints move with it.

17. **`UPathFollowingComponent::RequestMove` has zero `UNavigationSystemV1` references** and genuinely
    advances through every waypoint. `SetMoveSegment` (`PathFollowingComponent.cpp:897-969`) sets
    `MoveSegmentStartIndex`/`MoveSegmentEndIndex`; `UpdatePathSegment:1079` calls
    `SetNextMoveSegment()` on `HasReachedCurrentTarget()`. N points => N-1 sequential segments.
    `UpdateMovementComponent` (`:1496-1519`) uses
    `FindComponentByInterface<INavMovementInterface>()` — any implementer qualifies, no
    `UCharacterMovementComponent` required. `UNavMoverComponent` (Mover plugin,
    `DefaultMovementSet/NavMoverComponent.h:27`) implements it.

18. **`AAIController::MoveTo` is UNCONDITIONALLY dead without a nav system**, even with pathfinding
    disabled: `AIController.cpp:845-848` calls `NavSys->GetAbstractNavData()` on the
    `IsUsingPathfinding()==false` branch. `OutPath` is write-only, not an injection point.
    `AAIController::RequestMove` (`AIController.cpp:786-795`) is a clean thin pass-through with zero
    NavSys refs — but Theatre does not need it, since `UTheatrePathFollowingComponent` lives on the
    actor directly.

19. **No engine-provided "follow a supplied path" StateTree task exists.** `FStateTreeMoveToTask`
    (`GameplayStateTree`, `StateTreeMoveToTask.cpp:107`) is goal-only, unconditionally sets
    `SetUsePathfinding(true)`, and routes through `UAITask_MoveTo` -> the dead `MoveTo` chain
    (`AITask_MoveTo.cpp:154`). `UStateTreeAIComponent`
    (`Components/StateTreeAIComponent.h:16-23`) requires an `AAIController` but has no nav-system
    runtime coupling. `TArray<FVector>` IS a legal bound property type (`FStateTreePropertyRef`,
    `StateTreePropertyRef.h:100-134`).
    => Adopting GAS's StateTree pattern requires writing a custom task from scratch AND adding an
    AIController + StateTreeAIComponent, to re-implement a state machine Theatre already has in
    `UTheatreBlockingTake`'s ordered mark sections.

20. **Degradation of a hand-built path — silent, not crashing.** `IsOnPath()`
    (`PathFollowingComponent.cpp:1536-1554`) returns unconditionally `true` for a bare
    `FNavigationPath`. `GetRemainingPathCost()` (`:1706-1717`) always returns 0.
    `MoveSegmentStartRef`/`EndRef` are always `INVALID_NAVNODEREF`, so repath-resume falls back to a
    position heuristic (`:860-882`).
    **Prefer bare `FNavigationPath` over `FNavMeshPath`** — `FNavMeshPath`'s empty `PathCorridor`
    flips `IsOnPath()`'s degradation from benign-always-true to silently-always-false.
    `FMetaNavMeshPath` requires a live `ANavigationData` by construction — unusable here.

21. **Two real unguarded null-derefs, both dodgeable by construction.**
    (a) `SetMoveSegment:930-943` and `:959-964` deref `NavSys` unchecked, reachable ONLY if a path
    point's `CustomNavLinkId != FNavLinkId::Invalid`. `FNavPathPoint`'s default ctor leaves it Invalid
    => dead code for Theatre. Never set `CustomNavLinkId`.
    (b) **LOCATION CORRECTION vs ADR 30 open item 1**: the goal-actor deref is NOT in
    `HasReachedDestination`. It is `UpdatePathSegment:1053-1058`, dereferencing `MyNavData`
    (`PathFollowingComponent.h:462`) guarded only by `bMoveToGoalClampedToNavigation && NavigationFilter`.
    Reachable only with a live `DestinationActor`. Theatre's existing call uses
    `FAIMoveRequest(GoalLocation)` with no actor => dodged.

22. **ZERO production mileage.** Whole-engine grep for `MakeShareable(new FNavigationPath` /
    `MakeShared<FNavigationPath` / `MakeShared<FNavMeshPath` returns exactly ONE hit
    (`RecastNavMesh.cpp:2497`, Recast's own raycast path, not the polyline ctor). **No engine code has
    ever exercised the polyline constructor against `UPathFollowingComponent`.** Mechanically legal,
    unproven in practice. Must be flagged as a live spike, not asserted as working.

23. **Silent-hang trap.** `RequestMove:450-462`: an invalid path does NOT hard-fail; the component parks
    in `EPathFollowingStatus::Waiting` until `WaitingForPathTimer`/`OnWaitingPathTimeout` fires. Use the
    polyline ctor (self-`MarkReady()`s) or call `MarkReady()` explicitly.

24. **`RequestDirectMove` vs `RequestPathMove` semantics.**
    `RequestDirectMove(FVector MoveVelocity, bool bForceMaxSpeed)` = world-space velocity, cm/s,
    magnitude is speed. `RequestPathMove(FVector MoveInput)` = direction, normalized internally.
    Which fires is gated by `NavMovementInterface->UseAccelerationForPathFollowing()` inside
    `FollowPathSegment` (`PathFollowingComponent.cpp:1129-1159`).

## ORCHESTRATOR POSITION going into step 5 (subject to GAS findings)
REJECT adopting GAS's `AIC_NPC_SmartObject` AIController+StateTree as the driving structure. Take from
GAS only the CONTENT (skeleton, Motion Matching data, ABP, MovementModes) plus the PROOF that a
no-live-player pawn is drivable via an input-state interface. Drive it through Theatre's already-shipped
`UTheatrePathFollowingComponent::RequestMove(MoveRequest, MakeShared<FNavigationPath>(polyline, nullptr))`,
and wire `ATheatreActor::PlayerInputState` into `OnProduceInput` for gait/stance.

---

## SESSION-2 RECONCILIATION (orchestrator, direct source reads, 2026-08-24)

Session 1 was killed by an API session limit. Per the ledger's own discipline, every step-2 finding
relied on heavily was re-read from source. Result: **10 of 11 confirmed, 1 OVERTURNED.**

### CONFIRMED verbatim (re-read this session)
- Finding 1 — `UTheatrePathFollowingComponent` exists; its whole body is the `SetNavMovementInterface`
  override (`TheatrePathFollowingComponent.cpp:7-15`). Confirmed.
- Finding 2 — `TheatreWaypointTake.cpp:287` `PathFollowComp->RequestMove(MoveRequest, OutPath)`, with
  `OutPath` from `NavSys->FindPathSync` at `:224` inside an `if (NavSys)` guard at `:222`. Confirmed.
  **NEW:** `:176` fetches the component via `GetComponentByClass<UTheatrePathFollowingComponent>()`,
  which resolves the header's ambiguity — `TheatreActor.h:129` types the member as base
  `UPathFollowingComponent`, but `TheatreActor.cpp:36` constructs a `UTheatrePathFollowingComponent`.
- Finding 3 — `TheatreActor.cpp:24-36`: `UBoxComponent` Collider as root, `UTheatreMoverComponent`,
  `UNavMoverComponent`, `UTheatrePathFollowingComponent`. Confirmed.
- Finding 4 — `TheatreActor.cpp:32-34` hard-codes `AgentRadius=50; AgentHeight=50; AgentStepHeight=20`.
  No capsule anywhere. Confirmed. **See "AGENT-PARAM BLAST RADIUS" below — sharpened, and one
  hypothesised consequence was tested and DISPROVED.**
- Finding 6 — `FPlayerInputState` at `TheatreActor.h:21-40` (5 bools), field at `:111-112`,
  `BlueprintReadWrite/EditAnywhere`. `OnProduceInput` (`TheatreActor.cpp:91-157`) never reads it;
  `ControlRotation = FRotator::ZeroRotator` at `:97`, `SuggestedMovementMode = NAME_None` at `:152`,
  local `bool bOrientRotationToMovement = true` at `:134`. Confirmed exactly.
- Finding 7 — `TheatreActor.cpp:103-106` `ConsumeNavMovementData`, velocity-favoured at `:110-118`.
  Confirmed. The loop is closed.
- Finding 8 — `TheatreStageSettings.h:41-42` single global `SimulationAnimBlueprintClass`; no
  proxy-mesh property; `UCLASS(Config=Theatre, DefaultConfig)`. Confirmed.
- Finding 9 — hard-coded `-90` yaw in `MakeCharacter`. Confirmed (session 1 cited `:176`).
- Finding 10 — `TheatreWaypointTake.cpp:165` `MakeCharacter(SkelComp->GetSkeletalMeshAsset())` on the
  PRODUCTION mesh. Confirmed. Today's simulator is not a proxy.
- Finding 12 — `FTheatreMarkSection` (ADR 22 §3.1, lines 266-301) fields are `MarkLocation`,
  `DesiredFacing`, `ActionId`, `TargetPrimPath` + `bSolved`/`bUsedAlternative`/`ResolvedLocation`/
  `Rationale`. No gait/stance, no acceptance radius. Confirmed.
- Finding 13 — ADR 25's only two named open items are IKRig `.uplugin` allowlist membership
  (`25-...md:42-43`) and `FIKRetargetProcessor` execution-path reachability (`:44-48`); ADR 28's
  Verification section (`:56-58`) declares both moot. "Which skeleton is Manny" is named NOWHERE.
  Confirmed — it is an unstated assumption, not a tracked open item.

### OVERTURNED — finding 5 was WRONG on its conclusion
Session 1 concluded "GAS's `MovementModes/` folder HAS NO WORKING LANDING SITE today." **False.**
- The *facts* in finding 5 hold: `TheatreMoverComponent.cpp:19` registers exactly one mode, still
  `UNavWalkingMode` (ADR 30's required `UWalkingMode` swap NOT applied), and lines 44-46, 61-63, 76,
  83, 91-92, 116 are commented out (including the `ModeFSM = NewObject<...>` construction itself
  at `:61`, and `CreateDefaultInputAndState` at `:116`).
- The *inference* does not. In UE 5.8 mode registration **moved off `ModeFSM`**:
  `UMoverComponent::InitializeComponent` (`MoverComponent.cpp:115-162`) contains NO FSM setup and no
  `RegisterMovementMode` at all. Registration now happens in the backend liaison:
  `MoverStandaloneLiaison.cpp:139` creates the `UKinematicActorSimulation`, `:145` calls
  `MoverComp->SetSimulation`, and **`:152-158` iterates `MoverComp->MovementModes` and registers
  every non-null entry**, with `:160-166` doing the same for `MoverComp->Transitions`.
- `UTheatreMoverLiaisonComponent` is a bare, behaviour-free subclass of
  `UMoverStandaloneLiaisonComponent` (`TheatreMoverLiaisonComponent.h:15`, `.cpp:10-14` sets only
  tick flags). So Theatre inherits that registration loop **unchanged**.
- Therefore the commented-out `ModeFSM->...` block is **vestigial pre-5.8 API**, not a disabled
  feature. Commenting it out was correct. The real reason `UTheatreMoverComponent` forks
  `InitializeComponent` at all is the gate swap at `:35`: the parent gates on
  `MyWorld->IsGameWorld()` (`MoverComponent.cpp:123`), which is false in an editor world, so the
  liaison would never spawn; Theatre's fork gates on `!MyWorld->IsPreviewWorld()` instead.
- **Corrected conclusion:** a landing site for GAS movement-mode blueprints EXISTS and works —
  add them to `UTheatreMoverComponent::MovementModes` and the stock liaison registers them
  automatically. The genuine prerequisites are narrower: (a) apply ADR 30's `UNavWalkingMode` →
  `UWalkingMode` swap at `:19`; (b) no `Falling` mode is registered anywhere; (c) `MovementModes` is
  populated only from the C++ constructor today, so exposing it to config/Blueprint is the actual
  wiring work.

### AGENT-PARAM BLAST RADIUS — finding 4, sharpened, with one disproof
Attacked the hypothesis that `AgentHeight=50` corrupts the foot-level Z convention ADR 30 open
item 2 pinned. **It does not — hypothesis DISPROVED:**
- `UNavMoverComponent::GetFeetLocation()` (`NavMoverComponent.cpp:137-148`) returns
  `UpdatedComponent->GetComponentLocation() - FVector(0,0,UpdatedComponent->Bounds.BoxExtent.Z)` —
  it reads the **box's real bounds**, never `NavAgentProps`. `TheatreWaypointTake.cpp:171` sets that
  extent from the USD actor's own bounds, so feet-Z is per-character correct.
- `ATheatreActor::GetMoveGoalReachTest` (`TheatreActor.cpp:79-84`) calls
  `AActor::GetSimpleCollisionCylinder` → `RootComponent->CalcBoundingCylinder`
  (`Actor.cpp:2176-2186`) — also the real box, not `NavAgentProps`. And it is unreachable anyway:
  Theatre uses `FAIMoveRequest(GoalLocation)` (`TheatreWaypointTake.cpp:179`), location-based, no
  goal actor.

**Where the hard-coded values DO bite — verified, three sites:**
1. **ADR 30's corridor-erosion math.** `W - agentRadius - 2*cs` and `W_MIN = agentRadius + 4*cs`
   (ADR 30 D5). ADR 30's own table computes with `agentRadius=34` (the `BaseEngine.ini` value) and
   quotes "328 cm usable per side"; at Theatre's actual `50` it is 312 cm. Small, but the ADR's
   arithmetic is stated against a number the code does not use.
2. **Recast `walkableHeight`/`walkableRadius`.** New code per ADR 30 D1 will derive
   `walkableHeight = ceil(agentHeight/ch) = ceil(50/10) = 5` cells instead of `ceil(144/10) = 15`.
   That marks 50 cm of clearance as walkable for a ~180 cm biped — a character routed under a 60 cm
   overhang, silently, with a clean build. This is the real severity of `AgentHeight=50`.
3. **NEW, not in session 1 — `UPathFollowingComponent`'s destination tolerance.**
   `PathFollowingComponent.cpp:705` — `MyDefaultAcceptanceRadius = NavAgentProps.AgentRadius * 0.1f`.
   `:136` — `MinAgentRadiusPct = 1.1f`. `:1262` applies it to the final reach test when
   `bReachTestIncludesAgentRadius`. So the effective mark-arrival tolerance is roughly
   `AcceptanceRadius + AgentRadius * 1.1` ≈ `5 + 55 = 60 cm` at `AgentRadius=50`, versus ≈42 cm at a
   correct 34. **A director's mark counts as "hit" from up to ~60 cm away** — which is precisely the
   acceptance-radius schema gap finding 12 names, arriving from the engine side.

### NEW — ADR 30 open item 1 is REVERSED by finding 1/2, and this must be said explicitly
ADR 30 open item 1 (`30-...md:872-880`) proposes "a **minimal replacement driver**, smaller than
resurrecting `UPathFollowingComponent`/`AIModule` at all" — a new Theatre class owning the polyline
plus a current-index, calling `UNavMoverComponent::RequestDirectMove()` each tick. Findings 1 and 2
show that driver would **reimplement shipped code**: `UTheatrePathFollowingComponent` already binds
`INavMovementInterface`, and `TheatreWaypointTake.cpp:287` already calls `RequestMove` with an
externally-supplied path and already handles completion via `OnRequestFinished`. ADR 32 must record
this as an explicit **reversal of ADR 30 open item 1's proposed direction**, not a silent divergence.

### NEW — ADR 28 D2/D3 do NOT mitigate a joint-local-basis mismatch (sharpens finding 14)
Finding 14 is right that ADR 28 D1 lacks a rest-basis alignment term, and re-reading ADR 28 makes the
severity precise: D2 rescales the **root translation delta** only (`28-...md:170-200`), and D3 applies
a **translation-only nudge** on `char_parent_joint`, explicitly leaving the contact joint's
orientation untouched (`:252-254`). Neither stage touches joint *orientation* anywhere. A local-frame
basis mismatch is a constant rotational offset on every joint every frame, so it passes through D2 and
D3 completely uncorrected. D1's missing term is not partially covered by the later stages — it is
entirely uncovered.

### ORG BRAIN
`.crew/orgbrain/` does not exist in this repo — `orgbrain.query` is unrunnable (equivalent to exit 3,
no cache). Both hard-tier items that would have escalated (ADR 28 D1's semantic change; the
`UEFN_Mannequin` pipeline contract) already carry a direct lead ruling in session 2's task
instructions, so nothing was escalated. Flagging the absent cache as infrastructure drift.

## Next action
Await the re-dispatched GAS content sweep (step 4), then author `.crew/design/32-*.md` + ADR 25/28
amendments (step 5). Step 5 must carry: the corrected agent-param design, the ADR 30 open-item-1
reversal, the corrected finding-5 landing-site position, the `/Theatre/` migration destination, the
`SimulationAnimBlueprintClass` two-skeleton split, the per-skeleton yaw-convention design, the mark
schema's gait + acceptance-radius gap, and the ADR 28 D1 delta-from-rest fix flagged as
awaiting-ratification.

---

## STEP 4 FINDINGS — GAS content + plugin dependency sweep (subagent, cross-checked)

GAS located at `C:\Unreal Projects\GameAnimationSample\GameAnimationSample.uproject`.
**GAS is Blueprint-only** — no `Source/`, no C++ modules, no project-level `Plugins/` dir.

### Proxy skeleton — D1 is grounded in a real asset
- `Content\Characters\UEFN_Mannequin\Meshes\SK_UEFN_Mannequin.uasset` (skeleton) +
  `SKM_UEFN_Mannequin.uasset` (mesh). **Present on disk.**
- **Naming hazard:** GAS ALSO ships `SK_Mannequin` (UE5_Mannequins, the actual Manny/Quinn skeleton,
  with `SKM_Manny`/`SKM_Manny_Simple`/`SKM_Quinn`/`SKM_Quinn_Simple`) and `SK_UE4_Mannequin`.
  So the nickname "Manny" used throughout ADR 22/24/25/28/29/30 is actively misleading — the chosen
  proxy is NOT the asset literally named Manny. ADR 32 D1 must say this explicitly.
- `Content\Characters\UEFN_Mannequin\Rigs\ABP_UEFN_Mannequin_PostProcess.uasset`.

### The migration payload is 2.73 GB, not 1.8 MB — this reframes the destination decision
- `Animations\MotionMatchingData\` = **1.80 MB**: 6 `CHT_PoseSearchDatabases*` chooser tables, a
  `Channels\` folder (`PSC_DistanceToTraversalObject`, `PSC_Traversal_Head`, `PSC_Traversal_Pos`),
  and `Databases\` with ~150 `PSD_*` PoseSearchDatabase assets.
- **But the parent `Animations\` folder is 2,728.72 MB (~2.73 GB) across 2345 files.** The PSD
  databases are indices — worthless without that source animation library. Whole GAS `Content\` is
  5.44 GB.
- Theatre's plugin `Content/` today holds exactly TWO uassets (`MvlVCamHUD`, `MvlVCamActor`).
- => The earlier `/Theatre/` vs `/Game/` ruling settled the MOUNT but not IN-REPO vs SIBLING-PLUGIN.
  Committing 2.73 GB of binary uassets into the plugin every dev clones is a separate, effectively
  irreversible (git history) decision. **Escalated into ADR 32 D3 as its primary unratified item**,
  with a recommended default of a content-only sibling plugin (`TheatreProxyAnimation`).

### ABP selection
- Main ABPs live in `Content\Blueprints\`, NOT under the character folder:
  **`SandboxCharacter_Mover_ABP.uasset`** (the Mover variant — the one Theatre needs) and
  `SandboxCharacter_CMC_ABP.uasset` (CharacterMovementComponent variant — NOT relevant, Theatre
  drives `UTheatreMoverComponent`).

### MovementModes — the folder exists and is richer than expected
`Content\Blueprints\MovementModes\`: `BP_MovementMode_Walking`, `BP_MovementMode_Falling`,
`BP_MovementMode_Ragdoll`, `BP_MovementMode_Slide`, `B_MovementMode_Flying`,
`BP_MovementTransition_FromSlide`, `BP_MovementTransition_ToSlide`. The `Falling` mode directly
closes the gap ADR 30 open item 1 noted — as CONTENT, not C++.

### The AIController/StateTree structure — REJECT is CONFIRMED, now on 5 grounds
- `Content\Blueprints\AI\AIC_NPC_SmartObject.uasset` exists; `Content\Blueprints\AI\StateTree\` holds
  `ST_NPC_SandboxCharacter_Patrol_Subtree`, `ST_NPC_SandboxCharacter_SmartObject`,
  `ST_Player_SandboxCharacter_SmartObject`, `S_SmartObjectPayload`, and `TasksAndConditions\`.
- `STT_SetCharacterInputState.uasset` strings: `NativeParentClass =
  /Script/StateTreeModule.StateTreeTaskBlueprintBase`, display name "Try Set Character Input State",
  calling `Set_CharacterInputState` on the **Blueprint interface `BPI_SandboxCharacter_Pawn`**.
  GAS's chain is StateTree task -> BP interface -> pawn. Theatre's `PlayerInputState` UPROPERTY is
  the same DESTINATION with none of the transport. **What GAS proves is that a pawn with no live
  player is drivable via an input-state struct consumed by the anim graph. That proof is what we
  take; the transport we do not.**
- **NEW ground 4 (plugin cost asymmetry, measured):** `TheatreEditor.Target.cs:45-80` `EnablePlugins`
  ALREADY contains `PoseSearch`, `Chooser`, `MotionWarping`, `AnimationWarping`, `SmartObjects`
  (alongside `Mover`, `MoverAnimNext`, `MoverExamples`, `ChaosMover`). It does NOT contain
  `AnimationLocomotionLibrary`, `StateTree`, `GameplayStateTree`, `GameplayInteractions`, `Locomotor`,
  `AnimationLayering`, `DeformerGraph`. So the content path costs ZERO new host-target plugins; the
  StateTree path costs 2-3.
- **NEW ground 5:** GAS's own `.uproject` does NOT list `StateTree`/`GameplayStateTree` despite
  `STT_SetCharacterInputState` deriving from `StateTreeModule` — they arrive transitively via
  `SmartObjects`/`GameplayInteractions`. So the true plugin set for the StateTree path is not even
  knowable from GAS's manifest. Do not trust a `.uproject` Plugins array as a dependency picture.

### Plugin/dependency truth
- `Theatre.uplugin` deps: `USDCore`, `USDImporter`, `PythonScriptPlugin`, `Mover`,
  `VirtualCameraCore`, `RemoteSession`, `LiveLink`. 10 modules, all `Type: Editor`.
- **`Mover.uplugin`'s own Plugins array = `NetworkPrediction, MotionWarping, PoseSearch, Water,
  ChaosVD`** — so Theatre ALREADY transitively pulls in `PoseSearch` through its existing `Mover`
  dependency. `Chooser` does NOT arrive this way, and chooser tables are how GAS selects databases.
- No Theatre module directly depends on `PoseSearch`, `Chooser`, `AnimationLocomotionLibrary`,
  `StateTreeModule`, or `GameplayStateTreeModule`. `AIModule` and `NavigationSystem` ARE direct deps
  (`Theatre.Build.cs:29` public, `:55-66` private; `TheatreEditor.Build.cs:62-64`) — which also kills
  ADR 30 open item 1's "avoid AIModule" rationale: it is already there.
- `TheatreEditor.Target.cs:20` `Type = TargetType.Editor` (confirms the memory note — Editor target
  despite living under `Source/Programs/`). `:34` `bAllowEnginePluginsEnabledByDefault = true`.
  No `DisablePlugins`, no `ProgramAllowList`.
  `TheatreEditor.uproject:9` `"DisableEnginePluginsByDefault": true` — consistent with memory.
- `IKRig.uplugin` is `EnabledByDefault: **True**` => ADR 25's open item (a) was doubly moot.
- **ARCHITECTURAL GAP (ADR 32 D11):** the Motion Matching surface is force-enabled by the HOST
  TARGET, not declared in `Theatre.uplugin`. `MyProject.uproject` loads `Theatre` but enables neither
  `PoseSearch` nor `Chooser`. So MM content works in Theatre.exe and silently would not elsewhere.
- `Engine\Plugins\Theatre\Config` — **NOT FOUND**. Confirms `SimulationAnimBlueprintClass` ships
  unset, and every ADR 32 D7 default needs a new `Config/DefaultTheatre.ini`.
- Other hosts loading Theatre: `C:\deployments\packages\TheatreProjects\{bb3,gen63,gen63a}`,
  `C:\Unreal Projects\MyProject`.

### New Theatre-side facts from the sweep
- `MakeCharacter` also adds a `UMotionWarpingComponent` (not just the skeletal mesh) — Theatre
  already has MotionWarping wired at the actor level, and `MotionWarping` is already a
  `Theatre.Build.cs` private dep and already in the host target's EnablePlugins.
- `ATheatreActor::OnMovementModeChanged` (`TheatreActor.cpp:180-205`) handles only Walking<->Falling
  and ONLY to trigger foley/landing sounds. No animation or gameplay logic depends on it, so new GAS
  modes (Ragdoll/Slide/Flying) will register and run but fire no foley — cosmetic, not blocking.

### SECOND CONFIRMATION that ledger finding 5's conclusion was wrong
The step-4 subagent independently repeated the same wrong inference ("the FSM is stubbed out,
therefore GAS's `BP_MovementMode_*` blueprints cannot be dropped in"). It is wrong for the reason
recorded in the SESSION-2 RECONCILIATION section above, and the linchpin was then verified directly:
- `KinematicActorSimulation.cpp:22-47` — `Init()` creates its OWN `ModeFSM` at `:27`, calls
  `RegisterMovementModes` at `:30`, `RegisterGlobalTransitions` at `:31`, and
  `ModeFSM->SetDefaultMode`/`QueueNextMode` at `:38-39`. `:225-247` iterates the mode map.
- `MoverComponent.h:208-209` — `MovementModes` is `UPROPERTY(EditAnywhere, BlueprintReadOnly,
  Instanced, meta=(FullyExpand=true))`; `:216-217` — `Transitions` is `UPROPERTY(EditAnywhere,
  BlueprintReadWrite, Instanced)`.
=> Every call Theatre commented out is performed by the SIMULATION, seeded from
`MoverComp->MovementModes` by the stock liaison. GAS's Blueprint modes can be assigned with ZERO C++
change to the registration path. **Two independent agents got this wrong; the correction is verified
twice over and is recorded in ADR 32 D10 specifically so it does not become a phantom blocker.**
Real prerequisites are only: the `UNavWalkingMode`->`UWalkingMode` swap at
`TheatreMoverComponent.cpp:19`; exposing `MovementModes` beyond the C++ constructor; and the
load-bearing fork at `TheatreMoverComponent.cpp:35` (`!IsPreviewWorld()` vs the parent's
`IsGameWorld()` at `MoverComponent.cpp:123`) which must NOT be "cleaned up".

## Next action
Step 5 in flight: architect authoring `.crew/design/32-ADR-proxy-skeleton-gas-scope-and-driving-mechanism.md`
plus append-only amendments to ADR 25 and ADR 28. On completion: verify the three files exist, then
report to the user. **ADR 32 D3 (2.73 GB in-repo vs sibling plugin) must be surfaced to the user as
the primary decision awaiting their ratification.**

---

## STEP 5 COMPLETE + POST-AUTHORING CORRECTIONS (2026-08-24)

Three files written: `.crew/design/32-ADR-proxy-skeleton-gas-scope-and-driving-mechanism.md` (new),
plus append-only amendment sections on ADR 25 and ADR 28. ADR 28's body was NOT edited — the
delta-from-rest change is an appended PROPOSAL awaiting ratification, as required.

### The authoring agent pushed back on four points. All four accepted.
1. **D6's "delete the hard-coded literals" is necessary but NOT sufficient.** Deleting
   `TheatreActor.cpp:32-34` yields `FNavAgentProperties`' own config defaults (34/144) — a different
   silent fallback that merely looks more plausible than 50/50. Fail-loud requires an explicit
   measured-flag set at proxy spawn and checked before the bake reads any agent parameter. Both
   halves ship together or neither does.
2. **The delta-from-rest formula was convention-ambiguous — my miss.** I handed over
   `rest_char * (rest_proxy^-1 * local_proxy)` without pinning row- vs column-vector convention. USD
   `Gf` is row-vector/pre-multiplying, so the deviation term reads `local_proxy * rest_proxy^-1`
   there; UE `FQuat` composes the other way. Both compile, both yield plausible animation, one is
   wrong. Correctly NOT guessed — escalated to a required explicit answer. This is the SECOND
   formula-level silent-wrongness fork in this design area (local-vs-world capture was the first).
3. **"Zero new host-target plugins" softened to "no KNOWN new plugins"**, contingent on the unrun
   GAS Blueprint dependency audit. Cannot claim zero while `AnimationLocomotionLibrary` might be
   required.
4. **The gait enum collapses two axes.** `{Walk, Run, Sprint, Crouch}` cannot express crouch-walk vs
   crouch-idle. Recorded as a named accepted cost with the escape hatch (enum -> small struct while
   the field is still defaulted).

### One pushback DISPROVED by direct source read
The agent flagged that `IsValid()` needs `bUpToDate` while `MarkReady()` sets only `bIsReady`,
so a fresh polyline path might be invalid on arrival and park `RequestMove` in `Waiting`.
**Does not hold.** `NavigationPath.cpp:78` — `InternalResetNavigationPath()` sets `bUpToDate = true`;
the polyline ctor calls it at `:57` then `MarkReady()` at `:58`. `IsValid()` holds for any polyline
of >= 2 points. Struck from the open items as resolved, with the check recorded so nobody re-opens it.

### THREE ORCHESTRATOR-SIDE CORRECTIONS applied post-authoring
1. **D3's central argument was MINE and was WRONG.** I justified the sibling plugin on "keeps
   2.73 GB out of the repo developers clone." False: the git repo root is the ENGINE FORK
   (`C:\dev\UnrealEngine`), proven by `git status` from the plugin dir reporting
   `../../../External/TheatreBranding` — a path outside the plugin, so the repo encloses the engine.
   `Engine/Plugins/TheatreProxyAnimation/` and `Engine/Plugins/Theatre/Content/` are the SAME repo
   with IDENTICAL history cost. Recommendation still stands but now rests on **optionality and
   cook/package cost**: 4+ host projects load Theatre, only some need procedural blocking, and a
   separate plugin can be left disabled so those hosts never cook the payload. Added the missing
   third option (genuinely out-of-tree) with its trap (per-project placement duplicates 2.73 GB
   x4 and breaks the shared-tooling principle). Also noted 2.73 GB is proportionally modest against
   a full UE source fork — the earlier framing overstated it.
2. **D7 gained a null-`ProxySkeletalMesh` hard check.** D3's recommended option makes
   `ProxySkeletalMesh` a cross-plugin `TSoftObjectPtr`; if the providing plugin is not enabled it
   resolves null and the proxy spawns with no mesh, silently, because a skeleton-match check on a
   null mesh passes vacuously. This gap is CREATED by D3's recommendation and is part of its cost.
3. **Open item 2's `bUpToDate` sub-item struck as resolved** (see above).

### Self-criticism worth carrying forward
Used a `fork` subagent for a trivial "does this file exist" check. Forks inherit the parent's full
context — it burned ~267k tokens for 2 tool calls that a fresh `haiku` agent would have done for a
fraction. `fork` is for work that needs the parent's reasoning state, never for a cheap existence
check. Second economics note: I could not send a course-correction to the running authoring agent
(no SendMessage available at this level), so the D3 correction had to be applied as a follow-up edit
pass. When a correction is discovered mid-authoring, the ledger must carry it immediately rather
than living only in conversation, since conversation is exactly what an interruption destroys.

## Next action
NONE — task complete. Awaiting the lead's ruling on the ratification checklist, above all
**checklist item 1 (ADR 32 D3: repository placement of the ~2.73 GB payload — options (a) in
Theatre/Content, (b) sibling plugin [recommended], (c) out-of-tree)** and the two pinned
convention forks (delta-from-rest matrix order; local-vs-world bone capture).
