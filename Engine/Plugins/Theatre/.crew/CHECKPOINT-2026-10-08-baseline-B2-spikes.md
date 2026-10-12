# CHECKPOINT 2026-10-08 — directed blocking: baseline recorded, B2 S1+S2 passed, SP1 next — RESUME HERE

Supersedes CHECKPOINT-2026-10-07-directed-blocking-design-complete.md as the resume point. Detailed log is
`.crew/RUN-STATE-directed-blocking.md`, which is authoritative. Design docs 65-76; ADRs 67-70 RATIFIED.

## END OF DAY 2026-10-08 — RESUME HERE (supersedes "Where we are" below)
- **SP1 was built and run** (`Blocking/TheatreMontageSpike.{h,cpp}`, command `Theatre.GenAnim.MontageSpike`). The CSVs
  are in `Saved/TheatreGenAnim/spike/montagespike-*-20261008-1643..1646*.csv`.
  - The core mechanism PASSES, live and kinematic: P1, P2 (0.0000 / 0.0011 cm), P3 (0.11 cm), P5, P6 (0.000000 cm),
    P8.
  - Warping without CMC/Mover works through a Theatre `UMotionWarpingBaseAdapter` subclass.
  - Root motion is consumed in `OnWorldPostActorTick`.
- **Two defects (lead saw them, Claude root-caused them; detail in the ledger "SP1 BUILT + RUN 1"):**
  1. Walk-in-place before the sit. `into_F_Rfoot` is a walk-in clip (393 cm to the warp end at pos 3.1, ~165 cm/s).
     The doc 71 setup stopped first, and that's also why P4 FAILs.
  2. A get-up "blink": the idle montage started only at into's natural end, with mismatched blends, so the slot
     weight dipped to 0.709 and the pelvis rose +4 cm.
- **PENDING LEAD GO: SP1b** (same spike files):
  1. an approach entry (trigger while walking, distance/speed read from the clip's root track);
  2. a standing entry (start at the turn, ~pos 2.1);
  3. crossfaded montage chaining, with a new slot-weight >= 0.99 check;
  4. P7 via an exposed ReadbackSpike cache-write entry.
  Then the lead reruns S1 and G-S1 is decided.
- **Design consequences to write into doc 66 E4 once G-S1 passes (proposal, NOT ruled):**
  - a sitOn leg doesn't stop at the mark; it hands off into the montage at a distance read from the clip;
  - the session's montage sequencer always crossfades.
- After G-S1: S1-V, SP2 -> G-S2, SP3, and B2 S3, as below.

## Where we are (as of mid-day)
- **NEXT: SP1** (Opus, the S1 montage root-motion spike harness), started 2026-10-08. Then the lead runs it (gate G-S1).
- After G-S1:
  - S1-V (vault, new row R71-3a);
  - SP2 (ragdoll, S2-P5 amended R71-3b) -> G-S2;
  - SP3 (pure MMI, needs a lead-approved BP-child content change) -> G-S3;
  - **B2 S3** (lift clock/cancel/undo into the session) resumes only AFTER G-S1, because S1 decides how root motion
    is consumed inside the fixed step.
- Known solver defect, deferred until B2's gate is done: **F-S0b**. A STOP with hold+turn runs +43 frames late; the
  standing action takes 2.9 s instead of 1.0 s.

## Verified today (lead builds 1-5, all PASS)
- P0a ground fix + U1a/U1b timeline-bar extraction (earlier).
- **S0 baseline:** two launches give byte-identical CSVs (noise floor 0).
  - **S0b baseline CSV = `Engine/Source/Programs/TheatreEditor/Saved/TheatreGenAnim/bake/bake-20261008-140936.csv`.**
  - Take `/world/sc_02/takes/scaler_1/genAnim_9d16accf`, shot sc_02/sh001: START, 2 PASS, STOP m004 (hold 1 s,
    turn +90), GOAL m005 with a run leg.
  - **B2 gate = byte-identical CSV + fingerprint equality.**
- **P0b:** STOP/GOAL root-height warning (1 cm, test hook `Theatre.GenAnim.Bake.StopHeightDiagOffsetCm`, inert via
  "Diag").
- **B2 S1:** moved into `Blocking/TheatreShotSimCommon.{h,cpp}` (constants, Say, log category, fingerprint). A
  `solver fingerprint:` log line was added.
- **B2 S2:** empty `UTheatreShotSimSession` editor subsystem (`Blocking/TheatreShotSimSession.{h,cpp}`), with
  InitializeDependency from the baker.
- **S3 risks to carry:**
  - shutdown order is not guaranteed, so the session restores the clock and unbinds by itself;
  - the render child creates both subsystems.
- **cam_<scope> lockdown (lead: "truly unselectable"):**
  - `TheatreSceneCamera::IsProtectedPrimPath`;
  - `TheatreEditor/Private/TheatreSceneCameraSelectionGuard.*`: bSelectable=false on the regenerated camera
    components + a deselect backstop;
  - outliner/VM filters;
  - store structural ops + the legacy Delete refuse it;
  - the camera console refuses it;
  - `/exec` now goes through `theatre_dispatch_agent` -> `theatre_py/python/utils/scene_camera.py` (shared with the
    MCP guard).
  - Lead ruling: only the shot->scene-clip bake writes cam_<scope>; scene-mode view-through is read-only (verified).

## theatre_py (outside this track, same day)
- Clip trim: the scene clip stores only [1001, shot_end]; takes keep pre/post-roll (`stagelib/_clip_trim.py`).
  Coverage gaps hold + warn (lead ruling).
- Root cause of the tester's camera-take bug is in C++ (TheatreTimeline::LoadShot doesn't reset
  LastEvaluatedTimeCode), handed to the lead.

## Lead rulings today
- Talk moments are timing-only for v1.
- The pre-roll trim lives in the clip, not the take.
- Coverage gap = warn + hold.
- cam_<scope> unselectable everywhere; only the bake writes it.
- R71-3a: add the S1-V vault row.
- R71-3b: S2-P5 passes when it matches GASP's pose-search get-up.
- Go SP1.
- floor_1 in sc_02 was deleted deliberately by the lead (via an agent). The ground is now Z=15.

## Open / waiting on lead
- QA of the agent-side cam_<scope> refusals (steps 7-9) is unconfirmed.
- Launcher env: NO_PROXY + HTTP(S)_PROXY mirroring; THEATRE_BLOCKOUT_KIT_DIR.
- A6 is blocked on W0 goldens.
- Remaining OQs in the ledger: OQ4-7, OQ10, OQ12-15.
