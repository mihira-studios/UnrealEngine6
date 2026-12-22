# 38 — Preflight investigation & plan for brief 37

**Status: INVESTIGATION COMPLETE, PLAN PROPOSED — pending lead ratification.**
Written 2026-09-03 against `37-brief-proxy-movement-component-and-traversal.md` (DRAFT). Zero source files
were modified, nothing was compiled, git was not touched. Every static finding below is labelled
`MECHANISM` (what the code does, with `file:line`) or `HYPOTHESIS` (what it implies at runtime, with the
probe that settles it). This labelling is not decoration — this initiative has burned **four builds** on
confident static engine-source reads that were wrong (36 § 0a RESULT), and nothing in this document is a
substitute for a probe.

**This document does not amend brief 37 or any ADR.** It reports what is source-readable, proposes a
sequence, and attacks the brief. Where it contradicts the brief, the brief still stands until the lead
rules.

---

## Run-state ledger

| Step | Owner | State | Evidence |
|---|---|---|---|
| Ingest brief 37, worklist 36 Part 0/0a, index 00 | lead agent | ✅ complete | this document |
| Item 1 — `INavMovementInterface` contract | unreal-engineer (opus) | ✅ complete | §1 |
| Item 2 — A′ precondition gate list + probes | unreal-engineer (opus) | ✅ complete | §2 |
| Item 3 — `UMoverComponent` query surface + lead checklist | unreal-engineer (opus) | ✅ complete | §3 |
| Item 4 — `IPoseSearchTrajectoryPredictorInterface` | unreal-engineer (opus) | ✅ complete | §4 |
| Item 5 — root-motion consumption | unreal-engineer (opus) | ✅ complete | §5 |
| Item 6 — stale-fork audit | unreal-engineer (sonnet) + lead agent follow-up | ✅ complete — **brief's framing corrected, candidate downgraded** | §6 |
| Item 7 — `AActor` → `APawn` impact | unreal-engineer (opus) | ✅ complete — **recommends against D7** | §7 |
| Item 8 — plugin config plumbing | unreal-engineer (sonnet) | ✅ complete — **two brief corrections** | §8 |
| Part 2 — sequenced plan | lead agent | ✅ complete | §9 |
| Part 3 — pushback | lead agent | ✅ complete | §10 |
| Decision requests routed to lead | lead agent | ⏳ **awaiting ruling — 5 items** | §11 |

**Nothing here is built. Nothing here is compiled. No decision in §11 has been resolved.**

---

## Corrections to brief 37's own text (read these first)

Four factual errors in the brief, all found incidentally. None sinks it; all three of the last ones
change work estimates.

| # | Brief says | Actually | Impact |
|---|---|---|---|
| C1 | `UTheatreStageSettings` is `UPROPERTY(Config)` at `TheatreStageSettings.h:57` — implied `Config = Editor` by context | `UCLASS(Config=Theatre, DefaultConfig, DisplayName = "Theatre Stage Settings")` at `TheatreStageSettings.h:14`. `MECHANISM`. | The ini is `DefaultTheatre.ini`, section `[/Script/Theatre.TheatreStageSettings]`. Not `DefaultEditor.ini`. §8 |
| C2 | (implied soft reference) | `TSubclassOf<UAnimInstance> SimulationAnimBlueprintClass` — a **hard** class reference. `MECHANISM`, `TheatreStageSettings.h:56-57`. | Resolved eagerly during CDO construction at module load. Different risk profile from a soft pointer. §8 |
| C3 | ADR 35 D7 / D2 field list names `FPoseSearchQueryTrajectory` / `FPoseSearchQueryTrajectorySample` | **Those types no longer exist in 5.8.** Renamed and **moved to the Engine module** in 5.7: `FTransformTrajectory` / `FTransformTrajectorySample`, `Source\Runtime\Engine\Public\Animation\TrajectoryTypes.h:18,46`. Redirects in `Plugins\Animation\PoseSearch\Config\DefaultPoseSearch.ini`. `MECHANISM`. | The predictor's `.Build.cs` needs `Engine`, not `PoseSearch`, for the type. Any ADR 35 text naming the old types is stale. §4 |
| C4 | "`ModeFSM` moved to `UKinematicActorSimulation`, so movement modes are registered with nothing" | `ModeFSM` did move (confirmed, `KinematicActorSimulation.h:115`), but the current engine's `UMoverComponent::InitializeComponent` **never registered modes in the first place**. Registration lives in `UMoverStandaloneLiaisonComponent::InitializeComponent` → `UKinematicActorSimulation::Init()` — both **inherited unmodified** by Theatre. `MECHANISM`. | The fork's commented FSM block is *redundant*, not a skipped registration path. The fifth candidate is weaker than the brief states. §6 |

---

## §1 — `INavMovementInterface`'s minimal contract

`Source\Runtime\Engine\Classes\GameFramework\NavMovementInterface.h`; shared defaults in
`Source\Runtime\Engine\Private\NavMovementInterface.cpp`.

`MECHANISM` — **29 pure virtuals** (`= 0`). The interface has **zero storage**. The only partial base is
`UNavMovementComponent`, which derives from `UMovementComponent` and drags in `UpdatedComponent` — not a
usable base for a Mover-free kinematic component. **The correct precedent is `UNavMoverComponent`**
(`Plugins\Experimental\Mover\Source\Mover\Public\DefaultMovementSet\NavMoverComponent.h:27`):
`UActorComponent + INavMovementInterface`, no `UMovementComponent`.

`MECHANISM` — the implementor **must be a `UObject`**: `PathFollowingComponent.h:452` stores it as
`TWeakInterfacePtr<INavMovementInterface>`, `PathFollowingComponent.cpp:706` does
`Cast<IPathFollowingAgentInterface>(this)`, `NavMovementInterface.cpp:19` does `Cast<UObject>(this)`.

### The 14 methods `UPathFollowingComponent` actually calls

| Interface method | Call sites in `PathFollowingComponent.cpp` | When |
|---|---|---|
| `GetFeetLocation()` | 421, 443, 510, 566, 593, 865, **991**, **1123**, 1166, 1213, 1297 | hottest call in the component — 991 = every `UpdatePathSegment`, 1123 = every `FollowPathSegment` |
| `CanStopPathFollowing()` via `HasMovementAuthority()` (`h:372`) | 505, 625, **992** | every tick |
| `CanStartPathFollowing()` | 1923 | `IsPathFollowingAllowed` |
| `GetNavAgentPropertiesRef() const` | 704, 735, 745 | bind / nav-data events |
| `SetPathFollowingAgent` | 696, 706 | bind/unbind |
| `GetPathFollowingAgent` | 694 | unbind |
| `GetLocation()` | 712, 736 | **only inside `if (NavSys)` — dead in Theatre** |
| `GetOwnerAsObject()` | 405, 407; `NavMovementInterface.cpp:33` | `RequestMove`, `GetNavLocation` |
| `GetSimpleCollisionCylinder` | 233, 564, 1322, 1443 | reach tests / blocked logging |
| `GetSimpleCollisionCylinderExtent` | 1739 | `GetCurrentNavLocation` |
| `GetUpdatedObject()` | 1395 | `DebugReachTest` only |
| `GetFeetLocationBased()` | **1602** | `UpdateBlockDetection`, per `BlockDetectionInterval` |
| `GetMaxSpeedForNavMovement()` | 1649 | `UpdateDecelerationData` **only** |
| **`RequestPathMove`** | **1149** | only if `bUseAccelerationForPaths == true` |
| **`RequestDirectMove`** | **1151/1159** | else-branch, requires `DeltaTime != 0.f` |

### Never called by `UPathFollowingComponent` — stubbable to constants for A′ phase 1

`MECHANISM` — `GetForwardVector`, `UpdateNavAgent`, `ResetMoveState`, `GetVelocityForNavMovement`,
`IsCrouching`, `IsFalling`, `IsMovingOnGround`, `IsSwimming`, `IsFlying`, `StopMovementImmediately`
(directly), `StopActiveMovement`. These appear only in
`Private\Navigation\CrowdFollowingComponent.cpp` (57, 346, 392, 980-981, 1066-1067), which requires a
`UCrowdManager` Theatre does not have.

**Real implementation burden: ~14 live methods, not 29.**

### Do NOT re-implement (usable defaults exist)

`StopActiveMovement` (`NavMovementInterface.cpp:9`), `StopMovementKeepPathing` (`:23`),
`GetNavLocation` (`:31`), `GetPathFollowingBrakingDistance` (`:37`), `SetFixedBrakingDistance` (`:43`),
`UseAccelerationForPathFollowing` (`:53`), `CanEverCrouch/Jump/MoveOnGround/Swim/Fly` (`h:149-161`).

### State the implementor must own

`MECHANISM` — both structs are member data on the implementor; the interface stores nothing.
- `FNavMovementProperties` — `Classes\AI\Navigation\NavigationTypes.h:418`. Defaults:
  `FixedPathBrakingDistance = 0` (`:424`), **`bUpdateNavAgentWithOwnersCollision = true` (`:428`)**,
  **`bUseAccelerationForPaths = false` (`:432`)**, `bUseFixedBrakingDistanceForPaths = false` (`:436`),
  `bStopMovementAbortPaths = true` (`:440`).
- `FNavAgentProperties` (`:445`) — only `AgentRadius` is read directly by PathFollowing
  (`PathFollowingComponent.cpp:705` → `MyDefaultAcceptanceRadius = AgentRadius * 0.1f`).

`HYPOTHESIS` — with `bUseAccelerationForPaths` defaulting false, the engine calls **`RequestDirectMove`**,
not `RequestPathMove`. Probe: log both, plus one `BeginPlay` log of
`GetNavMovementProperties().bUseAccelerationForPaths`. This matters more than it looks — see §2's
velocity trap.

### NavSys / NavigationData / APawn structural assumptions

`MECHANISM`:
- **Null `UNavigationSystemV1` is benign.** `PathFollowingComponent.cpp:708-724` wraps all `MyNavData`
  acquisition in `if (NavSys)`; `:728-756` binds `OnNavigationInitDone` / `OnNavDataRegistered` only
  inside that block, so they never fire. No error.
- **Two unguarded `NavSys` derefs** at `:932-933` and `:961-962`, reachable **only** when
  `FNavPathPoint::CustomNavLinkId != FNavLinkId::Invalid`. This is a latent **crash**, not a no-op —
  which is why brief 37's non-goal and D4 requirement 4 are correct and must be test-enforced.
- **`ANavigationData`:** `MyNavData->Raycast` (`:1056`) is guarded by `bMoveToGoalClampedToNavigation`,
  which defaults false (`:162`). `Path->GetNavigationDataUsed()` (`:846`) is null-tolerant.
- **`INavAgentInterface` is owner-side and load-bearing.** `INavMovementInterface::GetNavLocation()`
  (`NavMovementInterface.cpp:33`) casts `GetOwnerAsObject()` to `INavAgentInterface` and returns
  `FNavigationSystem::InvalidLocation` if absent. `GetCurrentNavLocation()` (`:1733`) depends on it.
  **The new proxy actor must implement `INavAgentInterface`** whatever its base class.

---

## §2 — The A′ precondition, statically: gate list and probe points

**This section does not predict that A′ works.** It enumerates gates and names the probe for each. The
runtime answer requires a build, which is the lead's.

`K` = state Theatre demonstrably has. `U` = unknown.

### Phase 1 — `RequestMove` (`PathFollowingComponent.cpp:351`)

| # | Gate | Line | Fails how | K/U |
|---|---|---|---|---|
| G1 | `ResourceLock.IsLocked()` | 356 | returns `InvalidRequest`, VLOG only | K |
| G2 | `!InPath.IsValid() \|\| UseAcceptanceRadius < 0.0f` | 363 | `InvalidRequest`, VLOG only | K — `TheatreNavDrive.cpp:554` pre-validates |
| G3 | `!UpdateMovementComponent()` | **370** | `InvalidRequest`, VLOG only | **defective in Theatre — see below** |
| G4 | `CurrentRequestId == MoveId` after `OnPathUpdated()` | 432 | silently skips all setup, status stays Idle | K (`OnPathUpdated` empty at `:633`) |
| G5 | `!bIsUsingMetaPath && Path.IsValid() && Path->IsValid()` | **450** | else → `SetStatus(Waiting)`, returns a **valid** id, never moves | K — bare `FNavigationPath` self-`MarkReady`s |

### Phase 2 — `SetMoveSegment` (`:897`), reached from `:456`

| # | Gate | Line | Fails how | K/U |
|---|---|---|---|---|
| G6 | `PathInstance != nullptr && IsValidIndex(SegmentStartIndex) && IsValidIndex(EndSegmentIndex)` | **904** | **entire function silently returns**; `CurrentDestination` keeps its previous value | K for a 2-point path |
| G7 | `PathPt1.CustomNavLinkId != Invalid` | 930 | **unguarded `NavSys->` deref → crash** | K (Invalid) |
| G8 | `PathPt0.CustomNavLinkId != Invalid` | 959 | same | K (Invalid) |

### Phase 3 — `TickComponent` (`:675`)

| # | Gate | Line | Fails how | K/U |
|---|---|---|---|---|
| G9 | component ticks at all | ctor `:129-134` — `bTickComponentOnlyWhenMoving = (StaticClass()==GetClass())` → **false for the Theatre subclass**, so `bStartWithTickEnabled` and `bAutoActivate` both true | — | K |
| G10 | editor-world tick gate | `TheatrePathFollowingComponent.cpp:17` sets `bTickInEditor = true`; also OR'd past by `ATheatreActor::ShouldTickIfViewportsOnly()` (`TheatreActor.h:66`) | — | K |
| G11 | `Status == EPathFollowingStatus::Moving` | 679, **685** | no-op, **no log** | U — depends on G5 |

### Phase 4 — `UpdatePathSegment` (`:977`), runs first

| # | Gate | Line | Fails how | K/U |
|---|---|---|---|---|
| G12 | `Path.IsValid() && NavMovementInterface.IsValid()` | **983** | `OnPathFinished(Aborted, InvalidPath)` — **this one IS logged** | U |
| G13 | `bCanUpdateState = HasMovementAuthority()` = `CanStopPathFollowing()` | **992** (`h:372`) | if the impl returns false, **every finish/segment/block check is skipped forever, silently** | U — `UNavMoverComponent` returns true (`NavMoverComponent.cpp:261`) |
| G14 | `bCollidedWithGoal` / `HasReachedDestination` / `HasReachedCurrentTarget` | 1033/1039/1076 | ends the move | U — depends on `GetFeetLocation()` sanity |
| G15 | `UpdateBlockDetection() && IsBlocked()` | 1095-1096 | `OnPathFinished(Blocked)` | observed in 0a |

