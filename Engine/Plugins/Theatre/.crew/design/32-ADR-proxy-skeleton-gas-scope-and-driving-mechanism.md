# ADR 32 — Proxy Skeleton Identity, Narrowed GAS Adoption Scope, and the Corrected Rehearsal Driving Mechanism

**Status:** Proposed — awaiting lead ratification.

**Amends:** ADR 22 §3.1 (mark schema gains two fields — D8). ADR 24 D3 (Motion Matching hosting gains a concrete asset set and a skeleton binding — D2, D7). ADR 28 D1 and D3 (**proposed** semantic change to the transfer maths and a pinned capture space — D9; flagged, not decided). ADR 30 **D5** (corrects a factual error about where agent parameters come from — D6). ADR 30 **open item 1** (reverses its proposed replacement driver — D4). Closes an **unstated assumption** left open by ADR 25 and ADR 28: which skeleton asset "Manny" denotes (D1).

**Context version:** UE 5.8.0, this checkout (`C:\dev\UnrealEngine`), branch `Theatre-3.2.0`, 2026-08-24. Game Animation Sample (GAS) read from `C:\Unreal Projects\GameAnimationSample\GameAnimationSample.uproject`. All Theatre paths relative to `Engine/Plugins/Theatre/`.

---

## Verification

Everything in this section was read from disk this session. Nothing here is inferred from documentation or memory.

**1. Theatre already ships the proxy actor, and it has no capsule.**
`Source/Theatre/Public/Actors/TheatreActor.h:51` — `class THEATRE_API ATheatreActor : public AActor, public INavAgentInterface, public IMoverInputProducerInterface`. The constructor at `Source/Theatre/Private/Actors/TheatreActor.cpp:24-36` roots the actor on `Collider = CreateDefaultSubobject<UBoxComponent>("Collider")` (`:25`), then attaches `UTheatreMoverComponent` (`:27`), `UNavMoverComponent` (`:30`) and `UTheatrePathFollowingComponent` (`:36`). There is no `UCapsuleComponent` anywhere in the class.

**2. Agent parameters are hard-coded literals.**
`TheatreActor.cpp:32-34` — `NavMover->NavAgentProps.AgentRadius = 50; AgentHeight = 50; AgentStepHeight = 20;`. No component and no Mover setting is consulted.

**3. The nav → Mover input loop is already closed, and `PlayerInputState` is not in it.**
`TheatreActor.cpp:103-106` calls `NavMoverComponent->ConsumeNavMovementData(CachedMoveInputIntent, CachedMoveInputVelocity)` and prefers velocity over intent at `:110-118`. `OnProduceInput` (`:91-157`) never reads `PlayerInputState`; it hard-codes `CharacterInputs.ControlRotation = FRotator::ZeroRotator` (`:97`), a **local** `bool bOrientRotationToMovement = true` (`:134`) and `CharacterInputs.SuggestedMovementMode = NAME_None` (`:152`). The struct itself is `FPlayerInputState` with five bools — `bWantsToSprint`, `bWantsToWalk`, `bWantsToStrafe`, `bWantsToAim`, `bWantsToCrouch` (`TheatreActor.h:21-40`) — exposed as `UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Movement")` at `TheatreActor.h:111-112`, and read by nothing in the plugin.

**4. Foot-level Z comes from real bounds, not from `NavAgentProps`.**
`ATheatreActor::GetNavAgentLocation()` (`TheatreActor.cpp:61-77`) returns `NavMover->GetFeetLocation()`, and `NavMoverComponent.cpp:137-148` computes that as `UpdatedComponent->GetComponentLocation() - FVector(0,0,UpdatedComponent->Bounds.BoxExtent.Z)`. `ATheatreActor::GetMoveGoalReachTest` (`TheatreActor.cpp:79-84`) calls `GetSimpleCollisionCylinder`, which `Engine/Source/Runtime/Engine/Private/Actor.cpp:2176-2186` routes to `RootComponent->CalcBoundingCylinder`. Both read the box, which `TheatreWaypointTake.cpp:171` sizes per-character from the USD actor's real bounds.

**5. The rehearsal loop already exists end to end.**
`Source/Theatre/Private/TimelineObjects/TheatreWaypointTake.cpp`: `:152` sets `GAllowActorScriptExecutionInEditor = true`; `:156` spawns `ATheatreActor`; `:165` calls `MakeCharacter(SkelComp->GetSkeletalMeshAsset())` with the **production** character's mesh; `:171` sizes the collider; `:179-180` builds `FAIMoveRequest MoveRequest(GoalLocation)` with `SetAcceptanceRadius(5.f)` — location-based, no goal actor; `:221-233` fills `FNavPathSharedPtr OutPath` from `NavSys->FindPathSync(Query)` at `:224` inside `if (NavSys)` at `:222`; `:237-262` captures per frame on `OnTheatreTimeChanged` (`:245-246` actor location/rotation, `:257` `Simulator->GetSkeletalMesh()->GetBoneTransform(BoneName)`); `:265-282` handles completion via `PathFollowComp->OnRequestFinished.AddLambda(...)`; `:287` calls `PathFollowComp->RequestMove(MoveRequest, OutPath)`.

**6. `UTheatrePathFollowingComponent` is one function, and it is exactly the binding a hand-rolled driver would need.**
`Source/Theatre/Private/Components/TheatrePathFollowingComponent.cpp:7-15` — the class's entire body is `UpdateMovementComponent`, calling `SetNavMovementInterface(Actor->FindComponentByInterface<INavMovementInterface>())`. `TheatreActor.h:129` declares the member as the base `TObjectPtr<UPathFollowingComponent>` while `:36` constructs the derived type; `TheatreWaypointTake.cpp:176` retrieves it as `GetComponentByClass<UTheatrePathFollowingComponent>()`.

**7. `FNavigationPath` can be built from a polyline with no nav system, and no engine code ever has.**
`Engine/Source/Runtime/NavigationSystem/Public/NavigationData.h:86` — `NAVIGATIONSYSTEM_API FNavigationPath(const TArray<FVector>& Points, AActor* Base = NULL);`. `:161-164` `MarkReady() { bIsReady = true; }`, which that constructor calls itself. `:94-96` `IsValid() { return bIsReady && PathPoints.Num() > 1 && bUpToDate; }`. `NavigationDataUsed` is never consulted, so no `ANavigationData` is required. A whole-engine grep for `MakeShareable(new FNavigationPath` / `MakeShared<FNavigationPath` / `MakeShared<FNavMeshPath` returns exactly one hit — `RecastNavMesh.cpp:2497`, Recast's own raycast path, not the polyline constructor. **The polyline constructor has never been driven through `UPathFollowingComponent` anywhere in the engine.**

**8. `FBasedPosition::Set` has two silent failure modes.**
`Engine/Source/Runtime/Engine/Private/BasedPosition.cpp:49-73`: `:51-56` nulls the base and zeroes the position when `InPosition.IsNearlyZero()`; `:58` drops the base when the base actor's root component is `EComponentMobility::Static`. Both are silent. `Base = nullptr` gives an exact identity round-trip.

**9. `UPathFollowingComponent` survives without a nav system, but has four reachable traps.**
`Engine/Source/Runtime/AIModule/Private/Navigation/PathFollowingComponent.cpp`: `:1496-1519` `UpdateMovementComponent` uses `FindComponentByInterface<INavMovementInterface>()` — no `UCharacterMovementComponent` required. `:1536-1554` `IsOnPath()` returns unconditionally `true` for a bare `FNavigationPath`; `:1706-1717` `GetRemainingPathCost()` always returns 0. `:450-462` `RequestMove` with an invalid path does **not** fail — it parks in `EPathFollowingStatus::Waiting` until `OnWaitingPathTimeout`. `:897-969` `SetMoveSegment` derefs `NavSys` unchecked at `:930-943` and `:959-964`, reachable **only** when a path point's `CustomNavLinkId != FNavLinkId::Invalid` (the `FNavPathPoint` default ctor leaves it Invalid). `:1053-1058` inside `UpdatePathSegment` derefs `MyNavData`, guarded only by `bMoveToGoalClampedToNavigation && NavigationFilter`, reachable only with a live `DestinationActor`.
Acceptance geometry: `:705` `MyDefaultAcceptanceRadius = NavAgentProps.AgentRadius * 0.1f`; `:136` `MinAgentRadiusPct = 1.1f`; `:137` `MinAgentHalfHeightPct = 1.05f`; `:1262` applies `MinAgentRadiusPct` to the final reach test when `bReachTestIncludesAgentRadius`.

**10. No engine StateTree task can follow a supplied path, and the chain beneath it is dead without a nav system.**
`Engine/Plugins/Runtime/GameplayStateTree/.../Tasks/StateTreeMoveToTask.cpp:34-38` hard-fails without `InstanceData.AIController`; `:107` `.SetUsePathfinding(true)` is hard-coded and **not** exposed as instance data; `:122` `MoveReq.SetGoalLocation(InstanceData.Destination)` is goal-only with no path-injection point; `:86` routes through `UAITask_MoveTo`. `AIController.cpp:845-848` — `AAIController::MoveTo` calls `NavSys->GetAbstractNavData()` even on the `IsUsingPathfinding() == false` branch.

