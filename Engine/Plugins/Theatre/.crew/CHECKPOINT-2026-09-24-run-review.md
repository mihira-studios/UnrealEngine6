# CHECKPOINT 2026-09-24 — run review after chatter fix + GASP DDCVars (log 10:18, DLL 09:18)

Continues `CHECKPOINT-2026-09-23-locomotion-animating.md` §11.

## Verified from the log / trace OBJs
- **DDCVars load in Theatre.exe:** 0 `Failed to find console variable` lines (were per-tick). The settings CDO IS created despite skipped EditorInit.
- **Ramp chatter fixed:** [2] @350 now falls monotonically 2.86 → 0.41 cm/tick into the goal. MARK 0.1 / 0.0 / 0.0cm. No STALL.
- **Warning-category diff vs previous log:** exactly ONE new category (below). `NativeGameplayTags` 'Foley.Event.Jump' in an Editor module is PRE-EXISTING (2 in both logs) — the unused foley path; delete, don't fix.

## Fixed this pass (UNBUILT)
1. **Worker-thread CVar reads.** With `DDCVar.ThreadSafeAnimationUpdate.Enable=True` now real, `Predict` runs on
   `FParallelAnimationEvaluationTask` and hit `IConsoleManager.h:1915 GetShadowIndex()==0` via
   `GetMaxSpeedForNavMovement`. That ensure fires ONCE then goes silent. Speed/Accel/Decel getters →
   `GetValueOnAnyThread` (`TheatreNavDriverComponent.cpp`). Ground/trace CVar reads are game-thread-only, left alone.
   The ensure's stack-walk + report hitch (~2.2s wall) explains the drive taking 41.90s vs 38.89s — frames lost, not sim.
2. **Settle glide crawl.** [2] entered the glide at 21.6 cm/s, 4.7cm out, BELOW ramp(4.7)=61 (PathFollowing's
   throttle had slowed it) → `min(v, ramp)` held 0.36 cm/tick for 12 ticks, then stopped. Now brakes at a=v²/2d over dt.
   Simulated: [2]-case 0.35→0.05 over 24 ticks, parks 0.098cm; on-ramp case unchanged shape, parks 0.061cm.

## Open
- **Thread-safety beyond CVars is UNAUDITED.** `Predict` now reads driver state (velocity, facing, approach stop) and the
  path polyline on a worker while the game thread may be writing them (driver/PathFollowing/group-drive ticks). No
  tick-prerequisite proof that the mesh's parallel anim task can't overlap them. Worst case is a torn read → one
  bad forecast frame, not a crash — but it's the kind that looks like a motion-matching glitch. Audit before trusting frames.
- Above ~200 cm/s the last v²/8000 cm is still cap × PathFollowing throttle (steeper than the pure ramp, ~1150 vs 400 cm/s²
  for ~5 ticks). Predictor models the same product. The glide fix removes its only visible symptom; the rest is cosmetic.
- Visual items still only the lead can confirm: [0] idle-turn through start hold (no walk-on-spot); foot placement on slopes.

## VERIFIED 2026-09-24 10:26 run (DLL 10:22) — lead visual sign-off + log
- 0 `GetShadowIndex`, 0 DDCVar warnings, ZERO new warning/error categories vs previous log.
- Drive 38.91s (back from 41.90 — the hitch was the ensure). MARK 0.1cm ×3 (= SettleDoneCm, by design).
- Stop tails monotonic, 0 speed-ups in the last 40 ticks for all three; [2] crawl gone (0.36 flat → 0.36…0.04 linear).
- Lead: "looks good". Still open: predictor thread-safety beyond CVars (unaudited); 3 un-backed-up payload assets; all C++ uncommitted.

## Proxy mesh → default subobjects + predictor thread audit (UNBUILT, 2026-09-24)

**Proxy (`TheatreCharacterProxy.h/.cpp`).** `SkelComp` (−90 yaw, seated) and `MotionWarping` are now
`CreateDefaultSubobject`s — the ACharacter::Mesh pattern: C++ owns existence, the BP owns asset + ABP.
`MakeCharacter(Mesh)` is an OVERRIDE only (swap mesh if given; apply `SimulationAnimBlueprintClass` only if set;
re-seat). Fixes the "Already registered. Aborting." pair (AddComponentByClass already registers). Editor-anim flag
moved BeginPlay → `PostInitializeComponents`. "No mesh" now = SkelComp has no ASSET (never null).
BP_TheatreCharacter had NO mesh/warp SCS nodes (only a stray DefaultSceneRoot) — no clash.