### Phase 5 — `FollowPathSegment` (`:1116`) — the target

| # | Gate | Line | Fails how | K/U |
|---|---|---|---|---|
| G16 | `!Path.IsValid() \|\| NavMovementInterface == nullptr` | **1118** | **returns silently, no log at all** | U |
| G17 | `bAccelerationBased = UseAccelerationForPathFollowing()` | **1129** | selects branch | K (false by default) |
| G18a | → `RequestPathMove(CurrentMoveInput)` | **1149** | — | not the default path |
| G18b | `else if (DeltaTime != 0.f)` → `RequestDirectMove(MoveVelocity, bNotFollowingLastSegment)` | **1151 / 1159** | `DeltaTime == 0` returns with **no call and no log** | K |

`MECHANISM` — `bStopMovementOnFinish` (`:1134`) and the deceleration branch exist **only inside the
acceleration path**; they cannot gate `RequestDirectMove` at all.

### Silent no-op sites, ranked by expense

1. **`:1118`** — `FollowPathSegment` early-return, no VLOG, no counter. Interface goes null mid-move ⇒
   healthy `Status == Moving` and zero calls forever.
2. **`:904`** — `SetMoveSegment` whole-body skip. `CurrentDestination` retains its previous value, so
   `FollowPathSegment` keeps driving toward a **stale point**. Movement happens, to the wrong place.
3. **`:450`** — invalid path parks in `Waiting` with a valid request id. Already documented at
   `TheatreNavDrive.cpp:327-334`.
4. **`:992`/`h:372`** — `CanStopPathFollowing() == false` freezes the FSM with no log.
5. **`:1151`** — `DeltaTime == 0` skips the call.

### A defect in shipped Theatre code, found en route — fix regardless of A′

`MECHANISM` — `Source\Theatre\Private\Components\TheatrePathFollowingComponent.cpp:20-28`:

```cpp
if (AActor* Actor = GetOwner())
{
    SetNavMovementInterface(Actor->FindComponentByInterface<INavMovementInterface>());
    return true;   // <-- true even when FindComponentByInterface returned nullptr
}
```

The engine base returns `(NavMovementInterface != nullptr)` (`PathFollowingComponent.cpp:1518`). The
override converts G3's clean, logged rejection at `:372` into: request accepted → status `Moving` →
first tick aborts at `:983`. **Fix: `return NavMovementInterface.IsValid();`** — one line, and it
restores the only cheap early failure signal in the whole chain.

### Probes — what to log, where, what each proves

All in Theatre-owned code. No engine edits. **One build covers the whole set.** The lead runs them.

| Probe | Where | Log | Proves / disproves |
|---|---|---|---|
| **P1 — THE A′ PRECONDITION** | the new component's `RequestDirectMove` and `RequestPathMove` | `"[NavMove] RequestDirectMove v=%s \|v\|=%.1f forceMax=%d frame=%llu"`, same for `RequestPathMove` | **Settles A′ outright.** Absent ⇒ the chain never reaches nav-movement, A′ collapses. Present ⇒ it does, and Mover was the only break. |
| P2 | `UTheatrePathFollowingComponent::UpdateMovementComponent` | `"found=%s -> returning %d"` | catches the unconditional-`true` defect firing |
| P3 | override `TickComponent`, log **before** `Super::` | `"status=%d pathValid=%d navIfaceValid=%d dt=%.4f"`, throttled 1 Hz | separates G11 / G12 / G16 / G18b — four silent gates — in one line |
| P4 | same tick log | `"feet=%s target=%s"` from `GetFeetLocation()` / `GetCurrentTargetLocation()` | detects the `InvalidLocation` trap below |
| P5 | override `SetMoveSegment` | entry + `MoveSegmentStartIndex/EndIndex` + `*CurrentDestination` | detects G6's silent whole-body skip |
| P6 | one-shot at `RequestMove` return | `"bUseAccelForPaths=%d canStop=%d numPathPoints=%d"` | pins G13 and G17 |

### Two hypotheses that put pressure on the 0a premise — do not treat as conclusions

`HYPOTHESIS (high confidence, still unprobed)` — **`RequestDirectMove` was probably already being called
during the 2026-09-03 runs.** The observed `EPathFollowingResult::Blocked` can only be produced at
`:1111`, which requires `NavMovementInterface.IsValid()` (`:1591`), `Status == Moving` (`:1084`) and
`bCanUpdateState` (`:1083`), and requires 10 samples at 0.5 s intervals (ctor `:138-140`), i.e. ≥5 s of
ticking. On each of those ticks `FollowPathSegment` ran immediately after (`:688`) with only the `:1118`
guard, which the same facts satisfy, and fell into `:1159`. **Probe: P1. Do not build on this inference —
that is precisely the mistake this project has paid for four times.**

`HYPOTHESIS (the objection that matters)` — **the 0a "PathFollowing worked fine" premise is one
measurement away from being partly wrong.** `UNavMoverComponent::GetFeetLocation()` returns
`FNavigationSystem::InvalidLocation` when `MoverComponent` is invalid
(`NavMoverComponent.cpp:137-148`). A constant `InvalidLocation` makes every block-detection sample
identical → all-zero deviations → **`IsBlocked()` returns true** (`:1560-1584`). So "block-detected
correctly" and "feet location was garbage for 4.4 s" are **observationally identical**. If it was
garbage, `MoveVelocity = (CurrentTarget - FLT_MAX·1)/dt` at `:1153`, and
`UNavMoverComponent::RequestDirectMove` (`:218-243`) would have cached it without complaint. **Probe:
P4.** This does not sink A′ — but A′ is being sized on that premise, and brief 37 and worklist 36 both
state it as established.

### The trap A′ will hit on its first build

`MECHANISM` — `PathFollowingComponent.cpp:1153` computes
`MoveVelocity = (CurrentTarget - CurrentLocation) / DeltaTime` — **by construction, the velocity that
covers the entire remaining segment in one frame.** `UPathFollowingComponent` never clamps it.
`GetMaxSpeedForNavMovement()` is consulted only for deceleration (`:1649`) and only when
`bStopMovementOnFinish`. `UNavMoverComponent` clamps only in the falling branch
(`NavMoverComponent.cpp:229`); the ground clamp lived **downstream in the Mover simulation, which A′
deletes.**

`HYPOTHESIS` — a component that naively does `Location += Velocity * dt` will **snap to each waypoint in
a single frame**: it will look like it "works," and the proxy will teleport along the polyline. Probe: P1
logging `|v|` — expect tens of thousands of cm/s.

**Consequence for the design, and it is a real one: the only usable content of `RequestDirectMove`'s
argument is its *direction*. Its magnitude is garbage by construction.** The A1.2 derived speed profile
must supply the magnitude. That is a decision the brief has not made — see §11 DR-1 and §10 attack A2.

---

## §3 — `UMoverComponent`'s query surface, and the lead's editor checklist

### The brief's kill-shot dichotomy is a false partition

The brief asks: "direct component accessors, or a cached sync-state struct?" — with "accessors ⇒ a small
adapter; sync-state structs ⇒ the no-networking-so-simpler premise takes a real haircut."

`MECHANISM` — **the accessors *are* thin readers of the same cached sync-state pointer:**

```cpp
// Plugins\Experimental\Mover\Source\Mover\Private\MoverComponent.cpp:2202
FVector UMoverComponent::GetVelocity() const
{ if (LastMoverDefaultSyncState) return LastMoverDefaultSyncState->GetVelocity_WorldSpace(); return FVector::ZeroVector; }
```

`LastMoverDefaultSyncState` is a cached `const FMoverDefaultSyncState*` (`MoverComponent.h:856`);
`GetSyncState()` returns `MoverSyncStateDoubleBuffer.GetReadable()` (`MoverComponent.cpp:2543`). **Both
routes read the same struct.** Which route the ABP took changes the *adapter shape*, not the data we must
publish. The question is still worth asking — but it is not the sizing question the brief thinks it is.

### And the largest ABP-relevant block is neither route — it is gameplay tags

`MECHANISM` — every character-state predicate is a tag lookup:

```cpp
// Private\DefaultMovementSet\CharacterMoverComponent.cpp:94
bool UCharacterMoverComponent::IsOnGround() const { return HasGameplayTag(Mover_IsOnGround, true); }
```

Same shape for `IsFalling` (`:84`), `IsFlying` (`:79`), `IsAirborne` (`:89`), `IsSwimming` (`:99`),
`IsCrouching` (`:74`), `CanActorJump` (`:119`). Tags are declared at `Private\MoverTypes.cpp:17-25` and
**added by movement modes** — `WalkingMode.cpp:24` does `GameplayTags.AddTag(Mover_IsOnGround)`,
`FallingMode.cpp:30-31` likewise.

**Consequence for the one-way door: if the ABP reads state through those predicates, our replacement
satisfies the entire block by publishing one `FGameplayTagContainer` plus a
`HasGameplayTag(Tag, bExact)` predicate.** No floor check, no FSM, no sync state. That is materially
cheaper than either branch the brief posits. `IsSlopeSliding` is the sole exception (below).

### Direct `BlueprintCallable` / `BlueprintPure` accessors

On `UMoverComponent` (`Public\MoverComponent.h`) — all `MECHANISM`:

| BP node | Line | Returns | Notes |
|---|---|---|---|
| `Get Velocity` (Pure) | 526 | `FVector` | world cm/s |
| `Get Movement Intent` (Pure) | 530 | `FVector` | world dir, magnitude 0–1 — **not acceleration** |
| `Get Target Orientation` (Pure) | 534 | `FRotator` | falls back to actual orientation (`:2224`) |
| `Get Movement Mode Name` (Pure) | 548 | `FName` | |
| `Get Next Movement Mode Name` (Pure) | 552 | `FName` | |
| `Get Movement Mode` (Pure) | 556 | `const UBaseMovementMode*` | handing this out drags in the Mover module |
| `Get Movement Base` / `...Bone Name` (Pure) | 560 / 564 | `UPrimitiveComponent*` / `FName` | |
| `Try Get Floor Check Hit Result` (Pure) | 590 | `bool` + `FHitResult&` | **only the `FHitResult`** — see below |
| `Get Up Direction` | 449 | `FVector` | |
| `Get Gravity Acceleration` | 435 | `FVector` | cm/s² world |
| `Get Predicted Trajectory` | 544 | `TArray<FTrajectorySampleInfo>` | the expensive one, §3 last table |
| `Get Future Trajectory` | 539 | same | **DEPRECATED 5.5** |
| `Get Gameplay Tags` (Pure) | 693 | `FGameplayTagContainer` | |
| `Has Gameplay Tag` (Pure) | 704 | `bool` | `(Tag, bExactMatch)` |
| `Has Gameplay Tag In State` (Pure) | 715 | `bool` | takes an `FMoverSyncState` |
| `Get Sync State` (Pure) | 573 | `const FMoverSyncState&` | the struct route |
| `Get Last Input Cmd` (Pure) | 582 | `const FMoverInputCmdContext&` | |
| `Get Last Time Step` (Pure) | 586 | `const FMoverTimeStep&` | |
| `Get Sim Blackboard` (Pure) | 594 | `const UMoverBlackboard*` | **dead end in BP** — see below |
| `Get Updated Component` | 499 | `USceneComponent*` | |
| `Get Primary Visual Component` | 511 | `USceneComponent*` | **what the predictor reads** — §4 |
| `Get Base Visual Component Transform` | 465 | `FTransform` | |
| `Has Valid Cached State` / `...Input Cmd` | 569 / 578 | `bool` | **DEPRECATED 5.6 — presence dates the ABP** |

On `UCharacterMoverComponent` (`Public\DefaultMovementSet\CharacterMoverComponent.h`) — the likely ABP
surface: `Is On Ground` (`:71`), `Is Falling` (`:63`), `Is Airborne` (`:67`), `Is Flying` (`:59`),
`Is Swimming` (`:75`), `Is Slope Sliding` (`:79`), `Is Crouching` (`:55`), `Can Actor Jump` (`:83`),
`Get Crouch Intent` (`:103`), `OnStanceChanged` (`:107`, BlueprintAssignable).

BP-visible properties: `MovementModes` (`:209`), `StartingMovementMode` (`:213`), `SmoothingMode`
(`:929`), `WorldToGravityTransform` / `GravityToWorldTransform` (`:998` / `:1005`).
Bindable delegates: `OnMovementModeChanged` (`:128`), `OnPostFinalize` (`:157`), `OnPostSimulationTick`
(`:120`), `OnTeleportSucceeded` (`:132`), `OnGameplayTagAdded` / `Removed` (`:145` / `:149`).

### Struct-shaped access

`MECHANISM` — `FMoverSyncState` (`Public\MoverSimulationTypes.h:228`) BP members: `MovementMode`
(`:236`), `LayeredMoves` (`:240`), `LayeredMoveInstances` (`:244`), `MovementModifiers` (`:248`),
`SyncStateCollection` (`:251`). **There is no scalar velocity or location on `FMoverSyncState` itself.**

`MECHANISM` — the payload is `FMoverDefaultSyncState` (`Public\MoverDataModelTypes.h:148`). Fields are
`protected` but `UPROPERTY(BlueprintReadWrite)`, so they **are** BP-breakable: `Location` (`:154`),
`Orientation` (`:158`), `Velocity` (`:162`), `AngularVelocityDegrees` (`:166`) — **all four are
base-space if a movement base is set, world otherwise** — plus `MoveDirectionIntent` (`:171`) and the
`MovementBase*` group (`:176-186`).

`MECHANISM` — world-space values need either the non-`UFUNCTION` C++ getters
(`GetVelocity_WorldSpace()` `:243`, `GetLocation_WorldSpace()` `:237`, `GetOrientation_WorldSpace()`
`:246`, `GetAngularVelocityDegrees_WorldSpace()` `:252`, `GetTransform_WorldSpace()` `:249`) or the BP
library `UMoverDataModelBlueprintLibrary` (`:271`): `GetLocationFromSyncState` (`:294`),
`GetMoveDirectionIntentFromSyncState` (`:298`), `GetVelocityFromSyncState` (`:302`),
`GetAngularVelocityDegreesFromSyncState` (`:306`), `GetOrientationFromSyncState` (`:310`).

The BP node chain to get one scalar out of the struct route — 3–4 nodes:
`Get Sync State` → `Break FMoverSyncState` → `SyncStateCollection` →
`Get Data From Collection` (`UMoverDataCollectionLibrary::K2_GetDataFromCollection`, `Public\MoverTypes.h:493`,
`CustomThunk` + `CustomStructureParam`, wildcard pin set to `FMoverDefaultSyncState`) → then either
`Break FMoverDefaultSyncState` (**base-space trap**) or `Get Velocity From Sync State` (world-space,
correct).

