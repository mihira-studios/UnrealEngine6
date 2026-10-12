# RUN-STATE: directed blocking + Route take + Blocking mode

Ledger for the track documented in `.crew/design/65` (brief), `66` (architecture, rev 4), ADRs `67-70` (ratified 2026-10-07, amendments win), `71` (spikes), `72` (camera spec, lead implements), `73/74` (lead rulings), `75` (build plan). Updated 2026-10-08. No code has been written on this track. A fresh agent can continue from this file plus doc 75.

>>> RESUME HERE <<<
0. **(2026-10-09) S1-V built, waiting on the lead's build + the 6-run block** (see "S1-V BUILT" in the status list).
1. **Waiting on the lead: G-S0D** (run the instrumented ground-probe diagnostic; the verified command block is doc 75 section 2.1). Nothing that needs the ground fix starts before it reports.
2. **Slices that can start NOW** (no spike dependency): A1-A5, A7 (python-engineer), W0, U1a, SP-R (read-only research), M1 (measurement scripts), SP4. Next is whichever the lead picks; recommended first spawn: A1 (sonnet) and SP-R (sonnet) in parallel.
3. **Once S0-D has run:** P0a (sonnet), then B1 (read-only research).
4. **Open lead decisions before the relevant slice:** Q17 (rename_prim scope), OQ3 (is `.crew/RUN-STATE.md` GenAnim Phase F superseded?), OQ8 (add `Diag` to the baker's inert-CVar list so the S0-D CVar stops perturbing `solverFingerprint`). Full list below.

## Rules (from doc 75 section 1)
- Agents never build or compile; the lead builds, runs and visually QAs every slice. Each slice handback ends with a COMPLETE pasteable command block (all CVars, never deltas).
- code-reviewer is OFF for a slice until the lead has built and tested it; reviewers report to the orchestrator who triages; reviewers never implement.
- Checkpoint reviews (opus): CR1 after Phase A, CR2 after the B gate, CR3 after the C gate and BEFORE any deletion, CR4 after E4 + F1 + F2b, CR5 final.
- This ledger is rewritten after every completed slice (status, last-known-good build per the lead, gate outcomes, carried tickets). The Stop-hook gate watches `.crew/RUN-STATE.md` (GenAnim Phase F, rows F2/F3/F-gate read NOT STARTED, possibly stale), not this file: enforced by discipline.
- One slice = one medium agent run. Investigation = a READ-ONLY sonnet research pass first, then an implementation slice. Never combine open research and implementation.
- Every spawn states its model. Worker prompts inline the spec excerpt; never "go read doc X".
- Python slices run their own pytest (usd-core mocks, `.crew/design/53-mock-usd/`) and ruff in `C:\dev\python\theatre_py`; not a build. `theatre_tools.json` is regenerated deliberately at phase end.
- sq01 (bb3) is off-limits; cor sc_01 is the test stage. No agent writes under `C:\projects\` or `T:`.
- Do not clobber uncommitted work: `Source/Theatre/{Public,Private}/Components/TheatreNavDriverComponent.*` (S0-D instrumentation), `Content/Python/scripts/theatre_tools.json`, `Source/TheatreRender/Private/Child/TheatreRenderDataSource.cpp`.
- Nothing depending on montage hand-off, ragdoll or coupled MMI starts before its spike passes; a spike failure that changes a ruling (S2-P1, S3-P1) is escalated to the lead.
- Never invent lead rulings or quotes.

## Status table
Last-known-good build (per the lead): none recorded.

| Item | Status | Notes |
|---|---|---|
| STEP1 fold 66 | DONE (2026-10-08) | doc 66 rev 4; amendments R67-1, R67-2, R68-1, R68-2, R69-1, R69-2, C69-1, R70-1, C70-1 folded; Q17 added |
| STEP2 doc 75 | DONE (2026-10-08) | `.crew/design/75-build-plan-directed-blocking.md` |
| G-S0D | WAITING ON LEAD | instrumented (CVar `Theatre.Nav.GroundProbeDiag`); command block in doc 75 s2.1 |
| G-S1, G-S2, G-S3, G-S4, G-M | NOT STARTED | |
| SP-R, SP1, SP2, SP3, SP4, M1 | NOT STARTED | SP3/SP4 need lead-approved content changes |
| P0a, P0b | NOT STARTED | after G-S0D |
| A1, A2, A3, A4, A5, A6, A7, A8 | NOT STARTED | A6 blocked on W0; A gate then CR1 |
| W0 | NOT STARTED | must precede Waypoint deletion |
| U1a, U1b (U1-G gate) | NOT STARTED | |
| B1, B2, B3 (B gate, CR2) | NOT STARTED | after P0 |
| C1-C7 (C gate, CR3) | NOT STARTED | after A2-A5, B gate, U1-G |
| D1, D2 (D gate) | NOT STARTED | |
| E1-E4 (E gate) | NOT STARTED | E4 needs G-S1 |
| F1, F2a, F2b, F3, F4 (F gate, CR4) | NOT STARTED | |
| G1, G2, G3 (G gate) | NOT STARTED | needs doc 72 |
| H1, H2 (H gate) | NOT STARTED | |
| X1, X2, X3, X4 | NOT STARTED | strictly after their preconditions (doc 75 s4) |
| QA authoring | NOT STARTED | |
| CR1-CR5 | NOT STARTED | |

## Lead rulings 2026-10-08 (detail in doc 75 §7a)
- Q17: no rename_prim in this track; A7 unwired; renames -> loud ORPHANED + a "re-point to prim…" repair action.
- OQ2: GenAnim spike harness DEPRECATED, NOT deleted.
- OQ3: old `.crew/RUN-STATE.md` archived to `.crew/archive/RUN-STATE-genanim-phaseF-archived-2026-10-08.md`.
- OQ8: FIXED (Claude): `Diag` added to the baker's inert CVar list. Code changed on this track so far: the S0-D
  instrumentation (`TheatreNavDriverComponent.{h,cpp}`) + the inert-list line (`TheatreGenAnimBaker.cpp`).
  UNBUILT; the lead builds.
- OQ9: F2a ahead of the spikes accepted.
- OQ11: doc 72 runs in parallel (the lead, Python); only G waits.
- OQ5: RULED option A: a strict `PickSurface` sibling of `GetDropWorldLocation` (launcher + interface).
- 2026-10-08: the lead said start A1-A5 and U1a. A1 and U1a dispatched in parallel; A2 -> A3/A4 -> A5 follow in order.
- **A1 DONE (green):** `python/utils/_route_core.py` (save_layer, find_shadow, assert_no_shadow, reference_items,
  ensure_reference_arc; error class and container are parameters; lazy pxr); `_gen_anim.py` re-exports with the same
  signatures. GenAnim tests 67/67 before and after; ruff clean. Test cmd (from C:\dev\python):
  `python -m pytest theatre_py/tests/<file> -q -p no:cacheprovider` (Python 3.13 has pxr).
- **Decision (Claude, 2026-10-08):** `_route_core.save_layer` delegates the write to `utils/layer_save.save_layer`
  (retries Windows temp-file rename "Access is denied"); GenAnim gets the retry too. Assigned to A2.
- **U1a DONE, UNBUILT:** the 3 bar headers moved to `TheatreCameraConsole/Public/Widgets/` and exported. New args:
  CrumbPrimPath (renamed from CameraPrimPath; only one construction site, the viewfinder, verified), Rows (stored),
  AddTakeClass + bIsCamera (wired), bTransportLocked (wired, falls back to the camera/VCam statics), PrePostRoll
  (stored), SaveEnabled (wired), structs FTheatreTimelineBarRow/Decoration. Build.cs public deps + CoreUObject, Slate,
  SlateCore. **Awaiting the lead's build + U1-G.**
- **PickSurface DONE by Claude, UNBUILT:** `ITheatreViewportService::PickSurface` (virtual, default false) +
  launcher `FTheatreViewportService::PickSurface` (`TheatreViewportService.{h,cpp}`): same deprojection as
  GetDropWorldLocation, then a Visibility-CHANNEL complex trace (skips ECR_Ignore handles), false on miss.
  GetDropWorldLocation untouched.
- **A2 DONE (green, re-verified by Claude: 143 passed):**
  - New: `_route_paths.py`, `animlib/_route_take.py`, `stagelib/ensure_route_arcs.py`, `tests/test_route_take.py`.
  - New atomics: create_route_take, add/set/remove_route_mark, reorder_route_marks, ensure_route_arcs.
  - `layer_save.save_layer` now returns Save()'s bool.
  - Still borrows `resolve_kit_manny_dir`/`kit_manny_joints` from `_gen_anim` (re-home per C70-1).
  - Mark atomics on a skinned prim need `THEATRE_BLOCKOUT_KIT_DIR`.
- **A3 DONE (green, re-verified by Claude: 182 passed across 4 files):**
  - New: `animlib/_route_beats.py` + 8 atomics (add/set/remove/reorder route beats and events),
    `tests/test_route_beats_events.py`.
  - Chip helpers for A4: `add_moment_chip`, `remove_moment_chip`.
  - Fix (Claude's brief error): `elastic` is allowed on ANY beat; only `untilShotEnd` is final-beat-of-GOAL.
  - Rules: beats/events refused on Prop/Camera; sitOn needs place_ref+slot; directions must be horizontal (refused,
    never projected); obstacle_path is checked for shape only.
- **A4 RUNNING** (sonnet).
- **BUILD 2026-10-08 (lead): SUCCEEDED** with U1a + PickSurface (launcher + interface) + the S0-D instrumentation +
  the baker `Diag` inert entry. The lead fixed one C4458 (a local `Rows` shadowing the new member in
  SCameraConsoleTimelineBar.cpp:321 -> `TakeRows`). **U1-G PASSED (lead): "camera mode looks unchanged".** U1b is
  now unblocked.
- **S0-D RUN (lead, 2026-10-08): MECHANISM CONFIRMED -> gate G-S0D PASSED** (unblocks P0, B).
  - SETTLE of BP_TheatreCharacter_C_0/_1 hits TheatreGenAnimMarkHandle_3/_5 at hitZ 15.00 over a floor at 5.00 (start
    raised ~10 cm, then a drop when walking off); at the goal it hits MarkHandle_4 at 5.59 (the rise). The
    card-closed control run was not captured; not needed.
  - **Finding 1:** stage characters TheatreActor_0/_1 probe onto the bake proxy's Collider (BoxComponent): lifted to
    Z 35/180/185, then probeHit=no holding Z=185 (float during bake; likely a pop back down after; unverified).
  - **Finding 2 (diag bug, matters for P0a):** stageGroundZ=none everywhere. USD prims stream in as their OWN
    transient actors (floor_1/2/3) attached under AUsdStageActor, so `Cast<AUsdStageActor>(Hit.GetActor())` never
    matches. P0a's rule: stage ground = the attach chain reaches AUsdStageActor AND not a character actor
    (ATheatreActor / bake proxy) AND not an editor helper.
  - **Finding 3:** cor sc_01 has stacked floors (level Floor_0 at Z -0.5 under USD floors at 5.0; floor_1 at 9.5 near
    Y=622). Clean up before the 1 cm regression check runs there.
- **P0a DONE, UNBUILT:** `TheatreGround::IsStageGround` / `TraceStageGround` (new `Theatre/Public/TheatreGround.h` +
  `Private/TheatreGround.cpp`). Rule:
  - not ATheatreActor / ATheatreCharacterProxy / any APawn;
  - not IsEditorOnly / ATheatreNavMark;
  - the attach chain (<=64 levels) reaches AUsdStageActor.

  Verified by Claude against `USDGeomXformableTranslator.cpp:460-484,623` (spawned prim actors attach to the parent
  prim component -> the stage actor root). Nav driver probe + S0-D diag use it; the baker has no own traces
  (inherits). Mark + Waypoint handles -> NoCollision. Behaviour change: the stock level floor is no longer ground.
  The lead to verify: S0-D rerun + handle click-drag.
- **U1b DONE, UNBUILT:**
  - New `Public/Widgets/TheatreTimelineBarTypes.h` (row/decoration structs, MaxVisibleRows=4) and a
    `Private/Widgets/TheatreTimelineBarPaint.h` hatch painter.
  - Lanes gained PrePostRoll (+ Decorations on the clip lane).
  - Rows: 0-1 = today's exact path; >=2 = a scroll box.
  - The hatch swallows a press outside the shot range.
  - Decoration {FrameRange, Kind Moment|Beat|Wait, Label, ColourToken, bStale}.
  - "WhiteBrush" verified (StarshipCoreStyle.cpp:213).
  - The lead to build with P0a; check pixel-identical Camera mode.
- **A4 DONE (green, re-verified by Claude: 225 passed):**
  - New: `animlib/_direction*.py` cores; stagelib atoms create/move/delete_place, set_place_slots,
    ensure_direction_arc; animlib atoms for moments, exchanges and groups, plus repair_moment_links.
  - Place frame: x'=facing, y'=up×facing, z'=x'×y'. **The C++ validator MUST use the same frame.**
  - The loader must call BOTH ensure_route_arcs and ensure_direction_arc.
  - A stray-second-reference arc bug was caught and is now refused.
  - **OPEN (lead):** talk moments have no LINES in the ratified schema (only durationSeconds); see the chat.
- **A5 DONE (green, re-verified by Claude: 275 passed):**
  - New `_direction_kinds`, `_route_hash`, `_route_islands`, `_route_shot`, `_route_bake_records`; querylib
    list_route_takes, get_route_take, get_route_trajectory, get_shot_direction, list_direction_kinds; the registry
    `Content/Direction/direction_kinds.json`.
  - Decisions ACCEPTED BY CLAUDE (technical; recorded as Claude's):
    - props/cameras hash the PARENT frame (not their own, else STALE forever after activation);
    - turn-beat targets are dependencies;
    - dependency edges go to every take of the target prim;
    - islandBakeId is a fresh GUID per run;
    - a sit without a probed height = UNVERIFIED;
    - CAMERA_COUPLED is to become a refusal in C.
  - Carried to C:
    - the bake-record writer is non-dispatchable, so C needs a guarded entry (proposal: refuse unless the artifacts
      exist and match the plan hashes);
    - the mm_* alignment field is designed with S3.
  - C++ must:
    - pass the same probed/settings everywhere;
    - never recompute islandId;
    - refuse bakeable:false;
    - fold registry_hash into the solver fingerprint;
    - write artifacts -> record_island_bake -> activate.
- **A1-A5 COMPLETE.** Next Python: A7, A8 (A6 blocked on W0).
- **BUILD 2 (lead, 2026-10-08) SUCCEEDED** with P0a + U1b.
  - U1b: Camera mode UNCHANGED (pass).
  - P0a: the stage characters TheatreActor_0/_1 sit on floor_3, stageGroundZ=5.00, delta=+0.00cm (finding 1 fixed;
    no proxy-collider lift). The handle click-drag works (NoCollision OK, hit proxies confirmed).
  - **P0a PASSED** (Claude read TheatreEditor.log after the lead closed Theatre). A card-open bake at 05:05:14
    (`genAnim_9d16accf`, mark dragged 05:05:11, so handles were present):
    - Ground acquired at Z=5.00 (USD floor) at START; feet Z=5.00 for the whole walk (no drop/rise).
    - GOAL arrive 5.750s (pred 5.792, -1 frame), rest 0.08cm.
    - The two console bakes failed on input only: a character path, then `genanim_` lowercase (the prim is
      `genAnim_`).
    - Marks authored at Z 0/-0.5 on the stock floor vs USD floor at 5.0 (finding 3, harmless; suggest deleting the
      level Floor_0 in cor sc_01).
    - Theatre log: `Engine/Source/Programs/TheatreEditor/Saved/Logs/TheatreEditor.log`.
  - **Unblocked now:** P0b, B1. Python A7/A8 ready.
- **RULED (lead, 2026-10-08): talk moments stay TIMING-ONLY for v1.** Lines (text or audio) are deferred; no R68-3.
- **A8 DONE (Claude, offline):** ran `gen_theatre_api.generate()` with system Python 3.13 and
  THEATRE_PY_API=C:\dev\python. 179 tools before and after (the auto-regen at 10:27 had already caught up); all 36
  Route-track tools present. theatre_api.pyi regenerated too (not git-tracked).
- **A7 DONE:**
  - `animlib/_route_rename_rewrite.py`: `rewrite_prim_path_prefix(stage_path, shot, old_prefix, new_prefix,
    save=True)` returns the changes list; swapping the args undoes it.
  - It rewrites route primPath, obstaclePath, beat target (not `place:`), anchorPath, and moment/group member
    primPath, plus camera aimTarget/focusTarget (accepted by Claude: R69-2 says every stored path).
  - The bakes file is not rewritten (it goes stale).
  - Refuses up front: nested/identical/malformed prefixes, a time-sampled attr, a hard-state direction file.
  - A partial save failure is named, not rolled back.
  - UNWIRED (no rename_prim, per ruling).
- **B1 DONE:** `.crew/design/76-research-B1-baker-lift.md`.
  - The B gate "0.001 cm vs the old baker in-process" is IMPOSSIBLE after the lift. It needs a RECORDED pre-B2 CSV
    baseline + a measured cross-launch noise floor (S0, lead, no code; block in doc 76 §5.3).
  - The solver fingerprint is a public contract (must stay byte-identical).
  - `IsBaking()` / `GetActiveTakePath()` are load-bearing (10 callers; ActivateTake edit-lock pass-through).
  - Spikes only include `TheatreGenAnimBakeCommon.h`.
  - Lifted code must log via `LogTheatreGenAnimBake`.
- **Decisions (Claude, 2026-10-08):**
  - B2 keeps write/record/activate/verify in the GenAnim adapter (C re-homes them).
  - The fingerprint stays byte-identical.
  - **P0b is HELD until the lead records the S0 baseline** (P0b edits the baker file).
- **S0 RUN (lead, 2026-10-08 13:46 + 13:57, two launches) — NOISE FLOOR = 0.**
  - Take `/world/sc_02/takes/scaler_1/genAnim_9d16accf`: 5 marks, START, 3 PASS (corners 84/91/62 deg rounded),
    GOAL. Same sha256 080207e9…; state FRESH both runs, so no drift.
  - `bake-20261008-134641.csv` vs `bake-20261008-135716.csv` are BYTE-IDENTICAL: 1123 rows, every column diff 0.
  - In-process determinism PASS 0.0000 cm both runs. READBACK PASS both (max 0.0084 cm, root 0.0006 cm).
    GOALTIMING both measured 15.083 s / predicted 15.133 s / rest 0.09 cm.
  - Feet Z=15.00 throughout: the ground is now Z=15 because the lead deleted `prp/floor_1`
    (top Z=5) at 08:10, through an agent, on purpose. Not a regression.
  - Gate stands, and can be tightened to byte-identical (Claude's call, two-way door). The baseline files are the two
    CSVs above. Pre-roll is the legacy 0.5 s (36 steps); B2 must preserve it.
  - **GAP:** there is no STOP with hold + turn and no gait leg; every leg is walk auto at 200 cm/s. Hold dwell runs on
    the clock B2 lifts, so this baseline can't see a clock regression under a hold. **S0b (lead):** set m003 to STOP,
    hold 1 s, turn +90, then run the §5.3 block ONCE (cross-launch floor already proven 0). P0b stays held until
    S0b is recorded.
- **S0b RUN (lead, 2026-10-08 14:09) — RECORDED. P0b UNBLOCKED.**
  - m004 is now STOP (hold 1 s, turn +90) and leg 4 runs at 500 cm/s, so the hold, turn and gait paths are covered.
  - Baseline CSV is `bake-20261008-140936.csv` (1303 steps, sha256 bdb89909…).
  - The card bake `bake-20261008-140615.csv` (same hash, same launch) has identical solver columns. Its `b_feet_*`
    columns are empty because the card runs no determinism re-run.
  - In-process determinism PASS 0.0000 cm.
  - READBACK reported FAIL, but only on `time overridden 1`: something moved the stage time once mid-verify.
    VerifyTick re-set it, and all 435 frames were measured within gate (max 0.0084 cm, root 0.0014 cm, offset 0).
    So the read-back data is valid. Lead: hands off the timeline during verify.
  - **FINDING F-S0b (solver, NOT fixed; fixing it before B2 would move the baseline):** the STOP at m004 was
    reached by STALL at t=12.417, 5.1 cm short at 4.6 cm/s. Its standing action (authored 1.0 s = hold 0.252 +
    turn 0.748) didn't complete until t=15.333, 2.9 s instead of 1.0 s. Meanwhile "leg 4: run" was logged at
    t=12.875. Result: m004 is +43 frames late and GOAL is +43 frames late vs predicted (17.569 vs 15.778).
    Prediction and execution disagree on the standing turn. Queue it after B2's gate passes.
- **P0b PASSED (lead build 3, 2026-10-08 15:13/15:14):**
  - Offset 0: no height warnings. Offset 5: warnings on m004 STOP and m005 GOAL, both "feet Z 20.00 vs stage ground
    Z 15.00, delta +5.00cm", ground `canal_block__ground_0`.
  - Both CSVs (`bake-20261008-151307`, `-151438`) are BYTE-IDENTICAL to the S0b baseline `bake-20261008-140936.csv`.
  - READBACK PASS both runs.
  - The same build carries the cam_<scope> selection lock + write lockdown. Their QA is still pending from the lead.
- **B2 S1 PASSED (lead build 4, 2026-10-08 15:49):**
  - Moved into the new `Blocking/TheatreShotSimCommon.{h,cpp}`: the constants, `Say`, the log category and
    `ComputeSolverFingerprint`.
  - The `solver fingerprint:` log line is EQUAL to the stored Take.List fingerprint (1965 chars). The take stays FRESH.
  - `bake-20261008-155013.csv` is BYTE-IDENTICAL to the baseline.
  - Determinism 0.0000 cm. READBACK PASS.
  - The same build: cam_<scope> bSelectable=false fix. The lead confirmed it is "truly unselectable". Compile fix by
    Claude: GetSceneCameraPrimPath is private, so the path is formatted locally.
  - **NEXT: B2 S2** (empty UTheatreShotSimSession editor-subsystem shell).
- **B2 S2 PASSED (lead build 5, 2026-10-08 16:01):**
  - `Blocking/TheatreShotSimSession.{h,cpp}` added; the baker calls `InitializeDependency` at :421.
  - "shot-sim session: initialized" at startup. One object, `UnrealEdEngine_0:TheatreShotSimSession_0`.
  - The fingerprint is EQUAL to the stored one. `bake-20261008-160101.csv` is BYTE-IDENTICAL to the baseline.
    Determinism 0.0000 cm. READBACK PASS.
  - S3 brief MUST carry these risks:
    - shutdown order is not guaranteed: the session restores the clock and unbinds by itself, and the baker's cancel
      must not assume the session exists;
    - the render child creates both subsystems, so their startup must stay inert.
- **RE-SEQUENCED (Claude, 2026-10-08):**
  - Run SP-R, then SP1 (S1 montage spike), BEFORE B2 S3. S3 lifts the fixed-step clock, and how root motion is
    consumed inside it is S1's kill shot.
  - Gap found: S1 tests into-sit, not vault. Vault (H gate) likely needs its own spike row; SP-R is answering this.
- **SP-R DONE (read-only; 2026-10-08).** The GASP content lives in the `TheatreLocomotion` plugin; the engine is 5.8.
  - **Proxy has NO UMoverComponent** (`TheatreCharacterProxy.cpp:16-72`): Collider, NavDriver, PathFollowing,
    SkelComp, MotionWarping. So GASP's Mover montage path can't run (`PlayMoverMontage` ->
    `FLayeredMove_AnimRootMotion` needs a MoverComponent). **The root-motion consumer is ours to write.** No consumer
    exists in Source/ (confirmed). `UMotionWarpingUtilities::ExtractRootMotionFromAnimation` is public, so the
    kinematic path is feasible.
  - The ABP has ONE slot, `DefaultSlot` (full body; the traversal montages inject there). No upper-body slot, which
    hits S4.
  - S1 bench montages exist (`M_interaction_bench_{into_F_Rfoot,idle_loop,out_to_stand}_Montage`). into_F has
    MotionWarping (PrecomputedWarp); the warp-target NAME isn't recoverable from tables.
  - **Vault does NOT generalise from S1:**
    - Runs through `AC_TraversalLogic` + chooser `CHT_TraversalMontages_Mover` + ledge capsule traces + SkewWarp to
      FrontLedge/BackLedge/BackFloor.
    - The Mover variant needs a MoverComponent.
    - Proposed: new spike row **S1-V**.
  - **Get-up is pose-search-chosen, not orientation-ruled:** `CHT_GetUpMontages` + PSD_GetUp (PSS_Ragdoll). So doc
    71 S2-P5's "R-a..R-d by orientation" criterion needs amending. Ragdoll uses PhysicsControl; the proxy has none.
    The sim mesh is SKM_UEFN_Mannequin -> PA_UEFN_Mannequin (assignment inferred).
  - **MMI:** the Get/Set_InteractionTransform + Update_MMIConstraints are on the ABP interface. BP_TheatreCharacter's
    `Get_MMIResult` is a stub (inference). **S3 kill-shot candidate:** UPoseSearchInteractionSubsystem is a
    UTickableWorldSubsystem with no IsTickableInEditor, so it may never tick in the editor world (inference,
    Tickable.cpp:201-203).
  - Claude's added S1 risk (inference, SP1 must test it): UMotionWarpingComponent applies its modifiers through a
    movement-component hook (CMC/Mover). With neither on the proxy, warping may never run unless the consumer
    calls it.
- **RULED (lead, 2026-10-08):**
  - R71-3a: add the S1-V vault spike row, run after S1.
  - R71-3b: S2-P5 passes when it matches GASP's pose-search get-up.
  - Both are written into doc 71 Revision 3.
  - Go SP1.
  - Checkpoint: `.crew/CHECKPOINT-2026-10-08-baseline-B2-spikes.md`.
- **SP1 BUILT + RUN 1 (lead, 2026-10-08 16:43-16:47):**
  - **Core mechanism PASSES in both live and kinematic modes:**
    - P1 slot weight reached;
    - P2 0.0000 cm live / 0.0011 cm kinematic;
    - P3 warp 0.11 cm / 0.06 deg;
    - P5 no off-dt;
    - P6 determinism 0.000000 cm;
    - P8 census done (11/12 fired).
  - P7 was not run (needs a cache-write entry from ReadbackSpike).
  - **Two visual defects the lead saw, root-caused from the CSVs:**
    1. **Walk in place before the sit.** `into_F_Rfoot` is a WALK-IN clip: a 345 cm walk at ~165 cm/s, then the
       turn, then the sit; 393 cm to the warp-window end (pos 3.1). Doc 71's setup (stop, then sit 40 cm ahead)
       makes the warp squash 393 cm into 40, so the legs walk in place for ~2.2 s. This is also why P4 FAILs (1.57x).
       => Enter it WHILE WALKING at ~393 cm from the seat, or for a standing start begin at the turn (~pos 2.1).
    2. **"Tries to get up for a blink".** The next montage starts only after `into` reaches its natural end
       (pos 10.58). Its blend-in doesn't match into's blend-out, so the DefaultSlot weight dips to 0.709 at step
       1036. 29% of the locomotion graph shows through (pose search picked a `Crouch_to_Stand` branch-in), and the
       pelvis rises 68 -> 72 cm for ~0.3 s.
       => Crossfade the montage chain (start the next before the end, matched blend), never wait for the natural
       end.
  - **G-S1 NOT yet passed:** rerun with the approach entry + crossfade chaining + P7.
- **SP1b BUILT, UNBUILT/UNRUN (unreal-engineer, 2026-10-09):** `TheatreMontageSpike.cpp` gains `entry=approach|standing|stop`
  (default approach; x1 = the SEAT for approach/standing, the stop mark for stop), `chain=crossfade|natural` (default
  crossfade), `turnpos=`/`settlepos=` overrides, `p7slot=`, and the S1-P9 check. Clip numbers (hand-off distance, walk-in
  speed, turn, settle, out rise) are computed from the assets and logged as `CLIP NUMBERS`. `TheatreGenAnimReadbackSpike`
  gets a header with callable Begin/Commit/Abandon external record, TryStartActiveVerify, RestoreActive; Record/Verify/
  Restore console behaviour unchanged except a NEW refusal: `/world/sc_02/chr/scaler_1` and any slot whose lay Animation
  spec carries a GenAnim take payload.
  - **S1-P7 cannot run on cor sc_02:** the stage's only /chr/ slot is scaler_1 (the protected GenAnim baseline take).
    Lead decision needed: a second character on sc_02 (a stage edit), or a P7-only run on another shot with a free slot.
  - Driver velocity is cleared (StopMovementImmediately) once into reaches full weight on the approach entry - otherwise
    RECLAIM would resume at the walk-in speed. Not asked for; flagged.
- **SP1b RUN (lead, 2026-10-09 14:43-14:46).** The lead added a second Manny at `/world/sc_02/chr/paler_1` for P7.
  - Clip numbers (from the root track):
    - hand-off distance 395.65 cm;
    - walk-in speed 165.00 cm/s;
    - turn start 2.0972 s;
    - into settle 9.7253 s;
    - out rise 0.7361 s.
  - **Approach entry (live and kinematic):** P1, P3 (0.11 cm / 0.06 deg), P4 (0.80x), P5, P6 (0.000000), **P7 PASS**
    (paler_1: max 0.058 cm, root 0.0006 cm, RESTORE OK), P8: all PASS.
  - **P9 FAIL is a check-definition artifact, not a blink:**
    - slot weight is 1.000 at every boundary (the blink is gone);
    - the 1.447 cm "rise" at step 975 is out_to_stand's OWN rise (68.30 -> dip 67.31 -> 69.25 at pos 0.74), measured
      against into's seated baseline 67.80 while the window end uses out's +1.0 cm-over-out@0 threshold;
    - fix the check: end the window at out's rise START, the pelvis minimum ~pos 0.43.
  - **Standing entry:** P3 FAIL on rotation (1.95 cm, 2.92 deg > 2.0). P2-offline is 2.79 cm / 2.44 deg.
    - Hypothesis (unverified): during the 0.25 s blend-in, live root motion is weight-scaled, so the turn start is
      under-applied, and the warp window ends only 1.0 s after the start.
  - Claude's call: **G-S1 PASSES for the approach entry**, pending the lead's visual confirmation. The standing entry
    is an open item.
  - Needed before B2 S3: re-verify the S0b baseline is still byte-identical with paler_1 on the stage.
    **DONE (2026-10-09 14:50):** `bake-20261009-145051.csv` is BYTE-IDENTICAL to the baseline. The fingerprint is
    equal; the ground trace now ignores 4 stage character components (was 2). Determinism 0.0000. READBACK PASS. The
    baseline still holds.
  - **G-S1 PASSED (lead visual, 2026-10-09):** "looked fine, no more blinks", for the approach entry. Open items:
    the standing-entry rotation (2.92 deg) and the P9 check definition. Both are bundled into S1-V.
  - The agent-bridge NameError fix (a self-importing `__import__` expression at TheatreAgentBridge.cpp:51) is
    VERIFIED by the lead: "agent fix worked".
  - **NEXT: S1-V** (vault). Dispatched per the R71-3a ordering.
- **S1-V RUN 1 (lead, 2026-10-09).** Lead's visual: "hands never touch the wall block, the legs seem to go through it a
  bit, but it was smooth".
  - **S1 fix-ups PASS:**
    - P9 PASS (max rise 0.506 cm);
    - standing P3 PASS at turnpos=2.125 (0.79 cm / 0.94 deg);
    - PW-FRAME confirms the engine truncation (`RootMotionModifier_PrecomputedWarp.cpp:192`
      `int NumFrames = 1 + (end-start)/dt`). The lead still has to choose: an engine fix (Claude recommends) or
      snapping start times.
  - **Vault (`AM_M_Neutral_Traversal_Vault_1_0_walk_F_Rfoot`):**
    - Clip: hand-off 188.76 cm, entry speed 200 cm/s. Only two FrontLedge windows; no BackLedge/BackFloor in this
      clip.
    - PASS: S1V-P1 (0.0000 cm), S1V-P3 (0.53x), S1V-P4 (determinism 0.000000), S1V-P5 read-back (max 0.0086 cm,
      RESTORE OK).
    - **S1V-P2 FAIL: a foot 31.6 cm below the box top** while the root is over the footprint (matches the lead's
      "legs go through").
    - **Suspect 1:** the warp-point bone `attach` resolved to a ZERO root offset, so the ROOT, not the hand contact,
      was put on the ledge. That would explain both "hands never touch" and "legs through". Unverified.
    - **Suspect 2:** the montage hands back at pos 1.3194 with the root 65.75 cm ABOVE the floor; the driver's ground
      snap then drops it at 12.5 cm/step. A hidden defect: it reads as a landing but it's a snap.
  - **S1-V-instr + attach-comp RUN (lead, 2026-10-09):** the lead saw "warped straight through the wall" with
    attachsrc=anim.
    - Window 1 was compensated correctly (attach point 0.0000 cm from the ledge).
    - **Window 2 shares the SAME warp target name 'FrontLedge' but needs a DIFFERENT attach offset**:
      (0,37,82) at 0.8999 vs (0,-4.4,0.15) at 1.0667. One pre-compensated target can't serve both, so window 2 drove
      the root to Z 23 cm (91.8 cm off) and the character passed through the box (S1V-P2 -104 cm).
    - **Path (a) is fundamentally wrong for multi-window clips.** The engine does this per-window only when the bone
      exists on the playback mesh.
    - Authored data: attach z 100.00 (a 1 m wall, as the `1_0` name says). UEFN hands at 103-104 / fwd 227; Manny's
      retargeted hands at fwd 237-240, i.e. ~10 cm of retarget drift.
    - The early stop is the montage's own `BP_NotifyState_MontageBlendOut` (from 1.3141, condition NewEnumerator0,
      0.2 s); the ABP state reads Idle/Speed 0 at that moment.
  - **LEAD PROPOSAL (2026-10-09):** switch the simulation character from SKM_Manny to the UEFN mannequin everywhere.
    The lead's words: "all our current characters are junk"; they also see warped fingers in the final bake.
    Claude: AGREE with conditions (see the chat); the attach-comp hack gets dropped.
  - **ROOT CAUSE, deeper (Claude, from the name tables, 2026-10-09).**
    - GASP's own `RetargetedCharacters/BP_Manny` runs a hidden UEFN mesh on SandboxCharacter_Mover_ABP, and the
      visible SKM_Manny_Simple runs `ABP_GenericRetarget` (RetargetPoseFromMesh + `RTG_UEFN_to_UE5_Mannequin`, with
      the arm chains blending to source via the `Retarget_Hand_*_BlendToSource` curves).
    - `BP_TheatreCharacter` instead puts SKM_Manny DIRECTLY on SandboxCharacter_Mover_ABP: no retargeter, so the
      fingers warp, `attach` is absent, and the hands are ~10 cm off.
    - The lead's UEFN-switch and add-attach-to-Manny ideas are superseded.
    - **GO (lead): spike "dual-mesh" proxy**: UEFN source mesh runs the sim, Manny is visible via GenericRetarget, the
      bake captures Manny. Built in the spike only (code-constructed), no content edits.
  - **S1-DM RUN (lead, 2026-10-09): rig=dual WORKS.**
    - Hands planted (2.7-3.7 cm from the edge). S1V-P4 identical incl. the visible pelvis/hands. S1V-P5 read-back
      0.011 cm on the stage skeleton (161 identical). The fingers are clean. `attach` is found natively.
    - Still the legs pass through the box, and the body "drops quite a bit" and veers at the apex.
    - Disabling offset root bone changed NOTHING: ruled out.
    - Data: the actor/root follows the warped clip exactly, but the POSE's pelvis-minus-root collapses from 117 cm to
      ~5 cm at steps 141-147, where the clip has 117 -> 61. The ABP is altering the montage pose.
    - Suspect: the pawn reports Idle/OnGround/Speed 0 with a STALE GroundLocation during montages.
    - Bench "sitting ahead of the block in mid-air" = a SPIKE bug: the bench warp now finds `attach` (the seat point),
      but the seat box and P3 still assume root=target (P3 42 cm). Fix the box placement and the measurement.
    - Slice S1-V-abp dispatched: pose-vs-clip per step + GASP's traversal pawn state + an `abpstate=frozen|live` A/B.
  - **S1-V-damper RUN (lead, 2026-10-09 13:08): `abpforce=all` FIXES THE VAULT VISUALLY** (lead: "ding ding ding…
    worked. and how").
    - S1V-P2 min margin, by force:
      - nodamper -41.3;
      - nofoot -3.7;
      - all -7.3 (ball_l at step 146, the leading toe; the gate is -2).
    - ROOT-LAG: nodamper 0, nofoot -60, all 0. **The attribution is CONTRADICTORY** (nodamper removes the lag but not
      the penetration; nofoot is the reverse), so the root-lag metric is suspect. Don't pick the production fix from
      the per-switch split.
    - Wiring facts (from the ABP pin links):
      - WorldZDamperEnabled <- AllowSlopeWarping() = MovementMode in {OnGround, Sliding};
      - Enable Foot Pinning <- AllowFootPinning() = OnGround AND IsMoving;
      - DoRaycast is constant true;
      - FootPlacement_Enable / OffsetRootBoneEnabled come from CVars only, in Update_CVarDrivenVariables, which runs
        only if HasMover.
    - The pawn hard-codes MovementMode=OnGround (BP_TheatreCharacter).
    - **NEXT (proposal):** a confirming run that forces only the ABP's MovementMode to GASP's traversal value during
      montages (= exactly what the pawn fix would do). If it matches `all`, the production fix = a proxy seam (mode,
      velocity, ground, IsPlayingRootMotion) + a BP_TheatreCharacter rewire (lead content edit).
  - **S1-V-mode RUN (lead, 2026-10-09): MovementMode=Traversing ALONE fixes the vault.**
    - The lead: run 1 (mode) looks the same as run 2 (all).
    - Vault with mode: S1V-P1 PASS 0.0000; **S1V-P2 PASS +8.1 cm** (better than `all`'s -7.3); P3 PASS 1.10x;
      determinism A/B 0.000000 incl. the visible Manny.
    - The force held 1066/1066 steps. The state machines never left `Locomotion Transition` (no InAir/Land).
    - The gates read WorldZDamper/SlopeWarping/FootPinning = false during the montage and true again after RECLAIM.
    - **Bench, rig=dual, seat fix: the lead says "sat on the box".** S1-P3 seat point 0.67 cm / 0.54 deg; the box moved
      42.09 cm onto the attach path. Bench + mode: same sit (P9 PASS); mode changes nothing visible there.
    - **G-S1V: PASSED on P1-P4** (Claude's call, with the lead's visual). S1V-P5 read-back hasn't been rerun under
      mode; fold it into the next build's run.
    - Remaining smalls:
      - the vault hands back airborne (pos 1.3194, root +65.6 cm, driver ground snap 12.5 cm/step; MontageBlendOut
        "Force Blend Out");
      - the engine rounding-bug decision is still open.
    - **PRODUCTION FIX DEFINED:**
      - (1) a proxy C++ seam: MovementMode (Traversing while a montage owns the root), velocity from the applied root
        motion, the ground location, IsPlayingRootMotion;
      - (2) BP_TheatreCharacter: Get_PropertiesForAnimation reads it (a LEAD content edit);
      - (3) the permanent dual-mesh proxy (a BP change) + the baker capturing the visible mesh;
      - (4) re-record the S0 baseline.
  - **RULED (lead, 2026-10-09):** "go, write the build plan; i'll go with your fix for the vault landing. engine
    rounding bug: ok, let's fix it".
    - Plan: `.crew/design/77-build-plan-montage-production.md` (P0-P5).
    - **P0 DONE + VERIFIED (lead build, 2026-10-09):** THEATRE EDIT at `RootMotionModifier_PrecomputedWarp.cpp:192`,
      now `1 + FMath::RoundToInt(...)`.
      - The standing sit at pos 2.0972 (no turnpos) now passes S1-P3: 0.56 cm / 0.62 deg (was 2.92 deg).
      - The control at 2.125 is unchanged (0.94 deg).
      - Both spike PW-FRAME lines still model truncation (they're harness-computed): fixed in P1.
    - **P1 DISPATCHED (Opus):** proxy seam + spike wiring + PW-FRAME fix + the BP pin list
      (`.crew/design/77a-bp-theatrecharacter-p1-pins.md`).
    - **P1 VERIFIED (lead build + BP rewire, 2026-10-09 23:00):**
      - PAWN-STATE ABP read-back OK. 0 mismatches (vault 94 steps, bench 1066). The getters revert after RECLAIM.
      - Vault via the seam: S1V-P1 0.0000, P2 +8.1, P3 1.10x, P4 identical, **P5 read-back PASS 0.0073 cm**, so
        **G-S1V PASSED on all five**. The bench passes P1/P3/P4/P5/P9.
      - The baseline CSV `bake-20261009-230438` is BYTE-IDENTICAL; FRESH.
    - **FINDING (Claude, from cache diffs):**
      - The baked POSE isn't bit-stable even before P1: consecutive bakes v011/v012/v013 differ by up to 0.063 deg /
        0.023 cm (~18k of 70k joint samples non-zero) while the root CSV stays byte-identical. The B2 gate and the
        determinism re-run are ROOT-ONLY and can't see the pose.
      - The P1 bake (v014) vs v013: up to 0.350 deg (calf_l, timeCode 1135) / 0.088 cm, i.e. 5x that floor.
        Unexplained (the getters are value-identical when unset).
      - The build also carried P0 + a full editor rebuild.
      - Claude's call: don't chase it now. P2 changes the pose wholesale and P5 re-records. Doc 77 P5 gains a POSE
        comparison (cache vs cache, with a measured floor) next to the root CSV, so B2 S3 can't hide a pose
        regression.
    - **P1 C++ BUILT, UNBUILT/UNRUN (unreal-engineer, 2026-10-09).**
      - Proxy seam: `IsTraversing` / `GetAnimVelocity` / `GetAnimGroundLocation` / `GetIsPlayingRootMotion`, all
        BlueprintPure, deliberately NOT BlueprintThreadSafe; `SetAnimStateOverride` / `ClearAnimStateOverride`, game
        thread only. When unset, every getter returns what the BP read before.
      - Spike: `pawnstate=seam|off` (default seam); lines PAWN-STATE SET / ABP READ-BACK / CLEARED; PW-FRAME models
        RoundToInt.
      - 77a written. The lead's BP edit is pending; nothing reads the seam until it is done.
      - Doc 77 correction: IsPlayingRootMotion is a BPI SETTER into the pawn, not a struct pin, so it gets no BP wire.
  - **(superseded) G-S1V NOT passed.** Next: an instrumentation slice (hand bones vs the ledge per step, the attach bone's real
    offset from the asset, why the vault ends airborne), BEFORE any fix.
- **S1-DM BUILT, UNBUILT/UNRUN (unreal-engineer, 2026-10-09).** `TheatreMontageSpike.cpp` only. `rig=direct|dual`
  (default direct, unchanged output). dual: proxy SkelComp -> SKM_UEFN_Mannequin (sim: locomotion ABP, montages, MW,
  adapter, root motion; hidden, AlwaysTickPoseAndRefreshBones), + transient SKM_Manny `S1DM_VisibleManny` attached at
  identity, tag `RTG_UEFN_to_UE5_Mannequin`, ABP_GenericRetarget, tick prerequisite on the sim (+ TG_PostPhysics,
  inferred from BP_Manny's names). LOD 0 forced on both. Measured (pelvis/bones/feet/hands, P7 capture) = visible;
  root/warp/attach/curve = sim. attachsrc=anim refused with dual. New lines: RIG, RIG STAGE MATCH, RIG STEP0 (aborts if
  the retarget node lacks the RTG/source), VAULT ATTACH rig=dual (aborts if 'attach' absent or compensated),
  VAULT HANDS SRC; S1V-P4/S1-P6 also gate visible pelvis+hands A/B; CSV `-dual` + appended src_* columns.
  - Deviations from GASP to flag: SKM_Manny (not _Simple: stage match + P7 calibration source; carries
    ABP_Manny_PostProcess); the RTG is pre-loaded synchronously (the ABP's own async LoadAsset still sets it).
- **S1-V BUILT, UNBUILT/UNRUN (unreal-engineer, 2026-10-09).** All in `TheatreMontageSpike.cpp` (no other file touched):
  `kind=vault [montage=walk|run|stand|hurdle_walk] [boxat=400 boxh=90 boxd=30 boxw=120] [away=150]`, `blendin=<s>`,
  S1-P9 window now ends at out's rise START (pelvis argmin over [0, +1 cm rise pos]), BLENDIN-RM / PW-FRAME / WARP LAST
  ACTIVE instrumentation. Pass lines S1V-P1..P5 (+ S1-P5, S1-P8 with the MovingTraversal curve).
  - **Standing-entry miss ROOT-CAUSED offline from the lead's SP1b CSVs (not the blend-in):** live extraction during the
    0.25 s blend-in equals the clip to 1e-4 (sum 177.627 vs clip 177.627; weighted would be 170.69); RootMotionMode=3
    (MontagesOnly) accumulates unscaled (AnimMontage.cpp:2654-2662). The miss is an ENGINE float truncation:
    `int NumFrames = 1 + (RoundedEndTime - ActualStartTime) / SamplingFrameTime` (RootMotionModifier_PrecomputedWarp.cpp:192)
    gives 29.999998 -> 29 for a start at pos 2.0972, so the warp ends one 1/30 s frame early (it stopped changing the root
    at step 425, pos 3.069, vs step 302/pos 3.111 on the approach) and the clip's remaining turn (~2.7 deg) lands on top.
    Mirrored float arithmetic predicts DROP for starts 2.0556-2.1111 and ok for 2.125-2.1528 and for the approach (pos 0).
    Recommended standing run: `turnpos=2.125 blendin=0.25`. Production needs either the one-line engine fix (RoundToInt)
    or start-position snapping - lead decision.
- **(was) SP1 DISPATCHED (Opus).**
- **(done) NEXT: B2 (Opus), slice S1 first.** Gate: the CSV stays byte-identical to `bake-20261008-140936.csv`.
- **(superseded) NEXT (lead):** S0. Run the doc 76 §5.3 block twice, in two editor launches, on a take with START + PASS corner + STOP
  (hold + turn) + GOAL (+ a gait leg). Claude then reads the log and diffs the two bake-*.csv for the noise floor:
  - <= 0.001 cm: the gate stands;
  - otherwise: the lead re-rules it (fallback: same-launch determinism + readback). P0a + U1b were launched together (disjoint modules). P0a brief corrects 66 §7.5: stage ground
  = attach chain to AUsdStageActor AND not character/proxy AND not helper, in ONE shared predicate; probe + baker
  traces + the S0-D diag's stage trace use it; GenAnim + Waypoint handles -> NoCollision. A3 and A4 are SEQUENTIAL, not parallel (Claude's call): A4's create_moment writes chips via
  A3's helper, and both would edit `_route_take.py`.

## Open questions for the lead (remaining: OQ4, OQ5, OQ6, OQ7, OQ10, OQ12-OQ15 as listed; the rest ruled above)
- **Q17 / OQ-Q17:** no rename path exists (RISK-4); is `rename_prim` in scope? Default: A7 helper unwired; renames land loud (ORPHANED / LINK_BROKEN / primPath-unresolved).
- OQ2: GenAnim spike harness files (BakeSpike / SolveSpike / ReadbackSpike): port to the session or delete at X2?
- OQ3: `.crew/RUN-STATE.md` GenAnim Phase F (F2, F3, F-gate NOT STARTED): superseded or unfinished? Evidence it is stale: the Phase F card/handles/section sources exist.
- OQ4: timeline bar class rename in U1a (default no).
- OQ5: `PickSurface` needs a change in the launcher exe outside the plugin; who owns that boundary?
- OQ6: A gate lists A6 but A6 waits on W0 (editor run by the lead).
- OQ7: F2a needs F1's island sim (order inside F).
- OQ8: the uncommitted S0-D CVar enters `solverFingerprint` (`TheatreGenAnimBaker.cpp:402-441`); add `Diag` to the inert list at `:422`?
- OQ9: veto on F2a ahead of the spikes (orchestrator decision)?
- OQ10: R68-1 bakes file: architect proposal Sdf-only, not referenced into the stage.
- OQ11: doc 72 landing date (blocks G).
- OQ12: `FTheatreRouteCurve` still depends on `FTheatreWaypoint` (`TheatreWaypointCurve.h:28,84`); C3 must break that before X1.
- OQ13: SP1/SP3 vs B2 both touch fixed-step baker code; default: harnesses in new spike files only.
- OQ14: fate of `TheatreGenAnimEdit/RecordHooks/Console/Settings/Dispatch` (not named by C70-1).
- OQ15: CLAUDE.md module table stale (docs-writer at X3).

## Carried tickets
- None yet.

## P4 WRITTEN (2026-10-10) — vault landing descent, NOT BUILT
- Agent edited only `TheatreMontageSpike.cpp` (+~500 lines). Path (a): wraps GASP's `BP_NotifyState_MontageBlendOut::Received_NotifyTick`
  (SetNativeFunc, same pattern as abpforce=mode) and skips it only for this proxy's sim mesh + the root-motion montage while the root is > 2 cm
  over the stage ground (previous step's trace). Montage keeps playing; root + pose stay on the clip. Fallback (b) HOLD: clip track then
  ballistic 980 cm/s². Descent steps clamped onto the ground (agent addition).
- Claude review: suppression filter keys on `GetSkeletalMesh()` = sim mesh under rig=dual (OK); hook removed in DestroyRunActors (every exit
  path) and at spawn (OK); refuses off game thread (OK); install refuses ubergraph fast-call / native / missing params with a WARNING and
  falls back to HOLD (OK).
- Known limit: after pos ~1.5 the clip's root track is synthetic free fall (-1217 cm at end); landing timing only matches the clip's contact
  for box heights near 90 cm. Production: the stopper BP should read a seam "airborne" state (lead content edit), not a native wrapper.
- New log: `VAULT DESCENT` (HOOK / SUPPRESSED STOP / path= / downstream marks shift +X s). S1V-P3 adds gates: root Z at RECLAIM |.| <= 2.0,
  max root dZ/step after RECLAIM < 2.0.
- Waiting on P2 for one combined build.

## P2 WRITTEN (2026-10-10) — dual-mesh proxy C++, NOT BUILT
- Audit `design/77b-p2-mesh-audit.md` (35 sites); lead BP steps `design/77c-bp-theatrecharacter-p2-dual-mesh.md` (tag `RTG_UEFN_to_UE5_Mannequin`, index 0).
- C++: `GetSimMesh/GetVisibleMesh/HasDualRig/ProbeVisibleRetarget`, `SetupDualRig` from PostInitializeComponents (finds `VisibleManny` BY NAME;
  silent no-op on today's single-mesh BP), TrajectoryPredictor pinned to the sim mesh, log-only `RIG STEP0` probe in baker + read-back spike.
- Claude review: no-op on today's BP confirmed by reading SetupDualRig (returns before touching anything when VisibleManny is absent).
- FINDING (agent): fingerprint `mesh=` is the CDO's sim mesh asset, so the BP edit ALONE drifts every take, and a P2-window bake captures UEFN
  onto the 161-joint stage skeleton. Doc 77's "drift once at P3" does not hold if the BP edit lands before P3.
- DECISION (Claude): split the build. Now = P2 C++ + P4 (no-op on today's BP; vault verified with rig=dual). The BP edit is HELD until P3 is
  written; BP edit + P3 + spike rig=dual cleanup land as ONE build -> one drift, no UEFN-captured bakes.
- Correction: Claude told the lead the root CSV changes after the BP edit. Agent's argument (root columns come from the driver; P1 moved pose
  not root) says it stays byte-identical; the POSE changes. P5 still re-records (pose floor).

## P2-C++ + P4 VERIFIED (2026-10-10, log TheatreEditor-backup-2026.10.10-06.02.37.log) — lead: "looks visually fine"
- Vault x3 (rig=dual, pawnstate=seam): S1V-P1 0.0000 cm both targets; S1V-P2 +8.107 cm; S1V-P3 PASS incl. landing gates: root Z at RECLAIM
  -0.000 cm, max dZ/step after RECLAIM 0.000 (was 12.5). VAULT DESCENT path=suppressed-stop, pos 1.3194 -> 1.5000, +69.643 cm -> 0, 13 steps
  (0.1806 s, downstream marks +0.1806 s), 2 contact-clamped steps (max lift 6.763 cm), 0 non-game-thread calls. HOLD/ballistic never ran.
- S1V-P4 determinism: 0.000000 cm root, visible pelvis/hands, sim. S1V-P5 read-back on paler_1: max 0.0081 cm, restore OK.
- Bench (approach, crossfade): S1-P1/P3 (0.6745 cm, 0.54 deg)/P4/P5/P8/P9 PASS. RIG STEP0 RETARGETING on every run.
- Baseline bake: bake-20261010-113120.csv BYTE-IDENTICAL to bake-20261008-140936.csv (md5 5ec6733d...). READBACK PASS 0.0084 cm.
- Note: the 6.763 cm clamp = the clip's track goes below the floor at touchdown; visually fine at boxh=90.
- NEXT: P3 (baker/read-back capture visible + rig in fingerprint) and spike cleanup in parallel; then the lead's 77c BP edit + both in ONE build.

## P3 WRITTEN (2026-10-10) — bake + read-back capture the VISIBLE mesh, rig identity in the fingerprint, NOT BUILT
- Files: proxy `FindVisibleMeshTemplate` (static, class-level: SCS template via `AActor::GetActorClassDefaultComponentByName`, never the
  CDO's components); BakeCommon `ResolveCaptureSource` / `DescribeCaptureMesh`; baker (calibration source, step-0 gate, capture, LOD);
  read-back spike (same three); `TheatreShotSimCommon.cpp` fingerprint. `TheatreMontageSpike.*` untouched.
- SIM kept: start yaw (`CdoMesh->GetRelativeRotation()`, -90), ABP/anim-class logs, sim LOD. VISIBLE: capture, RecordedMesh, t=0 transform,
  calibration source.
- Fingerprint: single class appends NOTHING (byte-identical on today's BP). Dual class appends, after `abp=`:
  `rig=dual;vis.mesh=<path>;vis.abp=<path>;vis.rtg=<first tag>`. The BP edit drifts every take ONCE (mesh= -> UEFN + the rig parts).
  Deviation from doc 77: the retargeter enters by NAME (the tag), not asset path/content.
- Refusals (no bake / nothing written): dual + `ProbeVisibleRetarget` false at record step 0 (capture run only); class-template vs instance
  dual mismatch. Probe moved AHEAD of the step-0 capture (it ran after it).
- New lines: `calibration source: ... (dual|single)` (BEGIN block), `capture mesh: <comp> <asset> (dual|single)` (record step 0).
- Cross-agent: `BeginExternalRecord` now calibrates against the visible template on a dual class -> the montage spike's P7 must pass the
  VISIBLE mesh as RecordedMesh (spike follow-ups 1/5), else WriteAndActivate refuses (loud, not silent).
- Verify: build, baseline block on today's BP (expect single + byte-identical + FRESH), then the 77c BP edit, block again (expect dual + one drift).

## P3 reviewed by Claude (2026-10-10)
- Fingerprint rig parts appended only for a dual class (single = byte-identical); template via AActor::GetActorClassDefaultComponentByName
  (verified present, Actor.h:4241/4280). vis.rtg = retargeter NAME (an in-place retargeter edit does not drift) - accepted for now.
- Untested risk: async retargeter load > 0.5 s pre-roll -> bake REFUSES (not a garbage take). Fix if it bites: synchronous preload.
- Coupling relayed to spike-cleanup agent: P7 must record the VISIBLE mesh or WriteAndActivate refuses.

## Side fix (2026-10-10, lead request): agent chat pill visibility
- TheatreEditor.cpp MountAgentChatOverlay: was collapsed whenever bIsShotDesignMode. Now collapsed only in IsInShotDesignSceneView()
  (Shot Design with no shot entered = scene playback of value clips) + while the Camera Console overlay is open. Shown in Set Design and
  inside an entered shot. Rides the next build.
- Chat pill also collapsed while UTheatreTimeline::CanLeaveCurrentShot() is false (GenAnim bake running) - lead 2026-10-10. Hides the UI only; an agent turn already in flight can still /exec.

## SPIKE CLEANUP WRITTEN (2026-10-10) — TheatreMontageSpike.cpp only, NOT BUILT (lands with the 77c BP edit + P3)
- Removed: `abpforce=` (enum, force state, CR-thunk detach, BlueprintUpdateAnimation SetNativeFunc wrapper, RestoreAbpForce);
  `rig=dual` (BuildDualRig, ProbeDualRig, DescribeRetargetNode); `pawnstate=` (seam unconditional; nothing outside the spike used `off`).
  All three are REFUSED with a message naming the replacement. Net ~-865 lines (1093 out, 228 in).
- Rig = the BP's: `G.bProxyDual = HasDualRig()` per spawn. MeasureMesh = `GetVisibleMesh()`; warp/montage/anim = sim. Bench seat-point
  fix, VAULT ATTACH assertion, src_* CSV columns, visible determinism gate, RIG lines, RIG STAGE MATCH key on it. Step-0 abort now via
  `ProbeVisibleRetarget`. attachsrc defaults to none on a dual proxy (explicit anim refused at spawn). Single-mesh proxy: loud Warning
  at BEGIN (class-level, `FindVisibleMeshTemplate`) and at spawn A, run continues.
- P7/S1V-P5: capture + RecordedMesh = `GetVisibleMesh()` asset (matches P3's ResolveCaptureSource calibration). The old spawn-time
  CDO calibration pre-check is deleted (it would now refuse wrongly); the write path's own check is authoritative.
- Kept: P4 descent hook untouched; read-only ABP-GATES (now always appends mode + state machines, and logs changes after RECLAIM).
  RTG preloaded synchronously before each spawn (old rig=dual condition).
- PW-FRAME: already RoundToInt since P1 (both lines). No change.
- Gate math unchanged. Verify commands: drop `rig=dual pawnstate=seam` from the 10-10 block.

## Spike cleanup reviewed (2026-10-10)
- No dangling refs to removed symbols (bDualRig, G.Vis, BuildDualRig, ProbeDualRig, AbpForce*). rig=/abpforce=/pawnstate= REFUSED loudly.
  P7 records GetVisibleMesh() (matches P3). PW-FRAME rounding was already in place. Spike REQUIRES the 77c BP for the vault (single-mesh = warn).
## Agent-bake lock (lead 2026-10-10: "allow the agent to finish and only then allow the bake; then during bake exec gets no new calls")
- Dispatched: Theatre-module agent-turn registry (chat panels Begin/EndTurn), StartBake refuses during a turn, /exec refuses all calls
  during a bake (game-thread check). MCP has no turn concept -> only the /exec refusal protects it (accepted).
- It edits TheatreGenAnimBaker.cpp -> the combined build WAITS for it.
## AGENT-BAKE LOCK WRITTEN (2026-10-10, unreal-engineer; NOT built)
- New: Source/Theatre/Public/TheatreAgentActivity.h + Private/TheatreAgentActivity.cpp - counted per-source turn registry (locked),
  FTheatreAgentTurn (idempotent End, destructor backstop), IsGenAnimBakeRunning(), FScopedBakeStarting (covers StartBake's pre-Run body).
- StartBake: refuses "An agent turn is running (<who>)..." right after the fixed-step check; then holds FScopedBakeStarting.
- Bridge /exec: TryRefuseDuringBake on the game thread inside the AsyncTask, before dispatch; {"ok":false,"refused":true,"error":...}.
  Warning once per bake (bake serial), Verbose per call. No Build.cs change (bridge reads the baker via Theatre's helper, not its header).
- Chats: turn begins in DispatchPrompt; ends on final(any status)/error line, request completion (all outcomes), Stop, destructor.
- Build waits for the lead. Test plan in the agent's report.

## Step-3 bake FAILED (2026-10-10) -> root cause + fix (Claude)
- After the 77c BP edit (lead screenshot: VisibleManny under SkelComp, per spec): take SOLVER_DRIFT (expected), calibration "visible-mesh
  SCS template (dual)", but `capture mesh: SkelComp ... SKM_UEFN_Mannequin (single)` -> P3's guard refused: "capture mesh mismatch ... the
  spawned proxy is single". Nothing written. NO RIG lines at all.
- Cause: AActor::PostActorConstruction (Actor.cpp:4436-4446) only calls PostInitializeComponents when World->AreActorsInitialized() (game
  worlds). Theatre spawns proxies into the EDITOR world -> P2's SetupDualRig (called from PostInitializeComponents) never ran.
- Fix: SetupDualRig() also called at the top of ATheatreCharacterProxy::MakeCharacter (every spawn path calls it; idempotent, prereqs AddUnique).
- LATENT (pre-existing, NOT fixed, deliberately): the SkelComp -> NavDriver tick prerequisite in PostInitializeComponents has the same
  problem -> probably never active in the editor world (the thread-safety rule its comment describes). Fixing it changes tick order and
  would confound the P3/BP byte-identical comparison; do it as its own slice before P5 re-records the baseline.
- Step 3 RERUN after the MakeCharacter fix: PASS. RIG dual-mesh SIM UEFN(93) / VISIBLE SKM_Manny(161), wiring "none needed", RIG STEP0
  RETARGETING both runs, capture VisibleManny (dual), BONE COVERAGE 161/161, root determinism 0, READBACK PASS 0.0081 cm, fingerprint
  carries rig=dual;vis.*;vis.rtg=RTG_UEFN_to_UE5_Mannequin. bake-20261010-150754.csv BYTE-IDENTICAL to the single-mesh bake -> root is
  driver-only (confirmed). Take v017 FRESH. Next: step 4 spike blocks + step 5 manual (chat visibility, agent-bake lock).
- Step 4 on the 77c BP (spike cleaned, no rig=): ALL PASS, numbers identical to the rig=dual runs: S1V-P1 0.0000 cm, S1V-P2 +8.107,
  S1V-P3 landing 0.000, S1V-P4 0.000000 (root + visible pelvis/hands), S1V-P5 0.0081 cm on paler_1; bench S1-P1/P3 0.6745 cm/P4/P5/P8/P9.
  BEGIN: "RIG BP_TheatreCharacter_C is DUAL-MESH". Lead: visually pass. => P2 + P3 + P4 DONE; rig=dual / abpforce deleted.
- Step 5: NO log evidence of the agent-bake lock being exercised (no "GenAnim.Bake REFUSED: An agent turn", no bridge bake refusal).
  Chat visibility = lead visual only. Lock is UNVERIFIED until a run shows those lines.

## Tick-order fix written (2026-10-10, Claude) — NOT BUILT
- TheatreCharacterProxy.cpp MakeCharacter: SkelComp->AddTickPrerequisiteComponent(NavDriver) (was PostInitializeComponents-only = never in
  the editor world) + log "[Proxy] <name> tick order: SkelComp after NavDriver (prerequisites N)". Before SetupDualRig: driver -> sim -> visible.
- Expect: root CSV probably unchanged (driver-only), POSE may move. Must land before P5.
## Dispatched in parallel (lead: "speed up the climb + ragdoll tests")
- SP2 ragdoll: NEW TheatreRagdollSpike.{h,cpp}, probes first (editor-world physics stepping = kill shot), dual-mesh physics choice, pose-search get-up.
- Climb: kind=climb in TheatreMontageSpike, reuse vault machinery, gates S1C-P1..P5, reclaim on the box top.

## CLIMB KIND WRITTEN (2026-10-10, unreal-engineer; TheatreMontageSpike.cpp only, NOT BUILT; .h untouched)
- Clips: GASP Mantle_1_0 (Neutral walk F_Rfoot default; run/stand/walk_relaxed; high_walk = Climb_Start_2_5, EXPERIMENTAL). Name tables:
  FrontLedge only, SkewWarp on 'attach', BP_NotifyState_MontageBlendOut_C present. CHT_TraversalMontages_Mover "Mantles" ObstacleHeight bands
  decoded: Mantle_1_0 (0,150], Climb_Start_2_5 (150,275]; Mover lists the RELAXED mantles. boxh default 100 (authored by name), checked at
  Start against the 'attach' ledge marker (CLIMB AUTHORED, warn > 5 cm).
- KILL SHOT fixed: the vault box is NOT stage ground (IsStageGround = attach chain to AUsdStageActor), so on a climb the P4 hook, the P1 seam,
  the descent clamp and the nav driver would all trace through it to the floor (driver snaps the character down through the box). Climb box is
  ATTACHED to the stage actor (KeepWorldTransform, transient, AttachChildren is Transient, nothing written); verified at step 0 by a
  TraceStageGround on the top (CLIMB GROUND ... OK, else abort). Vault box unchanged (vault stays byte-identical).
- Defaults (climb only, when not given): boxat 500, boxd 200, boxh by clip, away 60. CLIMB TOP at spawn refuses a clip ending past the far
  edge. RECLAIM walks on along the top, SHORTENED to stay 40 cm short of the far edge (skipped < 10 cm -> STANDING on the top).
- Gates S1C-P1..P5 = the vault's functions (TravGate prefix). S1C-P3 landing reference = box TOP; its dZ window = RECLAIM to run END
  (0.25 s value printed alongside). S1C-P2 counts every step over the footprint (MONTAGE + standing/walking on the top). P5 = visible mesh.
- P4 hook: installed (the mantles carry the stopper); expected NO-OP (stopper fires with the root on the top = grounded). Lines CLIMB DESCENT.
- Commands + gate lines: in the agent report (preamble = the 10-10 09:43 vault block).

## 2026-10-10 — CLIMB REVIEWED (Claude) -> split build: tick-order + climb now, ragdoll later
- Reviewed the climb agent's report + AttachClimbBoxToStage / VerifyClimbBoxIsGround (TheatreMontageSpike.cpp ~:2857-2905).
  The kill shot is real: TheatreGround::IsStageGround (Private/TheatreGround.cpp) accepts ANY AUsdStageActor up the attach
  chain, and rejects IsEditorOnly actors - both are covered by the step-0 trace, which aborts loudly. Accepted.
- Open, not blocking: other code enumerating the stage actor's attached actors during a run is unaudited (grep found only
  TheatreGenAnimConsole.cpp:100, a per-actor BFS - harmless). Stricter whole-run dZ window for S1C-P3 accepted.
- Gap noted: tick order is NOT in the solver fingerprint, so if the tick fix moves the POSE the take still reads FRESH.
  Acceptable only because P5 re-records the baseline + pose floor after this build.
- DECISION (Claude): don't wait for SP2. No ragdoll files exist yet, so the lead builds tick-order + climb now.
## SP2 WRITTEN (2026-10-10, unreal-engineer) — PHASE 1 ONLY (precondition probes); Phase 2 deliberately NOT built; NOT BUILT
- New: `Source/Theatre/Private/Blocking/TheatreRagdollSpike.{h,cpp}` (23 + 1180 lines). Commands `Theatre.GenAnim.RagdollSpike x y z [trials=asis,flag|manual] [steps=72] [cubeup=600] [cubeside=300]`, `.Cancel`. No other file touched.
- KILL SHOT (source, UE 5.8, not observed): `FPhysScene_Chaos::OnStartFrame` (PhysScene_Chaos.cpp:2279-2290) hands the solver dt=0 for an
  EWorldType::Editor world unless the solver is standalone. `bShouldSimulatePhysics` only (un)registers the physics tick functions
  (PhysLevel.cpp:145-150). SetStandaloneSolver(true) is no escape: a standalone solver never dispatches its own step (PhysicsSolverBase.cpp:649-653).
  => a ragdoll freezes in the editor world, flag or no flag. Per the brief's scope rule: STOPPED after Phase 1.
- Probe: (a) world type/flags/tick fns/solver + physics settings at the command; (b) physics asset + bodies per mesh (sim/visible), before + after ARM;
  (c) OnPhysSceneStep dt every tick; free-fall cube vs g dt^2 N(N+1)/2 (inferred dt); sim + visible pelvis drop; VERDICT per trial; PHASE 2 GATE.
  trials: asis, flag (world flag set + restored on all exit paths), manual (EXPERIMENTAL opt-in: harness calls the scene solver's
  AdvanceAndDispatch_External(1/72) from OnPhysSceneStep and waits - the no-engine-edit bypass; steps every dynamic body in the editor world).
- Mesh choice (for Phase 2): SIM (UEFN, PA_UEFN_Mannequin) simulates, VISIBLE Manny retargets. Evidence: PSS_Ragdoll skeleton = SK_UEFN_Mannequin;
  OverridePoseHistoryFromOwningMesh reads the anim instance's own mesh (PoseSearchLibrary.cpp:1023-1069); GASP BP_Manny ticks TG_PostPhysics behind its parent.
- Get-up pose search IS drivable from C++ without a Build.cs change: Chooser is a PUBLIC dependency of PoseSearch (PoseSearch.Build.cs:22), so
  UChooserTable::EvaluateChooser + FChooserEvaluationContext (IObjectChooser.h) + UPoseSearchLibrary::OverridePoseHistoryFromOwningMesh are reachable.
  Context order from CHT_GetUpMontages->GetContextData(); IN = S_CHT_GetUpMontages_IN {MovementMode, RollingGetup, PoseHistory}, OUT = {MontageStartTime}.
- Seam gap: ETheatrePawnModeOverride has None/Traversing only; BP maps a bool. GASP's ABP has a Ragdoll state machine + PoseSnapshot (NamedSnapshot)
  and the get-up chooser has a MovementMode column -> Phase 2 needs Mode=Ragdoll (C++ seam + lead BP edit), UNVERIFIED which value the chooser expects.
- NEXT (lead): build, run the probe block; then rule on the fix: (1) THEATRE engine edit gating the dt=0 override, (2) trials=manual if it passes,
  (3) non-physics placeholder (doc 71 S2 P1 row). Phase 2 is written only after the gate reads OPEN.

## 2026-10-10 — SP2 PHASE 1 REVIEWED (Claude)
- Link failure in the lead's build (TheatreRagdollSpike landed mid-build): Chaos::UseAsyncInterpolation,
  Chaos::ForceDisableAsyncPhysics, FPhysicsSolverBase::AdvanceAndDispatch_External. Fix: "Chaos" added to
  Theatre.Build.cs (Claude). The agent's "Chaos comes in through PhysicsCore" assumption was wrong.
- Accepted: stop at Phase 1; the sim UEFN mesh simulates with the visible Manny retargeting (PSS_Ragdoll is on UEFN, and pose
  history reads the owning mesh); get-up via UChooserTable from C++ needs no new dependency.
- Pushback on the agent's recommendation (an engine edit to OnStartFrame): decide AFTER the probe, not from source.
  Options not weighed by the agent: a separate preview/game world (the override keys on EWorldType::Editor only), but it
  loses the stage geometry the get-up lands on. Also unweighed: Chaos determinism under the 72 Hz bake gate - neither path
  is proven bit-stable, so S2's determinism gate may need a tolerance.
- The pawn seam can't say Ragdoll (ETheatrePawnModeOverride = None|Traversing); the get-up probably needs it -> a seam
  extension + a lead BP edit, later.

## 2026-10-10 — SP2 PROBE RUN (lead, twice) + ground probe added (Claude)
- asis/flag: NO PHYSICS (dt 0), 72/72 scene dts at 0, cube + pelvis drop 0.000 - the source reading is CONFIRMED.
- manual: PHYSICS, RIGHT DT. Cube 495.108 cm vs 496.806 predicted (-0.34%, inferred dt 0.0138651). SIM pelvis drop 123.29 cm
  (S2-P1 preview PASS), VISIBLE 125.60, max |diff| 5.37 cm. Both manual runs IDENTICAL to 3 decimals (determinism sign).
- Lead saw both drop through the floor. The ragdoll did (pelvis 107 -> about -16, the floor is at 15). The CUBE did NOT reach the
  floor: 585 cm of clearance, 497 cm fallen in 1 s, then destroyed at run end - it reads as falling through. Next probe: cubeup=200.
- Lead's hypothesis: the USD assets have no physics collision (complex only). It fits: Theatre traces complex; Chaos contact
  uses simple shapes, or the trimesh only under CTF_UseComplexAsSimple. Not yet measured -> added "RAGDOLL PROBE (a) GROUND"
  (TheatreRagdollSpike.cpp LogGroundProbeAt): a COMPLEX and a SIMPLE trace at the feet and under the cube; logs the hit
  component's CollisionEnabled, object type, response to PhysicsBody, trace flag (authored + effective), AggGeom counts,
  cooked trimesh count. Not built.

## 2026-10-10 — SP2 GROUND PROBE RUN (lead) -> floor is fine, the ragdoll is unstable (Claude)
- GROUND: canal_block__ground_0 has physics collision: QueryAndPhysics, blocks PhysicsBody, flag default -> simple+complex,
  1 convex simple shape; the SIMPLE trace hits at 15.041. The lead's "no collision" hypothesis is DISPROVEN for this floor.
- Cube with cubeup=200: landed and rested (lead saw it hit the floor). The "PHYSICS, WRONG DT" verdict was an artifact (the
  dt was inferred over the whole run, including contact). Fixed: the dt is now inferred over the free-fall window only.
- Ragdoll pelvis (CSV ragdollspike-probe-manual-20261010-181300): 107 -> 60 (0.17 s, faster than free fall) -> 197
  (launched about 90 cm UP) -> -16 (through the floor) -> 185/197 -> 143, drifting 150 cm in X. Energy is injected. Matches
  the lead's "collapsed a bit and jumped". The tick-order line is confirmed on every spawn.
- Suspects, unmeasured: (A) the engine's own dt-0 solver step still runs every frame after our 1/72 manual step
  (AdvanceAndDispatch_External: NumSteps=1 at dt 0 -> PushPhysicsState(0,1)); (B) foot bodies start inside the floor ->
  depenetration; (C) the nav driver keeps moving the actor during the ragdoll (the spike never stops it); (D) other proxy
  collision / self-collision.
- Added (not built): ENERGY instrumentation (fastest body + bone per step, lowest body Z, bodies below the ground at ARM,
  the first step a body outruns free fall), other colliding proxy primitives at ARM, and switches freeze=1 (stop the driver
  tick at ARM) and armup=N (lift before simulating). CSV +4 columns.
- The lead asked whether to apply the UEFN physics asset: it is ALREADY applied - probe (b): SkelComp has PA_UEFN_Mannequin
  (23 bodies, 22 constraints).

## 2026-10-10 — SP2 PARTITION RUN (lead: default / freeze / freeze+armup60) -> PHYSICS IS SANE, THE POSE IS NOT (Claude)
- All 3: no body starts inside the floor (lowest foot_l 15.74), no colliding proxy primitives, peak body speed 290-460 cm/s
  (never above free fall + 300), lowest BODY bounds 6-15 (lying on the floor). The bodies behave like a real ragdoll.
- But the pelvis BONE (GetBoneLocation; what renders + what the retarget copies) goes to -10, then 246 at x 169, while
  every BODY stays low. So it isn't physics: the pose writer is broken. freeze / armup didn't change it (driver + floor
  ruled out). Lead visual: "fell decent but then it just seem to zoom out all over the place".
- Candidate found in source: SkeletalMeshComponent.cpp ~:3350 (WITH_EDITOR): in an EWorldType::Editor world,
  RefreshBoneTransforms finalizes the ANIMATED pose every tick ("in editor there is no physics tick group"), while the EndPhysics
  tick ALSO blends physics (registered because the world's EndPhysics tick is). Two writers flip the buffers. This is the
  second editor-world assumption after PhysScene_Chaos dt 0.
- Added (not built): noanim=1 (bPauseAnims + bNoSkeletonUpdate on the SIM mesh at ARM, restored at DISARM), a per-step
  pelvis BODY position, a bone-body gap (log + CSV), and a "RAGDOLL PROBE POSE" summary line.

## 2026-10-10 — SP2 noanim RUN (lead) -> noanim does NOT fix it (Claude). Lead: "don't change code" (climb + baseline next).
- CSV ragdollspike-probe-manual-20261010-192559 (floor run): the pelvis BODY falls smoothly 107 -> 48 -> rests about 28.
  The pelvis BONE tracks it for about 6 steps (gap <2 cm), then swings with a smooth, growing, ~0.4 s oscillation (-14 .. 214)
  - gap up to 200 cm. Lead visual: "collapses properly, then suddenly springs in the air and zooms everywhere".
- Reading: not two writers (anim is off). A smooth, growing swing about a pivot = a transform-composition error (the body
  world pose turned into component space against a component transform that is itself moving/rotating - double-applied
  rotation). Unproven; the next instrument would log the SIM component's world transform per step. HELD per the lead.
- The ragdoll fall itself (bodies) is physically right under manual stepping; the blocker is now the pose path.

## 2026-10-10 — CLIMB (mantle 1 m + high 2.5 m) PASS, BASELINE IDENTICAL (lead runs; Claude read)
- Baseline after the tick-order fix: bake-20261010-193351.csv byte-identical to bake-20261010-150754 (md5 5ec6733d), READBACK
  0.0122 cm, determinism 0. Tick-order fix CLOSED for the root. P5 unblocked.
- kind=climb montage=walk (1 m): first run refused at CLIMB TOP (the check assumes the full 3.8 s clip, 747 cm of travel;
  GASP's MontageBlendOut stops it at pos 1.68). Run with boxat=680 boxd=560 and x1 extended to 1000 cm (681.0 1451.2 15):
  S1C-P1 0.0000 cm, P2 -0.160, P3 root Z 115.000 at RECLAIM, no descent, stopped at pos 1.6806. Lead: looks fine.
  FOLLOW-UP (code, held per lead): CLIMB TOP should model the BlendOut notify's stop, so the default 200 cm box fits.
- montage=high_walk (Climb_Start_2_5, boxh=250): CLIMB AUTHORED attach Z 250.00 (exact). It ENDS STANDING ON THE TOP
  (the "experimental" doubt is resolved): its own auto blend-out at pos 3.36, root 264.996 vs top 265, no descent. P1 0.0000,
  P2 -1.204, P3 PASS. Walk-up only 44 cm (<100 warning) - next run boxat=710 boxd=500.
- Not run yet for either: S1C-P4 (runs=2), S1C-P5 (p7slot).
- Lead asked about climbing OVER a tall wall: GASP ships no over-and-down clip (Traversal = Mantle/Vault/Hurdle/Climb/Catch).

## 2026-10-10 — G-S1C (high climb) CLOSED (lead runs; Claude read)
- montage=high_walk boxat=710 boxh=250 boxd=500, x1 at 1000 cm: walk-up 104 cm (warning gone). runs=2: S1C-P4 PASS - root,
  visible pelvis, visible hands all 0.000000 cm A vs B; reclaim step 292/292. p7slot paler_1: S1C-P5 PASS (max 0.0080 cm,
  root 0.0012, rot 0.218 deg), RESTORE OK. P1/P2/P3 identical to the earlier run. Lead visual: all pass.
- Open: the 1 m mantle's P4/P5 are unrun (same machinery, low risk); the CLIMB TOP early-stop model; "climb OVER" = a
  Falling seam design (shared with the ragdoll get-up's Ragdoll mode) - proposed, awaiting the lead.
- NEXT: P5 (baseline re-record x2 in separate launches + the STOP/hold/turn take; root CSV diff + pose floor), then B2 S3.

## 2026-10-10 — P5 DONE: new baseline + pose floor (lead bake in a fresh launch; Claude diff)
- Pair = bake-20261010-193351 (launch 1, cache v018) + bake-20261010-201534 (launch 2, after a restart, cache v019).
  Root CSV byte-identical (md5 5ec6733d, unchanged since P2). READBACK 0.0122 both. Root determinism 0. GOALTIMING
  delta 42.99 frames (F-S0b, unchanged). Take FRESH, v019 ACTIVE.
- POSE FLOOR (pxr; usd-core 26.8 in the scratchpad; rez's OpenUSD env is broken here - missing python/PyOpenGL packages):
  v018 vs v019, /Animation, 161 joints same order, 435 samples 1001..1435: MAX ROT 0.046939 deg (lowerarm_bck_r corrective,
  t=1245), MAX TRANS 0.000000 cm. Within the pre-P1 band (<= 0.063 deg).
- B2 GATE (Claude's call, two-way door): root CSV byte-identical + pose max rot <= 0.10 deg (about 2x the one-pair floor;
  well under the 0.35 deg a real change produced in P1) + translation <= 0.001 cm. Script: scratchpad pose_floor.py.
- The take genAnim_9d16accf (5 marks) is the STOP/hold/turn take: F-S0b's STOP +43 frames is measured on it.
- NEXT: B2 S3 (clock lift).

## 2026-10-10 — SP2 resumed (lead: "let's go on ragdoll") - component instrument (Claude, not built)
- Added to TheatreRagdollSpike: the SIM component's world loc/rot + the pelvis component-space position per step (log + CSV
  +10 columns); "RAGDOLL PROBE COMPONENT" (did the component move/turn during the run?); "RAGDOLL PROBE BLEND" at ARM
  (bBlendPhysics, bSimulationUpdatesChildTransforms, a.ParallelBlendPhysics, attach parent, noanim flags).
- Partition offered via the console only: a.ParallelBlendPhysics 0 (PhysAnim.cpp BlendInPhysicsInternal swaps the evaluation
  buffers and blends on a task when parallel; serial blends + finalizes inline).
- Read so far (PhysAnim.cpp ~:200-390): simulated bones' bone-space = body world relative to the PARENT's world TM; the root
  bone ('root', no body in PA_UEFN) comes from the anim pose. Consistent IF the component frame is unchanged between the
  blend and the read.

## 2026-10-10 — SP2 component run (lead, 2 runs: ParallelBlendPhysics 1 / 0) -> THE COMPONENT MOVES (Claude)
- Both runs byte-identical (deterministic). a.ParallelBlendPhysics has no effect -> not the parallel blend.
- COMPONENT: the SIM mesh component moved up to 65 cm and turned up to 74 deg (roll -71 by step 72; Z down to -44, under
  the floor), while the pelvis component-space position went from 92 to 282. The component is re-placed during simulation,
  and the pose is inconsistent with it -> a growing oscillation (bone-body gap up to 200 cm).
- Mechanism (source): PhysScene_Chaos OnSyncBodies -> MoveComponent(root body) every sync (~:2703); PhysAnim
  PerformBlendPhysicsBones uses NewComponentTransform = root body * RootBodyData.TransformToRoot (~:191-196).
  FBodyInstance::SetInstanceSimulatePhysics DETACHES a component whose root body starts simulating (BodyInstance.cpp
  ~:2675-2681) - ours is STILL attached to the Collider (BLEND line: attach parent Collider). That deviates from UE's invariant.
- Added (not built): detach=1 - DetachFromComponent(KeepWorld) at ARM, re-attached with the old relative transform at DISARM.

## 2026-10-10 — SP2 detach run (lead, 2 runs: noanim on/off) -> detach does NOT fix it; every switch is a no-op (Claude)
- BLEND line confirms detach took (attach parent None), and noanim on vs off took (bPauseAnims 1/0). Yet the CSV trajectory is
  IDENTICAL to 5 decimals across ALL runs since the component instrument (parallel blend 1/0, detach, noanim on/off).
- So the inconsistent component + pose is produced entirely inside UE's physics -> component sync -> pose blend, under our
  stepping. Animation, attachment and parallel blend contribute nothing. The component tracks the pelvis BODY rigidly
  (offset about 92 cm, as designed); the component-space pelvis does NOT stay constant, as the simulated-root blend path
  would make it.
- Leading hypothesis (unproven): the manual step makes TWO solver steps per frame (our 1/72 + the engine's own dt-0
  AdvanceAndDispatch from FChaosScene::StartFrame). Results marshalling/interpolation (Chaos::UseAsyncInterpolation is
  referenced by the probe) then hands the component sync and the pose blend inconsistent body states. A single real
  step per frame (the normal game path) removes that.
- Falsified so far: floor collision, initial penetration, driver, two anim writers, parallel blend, attachment.
- PROPOSAL to the lead (one-way-ish door, needs a ruling): a THEATRE engine edit in FPhysScene_Chaos::OnStartFrame
  (PhysScene_Chaos.cpp ~:2279-2289) - skip the dt-0 override while a new cvar p.Theatre.EditorWorldPhysics is 1.
  Theatre sets it only for the run (like the fixed-step clock), and the spike gets trials=cvar (no manual stepping).
  No new export. Same pattern as the P0 THEATRE edit.

## 2026-10-10 — GASP ragdoll setup read (lead asked; Claude, from the name tables)
- SandboxCharacter_Mover_Ragdoll: the mesh is on the Ragdoll collision profile all the time; a PhysicsControlComponent runs
  PCA_SandboxCharacter (profiles incl. Ragdoll + a default PhysicalAnimation/kinematic one via DDCVar.CharacterPhysics.DefaultProfile;
  controls Worldspace_Pelvis/Feet, ParentSpace limbs; strengths from anim curves Ragdoll_Strength_*).
- Trigger Ragdoll: capsule profile reset -> SavePoseSnapshot + pose-history override -> SetSimulatePhysics(true) ON THE MESH
  (component level, immediately: "the PCC also sets simulate, but only when it ticks") + SetPhysicsProfile(Ragdoll) =
  InvokeControlProfile + SetConstraintProfileForAll -> queue Mover mode Ragdoll. BP_MovementMode_Ragdoll moves the CAPSULE to a
  "Ragdoll Transform" each tick (the actor follows the ragdoll).
- Ours differs in: (1) SetAllBodiesBelowSimulatePhysics (the component's own bSimulatePhysics stays false); (2) NoCollision
  until ARM; (3) no PCC; (4) the actor never follows. The PCC drives the bodies (active ragdoll); our bodies are already
  right, so the PCC is not a candidate for the POSE bug. (1)+(2) are.
- Added (not built): gasp=1 - Ragdoll profile from spawn + component-level SetSimulatePhysics(true) + blend weight 1 at ARM;
  DISARM now calls SetSimulatePhysics(false). BLEND line logs component IsSimulatingPhysics.

## 2026-10-10 — SP2 gasp=1 run (lead: "no luck") + showsim spike switch (Claude)
- gasp=1 took effect (profile Ragdoll from spawn; component IsSimulatingPhysics 1; note: still attached - SetSimulatePhysics
  did not detach either). CSVs byte-identical to every earlier run (md5 ef72311e for the last three). The pose is a pure
  function of the body states; nothing Theatre-side changes it.
- Lead asked for a run with the hidden mesh made visible on ragdoll, running 7-8 s: added showsim=1 (SIM visible at ARM)
  and hidevis=1 (Manny hidden at ARM), both restored at DISARM. Duration via steps=576 (8 s; the cap is 720). Not built.
- Tooling note: python in the Bash tool hangs this session (also UE's bundled python); patches are going through Edit.

## 2026-10-10 — SP2: BODIES LAND, MESH DOES NOT (lead visual, drawbodies=1) -> forceblend (Claude, not built)
- Lead (showsim/hidevis 8 s): the UEFN mesh goes down, jumps, then floats; Manny follows it exactly. drawbodies=1: the
  physics bodies DO fall to the ground; the mesh does not. CSV 3-8 s: every body still (speed 0), pelvis body Z 30, lowest
  body 7.6; the component parked at Z 45, pitch 35 / roll -102; the drawn pelvis at Z 115-119, wobbling while physics is still
  (an anim pose drawn in a physics-moved frame).
- I wrongly floated "tick gate" as the root cause: ATheatreCharacterProxy::ShouldTickIfViewportsOnly returns true
  (TheatreCharacterProxy.h:243). Retracted to the lead.
- Next: forceblend=1 - Theatre calls USkeletalMeshComponent::BlendInPhysics (deprecated, public; the serial path) on the SIM
  mesh every armed step in the post-actor tick. Refused unless a.ParallelBlendPhysics 0. If the mesh then lies on the bodies,
  the engine's EndPhysics blend is not reaching the pose, and a Theatre-side blend is a fix with no engine edit.

## 2026-10-10 — SP2 ROOT CAUSE (BLENDTRACE) -> the physics pose never reaches the read buffer (Claude)
- forceblend run 1 crashed: the console block's trailing "a.ParallelBlendPhysics 1" ran in the same frame, before the first
  armed step -> parallel path -> FTickFunction::GetCompletionHandle assert. My block bug. The spike now owns the cvar
  (set at console priority after every refusal, restored in Finish) plus a per-call guard.
- forceblend run 2: gap unchanged. BLENDTRACE run: every blend precondition is met (93 bone-space transforms, pelvis weight
  1.000, simulating, not disabled, collision 3), and the pelvis CS is IDENTICAL before and after BlendInPhysics.
- Mechanism (source): the blend writes the EDITABLE half of the double-buffered CS pose; FinalizeBoneTransform flips only
  if bNeedToFlipSpaceBaseBuffers (SkinnedMeshComponent.cpp ~:4902). In an Editor world RefreshBoneTransforms has already
  finalized and flipped the ANIM pose this tick (SkeletalMeshComponent.cpp ~:3351, the WITH_EDITOR "no physics tick group"
  branch), so the flag is clear and the physics pose is written to the buffer nobody reads. The component, though, is moved by
  the scene sync -> the anim pose drawn in a physics-moved frame = "Homelander".
- Fix under test (not built): after BlendInPhysics, USkeletalMeshComponent::ApplyEditedComponentSpaceTransforms()
  (WITH_EDITOR, public) forces one flip.

## 2026-10-10 — SP2 FLIP FIX CONFIRMED (lead: "we did it bud")
- forceblend (BlendInPhysics + ApplyEditedComponentSpaceTransforms) x2 runs, 8 s: pelvis bone-body gap 0.00 cm every step; pelvis rise 0.00; flipped pelvis CS constant (0.69,0.44,92.10). Runs identical. Lead visual: mesh lies on the bodies.

## 2026-10-11 — lead: go on production pose path + trigger + get-up; ALL USD assets will be complex-as-simple
- Note: the cor floor today carries a UE-generated convex hull (flag default); a hull bridges concavities (canal) - complex-as-simple is needed for correct landing. The spike never exercised trimesh contact: one test needed once set. Who sets it (Theatre at load vs pipeline) = research item.
- Dispatched: research agent -> design/78-ragdoll-production.md (trigger notify, CHT_GetUpMontages inputs, ABP/seam needs, actor follow, collision); implementation agent -> stepper + proxy StartRagdoll/StopRagdoll + pose-path tick before VisibleManny + spike prod=1.

## 2026-10-11 — 78 WRITTEN (unreal-engineer; design only, no code/BP/build)
- `.crew/design/78-ragdoll-production.md`: findings table (VERIFIED/INFERRED), architecture, lead BP steps, amended gates
  S2-P1..P10, open questions Q1-Q10.
- CORRECTIONS:
  1. The pose snapshot + pose-history override are GASP's EXIT steps, not trigger steps (comment boxes in
     SandboxCharacter_Mover_Ragdoll).
  2. GASP's mesh runs PhysicsTransformUpdateMode = ComponentTransformIsKinematic (SandboxCharacter_Mover name table). Ours
     runs the engine default, so the component follows the pelvis body (SkeletalMeshComponentPhysics.cpp:4024-4036). That
     makes the snapshot and the pose search meaningless. It must be set before any get-up work.
  3. R71-3b is tautological once Theatre calls GASP's own chooser; S2-P5' replaces it.
- KEY FACTS:
  - 32 montages carry the TriggerRagdoll notify, including the tackle ATTACKERS.
  - CHT_GetUpMontages IN = {MovementMode (row value OnGround = NewEnumerator4), RollingGetup, PoseHistory}; OUT =
    {MontageStartTime}. The caller fills MovementMode, so the seam does not feed the chooser.
  - The ABP snapshot name is "Ragdoll".
  - USD FallbackCollisionType=None gives NO collision, not complex-as-simple (USDGeomMeshTranslator.cpp:568, 1412-1421).
  - The stepper must be one per world and ref-counted (two ragdolls = two steps per frame otherwise).
- BLOCKING: Q1, GASP's capsule yaw rule (Get_RagdollTargetOrientation), is unreadable from the name table and NOT
  guessed. It needs one lead read (doc 78 §4.3a). Trigger + fall can proceed without it.
- The implementation agent's slice must fold in corrections 1-2 and the ref-count rule (doc 78 §8 note).

## 2026-10-11 — doc 78 reviewed; lead RULED Q5-Q10 = defaults ("go with your defaults for Q5-Q10")
- Q5 OnGround in get-up; Q6 hold + card note; Q7 manual stepper (no engine edit); Q8 Theatre translator sets complex-as-simple; Q9 victims only; Q10 measure first. Q1 (Get_RagdollTargetOrientation read) OPEN, blocks get-up. Q2-Q4 defaults pending reads.
- Verified GASP SandboxCharacter_Mover name table carries PhysicsTransformUpdateMode + ComponentTransformIsKinematic. Corrections sent to the running pose-path agent.

## 2026-10-11 — RAGDOLL POSE PATH WRITTEN (unreal-engineer; NOT BUILT, no git)
- NEW `Source/Theatre/{Public,Private}/Physics/TheatreEditorPhysicsStepper.{h,cpp}`: static, refcounted by user (idempotent
  per user), ONE OnPhysSceneStep binding + GFrameCounter guard = one advance per world tick however many proxies (join logged;
  disengage logs peak users + suppressed repeats). Run-scoped: Acquire REFUSED without an FApp fixed step, with
  bTickPhysicsAsync, a standalone solver, or another world bound; NotNeeded for a non-editor-context world (PIE/game). Logs
  ENGAGED / DISENGAGED once each. Unhooks on world cleanup, engine pre-exit, last release, users destroyed without release.
- ATheatreCharacterProxy: StartRagdoll() / StopRagdoll(Why) / IsRagdolling(); UFUNCTION IsRagdoll() (BlueprintPure,
  "Theatre|Animation", == bRagdolling, game thread, not thread-safe); enum += Ragdoll, GetUp (appended, unused yet).
  Start: stepper first (refusal = nothing changed); snapshot profile/collision/object type/responses/parent/socket/relative/
  collider/transform mode; Collider NoCollision; PhysicsTransformUpdateMode = ComponentTransformIsKinematic (life of the
  ragdoll, not permanent: B2 by construction); profile Ragdoll (+QueryAndPhysics, RecreatePhysicsState if no bodies);
  SetSimulatePhysics(true) + blend weight 1; pose path enabled + wired (editor WorldType only). Stop reverses all, re-seats the
  sim mesh, releases. Exit paths: Destroyed, EndPlay, RegisterActorTickFunctions(false), spike DISARM/Finish.
- POSE PATH = TWO FTickFunctions (USTRUCT FTheatreRagdollPoseTickFunction), TG_PostPhysics, registered DISABLED in
  RegisterActorTickFunctions: Blend (prereqs world EndPhysics + SIM primary; calls the empty TickRagdollFollow hook, then
  BlendInPhysics(*this)) -> Flip (ApplyEditedComponentSpaceTransforms, only on a frame whose blend ran) -> VisibleManny
  (prereq added at Start, REMOVED at Stop). No cvar touched: PerformBlendPhysicsBones/BoneSpaceTransforms/FinalizeAnimationUpdate
  are PRIVATE in 5.8 (SkeletalMeshComponent.h:2742-2782), so the parallel path is supported by splitting blend and flip.
- Spike: prod=1 (trials=manual only; refused with forceblend/gasp/detach/noanim) -> ARM = StartRagdoll, DISARM = StopRagdoll;
  manual column = stepper advances; new PRODTRACE lines, per-step VIS-body gap / VIS-SIM delta / pose flips, CSV +3 columns,
  "RAGDOLL PROBE VISIBLE" (S2-P2b + same-frame test + S2-P3 counts).
- DIVERGENCES from doc 78 (reported): two ticks + no cvar (doc: one tick + owned cvar, serial); transform mode scoped to the
  ragdoll (doc: always); registration in RegisterActorTickFunctions (doc: SetupDualRig); IsRagdoll keyed on bRagdolling (doc:
  seam Mode == Ragdoll) because writing the seam without the follow zeroes GetAnimVelocity/GroundLocation; driver not frozen
  by StartRagdoll (spike freeze=1 does it). Follow NOT built (Q1).
- NEXT (lead): build; run prod=1 x2 (showsim/hidevis, then Manny visible); read POSE (<= 0.5), COMPONENT (still), VISIBLE
  (S2-P2b PASS, same frame, 0 misses), CUBE/VERDICT (RIGHT DT), DISENGAGED (peak 1, suppressed 0); then B2 baseline bake.

## 2026-10-11 — PROD POSE PATH VERIFIED (lead: "visually fine")
- Baseline bake-20261011-102909.csv md5 5ec6733d = P5 baseline (S2-P9 PASS: BP seam edit + pose path change nothing outside a ragdoll). Read-back 0.0122 cm.
- prod=1, two runs (showsim/hidevis and Manny visible), numbers identical run to run:
  - STEPPER ENGAGED/DISENGAGED, 576 advances, peak users 1, suppressed 0, users still listed 0.
  - START: transform mode 1, stepper STEPPING, pose path LIVE; VisibleManny prereqs [SkelComp, proxy(flip tick)]. STOP: 0 simulating, collision/collider restored.
  - POSE gap 0.00 cm; COMPONENT still (expected, kinematic); CUBE inferred dt 0.0138744 (RIGHT DT); S2-P1 79.2 cm PASS; S2-P3 flip/advance misses 0/0.
  - VISIBLE S2-P2b "FAIL 1.70 cm" = METRIC ARTIFACT: retarget maps pelvis VIS_cs = 1.033*SIM_cs + (0,0,-1.0) (hand-fit from CSV, residual 0.002 cm at step 30; previous-step pairing ~1.6 cm off). Same frame.
- Spike edits (unbuilt): VISIBLE-FIT line (least-squares k,o in SIM comp frame; residual vs this/prev step; gate <= 0.10 cm + all moving steps nearer this step). COMPONENT and ENERGY wording de-staled.
- FINDING for collision policy B: doc 78 §3 hook (FTheatreGeomMeshTranslator) would MISS collapsed props — sc_02 props are collapsed by the Xformable translator (log "Xformable::CreateAssets collapsesAssets=1"), whose UpdateComponents is not ours; and SetupSimpleCollision runs inside the async build chain, after Super::CreateAssets returns, resetting the flag. Proposed: stage-level pass from FTheatreModule's existing OnActorLoaded/OnPrimChanged bindings (Theatre.cpp:296/365) + an idempotent pass in StartRagdoll.
- 2026-10-11 collision policy B WRITTEN (unbuilt) as a stage pass: NEW Public/Physics/TheatreStageCollision.h + Private/Physics/TheatreStageCollision.cpp (ApplyComplexAsSimple sync + RequestPass debounced next core tick; cvar Theatre.Stage.ComplexAsSimple kill switch; console Theatre.Stage.ApplyComplexAsSimple). Hooks: Theatre.cpp HandleUsdStageActorLoaded + HandleUsdPrimChanged (every change), TheatreStageRefreshLibrary retranslate (sync), StartRagdoll safety net (logs only if it had to switch = a hook missed). Skips bNeverNeedsCookedCollisionData / NoCollision setups; cooks only if trimesh missing (cor floor already has 1 cooked trimesh -> flag-only). Lead 2026-10-11: point instancers (ISM/HISM) = BG foliage, no collision, "ignore for now" -> excluded. Expected proof: GROUND probe trace flag 3/effective 3, SIMPLE trace Z 15.000 (was hull 15.041), cube rest Z ~30.000 (was 30.041); baseline md5 must stay 5ec6733d.

## 2026-10-11 — collision policy B VERIFIED + rulings
- Lead build: stage pass on load "components 259, body setups 253: switched 253 (cooked 1), already 0, no collision 0 | physics rebuilt on 259"; each block's console pass "switched 0, already 253" (load hook did it); no "(ragdoll start)" line (safety net idle).
- GROUND probe: trace flag 3 effective 3; SIMPLE trace Z 15.000 (was hull 15.041). CUBE rest Z 30.000 (was 30.041) -> bodies land on the triangles. S2-P7 (flat floor) PASS.
- Baseline bake-20261011-110129.csv md5 5ec6733d (unchanged); read-back 0.0122 cm. S2-P9 PASS.
- VISIBLE-FIT: VIS_cs = 1.0331*SIM_cs + (0,0,-1.000), residual 0.0000 cm, 64/64 moving steps nearer THIS step (prev-step max 3.533 cm). S2-P2b PASS. POSE 0.00 cm. Both runs identical.
- Only pre-existing ensures in the log (NativeGameplayTags Foley x2, EditorModeToolsSingleton, USDLevelSequenceHelper:1586 ParentNode, cv2 missing).
- RULED (lead 2026-10-11): ragdoll determinism tolerance = pelvis within 0.5 cm and 1 deg across two launches ("yes to 0.5 cm / 1°").
- RULED (lead 2026-10-11): start B2 S3 in parallel with the ragdoll fall-on-command spike ("start B2 S3 in parallel").
- Dispatched: agent B2-S3 (baker files + TheatreShotSimSession.* only) and agent SP2-trigger (TheatreRagdollSpike.cpp + TheatreCharacterProxy.* only). Disjoint files.

## 2026-10-11 — B2 S3 WRITTEN, UNBUILT (unreal-engineer; no build, no git)
- Files: `Private/Blocking/TheatreShotSimSession.{h,cpp}` (rewritten from the S2 shell), `Private/Blocking/TheatreGenAnimBaker.cpp`,
  `Public/Blocking/TheatreGenAnimBaker.h` (ONLY the two private decls `BindCancelEvents`/`UnbindCancelEvents` removed; every
  public signature identical). `TheatreShotSimCommon.*`, `TheatreGenAnimBakeCommon.*`, Build.cs: untouched.
- MOVED into `UTheatreShotSimSession` (its `FShotSimRun`): FFixedStepClock engage (`Begin`) / restore (`RestoreClock`, same
  "  fixed time step restored to %d, %.6fs." line); post-tick + core-ticker registration (Begin registers the BAKER's own
  delegates, bound to the baker - nothing extra runs inside the post-tick); the 8 cancel bindings (verbatim, now forward to
  `FShotSimClient::OnCancel` = baker `OnCancelEvent`, same reason strings); undo barrier push/pop; commit flag
  (`MarkCommitted` / `RefuseCancelIfCommitted`, same warning line); deferred-abort slot (`SetPendingAbort` / `HasPendingAbort` /
  `GetPendingAbort` by value / `ClearPendingAbort`).
- Baker keeps: phase-aware `OnCancelEvent` (verify-only stop first, then the session's committed refusal, then Abort),
  `Abort` (`check(!committed)` via the session), `Finish` (StopSimulation -> `Session->End()` [unbind -> barrier -> ticker ->
  drop session run] -> `Run.Reset()` -> END log -> progress 1.0 -> OnBakeFinished), `StopSimulation` (session unhook -> proxies ->
  session restore), every post-tick / spawn / finalize / verify body. `Run = R` now set immediately BEFORE `Session->Begin`
  (was: after Engage, before the bindings); on a Begin refusal Run is dropped again.
- NEW log lines (additive only): "  shot-sim session: begin <take> (clock engaged at 0.013889s)." (before "FApp fixed step
  now"), "  shot-sim session: end <take>." (between "fixed time step restored" and "=== GenAnim.Bake END"), and a Warning
  "shot-sim session: <take> still running at shutdown - releasing ..." only if the session deinitialises with a run the
  client did not end. New refusal strings (unreachable in practice): "no UTheatreShotSimSession editor subsystem.",
  "a shot-sim session for <key> is already running.".
- Shutdown order (S2 risk): session `Deinitialize` with a live run calls the client's cancel ("editor subsystem shutting
  down", same as the baker's own) and then `End()`s whatever is left; every baker access to the session is null-guarded.
- DEFERRED: S4 skeleton, S5 spawn/seed/teardown, the S2 placeholders in `FShotSimClient` (Spawn/Step/Finalize/PreRollSteps)
  and `FShotSimRun` (counters/progress/determinism) still unused. No new CVars; fingerprint code untouched.
- Line drift vs doc 76 (pre-edit file, 2391 lines): Engage :1021 (doc :1111), bindings :1033-1044 (doc :1123-1134), Bind/Unbind/
  OnCancelEvent :1056/:1107/:1129 (doc :1146/:1197/:1219), StopSimulation :1199 (doc :1289), Abort/Finish :1215/:1226
  (doc :1312/:1316), PendingAbort consume :1899 (doc :1897), commit :2171 (doc :2161). No doc-76 claim in S3 scope found false.
- NEXT (lead): build; gate block + cancel blocks from the S3 report; md5 5ec6733d, READBACK PASS, determinism PASS.

## 2026-10-11 — SP2 fall-on-command WRITTEN, UNBUILT (unreal-engineer; no build, no git)
- FILES: `Source/Theatre/Public/Actors/TheatreCharacterProxy.h`, `Source/Theatre/Private/Actors/TheatreCharacterProxy.cpp`,
  `Source/Theatre/Private/Blocking/TheatreRagdollSpike.cpp`. Stepper untouched (no change needed). Baker / ShotSim / MontageSpike untouched.
- PROXY:
  - `StartRagdoll(const FTheatreRagdollTrigger* = nullptr)` (old call sites compile). GASP T6 order: stepper (refusal = nothing
    changed) -> [after the last refusal] stop active montages if the trigger says so (`Montage_StopWithBlendSettings(MontageBlendOut)`)
    -> profile + simulate -> nav driver StopMovementImmediately + tick off (doc 78 §2.2 step 2, prev tick snapshotted) -> pose path ->
    seam `Mode = Ragdoll` LAST (first velocity/ground = what the pawn reported at the trigger). Injury state logged only.
  - `TickRagdollFollow` FILLED, location only: collider to the pelvis BODY XY, base on `TheatreGround::TraceStageGround` under it
    (+50/-300 cm, complex, driver's ignore lists); `SetWorldLocation(.., no sweep, ETeleportType::None)` = simulated bodies untouched
    (PhysAnim.cpp:653-655), no anim-dynamics reset. Yaw/roll/pitch untouched (Q1). Runs in the blend tick BEFORE the blend (the blend
    reads GetComponentTransform, PhysAnim.cpp:182). Writes seam Velocity (follow delta / dt) + GroundLocation. Miss = Z held, counted.
  - `TickRagdollRest`: doc 71 / doc 78 §2.7 default (Q2 unread): pelvis < 2 cm/s AND all bodies < 10 cm/s for 0.5 s of steps; 6 s cap
    warns. Logs `RAGDOLL [..] AT REST at ragdoll step N (quiet since M)`. Recorded only, no exit.
  - `FTheatreRagdollStats` (`GetRagdollStats()`): steps, follow steps/misses, max follow step, S2-P10 body-drag, rest onset/step.
  - StopRagdoll now also restores: nav driver tick, seam (if still Ragdoll), and the sim mesh's PHYSICS STATE (see GAP 1).
  - `IsRagdoll()` still keyed on bRagdolling; the seam is now written in step with it.
- SPIKE (prod=1 only for the new options; the passing block's default `trigger=now` path is unchanged in flow):
  - `trigger=now|N|notify`, `montage=<path>`. notify: trigger read OFF THE ASSET at the command (class-name match up the chain for
    `BP_AnimNotify_TriggerRagdoll_C`, exactly one on the montage track, none on segment sequences; StopActiveMontages /
    MontageBlendOut / Ragdoll_InjuryState by reflection), refusals before anything engages; `_A` montages refused (Q9 RULED).
    Play at step 0 (asset blend-in), driver frozen, harness = montage consumer (live root motion + Traversing seam) until
    pos >= notify time; that step = record step 0 = ARM (all existing probes measured from the trigger). Post-trigger root motion
    drained + discarded.
  - New lines: TRIGGER, MONTAGE PLAY / MONTAGE w=, TRIGGER REACHED, SEAM (first ABP fetch after Start, with state machines), RAGDOLL
    PROBE SEAM / FOLLOW / REST, RAGDOLL DETERMINISM (+ compare vs `Saved/TheatreGenAnim/spike/ragdollspike-determinism-<keyhash>.txt`,
    0.5 cm / 1 deg RULED), RAGDOLL RESTORE CHECK (21 proxy fields before Start vs after Stop, on every disarm), CANCEL requested.
    CSV +10 columns (pelvis body quat, collider xyz, follow xy err, abp mode). COMPONENT line: in prod, only a TURN is suspect.
  - `Theatre.GenAnim.RagdollSpike.KillProxy` (proxy-destroyed exit path). A stage OnStageChanged mid-run aborts the run.
- MONTAGE CHOSEN: `AM_M_relaxed_ragdoll_shove_stand_F_V` (default for trigger=notify): victim, standing start, one of the four S2-P5'
  shoves. Its name table carries `BP_AnimNotify_TriggerRagdoll_C` / instance `BP_TriggerRagdoll_C` and `DefaultSlot`; also
  `BP_NotifyState_MMI_MotionWarping` + `RootMotionModifier_SkewWarp` (no warp target is pushed - the harness consumes root motion
  directly, so no warp applies). NOTIFY TIME: NOT readable from the name table (a tagged float); the TRIGGER line logs it at runtime.
  The notify's property names in the BP are `StopActiveMontages`, `MontageBlendOut`, `Ragdoll_InjuryState` (doc 78 T3 lists the
  display names "Stop Active Montages" etc.; §2.5 has the right ones).
- GAPS FOUND + FIXED (S2-P6):
  1. StopRagdoll restored a NoCollision PROFILE by name; when the profile already carries NoCollision, SetCollisionEnabled is skipped,
     EnsurePhysicsStateCreated (PrimitiveComponent.cpp:998-1006) never runs, and the bodies StartRagdoll instantiated stayed in the
     scene as kinematic collisionless particles. Now RecreatePhysicsState if there was no physics state before Start.
  2. Spike DISARM re-enabled the frozen driver BEFORE StopRagdoll; with StopRagdoll now restoring the driver's pre-Start tick (frozen
     by the spike) it would have left the driver OFF. DISARM now calls StopRagdoll first, then the spike's own restores.
  3. The montage stop runs after the last refusal (a stopped montage cannot be restarted by a rollback).
- TIMING NOTE: StartRagdoll runs in the post-actor tick of the crossing step, so the first simulated step is the next tick; GASP's
  notify ragdolls inside the crossing frame. One step later than GASP, inside doc 78 §2.5's +-1 step.
- DEFERRED: get-up / chooser / snapshot / pose-history (Q1); follow yaw + freeze frames (Q1); PIE/game worlds have no follow / rest
  (pose path is editor-only); a stage reload does not end a production ragdoll (only the spike aborts on it); S2-P10 is a same-frame
  read (catches a teleport, not a kinematic target); cross-launch determinism unmeasured until the lead's two-launch run.
- NEXT (lead): build; run the trigger=notify block, restart the editor, run it again (DETERMINISM vs previous); the cancel block +
  separate Cancel paste; the passing trigger=now block (POSE 0.00 / VISIBLE-FIT PASS, COMPONENT now "no turn" + follow move); B2 baseline
  bake md5 5ec6733d.

## 2026-10-11 — B2 S3 PASSED; SP2 notify trigger aborted (fixed, unbuilt)
- B2 S3 (lead build, 06:42 launch): 4 completed bakes (v022-v025), root CSV md5 5ec6733d on all four; root determinism PASS 0.0000 cm; READBACK PASS 0.0122 cm; pose floor v019 vs v025 = 0.046939 deg / 0 cm (== the P5 floor; gate <= 0.10 deg / 0.001 cm). Clock "was 0, 0.033333s" -> "restored to 0, 0.033333s" on every bake incl. cancels. Cancels B (0.0s), C (4.4s, run 0), D (26.2s, run 1): END FAILED cancelled by user, nothing written. E: verify ABORTED by user, END OK ACTIVE (expected). Final block A started cleanly. B2 S3 PASSED.
  - pose_floor.py needs the ENGINE's Python 3.11 (Engine/Binaries/ThirdParty/Python3/Win64/python.exe): the scratchpad usd-core wheel is cp311; add_dll_directory(<scratchpad>/usdcore/pxr).
- SP2 trigger=notify ABORTED twice at step 78: "AM_M_relaxed_ragdoll_shove_stand_F_V is no longer active ... before its notify time 1.1026 s". Root cause: montage length 1.3333 s, auto blend-out 0.25 s -> blend-out starts 1.0833 s = step 78; GetActiveInstanceForMontage drops blending-out instances (DesiredWeight 0); GASP's notify sits inside the blend-out. FIX (Claude): GetInstanceForMontage at both sites.
  - Also: notify properties "not found by name" - the BP variables' FNames carry spaces ("Stop Active Montages"); FIX: loose match ignoring spaces/underscores/case.
  - R2's cancel landed before the trigger ("NOT a mid-ragdoll cancel"); R3/R4 not run. All SP2 runs pending re-run.
- NEXT: dispatched B2 S4 (post-tick skeleton move = THE GATE) to an agent; ragdoll re-run blocks to the lead.

## 2026-10-11 — B2 S4 WRITTEN, UNBUILT (unreal-engineer; no build, no git)
- Files: `Private/Blocking/TheatreShotSimSession.{h,cpp}`, `Private/Blocking/TheatreGenAnimBaker.cpp`, `Public/Blocking/TheatreGenAnimBaker.h`
  (PRIVATE section only: `OnWorldPostActorTick` decl replaced by `SimTickGate` / `SimSample` / `SimCaptureSample` / `SimStep`,
  plus a `struct FShotSimRootSample;` forward decl; every public signature identical). `TheatreShotSimCommon.*`,
  `TheatreGenAnimBakeCommon.*`, spikes, proxy, Build.cs: untouched. No new CVars; fingerprint code untouched.
- MOVED into the session (`UTheatreShotSimSession::OnWorldPostActorTick`, registered by Begin at the same moment the baker's
  was): the early-outs (world / pending abort / bDone), LastTickWall, strict off-dt accounting + its abort text, the
  `Tick = WorldTicks++` / `Step = Tick - (PreRollSteps - 1)` counter and pre-roll skip, the Root / SpeedCmS / Gait / Leg arrays,
  the sample-alignment assert (now against the session's own capture count, same text), and the per-step root CSV
  (`FShotSimRecording::WriteRootCsv`, called from the same point in Finalize, same bytes, same log line). State lives in
  `FShotSimRecording { Dt, FShotSimTrack Tracks[2] }`, created in Begin, SHARED with the baker (`R->Recording`) so Finalize
  can read it after StopSimulation and it survives a session-first shutdown. Off-dt counters armed in Begin at (float)Dt.
  Baker spawn now calls `Session->BeginTrack(RunIndex, bCaptureFrames, Now)` where it used to set LastTickWall.
- DEVIATION from the brief's single `(Step, DeltaSeconds)` callback: FOUR client hooks, called in the pre-S4 order -
  TickGate (phase + proxy parts, before off-dt) -> Sample (P3 step-0 capture gate, then driver root state, before anything is
  recorded) -> CaptureSample (Frames.Add + RecordedMesh, after the alignment assert) -> Step (the body: t=0 move, actions,
  legs, approach, settle, hard cap, progress). Reason: since P3 the capture gate sits between the pre-roll skip and the record,
  and the recorded values are the driver's - one callback after the skeleton would reorder doc 76 section 4.2 items 7/8.
- Baker keeps: every character statement verbatim (aborts now returned as OutAbortReason instead of SetPendingAbort; `S.bDone =
  true` is now `Done`), Frames / RecordedMesh, OnPathFinished (reads the track's WorldTicks), spawn, stall guard (reads the
  track's LastTickWall), MeasureMarks / CheckStopMarkHeights / CompareRoots (read the tracks), Finalize/write/record/activate/verify.
- NEW strings (additive, unreachable in practice): Begin refusal "the shot-sim client supplied no per-step hooks (TickGate /
  Sample / Step).", abort "the shot-sim client could not capture a pose sample.". No new log lines on the normal path.
- DEFERRED: S5 (spawn gate, seed, script window, LOD/gait, live-proxy check, teardown, AbandonRerun / re-solve), the stall guard
  itself, determinism orchestration, Range/settle/hard-cap parameterisation, island TODOs (Tracks[2] by RunIndex).
- Line drift (pre-S4 file, 2364 lines -> 2436): post-tick :1333-1593 (doc 76 :1458-1683) -> session .cpp :275 + baker hooks
  :1399/:1415/:1466/:1485; CSV :2114-2128 (doc :2134-2148) -> session .cpp :360, called at baker :2200; off-dt arming :1045
  (doc :1116-1119) -> session Begin; spawn LastTickWall :1978 -> BeginTrack :2059; OnPathFinished :1285 -> :1318; OnCoreTick
  :1835 -> :1913. Doc 76 4.2 item 8's per-step order predates P3's capture gate (stale, not false).
- NEXT (lead): build; re-run the S3 gate block (md5 5ec6733d, row count, determinism PASS, READBACK PASS, pose floor) and
  the cancel blocks C (run 0, mid-sim) and D (run 1, mid-sim). No new cancel test: S4 does not touch the cancel / abort path, and
  pre-roll is a counter (not a phase); a separate paste cannot be timed into its ~36 frames anyway.

## 2026-10-11 — SP2 notify trigger runs: trigger + exits PASS; START-POSE BUG found + fixed (unbuilt)
- Lead ran R1, R2+cancel, R3+KillProxy, R4 (no Block A: B2 S4 stays WRITTEN, NOT VERIFIED; S5 must not start on it).
- PASS: notify props now read (StopActiveMontages 1, MontageBlendOut 0.300 s, injury 'NewEnumerator0'); TRIGGER REACHED step 80 (pos 1.1111 >= 1.1026, overshoot 0.0085 s); SEAM 576/576 Ragdoll, ABP SM "In Ragdoll / Ragdoll On Ground"; FOLLOW PASS; REST step 163; POSE 0.00; VISIBLE-FIT PASS; RESTORE CHECK 21/21 on trial end x2 and mid-fall cancel (step 22); KillProxy: stepper 0/0 released by Destroyed. Stepper users 0 every exit.
- BUG: R1 (shove) and R4 (trigger=now) ended at the SAME pelvis (199.7937, 543.6194, 29.7454), same rest step 163. R1 s=0 pelvis bone=body (202.05,552.42,57.41) (shove pose, actor moved 67.72 cm by root motion); s=1 pelvis body (266.623,541.006,106.924) = R4's s=1 exactly -> the ragdoll started from the SPAWN pose at the SPAWN spot (follow jumped 67.9 cm; "pelvis RISE 49.5 cm"; seam velocity 4892 cm/s).
  - Cause: bodies existed before Start ("physics state was 1") and followed the anim as kinematic TARGETS, which only the solver integrates; editor world = dt 0 until the stepper engages, so physics-side particles stayed at their creation pose. Game-thread reads (the probe's "pelvis body") return the target, so s=0 looked right. trigger=now never saw it (pose at step 0 == spawn pose).
  - FIX (Claude, proxy StartRagdoll): UpdateKinematicBonesToAnim(GetComponentSpaceTransforms(), TeleportPhysics, false, DisallowDeferral) right before SetSimulatePhysics(true).
  - FINDING (open): teleport carries no velocity -> the shove's momentum is not handed to the ragdoll (GASP's bodies carry kinematic velocity). Needs per-body velocity from the anim delta; design call.
  - S2-P1 (>=50 cm drop in 1 s) is not meaningful for the shove clip (pelvis already ~57 cm at the trigger).
- Determinism reference files now on disk (f706d913 = R1 config, a16f6b0f = R4 config) were recorded WITH the bug: the next R1 will "compare" against a buggy reference -> delete f706d913 before the launch-2 comparison.

## 2026-10-12 — B2 S4 PASSED; start-pose fix VERIFIED; momentum hand-off WRITTEN (unbuilt)
- B2 S4 (Block A): bake-20261012-090350.csv md5 5ec6733d; determinism PASS 0.0000 cm; READBACK PASS 0.0122 cm; pose floor v019 vs v026 0.046939 deg / 0 cm; 3 warnings (same as every bake). B2 S4 PASSED. S5 unblocked.
- Start-pose fix VERIFIED: R1 step 0 pelvis z 57.41 (shove pose), no follow jump (component move max 19.0 cm, was 67.9), pelvis RISE 0.00 (was 49.5), final pelvis (193.13, 559.23, 28.14) != R4's. R1 twice in-process: 0.0000 cm / 0.0000 deg.
- R4 vs yesterday's reference: 8.72 cm / 15.4 deg, rest 163 -> 230: EXPECTED (yesterday's R4 also started from the stale creation pose); S2-P1 79.6 cm PASS.
- Lead visual: "a very visible pause between the fall animation ending and the ragdoll triggering ... froze mid fall". Confirmed in CSV: pelvis starts at 0 cm/s and gains exactly g*dt per step (8.6, 23.6, 35.8 ... cm/s): free fall from rest.
- FIX (Claude): ATheatreCharacterProxy::CaptureRagdollPrevPose() (world bone snapshot + GFrameCounter); StartRagdoll after SetSimulatePhysics sets each body's linear + angular velocity from (current - snapshot)/dt when the snapshot is from exactly the previous frame; logged as "momentum ..." in the START line. Spike calls CaptureRagdollPrevPose every montage step before the trigger. Production TODO: the proxy must capture by itself while a trigger is pending (no spike).
- Determinism references deleted (f706d913 R1 pre-momentum; a16f6b0f R4 - the latter was valid, re-records on the next R4).

## 2026-10-12 — momentum hand-off VERIFIED; SP2 determinism gate PASSED; blend-out jerk fix WRITTEN (unbuilt)
- START line: "momentum from the anim's last step (dt 0.013889 s): 23 bodies, fastest calf_l 375.1 cm/s". Pelvis moving from step 1 (v=(93,11,-103) cm/s). Rest onset step 70 (was 157 at rest-start).
- CROSS-LAUNCH DETERMINISM (ruled 0.5 cm / 1 deg): R1 launch 2 (091930) vs launch 1 (091340): 0.0000 cm, 0.0000 deg, rest 70 vs 70 -> PASS. Gate S2 determinism CLOSED for this config.
- Lead visual: "definite improvement. the jerk still exists though ... about 4-5 frames". Diagnosis: pelvis step-1 velocity +93 cm/s in +X while the root motion ran ~-79 cm/s in -X -> direction reversal at the hand-off. Cause: the shove's auto blend-out (0.25 s) starts at 1.0833 s (step 78), before the notify at 1.1026 s (step 80): the last 2-3 steps blend toward the standing pose, corrupting both the trigger pose and the one-step velocity.
- FIX (Claude, spike): after Montage_PlayWithBlendSettings, FAnimMontageInstance::bEnableAutoBlendOut = false on the played instance (per instance; asset untouched). Deliberate deviation from GASP (~1 frame of the same blend at 60 fps). Production must do the same when it plays a ragdoll-tagged montage.
- MONTAGE line now logs instance weight, BLENDING OUT, SIM pelvis world + velocity per step (compare the last montage step with ragdoll step 1).
- R1 determinism reference f706d913 deleted again (config output changes).

## 2026-10-12 — blend-out fix VERIFIED: hand-off continuous
- MONTAGE w=76..80 weight 1.000, no BLENDING OUT; last montage step pelvis v=(-136.3, 11.1, -170.1) cm/s; ragdoll step 1 v=(-122.5, 20.9, -190.7), step 3 (-135.9, 16.0, -215.5): same direction and magnitude, gravity added. (Before the fix: +93 cm/s in +X at step 1.)
- momentum: 23 bodies, fastest hand_r 392.6 cm/s. Rest onset step 79. POSE 0.00, VISIBLE-FIT PASS, FOLLOW PASS, RESTORE 21/21.
- Cross-launch determinism R1 (093213 vs 092741): 0.0000 cm / 0.0000 deg, rest 79 vs 79 -> PASS.
- SP2 status: trigger, seam, follow (location), rest, exit paths, determinism, momentum hand-off DONE. Get-up blocked on lead read Q1 (Get_RagdollTargetOrientation). Production TODOs: proxy self-captures the prev pose while a trigger is pending; production montage playback disables auto blend-out for ragdoll-tagged montages.
A8 DONE: tools before 179 -> after 179 (+0 added, -0 removed)

## 2026-10-12 — lead rulings + dispatch (C4/C1/W0/A8 pulled ahead of the B gate)
- RULED (lead): rename is out of scope for now ("renaming a prim is horrendously complex within the pipeline ... traversing all shots in the scene and identifying the overrides there and then renaming it there as well. i would not like to do this right now"). -> A7 (prefix-rewrite helper) DROPPED by Claude as moot; the ORPHANED "re-point" repair rule (§7a OQ-Q17) stands. Note: a real rename must also rewrite per-shot overrides, which A7's design never covered.
- RULED (lead): M1, SP4, SP3 -> the lead does them himself from a steps doc (doc 79, being written). Doc 79 also lists the doc 78 §4.3 BP reads (Q1-Q4).
- RULED (lead): ragdoll prev-pose self-capture -> folded into F3 ("8. ok").
- RULED (lead): C4, C1, A8, W0 go now; the get-up goes now.
- Dispatched: B2 S5 (unreal), C4 (unreal), A8 (python, DONE: no-op, 179 tools before/after; CLAUDE.md's "94 tools" is stale), get-up spike (ue5-rd-expert; Q1 yaw rule pluggable/UNVERIFIED unless read conclusively from the uasset), doc 79 (docs-writer). C1 + W0: spawn-gate refused (5th same-type spawn in 30 min) -> queued as ONE consolidated unreal-engineer run.

## 2026-10-12 — B2 S5 WRITTEN, UNBUILT (unreal-engineer; no build, no git)
- Files: `Private/Blocking/TheatreShotSimSession.{h,cpp}`, `Private/Blocking/TheatreGenAnimBaker.cpp`. `Public/Blocking/TheatreGenAnimBaker.h`
  UNTOUCHED (S5 hooks are lambdas inside StartBake + file-static helpers; no private decl needed). `TheatreShotSimCommon.*`,
  `TheatreGenAnimBakeCommon.*`, spikes, proxy, Physics, Build.cs: untouched. No new CVars; fingerprint code + constants untouched.
- MOVED into the session (`TickSimulation` / `SpawnTrack` / `AbandonRerun` / `AbortRun` / `StopSimulation` / `DestroyProxy`):
  the whole AwaitSpawn / Simulating block of the baker's OnCoreTick, in order: deferred-abort consumer (run > 0 = abandon,
  else abort; copy of the slot), world-gone abort, spawn gate (IsCurrentFrameOnFixedStep, per-run SpawnWaitFrames,
  GSpawnGateMaxFrames abandon / abort), RNG seed 0x7EA7 (Rand + SRand) immediately before the spawn, the
  GAllowActorScriptExecutionInEditor window around the spawn only, live-proxy == 1 check, SetForcedLOD(1) sim (+ visible on
  dual), SetForcedGaitIndex(leg-1 gait), the "[run N] proxy ... spawned" line, the stall guard (GStallWallSeconds abandon /
  abort), the run 0 -> run 1 switch, AbandonRerun ("re-run ABANDONED: ..." warning, destroy, clear slot, -> complete), and
  proxy teardown (DestroySimProxy -> DestroyProxy; StopSimulation order unhook -> proxies -> restore). The session now
  registers its OWN core ticker in Begin (same moment / slot as the baker's was) and calls the client's CoreTick only from
  the tick after the simulation completes (= the pre-S5 Finalize tick). Proxy pointer / SpawnWaitFrames / WallStart moved
  from FSimRun to FShotSimTrack. Session End() now also destroys proxies (backstop when the session deinitialises first).
  Post-tick gains an early-out on the session phase != Simulating (replaces the baker TickGate's phase check; only returns
  where the old path also did nothing).
- Client hooks ADDED (S4 style, each justified in the header): PrepareRun (the re-solve, before the seed), Spawn (spawn
  params + returns the proxy; outputs forced gait + capture flag), OnTrackStarted (baker Phase = Simulating + 0.05 progress),
  OnTrackDone (the "[run N] done" line - it prints the driver's settle step), ReleaseProxy (unbind OnRequestFinished before the
  destroy), Abort (baker Abort), OnSimulationComplete (abandon result -> DeterminismResult + Warnings; Phase = Finalize);
  plus Client.NumRuns. Baker keeps R->Phase / R->RunIndex as MIRRORS set by these hooks at the pre-S5 assignment points.
- Baker keeps: re-solve body (PrepareSimRun), spawn params (SpawnSimProxy), ReleaseSimProxy, LogSimRunDone, CompareRoots,
  bDeterminism / DeterminismResult, Finalize / write / record / activate / verify, settle predicate, range, hard cap.
- NEW strings (additive, unreachable in practice): Begin refusals "the shot-sim client supplied no run hooks (Spawn / Abort /
  OnSimulationComplete / CoreTick)." and "the shot-sim client asked for %d runs ..."; Spawn "spawn failed (the baker went
  away)."; Warning "shot-sim session: the client did not end <key> after an abort (...) - releasing its clock, hooks and
  proxies.". No new lines on the normal path; every moved line keeps text + LogTheatreGenAnimBake.
- DEFERRED: S6 (adapter hygiene, Finalize as the session's callback, GetActive* forwarding, collapse the Phase/RunIndex mirrors,
  consider a client interface instead of 11 TFunctions), B3 (range / settle / hard cap), progress plumbing.
- Line drift (pre-S5 baker 2436 lines -> 2376): OnCoreTick AwaitSpawn/Simulating :1925-2098 (doc 76 :1880-2037) -> session
  .cpp TickSimulation :467 / SpawnTrack :539 (seed :559, script window :564-568, live-proxy :594, LOD :610/:616, gait :619) /
  AbandonRerun :650; DestroySimProxy :1167 + StopSimulation :1195 (doc :1265/:1289) -> session :261/:278, baker StopSimulation
  :1308 forwards; re-solve -> baker PrepareSimRun :645; spawn params -> SpawnSimProxy :668; client wiring StartBake :1175-1234.
  No doc-76 claim in S5 scope found false.
- ISLAND TODOs noticed (unchanged, now in the session): LiveProxies != 1 (SpawnTrack); RunIndex is a re-run index, not a
  member (FShotSimRun::RunIndex, Tracks[2]); OnPathFinished cannot identify its proxy; stray-proxy refusal at StartBake.
- NOT exercised by the gate: AbandonRerun (any cause) - only reachable on a re-run failure; reviewed by reading only.
- NEXT (lead): build; gate block (md5 5ec6733d, rows, determinism PASS 0.0000, READBACK PASS 0.0122, pose floor, FRESH take);
  cancel B (spawn, same paste), C (run 0), D (run 1); then a second gate bake (also proves no stray proxy was left).

## 2026-10-12 — CLIMB TOP early-stop model WRITTEN (Claude, unbuilt; lead: "do the climb top fix too")
- TheatreMontageSpike.cpp CLIMB TOP (spawn check): the clip's end is now modelled at its STOP position = the earliest BP_NotifyState_MontageBlendOut window start on the montage (GASP's stopper; the descent hook skips it only while airborne, and on the top the root is grounded), else its own auto blend-out; travel via OfflineRm(Into, 0, StopPos). The full-clip end is still logged, with a warning when the box relies on the early stop. RECLAIM already logs the real stop pos for comparison.
- Test: the 1 m walk mantle on the DEFAULT box (boxat=500 boxd=200, x1 573.2 1214.6) which was refused on 10-10; expect no refusal, RECLAIM stop ~1.68, S1C-P1..P3 as before; then runs=2 (S1C-P4) and p7slot (S1C-P5) close the 1 m mantle.
- B2 S5 WRITTEN, UNBUILT (agent report): 11 client hooks (smell; S6 to fold into an interface), stall guard moved too, baker Phase/RunIndex mirrors to remove in S6. Gate bake + cancels B/C/D + a clean re-bake required.
- C1 + W0: spawn gate refused a new unreal-engineer twice -> handed to the S5 worker as one continuous run.

## 2026-10-12 - C4 WRITTEN, UNBUILT (Blocking mode shell)
- New (TheatreEditor only): `Public/Blocking/TheatreBlockingMode.h`, `Public/Blocking/TheatreShellPanelSnapshot.h`; `Private/Blocking/{TheatreBlockingMode,TheatreShellPanelSnapshot}.cpp`, `STheatreBlockingTopBar.{h,cpp}`, `STheatreBlockingTray.{h,cpp}`, `STheatreBlockingDock.{h,cpp}`.
- Edited: `TheatreEditor.{h,cpp}` (coordinator tick, Esc, 3 overlay visibility lambdas, toolbar args, Startup/Shutdown), `STheatreViewportToolbar.{h,cpp}` (Blocking button). TheatreCameraConsole NOT touched (the bar is used through its Public API as-is).
- Enter: toolbar Blocking button (GenAnimation icon; enabled only in Shot Design with a shot open and no Camera Console) or console `Theatre.Blocking.Enter`. Exit: top bar Close (Esc), Esc, `Theatre.Blocking.Exit`.
- Coordinator: `TickConsoleVisibilityCoordination` now uses `FTheatreShellPanelSnapshot` (Camera path behaviour-identical) and first calls `FTheatreBlockingMode::CoordinatorTick` (ends Blocking if the console opens or the shot changes).
- Snapshot/restore on Enter/Exit: Outliner + bottom dock open state, editor selection, `UTheatreTimeline` view range (snapshot only; nothing widened because no bake range exists yet). Camera takeover skips the selection restore.
- Cast: seeded from selection else the shot's last cast (Saved/Config/TheatreBlockingCast.ini, per user per shot, not USD); `+ Add` picker = `UTheatreShots::ShotPrims` + click-to-pick (selection-change driven, selection restored after each pick).
- C5 slots: `FTheatreBlockingMode::ActorTabBuilder` (tray body per cast member), `HeaderActionsBuilder` (status/+ Mark/Bake), `OnRecordRequested` (bar Record = Bake), `OnExiting` (cancel bake), `PushEscapeScope` (cancellable gestures). Bar is built with one neutral "Cast" row and no AddTakeClass/Crumb (C5 supplies rows).
- Pending the lead's build + visual test (list in the agent report).

## 2026-10-12 — C4 WRITTEN (agent) + lead ruling on the dock
- C4 Blocking mode shell WRITTEN, UNBUILT (TheatreEditor: Blocking/TheatreBlockingMode, TheatreShellPanelSnapshot, STheatreBlockingTopBar/Tray/Dock; TheatreEditor.cpp coordinator; STheatreViewportToolbar Blocking button; console Theatre.Blocking.Enter/Exit). 23-step visual test list in the agent report (relayed with the next run sheet).
- RULED (lead 2026-10-12): "float the tray." -> the Blocking dock FLOATS over the viewport (C4's decision 2 stands); supersedes the displacing-layout assumption behind 74-B6 ("viewport height acceptable").
- Doc 79: lead confirmed Blueprint/ABP reads + edits need the FULL UnrealEditor (not Theatre.exe); doc updated; baseline bake block filled in.

## 2026-10-12 — C1 WRITTEN, UNBUILT (unreal-engineer; no build, no git)
- Files: NEW `Public/TimelineObjects/TheatreRouteTake.h`, NEW `Private/TimelineObjects/TheatreRouteTake.cpp`; `Public/TimelineObjects/TheatreTakeBase.h`
  (enum + virtual), `Public/TimelineObjects/TheatreShots.h` + `Private/TimelineObjects/TheatreShots.cpp` (holder), take sheet
  `Source/TheatreCameraConsole/Private/Widgets/SCameraConsoleTimelineBar.cpp` (Q16). S5 files, theatre_py, Theatre.cpp, TheatreEditor*: untouched.
- `ETheatreTakeType::RouteTake` APPENDED after GenAnimTake (= 5). Never renumbered. Route takes live only in the new Transient,
  NonTransactional, GUID-keyed `UTheatreShots::RouteTakes` (+ `OnRouteTakesChanged`), cleared on PostLoad / PostDuplicate / shot exit,
  never in ActorTakes / CameraTakes (so the value never reaches a package); OnShotLoad drops any stray RouteTake entry (logged).
- `UTheatreTakeBase::IsBlockingOwned()` (virtual, default false, not a UPROPERTY); UTheatreRouteTake returns true.
- Projection: `TheatreRoute::RefreshProjection` = ONE `querylib.get_shot_direction` call (+ `querylib.get_route_take` only for takes whose
  state can carry a bake record, because the take summary has no per-take start/end frame - see DEVIATION 2). Diffs by GUID (UObject reused).
  Hooked into OnShotLoad / OnShotUnload next to GenAnim's; coalesced OnPrimChanged refresh under /world/{scope}/takes (GenAnim pattern).
  Console: `Theatre.Route.Take.List`, `Theatre.Route.Take.Refresh` (commands, not CVars: no fingerprint impact).
- Section: `FTheatreRouteSection` = the baked [start_frame, end_frame]; ForEachSection yields it only when a bake record has a range;
  unbaked = no section (empty lane / "not recorded yet"). States (11 + Unknown) and body decoded from Python's strings; ORPHANED / SHADOWED /
  UNREFERENCED / BODY_CHANGED / DUPLICATE_SLOT / INVALID surfaced as data (state + reason + problems), logged as warnings.
- Take sheet (Q16): lists FindTakesForPrim + GetRouteTakesForPrim; Delete collapsed for Blocking-owned takes (+ refusal in OnDeleteTakeClicked);
  clicking a Route row does NOTHING (logged) - switching to it is Route activation (C2); going through ActivateTakeForPrim would deactivate the
  camera's current take with nothing to activate in its place.
- DEVIATION 1: Python via `TheatreGenAnim::CallPython` (-> `UTheatreStatics::TheatreExecutePythonCmdJson`), not the plain
  `TheatreExecutePythonCmd` the brief named: the plain one returns repr() and drops exception text (TheatreStatics.h). Same dispatch path.
- DEVIATION 2 / theatre_py gap: get_shot_direction's take summary (`_route_shot.take_summary`) carries no bake start/end frames. Fallback =
  get_route_take per possibly-baked take (zero extra calls while nothing is baked). Cleaner fix for python-engineer: add bake start/end to
  take_summary, then drop the fallback.
- DEFERRED: the Q17 "re-point to prim..." one-click repair - no theatre_py atomic re-points a take's primPath (grep: none); needs one first.
  No probed seat heights passed (sit takes read UNVERIFIED by Python's design). Main timeline outliner does not list Route takes (not in the
  edit list; C5 / 9A.4). Activation, bake, prop sim: C2 / C3.
- No doc claim found false.

## 2026-10-12 — W0 WRITTEN, UNBUILT (unreal-engineer; no build, no git)
- File: NEW `Private/TimelineObjects/TheatreWaypointGoldenCapture.cpp` (self-registering). Waypoint code untouched.
- `Theatre.Waypoint.CaptureGoldens [outpath]`, default `<Project>/Saved/Theatre/goldens/waypoint_face_offset_goldens.json`; proposed committed
  home `C:\dev\python\theatre_py\tests\data\waypoint_face_offset_goldens.json` (next to the other *_goldens.json). Lead commits.
- Reaches the REAL `ComposePathRotation` through the public `SampleRotationAtWaypoint` on a transient take whose protected `Sections` UPROPERTY
  is filled via reflection (AddSection needs a shot, saves the package and selects in the timeline). Direction D read back from the same
  curve at the same time. Touches no shot / stage / package.
- 25 rows: auto-orient off x2, face-travel only x7 (+X, +Y, -X, -Y, diag, ascend 45, descend diag), offsets x9 (yaw +-90, 270, yaw+travel Y,
  roll 90, pitch -90, local-vs-world, two generic all-axes), vertical x3 (up, up+yaw90, down+roll30), curved tangent x2, degenerate x2
  (coincident, single). Per row: inputs (UE), D, face_travel rotator+quat, output rotator+quat, axes_world {forward,right,up}. Header: frame
  semantics, units, tolerance 0.01 deg quaternion angular distance (rationale in file), append-only rule.
- NEXT (lead): build; run the command with the theatre_py path; commit the file; then A6 can start.

## 2026-10-12 — SP2 GET-UP WRITTEN, UNBUILT — as a PATCH, NOT APPLIED (ue5-rd-expert; no build, no git)
- WHY NOT APPLIED: this agent is barred from editing C++ files. The code is complete on scratch copies of the three allowed files
  (diff + apply them): `...\cfe50343-...\scratchpad\sp2getup\{TheatreCharacterProxy.h,TheatreCharacterProxy.cpp,TheatreRagdollSpike.cpp}.proposed.txt`
  (+ `proxy_h.diff`, `proxy_cpp.diff`, `spike.diff`; bases md5 e8ae3cb6 / e5feedef / 40566eca = the files on disk at 10:21). Nothing else touched.
- Q1-Q4 RESOLVED FROM COMPILED BYTECODE (Kismet script disassembled from SandboxCharacter_Mover_Ragdoll.uasset; jump targets mapped to
  in-memory offsets, END at memsize-1 validates the mapping). Lead to confirm the read; get-up gate stays open until then.
  - Q1 Get_RagdollTargetOrientation (export 124) returns a VECTOR (Mover OrientationIntent, set in ProduceInput export 148 m617 AFTER
    RagdollInputs_PreSim.RagdollTransform = Get_RagdollTransform() m332/m377): m4 JUMPIFNOT(Ragdoll_FreezeCapsuleRotation) -> hold
    Conv_RotatorToVector(K2_GetActorRotation()); m118 elif Ragdoll_PlayRollingGetups() -> Normal(MakeVector(COMv.x, COMv.y, 0.0), 1e-4);
    m336 else Conv_RotatorToVector(RagdollTransform.Rotation). Get_RagdollTransform (export 125): GetBoneTransform(spine_05, World),
    GetBoneTransform(pelvis, World); R = GetRightVector(spine_05 rot); D = spine_05 - pelvis; X = R.Z > 0 ? D * -1 : D;
    MakeRotFromZX((0,0,1), X); location = pelvis. Freeze: ubergraph m5172 FreezeCapsuleRotation = true, m5186 RetriggerableDelay(0.25),
    linkage m309 -> m312 FreezeCapsuleRotation = false. BP_MovementMode_Ragdoll.SimulationTick: capsule rotation = Conv_VectorToRotator
    (intent) DIRECTLY (no interpolation); location = pelvis XY, Z from SphereTrace r=30 to pelvis-88: Z = pelvis.Z + (86 - |hit-start|) + 1.9.
  - Q2 rest (NPC only; player-controlled skips it): Ragdoll_UpdateVelocities (156): Ragdoll_Speed = VSize(GetPhysicsLinearVelocity(Spine_05)),
    COM velocity = (GetSkeletalCenterOfMass - last)/WorldDeltaSeconds. Ragdoll_UpdateBehaviors (151) m167: NearlyEqual(Ragdoll_Speed, 0, 10)
    -> NPC_GetupCheck (ubergraph 6388 -> DoOnce m3936 -> Delay(3.0) m3984, linkage m497 -> m544: NearlyEqual(speed,0,10) AND mode == 4
    (Ragdoll) -> ExitRagdoll m706 -> QueueNextMode(Walking) m5244; DoOnce reset m518). Two samples 3 s apart, NOT "quiet for 3 s".
  - Q3 Ragdoll_PlayRollingGetups (150): VSizeXY(Ragdoll_COM_Velocity) > 150.0. At a rest exit this is ~always false.
  - Q4 On_RagdollMode_Exit (ubergraph 5292): m5295 Capsule profile CharacterCapsule; m5391 SavePoseSnapshot(NAME:Ragdoll); m5442
    OverridePoseHistoryFromOwningMesh(anim, NAME:PoseHistory); Get_PoseHistory via BPI_SandboxCharacter_ABP; m755.. chooser: object
    param = anim instance, IN {PoseHistory, MovementMode = Get_CurrentMovementMode(), RollingGetup = Ragdoll_PlayRollingGetups()}, OUT
    {MontageStartTime = 0}, EvaluateObjectChooserBase(MakeEvaluateChooser(CHT_GetUpMontages), AnimMontage, false), GetChooserStructOutput
    index 2; CreateProxyObjectForPlayMoverMontage(rate 1.0, start = MontageStartTime, section None, stop all true); then PCC velocity
    multipliers 0 + DelayUntilNextFrame -> SetPhysicsProfile(Default).
  - ABP (tagged props): Alias_0 -> 'Blend Out Pose' (PoseSnapshot) CrossfadeDuration 0.0 Standard; 'Blend Out Pose' -> NoRagdoll 0.5 s
    QuadraticInOut; Alias_1 -> In Ragdoll Inertialization. => the snapshot shows from the first update after the seam leaves Ragdoll.
- PROXY (patch): ETheatreRagdollYawRule {Off (default), Gasp, Frozen}, ETheatreRagdollRestRule {Doc71 (default), Gasp}, SetRagdollRules
  (latched at StartRagdoll); follow computes COM velocity every step (read-only); yaw rule applied with SetWorldLocationAndRotation
  (ETeleportType::None, same body argument; S2-P10 still measured). Gasp yaw uses this step's BODIES (GASP reads last frame's bones in
  ProduceInput: one step fresher, stated). ExitRagdollToGetUp: refuses unless this frame's blend+flip ran; FindPoseHistoryNode('PoseHistory')
  or refuse; SavePoseSnapshot -> OverridePoseHistoryFromOwningMesh -> chooser -> Montage_Play BEFORE StopRagdoll (refusal = still
  ragdolling) -> StopRagdoll -> driver frozen + seam GetUp. EndGetUp clears seam + restores driver; on Destroyed/EndPlay/unregister too.
- CHOOSER WITHOUT A LINK DEP: Theatre links PoseSearch only; UBT links direct deps only (Chooser include path comes through PoseSearch's
  public dep, its import lib does not). So: ContextData by reflection, FEvaluateChooser from its reflected UScriptStruct, evaluated through
  the VIRTUAL ChooseMulti (vtable call into Chooser.dll = the BP node's own path). Production: add "Chooser" to Theatre.Build.cs + uplugin.
- SPIKE (patch): getup=1 (prod=1) exits on the AT REST step (or the 6 s cap) in the post-actor tick; harness = get-up montage consumer
  (live root motion, GetUp seam velocity + ground) until the instance is gone -> EndGetUp -> 36 idle steps -> trial end. getupyaw=gasp|frozen|off
  (default gasp with getup=1), getuprest=doc71|gasp. New lines: GETUP EXIT, GETUP e+1..3, RESTORE CHECK (get-up hand-off), GETUP END CHECK,
  RAGDOLL GETUP / GETUP CONTINUITY (SNAPSHOT HOLD proposed <= 0.5 cm; S2-P4 abs 5 cm; relative clause flagged degenerate at rest) /
  GETUP SEAM / GETUP DETERMINISM / VISIBLE-FIT GETUP. Ragdoll probes bounded to the ragdoll's records (unchanged without getup).
  Determinism keys unchanged when no get-up option is set (R1/R4 references stay valid). Spike CSV +6 columns.
- NEXT (lead): apply the patch, build; R1 regression block (unchanged results expected); G1 (getup=1) x2 launches; G3 frozen; G4 gasp rest;
  rule Q1 (accept the bytecode read?), Q2 (gasp vs doc71 rest - GASP lies ~3 s longer), SNAPSHOT HOLD / S2-P4 thresholds.

## 2026-10-12 — get-up patch APPLIED (Claude) + combined run sheet
- The get-up agent (ue5-rd-expert, not allowed to edit C++) left a patch on scratch copies; bases matched the live files (md5 e8ae3cb6 / e5feedef / 40566eca) -> Claude copied the three proposed files over (TheatreCharacterProxy.h/.cpp, TheatreRagdollSpike.cpp; new md5 ed68c71d / 0bf8af84 / 137082ae).
- Q1-Q4 RESOLVED FROM BLUEPRINT BYTECODE (Kismet disassembly, scratchpad kdis.py), pending the lead's confirmation:
  Q1 Get_RagdollTargetOrientation = frozen (0.25 s RetriggerableDelay after trigger) -> actor forward; rolling (VSizeXY(COM vel) > 150) -> COM velocity XY; else forward of MakeRotFromZX(Z, X) with X = spine_05 - pelvis, negated if spine_05's right vector points up. Applied without interpolation.
  Q2 rest = |spine_05 linear velocity| ~ 0 (tol 10) sampled twice 3 s apart (DoOnce + Delay 3.0) -> ExitRagdoll.  Q3 RollingGetup = VSizeXY(COM vel) > 150 at the exit.  Q4 PoseHistory node name 'PoseHistory'; exit order: capsule profile -> SavePoseSnapshot('Ragdoll') -> OverridePoseHistoryFromOwningMesh -> CHT_GetUpMontages (MovementMode, RollingGetup, PoseHistory -> MontageStartTime) -> PlayMoverMontage.
- Claude added "Chooser" to Theatre.Build.cs (module) + Theatre.uplugin (plugin; already in TheatreEditor.Target.cs EnablePlugins) so the patch's chooser evaluation links.
- Combined run sheet: .crew/RUNSHEET-2026-10-12.md (S5 gate + cancels, climb mantle default box x3, R1-REG, G1, G5, W0, C1, C4 23 checks, launch-2 G1-L2).
- Open lead decisions from the get-up: accept the bytecode Q1 read; rest rule doc71 (default) vs GASP (lies ~3 s longer); SNAPSHOT HOLD (<= 0.5 cm proposed) and S2-P4 thresholds (its 1.5x clause cannot pass for an exit at rest).

## RUNSHEET 2026-10-12 RESULTS (logs: backup-05.41.54 = launch A, backup-06.36.22 = launch B, TheatreEditor.log = C1)
- B2 S5 PASSED. Gate bakes v027 (A), v028 (A, 2E), v029 (B): bake CSV md5 5ec6733d on all three; root determinism 0.0000 cm;
  READBACK 0.0122 cm; pose floor v019 vs v027/v028/v029 = 0.046939 deg / 0 cm. Cancels 2B 0.0s, 2C 3.2s (run 0), 2D 26.8s (run 1):
  END FAILED cancelled, nothing written, clock restored, session end; 2E started clean.
- Climb-top fix PASSED: 3a S1C-P1/P2/P3, S1-P5 PASS (A and B); CLIMB TOP models the stop at 1.6720 (63.6 cm onto the top);
  3b S1C-P4 0.000000 cm; 3c S1C-P5 READBACK 0.0081 cm, restore byte-identical.
- R1-REG PASSED (A and B): VISIBLE-FIT 0.0000 cm, determinism vs A 0.0000 cm / rest 79 (B vs A = two LAUNCHES), restore 21/21.
- G1 PASSED: getup_stand_B @ 0.100 s, rolling 0, exit step 114, seam OnGround 173/173, restore + END CHECK 21/21, VISIBLE-FIT GETUP
  PASS. G1-L2 two-launch gate: B vs A final root 0.0000 cm / 0.0000 deg, same montage, exit step 0 apart -> PASS.
  Raw "S2-P2b FAIL 1.51 cm" in the VISIBLE line = the known non-retarget-aware metric (0.0331 x pelvis travel on a get-up);
  relabelled INFO in TheatreRagdollSpike.cpp (unbuilt). S2-P1 FAIL is the known shove-clip non-meaningful preview.
- G5 PASSED: cancel after GETUP EXIT -> GETUP END (spike DISARM), seam GetUp -> None, PROBE END ABORTED.
- W0 DONE: 25 rows (21 rotation, 4 false) written to theatre_py/tests/data/waypoint_face_offset_goldens.json (lead commits).
- C4: [blocking] entered/exited on sh001 in both launches, no refusals.
- C1 PASSED on sc_02 camera1: route refresh 0 -> 1, List: NEVER_BAKED, sections 0, blockingOwned 1, body camera.
  BUG found + fixed (theatre_py, Python, live on next dispatch): querylib.list_gen_anim_takes walked every arc under the shared
  takes root and reported the route arc as GenAnim "arc-level ORPHANED"; it now skips arcs whose layer ends in _route.usda.
- Pre-existing noise, not ours: USDLevelSequenceHelper.cpp:1586 ParentNode ensure (every log since 10-11); Foley/SmartObject
  gameplay-tag ensures (Theatre is an Editor module).

## 2026-10-12 - B2 S6 WRITTEN, UNBUILT (adapter hygiene; Claude fork; no behaviour change intended)
- Bases (backed up to scratchpad S6_base/): session.h bb042561, session.cpp c2bf4445, baker.cpp d4f49160, baker.h 86c6bc57.
  New: session.h c128c7fb, session.cpp c4ba027f, baker.cpp 61fc5d0f, baker.h b66f08ce.
- FShotSimClient (11 TFunctions + CoreTick delegate + Finalize placeholder) -> FShotSimConfig {Dt, PreRollSteps, NumRuns,
  TakeKey} + abstract C++ IShotSimClient (not a UINTERFACE). Required hooks pure virtual (OnCancel, TickGate, Sample, Step,
  Spawn, Abort, OnSimulationComplete, TickAfterSimulation); optional default to S5's unbound behaviour (CaptureSample false,
  PrepareRun true, OnTrackStarted / OnTrackDone / ReleaseProxy no-op). Begin(Config, TSharedRef<IShotSimClient>, ...);
  Begin's two "no hooks" refusal strings removed (compile-time now); NumRuns refusal kept. Finalize placeholder deleted.
- Session: FShotSimRun::Client (TSharedPtr) replaces the TFunctions; per-step hooks get Keep->ActiveTrack as RunIndex;
  new IsSimulating() / GetActiveRunIndex(). Call order + every log text unchanged.
- Baker: FGenAnimBakeSimClient (global scope, friend of UTheatreGenAnimBaker) = the S5 StartBake lambdas verbatim, weak
  baker. Mirrors removed: FTheatreGenAnimBakeRun::RunIndex gone; EBakePhase {Simulating, Finalize, AwaitResync, Verifying}
  (Simulating = session phases running, set at StartBake); OnTrackStarted / OnTrackDone phase writes gone; Sim* hooks +
  BeginMarkAction take RunIndex; OnPathFinished gets RunIndex as AddUObject payload and gates on Session->IsSimulating();
  SimTickGate's phase check dropped (session only steps while Simulating).
- Deviation: interface hook params named RecordStep (not Step) - a parameter named Step hides the Step() hook in the
  adapter/interface (C4458 risk under UE's shadow-as-error).
- NOT done (by decision): GetActive* forwarding (all read valid baker state; pays only with a 2nd client); progress / Range
  placeholders (B3).
- NEXT (lead): build; gate bake (md5 5ec6733d, determinism 0.0000, READBACK 0.0122, FRESH) + cancels 2B/2C/2D + clean 2E.

## 2026-10-12 — B2 S6 PASSED (lead build, log TheatreEditor.log 07:29 launch)
- Gate bakes v030 + v031 (2E): bake CSV md5 5ec6733d both; root determinism 0.0000 cm; READBACK 0.0122 cm; pose floor v019 vs
  v030/v031 0.046939 deg / 0 cm. Cancels 2B 0.0s (x2), 2C 4.3s (run 0), 2D 23.3s (run 1): END FAILED cancelled, nothing
  written, clock restored, session end. No leak warning. B2 S6 PASSED. Next: S7 (gate + CR2), B3 (range).
- C1 BUG found in the same log: the camera1 test Route take read UNREFERENCED after the relaunch ("unrecognised Route take
  body ''"). create_route_take authors the edits arc IN MEMORY by contract and relies on "the shot loader" calling
  stagelib.ensure_route_arcs / ensure_direction_arc - nothing did (only GenAnim self-repairs, TheatreGenAnimTake.cpp:772).
  FIX WRITTEN (Claude, unbuilt): TheatreRouteTake.cpp RefreshProjection - if any take reads UNREFERENCED, call
  ensure_direction_arc + ensure_route_arcs once, log repaired slots, re-read get_shot_direction once (GenAnim shape; a
  still-UNREFERENCED take adds nothing -> no notice -> no loop). DecodeBody: empty body (hard state) no longer logs Error.
  Test: relaunch, enter sc_02 sh001 -> expect "repaired missing take arc for slot 'camera1_ce193748'" then
  "route refresh: 1 takes, 0 hard-state"; Theatre.Route.Take.List -> NEVER_BAKED, body camera.
- Doc 80 (blocking agent brief) written; lead rulings: ghost marks, multi-character v1 (reversed same day), no bakes,
  characters only, hand-edit ghosts, agent edits blocks not takes, beats+events+marks.

## 2026-10-12 — S7 items, A6 DONE, CR2 / BA1 / BA2 dispatched
- Route arc repair VERIFIED (lead rebuild 07:47 launch): "repaired missing take arc for slot 'camera1_ce193748'" -> 1 takes,
  0 hard-state; no GenAnim false ORPHANED (list_gen_anim_takes route-skip fix live).
- S7: solver fingerprint identical (hash 2d299938) on every bake from the S4 build (03:35) through S6; header note
  already present (Baker.cpp:18, Session.h:33). CR2 (opus code-reviewer, S3-S6) running. B gate = after B3 (doc 75: range
  forced to old behaviour, so 5ec6733d survives B3) -> order B3 -> B gate (+CR2 top-up on B3) -> C2. (Claude earlier
  said "B3 ends the baseline" - wrong, corrected to the lead.)
- A6 DONE (python-engineer): theatre_py/python/animlib/_face_offset.py (md5 7d7a5eb1, non-dispatchable, unwired) +
  tests/test_face_offset_goldens.py (e4dbbe4a): 175 passed (21 rotation rows x Y-up/Z-up + 4 false rows), re-run by
  Claude: 175 passed. Metric switched from 2*acos(|dot|) (ill-conditioned near 0 with a float32 hop) to
  2*atan2(|imag(a^-1 b)|, |real|), same 0.01 deg tolerance. OPEN for C3 (lead): goldens' faceTravel points the prim's
  local UE +X along travel (Waypoint behaviour); the house non-camera convention says forward = +Y. Needs a ruling before
  C3 wires faceOffset.
- BA1 (unreal-engineer, research-first, note .crew/design/80a) running; BA2 resumed on the A6 python-engineer (spawn gate).
- CR2 DONE (opus reviewer, read-only): approve for B gate, no blockers. Findings (all pre-S6 or comments): (1) BroadcastProgress
  passes R.TakePath by ref into a multicast - a cancelling handler frees the run -> dangling ref (CONFIRMED by Claude in
  source :524-528); (2) adapter not tied to its own run + session keeps calling Keep->Client after hooks that may End the
  run (re-entrant StartBake path); (3) stale comments; (4) doc 76 claims vs code (GetActive* forwarding, Finalize after
  clock restore, progress ownership, Range dead); (5) clock restore is each client's job -> move into session in B3;
  (6) stall guard checked before bDone (CONFIRMED :481-493); (7) abandoned re-run leaves partial b_ columns unmarked.
  Nits N1-N4. Claude triage presented; awaiting lead go for items 1/2/3/6/7 + nits N1/N3/N4 + doc 76 deviations note;
  5 + Range + unused progress fields -> B3.
- BA1 WRITTEN, UNBUILT (unreal-engineer): research note 80a; C++ TheatreRouteSolvePreview.{h,cpp} +
  Statics/TheatreRouteSolvePreviewLibrary.{h,cpp}; theatre_py querylib/_route_solve_preview.py, preview_route_solve.py,
  preview_route_take_solve.py, utils/ue_bridge.py (additive). Console Theatre.Route.PreviewSolve <take>. Python syntax
  checked by Claude; claims spot-checked (holdSeconds refused on characters _route_take.py:682; validate_marks :621).
  Agent's two-way calls: beat->hold mapping (idle duration; turn max(dur, |deg|/rate)) = de-facto Route timing semantic
  until C2's planner -> C2 MUST call the same function; leg_path direct REFUSED; walkOn solved as a stop + flagged;
  STOP with zero beat time -> 0.001 s hold (hold_is_epsilon) so the solver keeps it a STOP. Start yaw passed as 0
  (timing-neutral). Beats lookAround/sitOn/standUp partial (authored duration only), face_direction/target turns
  partial, lookAt + moment chips ignored -> downstream times flagged unsynchronised.
- BA2 DONE (python-engineer): theatre_py querylib/list_landmarks.py (abe49c16) + tests/test_list_landmarks.py (4a443a3c),
  9 passed (Claude re-run). prp/fol direct children = assets; env child with >= 2 eligible children = assembly + parts (one
  level); approach points = AABB side midpoints + clearance (60 cm), reachability NOT checked (BA1 does); places via the
  direction-view code, failures in places_error. Smoke sc_02: 257 prp landmarks. Findings: get_stage reopens an uncached
  stage per call (~2 s; in-editor it is cached); assembly bounds include nested PointInstancers. Claude note: cor sc_02
  prims are opaque blockout names (canal_block__n10_1, georgian_*) -> name grounding ("the door") only works on stages
  with meaningful prim/asset names; BA4 must fall back to asking / viewport pick.
- RULED (lead, 2026-10-12): "confirmed" - Route PROPS face local +Y along travel (house Maya convention), NOT Waypoint's +X.
  Evidence: dirtester_1 Waypoint bake (Face Path ON, offset 0): local +X . velocity = +1.000 at every sampled frame -> Waypoint
  faceTravel = +X = a latent sideways-facing bug for +Y-forward content (hidden: all test props symmetric). C3 pre-composes
  the fixed +Y->+X correction; faceOffset is relative to +Y forward; A6 helper + goldens unchanged (they pin the maths).
  Existing baked Waypoint takes unaffected.
- GO (lead): CR2 fixes 1/2/3/6/7 + N1/N3/N4 + doc 76 deviations note (Claude applying).
- CR2 FIXES WRITTEN, UNBUILT (Claude; bases in scratchpad/CR2_base): Session.h 80399cd8, Session.cpp e29a39d0, Baker.cpp
  1ad5320d. (1) BroadcastProgress copies TakePath/Phase before Broadcast. (2) FGenAnimBakeSimClient holds TWeakPtr OwnRun;
  Owner() = baker only while ITS run is current (stale calls do the S5 "baker gone" thing); session stops after any client
  hook that ended the run (post-tick after TickGate/Sample/CaptureSample; TickSimulation after OnTrackDone/DestroyProxy;
  AbandonRerun after DestroyProxy). (6) bDone checked before the stall guard. (7) AbandonRerun logs the partial b_ row
  count (CSV format unchanged). (3) stale comments fixed (Session.h torn-down line + slice markers; Session.cpp placeholder
  block; Baker.cpp :17/:2073/OnPathFinished). N1 OnPathFinished checks RunIndex == Session->GetActiveRunIndex(). N3 Begin
  refuses Dt <= 0 / PreRollSteps < 1 / null world. N4 PrepareRun never returns an empty error. Doc 76 addendum: S6
  deviations. Deferred to B3: clock restore in CompleteSimulation (CR2 #5), Range into FShotSimConfig, dead progress fields.
  Normal-path behaviour unchanged by construction -> gate must still give md5 5ec6733d.
- BA1 live test: preview_route_take_solve failed in ue_bridge with "not enough values to unpack (expected 3, got 2)". UE
  Python treats a bool return + out-params as a success flag (returns only the outs on true, None on false). FIX (Python,
  live without rebuild via reload): ue_bridge._bool_and_outs normaliser (accepts both shapes) used by preview_route_solve
  AND the camera-take precedent get_current_shot_context / adopt_camera_take, which had the SAME latent bug (would break
  register_camera_take / Niepce's build_camera_move). ue_bridge.py md5 79cb03b4 (backup scratchpad/ue_bridge.py.bak).
  Test script .crew/scripts/ba1_preview_test.py reloads ue_bridge and reuses an existing paler_1 take.

## 2026-10-12 — CR2 fixes + BA1 VERIFIED (lead build, log TheatreEditor.log 08:2x)
- Gate after CR2 fixes: 3 completed bakes (v032 gate, v033 an extra full bake between 2C and 2D, v034 = 2E): CSV md5
  5ec6733d all three; root determinism 0.0000 cm; READBACK 0.0122 cm; pose floor v019 vs v032/v033/v034 0.046939 deg / 0 cm.
  Cancels: 2B 0.0s (before spawn), 2C 5.5s (run 0), 2D 22.1s (run 1, 4 s after its spawn): END FAILED, nothing written.
  No "did not end" / invalid-config warnings. S7 + CR2 fixes PASSED. B gate closes after B3 (range forced old) + CR2 top-up.
- BA1 PASSED (after the ue_bridge return-shape fix): camera take refused (R4); saved take ok - m002 STOP arrive 4.048 leave
  6.798 hold 2.75 (= idle 2.0 + turn 90/120 = 0.75), m003 GOAL 9.799; marks-as-data without the turn = 9.049 (exactly 0.75
  less); refusals: holdSeconds on a character REFUSED, leg_path direct ok:false input; console Theatre.Route.PreviewSolve
  summary matches. Solver correctly warned the authored run 3.0 s is below the run band (152 vs 350 cm/s) - test-data
  artefact, not a bug. Test take left on disk: /world/sc_02/takes/paler_1_77fc2c32/rt_9a0aa86f (+ camera1 C1 test take).
- B3 WRITTEN, UNBUILT (sonnet unreal-engineer): design .crew/design/76b-B3-range.md. Range types/arithmetic moved to
  TheatreShotSimCommon.h (testable; new automation tests Theatre.GenAnim.ShotSimRange.*); FShotSimConfig::Range replaces
  PreRollSteps; CVar Theatre.GenAnim.Bake.LegacyRange default 1 (excluded from the fingerprint by name; extended appends
  ";range=ext/5/5/15"). Extended: 5 s UNRECORDED pre-roll, end = max(settle, last+5 s) on a stage frame (last = shot
  EndFrame), cap last+15 s = warning + keep samples, EXCEPT GOAL-not-reached at cap still aborts (deliberate deviation
  from 73-A1, two-way). walkOn exclusion in the pure function only (GenAnim has no endBehavior). CR2 (a)(b)(c) folded:
  CompleteSimulation now UnhookWorldTick + RestoreClock ("fixed time step restored" moves to right after the last
  "[run N] done"). STOPPED for lead: storing frames BEFORE shot start (start_frame < shot_start) = one-way-ish data change
  (TheatreGenAnimTake.cpp:586 bar / BakedFrameCount / read-back mapping) + needs solver run-up (64-R6) -> not done.
  Neighbour-clip check: sc_02 has 1 shot (vacuous); sc_01 has GenAnim takes in all 5 shots (Cal_1/June_1) -> use sc_01.
- RULED (lead, 2026-10-12): at the extended-range hard cap the take is CUT OFF MID-ROUTE and written (statement: "i prefer
  the take to be cut off mid route"; overrides B3 agent's GOAL-not-reached abort). Cost found by Claude: every STOP/GOAL
  mark must then be representable as NOT REACHED - MeasureMarks fails today ("authored stop was never reached",
  Baker.cpp:1974), animlib.record_gen_anim_bake requires finite arrive/leave for EVERY mark, and per-mark bake arrive data is
  read by ~8 sites (theatre_py: record_gen_anim_bake, restore_gen_anim_marks, _gen_anim, _route_bake_records,
  get_gen_anim_take, get_route_take, preview_route_solve; C++: Baker, RouteSolvePreview, TheatreGenAnimTake.cpp/.h,
  STheatreGenAnimCard). Persisted record format = one-way-ish. Proposed as slice B3b (reader audit + "not reached"
  representation); B3 builds now with the abort (extended range is opt-in, CVar default legacy).

## 2026-10-12 — BA3 model half WRITTEN (unreal-engineer opus; no build, no git)
- Design note .crew/design/80b-BA3-proposal-layer.md (a6cf2f00). Decision: Accept = in-memory replay of the op list through
  the real atomics (save=False) + integrity gate + ordered save (direction first, route by takeId), recorded as ONE PF6-style
  FCommandChange carrying per-file BLOCK snapshots; undo/redo = block sync (bake:* untouched, counters max, sha256 block keys,
  all-or-nothing, gated). Not a one-way door; no lead ruling required (7 two-way rulings listed in 80b s6).
- theatre_py: animlib/_blocking_proposal.py, _proposal_layers.py, _proposal_mirrors.py, 28 animlib/propose_<atomic>.py,
  open/drop/reject/accept_blocking_proposal, restore_blocking_layers, propose_blocking_op; querylib/get_blocking_proposal,
  preview_blocking_proposal; utils/ue_bridge.py +notify_blocking_proposal_changed. tests/test_blocking_proposal.py: 29 passed.
- Plugin: theatre_dispatch.py _agent_refusal (THEATRE_AGENT_REFUSED: accept/restore/propose_blocking_op are user-only);
  gen_theatre_api.py skips them. theatre_tools.json NOT regenerated.
- BA3b needs: 80b section 8 (item 1 = AgentBridge /exec has no GUndo gate: pre-existing F-2 hazard).
- RULED (lead, 2026-10-12): (1) B3 pre-roll frames before shot start stay UNRECORDED "fine for now" (run-up -> C2);
  (2) "yes" fix the AgentBridge /exec transaction gap now; (3) "yes" keep undo on Accept (BA3 PF6-style block sync).
- AgentBridge /exec open-transaction gate WRITTEN, UNBUILT (Claude): TheatreAgentBridge.cpp - calls arriving with GUndo set
  or GIsTransacting wait in a FIFO drained from the core ticker (later never overtakes earlier); > 60 s waiting = refused
  with ok:false/refused:true; StopHttpServer refuses any still queued and removes the ticker. Bake lock still checked
  first inside the deferred run. Script .crew/scripts/b3_clip_snapshot.py for the B3 sc_01 neighbour check.
- B3 LEGACY GATE PASSED (lead build, log 09:45-09:48; test-file C2666 fixed by Claude first): bakes v035 (gate) + v036 (2E):
  CSV md5 5ec6733d both, determinism 0.0000, READBACK 0.0122, 3 warnings, pose floor 0.046939 deg / 0 cm, no SOLVER_DRIFT.
  "sim range: LEGACY ... pre-roll 0.500s (36 steps) ... ABORT at 2 x predicted + 10 s = 41.6s" logged. "fixed time step
  restored" 5x for 5 bakes (once each): completed bakes -> right after "[run 1] done" (new CompleteSimulation position);
  cancels 2B 0.0s, 2C 3.8s (run 0), 2D 22.9s (run 1) -> on the abort path. Pending: block 3 (extended bake + sc_01
  neighbour check) after the lead's restart.
- B3 EXTENDED + NEIGHBOUR CHECK PASSED (log 09:54-09:57): sc_01 sh003 Cal_1 genAnim_dfe9c6e6, LegacyRange 0: "sim range:
  EXTENDED ... pre-roll 5.000s (360 steps, unrecorded hold) ... last frame 1241 = t 10.000s + 5s = step 1080"; settle at
  8.944 s, run ended at 15.000 s (1081 steps, post-roll wins); determinism 0.0000 over 1081/1081; READBACK 0.0272 cm; END
  OK 361 frames 1001..1361 (cache v004, 5 s past the shot). Clip check: scene_clips + manifest md5 unchanged, sh001/002/
  004/005 clip md5 unchanged, sh003 clip samples exactly [1001, 1241] = the shot window -> post-roll never reaches the clip.
  CVar set back to 1. Cal_1 sh003 now carries an extended-range bake (drift badge under LegacyRange 1, expected). B3 DONE.
  NEXT: B gate close = CR2 top-up review of the B3 diff; then C2. Also open: B3b (cut-off mid-route, lead ruled), BA3b, BA4.
- CR2 TOP-UP (B3 review, opus) DONE: verdict B gate CAN CLOSE, no blockers. Claude confirmed #1 (input hash has no shot end:
  _gen_anim.py:742-756) and #2 (TheatreShots.cpp:585 SetEndFrame hard-codes 24 fps). Lead "go for the fixes, but i'm not
  running the spikes again". APPLIED (Claude, unbuilt; legacy path byte-identical by construction - every change is in the
  extended branch, a log line identical when settled, or int32 math with the same values): #2 extended refuses non-24 fps;
  #4 done line "never settled" + extended-only "Ended by:"; #5 "MAY refuse"; nits RoundToInt32/CeilToInt32 + %d arg;
  #6 UseLegacyRange reads GetInt() (fingerprint MUST keep reading the current CVar - the projection's drift check calls it;
  reviewer's "pass the bake's flag" would break that - declined); #7 CVar help + 76b notes. DEFERRED: #1 shot-length
  staleness -> batch with B3b (both are bake-record format changes, one lead ruling); #3 walk-on mid-route -> B3b;
  progress stall in pre-roll, 25/30 fps test. NEW BUG logged: UTheatreShots::SetEndFrame hard-codes 24 fps (pre-existing,
  affects every EndFrame consumer on non-24 stages). B GATE CLOSED (pending the next routine bake's md5 = confirmation).
- BA3b WRITTEN, UNBUILT (sonnet unreal-engineer): ATheatreGhostActor (Theatre module; ATheatreWaypointGhost now an empty
  subclass - compile risk), TheatreBlockingProposal.{h,cpp} (UTheatreBlockingProposalLibrary::NotifyProposalChanged void
  UFUNCTION + service subsystem: ghosts keyed take_ref+mark ref, debounced path preview 0.6 s via ULineBatchComponent,
  drag-end by polling, Accept = FTheatreBlockingAcceptChange (PF6 pattern), PARTIAL_SAVE notification, cost instrumentation
  LogTheatreBlockingProposal), STheatreBlockingProposalPanel in the tray, TheatreGenAnimEdit RunOutsideTransaction export
  (+15 lines additive, verified), AgentBridge Verbose wall-ms line. Cut: 3D time labels (tray only). Test scripts
  .crew/scripts/ba3b_{a_open,b_second,check}.py (syntax-checked by Claude). Risks: ghost source via GetGeneratedComponent,
  ghost hit-proxy drag in Theatre viewport, unity name clashes, UHT nested structs, undo layer text through CallPython.
- C2 DESIGN DONE (opus): .crew/design/81-C2-route-character-body.md. No GenAnim output change (cache format unchanged; D8
  activation core lifted out of TheatreGenAnimTake.cpp into TheatreCharacterActivation). Claude verified: _route_bake_records.py
  docstring says startFrame/endFrame = "the sim range", times "from startFrame" (LD-1 off-by-pre-roll hazard real); bake locks
  keyed on UTheatreGenAnimBaker (TheatreGenAnimEdit.cpp IsLocked / :539) - LD-6 argument holds. Lead decisions LD-1..LD-6 +
  slices C2a (D8 re-home), C2b (Route bake I/O, blocked on LD-1/2), C2c (shared timing fn), C2d (Route adapter, opus), C2e-R/C2e
  (run-up), C2f (walkOn). Awaiting lead rulings. C2a + C2c can start without them.
- BA3b RUN (lead build, log 10:20-10:25): compiled first time. Open -> 3 marks (rev 5, accept_ready, 4 changes); 2 hand edits
  via ghost drag (@mark2 -> (-48.9,917.7,15), @mark1 -> (-58.9,367.7,15)); Accept state=SAVED 1 layer undoable; check: new take
  rt_0e8a1138 with 4 marks at the dragged positions; Ctrl+Z restore changed=True 164 ms, Ctrl+Y changed=True 158 ms (no check
  run between them); second proposal Reject "discarded, nothing was written", route file mtime 15:53 < reject 15:54:50.
  COST: propose / get / preview each ~285-400 ms; one drag = propose + get_blocking_proposal TWICE (duplicate refresh) +
  preview ~= 1.4 s, 30-40 stage notices per edit. Follow-ups: dedupe the double refresh; replay cost before BA4.
  Visual result (ghosts / path / tray) not yet confirmed by the lead.
- BA3b VISUALS CONFIRMED (lead "yes to all of them"): green ghosts of paler_1, cyan predicted path, tray proposal strip with
  working Accept/Reject. BA3b PASSED.
- C2 RULINGS (lead, 2026-10-12): LD-1 amend the docstring - lead: "startFrame/endFrame are the cache ranges, startFrame-5s/
  endFrame+5s are the sim ranges (with the cap on the end part)"; Claude correcting with evidence: the post-roll is INSIDE the
  cache (sc_01 sh003 extended bake: shot 1001..1241, cache 1001..1361), so sim = [startFrame - 5 s, endFrame]; only the start
  side differs. LD-2 ok. LD-3 yes. LD-4 yes. LD-6 accepted. LD-5 QUESTIONED ("isn't our system supposed to already solve this
  issue, by stacking n actions, and then playing them out in order?") - lead: do not proceed until clarified.
- C2 RULINGS FINAL (lead, 2026-10-12): pre-shot keys STORED ("store keys pre 1001 ... symmetric") - reverses the B3-time
  "fine for now"; Claude default: extended-range bakes only (legacy GenAnim + md5 gate untouched). LD-5 "no stopgaps" ->
  the beat schedule (D1) is pulled into C2. Recorded at the top of doc 81. Lead feedback: no slice/decision codes in
  messages to the lead (memory feedback_no_id_jargon).
- RULED (lead): manual beat/mark editing in the Blocking tray APPLIES IMMEDIATELY with normal Ctrl+Z/Ctrl+Y ("yes, apply
  immediately"); agent edits stay proposal + Accept. "go on all three" -> dispatched (sonnet x3): C2a activation re-home;
  C2c shared per-beat timing (AMENDED: authored-order schedule, offset_seconds/duration_seconds per beat in the preview JSON,
  animation-derived durations resolved or flagged, no stopgaps); manual editor = tray actor tab + beat stack + real-mark
  handles (C5 + D2 + part of C6), undo via restore_blocking_layers block sync.
- C2a (activation re-home) WRITTEN, UNBUILT: new Private/Blocking/TheatreCharacterActivation.{h,cpp}; GenAnimTake.cpp calls
  the moved core (gates + carve-out stay in GenAnim; ConfirmActive / AfterRollback lambdas); Route ActivateTake + console
  Theatre.Route.Take.Activate (refuses: no bake yet); UTheatreRouteTake gains GetBakeArtifactPath / GetTakeShotStartFrame.
  "Activate an older version" has no command today (ActivateTake always loads the recorded cache) -> test replaced.
- C2c (shared per-beat timing) WRITTEN, UNBUILT: Private/Blocking/TheatreRouteTiming.{h,cpp} + Tests/TheatreRouteTimingTest.cpp
  (Theatre.Route.Timing.*); preview now calls PlanTake; per-beat offset_seconds/duration_seconds/timing/reason in the preview
  JSON; _route_solve_preview.py passes provider/variant. Gaps: absolute turns (face direction / target) "unknown until baked"
  in the PREVIEW (no arrival heading) - Claude suggests a second solve pass using the solved path's arrival direction;
  `variant` read as an asset path is the agent's invention (no provider registry exists).
- MANUAL ROUTE EDITOR WRITTEN, UNBUILT (sonnet): TheatreRouteEdit.{h,cpp} (Theatre), STheatreBlockingActorTab.{h,cpp}
  (TheatreEditor; tray builds it when ActorTabBuilder is unbound), new agent-refused animlib.apply_manual_route_edit (runs the
  real atomic + returns before/after layer rows for one FCommandChange; refused edit rolls back), TheatreRouteTake.cpp
  GRouteRefreshSerial dedupe (C2a's ActivateTake still present - checked). Cut: mark reorder, leg-event UI, typed XYZ,
  props/cameras, extra-take button. Console Theatre.Route.ManualEdit / Theatre.Route.ReloadView. Scripts re1/re2/re3.
  ONE combined build pending: activation move + shared beat timing + manual editor.
- COMBINED BUILD VERIFIED (lead, log 11:13-11:23; fix: missing TheatreTakeBase.h include in TheatreCharacterActivation.cpp):
  GenAnim bake md5 5ec6733d, READBACK 0.0122, "activated (D8)" via the moved activation core -> activation move PASSED.
  Theatre.Route.Timing automation 11/11 Success. Preview script picked the WRONG paler_1 take (rt_0e8a1138, the 4-mark
  proposal test take) so the BA1 vector line was not exercised; marks-as-data still 4.048/6.048; refusals intact. Script
  fixed to select its own 3-mark [idle, turn] take (rt_9a0aa86f). MANUAL EDITOR PASSED: gait run/auto (7.7 s <-> 9.4 s total),
  add idle + turn, reorder, beat length edit, Ctrl+Z / Ctrl+Y (restore changed=True ~130 ms), handle drag END m003, console
  refusal shown (holdSeconds). Edits 22-63 ms, preview 70-87 ms (vs 300-400 ms per proposal call). Minor: own undo logs
  "changed outside the tray (input hash moved); re-reading" (one extra ~55 ms read; wording only).
- CHECKPOINT written: .crew/CHECKPOINT-2026-10-12-route-editor-timing.md (resume point).

## 2026-10-12 (late, after checkpoint) — dispatched on lead "go for the proposed steps"
- Beat playback in the sim + second preview pass (opus unreal-engineer; research first; GenAnim one-element queue must keep
  md5 5ec6733d; montage-driven beats: reuse doc 77 montage path or refuse precisely - never fake/skip).
- Route bake record in Python (sonnet python-engineer): pre-shot frames stored, times from shot first frame, outcome
  complete|cutOff with reached-prefix, shot end at bake time -> STALE, agent-refused writers, is-active fix, readers updated.
- Tray UX redesign per lead feedback (sonnet unreal-engineer; layout only): bigger mark cards in a horizontally scrolling
  row, delete top-right, add-beat under the name, compact beat cards inside the mark card, provider/variant under an
  "Advanced" expander, larger clearer add/delete buttons.
- BEAT PLAYBACK + SECOND PREVIEW PASS WRITTEN, UNBUILT (unreal-engineer opus; no build, no git). Research + design first:
  .crew/design/82-beat-playback-and-second-preview-pass.md. Files: TheatreRouteTiming.{h,cpp} (PlanAndSolve, ArrivalYawAt,
  BuildPlaySteps, HoldBeforeTurnSeconds), TheatreGenAnimBaker.cpp (per-mark beat queue: GenAnim = one solver-action entry played
  by the unchanged BeginMarkAction; Route Hold/Turn steps chained in the completion block), TheatreRouteSolvePreview.cpp (two-pass
  solve; solve_passes / arrival_yaw_deg / departure_yaw_deg), Tests/TheatreRouteTimingTest.cpp (+9 tests: TwoPass.*, Playback.*).
  Montage beats (lookAround/sitOn/standUp) REFUSED by BuildPlaySteps (no production montage player; the spike harness is the only
  one). Target turns stay unknown/refused (needs a time-aware target resolver - lead call). Route adapter still unbuilt, so beat
  playback is only reachable from a Route bake (next slice). Gate: md5 5ec6733d must hold (argument in doc 82 section 3).
- TRAY UX REDESIGN WRITTEN, UNBUILT: STheatreBlockingActorTab.{h,cpp} only (956c7776 / 5a7439cb; now CRLF throughout).
  320 px mark cards in a horizontal scroll row with leg pills between; red Delete top-right (START disabled); "+ Beat" under
  the name; compact beat cards inside (stack capped 250 px, scrolls, offset kept); Advanced expander = provider, variant,
  elastic, until-shot-end (marked * when set). Old separate details panel removed (beats edit in every card).
- ROUTE BAKE RECORD DONE (python, sonnet): new_route_artifact_path, record_route_bake (agent-refused), _skel_payload.py
  (is-active = composed arcs UNION authored leaf payload, so an unloaded payload still counts), _route_bake_records.py
  (docstring fixed: start/endFrame = stored cache frames incl. pre-roll; times from the shot's first frame; outcome
  complete|cutOff + cutOffSeconds; reached-prefix rule; shotEndFrame -> STALE SHOT_LENGTH_CHANGED), readers updated.
  51 new tests; Claude re-run of Route suites + landmarks + faceOffset: 472 passed. One existing test edited
  (test_route_islands coherence: two simultaneous active payloads on one character no longer possible - patched query).
  Findings: GenAnim is_active misses an UNLOADED payload (left untouched); C++ TheatreRouteTake.cpp:285 bar now starts
  pre-shot by design. GenAnim record needs the same changes later (time base, range, outcome, shotEndFrame, active check).
- RULED (lead): montage beats as their own work right after Route bakes end to end - "agree"; target resolver for face-a-
  target turns alongside it - "agree"; turns >= 180 split into equal pieces - "splitting turns is fine". UX: no global
  vertical scroller; only cards with more than one beat get their own vertical scroller; the card row scrolls horizontally
  only; Unreal grid pattern on the grey background; rename Blocking -> "choreoGRAPH".
- UI round 2 WRITTEN, UNBUILT: tray body no longer scrolls vertically (outer scroller was in the actor tab); mark row horizontal-only, cards fill height, only cards with >1 beat get their own vertical scroller; messages block capped 72 px (agent's addition); SRouteGridBackground behind the row using the engine Graph.Panel grid colours, pans with the row, hit-test invisible; user-visible 'Blocking' -> 'choreoGRAPH' (internal ids, console commands, CVars, log lines unchanged). Claude raised STheatreBlockingTray ExpandedHeight 292 -> 340 (agent: cards otherwise ~1 beat row tall). Route bakes end to end (opus) running.
