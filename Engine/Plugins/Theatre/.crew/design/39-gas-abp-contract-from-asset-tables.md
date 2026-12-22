# 39 — The GAS ABP contract, read from uasset name tables

**Status: INVESTIGATION COMPLETE. AMENDS DOC 38. Brief 37 needs one estimate change and one decision
confirmed.** Written 2026-09-03 after the lead supplied the GAS location
(`C:\Unreal Projects\GameAnimationSample`). No source was compiled; no `.uasset` was opened in an editor;
no asset was modified.

**This document closes the kill shot.** Brief 37 §"Risks & open questions" opens with *"KILL SHOT — what
does `SandboxCharacter_Mover_ABP` actually read?"* and both brief 37 and doc 38 route it to lead-only
editor work on the grounds that *"agents cannot read, diff, or review"* binary uassets. **That premise is
partly false**, and the consequence is that doc 38 §3/A1 and §10 A3 — two conclusions reached by static
C++ reading *about content assumed unreadable* — are wrong.

---

## §0 — How this was obtained, and the limits of the method

`MECHANISM` — a UE `.uasset` stores its **name table**, **import table**, the serialised
`ImplementedInterfaces` property, **UserDefinedStruct field names**, and the Blueprint compiler's
generated `CallFunc_<Function>_<Pin>` locals as **plaintext**. Extraction used:

```bash
tr -cs '[:print:]' '\n' < Asset.uasset | awk 'length($0)>=4' | sort -u
# UserDefinedStruct fields carry a _<idx>_<32 hex> suffix:
... | grep -E "_[0-9]+_[0-9A-F]{32}$" | sed -E 's/_[0-9]+_[0-9A-F]{32}$//'
```

**Evidence classes, and they are not equal:**

| Class | What it is | Label |
|---|---|---|
| Asset names, `/Script/*` imports, `ImplementedInterfaces` graph lists, UserDefinedStruct field names | serialised data read directly | `MECHANISM` |
| `CallFunc_<Fn>_<Pin>` locals | the Blueprint compiler emits these per called function — the node **exists in a compiled graph** | `MECHANISM` for existence |
| *Which* graph, on what branch, whether it is on the live path | not recoverable | `HYPOTHESIS` |
| Literal pin values — ints, floats, bools, enum selections | binary property data | **NOT RECOVERABLE** |
| Chooser table rows, montage flags | binary property data | **NOT RECOVERABLE** |

**Two discipline notes, both learned the hard way in this same session.**

1. A name in the table proves **reference, not use on a live path**. Do not upgrade existence to
   behaviour without a probe.