### Two things the brief assumes are reachable and are not

`MECHANISM` — **there is no `TryGetFloorCheckResult`.** The only floor accessor in 5.8 is
`TryGetFloorCheckHitResult(FHitResult&)`, and it discards everything else:

```cpp
// Private\MoverComponent.cpp:2548
bool UMoverComponent::TryGetFloorCheckHitResult(FHitResult& OutHitResult) const
{
    FFloorCheckResult FloorCheck;
    if (SimBlackboard != nullptr && SimBlackboard->TryGet(CommonBlackboard::LastFloorResult, FloorCheck))
    { OutHitResult = FloorCheck.HitResult; return true; }
    return false;
}
```

So `bWalkableFloor`, `FloorDist`, `LineDist`, `bLineTrace` (`Public\MoveLibrary\FloorQueryUtils.h:58-72`)
are **unreachable from Blueprint**. Floor normal and distance exist only as `FHitResult.ImpactNormal` /
`.Distance`. **`IsSlopeSliding` is therefore the one predicate an ABP cannot reimplement itself** — it
reads `bWalkableFloor` from the blackboard in C++ (`CharacterMoverComponent.cpp:104-117`).

`MECHANISM` — `UMoverBlackboard` (`Public\MoveLibrary\MoverBlackboard.h:29`) is `BlueprintType` but has
**zero `UFUNCTION`s**. `Get Sim Blackboard` returns an object with no callable members — a dead pin.
`UMovementModeStateMachine` (`Public\MovementModeStateMachine.h:26`) is `UCLASS(MinimalAPI)`, not
`BlueprintType`, and has no accessor. **The FSM is not ABP-reachable except via `GetMovementModeName` /
`GetMovementMode`.**

### Simulation-computed vs. free for a kinematic component

**Free — trivially derivable by anything that knows its own velocity and transform (`MECHANISM`):**
`GetVelocity`, `GetMovementIntent`, `GetTargetOrientation`, `GetUpDirection`,
`GetGravityAcceleration`, `GetUpdatedComponent`, `GetPrimaryVisualComponent`,
`GetBaseVisualComponentTransform`, `GetLastTimeStep`, all four `FMoverDefaultSyncState` scalars,
`IsBackendAsync` (hardcode false), `GetPlanarConstraint`.

**Costs real work (`MECHANISM`):**

| # | Surface | Replacement cost |
|---|---|---|
| 1 | **Gameplay tags** — produced by movement modes (`WalkingMode.cpp:24`, `FallingMode.cpp:30`) | **Cheap.** One authored `FGameplayTagContainer` + `HasGameplayTag`. Buys the whole `IsOnGround`/`IsFalling`/`IsAirborne`/`IsFlying`/`IsSwimming`/`IsCrouching`/`CanActorJump` block. |
| 2 | **Mode FSM** (`GetMovementModeName`, `GetNextMovementModeName`, `GetMovementMode`, `OnMovementModeChanged`) | An `FName` + delegate is cheap. Handing out a real `UBaseMovementMode*` is not, and drags in the Mover module as a dependency. |
| 3 | **Floor checks** (`TryGetFloorCheckHitResult`, `IsSlopeSliding`) | Real — a capsule sweep + walkable-slope test per tick. But only **one `FHitResult`** is BP-observable. |
| 4 | **`GetPredictedTrajectory`** — `MoverComponent.cpp:2343-2445`: early-returns unless `Simulation` **and** `GetMovementMode()` are non-null, then loops `NumPredictionSamples` calling `CurrentMovementMode->GenerateMove(...)` and integrating forward. Also **temporarily mutates component gravity** (`SetGravityOverride(true, ZeroVector)` at `:2402`). | **We replace this outright** by supplying the solved path as the future samples. §4. |
| 5 | **Based movement** (`GetMovementBase`, `MovementBasePos/Quat`, base↔world conversion) | Publish nulls / identity, always report world-space. Most likely dead weight for us. |
| 6 | **Prediction/rollback bookkeeping** (`OnPostSimulationRollback`, `HasValidCachedState`, double buffer, `ShouldReconcile`/`Interpolate`/`NetSerialize` on every struct) | **The only genuinely netcode-driven part — and it is barely in the ABP-readable surface at all.** |

`HYPOTHESIS` — **the brief's premise that "sync-state structs ⇒ the no-networking-so-simpler claim takes
a real haircut" does not hold on this reading.** The non-netcode bulk of the query surface is tags
(cheap), based movement (fake-able), and trajectory (replaced anyway). Concrete check: checklist step 4
below — whether any based-movement or rollback node appears in the ABP.

### ★ THE CHECKLIST — hand this to whoever opens the ABP

Open `SandboxCharacter_Mover_ABP`. For each step use **Ctrl+F → "Find Results in this Blueprint"** and
check *every* graph: AnimGraph, EventGraph, all `BlueprintThreadSafeUpdateAnimation` / thread-safe
functions, all Anim Node Functions, all linked anim layers, and the AnimBP's parent class.

**Steps 1–3 answer the accessors-vs-sync-state question. Step 9 is the highest-value check in the list.**

1. **Search `Get Sync State`.**
   - **Found** → struct route. Look at the next node: if it is `Get Data From Collection`, record which
     struct type its wildcard pin is set to. Expect `FMoverDefaultSyncState`; **if it is anything else,
     stop and report the type name** — a custom sync-state type is a scope change. Then go to step 3.
   - **Not found** → accessor route. Skip to step 4.
2. **Search `Get Data From Collection`** (also under `Mover|Data`). Found *without* `Get Sync State`
   above it ⇒ it is pulling from `Get Last Input Cmd`, i.e. reading **inputs** not state (expect
   `FCharacterDefaultInputs`). Count > 1 ⇒ record **every** wildcard struct type; each is a separate
   publish obligation.
3. **If the struct route is in use, determine world-space vs base-space.** What consumes `Out Struct`?
   - `Break FMoverDefaultSyncState` (raw `Velocity`/`Location`/`Orientation` pins) ⇒ **the ABP is reading
     base-space-if-based values.** Report this explicitly: our component can publish plain world values
     into those fields and be correct *only because* we will never set a movement base.
   - `Get Velocity From Sync State` / `Get Location From Sync State` / `Get Orientation From Sync State`
     / `Get Angular Velocity Degrees From Sync State` ⇒ world-space, correct by construction. Record
     which.
4. **Accessor inventory — search each, tick what is present:**
   `Get Velocity`, `Get Movement Intent`, `Get Target Orientation`, `Get Movement Mode Name`,
   `Get Next Movement Mode Name`, `Get Movement Mode`, `Get Up Direction`, `Get Gravity Acceleration`,
   `Get Last Input Cmd`, `Get Last Time Step`, `Get Primary Visual Component`, `Get Updated Component`.
5. **State predicates — the cheap-to-replace block:** `Is On Ground`, `Is Falling`, `Is Airborne`,
   `Is Flying`, `Is Swimming`, `Is Crouching`, `Is Slope Sliding`, `Can Actor Jump`, `Get Crouch Intent`.
   - If **only** these plus `Get Velocity` appear ⇒ **best case.** Our component needs velocity,
     transform, and a tag container. Report as "tag-only".
   - If `Is Slope Sliding` appears ⇒ **flag it.** It is the only predicate needing a real floor check
     with a walkable-slope test.
6. **Search `Has Gameplay Tag` and `Get Gameplay Tags`.** If present, expand the tag pin and **write down
   every literal tag.** Expect `Mover.IsOnGround`, `Mover.IsInAir`, `Mover.IsFalling`, `Mover.IsFlying`,
   `Mover.IsSwimming`, `Mover.IsCrouching`. **Anything outside the `Mover.*` namespace is a GAS-authored
   tag and must be reported.** This list is the literal string contract our component must publish.
7. **Search `Try Get Floor Check Hit Result`.** If present, note which `FHitResult` pins are actually
   consumed downstream (`ImpactNormal`? `Normal`? `Distance`? `bBlockingHit`?). Only those need to be real.
8. **Search `Get Sim Blackboard`.** Expect a dangling/unused pin. **If it is wired into something, stop
   and report** — it means a plugin we have not accounted for.