**11. Mover mode registration moved off the component in UE 5.8. Theatre's commented-out FSM block is vestigial, not a disabled feature.**
`Source/Theatre/Private/Components/TheatreMoverComponent.cpp:19` registers exactly one mode: `MovementModes.Add(DefaultModeNames::Walking, CreateDefaultSubobject<UNavWalkingMode>(TEXT("NavWalkingMode")))`; `:22` `StartingMovementMode = DefaultModeNames::Walking`. In its `InitializeComponent`, `ModeFSM = NewObject<UMovementModeStateMachine>` plus `ClearAllMovementModes`/`ClearAllGlobalTransitions` (`:61-63`), `ModeFSM->RegisterMovementMode` (`:76`), `ModeFSM->RegisterGlobalTransition` (`:83`), `ModeFSM->SetDefaultMode`/`QueueNextMode` (`:91-92`), `CreateDefaultInputAndState` (`:116`) and the `RollbackBlackboard` construction (`:44-46`) are all commented out.
They are commented out because the parent no longer does any of it: `MoverComponent.cpp:115-162` — `UMoverComponent::InitializeComponent` contains no FSM setup and no `RegisterMovementMode` at all, and its body is gated on `MyWorld->IsGameWorld()` (`:123`). Registration now happens in the backend: `Backends/MoverStandaloneLiaison.cpp:139` creates the `UKinematicActorSimulation`, `:145` `MoverComp->SetSimulation(*Simulation)`, **`:152-158` iterates `MoverComp->MovementModes` and adds every non-null entry to `SimInitParams.ModesToRegister`**, and `:160-166` does the same for `MoverComp->Transitions`. `KinematicActorSimulation.cpp:22-47` — `Init()` creates its own `ModeFSM` at `:27`, calls `RegisterMovementModes` at `:30` and `RegisterGlobalTransitions` at `:31`, then `SetDefaultMode`/`QueueNextMode` at `:38-39`; `:225-247` registers each map entry.
Both containers are designer-assignable: `MoverComponent.h:208-209` — `UPROPERTY(EditAnywhere, BlueprintReadOnly, Instanced, Category = Mover, meta=(FullyExpand=true)) TMap<FName, TObjectPtr<UBaseMovementMode>> MovementModes;` and `:216-217` — `UPROPERTY(EditAnywhere, BlueprintReadWrite, Instanced, Category=Mover) TArray<TObjectPtr<UBaseMovementModeTransition>> Transitions;`. `Source/Theatre/Public/Components/TheatreMoverLiaisonComponent.h:15` — `UTheatreMoverLiaisonComponent : public UMoverStandaloneLiaisonComponent` — and its `.cpp:10-14` sets only tick flags, so Theatre inherits the stock loop unchanged.
**The actual reason Theatre forks `InitializeComponent` is the gate swap at `TheatreMoverComponent.cpp:35` — `!MyWorld->IsPreviewWorld()` in place of the parent's `IsGameWorld()` (`MoverComponent.cpp:123`).** That is what makes the liaison spawn in an editor world at all, and it is load-bearing.