2. Dump the **whole** table and `sort -u` it. A `head`-ed window of the raw token stream produced a
   confidently wrong conclusion (that `/Script/Mover` was absent from the ABP's imports; it is present).
   The stream is not the name table.

**This method narrows lead-only work. It does not eliminate it.** See §6.

---

## §1 — The contract

`MECHANISM` — the state boundary is a **Blueprint Interface plus a GAS-authored struct**, not a
`UMoverComponent` query surface:

```
SandboxCharacter_Mover          S_CharacterPropertiesForAnimation      SandboxCharacter_Mover_ABP
(pawn BP, parent                          (20 fields)                  (Mover-agnostic for state)
 /Script/Engine.Pawn)     ──Get_PropertiesForAnimation──▶
   ▲ touches CharacterMoverComponent,        via
     GetVelocity, NavMoverComponent   BPI_SandboxCharacter_Pawn
```

`MECHANISM` — `SandboxCharacter_Mover`'s `ImplementedInterfaces` names
`/Script/Mover.MoverInputProducerInterface` (graph `ProduceInput`) **and**
`BPI_SandboxCharacter_Pawn_C`, with graphs `Get_PropertiesForCamera`, `Get_PropertiesForAnimation`,
`Get_PropertiesForTraversal`, `Get_MMIResult`, `Get_PropertiesForRagdoll`. The names
`CharacterMoverComponent`, `CharacterMover_GEN_VARIABLE`, `MoverComponent`, `NavMoverComponent` and
`CallFunc_GetVelocity_ReturnValue` appear in **the pawn BP**, which is where the Mover coupling lives.

`MECHANISM` — `SandboxCharacter_Mover_ABP`'s `ImplementedInterfaces` names `BPI_SandboxCharacter_ABP_C`
with graphs `Get_PoseHistory`, `Get_InteractionTransform`, `Set_InteractionTransform`,
`Set_NotifyTransition_ReTransition`, `Set_NotifyTransition_ToLoop`, `Get_Gait`, `Get_Trajectory`,
`Update_MMIConstraints`. The ABP also contains `CallFunc_TryGetPawnOwner_ReturnValue`,
`CallFunc_GetOwningActor_ReturnValue`, `CallFunc_GetOwningComponent_ReturnValue`, and the name
`BPI_SandboxCharacter_Pawn_C`.

### `BPI_SandboxCharacter_Pawn` — the interface Theatre must implement

| Direction | Members |
|---|---|
| Getters | `Get_PropertiesForAnimation` → `S_CharacterPropertiesForAnimation`; `Get_PropertiesForCamera` → `S_CharacterPropertiesForCamera`; `Get_PropertiesForTraversal` → `S_CharacterPropertiesForTraversal`; `Get_PropertiesForRagdoll` → `S_RagdollProperties`; `Get_MMIResult` → `PoseSearchBlueprintResult` |
| Setters | `Set_CharacterInputState` (`S_PlayerInputState`, "Desired Input State"); `Set_IsPlayingRootMotion` / `IsPlayingRootMotion`; `Set_PhysicsProfile` |
| Targeting | `AddTarget` / `RemoveTarget` (`TargetToAdd` / `TargetToRemove`, `Actor`) |

### `S_CharacterPropertiesForAnimation` — 20 fields. **This is AC 2's real contract.**

```
ActorTransform          Velocity                InputAcceleration
CurrentMaxAcceleration  CurrentMaxDeceleration  BasedMovementDelta
GroundLocation          GroundNormal            Gait
MovementMode            MovementDirection       OrientationIntent
RotationMode            Stance                  SteeringTime
AimingRotation          InputState              JustLanded
LandVelocity
```

`S_CharacterPropertiesForTraversal` = `Capsule`, `Mesh`, `MotionWarping`, `MovementMode`, `Gait`,
`Speed`. Supporting enums: `E_Gait` (3 values), `E_Stance` (2), `E_MovementState` (2),
`E_TraversalActionType` (4), plus `E_MovementMode`, `E_MovementDirection`, `E_RotationMode`.

**Consequence: Theatre replaces the PAWN BP, not the ABP.** Implement `BPI_SandboxCharacter_Pawn`, fill
the struct. `HYPOTHESIS` — that the ABP consumes all 20 fields; field presence is not consumption, and
some will be unread. The safe move is to publish all 20 rather than guess which.

---

## §2 — Plan item 0.2's checklist, answered

| Step | Question | Answer | Label |
|---|---|---|---|
| 0.1 | Locate the ABP | `Content/Blueprints/SandboxCharacter_Mover_ABP.uasset`. `EngineAssociation "5.8"`, **no `Source/` directory** — brief 37's zero-C++ premise for D4 confirmed. | `MECHANISM` |
| 1 | `TryGetPawnOwner()`? cast to a specific class? | **Called** (`CallFunc_TryGetPawnOwner_ReturnValue`). Routes to the pawn **through `BPI_SandboxCharacter_Pawn_C`** — no concrete-class cast found. | `MECHANISM` |
| 2/3 | Accessors or sync-state struct? | **Neither.** A GAS-authored struct via a BP interface. The Mover reads happen one level up, in the pawn BP. | `MECHANISM` |
| 6 | The literal gameplay-tag list | **There is none.** One `GameplayTag` name reference, **zero tag literals** in the ABP. | `MECHANISM` |
| 9 | **Predictor route or CMC route?** | **PREDICTOR.** `SandboxCharacter_Mover_ABP` contains `PoseSearchGenerateTransformTrajectoryWithPredictor` (+ `MoverTrajectoryPredictor`, `InitializeMoverPredictor`, `InMoverComponent`, `PoseSearchTrajectoryPredictorInterface`). `SandboxCharacter_CMC_ABP` contains plain `PoseSearchGenerateTransformTrajectory`. | `MECHANISM` |
| 9 | The four sampling numbers | **NOT RECOVERABLE.** The fields exist (`TrajectoryHistoryCount`, `TrajectoryPredictionCount`, `SamplingInterval`, `PredictionSamplingInterval`); the values are binary. **Still lead-only.** | — |
| 12 | Cached component variable: concrete or interface? | **Interface.** The only concrete-typed coupling anywhere in the ABP is `InitializeMoverPredictor`'s `InMoverComponent`. | `MECHANISM` |

**Step 9's answer removes a live hazard.** The post-38 source verification found
`FPoseSearchTrajectoryData::UpdateData` doing `Cast<ACharacter>` and returning false unless
`GetCharacterMovement()` **and** `GetMesh()` are non-null, with that `false` discarded unchecked →
zero-filled trajectory, silently. **That path is reached only by the CMC ABP, which Theatre does not
use.** No `ACharacter`, no `UCharacterMovementComponent`, and no ABP fork is required on this account.

---

## §3 — Amendments to doc 38

| Doc 38 | Amendment |
|---|---|
| **§3 / §10 A1** — "the real ABP surface is **gameplay tags**", and "step 6: *what is the literal gameplay-tag list?*" is the question that sizes the work | **WRONG.** `MECHANISM`: zero tag literals in the ABP. The question that sizes the work is *what fills `S_CharacterPropertiesForAnimation`* — 20 fields (§1). |
| **Plan item 3.1** — "Publish the tag container + `HasGameplayTag`… the cheap path that satisfies the whole `IsOnGround`/`IsFalling`/… block" | **DELETE.** It builds something nothing reads. Ground state is carried by `GroundLocation` / `GroundNormal` / `MovementMode` in the struct. |
| **§10 A3** — "Blueprint has no duck typing… **the ABP must be edited either way**… repeated on every GAS content update" | **WRONG for state reads.** The binding is a BP interface; implementing it needs no ABP edit and survives GAS content updates. A3's *general* point about Blueprint typing stands and still bites in exactly one place: `InitializeMoverPredictor(InMoverComponent)` is concrete-typed. **One bounded ABP edit, not a permanent fork.** The ABP carries a `Has Mover`/`HasMover` bool, so `HYPOTHESIS`: that node may already be branch-guarded — check when the ABP is open. |
| **§10 A3** — "impersonate rather than publish… should be explicitly ruled out rather than silently skipped" | **RULED OUT, on evidence.** There is nothing to impersonate: the coupling is an interface + a GAS struct, not a component type. This also retires the DR-6 raised in session against D1. |
| **§10 D1's conceded downside** — "under D2 the **content** stays coupled to Mover's shape… a Mover API change breaks the AnimBP silently" | **Materially weakened.** The content is coupled to a **GAS struct** shape, which Theatre is porting anyway, not to Mover's API. D1 (own the component) is now unambiguously the right call. |
| **Plan item 3.2** — "Publish velocity / transform / mode name + change delegate" | **RESCOPE**: implement `BPI_SandboxCharacter_Pawn` and fill all 20 struct fields, thread-safe. See §7. |
| **Plan item 3.5** — AC 2's evidence dump | **Cheaper now**: diff the published struct against `Get_PropertiesForAnimation`'s return, per tick. |
| **§12.1, §12.2, §12.13** (partly) | §12.1 **CLOSED**. §12.2 (fast-path property access) **CONFIRMED PRESENT** — see §4 DR-2. §12.13 remains open for montages and Chooser tables. |

---

## §4 — Decision requests: resolved, and one withdrawn

**DR-2 (publish-surface thread safety) — ANSWERED, and the recommended reading is now forced.**
`MECHANISM`: `BPI_SandboxCharacter_ABP` carries `BlueprintThreadSafe` / `bThreadSafe`; the ABP
references `EAnimPropertyAccessCallSite.WorkerThread_Unbatched` and
`DDCVar.ThreadSafeAnimationUpdate.Enable`, and **imports `/Script/PropertyAccessNode`**. So doc 38
§12.2's fast-path-binding risk is real, and off-game-thread access is designed into GAS's own interface,
not merely inferred from a `meta` tag. **Take reading (a): snapshot / double-buffer the published state.
No USD, no traces, no non-atomic writes on that surface.** Plan item 3.4 is unblocked.

**DR-4 (actor root vs primary visual component) — leans (a), the visual component.** `MECHANISM`:
`CallFunc_GetOwningComponent_ReturnValue` is present in the ABP, the reference impl reports the visual
component (`MoverPoseSearchTrajectoryPredictor.cpp:129,142`), and
`GVarPoseSearchTrajectoryFacingFromMesh` defaults **true**. With `MakeCharacter`'s −90° `SkelComp` yaw
(`TheatreActor.cpp:221`) this is the reading that does not yaw every `Facing` sample.

**D7 (proxy is an `APawn`) — CONFIRMED, on its real argument.** `TryGetPawnOwner()` is called, so a
non-Pawn nulls the ABP's owner reference and the graph falls through to idle. Doc 38 §7's code-side
objection stands unchanged (Theatre has no `Cast<APawn>`, no `AController`), but the content-side argument
is now evidenced rather than assumed. **`APawn` + implement the BPI is sufficient — no `ACharacter`.**
Still set `bUpdateNavAgentWithOwnersCollision = false` explicitly (`NavigationTypes.h:428`,
`Pawn.cpp:162,178`, `NavMoverComponent.cpp:207-215`).

**DR-6 (impersonate `UMoverComponent`) — WITHDRAWN.** Raised in session against D1 on the grounds that
D2 + A3 forced a permanent content fork. §1 shows they do not.

**DR-1, DR-3, DR-5 — untouched. Still open, still blocking plan item 2.5 and the mark-schema freeze.**

---

## §5 — New top hazard: `bGenerateTrajectory`

`MECHANISM` — `AnimNode_PoseSearchHistoryCollector_Base` exposes `bGenerateTrajectory`, `TrajectoryData`,
`TrajectoryHistoryCount`, `TrajectoryPredictionCount`, `TrajectorySpeedMultiplier`, and the asset's own
tooltip reads: *"if true Trajectory the pose history node will generate the trajectory using the
TrajectoryData parameters instead of relying on the input Trajectory."*

`HYPOTHESIS` — **if `bGenerateTrajectory` is true on this ABP's collector node, Theatre's predictor runs,
publishes, and is discarded**, while motion matching still produces plausible-looking locomotion from
self-generated data. Zero errors, zero warnings, output that looks like success. That is this project's
recurring failure class, and the value is a binary bool this method cannot read.

**Actions.** (1) Read it in the same editor session as the four sampling numbers. (2) Plan item 3.4's
probe must log not only that `Predict()` was entered, but that **its output reached the query** — assert
on a value only our predictor could have produced.

Also recorded from the asset, bearing on D6/v1.5: *"Known Issues: Montage root motion and warping will
not affect trajectory generation."*

---

## §6 — What remains lead-only

Unchanged and not negotiable: **every build and every visual check.** Plus:

- **The four sampling numbers** and **`bGenerateTrajectory`** (§5) — literal pin values.
- **Chooser table rows**, **montage `bEnableRootMotion`**, **`RootMotionMode`** — binary property data.
- **Plan item 0.3** (`Config/DefaultTheatre.ini` + stock mannequin in `Theatre.exe`, with the two-log
  probe) and **0.4** (payload audit via the reference viewer).
- **The one ABP edit**: replacing `InitializeMoverPredictor(InMoverComponent)` with Theatre's predictor.
- **How the ABP is wired** — which branches consume which struct fields. Only observable in the editor.

---

## §7 — Consequences for brief 37

**D2's estimate changes, and this is the largest single change in this document.** D2 names four values
to publish — "velocity / acceleration / ground state / trajectory". The contract wants **20 struct
fields**, and several are genuine design decisions rather than routing: `OrientationIntent`,
`MovementDirection`, `RotationMode`, `SteeringTime`, `BasedMovementDelta`, `AimingRotation`, `InputState`,
`JustLanded`, `LandVelocity`. Under A1.2 the speed profile supplies `Velocity` and the max
accel/decel pair; the rest must be derived or explicitly defaulted, and **a wrong default here is
silently-wrong output** (e.g. an `OrientationIntent` that disagrees with `Velocity` selects strafe or
turn-in-place poses for straight-line walking). Brief 37 should carry the field list, and each field
should carry its source: profile, nav path, ground query, or a stated constant.

**D6 gets a free precedent.** GAS already has a content-side transform hand-off contract:
`Set_IsPlayingRootMotion` / `IsPlayingRootMotion` on the pawn interface. Mirror it rather than inventing
a seam shape. `S_CharacterPropertiesForTraversal` (`Capsule`, `Mesh`, `MotionWarping`, `MovementMode`,
`Gait`, `Speed`) is the traversal trigger surface, and it names **`MotionWarping`** — relevant to D5, and
to DR-5's "measured off what": note that this struct does **not** carry obstacle dimensions, so D5's
measurement source remains genuinely undecided.

**D1, D8 unchanged and strengthened. D9 unchanged. D3, D5 untouched — DR-5 still open.**

---

## §8 — Stage 1 landed (agent-writable, no dedicated build)

All three of doc 38's Stage 1 items are implemented in this pass. **None has been compiled** — the lead
owns builds.

| # | Change | Verified against |
|---|---|---|
| 1.1 | `UTheatrePathFollowingComponent::UpdateMovementComponent` now returns `NavMovementInterface.IsValid()` instead of `true`. The actor-scoped (not Pawn-scoped) lookup is preserved deliberately and now documented as such. | `PathFollowingComponent.h:452` (`TWeakInterfacePtr`, `protected`); engine impl returns `(NavMovementInterface != nullptr)` |
| 1.2 | `SkelComp->SetUpdateAnimationInEditor(true)` moved into `MakeCharacter`, after `RegisterComponent()` and `SetAnimInstanceClass()`. `BeginPlay`'s copy retained and annotated as a no-op on the common path. | `SkeletalMeshComponent.cpp:5434-5442` — `if (IsRegistered())`, `#if WITH_EDITOR`, silent no-op, no return value |
| 1.3 | `Theatre.Blocking.NavLinks.NoCustomNavLinkId` — source-scanning automation test, `Source/Theatre/Private/Blocking/Tests/TheatreNavLinkGuardTest.cpp`. Fails on any non-comment reference to `CustomNavLinkId`; **also fails if it scans zero files**, so a broken path cannot masquerade as a pass. Same-line opt-out marker `THEATRE-ALLOW-NAVLINK-MENTION` for a deliberate mention. | `IFileManager::FindFilesRecursive` (`FileManager.h:146`, 6-arg form); `FString::ParseIntoArrayLines` (`UnrealString.h.inl:1770`); `IPlugin::GetBaseDir` (`IPluginManager.h:140`); `Projects` already a private dep (`Theatre.Build.cs:45`) |

The one existing mention of `CustomNavLinkId` in the tree (`TheatreNavDrive.cpp:543`) is a comment and is
exempt by design — the rule has to be nameable in the notes that explain it.

---

## §9 — Revised Stage 0/3 status

| Item | Was | Now |
|---|---|---|
| 0.1 locate ABP | lead-blocked | **CLOSED** |
| 0.2 13-step checklist | lead-blocked, gating all of Stage 3 | **mostly CLOSED** (§2) — remaining: 4 sampling numbers + `bGenerateTrajectory` + wiring |
| 0.3 ini + mannequin | lead | unchanged; **1.2 has now co-landed**, so it will not return a false negative |
| 0.5 ratify | blocked on 0.2 | **can proceed**: apply C1–C4 + this document, confirm D7 yes, DR-2 = (a), DR-4 = (a) |
| Stage 1 | agent | **DONE** (§8), uncompiled |
| 3.1 tags | build it | **deleted** |
| 3.2 publish | 4 values | **20 struct fields + implement the BPI** |
| 3.4 predictor | blocked on DR-2 | **unblocked** — DR-2 answered |
| DR-1, DR-3, DR-5 | open | **still open**; 2.5 and the mark-schema freeze still blocked |