9. **★ The trajectory path — search:** `Pose Search Generate Trajectory`,
   `Pose Search Generate Trajectory (using Predictor)`, `Pose Search Generate Trajectory (for Character)`,
   `Get Predicted Trajectory`, `Get Future Trajectory`, `Handle Trajectory World Collisions`,
   `Get Trajectory Sample At Time`, `Get Trajectory Velocity`, `Motion Matching`, `Pose History`.
   - **`...(using Predictor)` present** ⇒ confirms the plan. Find the object on its `In Predictor` pin
     (expect a `MoverTrajectoryPredictor`, possibly built by a `Setup` node) and **record the four
     numbers: `In History Sampling Interval`, `In Trajectory History Count`,
     `In Prediction Sampling Interval`, `In Trajectory Prediction Count`.** Those size our `Predict()`
     output exactly. Note whether `Handle Trajectory World Collisions` runs after.
   - **`...(for Character)` present instead** ⇒ **STOP AND REPORT.** The ABP is on the
     `UCharacterMovementComponent` path, which hard-fails on a non-`ACharacter` actor — and fails
     **silently with a zero-filled trajectory**, not with an error. See §4 B.5. This changes the plan.
   - **`Get Predicted Trajectory` called directly** ⇒ the ABP bypasses the predictor interface and
     consumes `FTrajectorySampleInfo` (`LinearVelocity`, `InstantaneousAcceleration`, `AngularVelocity`,
     `SimTimeMs` — **richer than the interface's three fields**). Report which pins are consumed; this
     **widens** our obligation.
10. **Deprecation markers** — `Has Valid Cached State`, `Has Valid Cached Input Cmd`,
    `Get Future Trajectory`. Any hit dates the ABP pre-5.6/5.5 and means it may not have been
    re-validated against 5.8. Note as a re-authoring risk, not a contract.
11. **Event bindings** — `On Movement Mode Changed`, `On Post Finalize`, `On Post Simulation Tick`,
    `On Post Simulation Rollback`, `On Stance Changed`, `On Teleport Succeeded`, `On Gameplay Tag Added`,
    `On Gameplay Tag Removed`. Any bound delegate is a publish obligation with a **timing** contract, not
    just a data contract. `OnPostFinalize` and `OnPostSimulationTick` fire per simulation tick — our
    component must decide how to emulate that cadence. Any `On Post Simulation Rollback` binding is pure
    netcode and can be stubbed never-fired.
12. **★ The variable/binding side, not just nodes.** In My Blueprint → Variables, look for any variable
    of type `Mover Component`, `Character Mover Component`, `Mover Sync State`,
    `Mover Default Sync State`, or `Transform Trajectory`, and check Class Settings → Interfaces.
    **Also check whether the AnimBP uses Property Access / fast-path bindings (green "bound" pins)
    referencing `MoverComponent.<something>` — fast-path bindings do NOT appear in a node-name search and
    are the single most likely way this checklist produces a false negative.**
13. **Does the ABP reference `UNavMoverComponent` at all** (`Get Velocity For Nav Movement`,
    `Get Max Speed For Nav Movement`, `Consume Nav Movement Data`)? If yes, report —
    `ConsumeNavMovementData` is **mutating** and an ABP calling it is a bug worth knowing about.

**Flat greppable set (node names searchable in the BP editor):**
```
GetSyncState  GetLastInputCmd  GetLastTimeStep  K2_GetDataFromCollection
GetLocationFromSyncState  GetVelocityFromSyncState  GetOrientationFromSyncState
GetMoveDirectionIntentFromSyncState  GetAngularVelocityDegreesFromSyncState
GetMoveDirectionIntentFromInputs
GetVelocity  GetMovementIntent  GetTargetOrientation  GetUpDirection  GetGravityAcceleration
GetMovementModeName  GetNextMovementModeName  GetMovementMode  FindMovementMode  FindMovementModeByName
GetMovementBase  GetMovementBaseBoneName  GetPlanarConstraint  GetBaseVisualComponentTransform
GetUpdatedComponent  GetPrimaryVisualComponent  GetSimBlackboard
TryGetFloorCheckHitResult
GetGameplayTags  HasGameplayTag  HasGameplayTagInState  HasFeaturesWithTag  IsModifierActiveOrQueued
IsOnGround  IsFalling  IsAirborne  IsFlying  IsSwimming  IsCrouching  IsSlopeSliding
CanActorJump  GetCrouchIntent  GetHandleJump  GetHandleStanceChanges
IsBackendAsync  IsUsingDeferredGroupMovement  FindSharedSettings_BP  FindSharedSettings_Mutable_BP
GetPredictedTrajectory  GetFutureTrajectory  GetPastTrajectory
HasValidCachedState  HasValidCachedInputCmd
PoseSearchGenerateTransformTrajectoryWithPredictor  PoseSearchGeneratePredictorTransformTrajectory
PoseSearchGenerateTransformTrajectory  PoseSearchGenerateWarpedTransformTrajectory
HandleTransformTrajectoryWorldCollisions  HandleTransformTrajectoryWorldCollisionsWithGravity
GetTransformTrajectorySampleAtTime  GetTransformTrajectoryVelocity  GetTransformTrajectoryAngularVelocity
GetPoseHistoryNodeTransformTrajectory  SetPoseHistoryNodeTransformTrajectory
GetVelocityForNavMovement  GetMaxSpeedForNavMovement  ConsumeNavMovementData
OnMovementModeChanged  OnPostFinalize  OnPostSimulationTick  OnPostSimulationRollback  OnStanceChanged
OnGameplayTagAdded  OnGameplayTagRemoved  OnTeleportSucceeded  OnBasedMovementApplied
```
Pre-5.7 aliases that may still appear in an older ABP (redirected via
`Plugins\Animation\PoseSearch\Config\DefaultPoseSearch.ini`): `PoseSearchGenerateTrajectoryWithPredictor`,
`PoseSearchGeneratePredictorTrajectory`, `PoseSearchGenerateTrajectory`,
`HandleTrajectoryWorldCollisions`, `GetTrajectorySampleAtTime`, `GetTrajectoryVelocity`.

**Asset location caveat.** The investigating agent searched `C:\dev` to depth 6 for `*Sandbox*Mover*` and
found **zero hits**; `Engine\Plugins\Experimental\Mover\Content\` is empty. Brief 37 states GAS lives at
`C:/Unreal Projects/GameAnimationSample`, which was **not** in the searched root. **Plan item 0.1 is
"confirm the asset's path" before item 0.2 assumes it can be opened.**

---

## §4 — `IPoseSearchTrajectoryPredictorInterface`

Path is `Engine\Plugins\Animation\PoseSearch\` — **not** under `Experimental\`. The *plugin* is
Animation/PoseSearch; the *interface* carries the `Experimental` marker.

### The method set — all five are mandatory, and a Blueprint cannot implement it

`MECHANISM` — `Source\Runtime\Public\PoseSearch\PoseSearchTrajectoryPredictor.h`, whole file is 42 lines:

```cpp
:11  UINTERFACE(MinimalAPI, BlueprintType, NotBlueprintable, Experimental)
:20  class IPoseSearchTrajectoryPredictorInterface : public IInterface
:27    virtual void Predict(FTransformTrajectory& InOutTrajectory, int32 NumPredictionSamples,
                            float SecondsPerPredictionSample, int32 NumHistorySamples) = 0;
:30    virtual void GetGravity(FVector& OutGravityAccel) = 0;
:33    virtual void GetCurrentState(FVector& OutPosition, FQuat& OutFacing, FVector& OutVelocity) = 0;
:36    virtual void GetVelocity(FVector& OutVelocity) = 0;
:38    UE_EXPERIMENTAL(5.8, "Experimental pose search function, API may change in the future")
:40    virtual void GetAngularVelocity(FVector& OutAngularVelocityDegrees) = 0;
```

**All five are pure virtual. None is a `BlueprintNativeEvent`. None is optional.** Each carries
`UFUNCTION(BlueprintCallable, ...)` — which makes them *callable* from BP, not *implementable*. Combined
with `NotBlueprintable` on the `UINTERFACE`, **a C++ implementor is mandatory.** Record this as a hard
fact if anyone proposes a content-side predictor.

`MECHANISM` — **`GetGravity()` and `GetVelocity()` have zero callers in engine code.** They are part of
the contract; nothing invokes them on this path.

### Who calls it

`MECHANISM` — engine-wide, referenced in exactly **five** non-generated files (zero hits in
`Engine\Source`):

| Call site | Methods, in order |
|---|---|
| `PoseSearch\Source\Runtime\Private\PoseSearchTrajectoryLibrary.cpp:798-799` (`PoseSearchGenerateTransformTrajectoryWithPredictor`) | `GetCurrentState(...)` then `GetAngularVelocity(...)` |
| same file `:843` | `Predict(InOutTrajectory, InTrajectoryPredictionCount, InPredictionSamplingInterval, InTrajectoryHistoryCount)` — **only if a warped-montage path did not already fill the trajectory** (`TryGenerateTrajectoryWithMontage()`, gated on cvar `GVarPoseSearchTrajectoryUseWarpedMontage`, `:816`) |
| same file `:763-775` (`PoseSearchGeneratePredictorTransformTrajectory`) | delegates to the above — **`DeprecatedFunction`**, `PoseSearchTrajectoryLibrary.h:190` |
| `Mover\Source\Mover\Public\MoverPoseSearchTrajectoryPredictor.h:19` | the sole implementor |
| `MoverAnimNext\...\RigUnit_GenerateMoverTrajectory.cpp` | **bypasses the interface entirely** — calls `UMoverTrajectoryPredictor::GetCurrentState`/`::Predict` as *statics*, because "AnimNext doesn't support interfaces" (`MoverPoseSearchTrajectoryPredictor.h:38`) |

`MECHANISM` — the only entry point is a static `UFUNCTION(BlueprintCallable, meta = (BlueprintThreadSafe, ...))`
on `UPoseSearchTrajectoryLibrary` (`PoseSearchTrajectoryLibrary.h:197-201`). **It is not an anim node and
has no C++ engine caller — an AnimBP graph calls it.**

`HYPOTHESIS` — because the entry point is `BlueprintThreadSafe`, the ABP will call it from a thread-safe
update (`BlueprintThreadSafeUpdateAnimation` or an Anim Node Function), i.e. **on a worker thread, not
the game thread.** Our `Predict`/`GetCurrentState` must therefore be safe off the game thread: **no USD
access, no `UWorld` traces, no non-atomic mutation of shared state inside them.** Publish a snapshot
under a lock or double-buffer it. Probe: checklist step 9 — whether the node sits in a thread-safe
function (the graph *refuses* a non-thread-safe node there, so its presence is itself proof) or in
`Event Blueprint Update Animation`. Also settle directly with a `UE_LOG` of `IsInGameThread()` from
inside our `Predict()` on the first frame.

### What a custom implementor must supply — the entire field list is three fields

`MECHANISM` — the type lives in the **Engine module**:
`Source\Runtime\Engine\Public\Animation\TrajectoryTypes.h`.

```cpp
:18  USTRUCT(BlueprintType) struct FTransformTrajectorySample
:23      FQuat   Facing        = FQuat::Identity;
:26      FVector Position      = FVector::ZeroVector;
:29      float   TimeInSeconds = 0.f;
:46  USTRUCT(BlueprintType) struct FTransformTrajectory
:52      TArray<FTransformTrajectorySample> Samples;
```

**Three fields. Scale is explicitly disregarded (`:15`).**

`MECHANISM` — sample layout, from the header contract (`:40-43`) and the caller
(`PoseSearchTrajectoryLibrary.cpp:802-812`, `:843`):
- Array length is exactly `NumHistorySamples + 1 + NumPredictionSamples`. **`Predict` warns and does
  nothing if handed any other length** (`MoverPoseSearchTrajectoryPredictor.cpp:40-43`).
- `[0 .. NumHistorySamples-1]` = history, `TimeInSeconds < 0`. **The library fills these, not the
  implementor** — `InitTrajectorySamples` + `UpdateHistory_TransformHistoryWithRotation` run *before*
  `Predict` (`:802-805`).
- `[NumHistorySamples]` = current sample. **The library overwrites it** and sets
  `TimeInSeconds = InDeltaTime`, **not 0** (`:810-812`), with the comment "t == 0 is the previous
  position, t == delta time is the current frame's position, assuming we call this method **after** the
  movement component has updated to a new position." **So the call must be ordered after our movement
  update — that is a tick-ordering requirement on the component, not a detail.**
- `[NumHistorySamples+1 .. end]` = future, `TimeInSeconds > 0`. **The implementor's sole
  responsibility.** Reference impl writes exactly `Position`, `Facing`, `TimeInSeconds`
  (`MoverPoseSearchTrajectoryPredictor.cpp:88-90`).

`MECHANISM` — **units and space: world-space, centimetres, seconds.** `GetCurrentState` in the reference
impl returns `VisualComp->GetComponentLocation()` and `GetComponentRotation().Quaternion()`
(`MoverPoseSearchTrajectoryPredictor.cpp:129,142`) — i.e. **the primary visual component's world
transform, not the actor root** — falling back to the updated component's transform if there is no visual
comp (`:133,146`). `GetVelocity` → world cm/s. `GetAngularVelocity` → **degrees/sec, world**
(`:184`; the parameter is named `OutAngularVelocityDegrees` to say so). `GetGravity` → cm/s² world.

`MECHANISM` — the angular-velocity contract has a documented subtlety worth honouring:
`PoseSearchTrajectoryLibrary.h:141-142` states `CurrentAngularVelocityDegrees` must come "from the same
source as CurrentVelocity — i.e. **excluding the movement base contribution**." For us (never based)
world-space is trivially correct.

`MECHANISM` — typical sampling defaults from the BP node signature
(`PoseSearchTrajectoryLibrary.h:201`): `InHistorySamplingInterval = 0.04f`,
`InTrajectoryHistoryCount = 10`, `InPredictionSamplingInterval = 0.2f`,
`InTrajectoryPredictionCount = 8` → **19-sample array, history −0.4 s, future +1.6 s.** The ABP overrides
these; checklist step 9 captures the real numbers.

### The only existing implementor, and its input list

`MECHANISM` — `UMoverTrajectoryPredictor` (`Mover\...\MoverPoseSearchTrajectoryPredictor.h:19`).
**There is no `UCharacterMovementComponent`-based implementor of this interface anywhere in the engine.**
The CMC path is a parallel, non-interface route.

What the Mover implementor reads — **this is the input list our component must publish:**

| Read | Source |
|---|---|
| `GetPrimaryVisualComponent()->GetComponentLocation()` / `GetComponentRotation()` | `:129`, `:142` |
| `GetUpdatedComponentTransform()` (fallback) | `:133`, `:146` |
| `GetVelocity()` | `:155`, `:168` |
| `GetSyncState().SyncStateCollection.FindDataByType<FMoverDefaultSyncState>()->GetAngularVelocityDegrees_WorldSpace()` | `:181-185` |
| `GetGravityAcceleration()` | `:106` |
| `GetPredictedTrajectory(FMoverPredictTrajectoryParams)` with `bUseVisualComponentRoot = true` | `:34`, `:38` |
| own `MoverSamplingFrameRate` (default 60 fps) — samples at 60 Hz then lerps/slerps down to the coarse prediction interval | `:54`, `:30`, `:88-89` |

`MECHANISM` — for comparison the **CMC** path (`PoseSearchTrajectoryLibrary.cpp:73-119`) needs a far
larger input set: `GetMaxSpeed`, `GetAnalogInputModifier`, `GetMinAnalogSpeed`,
`GetMaxBrakingDeceleration`, `BrakingSubStepTime`, `bOrientRotationToMovement`, `Velocity`,
`GetCurrentAcceleration`, `IsFalling`, `IsFlying`, `bUseSeparateBrakingFriction`, `BrakingFriction`,
`GroundFriction`, `BrakingFrictionFactor`, plus `Character->GetViewRotation().Yaw` and
`Character->GetMesh()`. **We need none of it on the predictor route.** That asymmetry is the strongest
argument for the predictor plan and it is worth stating in the ADR.

### Gating — and the silent-garbage failure mode

`MECHANISM` — the **predictor** route (`:778-849`) has **no** `ACharacter`, `APawn`,
`UCharacterMovementComponent`, or `UWorld` dependency. Its only non-interface branch is the optional
warped-montage path at `:816-836`, requiring cvar `GVarPoseSearchTrajectoryUseWarpedMontage` **and**
`Cast<UAnimInstance>(InPredictor.GetObject()->GetOuter())` to succeed — i.e. it fires only if the
predictor UObject is outered to an AnimInstance. `HYPOTHESIS` — outering our predictor to the component
or the actor kills that branch and `Predict()` always runs. Probe: log from inside `Predict()` and
confirm entry on frame 1.

`MECHANISM` — the **CMC** route is hard-gated: `FPoseSearchTrajectoryData::UpdateData` returns `false`
unless a `Cast<ACharacter>` succeeds **and** both `GetCharacterMovement()` and `GetMesh()` are non-null
(`:48-71`). Our proxy is not an `ACharacter`. **`UpdateData`'s `false` return is discarded unchecked at
`:699` and `:724`, so `InitTrajectorySamples` / `UpdateHistory` / `UpdatePrediction` still run on a
default-constructed, all-zero `FDerived`.** So if the GAS ABP uses
`Pose Search Generate Trajectory (for Character)`, it produces a **plausible-looking, zero-filled
trajectory with no error and no crash.** This is the single highest-risk finding in this document, and
checklist step 9 is the only thing that catches it.

`MECHANISM` — `HandleTransformTrajectoryWorldCollisions` **is** gated on `ACharacter` + CMC for its
gravity source (`:861-868`), performs world traces, and is marked
`UE_EXPERIMENTAL(5.6, "Solution for CMC based workflow not Mover.")` (`PoseSearchTrajectoryLibrary.h:206`).
Use `HandleTransformTrajectoryWorldCollisionsWithGravity` (`:214`), which takes `GravityAccel`
explicitly — but note it still does world traces, so it is **not** obviously safe on a worker thread.
`HYPOTHESIS` — those traces need a physics scene; a non-PIE editor world has one, but whether traces from
a worker thread are legal there is unverified. Probe: call once with `DrawDebugType = ForDuration` and see
whether it hits or asserts.

### API stability

`MECHANISM` — `UINTERFACE(..., Experimental)` (`:11`). `UE_EXPERIMENTAL(5.8, ...)` on `GetAngularVelocity`
(`:38`) — the only member carrying it. `PoseSearchGeneratePredictorTransformTrajectory` is
`DeprecatedFunction` (`h:190`). `UpdateHistory_TransformHistory` has a `UE_DEPRECATED(5.7)` 5-arg
overload (`h:115`) beside the current 4-arg one (`h:131`). Nothing is `UE_INTERNAL`. **The type churned in
5.7** — see correction C3.

`HYPOTHESIS` — `GetAngularVelocity` is the newest member (added 5.8) and the most likely to move again.
Probe: diff the header against the 5.7 release tag.

---

## §5 — Root-motion consumption, and the size of D6's seam

### The mechanism, end to end

`MECHANISM`:
1. **Accumulate.** `UAnimInstance::UpdateMontage` (`Private\Animation\AnimInstance.cpp:2286-2333`) decides
   per montage: `bExtractRootMotion = !MontageInstance->IsRootMotionDisabled() && (bUsingBlendedRootMotion || (!bNoRootMotionExtraction && MontageInstance == GetRootMotionMontageInstance()))`
   (**`:2299`**). If true, `MontageInstance->Advance(DeltaSeconds, &ExtractedRootMotion, …)` (**`:2309`**)
   accumulates into the anim instance's `ExtractedRootMotion`. Graph-sourced root motion folds in at
   `:904-924`.
2. **Consume.** `USkeletalMeshComponent::ConsumeRootMotion()`
   (`Private\Components\SkeletalMeshComponent.cpp:4495-4509`, **public** at
   `Classes\Components\SkeletalMeshComponent.h:2834`) → `ConsumeRootMotion_Internal(InterpAlpha)`
   (`:4527-4546`) → `AnimScriptInstance->ConsumeExtractedRootMotion(InAlpha)` plus every
   `LinkedInstances` and `PostProcessAnimInstance`. `UAnimInstance::ConsumeExtractedRootMotion`
   (`AnimInstance.cpp:4488-4504`, **public**, `AnimInstance.h:1662`) returns **and clears**.
3. **Convert to world.** `USkeletalMeshComponent::ConvertLocalRootMotionToWorld(const FTransform&)`
   (`SkeletalMeshComponent.cpp:4461-4493`, public at `h:2831`). **This is the pawn-free API** — it uses
   only `GetOwner()->GetTransform()` and the component transform. No Pawn, no Character, no CMC.
4. **Apply.** **Nothing in the engine applies it for you.** `UCharacterMovementComponent` does it at
   `CharacterMovementComponent.cpp:2962` and derives velocity at `:2968` via
   `CalcAnimRootMotionVelocity`, which is literally `RootMotionDeltaMove / DeltaSeconds` (`:2156-2168`),
   then moves the updated component and clears at `:2153` / `:3088`.

### The minimal API a custom movement component must call

```
Mesh->ConsumeRootMotion()                                  // FRootMotionMovementParams, mesh-local
  -> if (Params.bHasRootMotion)
       Mesh->ConvertLocalRootMotionToWorld(Params.GetRootMotionTransform())   // world DELTA
  -> apply the delta yourself (SetActorTransform / MoveComponent)
  -> published velocity = delta.GetTranslation() / DeltaTime
```

`MECHANISM` — every call is public and Pawn-free. `FRootMotionMovementParams` is a plain `USTRUCT`
(`Classes\Animation\AnimationAsset.h:678`).

### What IS gated on CMC — correct the brief's phrasing

`MECHANISM` — **`FRootMotionSource` is unusable outside CMC.** It is a `USTRUCT` (not a
`URootMotionSource` UObject), `Classes\GameFramework\RootMotionSource.h:223`, and **every**
`PrepareRootMotion` override takes `const ACharacter&` **and** `const UCharacterMovementComponent&` by
reference (`:395, 445, 520, 581, 654, 725`); the group-level `PrepareRootMotion` /
`CleanUpInvalidRootMotion` likewise (`:801, 809`). Storage is
`UCharacterMovementComponent::CurrentRootMotion`. **A′ can use montage root motion only, never root-motion
sources.** Brief 37's open-item wording implies `URootMotionSource` may be available; it is not.

`MECHANISM` — `ACharacter::IsPlayingRootMotion()` gates CMC's consumption
(`CharacterMovementComponent.cpp:1687, 12046, 12059`). A custom component replaces it with
`Mesh->GetAnimInstance()->GetRootMotionMontageInstance() != nullptr` (public, `AnimInstance.h:1659`).

### Editor-world gating — the one real gate

`MECHANISM` — `USkeletalMeshComponent::ShouldTickPose()` (`SkeletalMeshComponent.cpp:1883-1916`):
- **`:1894-1901`** — `#if WITH_EDITOR`,
  `if (GetWorld()->WorldType == EWorldType::Editor && bUpdateAnimationInEditor) return true;` — an
  **early-out that bypasses everything below, including `GetWorld()->AreActorsInitialized()` at `:1915`.**
  This is the escape hatch that makes editor-world root motion possible at all.
- `:1915` — the non-editor return requires
  `IsRegistered() && (AnimScriptInstance || PostProcessAnimInstance) && !bPauseAnims && GetWorld()->AreActorsInitialized() && !bNoSkeletonUpdate`.

`HYPOTHESIS` — Theatre's editor world reports `EWorldType::Editor` and therefore depends on that
early-out. Probe: one-shot log of `(int32)GetWorld()->WorldType` and
`SkelComp->GetUpdateAnimationInEditor()` from the proxy's `Tick`. **If `WorldType` is anything else
(`EditorPreview`, `Inactive`), the early-out is missed and `AreActorsInitialized()` becomes a live risk.**

`MECHANISM` — **nothing** in the extract → consume → convert chain requires a `APawn`, an `ACharacter`, a
CMC, or a game world, **except** that editor early-out. **D6's seam is viable.**

### Silent-zero-delta traps, ranked

1. **`SetUpdateAnimationInEditor` is a no-op when unregistered** (`SkeletalMeshComponent.cpp:5434-5442`:
   `if (IsRegistered())`) **and Theatre only calls it from `BeginPlay`** (`TheatreActor.cpp:69-72`) behind
   `if (SkelComp)` — while `SkelComp` is `nullptr` by default (`TheatreActor.h:117`) and is created later
   in `MakeCharacter` (`TheatreActor.cpp:216-222`), which **does not call it.** `MECHANISM` for the code
   shape; `HYPOTHESIS` for the consequence: any actor turned into a character after `BeginPlay` never gets
   `bUpdateAnimationInEditor`, so `ShouldTickPose()` fails its editor early-out and root motion is
   **silently zero.** Probe: log `SkelComp->GetUpdateAnimationInEditor()` at the top of the frame that
   plays the montage. **This is a live bug candidate independent of A′, and it is the mechanism behind
   brief 37's "mark ordering constraint" open item — confirmed at source level, including the extra
   `IsRegistered()` gate the brief does not mention.**
2. **`bEnableRootMotion` is authored on the asset.** `UAnimSequence::HasRootMotion() { return bEnableRootMotion; }`
   (`Classes\Animation\AnimSequence.h:320, 407`); `UAnimMontage::HasRootMotion()` ORs across slot tracks
   (`Private\Animation\AnimMontage.cpp:931-941`). If false, `RootMotionMontageInstance` is never assigned
   (`AnimInstance.cpp:2812-2815`) and `:2299` is false forever. **Zero delta, zero warnings.**
3. **`RootMotionMode`.** Default is `ERootMotionMode::RootMotionFromMontagesOnly`
   (`AnimInstance.cpp:202`). Graph-driven root motion needs `RootMotionFromEverything`;
   `IgnoreRootMotion` routes extraction into a discarded local (`:2305`) — extracted and thrown away,
   silently.
4. **`ConsumeRootMotion` is destructive** (`:4497` clears). Two consumers in one frame ⇒ the second gets
   zero. If anything else (a leftover CMC, a debug tool) also calls it, movement halves or vanishes.
5. **URO alpha.** `ConsumeRootMotion()` (`:4505`) passes
   `AnimUpdateRateParams->GetRootMotionInterp()` when `ShouldUseUpdateRateOptimizations()`;
   `ConsumeExtractedRootMotion` returns **empty** params if `Alpha < ZERO_ANIMWEIGHT_THRESH`
   (`AnimInstance.cpp:4490-4493`). Set `bEnableUpdateRateOptimizations = false` on the mesh, or call
   `ConsumeRootMotion_Internal(1.f)` directly (public, `h:2844`).
6. **`bAlreadyTickedThisFrame` / `bOnlyAllowAutonomousTickPose`** (`:1892, :1910`) — only bites if you
   also call `TickPose` manually. `USkinnedMeshComponent::TickComponent` already calls
   `TickPose(DeltaTime, /*bNeedsValidRootMotion=*/false)` (`SkinnedMeshComponent.cpp:1875-1878`).
   **Do not call `TickPose` yourself**; consume after the mesh's own tick and order the ticks with a
   prerequisite.
7. **`DisableRootMotionCount`** — `IsRootMotionDisabled()` (`Classes\Animation\AnimMontage.h:564`) can be
   flipped by an `AnimNotifyState` branching point mid-advance (`AnimMontage.cpp:2650-2651`).

---

## §6 — The stale-fork audit: assessed, not diagnosed

Fork: `Source\Theatre\Private\Components\TheatreMoverComponent.cpp:42-137`.
Engine: `Plugins\Experimental\Mover\Source\Mover\Private\MoverComponent.cpp:115-162`.

### (a) In engine, absent or commented out in the fork

| Engine | What it does |
|---|---|
| `:117` `TGuardValue<bool> InInitializeComponentGuard(bInInitializeComponent, true);` | re-entrancy guard (`MoverComponent.h:993`) |
| `:123` `if (MyWorld && MyWorld->IsGameWorld())` | world gate |
| `:132` `Cast<UActorComponent>(GetOwner()->FindComponentByInterface<IMoverBackendLiaisonInterface>())`, then `NewObject` only `if (!NewLiaisonComp)` | **reuses** an existing sibling liaison instead of unconditionally creating one |
| `:143-146` `if (!NewLiaisonComp->HasBeenInitialized()) { NewLiaisonComp->InitializeComponent(); }` | double-init guard |
| **`:158` `GetDefaultInputAndState(OUT CachedLastProducedInputCmd, OUT DefaultMoverSyncState, OUT CachedLastAuxState);`** | populates `DefaultMoverSyncState` from `PersistentSyncStateDataTypes`, mirrors `UpdatedComponent`'s transform/velocity, sets `MovementMode = StartingMovementMode` (body at `:998-1029`). **The fork's call is commented out (`:133`), so `DefaultMoverSyncState` stays default-constructed.** |

Also: the fork's `URollbackBlackboard::EntrySettings ModeChangeRecordSettings` block (fork `:66-72`)
mirrors `UMoverComponent::BeginPlay()` (`MoverComponent.cpp:245-250`), **not** `InitializeComponent` — a
block copied from the wrong lifecycle function, and even that copy has its `CreateEntry` commented out.

### (b) In the fork, absent from engine

| Fork | Note |
|---|---|
| `:52` `if (MyWorld && !MyWorld->IsPreviewWorld())` | replaces engine `:123` `if (MyWorld && MyWorld->IsGameWorld())` — the one deliberate change, and the fork's own comment documents it |
| `:50` `RefreshSharedSettings();` unconditionally, **before** the world gate | engine calls it only from `OnRegister` (`:190`), `PostLoad` (`:236`), `PreSave` (`:1161`), `PostCDOCompiled` (`:1168`) |
| **`:54-59` `if (SimBlackboard) SimBlackboard->InvalidateAll(); SimBlackboard = NewObject<UMoverBlackboard>(this, ...);`** | engine's `InitializeComponent` never touches `SimBlackboard`; engine assigns it **from the simulation** via `SetSimulation()` (`:1036`: `SimBlackboard = InSimulation.GetBlackboard_Mutable();`), called from `UMoverStandaloneLiaisonComponent::InitializeComponent()` (`MoverStandaloneLiaison.cpp:145`). **So the fork's blackboard is a different object from the one the simulation writes.** |
| `:61-63` (commented) `NewObject<URollbackBlackboard>`, `RollbackBlackboard_InternalWrapper` | **`URollbackBlackboard_InternalWrapper` does not exist anywhere in the current Mover module** — only `FRollbackBlackboardExternalWrapper` / `FRollbackBlackboardSimWrapper` structs (`MoverComponent.h:877`, `RollbackBlackboardWrappers.h:17,96`) |
| `:127` `UE_LOG(LogMover, Error, TEXT("No backend class set on %s..."))` | engine now uses `UE_LOGF(...)` (`:152`) — a macro migration, further evidence of an older snapshot |

### (c) In both, changed

| Behaviour | Fork | Engine |
|---|---|---|
| Liaison creation | unconditional `NewObject` (`:115`) | find-then-create (`:132-136`) |
| Liaison `InitializeComponent()` | unconditional (`:121`) | guarded by `!HasBeenInitialized()` (`:143-146`) |
| `FindDefaultUpdatedComponent()` | mid-block, after blackboard setup (`:75`) | first statement inside the world gate (`:126`) |
| Default sync state | left default-constructed (call commented, `:133`) | actively populated (`:158`) |

### The three claims, verified

1. **`ModeFSM` is no longer a member of `UMoverComponent` — CONFIRMED, `MECHANISM`.** Zero matches in
   `MoverComponent.h`/`.cpp`. It is now
   `TObjectPtr<UMovementModeStateMachine> ModeFSM;` at **`Public\KinematicActorSimulation.h:115`** (note:
   `Public\`, not `Public\Backends\` — that path does not exist).
2. **`CreateDefaultInputAndState` no longer exists anywhere in the Mover module — CONFIRMED,
   `MECHANISM`.** Zero matches module-wide. The replacement is `UMoverComponent::GetDefaultInputAndState()`
   (`h:776`, `cpp:998-1029`, called from `InitializeComponent` at `:158`).
3. **Mode registration — the brief's framing is wrong. `MECHANISM`.** The current engine's
   `UMoverComponent::InitializeComponent()` does **no** mode registration at all (confirmed by full read
   of `:115-162`). The chain is:
   `UMoverStandaloneLiaisonComponent::InitializeComponent()` (`MoverStandaloneLiaison.cpp:133-172`) —
   **not overridden by `UTheatreMoverLiaisonComponent`** — resolves the sibling `UMoverComponent`
   (`:135`), creates `Simulation = NewObject<UKinematicActorSimulation>(...)` (`:139`), copies
   `MoverComp->MovementModes` into `SimInitParams.ModesToRegister` and `MoverComp->Transitions` into
   `SimInitParams.TransitionsToRegister` (`:152-166`), and calls `Simulation->Init(SimInitParams)`
   (`:169`). `UKinematicActorSimulation::Init()` (`KinematicActorSimulation.cpp:22-47`) is where
   `ModeFSM = NewObject<UMovementModeStateMachine>(...)`, `RegisterMovementModes(...)`,
   `RegisterGlobalTransitions(...)`, then `SetDefaultMode`/`QueueNextMode` actually happen. State seeding
   runs from `UMoverStandaloneLiaisonComponent::BeginPlay()` → `Simulation->InitializeSimulationState(...)`
   (`MoverStandaloneLiaison.cpp:205`).

   **So the fork's commented-out FSM block is stale relative to an *older* engine layout and was already
   redundant. It is not a skipped registration path.** That entire chain is inherited unmodified.

`MECHANISM` — `TheatreMoverComponent.h` declares only the constructor and `InitializeComponent()`
(`:22, :24`). **No other `UMoverComponent` virtual is overridden**, so there is nothing else to
drift-check in this class.

### Verdict on the "fifth candidate": DOWNGRADED, and it should be closed as won't-investigate

**Assessment, not diagnosis.** The specific mechanism brief 37 names (`ModeFSM` / commented FSM lines
⇒ "movement modes are registered with nothing") is **refuted** — registration lives in inherited code.
Two narrower divergences survive as sub-candidates, each cheap to probe:
- (i) `DefaultMoverSyncState` never populated (`GetDefaultInputAndState` commented out at fork `:133`).
- (ii) The fork's `SimBlackboard` is a **different object** from the simulation's
  (`SetSimulation()` at `MoverComponent.cpp:1036` vs fork `:54-59`).

Neither predicts "`OnPreSimulationTick` never fires."

**And here is the recommendation, which is a change to the brief's open-items list.** I looked for the
tick gate and declined to name one. `MECHANISM`: `SetupActorComponentTickFunction` registers all three
liaison tick functions with **no editor gate** (`MoverStandaloneLiaison.cpp:334-340`); the constructor
sets `bCanEverTick`/`bStartWithTickEnabled`/`SetTickFunctionEnable(true)` on all three (`:64-82`);
`ExecuteTickHelper`'s hard-coded `bTickInEditor=false` (`:528/555/583`) is OR'd past by
`MyOwner->ShouldTickIfViewportsOnly()`, which `ATheatreActor` overrides to true (`TheatreActor.h:66`);
and `MoverStandaloneLiaison.cpp` contains **no** `IsGameWorld` / `IsPreviewWorld` / `WorldType` gate at
all (only an `ensureMsgf(GetNetMode() == NM_Standalone)` at `:197`).

**Static source says it should tick. It demonstrably does not.** Producing a sixth hypothesis here would
be the fifth iteration of the exact failure this project has documented — and **A′ deletes this entire
code path.** Recommendation: **close the fifth candidate as WON'T-INVESTIGATE, with the trigger
"fallback C (fork the liaison) is entered."** Carrying it as an open item invites someone to spend a
build on a question whose answer changes nothing.

---

## §7 — `AActor` → `APawn` for the new proxy (brief D7)

The proxy is a **new greenfield class in a new plugin**. This scopes the new class; it is not a
refactor of `ATheatreActor`.

### `UPathFollowingComponent`'s Pawn assumptions

`MECHANISM`, `PathFollowingComponent.cpp`:

| Site | Code | Non-Pawn behaviour |
|---|---|---|
| **`:1500-1515`** | `APawn* MyPawn = Cast<APawn>(GetOwner()); if (!MyPawn) { AController* C = Cast<AController>(GetOwner()); if (C) MyPawn = C->GetPawn(); } if (MyPawn) { …; SetNavMovementInterface(MyPawn->FindComponentByInterface<INavMovementInterface>()); }` | **`MyPawn == nullptr` ⇒ the interface is never bound**, returns false at `:1518`, `RequestMove` rejects at `:370-374`. **This is the single hard Pawn requirement — and Theatre already overrides it** (`TheatrePathFollowingComponent.cpp:20-28`). |
| `:1512` | `MyPawn->OnActorHit.AddUniqueDynamic(…, OnActorBump)` | not registered ⇒ `bCollidedWithGoal` never set ⇒ the `:1033` early-success is dead. Harmless. |
| `:667-672` | `OnRegister`: `Cast<AController>(GetOwner())` → `GetOnNewPawnNotifier()` | no-op |
| `:659-662` | `OnNewPawn(APawn*)` | never fires |
| `:787` | `Cast<AAIController>(GetOwner())` in `ExtractNavigationFilter` | no-op |
| `:1685-1697` | `UpdateMoveFocus`: `Cast<AAIController>(GetOwner())` | no focal point — irrelevant without an AI controller |
| `:620` | `FAIMessage::Send(Cast<AController>(GetOwner()), Msg)` | message dropped |
| `:891, :1050, :1190` | `Cast<const INavAgentInterface>(DestinationActor/TestGoal)` — **goal-side, not owner-side** | null when the goal is a location, which is Theatre's case |
| `NavMovementInterface.cpp:33` | `Cast<INavAgentInterface>(GetOwnerAsObject())` — **owner-side** | governs `GetNavLocation()`, used at `:1733` |

`MECHANISM` — **with `UpdateMovementComponent` overridden, `UPathFollowingComponent` has no remaining
hard Pawn dependency.** Everything else degrades to a no-op.

### What `APawn` gives free — and it is about 40 lines

`MECHANISM` — `class APawn : public AActor, public INavAgentInterface` (`Classes\GameFramework\Pawn.h:43`):
`GetNavAgentPropertiesRef()` (`Private\Pawn.cpp:1360-1364`, forwards to
`FindComponentByInterface<INavMovementInterface>()` with a `FNavAgentProperties::DefaultProperties`
fallback), `GetNavAgentLocation()` (`h:336`, `GetActorLocation() - FVector(0,0,BaseEyeHeight)`),
`UpdateNavAgent()` auto-called from `PostInitializeComponents` (`:162`) and
`PostRegisterAllComponents` (`:178`), plus base `GetMoveGoalOffset` / `GetMoveGoalReachTest`.

`MECHANISM` — **`ATheatreActor` already hand-implements all of it** (`TheatreActor.h:51, 70-72`;
`TheatreActor.cpp:75-104`), and its `GetNavAgentPropertiesRef` (`:77-78`) is a byte-for-byte copy of
`APawn::GetNavAgentPropertiesRef` (`Pawn.cpp:1362-1364`). **That is the honest size of D7's benefit.**

### Controller prerequisites in Theatre today: none

`MECHANISM` — grep of `Source\Theatre` for `Cast<APawn>`, `APawn`, `AController`, `AAIController`:
- `TheatreMoverLiaisonComponent.cpp` (78 lines): **zero.** Only `GetOwner()`,
  `FindComponentByClass<UMoverComponent>()`, `Super::BeginPlay()`.
- `TheatrePathFollowingComponent.cpp` (30 lines): **zero.** The override at `:22-24` deliberately uses
  `GetOwner()` + `FindComponentByInterface`, *removing* the Pawn requirement.
- Whole `Source\Theatre` tree: no `Cast<APawn>`, no `AController`, no `AAIController` anywhere.

**Brief 37's "liaison `Cast<APawn>` controller-prerequisite path" does not exist in Theatre's code.**

### What `APawn` costs in a non-PIE editor world

`MECHANISM`:
- **`SpawnDefaultController` is already blocked.** `APawn::PostInitializeComponents` (`Pawn.cpp:134-164`)
  gates on `AutoPossessPlayer == Disabled && AutoPossessAI != Disabled && GetController() == nullptr && GetNetMode() != NM_Client`
  **and** `#if WITH_EDITOR (GIsEditor == false || World->IsGameWorld())` (**`:147-149`**). Theatre.exe is
  an Editor target (`GIsEditor == true`) with a non-game world ⇒ the whole block is skipped. No controller
  spawn, no spam.
- **`AutoReceiveInput` is force-disabled** on load (`:170-171`); `SetupPlayerInputComponent` is an empty
  default (`h:486`). No input cost.
- `bUseControllerRotationPitch/Yaw/Roll` (`h:73, 77, 81`) are consumed by `FaceRotation`, driven from a
  controller. `HYPOTHESIS` — inert with no controller. Probe: log `GetActorRotation()` per tick on a
  controller-less pawn; a real cost shows as rotation being overwritten.
- **`UpdateNavAgent()` runs twice extra** (`:162`, `:178`) and calls `RootComponent->UpdateBounds()` +
  `NavMovementInterface->UpdateNavAgent(*this)` when `bUpdateNavAgentWithOwnersCollision` is true
  (**default true**, `NavigationTypes.h:428`). `MECHANISM` — `UNavMoverComponent::UpdateNavAgent`
  (`NavMoverComponent.cpp:207-215`) then **overwrites `NavAgentProps.AgentRadius`/`AgentHeight` from the
  actor's collision cylinder**, silently discarding hand-set values (`TheatreActor.cpp:51-54`: radius 50,
  height 50, step 20). `AgentRadius` feeds `MyDefaultAcceptanceRadius` (`PathFollowingComponent.cpp:705`)
  and every reach test. **This is a real, silent behavioural change from choosing `APawn`.** Probe: log
  `NavAgentProps.AgentRadius/AgentHeight` at `BeginPlay` on both variants.

### Position for the record — the lead owns the call

**Recommend `AActor` implementing `INavAgentInterface`, not `APawn`.** `APawn` buys ~40 lines Theatre has
already written, and brings one concrete regression risk (the `UpdateNavAgent` collision overwrite of
hand-tuned `NavAgentProps`) plus dormant possession machinery. Its only structural advantage — satisfying
`UpdateMovementComponent`'s `Cast<APawn>` — is **already neutralised by a 6-line override that is proven
to tick in the editor world.** Two-way door (greenfield class, new plugin, no external contract), so this
is not an escalation.

**But D7's actual rationale is content-side, not code-side, and this section does not touch it.** D7
justifies `APawn` by `TryGetPawnOwner()` returning null in a gameplay AnimBP. That is a real and
different argument, it is **unverifiable from source** (binary uasset), and **checklist step 1 is what
settles it.** If the ABP calls `TryGetPawnOwner()` and casts to a specific character class, D7 is right
on grounds this section cannot see. **Whichever base class wins, set
`bUpdateNavAgentWithOwnersCollision = false` explicitly in the new component's constructor.**

---

## §8 — Plugin config plumbing for `SimulationAnimBlueprintClass`

See corrections C1 and C2 first — the class is `Config=Theatre`, and the property is a **hard**
`TSubclassOf`.

### Where UE searches for plugin config

`MECHANISM` — plugin config is registered during **plugin mounting**, in
`Runtime\Projects\Private\PluginManager.cpp:1920-1943`: per plugin it calls
`FConfigCacheIni::RegisterPlugin(PluginName, Plugin.GetBaseDir(), ...)` (`:1934`) and
`FConfigContext::Load(*Plugin.Name)` (`:1936-1939`), then
`FConfigCacheIni::AddMultiplePluginsToAllBranches(PluginNames)` (`:1943`). This is structurally earlier
than `LoadModulesForEnabledPlugins` (`:2842`).

`MECHANISM` — the layer template is `GPluginLayers[]`,
`Runtime\Core\Public\Misc\ConfigHierarchy.h:52-71`:
- `{PLUGIN}/Config/Base{TYPE}.ini` — **deprecated in 5.8** (`:59`)
- **`{PLUGIN}/Config/Default{TYPE}.ini` — the current convention (`:61`)**
- `{PLUGIN}/Config/{TYPE}.ini` — deprecated (`:64`)
- `{PLUGIN}/Config/{PLATFORM}/{PLATFORM}{TYPE}.ini` (`:66`)
- then `{PROJECT}/Config/Default{TYPE}.ini` and its platform variant (`:68, :70`)

Precedence, later wins: plugin `Base` < plugin `Default` < plugin `{TYPE}` < plugin platform <
**project's own `Default{TYPE}.ini`**. `{TYPE}` is the **branch name** being resolved, not literally the
plugin name.

### The section header, derived not guessed

`MECHANISM` — `UClass::GetConfigName()`
(`Runtime\CoreUObject\Private\UObject\Class.cpp:7144-7186`) checks `ClassConfigName` against known names
(`NAME_Editor` → `GEditorIni`, `NAME_EditorSettings`, `NAME_EditorLayout`, `NAME_EditorKeyBindings`,
`NAME_None` → fatal). Anything else — including `"Theatre"` — falls to the `else` branch (`:7172-7185`),
which calls `FConfigContext::ReadIntoGConfig().Load(*ClassConfigName.ToString(), ConfigGameName)`, i.e.
it loads a **custom branch literally named "Theatre"**, backed by `Theatre.ini` merged from the
`DefaultTheatre.ini` layers above. **Not `Editor.ini`.**

Section headers are `[/Script/<Module>.<ClassName>]`, class name without the `U` prefix. For
`UTheatreStageSettings` in module `Theatre`:

```ini
[/Script/Theatre.TheatreStageSettings]
SimulationAnimBlueprintClass=/Game/Path/To/ABP_Foo.ABP_Foo_C
```

`MECHANISM` — `TSubclassOf` is backed by `FClassProperty`, whose `ImportText_Internal`
(`Runtime\CoreUObject\Private\UObject\PropertyClass.cpp:100-102`) delegates to
`FObjectProperty::ImportText_Internal`, which **resolves the `UClass` object by object path** — hence the
generated-Blueprint-class form `<PackagePath>.<AssetName>_C`.

`MECHANISM` — a plugin `Config/Default*.ini` example that is not just CoreRedirects:
`Engine\Plugins\Fab\Config\DefaultFab.ini:1` → `[/Script/Fab.MegascansMaterialParentSettings]` with
`MaterialParents=(...)`. (`Engine\Plugins\Experimental\Mover\Config\DefaultMover.ini` exists but is
`[CoreRedirects]` only.)

### Does it load in an Editor target that skips `EditorInit()`?

`MECHANISM` — config reaches the CDO the first time a `CLASS_Config` class's CDO is constructed:
`UObjectGlobals.cpp:4272-4274` — `if (bIsCDO || Class->HasAnyClassFlags(CLASS_PerObjectConfig)) { Obj->LoadConfig(...); }`,
unconditionally, as part of `UObject` construction. That happens when the `Theatre` module registers its
native classes at module load (`Theatre.uplugin:22`, `LoadingPhase: PostEngineInit`). **Nothing in that
chain depends on `EditorInit()`.**

`HYPOTHESIS` — whether Theatre.exe's bootstrap actually reaches
`LoadModulesForEnabledPlugins(PostEngineInit)` and native class registration **in the normal order**,
given the established fact that Theatre.exe skips `EditorInit()` for other subsystems. Probe: create
`DefaultTheatre.ini` with a test value, then log
`GetDefault<UTheatreStageSettings>()->SimulationAnimBlueprintClass` and confirm non-null in a Theatre.exe
run. **This is plan item 0.3 and it is the whole point of the no-payload test.**

`HYPOTHESIS (raised by correction C2, and it is the real risk here)` — because the property is a **hard**
`TSubclassOf`, its value is resolved by an object-path load during CDO construction at module-load time.
Whether a Blueprint-generated `_C` class in a *plugin content* directory is loadable that early is
**unverified.** If it is not, `LoadConfig` leaves the property null and `SetAnimInstanceClass(None)`
happens again — **identical symptom to having no ini at all.** Probe: the same log as above, plus a second
log of the ini's raw string value via `GConfig->GetString(TEXT("/Script/Theatre.TheatreStageSettings"), TEXT("SimulationAnimBlueprintClass"), Out, TEXT("Theatre"))`.
**A non-empty string with a null `TSubclassOf` is the signature of an early-load failure and is a
completely different fix from a missing ini.** Do not conflate them.

### Gotchas

`MECHANISM` — **`CanContainContent` does not gate config loading.** `PluginManager.cpp:1952`
(`if (Plugin.Descriptor.bCanContainContent) { ...AddUniqueToSection(Core.System, Paths, Plugin.GetContentDir())... }`)
gates only **content-folder mounting**, a separate block from the unconditional config-mount loop at
`:1920-1943`. `Theatre.uplugin:13` already has `"CanContainContent": true`, but it is irrelevant here.
No other `.uplugin` field gates config loading.

`MECHANISM` — separately, `PluginManager.cpp:1938` calls `ConfigContext.Load(*Plugin.Name)` using the
**plugin's own name** as the branch, which for this plugin is literally `"Theatre"`. So `DefaultTheatre.ini`
is loaded into a `"Theatre"` branch *independently of and in addition to* the class's `Config=Theatre`
specifier. **The two coincide only because the plugin is named "Theatre" and the class chose a matching
config name — this is not a general rule and should not be relied on if either is ever renamed.**

---

## §9 — Part 2: the plan to v1 acceptance

Ordering honours the brief: two zero-build investigations gate component work, and the A′ precondition
probe folds into the **first** component build behind a CVar rather than consuming its own cycle.

**Legend.** Owner `L` = lead-only (editor, binary assets, builds, visual QA). Owner `A` = agent-writable.
Every build and every visual check is `L` by standing rule.

### Stage 0 — zero-build, starts today, gates everything

| # | Item | Owner | Gate | Exit evidence |
|---|---|---|---|---|
| 0.1 | **Locate `SandboxCharacter_Mover_ABP`.** The investigating agent searched `C:\dev` to depth 6 and found zero hits; brief 37 says GAS is at `C:/Unreal Projects/GameAnimationSample`, outside that root. Confirm the path, or confirm the project must be re-acquired. | L | none | absolute path to the `.uasset`, or "GAS not present" |
| 0.2 | **Run §3's 13-step checklist against the ABP.** Steps 1–3 answer the route question, step 6 captures the literal tag list, **step 9 is the highest-value check** (predictor route vs CMC route), step 12 catches fast-path bindings that a node search misses. | **L (binary uasset — agents cannot read, diff, or review it)** | 0.1 | filled checklist: route verdict, literal tag list, the four sampling numbers, and an explicit predictor-vs-CMC answer |
| 0.3 | **`Config/DefaultTheatre.ini` + a stock mannequin AnimBP, run in `Theatre.exe`.** Content per §8. Must include the two-log probe (resolved `TSubclassOf` **and** raw ini string) so a null-class failure is distinguishable from a missing-ini failure. **Also requires 1.2 below**, or the anim flag is a silent no-op and the test returns a false negative. | A writes the ini + probes; **L builds and runs** | 1.2 co-lands | Theatre.exe log showing a non-null anim instance class **and** a mannequin visibly posing in the Theatre editor world |
| 0.4 | **0b payload audit, extended to the traversal chain** — Chooser tables, montages, `GameplayInteractions` reachability. Brief 37 already notes this is materially larger than locomotion-only. | **L (editor reference viewer)** | 0.2 (the tag/Chooser answer scopes it) | byte count + reachable-asset list for Part 1's payload commit |
| 0.5 | **Ratify brief 37, amended.** Apply corrections C1–C4, resolve §11's five decision requests, and settle D7 with 0.2's answer to checklist step 1. | L | 0.2, 0.3 | ratified brief + ADR amendments |

**Stage 0 contains no C++ and no builds except 0.3's. If 0.2 returns "CMC route", the plan changes before
any component code exists — which is the entire reason it is first.**

### Stage 1 — corrections that ride along, no dedicated build

| # | Item | Owner | Gate | Exit evidence |
|---|---|---|---|---|
| 1.1 | **Fix `TheatrePathFollowingComponent::UpdateMovementComponent`** to `return NavMovementInterface.IsValid();` (§2). Restores the only cheap early-failure signal in the chain. | A | none | diff; correct-by-inspection, verified by probe P2 in stage 2 |
| 1.2 | **Fix the `SetUpdateAnimationInEditor` ordering.** Call it in `MakeCharacter` **after** `SkelComp->RegisterComponent()` — `SkeletalMeshComponent.cpp:5434-5442` makes it a no-op when unregistered, and `BeginPlay`'s `if (SkelComp)` guard (`TheatreActor.cpp:69-72`) is false for any actor whose mesh is built later. This is brief 37's "mark ordering constraint", confirmed at source with an extra gate the brief does not mention. | A | none | diff; verified by 0.3's run |
| 1.3 | **A grep-based automation test asserting `CustomNavLinkId` is never set** anywhere in the tree. Acceptance criterion 7 is a negative claim about the whole codebase and must be mechanical, not asserted. Justified by `MECHANISM`: `:932-933` / `:961-962` are unguarded `NavSys` derefs — a **crash**, not a no-op. | A | none | test under `Theatre.Blocking.*`, green |

### Stage 2 — first component build: skeleton + the A′ verdict in one cycle

| # | Item | Owner | Gate | Exit evidence |
|---|---|---|---|---|
| 2.1 | **New proxy actor class** in the new plugin, base class per 0.5's D7 ruling, implementing `INavAgentInterface` either way. Set `bUpdateNavAgentWithOwnersCollision = false` explicitly (§7). | A | 0.5 | compiles (L), spawns in Theatre.exe |
| 2.2 | **`INavMovementInterface` implementor: the 14 live methods** from §1; the remaining 15 stubbed to constants with a comment naming `CrowdFollowingComponent` as their only caller. `UActorComponent`-derived, **not** `UMovementComponent`. `CanStopPathFollowing()` returns true (§2 G13 is a silent FSM freeze otherwise). | A | 2.1 | compiles; component discoverable by `FindComponentByInterface` |
| 2.3 | **Probes P1–P6 (§2) plus the CVar-gated ticker fallback.** `Theatre.Proxy.DriveMode` ∈ {`PathFollowing`, `Ticker`}: PathFollowing consumes `RequestDirectMove`'s **direction only**, Ticker interpolates the polyline from the A1.2 profile. **The build lands motion whichever way P1 answers.** | A | 2.2 | **ONE build** |
| 2.4 | **Run it. This is the A′ verdict.** | **L** | 2.3 | P1 log present ⇒ A′ confirmed, amend ADR 24 + ADR 32 D4. P1 absent ⇒ **A′ formally abandoned**, Ticker mode is the recorded alternative, D9 amended. **Also read P4** — it settles whether 0a's `GetFeetLocation()` was real or `InvalidLocation` (§2), which retroactively validates or corrects the 0a record. |
| 2.5 | **Speed clamp per §11 DR-1's ruling.** `RequestDirectMove`'s magnitude is garbage by construction; without an explicit clamp the proxy teleports waypoint-to-waypoint and it will look like success. | A | **DR-1 ruled** | traced-position OBJ dump showing per-frame displacement ≈ profile speed × dt, not segment length |
| 2.6 | **`code-reviewer` checkpoint — the riskiest core work.** | A | 2.5 | findings triaged |

### Stage 3 — the publish surface (AC 2)

| # | Item | Owner | Gate | Exit evidence |
|---|---|---|---|---|
| 3.1 | **Publish the tag container + `HasGameplayTag`**, with the literal tag list from 0.2 step 6. Per §3 this is the cheap path that satisfies the whole `IsOnGround`/`IsFalling`/… block. | A | 0.2 step 6 | tags visible in the ABP; a logged assertion, not a viewport impression |
| 3.2 | **Publish velocity / transform / mode name + change delegate**, in whichever route 0.2 steps 1–3 identified. If the struct route with `Break FMoverDefaultSyncState` — document loudly that our plain world values are correct **only because we never set a movement base**. | A | 0.2 steps 1–3 | per-tick log of the ABP-visible value diffed against the component's published value |
| 3.3 | **Floor check, only if 0.2 step 5 found `Is Slope Sliding`** or step 7 found consumed `FHitResult` pins. Otherwise **do not build it** — §3 shows only one `FHitResult` is BP-observable and `bWalkableFloor` is unreachable from BP. | A | 0.2 steps 5, 7 | either a passing slope test, or a recorded decision not to build it |
| 3.4 | **`IPoseSearchTrajectoryPredictorInterface` implementor** — all five methods (all mandatory, C++ only), `FTransformTrajectory` (**not** the pre-5.7 names, correction C3), future samples only, array length exactly `history + 1 + prediction` using 0.2 step 9's four numbers. **Thread-safe by construction per §11 DR-2** — snapshot or double-buffer, no USD, no traces, no non-atomic writes. Ordered **after** the movement update (§4's `TimeInSeconds = InDeltaTime` contract). | A | 0.2 step 9, **DR-2 ruled** | `Predict()` entered on frame 1 (logged, with `IsInGameThread()`); motion-matching pose changes with the profile |
| 3.5 | **AC 2's evidence, mechanically.** Per §10 attack B1, replace "pose changes when the profile changes" with a logged file: published velocity vs ABP-visible velocity per tick, plus the selected pose/anim asset name per tick. | A writes the dump; **L runs and eyeballs** | 3.1–3.4 | a file in `Saved/TheatreNav/`, not a viewport impression |
| 3.6 | **`code-reviewer` checkpoint — post-integration.** | A | 3.5 | findings triaged |