**NavGroup.** Config-based warnings replaced by spawned-state checks + a positive line per proxy:
`[n] spawned <class> mesh=<asset> anim=<class>` (closes 09-23 open item 3). Settings docs rewritten:
`SimulationSkeletalMesh` unset = "use the BP's mesh", not "no mesh"; bare collider = unset SimulationProxyClass.

**Transition order (works at every step):** build → run with current ini (overrides still applied, same result) →
lead sets SKM_UEFN_Mannequin + SandboxCharacter_Mover_ABP on BP_TheatreCharacter's inherited SkelComp → clears
`SimulationAnimBlueprintClass` + `SimulationSkeletalMesh` in DefaultTheatre.ini → log line must still show mesh+anim.
Side effect: single-character `TheatreNavDrive` never called MakeCharacter, so it will start showing the mannequin once the BP carries it.

**Thread audit — result.** Anim worker is dispatched from the mesh tick and only guaranteed done before THAT tick
completes (`SkeletalMeshComponent.cpp:3091-3096`). Group-drive logic runs in the core ticker, outside GEngine->Tick
(`LaunchEngineLoop.cpp:6103` vs `5859`) — cannot overlap. Only possible concurrent writers: this actor's driver and
PathFollowing, and **there was no mesh→driver prerequisite** (only driver→PathFollowing). Fixed:
`SkelComp->AddTickPrerequisiteComponent(NavDriver)` in PostInitializeComponents. Also fixed a real null-deref TOCTOU
in `BuildRemainingPolyline` (HasValidPath() then GetPath()->…; now copy-then-test).
Not changed: `FindComponentByClass` on the worker (iterates OwnedComponents) — safe now that nothing adds components at
runtime; revisit if TheatreCharacterTake adds any. `TWeakObjectPtr::Get` on worker is fine (anim tasks never overlap GC).

## REGRESSION after the BP move — characters move, DO NOT animate (2026-09-24 10:49 run)
Log: all 3 `spawned BP_TheatreCharacter_C mesh=SKM_UEFN_Mannequin anim=SandboxCharacter_Mover_ABP_C`, zero new warnings,
nav identical (MARK 0.1cm, 38.91s). So the class is assigned but the instance isn't working.
- RULED OUT (source): unregistered at PostInitializeComponents — native root ⇒ RegisterAllComponents runs in
  PostSpawnInitialize first. Script-execution window — spawn and old MakeCharacter are both inside it (NavGroup 1801-2192).
- LEADING HYPOTHESIS (unproven): INIT ORDER. BP-default anim class ⇒ instance created+initialised at OnRegister →
  InitializeOnRegister → InitAnim(true) (SkeletalMeshComponent.cpp:1036), INSIDE PostSpawnInitialize, before BP construction
  and PostInitializeComponents. Old path: SetAnimInstanceClass after SpawnActor returned. ABP's BlueprintInitializeAnimation /
  InitializeMoverPredictor query the pawn via the BPI ⇒ plausibly caches a failure (HasMover false).
- FIX + PROBE (unbuilt): MakeCharacter now ends with InitAnim(true) (re-runs InitializeAnimation on the existing instance,
  bForceReinit branch :1352) and logs `[Proxy] … PROBE before/after re-init` (registered, mode, animClass, instance,
  updateInEditor). NavGroup and NavDrive now ALWAYS call MakeCharacter (null ⇒ keep BP mesh), before DispatchBeginPlay.
- READ THE PROBE: before shows instance=<ABP>_C + updateInEditor=1 and it animates ⇒ init order was the cause.
  instance=None ⇒ never spawned (skeleton compat / mode). updateInEditor=0 ⇒ the flag path is broken after all.
- **CONFIRMED (lead: "animations are back"):** probe showed `instance=SandboxCharacter_Mover_ABP_C_0 updateInEditor=1`
  BEFORE re-init and the same object after ⇒ the instance existed from OnRegister and only the re-init fixed it.
  INIT ORDER was the cause. Keep MakeCharacter's InitAnim(true); the probe logs can go once TheatreCharacterTake lands.

