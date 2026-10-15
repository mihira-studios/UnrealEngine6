---
name: gasp-ragdoll-rules-from-bytecode
description: GASP ragdoll yaw/rest/rolling/history-name rules (doc 78 Q1-Q4) as read from SandboxCharacter_Mover_Ragdoll's compiled bytecode on 2026-10-12
metadata:
  type: project
---

Read by an agent from compiled BP bytecode (see [[bp-bytecode-disassembly]]); the lead had NOT yet accepted the read as of 2026-10-12.

- Q1 yaw (Get_RagdollTargetOrientation returns a VECTOR, the Mover OrientationIntent; the ragdoll mode sets capsule rotation =
  Conv_VectorToRotator(intent) directly, no interpolation): if Ragdoll_FreezeCapsuleRotation -> forward of K2_GetActorRotation
  (hold); elif VSizeXY(Ragdoll_COM_Velocity) > 150 -> Normal((vx,vy,0), 1e-4); else forward of Get_RagdollTransform's rotation =
  MakeRotFromZX((0,0,1), R.Z > 0 ? -(spine_05 - pelvis) : (spine_05 - pelvis)), R = GetRightVector(spine_05 world rot).
  Freeze = TriggerRagdoll sets it, RetriggerableDelay(0.25 s) clears it.
- Q2 rest: Ragdoll_Speed = |v(Spine_05 body)|; NPC (not player-controlled) calls NPC_GetupCheck each tick with NearlyEqual(speed,0,10)
  -> DoOnce -> Delay(3.0) -> still <= 10 AND still Ragdoll -> ExitRagdoll (QueueNextMode Walking); DoOnce then resets.
- Q3 RollingGetup = VSizeXY(COM velocity) > 150 at the exit. COM velocity = (GetSkeletalCenterOfMass - last)/WorldDeltaSeconds.
- Q4 OverridePoseHistoryFromOwningMesh(anim, 'PoseHistory'); SavePoseSnapshot('Ragdoll') right before it.
- Chooser IN.MovementMode = Get_CurrentMovementMode() (OnGround by then); OUT is context param index 2; PlayMoverMontage(rate 1,
  start = MontageStartTime, stop all montages).
- ABP Ragdoll SM: alias -> 'Blend Out Pose' (PoseSnapshot) crossfade 0.0 standard; Blend Out Pose -> NoRagdoll 0.5 s QuadraticInOut;
  alias -> In Ragdoll inertialization.

**Why:** doc 78 Q1 blocked the get-up; these are the authoritative GASP numbers. **How to apply:** cite them as "bytecode read,
lead to confirm" until the lead rules; re-verify if GASP content is updated.