### Stage 4 — the D6 seam (AC 4)

| # | Item | Owner | Gate | Exit evidence |
|---|---|---|---|---|
| 4.1 | **Root-motion hand-off**, exactly the §5 four-call chain. Guard all seven silent-zero-delta traps; assert loudly on `bHasRootMotion == false`. **Record that `FRootMotionSource` is unavailable** (CMC-only, §5) so nobody reaches for it later. | A | 2.4 | compiles |
| 4.2 | **Exercise the seam with a REAL stock root-motion montage on the mannequin, not a synthetic transform driver** (§10 attack B4). This folds in the brief's separate "root motion in a non-PIE editor world is unprobed" open item at zero extra cost, and it tests the mechanism v1.5 will actually use. | A writes the harness; **L runs** | 4.1, 0.3 | logged non-zero root-motion delta in Theatre.exe + position/velocity continuity within **DR-3's derived tolerance** |
| 4.3 | **`WorldType` probe** (§5) — log `(int32)GetWorld()->WorldType`. If not `EWorldType::Editor`, `ShouldTickPose`'s early-out is missed and `AreActorsInitialized()` becomes live. Costs one line; folds into 4.2's run. | A | 4.1 | one log line |

### Stage 5 — acceptance sweep

| # | Item | Owner | Gate | Exit evidence |
|---|---|---|---|---|
| 5.1 | **AC 5** — capture in `RTS_ParentBoneSpace` (`TheatreWaypointTake.cpp:257`), A1.3(c). | A | 3.x | the A1.3-required unit test pinning multiplication order |
| 5.2 | **AC 6** — no-walkable-route reported verdict, not a silent partial path. Existing nav machinery. | A | none | automation test |
| 5.3 | **AC 1** — proxy walks a solved path at profile speed with motion-matched locomotion visibly changing. | **L (visual QA)** | all above | lead sign-off + the 3.5 dump |
| 5.4 | **AC 3** — A′ confirmed, **or** formally abandoned per §10 attack B2's split criterion (a working alternative, not a document). | L | 2.4 | ADR amendment |
| 5.5 | **Final `code-reviewer` gate, then `docs-writer`** — ADR amendments for 24, 32 D4, 35 D7 (type rename C3). | A | 5.1–5.4 | ADRs updated |

