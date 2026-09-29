# CHECKPOINT 2026-09-28 — GenAnim code review + fix batches, PIP, console camera save — RESUME HERE

Previous checkpoint: `.crew/CHECKPOINT-2026-09-25-genanim-phase4.md` (Phase F built + lead-tested; its bottom has a 2026-09-28 log).
Guardrail (lead, 2026-09-28): code reviewers SUGGEST fixes to the main agent/orchestrator, never implement them.

## Build / verification state at end of day
| Change set | Built | Lead-verified |
|---|---|---|
| Waypoints/marks/paths destroyed on shot exit (OnShotUnloaded) | yes | yes (with Batch 1) |
| Batch 1 (lifecycle + leaks + no shot exit mid-bake) | yes | YES ("batch1 works") |
| Batch 2 (undo integrity, ActivateTake, card locks, double commits, proximity perf) | yes (NormalizePath C2668 fixed first) | NOT explicitly tested |
| GOAL Travel field accepts a typed time when blank | yes | not explicitly tested |
| Shell camera PIP re-enabled, off only while console open | yes | YES ("pips work now") |
| Console camera moves written back to USD in Set Design | **NO - UNBUILT** | no |

## What was done (detail)
### Code review (3 x ue5-code-reviewer, read-only)
Take core, baker/solver, editor UI+timeline. Findings triaged in chat; batches below. Reviewer left an untracked
memory file at `Source/.claude/agent-memory/ue5-code-reviewer/` - LEAD TO DECIDE (delete / move out of repo).

### Shot-scoped marks + no exit mid-bake
- `UTheatreTimeline::OnShotUnloaded` (new); `UnloadShot` calls `UTheatreShots::OnShotUnload()` (had NO caller) then broadcasts;
  `LoadShot` unloads the previous shot. GenAnim editor subsystem + waypoint editor tear down on it; map change (NewMap/WorldTornDown) too.
- `UTheatreTimeline::CanLeaveCurrentShot()` false while a GenAnim bake runs: Shots breadcrumb + Set/Shot Design switch disabled
  (tooltip), `ExitToSceneView` (now returns bool) and `LoadShot` refuse; baker also cancels on OnShotUnloaded (backstop) and
  re-checks the shot before committing.

### Batch 1 (verified)
Dup `UnescapePythonStrRepr` -> one in `TheatreGenAnimDispatch.h` (TrajectoryCache.cpp keeps its own - other module);
`GenAnimTakes` NonTransactional; notice unbinds from the bound stage actor; baker: refuse on stray proxies + exactly-one-after-spawn,
proxy RF_Transient + gizmo-locked (NOT outliner-hidden, deliberate), ignore list from the validated stage actor, a.ForceEvalRawData
restored with original set-by, cancel only stops OUR verify; handles: no export/duplicate, no Delete key, editor-only; path comp
unselectable; dead-handle respawn; OnSectionSelected silent clear (no teardown on re-click); no self-proximity; bar weak-take guards;
no double subscribe; no preview spawn on shutdown.

### Batch 2 (built, untested)
- Undo: `restore_gen_anim_marks` "already at target" no-op now wins over expected_current (theatre_py + test; suite 429 pass / 1 known
  `test_author_kit_item`); per-take undo generation - a refusal expires ALL that take's steps + toast; HasExpired true while baking;
  baker holds an UndoBarrier for the whole bake.
- ActivateTake: lock-gated (baker's own take exempt); `RefreshProjectionInternal` returns bool and aborts; all checks (relative/missing
  cache, empty lay) BEFORE OD8 deactivation; rollback (unload + re-activate prior) on failure. SUCCESS TEST = load result "true"
  case-insensitive - UNVERIFIED ASSUMPTION: if every Activate rolls back, the error prints what came back.
- Console Take.Create/AddMark/SetMark/Delete route via TheatreGenAnim::Edit (undoable, lock-refused).
- Card: grid + tool row locked during ANY bake or pending edits; Play/Re-bake disabled while another take bakes; edit refusals shown
  in footer ("Edit refused: ...") via `UTheatreGenAnimEditorSubsystem::MakeEditDone`; OnEndSliderMovement bindings removed (engine
  fires both on one release); handle commits skip Interactive + per-handle LastCommittedLocation; SampleAtFrame binary search.
- Build fix: `NormalizePath` single copy in TheatreGenAnimBakeCommon (unity-blob C2668).

### Other fixes
- GOAL Travel: SNumericEntryBox routes EVERY commit to OnUndeterminedValueCommitted while the value is unset; the card handler now
  parses numbers there too (`STheatreGenAnimCard.cpp`).
