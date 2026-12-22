# CHECKPOINT 2026-10-12 — ragdoll fall-on-command closed, B2 S3+S4 passed — RESUME HERE

Supersedes `CHECKPOINT-2026-10-10-montage-production-ragdoll.md`. Detail lives in `.crew/RUN-STATE-directed-blocking.md`,
entries "PROD POSE PATH VERIFIED" (2026-10-11) through "blend-out fix VERIFIED: hand-off continuous" (2026-10-12).
Nothing is committed (no git unless the lead asks). The lead builds and runs everything; agents never build.

## Lead rulings this stretch (verbatim where quoted)
- Stage collision: "none of the USD assets have simple collision; all of them will be use complex as simple".
- Point instancers: "ignore for now; pointinstancers are generally going to be used for BG foliage like grass and stuff, and
  should have no collision".
- Ragdoll determinism tolerance: pelvis within 0.5 cm and 1 deg across two launches ("yes to 0.5 cm / 1°").
- B2 S3 in parallel with the ragdoll spike ("start B2 S3 in parallel").
- Doc 78 Q5-Q10: "go with your defaults".
- Hitch: "hitch is gone, however we can revisit this later".

## Done + verified
### Ragdoll (SP2 / G-S2) — everything except the get-up
- **Production pose path** (proxy blend tick + flip tick ahead of VisibleManny, ComponentTransformIsKinematic while ragdolling,
  ref-counted editor physics stepper): POSE gap 0.00 cm; baseline bake unchanged (S2-P9).
- **Visible Manny same frame (S2-P2b):** the old "change from baseline" metric was wrong; the retargeter maps the pelvis as
  VIS_cs = 1.0331 * SIM_cs + (0,0,-1). `VISIBLE-FIT` line: residual 0.0000 cm, every moving step nearer THIS step.
- **Stage collision, policy B as a STAGE PASS** (`Physics/TheatreStageCollision.{h,cpp}`): doc 78's translator hook would have
  missed collapsed props (Xformable translator) and been reset by the async SetupSimpleCollision. Hooks: FTheatreModule
  OnActorLoaded/OnPrimChanged (debounced next tick), retranslate (sync), StartRagdoll safety net. ISM/HISM excluded. Kill switch
  `Theatre.Stage.ComplexAsSimple 0`; command `Theatre.Stage.ApplyComplexAsSimple`. Verified: 253 body setups switched on load,
  ground probe flag 3/3, cube rests at Z 30.000 (hull gave 30.041), baseline md5 unchanged.
- **Fall on command:** `trigger=notify montage=<path>` reads `BP_AnimNotify_TriggerRagdoll_C` off the asset (loose property-name
  match: BP variable FNames carry spaces), plays the montage, arms at the first step at/after the notify. Shove
  `AM_M_relaxed_ragdoll_shove_stand_F_V`: notify 1.1026 s, reached step 80. Also `trigger=now|N`.
- **Seam:** the ABP sees MovementMode Ragdoll on every armed step (BP edit in Get_PropertiesForAnimation made by the lead).
- **Follow** (location only; yaw waits on Q1) PASS; **rest** detection (pelvis < 2 cm/s, bodies < 10 cm/s for 0.5 s) PASS.
- **Exit paths (S2-P6):** RESTORE CHECK 21/21 fields on trial end and mid-fall cancel; KillProxy releases the stepper through
  `Destroyed`; stepper users 0 on every exit.
- **Determinism (ruled tolerance):** R1 cross-launch 0.0000 cm / 0.0000 deg, rest step 79 vs 79.
- **Three bugs found by the notify trigger and fixed:**
  1. `GetActiveInstanceForMontage` drops a blending-out montage -> use `GetInstanceForMontage`.
  2. START-POSE: kinematic bodies follow the anim via targets that only the solver integrates; the editor world steps at dt 0,
     so the physics side stayed at the spawn pose. FIX: `UpdateKinematicBonesToAnim(..., TeleportPhysics, ..., DisallowDeferral)`
     before `SetSimulatePhysics`.
  3. MOMENTUM: teleport starts bodies at rest (visible freeze). FIX: `ATheatreCharacterProxy::CaptureRagdollPrevPose()` each step
     before the trigger; StartRagdoll sets per-body linear + angular velocity from the one-step delta. Then the montage's auto
     blend-out (starts 1.0833 s, before the 1.1026 s notify) corrupted pose + velocity -> `bEnableAutoBlendOut = false` on the
     played instance (deliberate deviation from GASP). Hand-off now continuous: last montage step pelvis (-136, 11, -170) cm/s,
     ragdoll step 1 (-122, 21, -191). Lead: hitch gone (may revisit).