## Gait — slide-walk at 550 cm/s (UNBUILT fix)
BP_TheatreCharacter's Get_PropertiesForAnimation passes Gait as a LITERAL (E_Gait::NewEnumerator0 = Walk; enum has 0/1/2,
only "Walk" readable in the name table, 1/2 assumed Run/Sprint per GASP). Added thread-safe
`UTheatreNavDriverComponent::GetGaitIndex()` from the CRUISE speed (GetMaxSpeedForNavMovement), bands
`Theatre.Nav.Gait.RunFromCmS` 250 / `SprintFromCmS` 600 — UNCALIBRATED, tune vs foot slide. Cruise not live speed so a runner's
stop is a run-stop. LEAD BP EDIT: in Get_PropertiesForAnimation replace the Gait literal with
GetNavDriver → GetGaitIndex → Byte to E_Gait. Ideation note for TheatreCharacterTake: gait is probably AUTHORED intent
("she jogs"), with speed derived from it — this speed→gait mapping is a stopgap.

## GenAnimTake spikes (brief = .crew/design/51-brief-gen-anim-take.md)
- **Spike 3 DONE (no build):** stage Manny = `publish/characters/dprims/manny` (kit dprim), UsdSkel `/manny/manny/root`,
  161 joints, rest+bind authored, `Animation` prim present, Y-up mpu 1. Matches **SKM_Manny / SK_Mannequin 161/161**.
  The proxy wears **SKM_UEFN_Mannequin = 87/161** (no correctives/helpers, no interaction/center_of_mass).
  ⇒ brief's "same skeleton" is FALSE today. Options: SKM_Manny on the proxy (needs the ABP to accept SK_Mannequin —
  lead test: swap SkelComp mesh, Test A) or bake the 87 shared joints and hold 74 correctives at rest.
  Joint-order + rest-pose identity still unchecked (needs UE-side ref pose vs USD restTransforms).
- **Spike 1 WRITTEN:** `Content/Python/scripts/tools/measure_gait_profile.py` → `Saved/TheatreGaitProfile.json` + log table.
  Forward Walk/Run/Sprint Loop/Start/Stop, Neutral+Relaxed, root-bone sampling at 60 Hz. Unrun; the
  `get_bone_pose_for_time(..., extract_root_motion=False)` call is from memory — if speeds read 0, flip it.
- **Spike 2 WRITTEN (needs build):** `Private/Blocking/TheatreGenAnimBakeSpike.cpp`, console
  `Theatre.GenAnim.BakeSpike x0 y0 z0 x1 y1 z1 [s=6] [hz=60] [speed=150]`. Manual PathFollowing→Driver→TickAnimation→
  RefreshBoneTransforms(null) loop, twice, compared; ++GFrameCounter per step (spike-only hack, see header).
  Throwaway — delete after the architecture consumes it.
- **SKM_Manny on the proxy — VERIFIED in Theatre** (spawn line mesh=SKM_Manny, drive clean, MARK 0.1cm). Spike 3 mismatch closed.
- **Spike 2 run 1 (14:31) — INVALID for bones, valid mechanically.** 24.6–27.9× realtime; root delta 0.0000cm; moved 598/600.
  But ground trace hit hero1_1's USD Manny (spawned on its spot) → +180.5cm pop → ABP read airborne: foot_l range 4.7/2.0cm over
  6m, bone delta 46.5cm (hand_r @ t=4.15s ≈ arrival). Spike fixed (unbuilt): ground ignores stage /chr/ components (group-drive
  loop copied), RNG seeded identically per run, determinism split MOVING vs STANDING.
- **ORBIT BUG (latent since the driver was written) — FIXED, unbuilt.** Run 14:34, speeds 130/350/650, DriverAccelCmS2 400:
  [2] timed out at 60s, 165.8cm out, **11.0 laps round the goal at 143–296cm** (trace positions). Cause: driver + predictor never
  set `FComputeVelocityParams::TurningBoost` (defaults 0, MovementUtils.h:73; Mover walking uses 8) ⇒ turn step dead, only lateral
  authority = Acceleration ⇒ r = v²/A. Under the approach ramp v=√(2·400·d), r = 2d > d ⇒ can never converge. At the shipped
  A=4000, r=0.2d, which hid it. Also explains the 350 run's corner overshoot (r≈3m). Fix: `TurningBoost` UPROPERTY = 8, passed in
  ApplyPlanarMotion AND the predictor. SIDE EFFECT: at 60 Hz, 8×8×dt ≥ 1 ⇒ velocity direction snaps to the path each tick —
  corners taken at full speed with no radius. Changes the default-accel runs too (formation cross-track 74% may shift; re-read it).
  Realistic cornering = corner speed limits in the GenAnimTake gait solver (v ≤ √(a_lat·r)), not this knob.