### Blocked on lead-only editor work — the honest list

- **0.1, 0.2** (ABP inspection) — **gates 3.1, 3.2, 3.3, 3.4 completely.** Agents cannot read, diff, or
  review binary uassets. If 0.2 does not happen, Stage 3 stalls; there is no agent workaround.
- **0.4** (payload audit, reference viewer) — gates Part 1's payload commit.
- **Every build and every visual check** — 0.3, 2.4, 4.2, 5.3.
- **All Chooser-table and montage work** (v1.5) — lead-only by the same constraint.
- **§11's five decision requests** — 2.5 and 3.4 are hard-blocked on DR-1 and DR-2.

### Decisions this investigation puts pressure on

| Decision | Pressure | Where |
|---|---|---|
| **D2** | Its own dichotomy is a false partition (accessors *are* struct readers); the real surface is **gameplay tags**; and Blueprint has no duck typing, so the adapter is not "small" in the sense implied. | §10 A1–A4 |
| **D7** | `AActor` recommended on code-side grounds; the brief's cited liaison `Cast<APawn>` prerequisite **does not exist** in Theatre's code. D7's real (content-side) argument is untouched and settled by checklist step 1. | §7, §10 B3 |
| **Open items list** | The "fifth candidate" is refuted as stated and should be **closed as won't-investigate**, not carried. | §6, §10 B5 |
| **AC 2, AC 3, AC 4** | AC 2 is a viewport impression in a project with a written no-viewport-observation rule; AC 3 is dischargeable by writing a document; AC 4 has an unpinned tolerance. | §10 B1, B2, DR-3 |
| **D3 / D5** | Internally inconsistent on where "measured obstacle dimensions" come from. | §10 B6 |
| **ADR 35 D7** | Names types that no longer exist, and mis-identifies its own one-way door. | C3, §10 A4 |

