# 78: Production ragdoll design (trigger, fall, get-up)

Status: **DESIGN ONLY.** Written by unreal-engineer on 2026-10-11. No code, BP or build was touched. UE 5.8.

Inputs:
- `CHECKPOINT-2026-10-10-montage-production-ragdoll.md` §A;
- the `RUN-STATE-directed-blocking.md` entries from "SP2" onward;
- doc 71 S2 / R71-3b;
- doc 77a.

Lead ruling taken as given (ledger 2026-10-11): every USD stage asset uses complex-as-simple collision.

Evidence labels:
- **VERIFIED** means read in engine or Theatre source at the cited line, or a literal string present in an asset's name table.
- **INFERRED** means reasoned from names, comments or engine behaviour. A name table holds names, comment text and pin literals, not wires.

Scratch dumps of the name tables used here are in the session scratchpad (`r78/*.txt`). They are not part of the repo.

---

## 0. Three corrections to what we believed on 2026-10-10

1. **The pose snapshot and the pose-history override happen at EXIT, not at trigger.**
   - The checkpoint (§SP2 item 5) and the ledger ("GASP ragdoll setup read") list "pose snapshot + pose-history override" as Trigger Ragdoll's step 2. That is a misgrouping.
   - `SandboxCharacter_Mover_Ragdoll`'s comment boxes number two separate sequences.
     - The trigger event: stop montages -> injury state -> physics profile Ragdoll + SetSimulatePhysics -> queue mode Ragdoll -> freeze capsule rotation.
     - The exit event: reset capsule collision -> **SavePoseSnapshot + OverridePoseHistoryFromOwningMesh** -> evaluate CHT_GetUpMontages and play -> default physics profile.
   - The exit step's own text settles it: "cache the characters current *physical* pose ... so that motion matched Get-Ups can be performed", and "we are blending instantly to a pose snapshot in the animation graph".
   - Status: VERIFIED (comment strings, §1.3). The grouping into two events is INFERRED from the step numbers and their text.
2. **"The component moves during simulation" is UE's default, not an editor-world bug.**
   - `USkeletalMeshComponent::GetComponentTransformFromBodyInstance` returns `TransformToRoot * rootBody` under `PhysicsTransformUpdateMode == SimulationUpatesComponentTransform`, which is the engine default. Under `ComponentTransformIsKinematic` it returns the current component transform. VERIFIED: `SkeletalMeshComponentPhysics.cpp:4024-4036` and the default at `SkeletalMeshComponent.cpp:448`.
   - **GASP sets `ComponentTransformIsKinematic`**. VERIFIED: the `SandboxCharacter_Mover` name table has `PhysicsTransformUpdateMode` and `EPhysicsTransformUpdateMode::ComponentTransformIsKinematic`.
   - This is why GASP moves the capsule every tick. The component stays upright and yaw-aligned, so the component-space pose is the true lying pose.
   - Theatre runs the default. Our component rolled -102 deg and pitched 35 deg, and the CS pelvis stayed constant at 92 cm. A snapshot or pose search taken in that frame shows a standing pelvis on a component lying on its side. **Without this setting the get-up cannot work.** It is the kill shot that 2026-10-10 did not see, because the flip bug masked it.
3. **R71-3b, as worded, is tautological once Theatre evaluates GASP's own chooser.** Same table, same input, same output. What can differ is the input: the pose history and the component frame. §6 rewrites S2-P5 to test that.

---

## 1. Findings

### 1.1 Trigger

| # | Finding | Evidence | Label |
|---|---|---|---|
| T1 | **32 montages** carry `BP_AnimNotify_TriggerRagdoll` (see the list below this table). No `M_` sequence carries it. | Byte grep `TriggerRagdoll` over `TheatreLocomotion/Content/**/*.uasset` (the other hits are the notify BP, `SandboxCharacter_Mover(_Ragdoll)`, `IA_TriggerRagdoll` and `IMC_Sandbox`). The shove / tackle name tables show the import `BP_AnimNotify_TriggerRagdoll_C` with instance `BP_TriggerRagdoll_C`. | VERIFIED |
| T2 | **The tackle ATTACKER montages ragdoll too.** The `_A` tackles also carry `BP_NotifyState_OverrideCapsuleCollision` and `BP_NotifyState_OverrideMovementMode`. | `AM_M_relaxed_ragdoll_tackle_run_F_Lfoot_A` name table | VERIFIED |
| T3 | The notify's instance variables are `Stop Active Montages` (bool), `Montage Blend Out` (`MontageBlendSettings`: `EMontageBlendMode::Inertialization`, `EAlphaBlendOption::HermiteCubic`) and `Ragdoll Injury State` (`E_RagdollInjuryState`, default `NewEnumerator0`). | `BP_AnimNotify_TriggerRagdoll` name table | VERIFIED |
| T4 | In the montages, every instance keeps those defaults (stop = false, injury = NewEnumerator0). A non-default tagged property would put its name in the montage's name map, and `StopActiveMontages` / `Ragdoll_InjuryState` are absent from the shove and tackle tables. | Name tables | INFERRED (strong) |
| T5 | `Received_Notify` does: `GetOwner` -> **cast to `SandboxCharacter_Mover_Ragdoll`** -> `TriggerRagdoll(StopActiveMontages, MontageBlendOut, InjuryState)`. On `ATheatreCharacterProxy` the cast fails and nothing happens. | Name table: `K2Node_DynamicCast_AsSandbox_Character_Mover_Ragdoll`, `CastFailed`, `TriggerRagdoll`. Doc 71 S2 says the same. | VERIFIED (nodes) / INFERRED (wiring) |
| T6 | GASP's trigger sequence, from its comment boxes:<br>1. stop any active montage if the input says so;<br>2. set the injury state (drives anim-graph poses);<br>3. set the physics profile to **Ragdoll** AND `SetSimulatePhysics(true)` immediately ("the PCC ... sets simulate ... when the PCC ticks ... impulses ... would get lost");<br>4. `QueueNextMode` Ragdoll, plus a next-frame safety check (`DelayUntilNextFrame`) that reverts the profile if the mode didn't change;<br>5. `Ragdoll_FreezeCapsuleRotation` for a short delay. | Comment strings in the `SandboxCharacter_Mover_Ragdoll` table (lines ~1891-1906 of the dump) | VERIFIED (text) |
| T7 | **SetPhysicsProfile(Ragdoll):**<br>- `InvokeControlProfile` on the PCC;<br>- **enable** collision between the two legs (`EnableCollisionBetweenBodyArrays`);<br>- **reset** the constraint profile to default (`SetConstraintProfileForAll`).<br>The PhysicalAnimation profile does the opposite: legs don't collide, constraint profile "free". | Comment strings + function names | VERIFIED (text) |
| T8 | **Mesh collision profile:** "Ragdoll" all the time. **Capsule:** its collision changes during ragdoll and is reset at exit (exit step 1). The exact responses are not readable. | Ledger 2026-10-10 + exit step 1 comment | INFERRED |
| T9 | **Movement mode:** `QueueNextMode` with the mode name `Ragdoll`. In E_MovementMode, Ragdoll = `NewEnumerator9` (value 4). | Name table + doc 77a enum map | VERIFIED |
| T10 | In the ragdoll, GASP caps the fall speed by zeroing gravity through PCC body modifiers (`Ragdoll_UpdateGravity`, `SetBodyModifierGravityMultiplier`), against tunnelling on long falls. | Comment + function names | VERIFIED (text) |