- **14:43 run.** Test A 130/350/650 @ accel 400: all finished 30.85s, MARK 0.1cm ×3 — ORBIT FIX VERIFIED.
  **Gait profile MEASURED** (Saved/TheatreGaitProfile.json): Neutral loop 200/500/700, Relaxed 165/375/585 cm/s; stop decel
  Neutral ~73/298/503, Relaxed ~56/175/288 cm/s² vs the shipped single 400 (5× too hard for a walk stop). Starts to 90%:
  Neutral 0.3s/30cm, 0.6s/144cm, 1.1s/435cm.
  **Bake spike: 0.0000cm deterministic BUT VACUOUS** — foot_l 0.7cm range over 6m: a standing pose sliding. ABP updates (no editor
  gate in TickAnimation) but doesn't choose locomotion in the manual loop. Added reflection probe (HasMover, Speed2D, HasVelocity,
  HasAcceleration, IsMoving, InAir, MovementMode/State, Gait, CurrentSelectedDatabase + driver vel/accel + visTick) once per sim-second.
- **MEASURED GAIT PROFILE WIRED IN (unbuilt).** `TheatreGaitProfile::GRows` table in TheatreNavDriverComponent.cpp (Neutral/Relaxed ×
  Walk/Run/Sprint: loop, start accel, stop decel). Bands = loop midpoints (Neutral 350/600; CVars override if > 0). Start accel =
  gait row (`bUseMeasuredGaitProfile`, CVar DriverAccelCmS2 > 0 overrides). Approach/stop decel = gait row
  (`MarkApproachDecelCmS2` default now -1). `Theatre.Nav.Gait.Style` 0 Neutral / 1 Relaxed — Neutral ASSUMED until the probe's
  CurrentSelectedDatabase confirms. Per-char `[n] gait: … start accel … stop decel …` log line at drive start.
  LEAD'S TEST A SCRIPT sets DriverAccelCmS2 400 — must drop it or it overrides the profile.
- **18:20 run — gaits VERIFIED** (Walk 130 / Run 450 / Sprint 650 resolved with measured accel 548/702/457 + stop decel 73/298/503;
  31.48s, MARK 0.1cm ×3). Sprinter's "weird turn": trace headings show 55/56/61deg in ONE 4cm step at each corner — the TurningBoost
  snap at full speed (body facing lags velocity; MM has no clip for it). Bake spike NOT run this session (lead forgot).
- **CORNER SPEED LIMIT BUILT (unbuilt).** `UTheatreNavDriverComponent::ComputeCornerSpeedCap(PolylineAhead, Decel)` — one function,
  called by ApplyPlanarMotion (path from PathFollow NextPathIndex) AND the predictor (sim position + TargetIndex onward).
  Allowed now = sqrt(vc² + 2·gaitStopDecel·s), min over corners within 30m; dedups <1cm points first. Policy curve: <20deg none,
  45→500, 90→250, 180→120 cm/s (×SpeedScale). CVars Theatre.Nav.Corner.Enable / MinAngleDeg / SpeedScale. Logs once per corner:
  "[NavDriver] <actor> corner Ndeg in Xcm: braking to V". Paper check on [2]: corners 444/439/411 cm/s, braking starts 224cm out.
  Gait stays Sprint (cruise-derived) while cornering at ~420 — stride warping covers it; GenAnimTake gait staging is the real answer.
- **18:36 run.** CORNER CAPS VERIFIED in log: [2] 54°→449, 53°→455, 64°→395 cm/s (paper: 444/439/411); 31.48s, MARK 0.1cm. Visual unconfirmed.
  Bake spike still standing-pose (foot 0.7cm). Probe: driver feeds vel 150 / inputAccel 548 correctly; visTick=0
  (AlwaysTickPoseAndRefreshBones) ⇒ render-gating RULED OUT; pose search history uses proxy DeltaSeconds ⇒ world-time RULED OUT.
  ABP vars were FOUND but ExportText gave "" — probe rewritten to typed reads + one-level dump of CharacterProperties (the BPI struct).