---

## §10 — Part 3: pushback

Brief 37 is a DRAFT. Below is what survived and what did not. Two things held under real attack and are
named as such; six did not.

### What HOLDS AFTER SCRUTINY

**D1 (own the component, don't subclass Mover) — holds, with one downside the rationale omits.** I tried
to break it on "Mover gives you floor checks and based movement free." §3 kills that: the floor result is
BP-reachable only as a single `FHitResult`, based movement is fake-able, and the trajectory is being
replaced regardless. The netcode really is the bulk. **But the rationale claims owning it "removes an
upstream to drift from," and that is only true of the *code*.** Under D2 the **content** stays coupled to
Mover's shape. So a Mover API change now breaks the **AnimBP silently** instead of breaking our compile
loudly — strictly worse failure mode on that axis. Fix, cheap: pin the ABP fork and add a startup
assertion on the Mover-shaped values we mirror, so drift is detectable rather than mysterious.

**D8 (report "no walkable route", never invent) — holds.** I tried to break it as a UX problem (director
gets a refusal instead of a result). It survives: ADR 34 already established that env collision lies, and
inventing a bridge over a lie is exactly the silently-wrong-output class this project has been burned by.
The topological analogue of A1.2 is the right call.

### A — Attacks on D2, the author's declared weak point

**A1. The kill shot's own dichotomy is a false partition — and this is verified, not argued.**
The brief frames it as accessors vs. sync-state structs with materially different costs.
`MoverComponent.cpp:2202` shows `GetVelocity()` *is* a thin read of `LastMoverDefaultSyncState`
(`MoverComponent.h:856`), which is the same double-buffered struct `GetSyncState()` returns (`:2543`).
Same data, two spellings. **The route changes the adapter's shape, not the publish obligation.** So the
brief's stated consequence — "sync-state structs ⇒ the no-networking premise takes a real haircut" —
does not follow. The non-netcode bulk is tags (cheap), based movement (fake-able), trajectory (replaced).
**Rewrite the kill shot's question.** The question that actually sizes the work is step 6: *what is the
literal gameplay-tag list?*

**A2. D2 names four values to publish, and the one it is most confident about is the one that is
ambiguous.** "A1.2's derived speed profile already *is* the velocity — this is routing, not new
computation." But under A′ there are **two** velocities arriving at this component and they disagree by
orders of magnitude: the profile speed, and `PathFollowingComponent.cpp:1153`'s
`(CurrentTarget - CurrentLocation)/DeltaTime` — which is, by construction, the whole remaining segment in
one frame, never clamped (`GetMaxSpeedForNavMovement()` is deceleration-only, `:1649`). **Publish the
wrong one and the AnimBP sees tens of thousands of cm/s and selects a sprint or fall pose while the actor
moves correctly at walking speed.** That is silently-wrong output with a plausible appearance — the exact
class this project keeps paying for. D2 must state, in the decision text, that
`RequestDirectMove` contributes **direction only** and the profile contributes magnitude. **Escalated as
DR-1.**

**A3. "Accessors ⇒ a small adapter" assumes Blueprint does duck typing. It does not.**
Blueprint variable bindings and cast nodes are typed to a **concrete class**. D1 forbids subclassing
`UMoverComponent`, so a node typed `Mover Component` will not bind to
`UTheatreProxyMovementComponent` no matter how byte-identical our accessor signatures are. **The ABP must
be edited either way** — which is lead-only binary-uasset work, repeated on every GAS content update. So
the accessors-vs-struct answer changes the *size* of a mandatory ABP edit, not whether one is needed, and
D2's "small adapter" framing understates the recurring cost. `HYPOTHESIS` on the escape hatch (the ABP
might bind through a Blueprint Interface rather than a concrete type) — **and this is a fourth question
that belongs in the kill shot, arguably ahead of the existing three:** *is the ABP's cached component
variable typed to a concrete `UMoverComponent`/`UCharacterMoverComponent`, or to an interface?* Checklist
step 12 captures it. The third option the brief never considers — **impersonate rather than publish**
(present a `UMoverComponent`-shaped facade so unmodified content binds) — should be explicitly ruled out
rather than silently skipped, because it is what decides whether an ABP fork is on the critical path
forever.

