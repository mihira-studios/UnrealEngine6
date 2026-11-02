# 77 — Build plan: montage production pass (dual-mesh proxy, pawn traversal state, vault landing)

Status: PLAN (Claude, 2026-10-09). The lead approved the direction: "go, write the build plan; i'll go with your fix
for the vault landing. engine rounding bug: ok, let's fix it". Evidence:
`.crew/RUN-STATE-directed-blocking.md`, entries "SP1b RUN" through "S1-V-mode RUN";
`.crew/CHECKPOINT-2026-10-09-montage-spikes-vault.md`.

## 0. What the spikes proved, and what this pass makes permanent

| Spike finding | Spike mechanism (temporary) | Production replacement |
|---|---|---|
| The proxy must copy GASP's `RetargetedCharacters/BP_Manny`: hidden UEFN sim mesh, visible SKM_Manny via `ABP_GenericRetarget` + `RTG_UEFN_to_UE5_Mannequin` | `rig=dual`, components built in code at spawn (`BuildDualRig`) | P2: components in `BP_TheatreCharacter` (lead) + the C++ wiring the spike proved (tag, attach, tick prerequisite) |
| The ABP must see MovementMode=**Traversing** while a montage owns the root; OnGround keeps foot placement + the world-Z damper on, and the body lags ~60 cm | `abpforce=mode`, a `SetNativeFunc` wrapper on BlueprintUpdateAnimation | P1: a C++ state seam on `ATheatreCharacterProxy` + `BP_TheatreCharacter::Get_PropertiesForAnimation` reading it (lead) |
| Bake/read-back must capture the VISIBLE Manny (161 joints, identical to the stage skeleton) | the spike's P7 capture switch | P3: baker + read-back capture from the visible mesh |
| The vault hands back airborne (pos 1.3194, root +65.6 cm) because GASP's `BP_NotifyState_MontageBlendOut` ("Force Blend Out") stops it; GASP's Mover would then fall; we snap | none (open) | P4: the consumer owns the descent |
| The engine truncates the PrecomputedWarp frame count | `turnpos=` workaround | **DONE**: THEATRE EDIT `RootMotionModifier_PrecomputedWarp.cpp:192`, `FMath::RoundToInt` |

## 1. Slices (in order). Each is build + lead-verified before the next

### P0 — Engine rounding fix (DONE by Claude 2026-10-09; the lead builds)
- `Engine/Plugins/Animation/MotionWarping/Source/MotionWarping/Private/RootMotionModifier_PrecomputedWarp.cpp:192`:
  `int NumFrames = 1 + FMath::RoundToInt((RoundedEndTime - ActualStartTime) / SamplingFrameTime);`, marked THEATRE EDIT.
- **Verify:** the S1 standing entry WITHOUT `turnpos=` (i.e. at pos 2.0972) now passes S1-P3 (it was 2.92 deg).
- **Follow-up in the spike:** the `PW-FRAME (predicted)` line still models truncation. Update it to model rounding, or
  it will report false drops.
- Engine-upgrade note: one more THEATRE EDIT to carry, next to the `USDStageActor` one.

