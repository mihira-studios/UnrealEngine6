# CHECKPOINT 2026-09-25 — TheatreGenAnimTake, Phase 4 (C + D20 + E) WRITTEN, UNBUILT — RESUME HERE

Ledger: `.crew/RUN-STATE.md` ("Phase 4" block, orchestrator decisions OD1-OD8 — THEIRS, lead may veto).
Decisions: doc 51 D1-D20 (D20 = gait gap "Hit the time, warn"; delete-saves-lay "Accept for v1", objection recorded).

## Done today (all lead-verified in-editor)
- OW4 root-motion read-back PASSED (0.0026cm / 0.199deg compressed; time origin 1001).
- §4.4(ii) shared Sdf registry: YES (unsaved Python writes + in-memory edits arc reach the C++ stage). Autosave persists the arc.
- 72 Hz root determinism PASSED 0.0000cm (after deferring run A's spawn one core tick).
- theatre_py: `find_skel_root_in_asset` returns the Skeleton; sq02 + sq03 masters rebound (backups `_backup_sq0N_master_2026-09-25.usda`);
  kit + dprim Manny refreshed; `manny_rig.usda` overs fix the lying-down bind pose (161 hard-coded matrices - delete when the Maya export is fixed).
- sq01 NEVER touched (sacrosanct). Baker currently REFUSES sq01 as a guard.

## Phase 4 written by the orchestrator (NOT compiled, NOT run)
- Phase C: `TimelineObjects/TheatreGenAnimTake.{h,cpp}` (projection, `Theatre.GenAnim.Take.*`, ActivateTake, RefreshProjection, arc repair),
  `Blocking/TheatreGenAnimDispatch.{h,cpp}`, edits to TheatreShots.{h,cpp} (transient holder), TheatreTakeBase.h (enum appended),
  TheatreStatics.{h,cpp} (`TheatreExecutePythonCmdJson`, additive).
- D20: TheatreGenAnimSolver.{h,cpp} + 12 automation tests; NavDriver `SetForcedGaitIndex` (needed: GetGaitIndex derived gait from speed,
  so out-of-band legs got the wrong ramps - pre-existing bug for explicit gaits too).
- Phase E: `Blocking/TheatreGenAnimBaker.{h,cpp}` (editor subsystem, `Theatre.GenAnim.Bake[.Cancel]`), `TheatreGenAnimBakeCommon.{h,cpp}`
  (shared with spikes), `TheatreGenAnimSolveWorld.{h,cpp}`; spikes refactored onto the shared code.
- theatre_py suite 400 pass / 1 known fail. Line endings checked.

## Open items raised by the orchestrator
1. OD1: activation uses its own path, not doc 54's wrapped UTheatreAnimTake (that would put bake state in the shot uasset).
2. ABP gait source (GetGaitIndex) unconfirmed - affects look of out-of-band legs only.
3. Existing C++ Python call sites may double backslashes in returned paths (repr) - separate ticket.
4. Fingerprint is a readable string, not a hash (claim: engine SHA-256 unimplemented on Windows - UNCHECKED).
5. Empty `_v001` folder left on writer refusal; no baker automation tests; ball joints 90deg at idle (cosmetic).

## TOMORROW — lead checklist (fresh editor each step, sq02 > sh001 Shot mode, no leftover proxies, hands off during runs)
### 1. Build (the command that worked all day)
```
cd /d C:\dev\UnrealEngine
Engine\Build\BatchFiles\Build.bat TheatreEditor Win64 Development -WaitMutex
```
Compile-risk spots: TheatreGenAnimTake.cpp ~876-905 (OnPrimChanged AddLambda/Remove), StaticEnum/GetNameStringByValue, TryGet*Field;
TheatreShots.h UPROPERTY TMap with forward-decl; TheatreGenAnimBaker.h (UHT + namespace + TSharedPtr incomplete type);
TheatreGenAnimBaker.cpp (PreBeginPIE lambda, AnimClass.Get(), FRotator float/double, VtTokenArray); BakeCommon.cpp
(GetNameSafe(UPhysicsAsset*) - needs PhysicsEngine/PhysicsAsset.h, non-const CaptureSourceFrame); ReadbackSpike TFunction from fn ptr;
Solver `[&]` lambdas.

### 2. Solver tests
```
Automation RunTests Theatre.GenAnim.Solver
```
Pass = 12/12 (incl. GaitGapPicksNearestBandAndHitsTime, NearestBandTieKeepsLowerGait, SelfConsistentLegNeverFlagged, DrivenLegGaitIndexParallelToSpeed).

### 3. 72 Hz regression (proves the shared-code refactor changed nothing)
```
Theatre.Nav.DriverSpeedCmS -1
Theatre.Nav.DriverAccelCmS2 -1
Theatre.Nav.Group.MarkApproachDecelCmS2 -1
Theatre.Nav.AgentRadiusCm 34
Theatre.Nav.AgentHeightCm 180
Theatre.Nav.Corner.Round 1
Theatre.Nav.Corner.MinRadiusCm 50
Theatre.Nav.Corner.LatAccelCmS2 600
Theatre.GenAnim.RecordSpike.Abort
Theatre.GenAnim.RecordPathSpike 15 72 4109.77 229.94 -0.5 5454.6 347.6 -0.5 450 5367.4 1343.8 -0.5 450
```
Pass = off-dt 0 of 1080 for A and B, both settle t=6.86s, max root delta 0.0000cm, fixed step restored.

### 4. Phase C smoke test (replace genAnim_<8hex> with the id Take.Create prints)
```
Theatre.GenAnim.Take.Create /world/sq02/chr/hero1_1 smoketest
Theatre.GenAnim.Take.List
Theatre.GenAnim.Take.AddMark /world/sq02/takes/hero1_1/genAnim_<8hex> 5454.6 347.6 -0.5
Theatre.GenAnim.Take.AddMark /world/sq02/takes/hero1_1/genAnim_<8hex> 5367.4 1343.8 -0.5
Theatre.GenAnim.Take.Reconcile
Theatre.GenAnim.Take.List
```
Expect marks=3 state=NeverBaked active=0; a `refresh … source=notice` line within ~1s of AddMark; exit+re-enter sh001 -> `source=load`,
same GUID. Ctrl+Z once -> `repaired missing take arc for slot 'hero1_1'` automatically; Ctrl+Y/Ctrl+Z -> at most one repair each (no loop).

### 5. First real bake (uses the take from step 4)
```
Theatre.Nav.DriverSpeedCmS -1
Theatre.Nav.DriverAccelCmS2 -1
Theatre.Nav.Group.MarkApproachDecelCmS2 -1
Theatre.Nav.AgentRadiusCm 34
Theatre.Nav.AgentHeightCm 180
Theatre.Nav.AgentMaxClimbCm 35
Theatre.Nav.AgentMaxSlopeDeg 44
Theatre.Nav.Corner.Round 1
Theatre.Nav.Corner.MinRadiusCm 50
Theatre.Nav.Corner.LatAccelCmS2 600
Theatre.GenAnim.Bake.VerifyRootDeterminism 1
Theatre.GenAnim.Bake /world/sq02/takes/hero1_1/genAnim_<8hex> verify
Theatre.GenAnim.Take.List
```
Pass = BEGIN line (start 1001, 72Hz k=3), spawn "after 1 frame(s)", off-dt 0 both runs, root determinism PASS, marks within +-1 frame,
JOINT ORDER PASS, CACHE WRITTEN scales time-sampled, FRESH + activated, TIME ORIGIN 1001.000, READBACK PASS, `GenAnim.Bake END OK`,
List shows state=Fresh active=1. Then scrub: Manny walks the L upright, rounds the corner, stops on the goal, never vanishes.
Failure-line meanings are in the orchestrator report copy inside RUN-STATE "Phase 4".

## After the gate
Phase F (card UI per D15 / the mock) then G (QA). Also: regenerate nothing - theatre_tools.json was regenerated in Phase A (117 tools).

## 2026-09-26 pre-build pass (main session, direct edits, UNBUILT)
- Compile-risk list checked against engine headers: OnPrimChanged AddLambda/Remove (DECLARE_EVENT, public add/remove) OK;
  TMap<FGuid,TObjectPtr<fwd>> UPROPERTY OK; Baker.h (EditorSubsystem + UnrealEd deps present, Theatre is an Editor module;
  TSharedPtr to incomplete type is safe; OnPathFinished is not a UFUNCTION) OK; AnimClass public/not deprecated OK;
  BakeCommon already includes PhysicsAsset.h; CaptureSourceFrame call sites pass non-const OK; solver lambdas all return.
  NOT checkable statically: StaticEnum/GetNameStringByValue, TryGet*Field overloads, FRotator ctor overloads - the build decides.
- BUG FIXED in TheatreGenAnimSolver.cpp SolveAtGait: the untimed-leg branch never set OutV0, so every untimed leg after a PASS
  mark was modelled as starting from REST (late arrivals). Now carries CarryInCmS like both timed branches + ComputeCruiseForGait.
  No automation test encoded the old behaviour.
- doc 53: §12.9 added (the 7 gate-proven baker requirements); the cache-layer row now says scales are time-sampled.
- Confirmed: the baker takes its time origin from the shot root (via get_gen_anim_take) and refuses on disagreement with
  UTheatreShots::ShotStartFrame.
Next step unchanged: the build (step 1 above).

## 2026-09-26 progress
- Build OK (after TheatreExecutePythonCmdJson takes the FJsonObject; FJsonObject::Values is not FString-keyed).
- Solver tests 12/12 (AuthoredTravelSolvesCruise retargeted 8s->12s: 8s was physically infeasible, min 8.485s).
- 72Hz regression PASS (root 0.0000cm; moving bone delta 6.25cm vs 0.14 yesterday - D14 RNG, diagnostic).
- Take smoke A-C PASS. Undo test exposed a PRE-EXISTING bug: UTheatreTimeline::AddActor spawned stand-ins via EditorActorSubsystem -> 'Add Actor' undo transactions; FIXED (direct SpawnActor, RF_Transactional kept), lead verified. GenAnim edits have NO undo at all (Python writes open no transaction) - Phase F item.
- First bake REFUSED: step-5 block lacked Theatre.Nav.AgentMaxClimbCm / AgentMaxSlopeDeg (never defaulted by design). Block fixed (35 / 44, biped defaults, bMeasured=false).
- FIRST REAL BAKE WORKS END TO END (2026-09-26): genAnim_ab484029 (hero1_1, L path) baked at 72Hz k=3, root determinism 0.0000cm,
  marks START exact / PASS -0.32f / GOAL -1.06f (rest 0.08cm), cache v002 written (328 frames 1001..1328, scales time-sampled),
  recorded FRESH, activated, lead confirmed playback by scrubbing.
  Fixes on the way: CallPython accepts raw-string results (theatre_dispatch passes str through un-JSON'd); take_view reports
  bake.cache ANCHORED to the genanim file (was raw relative -> ActivateTake resolved it against Engine/Binaries/Win64 and wrote a
  broken lay payload); ActivateTake refuses relative paths; 2 tests that pinned the relative path updated (400 pass / 1 known).
- OPEN: state=SolverDrift after every editor restart - the fingerprint includes console CVars that reset (AgentMaxClimbCm etc.).
  Recommend moving bake-relevant nav/agent params into persistent project settings before Phase F (DRIFT badge would cry wolf).
- OPEN: END line said "verify not requested" although `verify` was passed (activation had failed first) - re-bake to confirm.
- OPEN: GenAnim edits have no undo (Phase F). Existing AS_Animation hash-collision warning = multi-character watch item.

## PHASE 4 GATE — PASSED 2026-09-26 (lead-run)
Re-bake of genAnim_ab484029 with verify: state Fresh after CVars re-typed (drift was only the reset CVars); root determinism
0.0000cm 982/982; marks START 0 / PASS -0.32f / GOAL -1.06f rest 0.08cm; cache v003 written; FRESH + ACTIVE; stage resync 7.0s;
READBACK PASS max 0.0081cm root 0.0006cm rot 0.173deg, time origin 1001.000, 318/318 aligned, bounds-out 0, path ratio 1.00000.
UE named the new anim asset AS_Animation2 (no clobber of AS_Animation) - still verify with 2 characters active at once.
Disk leftovers: empty genanim_ab484029_v001/ folder, unreferenced v002 cache (versions immutable; no prune tool yet).
NEXT: Phase F (card UI per D15 + mock) then G (QA). Carry into F: persistent nav/agent settings (drift cries wolf after restart),
GenAnim undo (none today), cache-version prune tool, GOAL arrives ~1 frame early vs prediction (watch), multi-character check.