**A4. D2 and ADR 35 D7 mis-identify their own one-way door, and name types that do not exist.**
The brief treats the predictor's field list as the one-way door. It is **three fields** — `Position`,
`Facing`, `TimeInSeconds` (`TrajectoryTypes.h:23-29`) — fixed by an **Engine-module** struct we do not
control. **There is nothing to decide.** Meanwhile the brief and ADR 35 name
`FPoseSearchQueryTrajectory` / `FPoseSearchQueryTrajectorySample`, which were renamed and relocated in
5.7 (correction C3). The **actual** one-way doors this investigation found are different and more
dangerous:
1. **Thread-safety.** The only entry point is `BlueprintThreadSafe`
   (`PoseSearchTrajectoryLibrary.h:197-201`), so `Predict()`/`GetCurrentState()` will very likely be
   called from a **worker thread**. Design the publish surface as game-thread-only and you bake a race
   into a public contract. **Escalated as DR-2.**
2. **Position semantics.** The reference impl reports the **primary visual component's** world transform
   (`MoverPoseSearchTrajectoryPredictor.cpp:129,142`), not the actor root. And Theatre's own
   `MakeCharacter` does `SkelComp->SetRelativeRotation(FRotator(0.0f, -90.0f, 0.0f))`
   (`TheatreActor.cpp:221`). **So root facing and visual-component facing differ by 90° by construction
   in this codebase.** Report the wrong one and every trajectory sample's `Facing` is yawed 90° — motion
   matching selects strafe poses for forward motion, which looks like a tuning problem and is not.
   **Escalated as DR-4.**

### B — Attacks elsewhere in D1–D9 and the acceptance criteria

**B1. AC 2 violates this project's own written instrumentation discipline.** "the AnimBP is demonstrably
reading them (**pose changes when the profile changes**)" is a viewport impression. Worklist 36 says, in
this very document family: *"Instrument the spike with files and logs, not viewport observation"* — and
ADR 33 D7 established that no debug-render path is confirmed working in `Theatre.exe` at all. A pose that
"changes" is also satisfied by an idle fidget or a partial blend. **Fix (plan item 3.5):** require a
dumped file — published velocity vs ABP-visible velocity per tick, plus the selected pose/anim asset name
per tick. Then AC 2 is a diff, not an opinion.

**B2. AC 3 is not an acceptance criterion — it is dischargeable by writing a document.**
"…drives the component through `INavMovementInterface`, **or A′ is formally abandoned in favour of a
recorded alternative**." As written, v1 passes with **no working drive mechanism at all**, provided
someone writes the abandonment down. **Fix: split it.** AC 3a — the mechanism works, evidenced by probe
P1. AC 3b — if P1 is negative, motion is produced by the CVar ticker path with an **equivalent published
state surface**, evidenced by AC 2's dump. Abandonment must cost a working fallback, not a paragraph.

**B3. D7's rationale cites a Theatre code path that does not exist.** The brief lists "the liaison's
`Cast<APawn>` controller-prerequisite path" as something `APawn` fixes. §7: `Source\Theatre` contains
**no** `Cast<APawn>`, no `AController`, no `AAIController` anywhere — and `TheatrePathFollowingComponent`
deliberately overrode the one real Pawn requirement away. Worse, `APawn` brings a **silent regression**:
`bUpdateNavAgentWithOwnersCollision` defaults true (`NavigationTypes.h:428`), `APawn` auto-calls
`UpdateNavAgent()` twice (`Pawn.cpp:162,178`), and `UNavMoverComponent::UpdateNavAgent`
(`NavMoverComponent.cpp:207-215`) then **overwrites `AgentRadius`/`AgentHeight` from the collision
cylinder** — discarding hand-set values that feed `MyDefaultAcceptanceRadius` and every reach test.
**D7's conclusion may still be right** — its real argument is `TryGetPawnOwner()` in the ABP, which is
content-side and unverifiable from source. **But it should be ratified on that argument, tested by
checklist step 1, not on a code prerequisite that isn't there.** And set
`bUpdateNavAgentWithOwnersCollision = false` explicitly either way.

**B4. D6 ships the seam in v1 but AC 4 validates it against a synthetic consumer.** "exercised by a test
that takes and returns control" — a test harness driving transforms is not the v1.5 consumer. The real
consumer is a root-motion montage whose delta comes out of the anim system, gated by seven distinct
silent-zero-delta traps (§5) including one that is a **live bug in Theatre today** (`:69-72` / `:216-222`
ordering, plus the `IsRegistered()` gate). A synthetic test passes and tells you nothing about whether the
seam fits root motion. **Fix (plan item 4.2), and it is nearly free:** exercise the v1 seam with a **stock
mannequin root-motion montage**. That validates the actual mechanism *and* folds in the brief's
separately-listed "root motion in a non-PIE editor world is unprobed" open item, in the same build.

**B5. The open-items list carries an investigation whose value is negative.** "The stale Mover fork … is
an un-eliminated fifth candidate. **Cheap to falsify**; do not treat as diagnosed." Two problems. First,
its stated mechanism is **refuted** (§6, correction C4) — FSM registration lives in inherited, unmodified
liaison/simulation code, so the commented block is redundant rather than load-bearing. Second, and worse:
**A′ deletes this code path, so no answer changes any decision.** "Cheap to falsify" is how the previous
four builds were each justified. **Fix: close it as WON'T-INVESTIGATE with the trigger "fallback C is
entered."** Leaving it on the list is an invitation to spend build number five on it.

**B6. D3 and D5 contradict each other on provenance, and it lands on a one-way door.**
D3 is flagged **one-way** (mark schema) and justified partly by: *"USD env has no ledge annotation and
ADR 34 established its collision frequently lies."* D5 then has the Chooser pick the traversal variant
**from measured obstacle dimensions**. Measured off what? If off env collision, D5 is measuring the same
lying geometry D3 used as its reason for distrust — and a Chooser fed bad dimensions picks a vault where a
climb was needed, which is silently-wrong output at blocking fidelity. If off the ADR 34 render-geometry
substitution path, that is a **real dependency** on a mechanism ADR 34 makes permanently editor-only and
nav-bake-scoped, and it must be written down. If instead the director supplies dimensions with the mark,
that **enlarges the mark schema** beyond D5's claimed "one action value plus an optional override" — and
the schema is the one-way door. **Fix: name the measurement source in D5 explicitly, before the mark
schema is frozen.** This is v1.5 work, so it is cheap to fix now and expensive after
`FTheatreMarkSection` ships.

**B7. AC 4's "velocity continuity" has no tolerance, and this project has a ratified precedent for
exactly that.** ADR 33 D12 rules that snap tolerances are **DERIVED from the erosion inset, never
chosen**. AC 4 asks for "position and velocity continuity" with no threshold — so whoever implements it
invents one, and an invented threshold that passes is indistinguishable from a correct one. **Escalated as
DR-3.**

---

## §11 — Decision requests for the lead

Five items where a wrong choice produces **plausible-looking, silently-incorrect output** rather than an
error. Each is held open rather than defaulted. **Plan items 2.5 and 3.4 are hard-blocked on DR-1 and
DR-2.**

| # | Ambiguity | Candidate readings | Blocks |
|---|---|---|---|
| **DR-1** | **Where does the proxy's speed magnitude come from?** `RequestDirectMove`'s argument is `(CurrentTarget - CurrentLocation)/DeltaTime` — the whole remaining segment in one frame, unclamped (`PathFollowingComponent.cpp:1153`, `:1649`). | (a) direction from `RequestDirectMove`, magnitude from the A1.2 profile — *recommended*; (b) clamp `RequestDirectMove`'s magnitude to a new `MaxSpeed` `UPROPERTY`; (c) clamp to `FNavAgentProperties`; (d) clamp to a Theatre stage setting. **Wrong pick: proxy teleports waypoint-to-waypoint, or the AnimBP sees 10,000+ cm/s and picks a sprint pose while the actor walks. Both look like success.** | 2.5 |
| **DR-2** | **Is the component's publish surface game-thread-only or thread-safe?** The predictor's only entry point is `BlueprintThreadSafe` (`PoseSearchTrajectoryLibrary.h:197-201`), so `Predict()`/`GetCurrentState()` are likely called off the game thread. | (a) double-buffer / snapshot the published state — *recommended, and it is a one-way door on the public contract*; (b) game-thread-only + assert; (c) lock. **Wrong pick bakes a race into a public surface and manifests as intermittent pose glitches, not a crash.** | 3.4 |
| **DR-3** | **AC 4's position/velocity continuity tolerance.** Unpinned. ADR 33 D12's ratified precedent is that tolerances are **derived, never chosen**. | (a) derive from the A1.2 profile's per-frame displacement at the shot's peak speed; (b) derive from the erosion inset as D12 does; (c) pick a number. **(c) is the failure mode: an invented threshold that passes is indistinguishable from a correct one.** | 4.2 |
| **DR-4** | **Does the trajectory report the actor root or the primary visual component?** The reference impl reports the visual component (`MoverPoseSearchTrajectoryPredictor.cpp:129,142`) and Theatre's `MakeCharacter` yaws `SkelComp` by **−90°** (`TheatreActor.cpp:221`). | (a) visual component, matching the reference impl — *recommended*; (b) actor root; (c) root with the mesh offset composed out. **Wrong pick yaws every `Facing` sample 90°: motion matching selects strafe poses for forward motion, and it reads as a tuning problem.** | 3.4 |
| **DR-5** | **D5's "measured obstacle dimensions" — measured off what?** (§10 B6.) | (a) ADR 34's render-geometry substitution — a real, recordable dependency; (b) env collision — the geometry ADR 34 proved lies; (c) director-supplied on the mark — **enlarges the mark schema, which is D3's one-way door.** | mark schema freeze (v1.5, but decide before `FTheatreMarkSection` ships) |

---

## §12 — What could NOT be determined statically

1. **The actual kill shot — what `SandboxCharacter_Mover_ABP` reads.** Binary uasset. It was also **not
   found** in a depth-6 search of `C:\dev`; brief 37 places GAS at `C:/Unreal Projects/GameAnimationSample`,
   outside that root. **Lead-only. Plan items 0.1 → 0.2.**
2. **Whether the ABP uses Property Access / fast-path bindings.** These bind directly to component
   properties and **do not appear in a node-name search** — the single most likely way §3's checklist
   yields a false negative. Checklist step 12.
3. **The ABP's actual trajectory sampling numbers.** Literal pin values; they size `Predict()`'s output.
   Checklist step 9.
4. **Whether `RequestDirectMove` was reached in the 2026-09-03 runs.** Strong inference chain (§2), zero
   probes there. **Probe P1.**
5. **Whether 0a's `GetFeetLocation()` returned real coordinates or `FNavigationSystem::InvalidLocation`.**
   Both produce the observed `Blocked`. **Probe P4. This is the biggest open question in the brief's
   premises and it retroactively affects the 0a record.**
6. **`GetWorld()->WorldType` in Theatre.exe's non-PIE editor world.** Decides whether `ShouldTickPose`'s
   editor early-out applies. One log line; plan item 4.3.
7. **Whether `MakeCharacter` runs before or after `BeginPlay`** in practice — decides whether
   `SetUpdateAnimationInEditor(true)` ever takes effect today. Runtime-determined; plan item 1.2 makes it
   moot.
8. **Whether a hard `TSubclassOf` to a Blueprint `_C` class resolves during CDO construction at module
   load.** Correction C2's risk. **A non-empty raw ini string with a null `TSubclassOf` is the signature —
   and a completely different fix from a missing ini.** Plan item 0.3's two-log probe.
9. **Whether `Predict()` genuinely runs on a worker thread.** Inferred from `meta = (BlueprintThreadSafe)`,
   not proven. `UE_LOG` of `IsInGameThread()` from inside our impl on frame 1.
10. **Whether `GVarPoseSearchTrajectoryUseWarpedMontage` defaults on** (`PoseSearchTrajectoryLibrary.cpp:816`).
    If on, **and** our predictor is outered to an AnimInstance, `Predict()` is **skipped whenever a montage
    is active** — a direct hazard for a montage-driven traversal seam. Read the cvar registration or
    `Log console variables` at runtime.
11. **Whether `HandleTransformTrajectoryWorldCollisionsWithGravity`'s world traces are legal from a worker
    thread in a non-PIE editor world.** Untested.
12. **Why Mover's tick functions do not fire.** Deliberately **not** hypothesised further (§6). Static
    source says they should; they do not; A′ deletes the path. Closing this as won't-investigate is a
    recommendation, not a finding.
13. **`.uasset` contents generally** — whether any montage in the payload has `bEnableRootMotion`, whether
    the ABP sets `RootMotionMode`, what the Chooser tables contain. All lead-only.
14. **The `ABP_MannyExtended` byte-count signal** noted by the investigating agent is **not** a content
    read and must not be treated as evidence of anything.