### B2 baker lift (doc 76)
- **S3 PASSED** (lifecycle: clock, cancel bindings, undo barrier, ticker, Finish order, commit flag, deferred abort -> session).
  4 bakes md5 5ec6733d, cancels in spawn / run 0 / run 1 / verify all correct, clock restored every time.
- **S4 PASSED** (post-tick skeleton -> session via FOUR client hooks TickGate/Sample/CaptureSample/Step instead of one callback:
  required to keep the P3 step-0 gate order; accepted by Claude). md5 5ec6733d, determinism 0.0000, read-back 0.0122 cm, pose
  floor v019 vs v026 0.046939 deg.
- Pose floor script: `pose_floor.py` in the old scratchpad
  (`...\cfe50343-...\scratchpad\`), run with the ENGINE Python 3.11 + `os.add_dll_directory(<scratchpad>\usdcore\pxr)`.

## What's left
### A. Ragdoll
1. **Get-up — BLOCKED on the lead's read of `Get_RagdollTargetOrientation` (doc 78 Q1).** Then: pose snapshot +
   `OverridePoseHistoryFromOwningMesh` -> `CHT_GetUpMontages` -> play; yaw follow.
2. Production TODOs: the proxy must capture its prev pose itself while a trigger is pending (today the spike calls it);
   production montage playback must disable auto blend-out for ragdoll-tagged montages; trigger lives in the Route take as an
   authored action (F3, after C/D/F1).
3. Open: S2-P1 (>= 50 cm drop in 1 s) is meaningless for the shove clip; stage reload does not end a production ragdoll (only the
   spike aborts); optional GASP PhysicsControlComponent (active ragdoll) if the hand-off is revisited; point instancers still get
   the engine hull collision (lead: ignore for now).
### B. Build (doc 75)
- **Next: B2 S5** (spawn gate, seed, script window, LOD/gait, live-proxy check, teardown, determinism re-run orchestration) —
  awaiting the lead's go. Then S6 (adapter hygiene), S7 (gate + CR2), B3 (range), B gate -> C (Route take core + Blocking shell).
- Python A7/A8; W0 golden capture before Waypoint deletion.
### C. Carried from the 10-10 checkpoint (unchanged)
- CLIMB TOP early-stop fix (held); 1 m mantle S1C-P4/P5; climb-over (Falling seam); P4 SetNativeFunc hook replacement;
  SP3 MMI; agent-bake lock retest; docked chat Send during a bake; set-design tools inside a shot; cam_<scope> refusals;
  LoadShot fix; F-S0b STOP +43 frames; descent clamp; `vis.rtg` fingerprint.

## Current lead blocks (pass today)
- Baseline / gate bake: preamble + `Theatre.GenAnim.Bake /world/sc_02/takes/scaler_1/genAnim_9d16accf verify`; md5 5ec6733d.
- R1: preamble (starts with `Theatre.Stage.ApplyComplexAsSimple`) +
  `Theatre.GenAnim.RagdollSpike 266.4 541.2 15 trials=manual steps=576 cubeup=200 freeze=1 drawbodies=1 prod=1 trigger=notify`.
- R4: same without `trigger=notify`. R2/R3: `steps=720` + a separate `Theatre.GenAnim.RagdollSpike.Cancel` /
  `.KillProxy` paste after the `RAGDOLL [...] START:` line.
- Determinism references: `Saved/TheatreGenAnim/spike/ragdollspike-determinism-<hash>.txt` (delete when the R1 config's output
  is meant to change).

## Session gotchas
- A pasted console block runs in ONE frame: cancels/kills are separate pastes at a stated moment.
- Bash hangs intermittently on this machine; PowerShell / Grep / Edit work.
- The editor world's solver never integrates kinematic targets (dt 0): anything that reads a body's physics-side state before
  the stepper engages sees the creation pose.
