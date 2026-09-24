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
