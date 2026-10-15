# CHECKPOINT 2026-10-09 — montage spikes: S1 passed, vault root-caused — RESUME HERE

## LATEST-3 (2026-10-10 evening) — supersedes LATEST-2
- DONE + verified: P2, P3, P4 (77c BP live), the tick-order fix (root CSV unchanged), and **P5**.
  - New baseline: root md5 5ec6733d.
  - Pose floor 0.047 deg / 0 cm across two launches.
  - B2 gate: root byte-identical + pose <= 0.10 deg.
- **G-S1C climb CLOSED.**
  - The 1 m mantle and the 2.5 m `high_walk` both pass S1C-P1..P3; the high climb also passes P4 (0.000000) and P5 (0.0080 cm).
  - The climb box is attached to the stage actor so it counts as ground.
  - Open: CLIMB TOP ignores GASP's BlendOut early stop (needs a long box + x1 at 1000 cm), held per the lead.
- **SP2 ragdoll BLOCKED, the lead said "don't change code".**
  - Editor-world physics dt is 0 (confirmed). The manual solver stepping gives the RIGHT dt and sane bodies.
  - But the rendered pose swings away from the bodies (pelvis bone vs body gap up to 200 cm). noanim didn't fix it.
  - Next instrument: the SIM component's world transform per step. Decision ahead: engine edit vs a non-editor world.
- **Proposed, awaiting the lead:** the "climb over" falling seam (Falling mode + ballistic drop + a lead BP edit), designed
  together with the ragdoll get-up's Ragdoll mode.
- **NEXT:** B2 S3 (clock lift).

## LATEST-2 (2026-10-10) — superseded by LATEST-3
- **P2-C++ + P4 BUILT + VERIFIED.**
  - Vault landing: root 0.000 cm off the floor at RECLAIM, 0.000 dZ/step afterwards. The descent runs 13 steps, which
    shifts downstream marks by +0.18 s.
  - Determinism 0. Read-back 0.0081 cm. The bench passes.
  - Baseline CSV byte-identical (md5 5ec6733d).
- **Split-build decision (Claude):** the lead's 77c BP edit is HELD.
  - Reason: P2 found that the fingerprint's `mesh=` reads the CDO sim mesh, so the BP edit alone would drift every
    take, and bakes made in between would capture UEFN.
  - The BP edit, P3 and the spike cleanup land as ONE build.
- **Running (2026-10-10):** a P3 agent (baker/read-back capture the visible mesh, rig identity in the fingerprint) and a
  spike-cleanup agent (remove abpforce + rig=dual, key on proxy HasDualRig, PW-FRAME rounding), on disjoint files.
- **Then:** the lead does the 77c BP edit + one build -> verify -> P5 baseline + pose floor -> B2 S3.

## LATEST (end of 2026-10-09) — superseded by LATEST-2
- **Build plan:** `.crew/design/77-build-plan-montage-production.md` (P0-P5). The lead approved it, including the vault
  landing fix and the engine fix.
- **P0 DONE + verified:** THEATRE EDIT at `RootMotionModifier_PrecomputedWarp.cpp` (~:196), `1 + FMath::RoundToInt(...)`.
  The standing sit at pos 2.0972 passes at 0.62 deg (was 2.92).
- **P1 DONE + verified:**
  - The C++ seam on `ATheatreCharacterProxy`: `IsTraversing`, `GetAnimVelocity`, `GetAnimGroundLocation`,
    `GetIsPlayingRootMotion`, plus `Set/ClearAnimStateOverride`.
  - The lead rewired `BP_TheatreCharacter::Get_PropertiesForAnimation` per `.crew/design/77a-...`.
  - The spike uses `pawnstate=seam`. ABP read-back: 0 mismatches.
  - **G-S1V PASSED on all five** (P2 +8.1 cm, P5 read-back 0.0073 cm). The bench passes.
  - The baseline root CSV stays byte-identical.
- **Finding:** the baked POSE isn't bit-stable across bakes even pre-P1 (<= 0.063 deg / 0.023 cm). P1's bake moved it
  0.35 deg (calf_l), unexplained, deferred. Doc 77 P5 now adds a pose gate next to the root CSV.
- **NEXT (proposed, awaiting the lead's go):** P2 (the permanent dual-mesh proxy: C++ tick prereq + step-0 probe +
  a "which mesh" audit table + the lead's BP steps) and P4 (vault landing: the consumer owns the descent after the
  early "Force Blend Out" at pos 1.3194, root +65.6 cm), in parallel. Then P3 (bake/read-back capture the visible
  Manny; the fingerprint changes once) and P5 (re-record the baseline + pose floor), then B2 S3.
- Spike cleanup is still pending after P2: remove `abpforce` + the `SetNativeFunc` wrapper + `rig=dual` (once the BP
  is permanent).