**12. GAS on disk.** Blueprint-only: no `Source/` directory, no C++ modules, no project-level `Plugins/` directory.
- `Content\Characters\UEFN_Mannequin\Meshes\SK_UEFN_Mannequin.uasset` (skeleton), `SKM_UEFN_Mannequin.uasset` (mesh). Also present and **not** wanted: `SK_Mannequin` (UE5_Mannequins, shared by Manny/Quinn), `SK_UE4_Mannequin`.
- `Content\Characters\UEFN_Mannequin\Rigs\ABP_UEFN_Mannequin_PostProcess.uasset`.
- `Content\Blueprints\SandboxCharacter_Mover_ABP.uasset` (Mover variant) and `SandboxCharacter_CMC_ABP.uasset` (CharacterMovementComponent variant).
- `Content\Characters\UEFN_Mannequin\Animations\MotionMatchingData\` — 6 `CHT_PoseSearchDatabases*` chooser tables, `Channels\` (`PSC_DistanceToTraversalObject`, `PSC_Traversal_Head`, `PSC_Traversal_Pos`), `Databases\` with ~150 `PSD_*` PoseSearchDatabase assets. **That folder is 1.80 MB — they are indices.** The parent `Content\Characters\UEFN_Mannequin\Animations\` is **2,728.72 MB (~2.73 GB) across 2345 files**; whole GAS `Content\` is 5.44 GB.
- `Content\Blueprints\MovementModes\` — `BP_MovementMode_Walking`, `_Falling`, `_Ragdoll`, `_Slide`, `B_MovementMode_Flying`, `BP_MovementTransition_FromSlide`, `BP_MovementTransition_ToSlide`.
- `Content\Blueprints\AI\AIC_NPC_SmartObject.uasset`; `Content\Blueprints\AI\StateTree\` with `ST_NPC_SandboxCharacter_Patrol_Subtree`, `ST_NPC_SandboxCharacter_SmartObject`, `ST_Player_SandboxCharacter_SmartObject`, `S_SmartObjectPayload`, and `TasksAndConditions\STT_SetCharacterInputState`. That last asset's string table gives `NativeParentClass = /Script/StateTreeModule.StateTreeTaskBlueprintBase`, display name "Try Set Character Input State", calling `Set_CharacterInputState` on the Blueprint interface `BPI_SandboxCharacter_Pawn`. GAS's chain is therefore StateTree task → BP interface → pawn.
- GAS `.uproject` plugins (all enabled): `ModelingToolsEditorMode`, `AnimationWarping`, `RigLogic`, `LiveLink`, `LiveLinkControlRig`, `PoseSearch`, `AnimationLocomotionLibrary`, `MotionWarping`, `HairStrands`, `Chooser`, `Mover`, `NetworkPrediction`, `ChaosMover`, `AnimationLayering`, `MoverExamples`, `MovieSceneAnimMixer`, `DrawDebugLibrary`, `SmartObjects`, `Locomotor`, `CurveExpression`, `GameplayInteractions`. **`StateTree` and `GameplayStateTree` are not listed** despite `STT_SetCharacterInputState` deriving from `StateTreeModule` — they arrive transitively via `SmartObjects`/`GameplayInteractions`.

**13. Plugin and target manifests.**
`Theatre.uplugin` `Plugins`: `USDCore`, `USDImporter`, `PythonScriptPlugin`, `Mover`, `VirtualCameraCore`, `RemoteSession`, `LiveLink`. Ten modules, all `Type: Editor`. `Theatre.uplugin:13` `"CanContainContent": true`, and `Content/` currently holds only `MvlVCamHUD.uasset` and `MvlVCamActor.uasset`.
`Mover.uplugin`'s own `Plugins` array is `NetworkPrediction, MotionWarping, PoseSearch, Water, ChaosVD` — so Theatre's existing `Mover` dependency already pulls `PoseSearch` transitively. `Chooser` is not in that set.
`Theatre.Build.cs:29` `PublicDependencyModuleNames` includes `"Mover", "AIModule"`; `:55-66` `PrivateDependencyModuleNames` includes `"AIModule", "Mover", "NavigationSystem", "MotionWarping", "VCamCore"`. `TheatreEditor.Build.cs:62-64` includes `"NavigationSystem", "AIModule", "Mover"`. No Theatre module depends directly on `PoseSearch`, `Chooser`, `AnimationLocomotionLibrary`, `StateTreeModule` or `GameplayStateTreeModule`.
`Engine/Source/Programs/TheatreEditor/Source/TheatreEditor.Target.cs:20` `Type = TargetType.Editor;`, `:34` `bAllowEnginePluginsEnabledByDefault = true;`, `:45-80` `EnablePlugins.AddRange(...)` containing `USDCore, USDImporter, Theatre, PythonScriptPlugin, ModelingToolsEditorMode, AnimationWarping, Mover, MoverAnimNext, MoverExamples, ChaosMover, VirtualCamera, VirtualCameraCore, RemoteSession, LiveLink, PoseSearch, MotionWarping, Chooser, NetworkPrediction, MovieSceneAnimMixer, DrawDebugLibrary, SmartObjects, LiveLinkControlRig`. No `DisablePlugins`, no `ProgramAllowList`. `TheatreEditor.uproject:9` `"DisableEnginePluginsByDefault": true`.
**Already enabled in the host target: `PoseSearch`, `Chooser`, `MotionWarping`, `AnimationWarping`, `SmartObjects`. Absent: `AnimationLocomotionLibrary`, `StateTree`, `GameplayStateTree`, `GameplayInteractions`, `Locomotor`, `AnimationLayering`, `DeformerGraph`.**
Engine-plugin `EnabledByDefault`: `PoseSearch` False, `Chooser` False, `AnimationLocomotionLibrary` False, `StateTree` False, `GameplayStateTree` False, `AnimationWarping` False, `IKRig` **True**, `Mover` key absent (→ false, `IsExperimentalVersion: true`).
Other Theatre hosts: `C:\deployments\packages\TheatreProjects\{bb3,gen63,gen63a}\*.uproject` and `C:\Unreal Projects\MyProject\MyProject.uproject`. `MyProject.uproject` enables `Theatre`, `Mover`, `MoverAnimNext`, `MoverExamples`, `ChaosMover`, `VirtualCamera(Core)`, `AnimationWarping` and the USD stack, but **not** `PoseSearch`, `Chooser` or `SmartObjects`, and has no `DisableEnginePluginsByDefault`.

**14. Settings surface.**
`Source/Theatre/Public/TheatreStageSettings.h:14` — `UCLASS(Config=Theatre, DefaultConfig, DisplayName = "Theatre Stage Settings") class UTheatreStageSettings : public UDeveloperSettings`. `:27-28` `RootPath`; `:30-37` documents that the standalone shell **repoints the `/Game` mount** per show to `<PackagesRoot>/<MVL_PROJECT>/Content`; `:38-39` `PackagesRoot`; `:41-42` `UPROPERTY(EditAnywhere, Config, Category = Simulation) TSubclassOf<UAnimInstance> SimulationAnimBlueprintClass;` — one global property, consumed at `TheatreActor.cpp:177`; `:44-45` `DefaultFoleyDataBank`. **There is no proxy-skeletal-mesh property.** `Engine/Plugins/Theatre/Config/` **does not exist**, so `SimulationAnimBlueprintClass` ships unset.

**15. Capture space.**
`Engine/Source/Runtime/Engine/Classes/Components/SkinnedMeshComponent.h:1516` — `FTransform GetBoneTransform(FName InBoneName, ERelativeTransformSpace TransformSpace = RTS_World) const`. **The default is world space.** `Engine/Source/Runtime/Engine/Classes/Components/SceneComponent.h:42-52` — `enum ERelativeTransformSpace { RTS_World, RTS_Actor, RTS_Component, RTS_ParentBoneSpace }`.

**16. Misc.** `MakeCharacter(USkeletalMesh*)` (`TheatreActor.cpp:165-178`) adds a `UMotionWarpingComponent` and a `USkeletalMeshComponent`, sets the mesh, snaps to root, applies `SetRelativeRotation(FRotator(0.0f, -90.0f, 0.0f))` (`:176`), then sets the anim class from `UTheatreStageSettings::Get().SimulationAnimBlueprintClass` (`:177`). `ATheatreActor::OnMovementModeChanged` (`:180-205`) handles only Walking↔Falling and only to trigger foley/landing sounds. `TheatreActor.h:64-67` `ShouldTickIfViewportsOnly() const override { return true; }`.

**Not verified, and this ADR claims nothing about it:** nothing here has been compiled or run. Per standing project convention the user owns builds and visual QA; no agent built anything for this ADR.

---

## Decision

### D1 — The proxy skeleton is `UEFN_Mannequin`, named explicitly and for the first time

Every prior ADR in this chain writes "Manny" and none of them says which asset that is. **Record the correction accurately: this was never a tracked open item.** ADR 25's two open items were (a) whether `IKRig`'s `.uplugin` is in `Theatre.exe`'s `EnablePlugins` allowlist and (b) whether `FIKRetargetProcessor::RunRetargeter` is reachable outside the anim-graph node; ADR 28's Verification section declared both moot when it dropped IK Retargeter entirely. The skeleton's identity was an **unstated assumption**, closed here for the first time — not a known gap now answered. Do not restate it as the latter.

**Decision:** the rehearsal proxy is `SK_UEFN_Mannequin` / `SKM_UEFN_Mannequin` from GAS (verification 12).

Consequently every occurrence of "Manny" in ADR 22, 24, 25, 28, 29 and 30 now denotes **`UEFN_Mannequin`**. It does **not** denote `SK_Mannequin` — the UE5_Mannequins skeleton shared by Manny and Quinn, which is *a different asset that is also present in GAS* — and it does not denote `SK_UE4_Mannequin`. "Manny" is a genuinely misleading nickname in this context precisely because GAS ships an actual `SK_Mannequin` that is not the choice. Anyone reading the earlier ADRs and reaching for the asset named after the nickname would pick the wrong one.

**Door: one-way-ish.** ADR 28's per-character bone-map JSON keys are authored against the proxy's exact joint names, so changing the proxy invalidates every authored map — the cost scales with the number of characters already mapped. Mitigation: ADR 28's `schema_version` plus a **required** `proxy_rig` value of `uefn_mannequin`, replacing the schema's example value `"manny"`. A proxy change then becomes a detectable, version-gated migration with a load-time hard-reject rather than a silent reinterpretation of joint names that happen to collide.

### D2 — GAS adoption scope: take the content and the input-state pattern; reject the AIController/StateTree structure

**Steelman the rejected option first.** GAS's `AIC_NPC_SmartObject` + `ST_NPC_SandboxCharacter_*` is a working, Epic-authored demonstration of driving a non-player pawn through Motion Matching. Adopting it wholesale would mean inheriting a tested integration instead of assembling one from parts, and Epic will keep it working across engine versions. That is a real argument and it is why the option deserves a written rejection rather than silence.

**Rejected anyway, on five independent grounds — four of them newly verified.**

1. **No engine StateTree task can follow a supplied path.** `StateTreeMoveToTask.cpp:107` hard-codes `.SetUsePathfinding(true)`; it is not instance data, so a Blueprint cannot turn it off. `:122` accepts only a goal location — there is no path-injection point. Adopting the pattern means writing a custom task from scratch, which is the work we were trying to avoid.
2. **The chain it sits on is dead in our environment.** That task routes through `UAITask_MoveTo` → `AAIController::MoveTo`, and `AIController.cpp:845-848` calls `NavSys->GetAbstractNavData()` even on the no-pathfinding branch. ADR 30's whole premise is that there is no nav system.
3. **It duplicates a sequencer Theatre already owns.** `UTheatreBlockingTake`'s ordered mark sections already sequence the performance. A StateTree would be a second, competing state machine over the same intent, and the two would drift.
4. **Plugin cost asymmetry, now measured.** `PoseSearch`, `Chooser`, `MotionWarping`, `AnimationWarping` and `SmartObjects` are already in `TheatreEditor.Target.cs:45-80`. `StateTree`, `GameplayStateTree` and `GameplayInteractions` are not. So the content path costs **no known** new host-target plugins — contingent on open items 5 and 6, which are a real audit, not a formality — while the StateTree path costs at least two or three. Worse, GAS does not even declare `StateTree`/`GameplayStateTree` in its own manifest (they arrive transitively via `SmartObjects`/`GameplayInteractions`), so the true required set is **not knowable from GAS's manifest** and would have to be discovered by trial.
5. **Theatre's analogue of the mechanism is one property, not a subsystem.** GAS's chain is `STT_SetCharacterInputState` (a `StateTreeTaskBlueprintBase`) → the `BPI_SandboxCharacter_Pawn` Blueprint interface → `Set_CharacterInputState` on the pawn. `ATheatreActor::PlayerInputState` (`TheatreActor.h:111-112`, `BlueprintReadWrite`) is the same **destination** with none of the intervening machinery — settable directly from C++, or from Python via `unreal` reflection. What GAS proves is that *a pawn with no live player is drivable through an input-state struct consumed by the anim graph*. That proof is what Theatre takes. The transport is not.

**Adopt — the exact asset list.**

- `SK_UEFN_Mannequin`, `SKM_UEFN_Mannequin` (D1).
- `ABP_UEFN_Mannequin_PostProcess`.
- `SandboxCharacter_Mover_ABP` — the Mover variant, **explicitly not** `SandboxCharacter_CMC_ABP`, because Theatre drives `UTheatreMoverComponent` and has no `UCharacterMovementComponent` anywhere.
- The Motion Matching set: the 6 `CHT_PoseSearchDatabases*` chooser tables, the `Channels/` folder, the ~150 `PSD_*` databases, **and the ~2.73 GB / 2345-file source animation library they index**. The databases are indices (1.80 MB); without their source animation they resolve to nothing. That library is the real migration payload — see D3.
- `Content/Blueprints/MovementModes/` as a unit: the five modes and the two slide transitions.

**Do not adopt:** `AIC_NPC_SmartObject`; all `ST_*`, `STT_*` and `S_SmartObjectPayload` assets; `BPI_SandboxCharacter_Pawn`; `SandboxCharacter_CMC_ABP`; `SK_Mannequin` / `SKM_Manny*` / `SKM_Quinn*`; `SK_UE4_Mannequin` / `SKM_UE4_Mannequin`.

### D3 — Migration destination: `/Theatre/` is right for the tooling; the real decision is optionality and cook cost, not repo size — **the primary open decision of this ADR**

**`/Game/` is dead, and the reason is documented in Theatre's own header.** `TheatreStageSettings.h:30-37` states that the standalone shell **repoints the `/Game` mount per show** to `<PackagesRoot>/<MVL_PROJECT>/Content`. `/Game` is per-show data by construction. A shared proxy rig placed there would either vanish when the mount moves or be duplicated into every show. `/Theatre/` is the correct kind of location: a live, precedented plugin mount (`Theatre.uplugin:13` `"CanContainContent": true`, two existing uassets). **This ruling stands unchanged.**

**Correction to this ADR's own earlier argument — recorded, not deleted, because a design record should show its own mistakes.** An earlier draft of this decision justified a separate sibling plugin on the grounds that it "keeps 2.73 GB out of the plugin/repo that developers clone." **That argument is wrong.** The git repository root is the **engine fork itself** (`C:\dev\UnrealEngine`), not the Theatre plugin: `git status` run from `Engine/Plugins/Theatre` reports the untracked path `../../../External/TheatreBranding`, which resolves to `C:\dev\UnrealEngine\External\TheatreBranding` — a path *outside* the plugin directory. A `git status` only ever reports paths inside its own repository, so the repository necessarily encloses the engine fork; `Engine/Plugins/Theatre/` is a subdirectory of it, not a repository boundary. Therefore `Engine/Plugins/TheatreProxyAnimation/Content/` and `Engine/Plugins/Theatre/Content/` are the **same repository** and carry **identical** git-history cost. Size does not distinguish the two in-tree options, and the earlier framing was wrong to treat it as the deciding argument.

**The argument that actually distinguishes the options: optionality and cook/package cost.** At least four host projects load Theatre today — `C:\deployments\packages\TheatreProjects\{bb3,gen63,gen63a}` and `C:\Unreal Projects\MyProject` — and only some of them will ever run procedural blocking rehearsal. A content-only sibling plugin can be left **disabled** by a host that does not need it, and a disabled plugin is never cooked or packaged — its ~2.73 GB never leaves the source tree for that host's build. Folding the payload into `Engine/Plugins/Theatre/Content/` makes it inseparable from `Theatre` itself, so **every** Theatre consumer pays the cook/package cost unconditionally, whether or not it ever spawns a proxy actor. That is the real argument, and it still favours the sibling plugin.

**A third option was missing from the earlier framing, and it has a trap worth naming.** Genuinely out-of-tree placement — outside `C:\dev\UnrealEngine` entirely — is the only option that keeps the payload out of the engine fork's history at all. But the only structurally available out-of-tree location is **per-project**, under each host `.uproject`'s own `Plugins/` directory, and that **duplicates ~2.73 GB across four or more host projects** instead of storing it once — and it breaks the "shared tooling, not show data" principle that motivated the `/Theatre/` mount ruling in the first place. An engine-fork submodule pointing at an out-of-tree repo is the alternative that avoids the duplication, but adds submodule management overhead on top of everything else. Both are listed for completeness; **neither is recommended.**

**State the proportion honestly.** ~2.73 GB against a full Unreal Engine source fork — itself many tens of gigabytes — is real but proportionally modest, low single-digit percent. The earlier framing, arguing from absolute size against "the repo developers clone," overstated its severity.

**Recommendation, flagged for ratification, now on the corrected grounds.** Keep the mount-point ruling — plugin content on a `/Theatre/`-style mount, never `/Game/` — and put the payload in a **separate content-only sibling plugin**: `TheatreProxyAnimation`, mount `/TheatreProxyAnim/`, `"CanContainContent": true`, no modules, declared as a dependency of the host target rather than vendored into `Theatre`. The three options to be ruled between are: **(a)** `Engine/Plugins/Theatre/Content/`, **(b)** a sibling `Engine/Plugins/TheatreProxyAnimation/` **[recommended]**, **(c)** out-of-tree (per-project duplication, or an engine-fork submodule). Recommendation is (b), on optionality and cook-cost grounds — not on git size, which is identical to (a).

**Honest cost:** a second plugin to enable and keep in version-sync with `Theatre`, one more thing that can be missing in a host project, and `SK_UEFN_Mannequin` referenced across a plugin boundary — which means a hard load-order/soft-reference discipline, not a hard `TObjectPtr` in C++. **This specific cost also creates a new validation gap — see D7.**

**An orthogonal cost lever exists, gated on the audit already open elsewhere in this ADR — not a guess to make now.** The ~150 `PSD_*` PoseSearch databases span Dense, Relaxed, Sparse, ExtremeSparse, Traversal and Ragdoll tiers (verification 12); blocking rehearsal plausibly needs only a subset of those tiers, which would cut the ~2.73 GB payload materially. But subsetting a Motion Matching set safely requires knowing which chooser tables reference which databases, and which animation sequences those databases index, before anything is removed — cutting blind risks silently breaking a tier another consumer depends on. That knowledge is exactly what the Blueprint dependency audit already recorded in the open items (`AnimationLocomotionLibrary` and the other GAS-enabled plugins) produces as a side effect. Present this as a lever to pull **after** that audit, not a guess to make now.

**The lead has ruled on `/Theatre/` over `/Game/`. The lead has not ruled on which of the three placement options carries the payload.** This ADR does not settle that unilaterally; it is ratification checklist item 1.

### D4 — Driving mechanism: use the shipped `UTheatrePathFollowingComponent`. This reverses ADR 30 open item 1

**State the reversal openly.** ADR 30 open item 1 proposed "a minimal replacement driver, smaller than resurrecting `UPathFollowingComponent`/`AIModule` at all" — a new Theatre-owned class owning D7's `straight` polyline plus a current index, computing direction from `GetFeetLocation()` each tick and calling `UNavMoverComponent::RequestDirectMove()`, self-reporting with a plain enum. That was written without three shipped facts in view, and as designed it would have reimplemented working code:

- **`UTheatrePathFollowingComponent` already exists, and its entire body is the binding the new driver would have had to solve.** `TheatrePathFollowingComponent.cpp:7-15` — `SetNavMovementInterface(Actor->FindComponentByInterface<INavMovementInterface>())`.
- **The consumption loop already exists.** `TheatreWaypointTake.cpp:287` already calls `RequestMove(MoveRequest, OutPath)` with an **externally supplied** `FNavPathSharedPtr`; `:265` already handles completion via `OnRequestFinished`; `:237-262` already runs the per-frame capture loop the rehearsal needs.
- **"Avoiding AIModule" bought nothing.** It is already a dependency: `Theatre.Build.cs:29` (public), `:55` (private), `TheatreEditor.Build.cs:62-64`.

**Decision: substitute one variable.** Replace the `NavSys->FindPathSync` product at `TheatreWaypointTake.cpp:224` with `MakeShared<FNavigationPath>(Polyline, /*Base=*/nullptr)` built from ADR 30 D7's resolved `straight` polyline. Everything downstream — the move request, the completion delegate, the capture loop — is unchanged.

Hard requirements, each with its evidence:

- **Pass `Base = nullptr` explicitly.** `BasedPosition.cpp:51-56` silently nulls the base and zeroes the position for any near-zero point, and `:58` silently drops the base when the base actor's root is `EComponentMobility::Static`. Either yields a *partially* based path with no error raised. Passing the USD stage actor would additionally make waypoints move when it moves.
- **Use bare `FNavigationPath`, never `FNavMeshPath` or `FMetaNavMeshPath`.** For a bare path `IsOnPath()` (`PathFollowingComponent.cpp:1536-1554`) degrades to unconditional `true`, which is benign here; `FNavMeshPath` with an empty `PathCorridor` would flip it to always-`false`. `FMetaNavMeshPath` requires a live `ANavigationData` by construction.
- **Validate the path before `RequestMove`.** `RequestMove` with an invalid path does not fail — `:450-462` parks in `EPathFollowingStatus::Waiting` until `OnWaitingPathTimeout`, i.e. a silent hang, which in an editor rehearsal looks like "the character just stands there." The polyline ctor self-`MarkReady()`s, but `IsValid()` also needs `PathPoints.Num() > 1` (`NavigationData.h:94-96`), so a single-point polyline is a real, reachable failure case and must be rejected up front with a loud error.
- **Never set `CustomNavLinkId`.** It is the sole reachability condition for the unguarded `NavSys` derefs at `:930-943` and `:959-964`. The `FNavPathPoint` default ctor leaves it Invalid, so that code is dead unless someone sets it. Nobody should.
- **Never use a `DestinationActor`.** Keep `FAIMoveRequest(GoalLocation)` as `TheatreWaypointTake.cpp:179` already does. **And correct ADR 30 open item 1's citation:** the goal-actor deref is `UpdatePathSegment` dereferencing `MyNavData` at `PathFollowingComponent.cpp:1053-1058`, not `HasReachedDestination`. The mitigation is the same; the location was wrong, and a wrong location is a wrong guard if anyone implements from the citation.
- **Also required, from ADR 30 open item 1 and unchanged:** swap `UNavWalkingMode` → `UWalkingMode` at `TheatreMoverComponent.cpp:19`. `UNavWalkingMode::GetNavData()` calls `World->GetNavigationSystem()`; with no NavSys its `BehaviorOffNavMesh` default sets `MoveRecord.SetDeltaSeconds(0.0f)` and the character stands still forever with no error. This swap is **not applied** in the shipped code.

**Zero production mileage. This is a live spike, not a proven path.** No engine code has ever driven the polyline constructor through `UPathFollowingComponent` (verification 7: the single whole-engine grep hit is `RecastNavMesh.cpp:2497`, Recast's own raycast path). Every guard above is derived from a static read of the engine source. It is mechanically legal and unproven. Per standing project convention the user owns builds; **this ADR claims no compile and no runtime verification.**

### D5 — Wire `PlayerInputState` into `OnProduceInput`. This is the missing link, not an AIController

`ATheatreActor::PlayerInputState` exists, is public and Blueprint-writable (`TheatreActor.h:111-112`), and is read by nothing. Meanwhile `OnProduceInput` hard-codes exactly the three values that would carry gait and stance intent: `ControlRotation = FRotator::ZeroRotator` (`TheatreActor.cpp:97`), a **local** `bool bOrientRotationToMovement = true` (`:134`), and `SuggestedMovementMode = NAME_None` (`:152`).

**Decision:** `OnProduceInput` reads `PlayerInputState` and maps it onto `FCharacterDefaultInputs`. The sprint/walk/crouch/aim/strafe bools are precisely what GAS's Chooser tables and `AnimNode_MotionMatching` select on, so this is the channel by which a solved blocking take drives gait. Two named sub-decisions:

- **`bWantsToStrafe` is the one that changes orientation semantics, and it needs a second input.** Strafing means orientation is decoupled from movement direction — which is exactly the `bOrientRotationToMovement` branch already written at `:134-146` and currently unreachable because the flag is a hard-coded local `true`. Wiring the flag therefore forces `ControlRotation` to become meaningful too; for a blocking take the natural source is the mark's `DesiredFacing`. ADR 22 §3.1 already defines `DesiredFacing == ZeroRotator` as "unconstrained", which maps cleanly onto "orient to movement" — the two conventions line up without a new sentinel.
- **`SuggestedMovementMode` is left unmapped in v1, and here is why.** It is how a per-simulation-frame mode change (into GAS's Slide or Ragdoll, say) would be requested. No mark action currently declares a movement mode — that is D8's schema gap — so any mapping written now would be inventing a vocabulary with no author on the other end.

**Door: two-way.** This is internal wiring behind a struct that already exists and is already exposed; retuning the mapping costs a recompile, not a migration.

### D6 — Correct ADR 30 D5: there is no capsule, and the shipped agent parameters are invented, not read

ADR 30 D5 states verbatim that `agentRadius`, `agentHeight`, `maxClimb` and `maxSlope` "come from the rehearsal proxy's capsule component and its `UMoverComponent` step-up configuration," with engine defaults as fallbacks "used **only** if the proxy is unavailable." Its ratification checklist item 4 escalates "agent parameters read from the proxy rather than fixed here" as the one non-tunable part of its parameter table. **Both halves of that are factually wrong against shipped code:**

- **There is no capsule.** `TheatreActor.cpp:24-25` roots `ATheatreActor` on a `UBoxComponent`. No `UCapsuleComponent` exists in the class.
- **The values are hard-coded literals.** `TheatreActor.cpp:32-34` — `AgentRadius = 50`, `AgentHeight = 50`, `AgentStepHeight = 20`. Nothing reads them from any component or any Mover setting. They are not fallbacks; they are the only values that exist.

**Report the disproof as well as the finding.** `AgentHeight = 50` does **not** corrupt the foot-level Z convention that ADR 30 open item 2 pinned. `NavMoverComponent.cpp:137-148` (`GetFeetLocation`) and `Actor.cpp:2176-2186` (`GetSimpleCollisionCylinder`) both read the **root component's real bounds**, which `TheatreWaypointTake.cpp:171` sets per-character from the USD actor's bounds. The foot-level convention is safe, and saying so is what keeps the rest of this correction honest.

**Where the wrong values actually bite — three verified sites.**

1. **Recast, the severe one.** ADR 30 D1's new build code derives `walkableHeight = ceil(agentHeight / ch)`. At `agentHeight = 50`, `ch = CH_FINE = 10` that is **5 cells** instead of `ceil(144/10) = 15`. Fifty centimetres of clearance is marked walkable for a roughly 180 cm biped. The consequence is a character routed under a 60 cm overhang, on a clean build, with nothing asserted. ADR 30 D10's walkable-fraction assertion does **not** catch this — the walkable fraction is non-zero and in fact larger than it should be.
2. **ADR 30's own corridor arithmetic does not describe the shipped agent.** Its usable walkable half-width is `W − agentRadius − 2·cs` and `W_MIN = agentRadius + 4·cs`. Its parameter table computes and quotes "328 cm usable per side (`400 − 34 − 2·19`)" using the `BaseEngine.ini:3053-3059` value 34, not the 50 the code uses. The real figure at `CS_FINE = 19` is **312**. Small in magnitude, but the published arithmetic is arithmetic about a different agent.
3. **Mark-arrival tolerance is an accident of `AgentRadius`.** `PathFollowingComponent.cpp:705` — `MyDefaultAcceptanceRadius = NavAgentProps.AgentRadius * 0.1f`; `:136` `MinAgentRadiusPct = 1.1f`; `:1262` applies it to the final reach test. At `AgentRadius = 50` the effective destination tolerance is roughly `AcceptanceRadius + AgentRadius × 1.1` ≈ **60 cm**, versus ≈42 cm at 34. **A director's mark counts as hit from up to ~60 cm away.** This is the same gap D8 names from the schema side, arriving here from the engine side.

**The designed answer** — and note that D1 makes this tractable in a way it was not before: because the proxy is now **one fixed, known asset**, agent parameters stop being a per-character unknown and become measurable properties of `SKM_UEFN_Mannequin`.

- **Derive at proxy-spawn time from the proxy's own skeletal mesh:** `agentRadius` and `agentHeight` from its reference-pose bounds, and size the `UBoxComponent` from the *same* measurement so the box, the nav agent and Recast agree by construction. Today they already disagree: `TheatreWaypointTake.cpp:171` sizes the box per-character and never touches `NavAgentProps`.
- **Add an explicit override block on `UTheatreStageSettings`** (D7) for the cases where measurement is wrong, defaulting to unset.
- **`maxClimb`/`AgentStepHeight` and `maxSlope` come from the Mover settings the registered modes actually consume**, not from a literal.
- **Delete the constructor literals at `TheatreActor.cpp:32-34`.** Leaving them as a fallback recreates exactly the silent-wrong-geometry path this decision exists to close. A proxy that cannot be measured must **fail loudly** and be recorded in `FTheatreBakeReport`, which is what ADR 30 D5 already prescribes for fallbacks.
  **Caveat the implementer must not miss:** deleting the literals does not by itself produce a loud failure — it produces the `FNavAgentProperties` *config* defaults (`BaseEngine.ini:3053-3059`, radius 34 / height 144), which is a different silent fallback that merely looks more plausible. The fail-loud behaviour requires an explicit "measured" flag set at spawn time and checked before the bake reads any agent parameter. Deleting the lines is necessary and not sufficient; both halves ship together or neither does.
- **Restate ADR 30 D5's principle in a form the code can satisfy:** *agent parameters are measured from the proxy's mesh or explicitly configured — never literals in a constructor.*

**Door: one-way-ish.** It changes the geometry contract ADR 30 already classified as a one-way door: a corridor bake produced under one agent profile is not comparable to one produced under another, and any baked artefact retained across the change is silently mis-scoped.

### D7 — A proxy-specific settings block, because one global AnimBP pointer cannot serve two skeletons

`UTheatreStageSettings::SimulationAnimBlueprintClass` (`TheatreStageSettings.h:41-42`) is a single global `TSubclassOf<UAnimInstance>`, consumed unconditionally at `TheatreActor.cpp:177`. AnimBPs are skeleton-bound. Adopting a distinct proxy skeleton puts **two** skeletons in one session — `UEFN_Mannequin` for the rehearsal proxy, and whatever the production character uses, which is what `TheatreWaypointTake.cpp:165` passes today via `MakeCharacter(SkelComp->GetSkeletalMeshAsset())`. One pointer cannot serve both. There is also **no proxy-skeletal-mesh property at all**, and no `Config/` directory in the plugin, so the one property that exists ships unset.

**Decision — add a `Category = "Simulation|Proxy"` block on `UTheatreStageSettings`:**

- `TSoftObjectPtr<USkeletalMesh> ProxySkeletalMesh` — defaults to `SKM_UEFN_Mannequin` on whichever mount D3 resolves to. Soft, not hard, because of the plugin-boundary reference D3 introduces.
- `TSubclassOf<UAnimInstance> ProxyAnimBlueprintClass` — `SandboxCharacter_Mover_ABP`.
- `TSubclassOf<UAnimInstance> ProxyPostProcessAnimBlueprintClass` — `ABP_UEFN_Mannequin_PostProcess`.
- The proxy agent-parameter overrides from D6, defaulting to unset.
- **Retain `SimulationAnimBlueprintClass`** for the existing production-mesh waypoint-take path, and **document in the header which path each property serves.** The ambiguity is the bug; a comment is the fix, and it is cheaper than renaming a `Config` property that may already be set in a show's ini.

**Add a hard validation at `MakeCharacter` time:** the anim instance class's target skeleton must match the mesh's skeleton, and a mismatch fails loudly naming both. This is the check that converts "wrong ABP silently produces a T-posed or subtly wrong performance for an entire rehearsal" into an error at spawn. It is also the strongest argument for passing the class explicitly rather than reading a global inside `MakeCharacter`: an explicit parameter makes the mismatch checkable at the one call site that knows the intent.

**Add a second hard validation, orthogonal to the skeleton-match check: fail loud on a null or unresolvable `ProxySkeletalMesh`, not only on a mismatch.** If D3 resolves to its recommended option — a separate sibling plugin — `ProxySkeletalMesh` is a `TSoftObjectPtr` pointing **across a plugin boundary**, which is D7's own stated reason for making it soft rather than hard. If the providing plugin is not enabled in a given host project, that soft pointer resolves to null and the proxy actor spawns with **no skeletal mesh at all** — silently, because the skeleton-match check has nothing to compare a null mesh against and either passes vacuously or must be skipped entirely. The two checks are not redundant: skeleton-match catches a wrong asset, this one catches a missing asset. The error message must name the expected asset path and state explicitly that the providing plugin may not be enabled — "proxy spawned with no mesh" is otherwise an extremely hard symptom to trace back to a disabled plugin. **This validation gap is created by D3's recommended option, not by an unrelated hardening pass; it is part of that option's honest cost.**

The plugin needs a new `Config/DefaultTheatre.ini` before any of these defaults can ship, since `Engine/Plugins/Theatre/Config/` does not exist (verification 14).

### D8 — `FTheatreMarkSection` gains gait/stance and acceptance radius

ADR 22 §3.1 defines `FTheatreMarkSection : FTheatreSectionBase` with `FVector MarkLocation`, `FRotator DesiredFacing`, `FString ActionId`, `FString TargetPrimPath`, plus solve results `bSolved`, `bUsedAlternative`, `ResolvedLocation`, `Rationale`. Two real gaps, both now forced by decisions above.

**Gait/stance.** D5's `PlayerInputState` wiring needs a per-mark intent to drive, and Motion Matching selects on exactly this. The mark carries `ActionId` but no locomotion intent, so today the only expressible gait is whatever `OnProduceInput` hard-codes. Add an explicit field, designed as a small `UENUM` — e.g. `ETheatreMarkGait { Walk, Run, Sprint, Crouch }` — rather than exposing the five raw bools. Reasons: the bools are a UE-input-layer detail with illegal combinations (`bWantsToSprint && bWantsToCrouch`), a director authors one intent per leg of a move, and the enum → `FPlayerInputState` mapping then lives in exactly one place and is unit-testable.

**Acceptance radius.** ADR 30 open item 2 pinned `MarkLocation` to foot-level and forbade widening `SNAP_EXTENT` (150,150,200) as a workaround, but nothing in the schema says *how close counts as arrived* — so the answer is currently an accident of `AgentRadius` (D6.3: ~60 cm). Add a per-mark acceptance radius with a documented default. A mark that must be hit precisely — a foot on a mark, a hand on a prop — declares a tight tolerance; a loose "somewhere over there" mark declares a wide one. It also feeds ADR 28 D3's mark-arrival correction frames, which currently have no notion of how much error is acceptable before correction.

**Door: one-way-ish, and say why rather than asserting it is cheap.** `FTheatreMarkSection` is a `USTRUCT` serialized into `UTheatreShots` take data, so takes authored before the change must still deserialize. Both additions are strictly additive with safe defaults — a defaulted enum value and a defaulted float — which is the specific property that keeps this out of true one-way-door territory. Reordering or renaming an existing field would not have that property.

### D9 — PROPOSED AMENDMENT to ADR 28 D1: delta-from-rest transfer

> **This section is a PROPOSAL requiring the lead's sign-off. It is NOT a decision. ADR 28 is itself still `Proposed`; nothing below is settled, and no implementation should proceed against it.**

**The problem.** ADR 28 D1 specifies a bare per-frame local-rotation copy from proxy joint to production joint with **no rest-basis alignment term**. That is correct only if the two skeletons' joint local frames agree. D1 could reasonably assume that while "Manny" was an unnamed, notionally in-house rig. D1 names `UEFN_Mannequin` — an **externally authored Epic skeleton whose rig convention Theatre does not control and cannot change**, because its Motion Matching data (the ~150 `PSD_*` databases and the 2.73 GB library behind them) is bound to it. Theatre's own convention is the Maya rig — forward +Y, right −X, up +Z — hard-coded at `theatre_py/python/querylib/get_prim_basis_vectors.py:76-79`, and the note ratifying that convention says a +X-forward UE game rig must be fixed **in the asset**. Which is exactly what is impossible here.

**State the severity precisely, because this is the part that is easy to get wrong.** ADR 28's D2 and D3 do **not** mitigate this. D2 rescales the root/pelvis joint's per-frame world-space translation *delta* only. D3 applies a *translation-only* nudge to the contact joint's declared `char_parent_joint` and explicitly leaves the contact joint's own local orientation untouched. **Neither stage touches joint orientation anywhere.** A local-frame basis mismatch is a constant rotational offset applied to every joint on every frame, so it passes through D2 and D3 entirely uncorrected. D1's missing term is not partially covered downstream — it is wholly uncovered. ADR 29 D3 step 4 already half-concedes the issue ("joint local rotation axis convention … differs by rig/DCC export") while D1 has no matching term.

**Proposed fix — delta-from-rest transfer:**

```
local_char[j][t] = rest_char[j] * (rest_proxy[j]^-1 * local_proxy[j][t])
```

Transfer the proxy joint's *deviation from its own rest pose* into the production joint's rest frame, rather than copying an absolute local rotation across two unrelated bases. Both rest poses are already readable: ADR 28 D1 already requires reading the production skeleton's `restTransforms`/`bindTransforms` for its unmapped-joint rule, so no new data source is introduced.

**The multiplication convention must be pinned in the ADR text, not left to the implementer.** As written above the formula is convention-ambiguous: USD's `Gf` types are row-vector / pre-multiplying, so in USD order the deviation term reads `local_proxy * rest_proxy^-1` and the composition reads `(…) * rest_char`, while UE's `FQuat`/`FTransform` composition reads the other way round. Both readings compile, both produce a plausible-looking animation, and only one is right — this is precisely the silently-wrong-output shape, so the ratifying decision must state the convention and the multiplication order explicitly rather than reproduce the formula and hope.

**State the limitation honestly, unprompted.** This is exact only when both rest poses represent the same *semantic* pose. An A-pose proxy against a T-pose production character has that ~45° shoulder difference absorbed as deviation-from-own-rest, which is usually but not always the intent. It is a large improvement over an unaligned copy; it is **not** a general retarget solution, and it does not recover what an IK retargeter would have given. Recommend the bone-map JSON record each skeleton's rest-pose type (e.g. `rest_pose: "a_pose" | "t_pose"`) so a mismatch is at least *detectable* and a future version-gated correction becomes possible.

**Mitigating fact, stated fairly:** the proxy never becomes a USD prim, so `get_prim_basis_vectors` is never called on it. The conflict is confined to the UE-side proxy → production rotation transfer, not to the USD basis tool or to Theatre's Maya-convention ruling for USD prims.

**Second, independent gap in the same area — flag it, it is not the same bug.** ADR 28 D1 specifies copying **local** joint rotations, and narrows `WriteSkelAnimCache` to capture proxy-space per-frame **local** joint transforms. Shipped code captures **world** transforms: `TheatreWaypointTake.cpp:257` calls `GetBoneTransform(BoneName)`, and `SkinnedMeshComponent.h:1516` defaults that overload to `RTS_World`. Nobody has reconciled the two. Writing a world-space rotation into a `UsdSkelAnimation`'s `rotations` array — which is parallel-indexed **local** joint data — stores a fully-composed pose as if it were local: plausible-looking, grossly wrong animation, no error raised anywhere in the chain. The fix is to capture with `RTS_ParentBoneSpace` (`SceneComponent.h:51`) for the transfer input, or to convert explicitly at the boundary. **Pick one and state it in the ratified text**, because both readings compile and only one is right.

**One incidental simplification to hand back.** Because the shipped capture is already world-space, ADR 28 D3 step 1's "record contact-joint world locations" needs **no new position field** — only the plant flag. D3 gets slightly cheaper.

### D10 — GAS's movement modes have a working landing site; the real prerequisites are narrower than assumed

Correct a plausible and twice-repeated wrong inference head-on, because it would otherwise become a phantom blocker. `UTheatreMoverComponent::InitializeComponent` has its `ModeFSM->RegisterMovementMode` / `RegisterGlobalTransition` / `SetDefaultMode` / `QueueNextMode` calls commented out (`TheatreMoverComponent.cpp:61-63, 76, 83, 91-92`), and it is tempting to read that as "multi-mode registration is stubbed out, therefore GAS's `BP_MovementMode_*` assets cannot be used." **That inference is wrong.** In UE 5.8 registration moved off the component (verification 11):

- `MoverComponent.cpp:115-162` — the parent's `InitializeComponent` has no FSM setup and no `RegisterMovementMode` at all.
- `MoverStandaloneLiaison.cpp:139-158` — the liaison creates the `UKinematicActorSimulation` and forwards **every** entry of `MoverComp->MovementModes` into `SimInitParams.ModesToRegister`; `:160-166` does the same for `MoverComp->Transitions`.
- `KinematicActorSimulation.cpp:22-47` — `Init()` creates its own `ModeFSM` (`:27`), calls `RegisterMovementModes` (`:30`) and `RegisterGlobalTransitions` (`:31`), and sets/queues the default mode (`:38-39`); `:225-247` registers each map entry.
- `UTheatreMoverLiaisonComponent` (`.h:15`, `.cpp:10-14`) is a behaviour-free subclass, so Theatre inherits that loop unchanged.

So the commented-out block is **vestigial pre-5.8 API that the simulation now performs**. The actual purpose of Theatre's fork is the gate at `TheatreMoverComponent.cpp:35` — `!MyWorld->IsPreviewWorld()` in place of the parent's `IsGameWorld()` (`MoverComponent.cpp:123`) — which is what makes the liaison spawn in an editor world at all. **That fork is load-bearing and must not be "cleaned up" as dead divergence.**

Because `MovementModes` and `Transitions` are both `EditAnywhere, Instanced` (`MoverComponent.h:208-209, 216-217`), GAS's Blueprint modes can be assigned with **no change to the registration path**. The genuine prerequisites, which are real and must be named:

1. **Swap `UNavWalkingMode` → `UWalkingMode` at `TheatreMoverComponent.cpp:19`** (D4; ADR 30 open item 1). Without it the character stands still forever with no error.
2. **`MovementModes` is populated only from the C++ constructor today.** Exposing it — a Blueprint subclass of `UTheatreMoverComponent`, or a settings-driven default set — is the actual wiring work. It is small.
3. **`ATheatreActor::OnMovementModeChanged` (`TheatreActor.cpp:180-205`) handles only Walking↔Falling, and only for foley/landing sounds.** New modes (Ragdoll, Slide, Flying) will register and run but fire no foley. **Cosmetic, not blocking** — listing it as a risk would overstate it.
4. **Adopting a `Falling` mode closes the gap ADR 30 open item 1 noted** ("no `Falling` mode is registered anywhere in Theatre's C++"). It comes from `BP_MovementMode_Falling`, so it is content, not C++.

### D11 — `Theatre.uplugin` under-declares its real dependencies

Adjacent to the main thread but worth recording, because it is a genuine correctness gap for any second host. `PoseSearch`, `Chooser`, `MotionWarping`, `AnimationWarping` and `SmartObjects` are enabled by `TheatreEditor.Target.cs:45-80` — the **host target** — while `Theatre.uplugin`'s own `Plugins` array declares only `USDCore`, `USDImporter`, `PythonScriptPlugin`, `Mover`, `VirtualCameraCore`, `RemoteSession`, `LiveLink`. So Motion Matching content will work in `Theatre.exe` and **silently not work in an ordinary editor project**: `MyProject.uproject` loads `Theatre` and enables neither `PoseSearch` nor `Chooser`.

Note the mitigating fact fairly: `Mover.uplugin`'s own `Plugins` array is `NetworkPrediction, MotionWarping, PoseSearch, Water, ChaosVD`, so `PoseSearch` and `MotionWarping` already arrive transitively through Theatre's existing `Mover` dependency. **`Chooser` does not** — and the chooser tables are how GAS selects which database to search.

**Decision:** declare what the plugin actually needs in `Theatre.uplugin` rather than relying on one host target's allowlist. **Door: two-way**, cheap, and it converts a silent content failure in a second host into a startup-time plugin-dependency error.

---

## Why one-way

- **D1 (proxy identity)** — one-way-ish. Every authored bone-map JSON keys off the proxy's exact joint names; changing the proxy invalidates all of them, at a cost that grows with each character mapped. Gated by `schema_version` + required `proxy_rig: uefn_mannequin` and a load-time hard-reject, which converts a silent reinterpretation into a detected migration.
- **D3 (payload placement)** — the hardest door in this ADR for whichever in-tree option is chosen. Git history is effectively permanent; a 2.73 GB commit lands in the same engine-fork repository whether it sits under `Theatre/Content/` or a sibling plugin's `Content/`, and cannot be un-cloned from every developer's machine by a later decision. This is why it is escalated rather than defaulted.
- **D6 (agent parameters)** — one-way-ish, inheriting ADR 30's classification of the geometry contract. Corridor bakes produced under different agent profiles are not comparable, and any retained baked artefact becomes silently mis-scoped across the change.
- **D8 (mark schema)** — one-way-ish. `FTheatreMarkSection` is serialized into `UTheatreShots` take data; already-authored takes must deserialize. Additive-with-defaults is the specific property that keeps it reversible.
- **D9 (transfer maths)** — proposed, and one-way in the sense ADR 28 D1 already identified: semantic changes to existing bone-map keys are one-way-ish, mitigated by `schema_version`. The rest-pose-type field is additive.
- **Two-way, deliberately not re-litigated:** D5 (internal wiring behind an existing struct), D10 items 2–4 (content assignment and cosmetic foley), D11 (a manifest edit).

---

## Rejected alternatives

**GAS's AIController + StateTree structure (D2).** Steelmanned above; rejected on five grounds, of which the decisive two are that `StateTreeMoveToTask.cpp:107` hard-codes pathfinding on with no instance-data override and `:122` offers no path-injection point, and that the whole chain bottoms out in `AAIController::MoveTo` which derefs `NavSys->GetAbstractNavData()` unconditionally (`AIController.cpp:845-848`).

**A hand-rolled waypoint driver (ADR 30 open item 1's proposal).** Rejected in D4. It would have reimplemented `UTheatrePathFollowingComponent.cpp:7-15` and the `RequestMove`/`OnRequestFinished` loop already live at `TheatreWaypointTake.cpp:265-287`, to avoid an `AIModule` dependency that `Theatre.Build.cs:29` already declares. Its one real merit — no `AIModule` types in Theatre's own reporting surface — does not pay for duplicating working code, and it would have shipped its own untested arrival logic in place of `PathFollowingComponent`'s.

**`SK_Mannequin` (UE5_Mannequins Manny/Quinn) as the proxy.** The nickname points at it; the Motion Matching data does not. The `PSD_*` databases and the 2.73 GB library are authored against `UEFN_Mannequin`.

**`SandboxCharacter_CMC_ABP`.** Theatre has no `UCharacterMovementComponent`; `ATheatreActor` drives `UTheatreMoverComponent` (`TheatreActor.cpp:27`).

**`/Game/` as the migration destination (D3).** Killed by `TheatreStageSettings.h:30-37`: the shell repoints `/Game` per show, so shared tooling placed there is either lost or duplicated per show.

**Vendoring the 2.73 GB into `Theatre/Content/` (D3).** Not rejected — *unresolved*, and escalated. It is the simplest option and the one with the worst reversal cost.

**Exposing `FPlayerInputState`'s five bools directly on the mark (D8).** Rejected: illegal combinations are expressible (`bWantsToSprint && bWantsToCrouch`), and a director authors one intent per leg, not five independent flags.

**Keeping `TheatreActor.cpp:32-34`'s literals as a documented fallback (D6).** Rejected: a fallback that produces plausible geometry is the failure mode, not the mitigation.

---

## Consequences

### Positive

- The proxy skeleton is named, so ADR 28's bone maps have a concrete authoring target and agent parameters become measurable properties of one known mesh rather than a per-character unknown (D1, D6).
- The adopted content set costs no *known* new host-target plugins; `PoseSearch`, `Chooser`, `MotionWarping`, `AnimationWarping` and `SmartObjects` are already in `TheatreEditor.Target.cs:45-80` (D2).
- The driving mechanism becomes a one-line substitution at `TheatreWaypointTake.cpp:224` instead of a new class, and reuses a completion path and a capture loop that already work (D4).
- Two silently-wrong paths are closed by design rather than by convention: agent geometry (D6) and the local-vs-world capture space (D9's second gap).
- The phantom blocker around Mover mode registration is removed, and the load-bearing reason for Theatre's `InitializeComponent` fork is written down so it survives the next cleanup pass (D10).
- `Theatre.uplugin` gaining honest dependencies converts a silent content failure in non-`Theatre.exe` hosts into a startup error (D11).

### Negative — accepted

- **D3's payload is large no matter which in-tree option wins, and the git cost is identical between them.** The engine-fork repo grows by 2.73 GB permanently either way; choosing the sibling plugin buys optionality — hosts that disable it never cook it — at the cost of a second plugin to enable, version and keep in sync, plus a cross-plugin soft asset reference that D7 must now hard-validate against resolving to null.
- **D4 is unproven.** No engine code has ever driven the polyline `FNavigationPath` through `UPathFollowingComponent`. Every guard is derived statically. First run may fail in a way none of the six requirements anticipates.
- **D6 invalidates any existing baked corridor artefact.** Agent geometry changes, so prior bakes are not comparable and must be regenerated.
- **D8's gait enum cannot express orthogonal stance.** `ETheatreMarkGait { Walk, Run, Sprint, Crouch }` collapses two axes into one: crouch-walk versus crouch-idle is inexpressible. This is a deliberate trade of expressiveness for a mapping that cannot produce illegal bool combinations. If crouch-while-moving turns out to be a required beat, the enum becomes a small struct — additive, and cheap while the field is still defaulted.
- **D9, if ratified, is not a general retarget.** An A-pose proxy against a T-pose production character absorbs the difference as deviation-from-rest. Better than an unaligned copy; not equivalent to an IK retargeter.
- **New GAS movement modes fire no foley** until `OnMovementModeChanged` (`TheatreActor.cpp:180-205`) is extended. Cosmetic.
- **`SimulationAnimBlueprintClass` and `ProxyAnimBlueprintClass` coexist**, which is one more property a show can set wrongly. Mitigated by the `MakeCharacter` skeleton-match validation, not eliminated.

### Deferred

- `SuggestedMovementMode` mapping from mark data (D5) — no mark declares a mode until D8's schema lands with a vocabulary.
- Extending foley to Ragdoll/Slide/Flying (D10 item 3).
- Blueprint-asset dependency audit of `SandboxCharacter_Mover_ABP` and the chooser tables against `AnimationLocomotionLibrary`, `Locomotor`, `AnimationLayering`, `MovieSceneAnimMixer`, `CurveExpression`, `GameplayInteractions` (open items 5, 6).
- Non-biped and multi-contact-per-limb retarget — still ADR 28 D4's stated v1 boundary.

---

## Open items

1. **D3: which of three placement options carries the ~2.73 GB animation library** — `Engine/Plugins/Theatre/Content/`, a sibling `Engine/Plugins/TheatreProxyAnimation/` (recommended), or out-of-tree. The primary unratified question in this ADR. The mount-point ruling (`/Theatre/`-style, never `/Game/`) stands; the placement question does not, and it now turns on optionality and cook/package cost, not git size — which is identical between the two in-tree options.
2. **The polyline `FNavigationPath` live spike (D4).** Zero production mileage anywhere in the engine (verification 7). Well-evidenced, not proven. The user owns builds; nothing in this ADR has been compiled or run.
   - **Resolved, not open — kept here so nobody re-opens a settled fact.** An earlier pass flagged that `FNavigationPath::IsValid()` requires `bUpToDate` (`NavigationData.h:94-96`) while the polyline constructor's `MarkReady()` (`:161-164`) sets only `bIsReady`, raising the possibility that a freshly constructed polyline path is invalid on arrival and parks `RequestMove` in `Waiting`. **Checked directly against source. Does not hold.** `NavigationPath.cpp:72-82` — `FNavigationPath::InternalResetNavigationPath()` sets `bUpToDate = true` at `:78` (and `bIsReady = false` at `:79`). `NavigationPath.cpp:43-68` — the polyline constructor calls `InternalResetNavigationPath()` at `:57` and *then* `MarkReady()` at `:58`, and assigns `Base = InBase` at `:60`, after the reset clears it at `:76`. At return, `bUpToDate == true` and `bIsReady == true`; `IsValid()` (`NavigationData.h:94-96`) therefore holds for **any polyline of two or more points**. The only remaining validity precondition is the `PathPoints.Num() > 1` conjunct — a single-point polyline is invalid — which D4 already requires be rejected before `RequestMove` is called. D4's other traps (`Base = nullptr`, bare `FNavigationPath` over `FNavMeshPath`, never setting `CustomNavLinkId`, no `DestinationActor`, zero production mileage) are unaffected by this and stand exactly as written.
3. **`ProxySkeletalMesh`'s default value cannot be written until item 1 resolves**, because the asset path depends on the chosen mount (`/Theatre/…` versus `/TheatreProxyAnim/…`). D7's block can be added with the property left unset; the ini default waits.
4. **Rest-pose semantic type (A-pose versus T-pose) is unmeasured** for `UEFN_Mannequin` and for every production character. D9's stated limitation cannot be assessed — let alone bounded — without it. This is a measurement, not a design question.
5. **`AnimationLocomotionLibrary` is absent from `TheatreEditor.Target.cs:45-80`** but enabled in GAS. Whether `SandboxCharacter_Mover_ABP` or the `CHT_PoseSearchDatabases*` chooser tables depend on it is **not verified**. A Blueprint-asset dependency audit is a concrete pre-implementation check before the ABP is expected to load — not an assumption to carry.
6. **`Locomotor`, `AnimationLayering`, `MovieSceneAnimMixer`, `CurveExpression`, `GameplayInteractions`** are enabled in GAS; which of them the adopted subset actually needs is unverified. Same audit as item 5. Note that `MovieSceneAnimMixer` and `DrawDebugLibrary` *are* already in the host target; the other four are not.
7. **No `Config/` directory exists in the plugin** (`Engine/Plugins/Theatre/Config/`), so every D7 default requires a new `Config/DefaultTheatre.ini` before it ships. Until then `SimulationAnimBlueprintClass` and all new proxy properties are unset at runtime.
8. **`.crew/orgbrain/` does not exist in this repo**, so the escalate skill's prior-ruling lookup is unrunnable here. Infrastructure drift, flagged rather than worked around.
9. **Carried forward from ADR 30:** its open item 4 (path-curve rendering via `PersistentLineBatcher`, unconfirmed in `Theatre.exe`), open item 5 (`Navmesh` module availability, not compile-verified), open item 6 (`ue_bridge.find_stage_actor()` uses the broken `EditorLevelLibrary.get_all_level_actors()`).

---

## Ratification checklist for the lead

1. [ ] **D3 — the one that must be answered first.** Three options for the ~2.73 GB / 2345-file animation library: **(a)** `Engine/Plugins/Theatre/Content/`, **(b)** a sibling `Engine/Plugins/TheatreProxyAnimation/` (`/TheatreProxyAnim/`) **[recommended]**, **(c)** out-of-tree. Decided on optionality and cook/package cost, not git size — (a) and (b) carry identical git-history cost, since the repository root is the engine fork, not the plugin. The mount-point ruling is already yours; this is not. Nothing in D7 can get a default value until this lands (open items 1, 3); D7 also gains a hard null-mesh check because (b) makes `ProxySkeletalMesh` a cross-plugin soft reference.
2. [ ] **D1** — the proxy is `SK_UEFN_Mannequin`/`SKM_UEFN_Mannequin`, and "Manny" in ADR 22/24/25/28/29/30 is retroactively read as `UEFN_Mannequin`, explicitly **not** the `SK_Mannequin` also present in GAS. `proxy_rig` becomes a required `uefn_mannequin`.
3. [ ] **D2** — adopt the named content set and the input-state *pattern*; reject `AIC_NPC_SmartObject`, all `ST_*`/`STT_*` assets, `BPI_SandboxCharacter_Pawn`, `SandboxCharacter_CMC_ABP`, and the non-UEFN skeletons. Accepts that ground 4's "no new host-target plugins" is contingent on open items 5–6.
4. [ ] **D4 and the reversal of ADR 30 open item 1** — drive rehearsal through the shipped `UTheatrePathFollowingComponent` with a polyline `FNavigationPath`, not a new driver class. Accepts all six hard requirements, the corrected `UpdatePathSegment:1053-1058` citation, and that this is an **unproven live spike** with a live sub-question (open item 2).
5. [ ] **D6 — the correction to ADR 30 D5.** Accepts that ADR 30 D5's "read from the proxy's capsule" is factually wrong (no capsule; three hard-coded literals at `TheatreActor.cpp:32-34`), that ADR 30's quoted corridor arithmetic describes a different agent (312 not 328 cm), that Recast `walkableHeight` is the severe consequence, and that the fix is measure-or-configure with the literals **deleted** and an explicit measured-flag guard — not literals-as-fallback.
6. [ ] **D7** — the `Simulation|Proxy` settings block, retaining `SimulationAnimBlueprintClass` for the production path with documented ownership, plus the hard skeleton-match validation at `MakeCharacter` time.
7. [ ] **D8** — `FTheatreMarkSection` gains a gait/stance enum and a per-mark acceptance radius, both additive-with-defaults; accepts the named expressiveness cost of collapsing crouch into the gait axis.
8. [ ] **D9 — PROPOSAL ONLY, do not tick as a decision without an explicit answer to each of:** (a) adopt delta-from-rest, yes or no; (b) if yes, **which multiplication convention and order** the ratified text pins; (c) which fix for the local-vs-world capture contradiction (`RTS_ParentBoneSpace` at capture, or an explicit boundary conversion); (d) whether `rest_pose` is added to the bone-map schema. Items (b) and (c) are silently-wrong-output forks and must not be left to the implementer.
9. [ ] **D10** — accepts that the commented-out FSM block in `TheatreMoverComponent::InitializeComponent` is vestigial pre-5.8 API, that the `!IsPreviewWorld()` gate at `:35` is the load-bearing fork and is not to be cleaned up, and that the real prerequisites are the `UWalkingMode` swap plus exposing `MovementModes`.
10. [ ] **D11** — `Theatre.uplugin` declares its real dependencies rather than relying on `TheatreEditor.Target.cs`'s allowlist; `Chooser` specifically does not arrive transitively via `Mover`.
11. [ ] **Open items 1–9 acknowledged as unresolved**, in particular that items 4, 5 and 6 are measurements and audits that must precede implementation, and item 8 is infrastructure drift.

> **Ratification record:** _pending._