The 32 montages in T1:

| Group | Count | Montages |
|---|---|---|
| Shove (victim) | 4 | `AM_M_relaxed_ragdoll_shove_stand_{F,B,L,R}_V` |
| Tackle (attacker and victim) | 16 | `AM_M_relaxed_ragdoll_tackle_run_{F,B,L,R}_{Lfoot,Rfoot}_{A,V}` |
| Takedown (victim) | 12 | `AM_M_relaxed_takedown_{run,stand,walk}_{F,B,L,R}_V` |

### 1.2 Get-up

| # | Finding | Evidence | Label |
|---|---|---|---|
| G1 | **`S_CHT_GetUpMontages_IN`** has three fields:<br>- `MovementMode` (`E_MovementMode`, default `NewEnumerator4` = **OnGround**);<br>- `RollingGetup` (bool, default False);<br>- `PoseHistory` (`PoseHistoryReference`).<br>The C++ property names are mangled: `MovementMode_10_B279...`, `RollingGetup_12_AFC5...`, `PoseHistory_2_D90C...`. | `S_CHT_GetUpMontages_IN` table | VERIFIED |
| G2 | **`S_CHT_GetUpMontages_OUT`** has one field, `MontageStartTime` (float, `MontageStartTime_8_4010...`), written through `EContextObjectDirection::Write`. | `CHT_GetUpMontages` table (`OutputStartTime`, `FloatContextProperty`, `...::Write`) | VERIFIED |
| G3 | **CHT_GetUpMontages columns:**<br>- `EnumColumn` on MovementMode, with row value **`E_MovementMode::NewEnumerator4` (OnGround)**, the only enum literal in the table;<br>- `BoolColumn` on RollingGetup (`MatchTrue` / `MatchFalse`);<br>- `PoseSearchColumn` on PoseHistory (database `PSD_GetUp`, schema `PSS_Ragdoll`, `BruteForce`, `UnmirroredOnly`), which writes the start time.<br>Rows: `AM_M_ragdoll_getup_{roll_L, roll_R, stand_F, stand_B}`. The output type is `AnimMontage`. | `CHT_GetUpMontages` table | VERIFIED (columns / rows) / INFERRED (which rows are roll=true) |
| G4 | **The chooser expects MovementMode = OnGround.** GASP evaluates it on exit, after the mode has left Ragdoll. **The pawn seam is NOT the chooser's input:** the caller fills `IN.MovementMode` itself. Theatre's C++ writes OnGround by enum NAME (`NewEnumerator4` via `UEnum::GetValueByName`), never by number. | G1 + G3 + exit sequence G6 | VERIFIED (literal) / INFERRED (sequencing) |
| G5 | **How GASP evaluates it** (name table: `MakeChooserEvaluationContext`, `AddChooserObjectInput`, `AddChooserStructInput`, `AddChooserStructInputOutput`, `MakeEvaluateChooser`, `EvaluateObjectChooserBase`, `GetChooserStructOutput`, `K2Node_MakeStruct_S_CHT_GetUpMontages_IN/OUT`, `Get_PoseHistory`):<br>- the context holds 3 parameters: an object (the table names `AnimInstance` as context class), IN, and OUT (in/out);<br>- the result is a montage plus OUT.MontageStartTime;<br>- it is played with `PlayMontageOnMoverActor` at that start time. | Names VERIFIED. Exact context order: read it from `UChooserTable::GetContextData()` at runtime, never hard-code it. |  |
| G6 | **GASP's exit sequence, `On_RagdollMode_Exit`**, runs from `On_MovementModeChanged_PostFinalize` when the previous mode was Ragdoll:<br>1. reset the capsule collision profile;<br>2. `SavePoseSnapshot` + `OverridePoseHistoryFromOwningMesh`;<br>3. evaluate CHT_GetUpMontages and play the result;<br>4. switch back to the default physics profile. GASP does this a frame later only because of PCC velocity multipliers: "This delay is NOT necessary if the default profile is fully kinematic". | Comment strings | VERIFIED (text) |
| G7 | **`ExitRagdoll` only queues a mode change.** The target is most likely `Walking` (the string `Walking` sits next to `NewEnumerator4` in the pin-literal area). Physics changes happen in the PostFinalize handler. | Comment + literals | INFERRED (target name) |
| G8 | **Rest detection:** `Ragdoll_UpdateBehaviors` calls `NPC_GetupCheck` "whenever the ragdoll velocity is under a threshold". After a delay it checks again; if the velocity is still under the threshold it calls ExitRagdoll, otherwise the gate resets. **The threshold and delay values cannot be attributed** from the name table (numeric literals exist, wires don't). | Comment + `RetriggerableDelay` / `Delay` / `VSize` / `Less_DoubleDouble` | VERIFIED (mechanism) / UNKNOWN (numbers) |
| G9 | **`Ragdoll_PlayRollingGetups`** is a function returning a bool that feeds `IN.RollingGetup`. Its body is unreadable. The likely input is the roll behaviour (`Ragdoll_RollAmount` / `Ragdoll_AutoRollForce`, slope-driven auto-roll). | `CallFunc_Ragdoll_PlayRollingGetups_ReturnValue`; roll names | INFERRED |
| G10 | **`OverridePoseHistoryFromOwningMesh`**:<br>- finds the history node by name (`FindPoseHistoryNode`);<br>- writes the latest entry from `FSKMCComponentSpacePoseProvider`, i.e. **`GetComponentSpaceTransforms()` of the anim instance's own (SIM) mesh**;<br>- logs an error and returns if the name is wrong (not silent). | `PoseSearchLibrary.cpp:1023-1069`, `PoseSearchHistory.cpp:377-393` | VERIFIED |
| G11 | **`SavePoseSnapshot` -> `SnapshotPose`** reads `GetComponentSpaceTransforms()` (the read buffer) and stores it relative to the parent bone. It is **pure component space**: the frame is whatever the component is at that instant. | `SkeletalMeshComponent.cpp:5386-5432`, `AnimInstance.cpp:271` | VERIFIED |
| G12 | **PSS_Ragdoll** is on `SK_UEFN_Mannequin`. Its Pose channel covers **pelvis, foot_l, foot_r, hand_l, hand_r**, and it has a **Trajectory channel** (sample offsets and weights unreadable). The query is therefore sensitive to the component frame (yaw) AND the history's trajectory. | `PSS_Ragdoll` table | VERIFIED (bones, channels) |
| G13 | **The get-up montages** carry `BP_NotifyState_MontageBlendOut` (condition `E_TraversalBlendOutCondition::NewEnumerator1`, `QuadraticInOut`) and `AnimNotifyState_PoseSearchSamplingRange`. MontageBlendOut calls `Get_PropertiesForAnimation` (doc 77a §3), so **what the seam reports during the get-up decides when the get-up blends out**. | `AM_M_ragdoll_getup_stand_F` table | VERIFIED |
| G14 | **The C++ surface is reachable:**<br>- `UChooserTable::EvaluateChooser(FChooserEvaluationContext&, ...)` (`Chooser.h:214`);<br>- `FChooserEvaluationContext::AddObjectParam` / `AddStructViewParam` (`IObjectChooser.h:77,97`);<br>- `UPoseSearchLibrary::FindPoseHistoryNode` (`PoseSearchLibrary.h:282`);<br>- `FAnimNode_PoseSearchHistoryCollector_Base::GetPoseHistoryReference()` (`AnimNode_PoseSearchHistoryCollector.h:127`);<br>- `UAnimInstance::SavePoseSnapshot(FName)` (`AnimInstance.h:473`);<br>- `USkeletalMeshComponent::GetSkeletalCenterOfMass()` (`SkeletalMeshComponent.h:2128`). | Source | VERIFIED |

### 1.3 ABP and seam

| # | Finding | Evidence | Label |
|---|---|---|---|
| A1 | `SandboxCharacter_Mover_ABP` has a top-level **`Ragdoll` state machine** with these states:<br>- `NoRagdoll`;<br>- `PreRagdoll`;<br>- `In Ragdoll` (sub-machine "Full Body Animations");<br>- `Ragdoll Fall` (sub-machine "Ragdoll Fall States": `Ragdoll In Air` / `Ragdoll On Ground`);<br>- **"Ragdoll Poses + Blend Out State"**, holding an **`AnimNode_PoseSnapshot`, `ESnapshotSourceMode::NamedSnapshot`, SnapshotName = `Ragdoll`**. | ABP table (state paths; the literal `Ragdoll` directly after the SnapshotName pin block, line ~8350) | VERIFIED (nodes, name literal) |
| A2 | **The ABP reads `E_MovementMode::NewEnumerator9` (Ragdoll)** in its graph. Entering and leaving the Ragdoll machine follows MovementMode == Ragdoll. | ABP table (NewEnumerator9 appears 6 times) | VERIFIED (literal) / INFERRED (exact transition rules) |
| A3 | **The ABP calls the BPI function `Get_PropertiesForRagdoll`**, which returns `S_RagdollProperties {Ragdoll_Speed, Ragdoll_TimeToImpact, Ragdoll_RollAmount, Ragdoll_ImpactDirection (Vector2D), Ragdoll_InjuryState}`. **BP_TheatreCharacter already implements it** (the function graph is in its table), presumably returning defaults: zeros and NewEnumerator0. These drive only the flail / on-ground poses. With every body at blend weight 1, those poses reach only bones that have no body (root, ik_*, twist/corrective bones, fingers). | BPI, BP_TheatreCharacter, ABP and S_RagdollProperties tables | VERIFIED (presence) / INFERRED (stub behaviour) |
| A4 | **What the seam must report:**<br>- **Ragdoll** for the whole time the bodies simulate;<br>- **OnGround** from the exit step onward. That leave-Ragdoll edge is what moves the ABP into the snapshot Blend Out state; the get-up montage plays in DefaultSlot.<br>Today's seam can say only None / Traversing (`TheatreCharacterProxy.h:57-62`). | A1, A2, G4, G6 | INFERRED (mirrors GASP) |
| A5 | The PCC strength curves `Ragdoll_Strength_{Head,Torso,Arms,Legs}` exist in the ABP. Without a PCC, nothing reads them. | ABP table | VERIFIED |

### 1.4 Actor follow (BP_MovementMode_Ragdoll + the character's `Get_RagdollTransform`)

| # | Finding | Evidence | Label |
|---|---|---|---|
| F1 | **The character builds a "Ragdoll Transform" every tick:**<br>- `Get_RagdollTransform` reads the **pelvis** (`GetSocketTransform` / `GetBoneTransform`, literal `pelvis`) and `LineTraceSingleForObjects` (ground);<br>- the orientation comes from `Get_RagdollTargetOrientation`, which uses `MakeRotFromZX` (Z = up), `GetRightVector`, `GetSkeletalCenterOfMass` -> `Ragdoll_COM_Velocity`, `VSizeXY`, `Conv_VectorToRotator`, and is frozen for the first frames (`Ragdoll_FreezeCapsuleRotation`);<br>- the result is passed to Mover as custom input `S_MoverCustomInputs_Ragdoll {RagdollTransform, RollAmount}`. | Character table + comment "COM velocity ... used for determining capsule rotation when the ragdoll is rolling on the ground, since a single bone (such as the pelvis) can often be almost stationary" | VERIFIED (names, text) / **UNKNOWN (the exact yaw formula)** |
| F2 | **BP_MovementMode_Ragdoll.SimulationTick:**<br>- reads the custom input;<br>- `SphereTraceSingle` (the literal `30.000000` sits next to `TraceTypeQuery1`, so radius 30 is likely);<br>- builds `TargetCapsuleTransform` (literals `88.0` / `86.0` / `1.9`, which look like capsule half-height offsets);<br>- `TrySafeMoveAndSlideUpdatedComponentNoMovementRecord` with **Teleport**;<br>- velocity = MoveDelta / dt; angular velocity via `ComputeAngularVelocityDegrees`. | Mode table | VERIFIED (nodes) / INFERRED (literal attribution) |
| F3 | Rule as far as it can be derived: **location = the pelvis projected to the ground; yaw = the COM planar velocity direction while rolling, otherwise a pelvis-derived facing; rotation frozen for the first frames; Z-up only (no roll or pitch).** **The non-rolling yaw formula is not derivable from a name table.** | F1-F2 | INFERRED / UNKNOWN |

### 1.5 Stage collision

| # | Finding | Evidence | Label |
|---|---|---|---|
| C1 | Per prim, **UsdPhysics is translated**:<br>- `UsdPhysicsCollisionAPI(collisionEnabled=true)` + `UsdPhysicsMeshCollisionAPI(approximation="none")` (or no MeshCollisionAPI) -> `Approximation=None` -> **`CTF_UseComplexAsSimple`**, unless custom collider shapes exist;<br>- other approximations map to hull, decomposition, sphere, box or capsule. | `USDGeomMeshTranslator.cpp:548-577` (GetCollisionSettings), `:1431-1447`; `USDGeomMeshConversion.cpp:6237-6275` | VERIFIED |
| C2 | **The stage option is `AUsdStageActor::FallbackCollisionType`**, which applies to prims WITHOUT the physics schema. Its default is **ConvexHull**. That is the UE-generated hull on the cor floor today, built by `GenerateKDopAsSimpleCollision`. | `USDStageActor.cpp:952`, `USDStageActor.h:161-163`, `USDGeomMeshTranslator.cpp:1480-1483` | VERIFIED |
| C3 | **TRAP: setting `FallbackCollisionType = None` does NOT give complex-as-simple, even though the enum comment says "No approximation so equivalent to CTF_UseComplexAsSimple"** (`UnrealUSDWrapper.h:153`).<br>- For a prim without CollisionAPI, `OutEnableCollision = cvar && (primEnables \|\| Fallback != None)` evaluates to false.<br>- `SetupSimpleCollision` then removes the simple collision, sets `bNeverNeedsCookedCollisionData = true` (no trimesh is cooked) and sets NoCollision.<br>- Result: **zero collision, silently**. | `USDGeomMeshTranslator.cpp:568, 1412-1421` | VERIFIED |
| C4 | Theatre's translator memo key already hashes `FallbackCollisionType`, prim collisionEnabled and the approximation. A collision-policy change therefore invalidates the memo correctly. | `TheatreGeomMeshTranslator.cpp:205-236` | VERIFIED |
| C5 | **The nav driver's ground probe traces COMPLEX** (`bTraceComplex = true`), so it already hits the trimesh: the policy change should not move the driver. The baker's trace also traces complex. | `TheatreNavDriverComponent.cpp:668`, `TheatreGenAnimBaker.cpp:1759` | VERIFIED |
| C6 | **Chaos supports a dynamic sphere, box, capsule or convex against a static triangle mesh, including swept (CCD) variants.** | `ContactPointsMiscShapes.cpp:373-460` (`Sphere/Box/Capsule/ConvexTriangleMeshContactPoint`, `...SweptContactPoint`) | VERIFIED |
| C7 | Robustness at 72 Hz: a 2 m fall reaches about 630 cm/s, about 8.7 cm per step. That is below typical PA_UEFN capsule radii plus margin, so tunnelling is not expected for blocking-scale falls. **Unmeasured:** whether triangle contact is one-sided, and behaviour on thin concave pieces (the canal edge). | Arithmetic; S2-P7 gate | INFERRED |
| C8 | **Nanite:** complex collision for a Nanite static mesh comes from its fallback mesh, not the full-resolution render geometry. The contact surface can sit off the render surface by up to the fallback error. | Engine behaviour (not re-read here) | INFERRED, probe it |

---

## 2. Production architecture

### 2.1 Components and ownership

```
UTheatreGenAnimBaker run (fixed 72 Hz clock, existing)
 └─ UTheatreEditorPhysicsStepper   (world-scoped, run-scoped, REF-COUNTED)       NEW
 └─ ATheatreCharacterProxy
     ├─ Collider (root, UBoxComponent)  <- moved by RagdollFollow while ragdolling
     │   └─ SkelComp (SIM, UEFN)        PhysicsTransformUpdateMode = ComponentTransformIsKinematic   (C++ enforces, always)
     │       └─ VisibleManny (ABP_GenericRetarget)   prerequisites: SkelComp, RagdollPoseTick        NEW prerequisite
     ├─ NavDriver                        tick DISABLED while ragdolling / getting up
     └─ FTheatreRagdollPoseTickFunction  TG_PostPhysics, prerequisite: SkelComp.PrimaryComponentTick  NEW
     └─ FTheatreRagdollState (plain C++ run state, not a UPROPERTY, not fingerprinted)              NEW
```

### 2.2 Proxy ragdoll API (C++, game thread only, like the P1 seam)

```cpp
enum class ETheatrePawnModeOverride : uint8 { None, Traversing, Ragdoll, GetUp };   // +Ragdoll, +GetUp

UFUNCTION(BlueprintPure, Category="Theatre|Animation") bool IsRagdoll() const;      // Mode == Ragdoll
// IsTraversing() unchanged (Mode == Traversing). GetUp -> both false -> the BP selects OnGround,
// but HasAnimStateOverride() stays true, so Velocity / GroundLocation come from the consumer (P1 rule).

struct FTheatreRagdollTrigger { FName SourceNotifyClass; float NotifyTimeSec; bool bStopActiveMontages;
                                FMontageBlendSettings MontageBlendOut; };          // read off the notify instance
bool StartRagdoll(const FTheatreRagdollTrigger&, UTheatreEditorPhysicsStepper&);  // refuses (logs why) if not ready
void TickRagdoll(float Dt);            // called ONLY from the pose tick function
bool IsRagdollActive() const;
void AbortRagdoll(const TCHAR* Why);   // every exit path; idempotent; S2-P6
DECLARE_EVENT_ThreeParams(.., FOnRagdollGetUpChosen, UAnimMontage*, float /*StartTime*/, const FTransform& /*Seat*/);
```

`StartRagdoll` (mirrors GASP T6, without a PCC):
1. **Root ownership.** The montage consumer stops consuming root motion; the ragdoll owns the root. If `bStopActiveMontages`, call `Montage_StopWithBlendSettings(MontageBlendOut)`. Otherwise the montage keeps playing; it reaches only bones that have no body.
2. **Freeze the driver:** `NavDriver->StopMovementImmediately(); SetComponentTickEnabled(false)`. This is the existing RECLAIM pattern in reverse (`TheatreMontageSpike.cpp:3834-3837`).
3. **Collision.**
   - Collider -> `NoCollision`. Save the previous value; restore it at exit.
   - SIM mesh -> profile `Ragdoll`. If that disables collision, force `QueryAndPhysics`.
   - `RecreatePhysicsState()` if no bodies exist.
   - Constraint profile: default. Leg-leg collision: on (GASP's Ragdoll profile, T7). With no PCC, both are the physics asset's own defaults, so do nothing; log them.
4. **Simulate.** `SetSimulatePhysics(true)` + `SetAllBodiesPhysicsBlendWeight(1)` on the SIM mesh (component level, as GASP does).
5. **Seam** -> `Mode = Ragdoll`.
6. **Stepper** -> `Acquire(this)`.
7. **CVar** -> own `a.ParallelBlendPhysics = 0` while any ragdoll is armed (§2.4). Restore on release.
8. Freeze the follow yaw for N steps (GASP step 5; N is open, Q1).

### 2.3 Run-scoped editor-world physics stepper

- **Why:** `FPhysScene_Chaos::OnStartFrame` hands the solver dt 0 in an Editor world (`PhysScene_Chaos.cpp:2279-2290`, VERIFIED, measured).
- **Mechanism.** Ship as **(a)**: Theatre's manual `AdvanceAndDispatch_External(1/72)` inside `OnPhysSceneStep`, then wait. It is measured, deterministic within a process, and carries the flip fix. **(b)**, the THEATRE engine edit gated by a cvar, is a drop-in behind the same class. Checkpoint A.2 remains the lead's choice; nothing below depends on it.
- **Kill shot this design guards against:**
  - The stepper must be **one per world, ref-counted**. Two ragdolling proxies that each advance the solver give **two 1/72 steps per frame**. That is the wrong dt for every body in the world, and nothing errors.
  - S2-P3 counts manual advances per world tick: it must be exactly 1.
- **Scope.**
  - Only while (i) a baker run owns the fixed clock, AND (ii) refcount > 0.
  - Interactive viewport ragdoll is out of scope: the world tick is not fixed there.
  - It steps every dynamic body in the editor world (stated, accepted in A.2).
- **Release.** Refcount reaches 0 at the end of the run, or any exit path: finish / cancel / abort / world cleanup / editor exit. The scene delegate is removed and the cvar restored. This is the spike's `Finish` discipline, lifted.

### 2.4 Pose-path tick (blend + flip, placed before VisibleManny)

`FTheatreRagdollPoseTickFunction`:
- **Registration.** Registered once in `SetupDualRig`. It is always registered, and a no-op unless the ragdoll is active, so the tick graph is static. That keeps the non-ragdoll bake byte-identical (S2-P9).
- **Tick group:** **`TG_PostPhysics`**. Tick groups run in order, so TG_EndPhysics (scene `EndFrame` -> sync/fetch) has completed. **INFERRED:** the editor world registers the end-physics tick. Evidence: the manual trial's results did reach the components.
- **Prerequisites:**
  - **`SkelComp->PrimaryComponentTick`**: anim evaluation, plus the editor-branch finalize (`SkeletalMeshComponent.cpp:3349-3355`), plus any parallel-eval completion.
  - **`VisibleManny->PrimaryComponentTick.AddPrerequisite(Proxy, PoseTick)`**: Manny's retarget reads the SIM read buffer **after** the flip, in the same frame. This removes the spike's one-frame lag; the bake captures Manny.
  - Manny's existing prerequisite on SkelComp (`TheatreCharacterProxy.cpp:426`) and its PostPhysics group (doc 77c) stay.

Order inside the tick when active. **The order is load-bearing.**
1. **Read the bodies** (post-sync): the pelvis body transform, `GetSkeletalCenterOfMass()`, and the COM planar velocity by finite difference over 1/72.
2. **Follow (§2.6): move the Collider first.**
   - `SetWorldLocationAndRotation(..., bSweep=false, ETeleportType::None)`. Collider is NoCollision. `None` avoids `ResetAnimInstanceDynamics`.
   - With `ComponentTransformIsKinematic`, the child SkelComp moves with it. Simulated bodies are not moved: `UpdateKinematicBonesToAnim` touches kinematic bodies only. INFERRED; gate S2-P10.
   - **Why before the blend:** the blend expresses the bodies relative to `GetComponentTransform()` (`PhysAnim.cpp:182`). Moving after the blend leaves a one-step gap equal to the follow delta.
3. `BlendInPhysics(*this)` (serial; `a.ParallelBlendPhysics` is 0, see the next paragraph), then **`ApplyEditedComponentSpaceTransforms()`**. This is the proven flip (`SkeletalMeshComponent.cpp:1239-1259`).
4. **Rest detector (§2.7).** At the exit step, run the exit sequence (§2.8) here, **after** the flip, so the snapshot and the history read this step's physics pose.

**Serial vs parallel blend.**
- Here we hold a real `FTickFunction`, so the parallel path's `GetCompletionHandle()->DontCompleteUntil` would be legal. That was the spike's crash cause; it is not a problem here.
- But the flip must run after the completion task, which needs a second tick function.
- **Default: serial, with the cvar owned run-scoped** (the spike's guard). It is a two-way door.
- Note: `BlendInPhysics(FTickFunction&)` is **deprecated** public API. A 5.9 upgrade may remove it; the replacement would be a THEATRE engine export or the two-tick parallel path.

### 2.5 Trigger at notify time

- The montage consumer already plays the victim montage on the SIM `DefaultSlot`.
- At `PlayMontage`, scan `UAnimMontage::Notifies` for a notify whose class is `BP_AnimNotify_TriggerRagdoll_C`. Match by class NAME, because the class is BP-only: no C++ type to cast to.
- Read its trigger time and its three instance properties by reflection (`StopActiveMontages`, `MontageBlendOut`, `Ragdoll_InjuryState`). Log them.
- At the first fixed step whose montage position is >= the trigger time, call `StartRagdoll`. That is ±1 step, the existing S3-P7 tolerance.
- **Never rely on the notify firing.** It does fire, but its cast fails on our pawn (T5).
- More than one TriggerRagdoll notify in one montage: refuse loudly (none seen; unverified for all 32).

### 2.6 Actor follow rule

| Quantity | Theatre rule | Status |
|---|---|---|
| Location XY | pelvis BODY XY (GASP: "pelvis" socket) | Proposed, matches F1 |
| Location Z | collider base = the COMPLEX trace hit straight down from pelvis Z + 50 cm to −300 cm, **stage ground only** (`TheatreGround::IsStageGround`; ignore proxies and handles) | Proposed (GASP uses a 30 cm sphere; a line suffices because the collider is NoCollision) |
| Yaw | **BLOCKED: Q1.** It must equal GASP's `Get_RagdollTargetOrientation`, because PSS_Ragdoll's pose and trajectory channels are component-relative (G12). A self-invented yaw silently rotates every pose query and degrades or flips the get-up choice. **I am not inventing it.** | HALT (over-engineering guard) |
| Roll / pitch | always 0 (MakeRotFromZX, Z-up) | Matches F1 |
| First N steps after trigger | yaw frozen at the trigger yaw | GASP T6.5; N is open (Q1) |

`GetAnimVelocity` = the collider follow delta / dt. `GetAnimGroundLocation` = the trace hit. This mirrors GASP's mode velocity (F2).

### 2.7 Rest detection

- **Proposed, carried from doc 71 S2 step 2 (Architect proposal, not ruled):** pelvis body speed < 2 cm/s AND max body speed < 10 cm/s, held for 36 consecutive steps (0.5 s).
- Hard cap: 6 s after the trigger. Exit anyway with a Warning on the card ("ragdoll did not settle").
- **GASP's own numbers are unknown (G8): Q2.** Step-counted, never wall-clock.

### 2.8 Exit and get-up (mirrors GASP G6, inside the pose tick at the exit step)

1. Final follow + blend + flip have run this step (§2.4 steps 1-3). The component frame is now the get-up seat.
2. `AnimInstance->SavePoseSnapshot("Ragdoll")`, the ABP's literal (A1).
3. `UPoseSearchLibrary::OverridePoseHistoryFromOwningMesh(AnimInstance, HistoryName)`. `HistoryName` is the ABP history node's tag. It is **UNVERIFIED** (likely `PoseHistory`), so resolve it with `FindPoseHistoryNode` and **refuse** if null.
4. Build IN / OUT from the user-defined structs, by authored field name:
   - `MovementMode` = OnGround, by enum name;
   - `RollingGetup` = Q3 (default false);
   - `PoseHistory` = `Node->GetPoseHistoryReference()`.
   - Build the context from `GetContextData()` (object = the SIM anim instance), call `EvaluateChooser`, and read the montage + `MontageStartTime`.
   - Null result: refuse loudly, then use the placeholder from doc 71 S2: hold the pose, labelled.
5. **Physics off, immediately.** Theatre's non-ragdoll state is fully kinematic, so GASP's one-frame delay is not needed (G6, step 4). Then:
   - `SetSimulatePhysics(false)`, blend weight 0;
   - restore the SIM profile / collision and the Collider collision;
   - `Stepper.Release(this)`.
6. **Seam** -> `Mode = GetUp` (reports **OnGround**, Q5). The ABP leaves Ragdoll at its next update: Blend Out state, snapshot, then the slot.
7. Hand the montage + start time to the montage consumer: root motion on, the consumer owns the root, live ground trace.
8. **Hand-back (RECLAIM at the get-up's blend-out or end)**, the existing pattern:
   - `ClearAnimStateOverride`;
   - `NavDriver->StopMovementImmediately(); SetComponentTickEnabled(true)`;
   - the next leg re-paths from `GetFeetLocation()`.
   - Which leg comes next is a Route-take question: Q6.

**No re-seat pop by construction.** The component never left the collider and was kept yaw-aligned under the body. The snapshot, the history and the montage root all share one frame.

---

## 3. Stage collision: recommendation

| Option | Mechanism | Pros | Cons |
|---|---|---|---|
| **A. Author UsdPhysics** | `PhysicsCollisionAPI(collisionEnabled=true)` + `PhysicsMeshCollisionAPI(approximation=none)`, as `over`s in the master layer or at publish | Native UE path (C1); portable to DCCs | Touches the USD data model: a pipeline commitment (one-way-ish). `over`s on every mesh prim of every asset. |
| **B. Theatre fix-up (recommended now)** | In `FTheatreGeomMeshTranslator`, at the point the static-mesh component receives its mesh (memo path and fresh path alike): `BodySetup->CollisionTraceFlag = CTF_UseComplexAsSimple`, then `RecreatePhysicsState()` on that component. Keep `FallbackCollisionType` at **ConvexHull** (or anything that enables collision) so the trimesh is cooked (C3). | No engine edit, no USD change, covers memo + cache + resync, idempotent. A two-way door. | Hidden runtime policy. The exact hook (UpdateComponents vs a stage-loaded pass) is to be confirmed in code. |
| C. THEATRE engine edit | Make the Fallback `None` path mean complex-as-simple | One line | Changes engine semantics globally; one more THEATRE patch. |

**Never set `FallbackCollisionType = None` expecting complex-as-simple (C3).** The spike's `LogGroundProbeAt` already logs both the authored and effective trace flag plus the cooked-trimesh count, so it is the verifier.

---

## 4. Lead BP steps (doc 77c style)

Asset: `/TheatreLocomotion/Blueprints/BP_TheatreCharacter`.

**C++ already does these. Don't add them in the BP:**
- `PhysicsTransformUpdateMode` on SkelComp (it logs `RIG ... physics transform mode` and corrects the value if needed);
- the pose tick and its prerequisites;
- the snapshot name;
- all ragdoll state.

### 4.1 `Get_PropertiesForAnimation`: Movement Mode (2 nodes; the other 18 pins stay untouched)

Today, after 77a: `Is Traversing -> Select (False=OnGround, True=Traversing) -> Make S_CharacterPropertiesForAnimation.Movement Mode`.

1. Add **Is Ragdoll** (Theatre | Animation), Target = self. Output: bool.
2. Break the wire from the existing Select's Return Value to **Movement Mode**.
3. Add a new **Select**. Drag its **Return Value** onto **Movement Mode** first, so the options type as E_MovementMode.
4. Wire **Is Ragdoll -> Index** of the new Select.
5. Wire the **old Select's Return Value -> the new Select's False** option. Set **True = Ragdoll** (pick it by name).
6. Compile and save. **Do not tick Thread Safe** (77a §0 applies unchanged).

Result:

| State | Is Ragdoll | Is Traversing | Movement Mode |
|---|---|---|---|
| Unset | false | false | OnGround (byte-identical to today) |
| Traversal | false | true | Traversing |
| Ragdoll | true | false | Ragdoll |
| GetUp | false | false | OnGround |

**Velocity** and **Ground Location** already come from `Get Anim Velocity` / `Get Anim Ground Location` (77a). They honour the override, so there is no edit for them.

### 4.2 No ABP edit. No edit to Get_PropertiesForRagdoll.

The ABP's Ragdoll machine and snapshot node are already there (A1). `Get_PropertiesForRagdoll` returning defaults is acceptable for v1 (A3).

### 4.3 Four READS in `SandboxCharacter_Mover_Ragdoll` (no edits; each unblocks a question)

| Read | Unblocks |
|---|---|
| (a) Function **Get_RagdollTargetOrientation**: the nodes from the pelvis/COM inputs to MakeRotFromZX, the VSizeXY threshold literal, and the freeze duration | Q1 |
| (b) **Ragdoll_UpdateBehaviors / NPC_GetupCheck**: the velocity threshold and the delay | Q2 |
| (c) **Ragdoll_PlayRollingGetups**: its body | Q3 |
| (d) **On_RagdollMode_Exit**: the `PoseHistoryName` literal on OverridePoseHistoryFromOwningMesh | Q4. C++ also fails loudly if it guesses wrong. |

### 4.4 Check it in the log

- `PAWN-STATE ... ABP READ-BACK` shows MovementMode `Ragdoll(NewEnumerator9=4)` on armed steps.
- It shows `OnGround` from the exit step.
- Mismatch count 0.

---

## 5. What is unknown (blunt)

- **The non-rolling yaw rule (Q1) is the one load-bearing unknown.** Until it is read, the get-up's selection and start pose are unvalidated. Evaluating at several yaws and taking the minimum cost would hide it rather than fix it; I recommend against.
- GASP's rest numbers (Q2), the RollingGetup logic (Q3) and the history node name (Q4) are all unreadable from the name tables.
- **The pose history's trajectory during the fall:** the collector may generate it from component motion (`FGenerateTrajectoryPoseHistory`). Our follow cadence differs from Mover's, so the trajectory channel's query can differ from GASP's even with the same body pose. Measured only by S2-P5'.
- **Cross-launch Chaos determinism is unmeasured.** Within a process: three byte-identical CSVs (ledger, md5 ef72311e).
- **Untested:** trimesh contact on concave stage pieces, and the Nanite fallback offset.
- **Untested:** `ComponentTransformIsKinematic` in the editor world with the flip fix. The 0.00 cm gap was measured under the other mode; S2-P2a re-measures it.
- **The 32-montage list is by byte grep.** Notify count per montage and trigger times were not read; they are read at runtime.

---

## 6. Gates (S2 amended)

| ID | Measurement | Pass |
|---|---|---|
| S2-P1 | pelvis drop within 1.0 s of the trigger | >= 50 cm (unchanged) |
| S2-P2 | **Visible-mesh read-back:** the baked take's VisibleManny pose vs live VisibleManny, every step from trigger to RECLAIM | doc 53 §12.9 thresholds |
| S2-P2a | SIM pelvis bone vs pelvis body, every armed step (under `ComponentTransformIsKinematic`) | <= 0.5 cm |
| S2-P2b | Manny follows the SIM in the **same** frame: \|VisPelvis − SimPelvis\| minus its pre-trigger value | <= 1.0 cm every armed step (the spike measured up to 5.37 cm, the one-frame lag) |
| S2-P3 | Off-dt world ticks; manual solver advances per world tick while armed | 0; **exactly 1** (with 2 proxies ragdolling too) |
| S2-P4 | Get-up continuity: visible pelvis world displacement on the exit step and the next 3 steps | <= 5.0 cm and <= 1.5x the max per-step displacement in the 0.5 s before |
| S2-P5' (replaces R71-3b's wording) | For shove F/B/L/R:<br>(i) the chooser returns a montage (4/4);<br>(ii) the chosen start pose vs the snapshot on PSS_Ragdoll's bones (pelvis, feet, hands; component space), max distance logged + the pose-search cost logged;<br>(iii) the same montage + start time across 2 runs | (i) 4/4.<br>(ii) **measure first; the lead rules the threshold** (proposal: <= 15 cm).<br>(iii) identical.<br>Info: run GASP's own `SandboxCharacter_Mover_Ragdoll` in PIE with the same shove and compare the F/B choice. |
| S2-P6 | Cleanup on finish / cancel / abort / world cleanup / exit:<br>- the stepper refcount is 0 and the scene delegate is removed;<br>- `a.ParallelBlendPhysics` is restored;<br>- 0 simulating bodies, blend weights 0;<br>- SIM profile, SIM collision and Collider collision are restored;<br>- driver tick enabled; seam cleared | all, on every path |
| S2-P7 (new) | Trimesh landing on a complex-as-simple stage mesh: (a) the flat floor; (b) a concave piece (the canal edge) | No body > 2 cm below the hit surface at any step. Flat floor: pelvis rest Z within 3 cm of the convex-floor run (30.0). |
| S2-P8 (new) | Determinism: two runs in one process | Pelvis + root <= 0.001 cm (measured identical; a regression detector); same get-up + start time. |
| S2-P8x (new) | Determinism across 2 launches | **Measure, then the lead rules.** Proposal: the same get-up, start ±1 step, rest pelvis <= 1.0 cm / yaw <= 1 deg. A different get-up FAILS whatever 65-R8 says, because it is a visibly different take. |
| S2-P9 (new) | The non-ragdoll baseline survives this build: P5 take root CSV + pose floor | md5 `5ec6733d` byte-identical; pose <= 0.10 deg / 0.001 cm (the B2 gate) |
| S2-P10 (new) | The follow doesn't drag the bodies: pelvis body position immediately before vs after the collider move, same step | 0.000 cm |

---

## 7. Open questions for the lead

| # | Question | Default if unruled | Blocking? |
|---|---|---|---|
| Q1 | GASP's non-rolling capsule yaw rule and freeze duration: read §4.3(a) | none: **HALT**, not guessed | **Yes**, for the get-up (trigger + fall can be built) |
| Q2 | Rest rule: GASP's numbers (§4.3b) or doc 71's proposal (pelvis < 2 cm/s, all < 10 cm/s, 0.5 s; cap 6 s)? | doc 71's | No |
| Q3 | RollingGetup: GASP's rule (§4.3c), or always false (stand get-ups only on flat stages)? | false | No |
| Q4 | Pose-history node name (§4.3d) | C++ tries `PoseHistory` and refuses if absent | No |
| Q5 | Seam during the get-up: **OnGround** (as GASP: foot placement on; MontageBlendOut sees OnGround) or **Traversing** (Theatre's montage default: foot pinning / Z-damper off)? | OnGround (mirrors the authored content) | No |
| Q6 | The Route take after a fall: does the victim hold at the get-up end, or resume the next mark from where it stood up? (The take model, doc 70, has no "fall ends the leg" event.) | hold + loud card note | Yes, for take authoring (not for S2) |
| Q7 | Stepper mechanism (checkpoint A.2): (a) manual, or (b) engine edit? | (a) | No |
| Q8 | Collision policy owner: B (Theatre translator fix-up) now, A (UsdPhysics in USD) later, or C? | B | No |
| Q9 | Tackle attackers (`_A`) ragdoll too (T2). In scope for v1, or victims only? | victims only; the attacker's notify is logged and ignored | No |
| Q10 | The S2-P5' pose-distance threshold and the S2-P8x cross-launch tolerance (measure first) | none until measured | No |

---

**RULED 2026-10-11 (lead, verbatim: "go with your defaults for Q5-Q10"):**
- Q5 = OnGround during the get-up.
- Q6 = hold at the get-up end, plus a card note.
- Q7 = (a) Theatre's manual solver advance, no engine edit.
- Q8 = B: the Theatre translator fix-up sets complex-as-simple.
- Q9 = victims only (the attacker's notify is logged and ignored).
- Q10 = measure first, then rule the tolerances.

Q1 is still OPEN (blocking the get-up). Q2-Q4 keep their defaults until the lead's reads.

---

## 8. Build order (for the implementation slice; agents don't build)

1. **`PhysicsTransformUpdateMode` + the pose tick + the VisibleManny prerequisite**, behind no switch. Then S2-P9: the baseline must stay byte-identical.
2. The ref-counted stepper (lifted from the spike) + `StartRagdoll` / `AbortRagdoll` + the seam's `Ragdoll`. Spike `prod=1`: S2-P1, P2a/b, P3, P6, P10.
3. The collision policy (B) -> S2-P7 + the ground probe; S2-P9 again.
4. The follow (location only until Q1) + rest + exit + chooser -> S2-P4, P5', P8.
5. The lead's BP edit (§4.1) lands with step 2. Log check §4.4.

Note for the implementation agent dispatched 2026-10-11 (ledger): §0 items 1-2 and the ref-count kill shot (§2.3) change what "proxy StartRagdoll / StopRagdoll + pose tick" must do. Fold them in before writing the exit path.