- **18:45 spike run — ROOT OF THE STANDING POSE LOCATED.** Inside the manual loop the ABP reports HasMover=false,
  CurrentSelectedDatabase=None, CharacterProperties ALL DEFAULT (Velocity 0, InputAcceleration 0, MaxAccel 0, GroundLocation 0)
  while the driver reports vel 150 / inputAccel 548 ⇒ the ABP's BPI query of the pawn never populates. BlueprintUpdateAnimation is
  called unconditionally (AnimInstance.cpp ~797) so it's ABP graph logic. Still bit-deterministic (0.0000). foot_l range 41.6cm this
  run (was 0.7) — not locomotion (no database), cause unknown. NEXT PARTITION: `Theatre.GenAnim.ProbeLive` (new) reads the same vars on
  LIVE proxies mid-Test-A. Note: live drive ticks run with GAllowActorScriptExecutionInEditor restored to its prior value (NavGroup:2192),
  the spike runs with it TRUE — the probe prints it.
- **18:55 ProbeLive — PARTITION ANSWERED.** Live proxies: HasMover=true, Speed2D 130/450/650, MovementState=Moving,
  Gait Walk/Run/Sprint (lead's Byte→E_Gait BP edit is LIVE and correct), CharacterProperties fully populated (velocity, input
  accel, CurrentMaxAcceleration = measured 548.5/701.5/456.6, ground location) — with GAllowActorScriptExecutionInEditor=0, so the
  script flag is irrelevant. CurrentSelectedDatabase=None even live ⇒ that ABP var is not the selection signal; ignore it.
  CAUSE (strong, unverified): spike disabled the ACTOR tick; BP_TheatreCharacter has an Event Tick (ReceiveTick in name table) that
  evidently refreshes the cached CharacterProperties. Spike now calls Actor->TickActor after the driver, before the anim update.
  **Architecture consequence:** the production baker must tick the pawn's Blueprint too — it is on the animation data path.
- **19:04 spike — actor-tick theory FALSIFIED.** Build contained it (DLL 19:00 > src 18:57); output identical to 18:45 to the
  decimal (HasMover=false, CP defaults, pose 7.1/41.6/68.9). Next partition added: spike + ProbeLive now call the pawn's
  Get_PropertiesForAnimation directly via ProcessEvent and dump the return, log TryGetPawnOwner, and log ABP state after setup
  (before step 1). FALLBACK if the loop can't be made to feed the ABP: realtime record with a fixed-dt accumulator (brief Risks #1).
- **19:12 spike + ProbeLive — sharper partition.** IN THE LOOP the pawn's Get_PropertiesForAnimation (called by us via ProcessEvent)
  returns REAL motion (vel 138,58; input accel 505,214; ground loc; max accel 548.5) and TryGetPawnOwner is valid — yet the ABP's
  CharacterProperties/HasMover stay default from setup onward. LIVE, the same call from the console returns DEFAULTS (flag 0 blocks
  ProcessEvent outside a tick) while the live ABP is populated ⇒ the ABP's population rides on the live per-frame path, not on a
  plain BPI call. Next: spike mode 0 = mesh's real TickComponent (TickPose/URO/post-eval/notifies); mode 1 = old direct path.
  If TickComponent also fails ⇒ PIVOT to the fallback: realtime record at a FIXED engine frame rate.
- **19:37 + 19:39 (log shows 14:07/14:09 UTC) — mode 0 FAILED, identical to 18:45 to the decimal.** HasMover=false from before
  step 1, CharacterProperties all zero incl. CurrentMaxAcceleration (pawn returns 548.5 on the same line) ⇒ the ABP never copies
  from the pawn even once. Spawn order matches the group drive (MakeCharacter → BeginPlay), so not init order. **Hand-stepping is
  DEAD — no further partitions (pre-agreed stop rule).** Windows crashed after this run.