- PIP: the real PIP is the shell's `FTheatrePipController` (launcher, `Engine/Source/Programs/TheatreEditor/...`), construction had been
  commented out. Re-enabled, gated on `bPreviewSelectedCameras` (console forces it off while open, restores on close; polled 4 Hz).
  Plugin's unconditional disables (Theatre.cpp startup, STimelineOutliner x2) removed.
- Console camera save (UNBUILT): console moves set the actor directly, USD never heard. New `FTheatreCameraConsoleModule::
  NotifyCameraMovedByConsole` + debounced (0.35 s idle) write-back mirroring the gizmo's RelativeLocation/Rotation broadcast in one
  transaction; flush on `UTheatreStatics::OnPreSaveStage` (new), deselect (context dtor), console close, mode switch. Set Design only,
  never while recording. Recording reviewed: unaffected (write-back refuses in Shot Design and while recording; recording context owns
  the camera and the live context stands down).

## ON RESUME - in order
1. **Build** (console write-back is unbuilt):
   `cd /d C:\dev\UnrealEngine` / `Engine\Build\BatchFiles\Build.bat TheatreEditor Win64 Development -WaitMutex`
   Before merge to release also: `... -WaitMutex -DisableAdaptiveUnity` (flushes remaining unity clashes).
2. **Console camera save test (Set Design):** move camera with controller -> log `[CameraConsole] wrote <cam>'s transform back to USD`
   once per move; move + Save immediately -> that line BEFORE the save line; exit/re-enter -> camera kept; Ctrl+Z = one move back.
   Assumption: if a GIZMO camera move in Set Design does not persist either, it is a deeper stage-actor problem.
   Recording check (Shot Design): 5 s controller take, scrub follows it, NO `[CameraConsole] wrote` line, re-enter plays the same.
3. **Batch 2 + Travel test:** Activate a Fresh take (no rollback error); card spin-drag Hold -> one set_gen_anim_mark, Ctrl+Z/Y one step
   each; handle drag + Ctrl+Z once returns both mark and handle (core #18: 1 vs 2 undo steps); console SetMark then undo; during a bake
   Ctrl+Z inert, other take's grid locked, Play disabled; two-mark take: type 8 into GOAL Travel -> sticks, take goes STALE.
4. **STOP/GOAL bake** - block delivered in chat 2026-09-28 (sq02 sh001, hero1_1, take "stoptest": START auto -> AddMark 5454.6 347.6 -0.5
   -> AddMark 5367.4 1343.8 -0.5 -> SetMark <MID> hold=2; bake with verify, VerifyRootDeterminism 1). Lead sends back: 3 predicted
   mark lines, STOP measured arrive/leave + any STALL/missed line, GOALTIMING line, CSV path, root determinism + END line.
   Expectation: STOP bug confirmed = arrive on time, leave ~2 s late + STALL (fix: approach arrival 0, stall rule off while settling).
   GOAL: analyse CSV (last-second speed vs sqrt(2ad), glide length) - diagnostic before any fix.

## Open questions for the lead
- Shell exposes duplicate/copy? (if not, viewport Delete was the only handle-leak route)
- Non-72 Hz shots: warn or refuse? (recommend warn)
- Reviewer memory file in `Source/.claude/agent-memory/` - delete or move?
- Shot Design: should console camera moves outside a recording also be written (to the shot's edits layer, per the 2026-09-11 drag
  ruling)? Not done - could fight an active camera take.
- `TheatreTimeline.h/.cpp` changed on disk after my Batch 1 edits - assumed the lead's; confirm.

## Remaining backlog (not in any batch)
- Medium: core #9 notice filter (legacy activation doesn't refresh GenAnim, ancestor resyncs dropped, StartsWith matches /takes_old);
  core #8 arc repair can write inside an unrelated transaction; baker #9 solver vs driver turn time for |turn| > 180; baker #14 cancel
  during determinism re-run discards run 0; UI #17 mark selection rebuilds rows (loses half-typed text); UI #12 bar labels vs doc 55 §5.2
  (Fresh has no "baked · Nf / not active" badge; STALE vs DIRTY).
- Low: core #10-#17, baker #6/#7 (timeline transport Play mid-bake)/#11/#15-#19, UI #13/#15/#18, duplicated helpers.
- Phase F acceptance without a result: A1 undo (now worth testing), A2 settings across restart, A3 bar states + selection sync,
  A4 2+ characters (ghosts, proximity, AS_Animation naming).
- Phase G QA not started; no baker automation tests exist.
- Carried: delete-active-take saves lay (v1 accepted); ball joints 90deg; C++ repr backslash ticket; sq01 guard; manny_rig overs;
  OD1-OD8 + PF1-PF18 unreviewed; CLAUDE.md has no GenAnimTake section.