- Other open items: SP2 ragdoll / SP3 MMI after P4; the cam_<scope> agent refusals are unconfirmed; the C++ LoadShot
  fix for the tester's camera take; plugin + theatre_py must ship together; F-S0b is deferred until after B2.

Supersedes CHECKPOINT-2026-10-08-baseline-B2-spikes.md as the resume point. The authoritative detail is in
`.crew/RUN-STATE-directed-blocking.md`, entries "SP1b RUN" through "S1-V-damper RUN". Harness:
`Source/Theatre/Private/Blocking/TheatreMontageSpike.{h,cpp}` (command `Theatre.GenAnim.MontageSpike`). CSVs are in
`Engine/Source/Programs/TheatreEditor/Saved/TheatreGenAnim/spike/`.

## Closed today
- **G-S1 PASSED** (bench sit, approach entry), on numbers plus the lead's visual.
  - The clip numbers: hand-off 395.65 cm, walk-in 165 cm/s.
  - Crossfade chaining removed the blink.
  - P7 read-back passes on `/world/sc_02/chr/paler_1`, a second Manny the lead added, with restore.
  - The standing entry passes at turnpos=2.125.
- **Baseline still holds** with paler_1 on the stage: `bake-20261009-145051.csv` is byte-identical to
  `bake-20261008-140936.csv`.
- **Agent bridge outage fixed and lead-verified.** `TheatreAgentBridge.cpp:51` now evaluates
  `__import__('scripts.theatre_dispatch', fromlist=[...]).theatre_dispatch_agent('<b64>')`; the bare name raised
  NameError on every /exec call.
- **Engine rounding bug confirmed:** `RootMotionModifier_PrecomputedWarp.cpp:192`,
  `int NumFrames = 1 + (End-Start)/dt`, truncates, so the warp loses its last 1/30 s frame. **The lead's call is still
  open:** a one-line THEATRE engine fix (Claude recommends) or snapping our start times.

## Vault (S1-V): the chain of root causes
1. The proxy ran SKM_Manny directly on SandboxCharacter_Mover_ABP, so `attach` was missing and the warp put the ROOT
   on the ledge.
2. The real fix is GASP's own architecture. `rig=dual`: a hidden UEFN mesh runs the sim, and the visible SKM_Manny
   follows through `ABP_GenericRetarget` + `RTG_UEFN_to_UE5_Mannequin`, with the bake capturing Manny.
   - The hands plant; the fingers are clean; read-back passes on the 161-joint stage skeleton; determinism is
     identical including the visible pelvis/hands.
   - The lead's "switch everything to UEFN" and "add attach to Manny" ideas are superseded.
3. The legs still went through and the body peaked late. The pose matches the clip; the body height lags the root
   like a spring. Offset Root Bone is ruled out.
   - **`abpforce=all` (foot placement + world-Z damper + pinning forced off during montages) FIXES IT visually**
     (lead: "ding ding ding").
   - The per-switch split is contradictory (nodamper: lag 0 but P2 -41; nofoot: lag -60 but P2 -3.7), so the
     root-lag metric is suspect.
   - Wiring: the damper is on in MovementMode OnGround/Sliding; pinning is on when OnGround AND moving.
     `BP_TheatreCharacter` hard-codes OnGround; GASP's pawn reports Traversing during traversal.

## RESUME AT (waiting on the lead's go)
- **Next slice:** the confirming run. Force ONLY the ABP's MovementMode to GASP's traversal value during montages,
  with the bench seat-box/P3 fix bundled in. The bench warp now finds `attach` (the seat point); the box and P3 still
  assume root=target, which accounts for the 42 cm.
- If that run matches `all`, the production fix is:
  - a C++ seam on `ATheatreCharacterProxy`: mode, velocity, ground location, IsPlayingRootMotion;
  - a `BP_TheatreCharacter` rewire (a LEAD content edit), so Get_PropertiesForAnimation reads it;
  - then the permanent dual-mesh proxy, a BP change plus the baker capturing the visible mesh;
  - then re-record the S0 baseline, because the baked poses change.
- Open smalls:
  - the leading toe clips by 7 cm with `all` (the clip was authored for a 1 m wall, ours is 90);
  - the vault hands back airborne at pos 1.3194 (the MontageBlendOut notify reads pawn state, so it may change with
    the mode fix).
- After G-S1V: SP2 ragdoll -> G-S2, SP3 MMI, then B2 S3 (clock lift).
- Other open lead items:
  - the agent-side cam_<scope> refusals are unconfirmed;
  - the C++ LoadShot fix for the tester's camera take;
  - plugin + theatre_py must ship together (`utils/scene_camera.py`);
  - F-S0b (STOP +43 frames) is deferred until after B2.