- **PIVOT WRITTEN (unbuilt): `Theatre.GenAnim.RecordSpike`** (same args as BakeSpike, + `.Abort`). Proxy keeps all ticks, the WORLD
  ticks it over real editor frames; `FApp::SetUseFixedTimeStep` forces frame delta = dt with no sleep (UnrealEngine.cpp:3015,
  editor world ticks with FApp::GetDeltaTime, EditorEngine.cpp:1967). Samples on OnWorldPostActorTick (after EndFrame); spawn/destroy
  on the core ticker. Reports "off-dt frames" — must be 0 or the run isn't fixed-step. HasMover must read TRUE (else spawn differs
  from live). Old BakeSpike kept intact.
- **20:24 RecordSpike — KILL SHOT SURVIVES (this case).** off-dt frames 0/360 both runs; HasMover=true from the first tick,
  MovementState Moving, CharacterProperties populated; pose varied pelvis 22.1 / foot_l 81.1 / hand_r 83.8cm (vs 7.1/41.6/68.9
  for the non-walking pose) ⇒ a real walk; A vs B root 0.0000, MOVING and STANDING bone max 0.0000cm. BUT the worst-step fields are populated
  (foot_r @0.133s, foot_l @4.200s) ⇒ deltas are NON-ZERO below 0.00005cm — near-exact, NOT bit-exact (BakeSpike was bit-exact).
  1.6× realtime (3.8s wall / 6s sim); a DDC maintenance hitch mid-run B changed nothing. csv: recordspike-20260924-202443.csv.
  OPEN before architect: (1) cross-SESSION determinism (restart editor, rerun, diff CSVs) — A/B share one process;
  (2) a harder path (corners, gait change, several characters) — pose search picks are discrete, so sub-micron noise could flip
  a pick and become cm; (3) finding: after arrival the driver's settle glide never terminates — throttle decays asymptotically
  (0.001 at frame 360), feet overshoot 0.15cm and creep back, one RAMPING log line per frame. A baker's "done" test needs a threshold.
- **20:36 RecordSpike, FRESH SESSION — FAILED at the stop.** off-dt 0, HasMover true, root delta 0.0000. CSV analysis: steps 0-247 (the
  whole walk) BIT-IDENTICAL across all 4 runs in both sessions; divergence starts at EXACTLY step 248 (the stop) — A vs B 11.4cm moving /
  67.5cm standing (hand_r). Cross-session: S1.A = S1.B exactly, S2.B ≈ S1 within 0.23cm, **S2.A is the outlier (7.9cm)** = first run
  in a fresh process. **SPIKE FLAW (mine):** RecordSpike never called the group drive's per-frame goal approach (SetApproachStop +
  SetApproachSpeedLimitCmS, NavGroup.cpp ~1391-1405), so the driver braked at 4000 cm/s² (brakeDist 2.8cm, 150→0 in 3 frames) — the
  exact 2026-09-23 "stops in one frame" bug production already fixed. Stop results are therefore NOT representative.
  FIXED (unbuilt): ApplyGoalApproach() at spawn + after every world tick, gait stop decel (walk ~73 cm/s² ⇒ ~2s / ~150cm stop; use seconds ≥ 8).
  Two hypotheses still standing: (a) an instant stop is ill-conditioned for pose search — near-equal candidates, noise flips picks;
  (b) cold first use in a process (stop/idle assets or pose-search index not yet loaded) — fits S2.A. Discriminator: fresh session,
  3 back-to-back runs.
- **20:50 — 3 back-to-back RecordSpikes, fresh session, goal approach IN (73 cm/s² stop, ~2.5s ramp), 8s — PASSED.** All 6 runs
  (including the first run after launch) match: in-file A/B 3D bone delta 0.0000cm; across all 6 runs bone z diff 0.0000cm, root ≤0.001cm
  (that's the CSV's %.3f rounding). off-dt 0/480 everywhere. Pose ranges identical (24.1/78.1/47.3). ⇒ **Hypothesis (a) CONFIRMED:
  the instant stop was the divergence; (b) cold first run NOT reproduced.** Cross-run check is z-only (CSV stores z per bone).
  LESSON for the architect: pose search is deterministic under realistic input but AMPLIFIES degenerate input (a 3-frame stop gave
  11-67cm divergence). Any discontinuity the baker feeds it is a determinism risk, not just an aesthetic one — e.g. the TurningBoost
  corner snap (55° in one 4cm step, 18:20 run). NEXT: harder path (corners + gait change, then 3 characters).