### P1 — Pawn traversal state (C++ seam: Claude; Blueprint: lead)
- **C++ (`Source/Theatre/Public|Private/Actors/TheatreCharacterProxy.*`):** a small, thread-safe state block the
  locomotion ABP reads.
  - `MovementModeOverride` (none | Traversing).
  - `Velocity` (the applied root-motion velocity while a montage owns the root; else the driver's planar velocity, as
    today).
  - `GroundLocation` (a live ground trace via `TheatreGround::TraceStageGround` while a montage owns the root; else the
    driver's).
  - `bIsPlayingRootMotion`.
  - Owner = the montage consumer (the session's MONTAGE mode; in the spike, the harness). Set on montage take-over,
    cleared at RECLAIM and on every exit path.
  - BlueprintPure getters, game-thread written; the ABP's thread-safe update reads a copy made in the pawn's
    Get_PropertiesForAnimation, so no worker-thread race.
  - **No fingerprint impact** unless a constant is added. Keep it constant-free, or put it in the fingerprint
    deliberately.
- **Blueprint (`TheatreLocomotion/Blueprints/BP_TheatreCharacter`, LEAD).** In `Get_PropertiesForAnimation`:
  - MovementMode = override if set, else OnGround (today's hard-code);
  - Velocity, GroundLocation, `IsPlayingRootMotion` from the new getters.
  - Exact pins: Claude writes a pin-by-pin list from the BP's name table before the lead opens it.
- **Verify:** spike vault `rig=dual` with NO `abpforce` = the S1-V-mode numbers (S1V-P2 >= -2 cm; the gates read
  false during the montage, true after). Bench + approach S1 unchanged (P1-P9). **The GenAnim baseline bake stays
  byte-identical**: the override is never set outside montages, and the baseline take has none.
- Then remove `abpforce` (`mode` / `all` / switches) and the `SetNativeFunc` wrapper from the spike.

### P2 — Permanent dual-mesh proxy (BP: lead; C++ wiring: Claude)
- **Blueprint (`BP_TheatreCharacter`, LEAD):**
  - the existing `SkelComp` becomes SKM_UEFN_Mannequin, hidden, `VisibilityBasedAnimTickOption =
    AlwaysTickPoseAndRefreshBones`, anim class SandboxCharacter_Mover_ABP (unchanged);
  - add a child SkeletalMeshComponent `VisibleManny`: SKM_Manny (NOT `_Simple`: the stage skeleton needs the
    correctives, 161 joints), anim class `ABP_GenericRetarget`, attached to SkelComp at identity, with the retarget
    tag GASP uses (Claude supplies the exact tag string from `BuildDualRig`).
- **C++:** the tick prerequisite VisibleManny -> SkelComp, added at BeginPlay/spawn (GASP does it in BP_Manny's
  BeginPlay; we do it in C++ so it can't be missed). Add a step-0 "is retargeting" probe as a warning (port
  `ProbeDualRig`).
  - Audit every C++ site that assumes "the proxy's skeletal mesh" (`TheatreTrajectoryPredictor.cpp:40` takes the
    FIRST skeletal mesh), the baker, read-back, foot/feet probes, P0b's stop-height check, and the nav driver. Each
    picks SIM or VISIBLE explicitly. Claude produces this audit as a table before editing.
- **Verify:** spike `rig=direct` on the new BP must then reproduce the `rig=dual` numbers (so `rig=dual` can be
  deleted). Fingers clean.

### P3 — Bake and read-back capture the visible Manny (Claude)
- `UTheatreGenAnimBaker` capture + `TheatreGenAnimBakeCommon` read-back read the VISIBLE mesh. Joint order already
  matches the stage (RIG STAGE MATCH: 161 identical).
- **The fingerprint changes on purpose** (rig identity enters it: the retargeter asset + both mesh paths), so every
  existing take shows SOLVER_DRIFT. Expected; the takes are throwaway (the lead's ruling on current characters).
- **Verify:** a GenAnim bake on the baseline take: READBACK PASS, determinism 0, no finger artifacts in the cache.

### P4 — Vault landing: the consumer owns the descent (Claude)
- Today: GASP's `BP_NotifyState_MontageBlendOut` (condition "Force Blend Out", 0.2 s, window from 1.3141) stops the
  vault while the root is +65.6 cm; in GASP the Mover's falling mode then lands it. We have no falling mode, so the
  driver ground-snaps (12.5 cm/step).
- Fix: when a montage that owns the root is stopped early while the root is above the stage ground (a trace), keep
  MONTAGE mode. Continue applying the clip's OWN root track (kinematic extraction from the asset, past the stop
  point) until the root is within a small threshold of the ground. Then RECLAIM with the normal crossfade.
  - If the clip's root track never comes down to the ground (no landing authored), fall back to a ballistic descent
    (g = 980 cm/s²) from the current vertical velocity.
  - Log which path ran.
- **Verify:** vault S1V-P3 landing line: the root Z at RECLAIM is within 2 cm of the floor and the max dZ/step after
  RECLAIM is < 2 cm (it was 12.5). Visually a landing, not a snap.

### P5 — Re-record the baseline, then resume B2 (lead runs; Claude diffs)
- After P1-P4: run the doc 76 §5.3 block twice (two launches) on the baseline take, then once more with the
  STOP/hold/turn take.
- Those become the new byte-identical B2 gate. Then B2 S3 (clock lift) proceeds.
- The baseline is recorded ONCE, at the end. No intermediate re-records.
- **Add a POSE gate** (finding 2026-10-09):
  - The root CSV is byte-identical across bakes, but the baked joint pose is not. Pre-P1 bakes differed by up to
    0.063 deg / 0.023 cm, and P1 moved it by 0.35 deg (calf_l) without changing the root.
  - P5 records the pose floor from the two-launch pair: a cache-vs-cache max rotation/translation over all joints and
    samples, scripted with pxr.
  - B2 S3+ must stay within that floor, not just keep the root byte-identical.

## 2. Gates carried forward
- **G-S1V:** PASSED on P1-P4 under `mode` (2026-10-09). Rerun S1V-P5 (read-back, `p7slot=/world/sc_02/chr/paler_1`)
  after P1, folded into P1's verify run.
- **Spikes still ahead:** SP2 ragdoll (S2-P5 amended R71-3b; get-up = GASP pose-search pick) after P4. SP3 MMI needs a
  BP child, which P1/P2 make easier, since MMI reads the same pawn interface.

## 3. Risks
- **Blueprint edits are the lead's, and a mismatch is silent.** The pawn could still report OnGround if a pin isn't
  rewired. P1's verify (gates logged false during the montage) catches it.
- **The dual mesh doubles skeletal evaluation per proxy.** Fine for the offline bake; watch interactive preview cost
  with many characters.
- **The fingerprint change in P3 stales every take**, accepted. Do P3 in one build so the drift happens once.
- **P4's descent changes vault timing.** The montage hold extends past pos 1.3194, so downstream marks shift by the
  descent time. Log it.
