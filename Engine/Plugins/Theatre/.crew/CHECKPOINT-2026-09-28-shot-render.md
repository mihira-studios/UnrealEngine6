# CHECKPOINT 2026-09-28 — Theatre Shot Render

> **CHECKPOINT 2026-10-02 (lead: "ok save this as a checkpoint please").** The Render button WORKS end to end in
> Theatre.exe. START AT "## CHECKPOINT 2026-10-02 — RESUME HERE" at the very bottom of this file. Everything above it
> is history (the 2026-09-30 pause point included).

**State (original 2026-09-28 header, superseded; see pause point): PLANNED, NOT BUILT.** Lead instruction: "DO NOT BUILD ANYTHING YET". No source, Build.cs,
.uplugin, content, or git touched. Next action = lead answers Q1–Q10 (Q4 + Q6 first), then fold
rulings into docs 56–61. Building waits for an explicit lead go.

## Docs (`.crew/design/`)
- `56-brief-shot-render.md` — ideation brief (some ratified items now contradicted — see below)
- `57-architecture-shot-render.md` — architecture, **unreviewed**
- `58-ADR-render-manifest-schema-v1.md` — PROPOSED
- `59-ADR-render-output-path-convention.md` — PROPOSED
- `60-ADR-cryptomatte-id-naming.md` — PROPOSED
- `61-plan-shot-render.md` — phased plan; phase 0 = stage-in-`-game` parity spike with numeric go/no-go; Q1–Q10 at bottom

## Ratified by lead (this session)
- Render button on the scene (shot-design) timeline; all shots default, subset selectable, per-shot outputs.
- Everything animated is baked to USD time samples.
- **Save-then-render from disk, out-of-process `-game`** (option 2).
- Render process loads the default Theatre map (preloaded UE actors); lighting/HDRI UX out of scope.
- **No temporary `ULevelSequence`** — stage is `{seq}_scene.usda` + `_scene_clips.usda` (value clips).
- Accepted defaults: camera validation refuses whole render; fixed pass preset (multilayer EXR beauty+normal+depth, Cryptomatte EXR, optional preview movie); output `{shot}/render/v###/` never overwritten; dirty level → warn; Render not on agent tool surface; viewport-parity stage settings (purposes/materialPurpose/renderContext) carried in manifest.

## Core design (PROPOSED unless above)
- Custom `UMovieGraphDataSourceBase` subclass (`MovieGraphDataTypes.h:274`) selected via
  `FMovieGraphInitConfig::DataSourceClass`; custom executor in the render process (`-MoviePipelineLocalExecutorClass`)
  because stock executors pass default InitConfig. Time driver = `AUsdStageActor::SetTime` only; detach the actor's internal LevelSequence.
- Editor writes versioned `render_manifest.json`; strict reader rejects unknown fields.
- Frame ranges from saved `scene_clips` metadata, not `UTheatreShots` arithmetic; handles 0; shutter frame-open.
- Progress/cancel via files in version folder + exit code; version folder claimed by staging-dir rename.

## Source findings that overturn brief items (verified by main agent where marked ✔)
1. ✔ **Skel/groom/geocache translators register only `if (GIsEditor)`** (`USDSchemas/Private/USDSchemasModule.cpp:68-74`) → under `-game` GenAnim characters render bind-pose static, no error. Fix: render process registers `FUsdSkelSkeletonTranslator` itself. **New kill-shot; spike S2/S3.** Fallback if it fails: editor-mode child-process/PIE render — needs lead ruling.
2. TheatreMeshTranslator is an output-equivalent fast path w/ fallback (`TheatreGeomMeshTranslator.h:11-37`) → my "must run at render time" claim was wrong; recommend dropping (Q2).
3. ✔ MRQ writes wall-clock metadata into every EXR (`MovieGraphPipeline.cpp:1603-1605`) → bit-identical AC impossible; use pixel-identical (Q3).
4. ✔ Scene mode renders through baked `cam_<scope>` (`TheatreTimeline.cpp:1125`); clip manifest drops un-sampled attrs → render via `cam_<scope>`, `ActiveCamera` for validation only (Q1).
5. `TheatreRender` proposed UncookedOnly, not Runtime, + `TheatreRenderEditor` Editor module (Q5).

## 2026-09-30 — vanilla 5.8.3 camera finding (resolved)
- Lead loaded `{seq}_scene.usda` in vanilla 5.8.3: scrubbing/playing the stage actor's generated LevelSequence
  in Sequencer moved cars/bipeds/intrinsics but NOT `cam_<scope>`; no transform keys on the camera.
- Data is fine (Maya + Houdini resolve camera motion). Theatre scene mode moves the camera.
- **Vanilla with the stage actor's `Time` property (= `SetTime`) moves the camera — test passed.**
- Cause (source-read, partly unverified): `USDLevelSequenceHelper.cpp` adds a component-bound transform track
  (`AddCommonTracks` :2200/:2333, `AddCameraTracks` :3570), keyed from layer-stack time samples and filed by
  strongest spec layer (:1448). Clip-only camera samples → keyless/misfiled track that Sequencer evaluates
  after the stage's Time track, pinning the camera. Why cars escape: not verified.
- **Consequence:** Q1 unblocked. "No LevelSequence, `SetTime` only" (existing design principle) is now a hard
  render-path invariant: the helper's sequence must never EVALUATE in the render process. Open for phase 0:
  can `-game` prevent the helper creating/binding it at all, or only guarantee it's never evaluated?
  Add S3 check: `cam_<scope>` world xform differs across 3 frames × 2 shots, SetTime-driven, no sequence player.
- Q4 settled by data: clips windows are closed (`add_shot_clip.py:115-141`, `update_master_clips.py:76-80`,
  `shot_end = 1001+n`) → n+1 frames. Supersedes "120, half-open".
  **RULED (lead, 2026-09-30): roll with n+1.** Verified on cor `sc_01_scene_clips.usda`: sh001 plays stage 0..360
  = clip 1001..1361 = 361 frames; scene 0..1084 = 1085 frames for 1080 frames of durations. Render reads windows
  from clips, so a later rollback to `shot_end = 1001+n-1` is a data change only (regenerate clips), no render
  code change. Open check (lead, optional): 1-frame hold at cuts if anim was authored to 1001+n-1.
- **Q6 DEFERRED (lead, 2026-09-30):** "flag this, but don't worry about this as of now" — actor settings not used
  meaningfully. Options on file: plugin-shipped map vs snapshot-current-level-at-Render (parity by construction;
  kill-shot = saving the unsaved Template_Default copy / non-/Game map failing to load in the child). Phase 0
  spike uses whichever loads; decision revisited before P4.
- Q1 effectively unblocked by the Time-property test (render via `cam_<scope>`); lead confirm pending.
- Pre-existing bug, flagged not fixed: `TheatreTimeline.cpp:1116-1122` `EndFrame = Σceil(dur·fps)` omits the
  per-shot +1 → timeline ends at 1080 on cor sc_01, stage `endTimeCode` is 1084.
- Plan clarified to lead: MRQ owns the frame loop; `UTheatreRenderDataSource::SyncDataSourceTime` →
  `AUsdStageActor::SetTime` is the only time driver. Risks named: fractional sub-sample times; skel pose
  lagging one tick behind SetTime (caught by S3 bone check); fallback = own SetTime+HighResShot loop (preview
  only, loses passes/crypto/AA — must not be picked silently).

## 2026-09-30 — orchestrator doc pass DONE (docs 56–61 updated; ledger `.crew/RUN-STATE-2026-09-30-shot-render-docs.md`)
- Accepted by lead ("fine"): Q1, Q2, Q3, Q5, Q7, Q8. Q4 n+1. Q6 deferred. Open: Q9, Q10, **Q11 (new)**.
- ✔ **Q11 — MRQ time offset.** `MovieGraphCoreTimeStep.cpp:462` passes `CurrentTimeInRoot + MotionBlurCenteringOffsetTime
  + ShutterOffsetFrameTime` to `SyncDataSourceTime` (:555); centering offset = half a temporal sample (:775), never
  zero (:727-733 clamps shutter to ≥1/360). Temporal 1 + default blur 0.5 → +0.25 frame on EVERY frame. So
  "reject non-integer" refuses everything; pass-through renders ¼ frame late and the last frame of each shot
  blends toward the next clip. Options: (a) orchestrator's — use un-offset `ShotInfo.CurrentTimeInRoot`, exact
  integer; (b) main agent's — floor to display frame + assert the fractional part equals the expected offset.
- ✔ **ADR 60 mechanism impossible:** `UMovieGraphObjectIdNode` is `final`
  (`MoviePipelineMaskRenderPass/Public/Graph/MovieGraphObjectIdNode.h:16`). Revised: own node on
  `UMovieGraphImagePassBaseNode` + forked pass → bigger fork; S4 grows. Feeds Q10.
- Engine tree is 5.8.2 (lead's vanilla test was 5.8.3). Helper LevelSequence is rebuilt+bound on every stage load,
  no gate → invariant is "never evaluated", not "never created".
- Q7 correction: EXR bit depth is per-layer; depth already 32-bit by default.

## 2026-09-30 — lead rulings after doc pass
- **S1 ANSWERED (lead):** `Theatre.exe` cannot run `-game` and has **no PIE support** — it is a separate program
  module (like LiveLinkEditor). ⇒ every render path runs in the stock `UnrealEditor[-Cmd].exe` binary of the same
  engine build, as a child process. In-process PIE render inside Theatre.exe is impossible.
- **Scope cut (lead):** v1 = beauty pass only, image sequence, target resolution via MRQ. Cryptomatte/ADR 60/S4
  dropped from v1 (Q10 moot for v1). Normal/depth not in first test.
- **Sub-frame (lead):** first test renders with NO sub-frame fix — observe the ¼-frame offset empirically.
- Lead: 5.8.3 vanilla camera test counts as proof for this 5.8.2 tree. "LevelSequence not loaded" meant the
  Sequencer UI is never shown; helper sequence still exists internally and must never be evaluated.

## 2026-09-30 — CORRECTION to Q11 + spike written
- ✔ **Q11 premise was WRONG (main agent's error).** `MovieGraphCoreTimeStep.cpp:745-775`: default ShutterTiming =
  FrameCenter (`MovieGraphCameraNode.h:19`) → ShutterOffset = −open/2; centering = +sample/2 = +open/2 at temporal 1
  → they CANCEL → integer times reach SyncDataSourceTime. +¼ frame only with ShutterTiming=FrameOpen.
  ⇒ The ratified "shutter frame-open" default is precisely the setting that CREATES the offset. Recommend: temporal 1
  + FrameCenter; Q11 dissolves. Needs lead ruling (reverses a ratified default). Docs 56/57/61 still describe the
  wrong premise — fix on next doc pass.
- **Spike written (NOT built)** at `C:\projects\cor\render_spike\` (RenderSpike.uproject, plugin TheatreRenderSpike,
  README-spike.md). Console: `Theatre.RenderSpike <preset> <first> <last> [label] [camPath]`. PIE-based, custom
  UMovieGraphDataSourceBase, raw SetTime. No null-unsafe `Job->Sequence` use found on path; needs a PlayerController
  (`MovieGraphCoreTimeStep.cpp:785`). Init deferred 1 frame after PostPIEStarted. Output name must use `{job_name}`.

## SPIKE RESULT (2026-09-30 evening) — RENDER PATH WORKS
- Built (705 s, lead-authorized "yes, run it") and ran. Run 4 = the valid one: 21 frames 350..370,
  `Saved/MovieRenders/.Layer1.0350..0370.jpeg` (run 1, static master only, archived in `_run1_static_master/`).
- **Scene assembly (lead, 2026-09-30):** "open sc_01_scene.usda, and then sublayer sc_01_scene_clips.usda into it, on top
  of the already loaded _master.usda file". On disk `sc_01_scene.usda` subLayers = `['master/sc_01_master.usda']` only,
  no start/endTimeCode. ⇒ doc 57:282 ("scene.usda subLayers [scene_clips, master]") is FALSE for real files;
  `update_master_clips.py:150-155` only writes that on first creation. CLAUDE.md "Sequence Layer Layout" is also wrong.
  Render child MUST insert `manifest.clipsLayer` at index 0 in memory, never save. Driver does this
  (`run_spike.py::_pin_and_assemble`), saves the level BEFORE loading USD, `Reload(force=True)` before quit.
  Verified: scene.usda hash + mtime (2026-09-28 10:59) unchanged after run.
- **Proven:** SetTime-only drive (no LevelSequence) animates camera AND skel chars; cam_sc_01 resolves; UE loc matches
  USD×100 Y↔Z; shot cut at 361 lands exactly on the clip boundary (clips active 0/361/602/843/964). AUsdStageActor
  does NOT clamp to the stage's [0,0] authored range.
- **Q11 verified at defaults:** every OUTPUT frame hit SyncDataSourceTime as an exact integer (subframe 0).
- **FINDING A (needs lead ruling):** one DISCARDED sample at 350.499 (GFrame 482) = MRQ first-frame motion-blur
  emulation (`MovieGraphCoreTimeStep.cpp:317-340`, upper bound − 1 tick). Default graph has
  bEmulateFirstFrameMotionBlur=true. The literal "assert on any non-integer" would FAIL every job.
  Plan 61:190 ratifies BOTH `bEmulateMotionBlur=false` AND "warm-up held at first frame" — MUTUALLY EXCLUSIVE:
  with emulate=false warm-up walks BACK N frames (`:178-183`), i.e. into the previous shot.
  **Evidence:** frame 361 (first frame after a cut, TAA history from the other shot) is heavily ghosted/smeared; clean by
  370. Walking warm-up into the previous shot would give every shot's frame 1 this defect.
  **Rec:** keep emulate=TRUE (warm-up holds at first frame); scope the assert to OUTPUT samples only (or snap
  SetTime to round(time) and log the discarded sub-frame). Rounding makes the emulation frame a no-op (zero velocity) —
  consistent with "no sub-frame / no temporal MB".
- **FINDING B:** clip-assembled stage → handled `ensure(ParentNode)` at `USDLevelSequenceHelper.cpp:1586`
  (`AddSkeletalTracks`, skel anim reached via value clips). No visible effect; stock UE; Theatre editor likely hits it too.
  An ensure in a headless child still writes a crash report dir (`Saved/Crashes/UECC-...`) — child must not treat it as failure.
- **FINDING C (plan 61 "exit-code delivery"):** run 4 rendered successfully, logged "Exiting.", then died
  0xC0000005 AFTER log close (exit -1073741819). Runs 1/3 (static stage) exited 0. ⇒ exit code is NOT a reliable
  success signal. Rec: child writes a completion marker (e.g. `render_manifest.json` status=complete + file count)
  before quit; parent trusts the marker, exit code only as secondary.
- **FINDING D:** `-ExecutePythonScript` quits the editor as soon as the script returns unless
  `unreal.EditorPythonScripting.set_keep_python_script_alive(True)` (`EditorPythonExecuter.cpp:73-75`); editor calls
  inside a slate post-tick callback re-enter it (crash in SaveWorld) → needs a busy guard. Both fixed in the driver.
- Output: pillarboxed 2.39 into 1920×1080 (CineCamera constrain aspect) — expected; JPEG from DefaultRenderGraph.

## RULINGS AFTER SPIKE (lead, 2026-09-30)
- **Warm-up: "agreed"** → emulate-first-frame-MB ON, warm-up holds at first frame. Whole-frame rule = MY decision:
  snap round(time) + log residual; hard-fail only if the output frame (`ShotInfo.CurrentTimeInRoot`) is non-integer.
- **Child route: "it will *have* to be the editor route."** → child = stock `UnrealEditor.exe` in EDITOR mode + PIE
  (as the spike). `-game` DROPPED: F1/S2/P1.4 obsolete; S3 shrinks to child-vs-lead-editor parity.
- **New editor-route risks (mine, unruled):** (1) Theatre modules load in the child — TheatreAgentBridge binds 7878
  already held by the lead's editor → rec: `-TheatreRenderManifest` flag checked by every module's StartupModule,
  bridge first; (2) two editors on one .uproject → child must never save a package/layer (spike driver saved
  /Game/Maps/Spike — must not in prod), audit Saved/Config/autosave writes; (3) Q6 map pulled into Phase 0 →
  rec: unsaved new level from Template_Default; (4) ~1.5 min boot per render → accept v1, measure in S7.
- CLAUDE.md "Sequence Layer Layout" fixed (lead: "yes please").
- **Shot-wise only (lead):** "i would prefer that, at all times, we are able to render only shot-wise". MY reading:
  render unit = exactly one clip window; no scene/multi-shot range; resolver refuses any range crossing a clip
  boundary (spike frame 361 = cross-cut TAA ghosting). N shots = N independent MRQ shots, own warm-up, own v###.
  Rec: one child runs the N shots sequentially (boot once); per-shot failure doesn't abort the rest.
  **CONFIRMED (lead, 2026-09-30): "you got em all right"** → reading + one-child-sequential + per-shot failure
  isolation are all RULED. Scene playblast = later post-step concat, not a render mode.
- **Q8 REVERSED (lead, 2026-09-30): "ok, do this, but see if you can make this configurable; pretty sure this is not a one
  way gate".** Spike 1920x1080 through cam_sc_01 (24.89x10.41 mm, aspect 2.391) got ~138 px CineCamera letterbox bands.
  Now: resolution derived per shot from filmback aspect; `UTheatreRenderSettings` (FitWidth default / FitHeight /
  Explicit, anchor 1920, bRoundToEven); resolved size in manifest `shots[].output` (child never reads settings);
  constrain-aspect stays ON; sc_01 = 1920x804. Folded into 56/57 (§8, V14)/58/61 (P1.6).

## MY DECISIONS on docs-writer step-5 open items (2026-09-30 night; not lead rulings)
1. **Render trigger:** C++ in `TheatreRender`. It reads `-TheatreRenderManifest=<path>` and, after editor init,
   creates an unsaved level, spawns/repoints the stage actor, starts PIE and runs the shots. **No Python on the render
   path.** The spike's `-ExecutePythonScript` driver is harness-only; it needed keep-alive and re-entrancy workarounds,
   which is itself the reason not to ship it. Doc 57 §6's `-MoviePipelineLocalExecutorClass` / `?game=` trigger is dead.
2. **TheatreMeshTranslator loads in the child:** acceptable. It's a byte-identical memo, and the lead's editor loads it
   too, so parity improves. S3(i) inventory confirms it.
3. **Theatre viewport helpers in the child:** open. The child's level is fresh, and the S3 visual A/B confirms AC6.
4. **Stock UnrealEditor target:** built in this tree now (spike). Local-only for v1; no farm story needed.
5. **Headless:** v1 = windowed child (may be minimized). `-RenderOffscreen` with PIE is an optional probe in S7.
6. ADR 58 context (manifest-only rationale re-grounded on "separate process"), ADR 60 (`-game` hit-proxy risk moot)
   annotated by me.

## S1d — CODE WRITTEN, NOT BUILT (2026-09-30 night)
- `Source/Theatre/Public/TheatreRenderChild.h` (new, header-only): `TheatreRenderChild::IsRenderChild()` /
  `GetManifestPath()` from `-TheatreRenderManifest=<path>`.
- Guards: `TheatreAgentBridge::StartupModule` (no HTTP server, no token mint); `TheatreEditor::StartupModule`
  (early-return after the commandlet check, but first disables the engine package autosave in memory: no panels, no
  `TryAutoOpenScene`, no Theatre autosave ticker; shutdown is already null-guarded); `Theatre::StartupModule` (skip
  `ImportTheatrePythonModules`, which regenerates the git-tracked theatre_tools.json/.pyi). Kept ON for parity:
  `USD.GeneratePhysicsAssets=false`, the camera `RefreshCameraGizmos` hook, GenAnim CVar export, the Outliner VM
  listener, the CameraConsole sensor DB.
- Also outward-facing: PythonScriptPlugin pip-installs from pypi on every editor start (seen in the spike log).
  Child launch line must add `-ini:Engine:[/Script/PythonScriptPlugin.PythonScriptPluginSettings]:bRunPipInstallOnStartup=False`
  (`PythonScriptPlugin.cpp:1361`, setting at `PythonScriptPluginSettings.h:102`). Unverified that -ini reaches it.
- S1d test (after build): child with the flag while the lead's editor runs → no 7878 bind (lead's `/healthz` OK),
  no Theatre panels/auto-open, `theatre_tools.json` mtime unchanged, log lines "[render child] ...".
- S5 delegated to unreal-engineer (code only): C++ driver replacing run_spike.py, code-built graph + multi-layer EXR
  (beauty/normal/32-bit depth), FitWidth from filmback (sc_01 → 1920×804), snap-to-round data source,
  `render_result.json` marker.

## BACKLOG ITEMS — CODE WRITTEN, NOT BUILT (2026-09-30 night)
- **Chat timeout:** `IdleTimeOut` 120 (RULED, lead: "keep the idle default at 120") and `TotalTimeOut` 0. `TimeOut`
  is deprecated and ignored, with no migration (lead). Stop added to both panels, plus cancel-on-destroy through a
  shared cancel flag (mine). Spec 62 requires the host to cancel the turn on client disconnect; that's the lead's
  work in theatre_agents. Ship the host heartbeat with or before the panel.
- **Stage refresh:** `Theatre.RefreshStage`, `stagelib.refresh_stage`, `UTheatreStageRefreshLibrary`. The toolbar
  Refresh button was a no-op (SetRootLayer early-return); it's now rewired to retranslate (mine). **RULED (lead):
  "yes, include the asset layers in reload"**, now DONE in `refresh_stage.py` (GetUsedLayers as source "asset",
  same dirty refusal). Needs a `gen_theatre_api.generate()` run.

## (SUPERSEDED — see PAUSE POINT at the bottom) RESUME HERE (2026-09-30 night)
- Remaining Phase 0: S3c assert, S5 code-built graph + EXR + custom executor, S4 Cryptomatte fork, S6 determinism,
  S7 cost, S1b claim rename; + new: Theatre-enabled child with the render flag (bridge port). Then lead GO.
- ADRs 58/59/60 still PROPOSED. Backlog: stage refresh script, agent chat timeout (below).
- Spike build PAUSED by lead at 1991/4032 (UBT is building the stock UnrealEditor target's default engine plugins,
  never built in this tree before). Lead authorized me to build + run for the 2026-09-30 session ONLY — re-confirm.
- Resume (PowerShell; bash mangles the quotes):
  `& "C:\dev\UnrealEngine\Engine\Build\BatchFiles\Build.bat" UnrealEditor Win64 Development "-Project=C:\projects\cor\render_spike\RenderSpike.uproject" -WaitMutex`
  UBT is incremental — the finished 1991 actions are kept.
- Before running: edit `RenderSpike.uproject` → add `PythonScriptPlugin` enabled, `Theatre` disabled (stock USD path only).
- Run unattended: `UnrealEditor.exe "C:\projects\cor\render_spike\RenderSpike.uproject" -ExecutePythonScript="C:\projects\cor\render_spike\Scripts\run_spike.py" -log`
  (driver: new level from Template_Default, UsdStageActor → sc_01_scene.usda, `Theatre.RenderSpike DefaultRenderGraph 350 370`, quits after PIE).
  Log: `render_spike\Saved\Logs\RenderSpike.log`; frames: `render_spike\Saved\MovieRenders\` (names start with "." — `{sequence_name}` empty).
- **Q11 RULED (lead, 2026-09-30): "agreed"** → temporal 1 + ShutterTiming FrameCenter (reverses ratified Frame Open);
  integer times reach SyncDataSourceTime; keep the non-integer assert. Docs 56/57/61 need this fix.
- **Q9 RULED (lead, 2026-09-30):** "no, create a separate repo called renders under the project. for eg:
  C:\projects\cor\renders\sc_01\....." → renders NOT under `publish/`. Root = `{RootPath}/{proj}/renders/{seq}/`.
  **Confirmed (lead, 2026-09-30): "go with {shot}/v###, repo -> directory"** → final layout
  `{RootPath}/{proj}/renders/{seq}/{shot}/v###/`, plain directory (not git). ADR 59 must be rewritten for this root.

## FOLD-IN BACKLOG (lead, 2026-09-30) — unrelated to render, build alongside it
1. **Stage refresh script.** Lead needs a way / Python script to refresh the stage. Scope to confirm with lead:
   (a) Python-side pinned layers — `utils/layer_registry.py` has per-path `reload_pinned(path)` only, no reload-all;
   (b) UE `AUsdStageActor` recompose/reload; (c) both, in that order. Kill-shot: `Reload(force=True)` discards
   unsaved in-memory edits — the refresh MUST enumerate dirty layers first and refuse or require explicit confirm
   (same rule `report_asset_back_references` follows).
2. **Agent chat timeout.** `STheatreAgentChat.cpp:424-426` and `STheatreViewportAgentChat.cpp:2997-2999` set BOTH
   `SetTimeout` (total cap) and `SetActivityTimeout` (idle gap) from the single `UTheatreAgentSettings::TimeOut`
   (600 s). Long reasoning loops exceed the TOTAL cap. Proposed: split into two settings — total cap 0/none (or
   very large) + idle cap (~60–120 s); host emits a heartbeat NDJSON line (e.g. `{"type":"heartbeat"}`) every ~15 s
   during long steps so idle never trips while the agent is alive; panel ignores heartbeat but may show "still
   working (Ns)"; add/confirm a user Cancel that aborts the request. Needs: check how the panel treats unknown
   `type` values, and whether the agent host (external, chat 8080) can emit heartbeats.
   **INVESTIGATED 2026-09-30 — cleared.** Both panels dispatch on `type` with an if/else chain and NO else branch
   (`STheatreAgentChat.cpp:303-367`, `STheatreViewportAgentChat.cpp:180-270`) → unknown types are silently ignored,
   nothing written to history. Malformed JSON lines and empty lines are also dropped silently
   (`STheatreAgentChat.cpp:394-408`, `STheatreViewportAgentChat.cpp:493-525`). The only other per-line reaction is
   `final`+`clarification_needed`. ⇒ `{"type":"heartbeat"}\n` is safe. CAVEAT: a heartbeat only resets the
   ACTIVITY timer; the TOTAL `SetTimeout(TimeOut)` still kills at 600 s — the C++ split (or a larger TimeOut) is
   still required. Heartbeat must be newline-terminated and flushed per line.
1b. **Refresh use case (lead):** agents build/edit USD assets in-scene and some edits don't fully translate into UE;
   today the only fix is closing and reopening Theatre. Maya/Houdini external edits = nice-to-have. Since
   close/reopen fixes it, the data reaches disk and the fault is UE-side translation/resync (cf. memory
   "UE AUsdStageActor scoped-resync on sublayer insert"). ⇒ PRIMARY refresh = force the stage actor to
   re-translate from the CURRENT stage, NOT a Python reload from disk (that would discard unsaved agent edits).
   Disk reload (pinned layers + stage) = secondary mode for external edits, dirty-layer guard mandatory.

## Other findings
- MRQ + MoviePipelineMaskRenderPass plugins not enabled anywhere (plan P1.1).
- `GetExecutableForCommandlets()` may return `Theatre.exe` (skips EditorInit) — can it `-game`? spike S1.
- "Default map" is an unsaved copy of `Template_Default` in the blank shell — nothing on disk to load (Q6).
- Pre-existing bug, untouched: `GetShotForMasterFrame` compares scene time vs shot-local 1001 (`TheatreTimeline.cpp:1067-1068`).
- Object-ID: whole stage = one actor; prim-path Cryptomatte naming needs small fork of MRQ object-ID pass (spike S4).

## Open questions (main agent recommendation)
| # | Question | Rec |
|---|---|---|
| Q1 | Render via `cam_<scope>` | Yes |
| Q2 | Drop TheatreMeshTranslator req | Yes |
| Q3 | Pixel-identical not bit-identical | Yes |
| Q4 | 5 s shot = 120 or 121 frames (**blocks manifest writer**) | 120, half-open |
| Q5 | TheatreRender UncookedOnly | Yes |
| Q6 | Which map does the render load (**blocks phase 0**) | Plugin-shipped render map mirroring preloaded actors |
| Q7 | Depth half vs 32-bit | 32-bit |
| Q8 | Fixed 1920×1080 v1 | Yes unless studio format |
| Q9 | Renders under `publish/` ok? | Lead / studio policy (touches ADR 59) |
| Q10 | Ship v1 without prim-path mattes if S4 fails | Yes |

## Process notes
- Code-reviewer/QA not run (nothing built). `.crew/RUN-STATE.md` not written.
- Pre-existing uncommitted GenAnim changes in the working tree are unrelated to this feature.

## PAUSE POINT 2026-09-30 — RESUME HERE
Paused by lead: "right pause this investigation for now, save this pause point as a checkpoint. we will resume
again tomorrow." **Build/run authorization expired with the 2026-09-30 session. Re-confirm before any build.** No git
has been done on any of this. All code below is uncommitted, in two repos (Theatre plugin, theatre_py).

### Where the render feature is
Still in Phase 0 (the spike) of Phases 0–6. None of the production feature (the TheatreRender module, manifest,
resolver, UI) exists.

- **PROVEN (spike run 4):** the SetTime-only render works through a PIE editor child. The camera and skel
  characters animate, the clip-assembled scene renders, the cut lands on the clip boundary, and output frames are
  integer. Frames are in `render_spike/Saved/MovieRenders/`.
- **Lead rulings 2026-09-30, all folded into docs 56–61 (+58/59/60 annotations):**
  - Q9 renders at `{RootPath}/{proj}/renders/{seq}/{shot}/v###/`, never backed up, no T: guard.
  - Q11 FrameCenter.
  - Warm-up emulation ON.
  - Editor route (no `-game`).
  - Shot-wise only (one clip window per render; one child runs N shots sequentially; per-shot failure isolation).
  - Q8 REVERSED: resolution comes from the filmback via configurable `UTheatreRenderSettings` (FitWidth 1920
    default → sc_01 1920×804); the manifest stores the resolved size.
- **My decisions (not rulings):** snap to round(time) and fail only on a non-integer output frame; a C++ trigger,
  no Python on the render path; a windowed child; the completion marker `render_result.json` is the success signal
  (the exit code is unreliable).
- ADRs 58/59/60 are still PROPOSED and need ratifying before Phase 2.

### Code written, NOT built (verify each compiles when the lead builds)
1. **S1d (render-child side-effect guard)**, Theatre plugin:
   - `Source/Theatre/Public/TheatreRenderChild.h` (new).
   - Guards in `TheatreAgentBridge.cpp`, `TheatreEditor.cpp`, `Theatre.cpp`.
   - The child launch line must also add
     `-ini:Engine:[/Script/PythonScriptPlugin.PythonScriptPluginSettings]:bRunPipInstallOnStartup=False`.
2. **S5 (real render path)**, spike project `C:\projects\cor\render_spike\`:
   - Delegated to an unreal-engineer agent, still RUNNING at pause. Its results land in
     `.crew/RUN-STATE-2026-09-30-shot-render-docs.md` under "S5 implementation (unreal-engineer)".
   - ~~FIRST THING TOMORROW: read that section...~~ **UPDATE at shutdown: the lead stopped the S5 agent** ("i think
     the agent is mostly checking defaults. log its current state and shut down please"). State when stopped: **NO
     CODE WRITTEN.** No spike source file changed after 19:00 except my own `run_spike.py` edit (19:19), and there is
     no ledger section. The agent was still reading MRG source; its last message was "Now sampling, camera and
     warm-up nodes". That research is lost.
   - **S5 restarts from zero tomorrow.** Scope it tighter so it doesn't stall on research:
     (a) First, a short research-only pass (sonnet or Explore) returning just the 5.8 API facts with `file:line`:
         how to build a UMovieGraphConfig in code (node + edge API); node classes for render layer, deferred
         renderer, EXR (multi-layer? bit depth?), output-resolution override, and camera/sampling (temporal 1,
         FrameCenter); how world-normal and depth passes are added. Look at MRG's own tests and examples first.
     (b) Then implementation against those facts, in slices: (1) snap-to-round data source plus the marker file,
         which is small and independent; (2) the code-built graph with FitWidth; (3) the C++ driver replacing
         run_spike.py.
   - The S5 brief text is in this session's transcript only. Re-derive it from the plan 61 S5 row and the decisions
     above.
3. **Chat timeout**, Theatre plugin:
   - `TheatreAgentSettings.h/.cpp`: IdleTimeOut 120 RULED, TotalTimeOut 0, TimeOut deprecated/ignored.
   - `STheatreAgentChat.*` and `STheatreViewportAgentChat.*`: Stop, cancel-on-destroy via the shared
     `ActiveCancelled` flag, heartbeat handling.
   - `mock_agent_server.py`: Long Run mode.
   - Spec `.crew/design/62-spec-agent-chat-heartbeat.md`.
   - LEAD (`theatre_agents`): heartbeat plus cancel-turn-on-disconnect, shipped WITH or BEFORE the panel.
4. **Stage refresh**:
   - Theatre plugin: `Source/Theatre/{Public,Private}/Statics/TheatreStageRefreshLibrary.*` (new), including the
     `Theatre.RefreshStage` command; `TheatreStatics.cpp` RefreshStage rewired (the toolbar button was a no-op).
   - theatre_py: `stagelib/refresh_stage.py` (new, asset layers included), `utils/layer_registry.py`
     (`reload_all_pinned`), `utils/ue_bridge.py`, `tests/test_refresh_stage.py` (10 cases, not run).
   - Needs `gen_theatre_api.generate()`.

### Next session, in order
1. Read the S5 ledger section, and review the S5 code myself (`file:line` claims vs engine source).
2. Give the lead ONE full build + test command block (per the full-command-blocks rule), covering:
   - Theatre plugin build (S1d, chat, refresh);
   - spike build (S5);
   - the S1d test: child with `-TheatreRenderManifest` while the lead's editor runs, `/healthz` OK, no 7878
     bind, `theatre_tools.json` mtime unchanged;
   - the S5 run: sc_01 1920×804, no bands, EXR layers, `render_result.json`;
   - the chat mock-server tests;
   - refresh test Blocks A–C: `.crew/TEST-refresh-stage-manual.md`; chat tests: `.crew/TEST-agent-chat-timeout-manual.md`.
3. Then S4 Cryptomatte, S6 determinism, S7 cost, S3/S3c, S1b, then the lead's GO.

### 2026-10-01 progress
- **S5 restarted, split:**
  - Research pass (sonnet) writing incrementally to `.crew/RESEARCH-S5-mrg-graph-api.md`, covering Q1–Q7: graph
    API, nodes, passes and 32-bit depth, transient config, output-time accessor, stage-loaded signal, PIE on an
    unsaved level.
  - **Slice 1 WRITTEN (mine, not built), in the spike:**
    - The data source snaps every time to round(frame) and logs each snap (`TheatreRenderSpikeDataSource.cpp`
      SetStageTime).
    - `FSpikeRunStats` (Settings.h / Module.cpp).
    - `WriteResultMarker` → `render_result.json` (`status`, `reason`, frames, camera, `filesPerLayer`, `snaps`), written
      on pipeline finish and as a fallback on EndPIE.
    - `"Json"` added to the Build.cs.
    - The hard failure on a non-integer OUTPUT frame waits for research Q5.
  - Slices 2 (code-built graph + FitWidth) and 3 (C++ driver) wait on the research.
- **Research DONE**, Q1–Q7 answered with `file:line`, in `.crew/RESEARCH-S5-mrg-graph-api.md`. Key findings:
  - `NewLevelFromTemplate` ALWAYS saves; use `NewMapFromTemplate(T, false)`.
  - The WarmUp node's `bEmulateMotionBlur` defaults to FALSE and must be set explicitly.
  - Mixed half/float multi-layer EXR is supported.
  - `SetRootLayer` is synchronous.
  - `bDiscardOutput` is reachable.
  - `bIsCameraCut` exists on the time-step data: the engine's own TAA-history clear. Consider it for the shot-wise
    first frame.
- **Slice 1 COMPLETE:** the output-frame hard-fail is added to the data source (`bDiscardOutput` and
  TemporalSampleCount == 1).
- **Slices 2 and 3** went to an unreal-engineer (sonnet), logging to `.crew/RUN-STATE-2026-10-01-s5.md` as it goes.
- **S5 CODE COMPLETE (all 3 slices), NOT BUILT.**
  - **New files:** `TheatreRenderSpikeGraph.{h,cpp}` (code graph, FitWidth, filmback) and `TheatreRenderSpikeDriver.{h,cpp}`
    (the C++ driver, triggered by `-TheatreRenderSpikeStage=`).
  - **Runner refactor:** `Start`, `FailRun`, `OnFinished`.
  - **Build.cs:** added `MovieRenderPipelineRenderPasses`, `CinematicCamera`, `Slate(Core)`. Also, precautionary and to
    drop if unneeded: `ImageWriteQueue`, `ImageWrapper`, `Imath`, `UEOpenExr`, and `bEnableExceptions`.
  - **Correction to the research:** it's `UMovieGraphBlueprintLibrary::NamedResolutionFromSize`, not `UMovieGraphLibrary`.
  - **Implementer choices:**
    - The filmback is read in the EDITOR world before PIE.
    - Exit is via `RequestEngineExit`.
    - Both package pre-save and post-save delegates fail the run.
    - The stage actor is destroyed before the root-layer reload.
    - `bOverwriteExistingOutput` is true.
    - NumWarmUpFrames is 32.
  - The run block is in `render_spike/README-spike.md` under "Unattended run". The output goes to `Saved/SpikeOut`.
  - **Verify on the first run:**
    - OpenEXR include paths.
    - A LoadMap prompt on a dirty world.
    - EXR channel types (half beauty, float depth).
    - Depth/normal blur.
    - `render_result.json` status `complete`, resolution 1920×804, `snaps.count` ≥ 1 (the emulation sample).

### 2026-10-01 first S5 runs: two production-relevant findings
- **`UMovieGraphConfig::AddLabeledEdge`'s return value lies.** The header says it returns false on failure
  (`MovieGraphConfig.h:663`). The implementation returns `bConnectionBrokeOtherEdges` (`.cpp:742`), so a successful
  first connection returns FALSE. All 7 edges were made, and all 7 were reported as failed.
  - Verify with `FromPin->GetAllConnectedPins().Contains(ToPin)`, as MRG's own test does (`MovieGraphTests.cpp:131-133`).
  - Fixed in `TheatreRenderSpikeGraph.cpp`. The production graph builder must do the same.
- **The USD "Save USD Layers" dialog appeared** (lead saw it). The driver destroyed the stage actor while the root layer
  was dirty with our in-memory clips insert.
  - The dialog preselects Save (`USDStageEditorModule.cpp:157`) and persists the choice via `SaveConfig` (`:161-167`).
    One click would have written the clips sublayer into published `sc_01_scene.usda`. Verified afterwards: the scene
    hash and mtime are unchanged, and no `ShowSaveLayersDialog*` setting was persisted.
  - Fix: the driver forces `UUsdProjectSettings::ShowSaveLayersDialogWhenClosing` and `...WhenSaving` to `NeverSave` in
    memory for the whole run (no `SaveConfig`) and restores them in its destructor. This is the same mechanism
    `AUsdStageActor` uses for its isolate swap (`USDStageActor.cpp:1210`).
  - **The production render child MUST do this** (add it to S1d / the TheatreRender startup).
  - **The lead's editor has the same exposure** from any in-memory clips insert that Theatre does.

### S5 RESULT (2026-10-01): PASS (pending the lead's visual QA)
- `render_result.json` reports status `complete`, 1920×804 from a 24.89 × 10.41 mm filmback, and 21 files.
  - Snaps: 1 of 57 time sets, the 350.499 emulation sample. No output-frame failure.
  - The scene file hash is unchanged. No save dialog appeared (the NeverSave guard held).
- **EXR (read with a stdlib header parser, `render_spike/Tools/exr_header.py`):** multipart, ZIP, display = data window =
  1920×804.
  - Part `FinalImage`: RGBA **half**.
  - Part `depth`: RGBA **float32**.
  - Part `normal`: RGBA **float32**.
- **Open for comp conventions (not blockers):**
  - The beauty part is named `FinalImage`, not `beauty`.
  - Depth is stored as 4 float channels instead of one Z channel, about 3× the depth bytes, roughly 24 MB/frame
    total.
  - Decide in P3.3 / ADR 60 naming.
- **The teardown crash repeats:** EXCEPTION_ACCESS_VIOLATION 0x0 after "Object subsystem successfully closed", exit 3.
  It also happened yesterday with the Python harness, so it isn't the driver. The marker was already written.
  Unfixed; the success signal stays the marker.
- **Not yet verified visually:** frame 361 (the cut, TAA history) and the depth/normal content. No EXR viewer on
  this machine, so the lead does visual QA.

### Stray sphere (lead: "what's that frikkin sphere doing in my scene") — FIXED 2026-10-01
- **Cause:** PIE's default `GameModeBase` spawns `ADefaultPawn` at Template_Default's `PlayerStart`. It's a 35 cm
  sphere with `/Engine/EngineMeshes/Sphere` (`DefaultPawn.cpp:36-64`). It isn't in the USD (the assembled stage has
  no sphere prim). It's render-only: the lead's editor never runs PIE.
- **MRQ's own `AMoviePipelineGameMode` only HIDES the pawn** (`SetCinematicMode` in BeginPlay).
- **Fix:** `ATheatreRenderSpikeGameMode` (`DefaultPawnClass` / `SpectatorClass` / `HUDClass` = null), passed as
  `FRequestPlaySessionParams::GameModeOverride`. The log confirms `Game class is 'TheatreRenderSpikeGameMode'`.
  Frame 350 is clean.
- **The production child needs the same no-pawn game mode.**
- **Other Template_Default actors still exist in the child:** `Floor`, `PlayerStart`, and the sky/fog/lighting.
  `Floor` and lighting match the lead's blank-shell default map, so parity holds. Still part of Q6 (which map).
- **Viewing EXRs without a viewer:** `render_spike/Tools/exr_to_png.py` is a stdlib decoder (multipart, ZIP, half/float). Use
  it for agent-side visual checks.
- **Frame 361 is still ghosted:** the spike's range crosses the cut. Shot-wise renders never contain a cut. To
  verify, render one full shot (361–601) and check its first frame. `bIsCameraCut` is available if warm-up isn't
  enough.

### Single-shot render, sh index 1, frames 361–601 (2026-10-01): PASS
- `render_result.json` reports `complete`, 1920×804, 241 files (n+1 = the clip window 361..601).
  - 1 snap, at 361.499: the emulation sample of THIS shot's first frame.
  - The scene hash is unchanged.
  - Output is in `render_spike/Saved/SpikeOut_sh002/`.
- **Frame 361 is CLEAN** (decoded to PNG). Warm-up held at the shot's own first frame removes the cross-cut ghosting
  seen when a range spans the cut. **`bIsCameraCut` is NOT needed.** This confirms the warm-up ruling plus shot-wise.
- **Early S7 cost number:** 241 frames in 11.43 s of MRG render time, about 47 ms/frame at 1920×804 (beauty, depth,
  normal; this blockout scene). The editor boot is about 1–1.5 min on top. The full S7 measurement is still on the
  heaviest shot.

### 2026-10-01: S4 deferred; S6 and S1b results
- **S4 DEFERRED** (lead: "S4: we'll do it later; record it as a separate document, given its complications.").
  Everything is in `.crew/design/63-deferred-S4-cryptomatte.md`. Plan 61's S4 row points there, and S4 doesn't gate GO.
- **S6 (determinism):** shot 361–601 rendered twice (`SpikeOut_sh002` vs `SpikeOut_sh002_b`), compared with
  `render_spike/Tools/exr_diff.py` and `exr_diff_stats.py`.
  - **Depth and normal are BIT-IDENTICAL** from frame 363 on. Frames 361/362 differ: the warm-up/first frames.
  - **Snaps are identical:** 1, at 361.499.
  - **Beauty is NOT bit-identical.** Frame 450: about 12% of pixels differ, mean |d| ≈ 0.001–0.003 linear (~0.3% of
    value), p99 < 0.01, max 0.07. The heat map (`render_spike/Tools/s6_heat_0450.png`) shows fine per-pixel noise across
    lit surfaces plus one sky blob, probably Template_Default's VolumetricCloud. That's stochastic temporal lighting
    (Lumen/VSM/TSR), not exposure.
  - ⇒ Timing, animation and geometry are deterministic. Shading isn't, without changing the look.
  - **Q3 tolerance fallback is NEEDED: a lead decision.** My rec: AC3'' = depth/normal (and every non-lighting AOV)
    bit-identical, plus beauty within a tolerance (e.g. per-pixel |d| ≤ 0.1 and mean ≤ 0.005 linear). The
    alternative, forcing determinism (Lumen off, fixed exposure, fixed cloud seed), breaks parity with the lead's
    editor look.
  - Also open: first-frame depth/normal differences at 361/362. Check the magnitude.
- **S1b (claim race) PASS** on `C:\projects\cor\renders`.
  - A rename onto an existing `v001` is refused (WinError 183).
  - 8 racing claimers got distinct v002–v009, retries 0..7, no leftovers, no merged contents.
  - Script: `render_spike/Tools/s1b_claim_race.py`. The renders root `C:\projects\cor\renders\` now exists (empty).
- **S3c hardened (code, rebuilding):** `CheckNoSequenceEvaluation` scans every `UMovieSceneSequencePlayer` object and
  FAILS the job if any is playing or bound to the stage helper. It used to only warn, and only for actors.

### S1d PASS + Theatre-on/off parity (2026-10-01)
- `RenderSpike.uproject` now has **Theatre ENABLED**, the production child config. The build compiled nothing,
  because the lead's morning build already covered it.
- **S1d** (`render_spike/Tools/s1d_test.ps1`), Theatre-enabled child with `-TheatreRenderManifest=`:
  - 0 listener hits on 7878/8080/8090 by the child, sampled every ~2 s across the run.
  - `theatre_tools.json` and `theatre_api.pyi` unchanged.
  - All three guard lines logged: Python NOT imported; TheatreEditor UI/auto-open/autosave NOT started; bridge NOT
    started.
  - The render completed: 241 frames, 1 snap. **PASS.**
  - Not covered: the lead's editor was NOT running, so "lead's `/healthz` stays OK while a child runs" is unproven.
    The child never listening implies it.
- **Theatre-on vs Theatre-off** (`SpikeOut_s1d` vs `SpikeOut_sh002`, frame 450):
  - Depth/normal are BIT-IDENTICAL.
  - Beauty is within the S6 noise envelope (max 0.02).
  - ⇒ Theatre's modules (`TheatreMeshTranslator`, CVars) don't change the translation of sc_01.
- **S3 proper** (child vs the lead's LIVE editor on the same saved state) still needs the lead's editor.

### S7 (cost) — all 5 sc_01 shots rendered shot-wise, Theatre-enabled child (2026-10-01)
| Shot | Frames | MRG render | ms/frame | Process overhead (boot + stage load + teardown) |
|---|---|---|---|---|
| sh001 0–360 | 361 | 25.2 s | 69.8 | 46 s |
| sh002 361–601 | 241 | 11.4 s | 47.4 | ~42 s |
| sh003 602–842 | 241 | 11.3 s | 47.1 | 42 s |
| sh004 843–963 | 121 | 6.1 s | 50.8 | 40 s |
| sh005 964–1084 | 121 | 6.0 s | 49.7 | 42 s |

- All are `complete`, 1920×804, with exactly 1 snap each (the shot's own warm-up emulation sample).
- First frames 602 and 843 are decoded and CLEAN. The scene hash is unchanged after 6 renders.
- Script: `render_spike/Tools/s7_all_shots.ps1`. Outputs: `Saved/SpikeOut_sh00{1..5}` (sh002 = `SpikeOut_s1d` or `_sh002`).
- **Cost model:**
  - About 47–70 ms/frame at 1920×804 with beauty, depth and normal on this blockout. sh001 is the heaviest, or
    pays first-shot warm-up; not separated.
  - About **42 s fixed overhead per child process** (less than the earlier 1.5 min estimate; the DDC is warm now).
  - The whole sequence (1085 frames) as 5 processes ≈ 4.5 min, versus one child running all shots ≈ 1.7 min.
  - ⇒ This **confirms the ruled "one child runs N shots sequentially"**. The spike driver does one range per
    process; production must loop shots inside one child.
- Not measured: heavier production assets, Lumen quality settings, a cold DDC/shader cache (the first run on a new
  machine will be much slower).

### 2026-10-01: S3 (camera) and S1d coexistence, against the lead's LIVE Theatre
- The lead had Theatre.exe open on sc_01 (lead: "in shot design mode with the scene clips applied").
  `get_current_usd_stage` via the bridge returned `C:/projects/cor/publish/sequences/sc_01/sc_01_scene.usda`.
- **Multi-part EXR kept** (lead: "you didn't have to do that, leave the setting at what it was previously please").
  I had switched the code graph to single-part for DJV 2.0.8, which only shows part 0. That's REVERTED and rebuilt.
  The single-part test output `Saved/SpikeOut_sh002_singlepart` was partly deleted; some files are locked by the
  lead's DJV, so finish deleting them later.
- **S3 camera parity PASS** (`render_spike/Tools/s3_camera_parity.py`). `cam_sc_01` world position from the lead's
  live session (read-only `get_prim_world_transform`, UE cm) matches the render child's logged camera component
  location within **0.0005 cm** at frames 361/400/450/500/550/601 (the child log's 3-decimal precision).
  - That covers USD→UE camera translation.
  - **Not covered:** skel bone transforms, the component inventory, the visual A/B and viewport-helper absence (AC6).
    The lead must screenshot their viewport through `cam_sc_01` at a frame for comparison with the child's PNG.
- **S1d coexistence PASS** (`render_spike/Tools/s1d_coexist.ps1`). During a Theatre-enabled child render (843–963,
  complete):
  - the lead's `/healthz` was ok 8/8;
  - 7878 stayed owned by the lead's Theatre.exe (pid 52692);
  - the child listened on no agent port.
  - **S1d is fully closed.**

### 2026-10-01 late: visual A/B, first-frame PPM bug, headless
- **Visual A/B** (lead's viewport screenshot at 00:00:18:18 = frame 450 vs the child's frame 450):
  - Framing, poses and timing MATCH. My first "15–20% larger" read was wrong: I compared a 2000 px screenshot with
    a 1920 px render without scaling. Corrected.
  - No Theatre viewport helpers appear in the render (AC6, this frame).
  - **Shading differs:** hands and forearms are much darker in the render.
    - Suspected cause: the child runs `RenderSpike.uproject`, an essentially empty config, while the lead runs
      Theatre's project renderer/scalability settings.
    - UNVERIFIED. Next: diff the renderer settings of the two projects, or render with Theatre's project.
- **First-frame depth/normal bug** (lead: "the first frame feels like its still calculating the post process and then
  correct version renders in the next frame"). CONFIRMED and bounded:
  - In every shot, output frames 1 and 2 carry, in the `depth`/`normal` parts, the beauty plus a vignette (a
    post-process passthrough fallback). Frame 3 onward is correct. That also explains S6's 361/362 depth/normal diff.
  - NOT shader compilation: pre-compiling via `FinishCompilation` reports `compiled=yes in 0.00s`, and the bug
    persists. That pre-compile code is in the graph builder and harmless.
  - **Mechanism found:** MRQ renders PPM passes through UE buffer-visualization dump
    (`MovieGraphDeferredPass.cpp:670-713`). It skips setting them up on non-output (warm-up) frames (`:663`), so the
    first output frame is the first frame buffer visualization is on. The exact engine-side 2-frame latency is not
    traced.
  - **Proposed fix (awaiting lead):** 2 "priming" frames per shot. Request `[first-2, last]`, clamp stage time to
    `first` for the priming frames (no previous-shot content, warm-up still holds at first), and delete their files.
    Cost: 2 frames per shot.
- **Headless** (lead asked):
  - `-RenderOffscreen` does nothing for the editor route; the main window was visible all run.
  - The new opt-in `-TheatreRenderSpikeHidden` hides every Slate window recursively each tick, turns notifications
    off, and turns the CPU throttle off (in memory).
  - Drop `-log`: it opens a console window, and the log file is written anyway.
  - Probe result (`render_spike/Tools/visible_windows_probe.ps1`): nothing visible except
    (a) a ≤1 s flash of the main window + USD Stage Editor at editor start, and (b) a 654×141 slow-task progress
    dialog for about 5 s when the render starts.
  - The render completed (121 frames).
  - **Production risk found:** the child restores the project's saved editor LAYOUT (the USD Stage Editor tab was
    restored from the spike's own layout). On the lead's project it would open the lead's tabs AND write
    `EditorLayout.ini` back on exit, a write to a lead-owned file. The S1d guard must cover it (e.g. `-NoLoadLayout`,
    if it exists, or a layout override).

### 2026-10-01 late: project settings + priming frames
- **Project settings source** (lead: "C:\deployments\packages\TheatreProjects\cor <- check project settings here;
  these will be the same across everything").
  - The spike's own config was essentially empty: engine defaults, ray tracing OFF.
  - Copied verbatim into `render_spike/Config`: `DefaultEngine.ini` `[/Script/Engine.RendererSettings]` (Substrate=True,
    RayTracing=True, SkinCache, Lumen GI+reflections, VSM, MeshDF with Lumen.TraceMeshSDFs=0, LocalExposure
    contrasts, VT), the DX12/SM6 target, Desktop/Maximum hardware class, `DefaultUSDImporter.ini`
    (`NaniteTriangleThreshold=0`), and `DefaultTheatre.ini`.
  - Backup: `Config/DefaultEngine.ini.pre-cor-settings.bak`. Maps, game modes and redirects were NOT copied.
  - Likely cause of the darker hands in the A/B. Re-check after the next render.
- **PRODUCTION RULE (new evidence):** cor's `GlobalDefaultGameMode = BP_ThirdPersonGameMode`. Without the render
  child's no-pawn GameModeOverride, PIE on the real project would spawn a third-person CHARACTER at PlayerStart.
  The no-pawn override is mandatory.
- **Priming frames IMPLEMENTED** (lead: "go ahead and prime the frames").
  - `FSpikeSettings::PrimingFrames = 2`. The data source registers the MRQ range `[First-2, Last]` and clamps every
    stage time to ≥ First (`PrimingClamps` counter).
  - The runner deletes output files numbered < First (`PrimingFilesDeleted`) and counts only real frames.
  - The marker gained `primingFrames`, `primingClamps` and `primingFilesDeleted`.
  - Testing on shot 0 (0–360, a negative priming start) with cor settings and the hidden flag.
- **RESULT: priming alone did NOT fix it.**
  - With cor settings, frames 0 and 1 were still the fallback after 2 priming frames (≥ 4 bad output frames,
    against 2 on engine defaults). ⇒ It's TIME-based async shader compilation, not a frame count.
  - The fallback is the default post-process material: a beauty passthrough. The log had `Missing cached shadermap
    for DefaultPostProcessMaterial … compiling`.
  - **FIX (works):** on each priming OUTPUT frame, the data source calls `FlushRenderingCommands()` then
    `GShaderCompilingManager->FinishAllCompilation()`. The log showed 4 jobs outstanding at priming frame −1, all
    finished in 0.03 s.
  - Frames 0/1 (shot 0) and 361 (shot 2) now have correct normals.
  - Build.cs gained `RHI` and `RenderCore`. The earlier `FinishCompilation` pre-compile in the graph builder is
    harmless and now redundant.
- **Hands parity FIXED by the cor settings:** frame 450 hands/forearms are lit like the lead's viewport.
- **NEW, UNVERIFIED:** characters look softer in the cor-settings render than in the viewport and the earlier render.
  Background buildings stay sharp. Suspects: DOF (focusDistance 4.887 m, f/2.8, 50 mm) or engine velocity motion
  blur (the render moves; the lead's viewport screenshot was paused). The lead should eyeball
  `Saved/SpikeOut_sh002_cor`.

### 2026-10-01 late: motion blur + viewing colour
- **Softness = engine velocity motion blur** (lead: "imo that's the motion blur"). Confirmed: `r.MotionBlurQuality=0` →
  frame 450 sharp.
- **RULED (lead): "configurable please".**
  - Spike: `-TheatreRenderSpikeMotionBlur=on|off`, **default OFF** (my default).
  - Off sets `r.MotionBlurQuality 0` at SetByCode priority (beats the scalability value 4) and restores it after the
    run.
  - The marker records `motionBlur`.
  - Verified: the log shows `Motion blur: OFF (r.MotionBlurQuality 4 -> 0)`; the run completed.
  - **Production:** a `UTheatreRenderSettings` bool (default off), with the resolved value in the manifest (ADR 58
    field to add).
- **Viewing the EXR beauty** (lead tested in DJV 2.0.8, built-in cg-config-v4.0.0_aces-v2.0_ocio-v2.5): OCIO on, input
  Linear Rec.709 (sRGB), display sRGB, **view "Video (colorimetric)"**. The ACES 2.0 SDR view was "a little darker".
  - Consistent with the data: beauty values max 0.77, none > 1.0. UE's tone curve is baked in, stored linear, so
    only the display encoding is needed.
  - Depth/normal: Raw.
  - I wrongly retracted this once mid-thread; the measurement settled it.
  - To scene-linear beauty for comp, set `bDisableToneCurve` on the deferred node. That's a pipeline decision for the
    lead, not taken.

### 2026-10-01 end: lead rulings + GO
- Rulings, verbatim: "1. agree" (Q3 tolerance); "3. make that configurable in the DefaultTheatre.ini, with the default
  being set to the Template_Default map"; "4. make it scene linear"; "5. yes and yes" (beauty part name, depth single
  channel); "6. yes" (headless flashes OK); "the rest of them, i'll live with the issues for now"; "except the docs,
  update them"; "adrs stand ratified" (58/59/60 RATIFIED, ADR 60's mechanism deferred with S4); **"GO"**.
- **Implemented in the spike and verified on shot 843–963:**
  - **RenderLevel:** read from `DefaultTheatre.ini` `[/Script/TheatreRender.TheatreRenderSettings]`, default
    Template_Default. Logged "from DefaultTheatre.ini".
  - **Scene-linear beauty:** `bDisableToneCurve` set. Beauty max 2.6, up to 31% of pixels > 1.0.
  - **Viewing:** DJV now needs a tone-mapping view (ACES 2.0 SDR), not "Video (colorimetric)".
  - **EXR conventions:** a post-render rewrite (`TheatreRenderSpikeExrConvention.*`, bundled OpenEXR, `ParallelFor`).
    Parts are `beauty` (beauty.RGBA half), `depth` (`depth.Z` float32) and `normal` (unchanged).
  - **Rewrite cost:** 37 ms/frame parallel, against 540 ms single-threaded. Any failure fails the run.
- The docs fold-in (56–61 + ADRs, ratification, GO) was delegated to a docs-writer agent; ledger
  `.crew/RUN-STATE-2026-10-01-docs.md`.
- **Docs fold-in DONE** (ledger `.crew/RUN-STATE-2026-10-01-docs.md`). The agent flagged 8 contradictions; triage:
  - **S3c PASS confirmed** from the last render log (job start + shot init: 0 sequence players, none bound to the
    helper).
  - **GO versus unmet gate criteria 1/2** (inventory diff, bones): the lead had already accepted "S3 bone-level
    parity not done" as a known issue ("the rest of them, i'll live with the issues for now"). Recorded as GO with
    OWED verification, not a waiver claim.
  - **Exit code 3 collision** (UE's teardown-crash exit 3 versus the contract's "3 = validation mismatch"): MY
    DECISION. `render_result.json` is authoritative and the parent reads it FIRST; the contract's own codes move to
    ≥ 10 (P4.5) so no engine crash code collides.
  - **Marker location:** MY DECISION. `render_result.json` is the final per-run result, `render_status.json` is
    progress only, and its final state must agree with the marker. The manifest stays immutable.
  - **AC3'' tolerance was measured on display-referred beauty:** OWED. Re-run S6 on scene-linear output and
    re-derive the thresholds before they go into a test.
  - **ADR 59 "child never deletes / MRQ never overwrites"** versus priming-file deletion and the in-place EXR
    rewrite: NEEDS LEAD (it's a ratified ADR). Proposed carve-out: the child may delete or replace only files it
    created in its own claimed `v###` during the current run, before writing the marker; never other versions.
    `bOverwriteExistingOutput = true` is spike-only (a fresh `v###` makes it moot).
- **NEXT: Phase 1** (plan 61). The `TheatreRender` module + `UTheatreRenderSettings` (Config=Theatre), the plugin
  enables, and porting the spike's proven pieces.
- **Lead's ADR 59 carve-out ruling:** "yes". Written into ADR 59.

### 2026-10-01 — Phase 1 slice 1 DONE + Render button wired
- **P1.1 / P1.2 slice 1:**
  - The build succeeded on the spike target.
  - A child run (843-846) logs `TheatreRender loaded as RENDER CHILD`, and both MRQ plugins mounted. The marker
    reads `complete`, with 4 frames, and the root layer reloaded clean.
  - **OWED (lead):** a Theatre.exe target build plus the `TheatreRender loaded (editor host)` log line.
- **Timeline Save → Render.** Lead, 2026-10-01: "there is a save button on the timelines, on the right hand side.
  repurpose that to render, save has little utility right now".
  - The new interface `ITheatreRenderLauncher` is a modular feature in `Theatre/Public` (P1.3's interface; nothing
    registers it yet).
  - In `STheatreTimeline`, both header layouts now show a Filmstrip Render button. It renders ALL scene shots, one
    clip window each. The shot-pick popup is still P5.1.
  - The button is disabled, with the reason in its tooltip, when there is no launcher, no scene, or the timeline is
    in shot view.
  - `SaveScene` and the legacy collapsed Save button are untouched. Save still lives on the viewport toolbar and
    in autosave.
  - **MY DECISION: disabled in shot view, against the literal ask.** Shot edits reach the render only through
    `exit_shot`'s clip re-flatten (`theatre_py stagelib/exit_shot.py:75-78`). The child reads clips only, so a
    shot-view render would silently render the shot's previous flatten.
  - The alternative of auto-running exit_shot before the render is a mutating, slow side effect, and needs a lead
    ruling.
  - **RULED (lead, 2026-10-01): "render disabled in shot view is fine for now."** Auto-exit-before-render is not
    built.
- **P1.6 `UTheatreRenderSettings` BUILT:**
  - Files: `TheatreRender/Public/TheatreRenderSettings.h`, `Private/TheatreRenderSettings.cpp`.
  - `Config=Theatre`, category Plugins, "Theatre Render".
  - Fields: RenderLevel (`FSoftObjectPath`, default Template_Default), ResolutionMode / ResolutionAnchor /
    ExplicitResolution / bRoundToEven, and bMotionBlur.
  - Pure `TheatreRender::ResolveOutputResolution`. It refuses and never substitutes a size, and an Explicit odd
    size with RoundToEven on is REFUSED (MY DECISION, not silently rounded).
  - The 16:9 fallback for an unauthored filmback stays in preflight V14(v).
  - Automation test `Theatre.Render.ResolveOutputResolution` (V14 i/ii/vi plus refusals) PASSES:
    `UnrealEditor-Cmd ... -TheatreRenderManifest=<dummy> -ExecCmds="Automation RunTests Theatre.Render;Quit" -nullrhi`.
    The dummy manifest flag keeps the S1d guards on.
  - **OWED (lead):** visual check of the settings page in Theatre.exe.

### 2026-10-01 — Phase 2 (P2.1–P2.4) BUILT, 8/8 automation tests PASS
- **Module change:**
  - `TheatreRender` no longer depends on `Theatre`. Doc 57 §2 lists Theatre as must-NOT-depend; slice 1 had added
    it for `TheatreRenderChild.h`. The flag is now parsed locally.
  - Added `bUseRTTI`, `Json`, `UnrealUSDWrapper` and `CheckAndSetupUsdSdk`. pxr stays confined to Private/.
- **P2.1:** `Public/TheatreRenderManifest.h` + `Private/TheatreRenderManifest.cpp`.
  - The ADR 58 v1 USTRUCTs, with enum-like fields carried as the ADR's USD tokens.
  - A strict reader that reports every unknown key, missing field and wrong type with its JSON path, and collects
    all errors.
  - A version check before anything else is read.
  - Semantic rules:
    - fixed preset values;
    - the token sets;
    - path shapes, including the ADR 59 `{proj}/renders/{seq}/{shot}/v\d{3,}`, `..` escape and absolute/backslash
      refusals;
    - the range offset invariant;
    - resolution positive/even;
    - unique shots and clips.
  - A deterministic pretty writer.
  - **MY DECISIONS** (contract-tightening, inside ADR 58's text):
    - `{seq}` is derived from `stage.rootLayer` (`{proj}/publish/sequences/{seq}/{seq}_scene.usda`). The ADR has no
      `seq` field, and the outputDir rule needs one.
    - `shotDir` must equal `{proj}/publish/sequences/{seq}/{name}`.
    - `clipsLayer` must sit beside `rootLayer`.
    - `sourceActiveCamera` must be an absolute prim path, because V6 refuses an empty one.
  - Duplicate JSON keys are NOT detected: FJsonObject keeps the last one. This is a known limitation.
- **P2.2–P2.4:** `Public/TheatreClipWindows.h` + `Private/TheatreClipWindows.cpp`. The pxr Sdf-only resolver:
  - reads the SAVED file (`OpenAsAnonymous`) and refuses if this process holds the layer dirty;
  - indexes by path;
  - checks integrality, strictly increasing active/times, slope 1, exactly 2 times pairs per window, contiguity
    (next = end + 1), and assetPaths never active;
  - finds a window by resolved path;
  - `ValidateShotWindowRange` (V13);
  - `CheckShotAgainstWindows` (the child's re-derivation);
  - `ReadLayerTimeRates` (V8).
- **Tests:**
  - `Theatre.Render.{ResolveOutputResolution, Manifest.RoundTrip, Manifest.StrictReader, Manifest.Semantics,
    ClipWindows.CorShape, ClipWindows.ReorderedAssetPaths, ClipWindows.Refusals, ClipWindows.LiveCorProject}`, all
    PASS.
  - LiveCorProject reads the real `C:/projects/cor/.../sc_01_scene_clips.usda` read-only and gets sh001 [0,360],
    sh002 [361,601], sh003 [602,842], sh004 [843,963] and sh005 [964,1084]. Every clip file exists, the root reads
    24/24, and the clips hash is unchanged.
### 2026-10-01 — Phase 3 (P3.1–P3.6) BUILT — "go for phase 3"
- **Files:** `TheatreRender/Private/Child/`:
  - `TheatreRenderShotContext` (active shot + stats; replaces the spike statics);
  - `TheatreRenderGameMode` (`/Script/TheatreRender.TheatreRenderGameMode`, no pawn);
  - `TheatreRenderDataSource` (P3.1);
  - `TheatreRenderGraph` (P3.3);
  - `TheatreRenderExrConvention` (P3.5, verbatim port);
  - `TheatreRenderChildFiles` (atomic JSON writes, OpenSSL EVP SHA-256, provenance);
  - `TheatreRenderShotRunner` (one PIE + pipeline per shot);
  - `TheatreRenderChildDriver` (P3.2/P3.4/P3.6 state machine).
  - The module creates the driver when `-TheatreRenderManifest=` is present.
- **MY DECISIONS (two-way doors, recorded):**
  - **TheatreRender now depends on UnrealEd.** Doc 57 §2 forbade it for the `-game` child; the editor route needs PIE.
    It still does NOT depend on Theatre, the rule that keeps the manifest the sole input. TheatreRender = everything the
    child runs; TheatreRenderEditor (P4) = the lead-side host.
  - **MRQ root time = shot-LOCAL frames** (doc 57 §5 / S-G), so `{frame_number}` is the ADR 59 1001-based file number.
    The data source maps local → stage (`stageFirst + local - localFirst`) and clamps to `[stageFirst, stageLast]`.
    The spike used stage = root.
  - **One PIE session per shot**, as the stock PIE executor runs one per job. Shots run sequentially in one child.
  - **Per-shot `render_result.json` + `render_status.json`** in each `v###`. With no usable manifest, one failed
    marker goes next to the manifest. Status is written at most 4 Hz, with states queued / rendering / complete / failed /
    cancelled.
  - `cancel.request` is polled in the manifest's dir and the current shot's dir.
  - `render_provenance.json` is written per shot: every used layer's on-disk SHA-256, the in-memory clips insert
    listed, engine, plugin, GPU and driver.
  - **Exit codes ≥ 10:** 10 manifest invalid, 11 validation mismatch, 12 cancelled, 13 shot failed, 14 setup /
    never-save / timeout.
  - **The exit is FORCED** (`RequestExitWithStatus(true, code)` after the DDC is quiescent and the log is flushed). A
    clean editor exit returns the init error level, 0 (`Launch.cpp:204`), so PostQuitMessage's code never reaches
    the parent; this is why S1c "non-zero codes unproven" stayed open. The forced exit also skips the accepted teardown
    crash and the `EditorLayout.ini` write-back.
  - **Production differences from the spike:**
    - `bOverwriteExistingOutput = false`;
    - an explicit `ZeroPadFrameNumbers = 4`;
    - file stem `{seq}_{shot}_v###`;
    - the kept frame count must equal `localRange.Num()`;
    - an unknown-snap without time-step data fails, where the spike only warned;
    - the stage actor's GetTime is asserted after every SetTime;
    - the child refuses a pre-populated `v###` (`render_result.json` present, or files in `exr/`) and an unclaimed
      `outputDir`;
    - the game mode's CDO must have no DefaultPawnClass;
    - `world.map` must exist;
    - every `camera.renderPrimPath` must be a UsdGeomCamera on the composed stage;
    - `stageActor` fields are applied BEFORE SetRootLayer.
  - `-TheatreRenderNoChild` (and the spike's `-TheatreRenderSpikeStage=`) keep the child off. These are test/spike
    hooks, because the dummy manifest only exists to trigger the S1d guards.
  - Windows are hidden by default; `-TheatreRenderShowWindows` shows them.
- **FINDING for P4.4 (ADR 59 claim protocol, ordering):**
  - Step 2 writes `render_manifest.json` into `.claim-{id}` BEFORE the rename. The manifest names each shot's `v{N}`
    in `outputDir`, so a rename retry (N+1) leaves a stale manifest.
  - The manifest must also be byte-identical across shots, so all shots must be claimed first.
  - Implement as: claim every shot's `v###` (empty claim dirs renamed), then write the one manifest into each.
  - The order of operations changes, not the layout. The test harness `render_spike/Tools/p3_make_manifest.ps1`
    does exactly this.
- **Lead's live-editor stage actor values** (used by the test manifest; P4.3 must copy them from the live actor):
  - purposes `[default, proxy]` (`TheatreOpenUsdStage.cpp:52`);
  - materialPurpose `full` (`:51`);
  - renderContext `unreal` (ctor);
  - kinds `[component, subcomponent]` (ctor);
  - naniteTriangleThreshold `0` (cor `DefaultUSDImporter.ini`);
  - the rest are ctor defaults.
  - The spike rendered with materialPurpose `preview` (the ctor default), so the product child is CLOSER to the lead's
    editor than the spike was.
- **VERIFIED 2026-10-01** (RenderSpike.uproject, cor settings, stock UnrealEditor.exe, ONLY `-TheatreRenderManifest`, no spike flags):
  - **Two-shot run (sh004 + sh005, one child, sequential): EXIT 0 in 71 s total, NO teardown crash.**
    - Both shots `complete`: 121 frames each, `sc_01_sh00X_v001.1001..1121.exr`.
    - Per shot: 2 priming files deleted, 121 convention rewrites, 1 snap (the emulation sample), about 8 s render.
    - Every `v###` holds manifest / provenance / result / status.
    - `sc_01_scene.usda` hash unchanged.
  - EXR header (frame 1001), the ratified layout exactly: part `beauty` (half RGBA), `depth` (float32 `depth.Z` only),
    `normal` (float32 RGBA), ZIP, multi-part, 1920x804.
    - Frame 1001 depth holds real depth (values to about 1e13 = sky), not the beauty-range fallback.
  - Provenance: GPU RTX 4090 Laptop, driver 610.74, engine 5.8.2, the in-memory clips insert listed, per-layer SHA-256.
  - **Tampered manifest (sh004 last 963→962): EXIT 11 in 34 s, 0 frames rendered.** The failed marker reads
    "manifest says index 3 stage [843, 962] local [1001, 1120], the clips layer says index 3 stage [843, 963] local
    [1001, 1121]". **S1c CLOSED: non-zero codes reach the parent** (via the forced exit).
  - Automation tests: 8/8 PASS with `-TheatreRenderNoChild`; the child logs that it stood down.
  - Test outputs left on disk:
    - `C:\projects\cor\renders\sc_01\sh004\v001` (complete), `v002` (refused, tamper test);
    - `C:\projects\cor\renders\sc_01\sh005\v001` (complete).
    - Never delete a version (ADR 59); clearing them is the lead's call.
  - Harness bug fixed in `p3_make_manifest.ps1`: an integer cast on the version number. Its first failed attempt left
    an EMPTY `.claim-*` dir that I created; I removed it.
- **Cancel VERIFIED:** `cancel.request` written at frame 12 of sh005 gave **EXIT 12 in 48 s**. The marker reads
  `cancelled` / "cancelled (cancel.request)", and the 15 frames already in flight were kept (`render_spike/Tools/p3_cancel_test.ps1`,
  output in `sh005/v002`).
  - Fixed after the run (built, not re-run): the final `render_status.json` `frame` showed 0 and now reports the
    frames on disk.
- **On the REAL project:** lead, 2026-10-01: "please use the proper cor.uproject to render this. i have deleted the
  previous renders".
  - Child = stock UnrealEditor.exe on `C:\deployments\packages\TheatreProjects\cor\cor.uproject`.
  - cor is content-only with Theatre enabled, so MRQ comes in via `Theatre.uplugin`.
  - `Build.bat UnrealEditor ... -Project=cor.uproject` was up to date: every plugin cor enables already had binaries.
  - **All 5 shots, one child: EXIT 0 in 133 s.**
    - sh001 361/361 (19.1 s render), sh002 241/241 (13.1 s), sh003 241/241, sh004 121/121, sh005 121/121.
    - 1 snap and 2 priming files deleted per shot; scene hash unchanged.
    - Output: `renders/sc_01/sh00X/v001`.
  - The test harness is now `render_spike/Tools/p3_render.ps1` (`-Project`, `-Shots`, `-MotionBlur`); cor.uproject is the
    default.
- **Project path for P4.5.** Lead: "you can access the path to the actual project; it is always passed in using a cli
  variable".
  - The variable is `-showprojectpath=<.uproject or project dir>` (`TheatreEditorRun.cpp:156-177`, B1).
  - Fallback when it is absent: `MVL_PROJECT` env + `UTheatreStageSettings::PackagesRoot`, i.e.
    `<PackagesRoot>/<MVL_PROJECT>`.
  - P4.5 launches the child on that `.uproject` (a directory argument means `<dir>/<name>.uproject`) and logs it, never
    the spike project.
  - **Residual parity question, open:** the stock editor on cor.uproject mounts cor's plugin list plus EnabledByDefault
    engine plugins. Theatre.exe mounts its Target.cs `EnablePlugins`. Diff the two mounted-plugin lists once in P4.5.
- **Preview window.** Lead, 2026-10-01: "like the MRQ shows the render window, can you show just that one window?"
  - BUILT and VERIFIED. Per shot, the runner creates one `SWindow`, 1280 wide at the output aspect: no focus on show,
    activation Never, no close button, no input.
  - It is passed as `FRequestPlaySessionParams::CustomPIEWindow`, as the stock PIE executor does
    (`MoviePipelinePIEExecutor.cpp:178-205`), so MRQ's own preview widget (`MovieGraphPipeline.cpp:338-352`) draws in it.
  - The title updates with `shot i/N - frame f/F` at the status rate.
  - The hide loop skips that one window. `-TheatreRenderNoPreview` gives a fully headless run.
  - **Probe** (`render_spike/Tools/attach_windows_probe.ps1`, sh004 + sh005 on cor.uproject, EXIT 0 in 63 s): during
    both shots the ONLY sized visible window was "Theatre Render - sc_01_sh00X_v002 - shot i/2 - frame f/121" at
    1296x575.
    - Otherwise only 0x0 transients appeared, plus the accepted ~5 s 654x141 slow-task dialog at startup.
- **Preview window fix.** Lead: "i couldn't see a render window".
  - Cause: never-focus plus activation Never left it BEHIND the lead's foreground apps.
  - Fix: `IsTopmostWindow(true)`. Still no focus, still minimizable.
  - Re-run of all 5 shots on cor.uproject: EXIT 0 in 134 s, all complete (sh001-003 v002, sh004-005 v003).
  - The probe shows the "Theatre Render - ... - shot i/5 - frame f/F" window, topmost, from about 36 s.
  - Startup flash on cor.uproject: the main editor and USD Stage Editor windows were visible about 2 s (20-21 s),
    a little longer than the spike's ≤ 1 s. It falls under the accepted flash ruling ("6. yes"). Recorded, not chased.
- **Lead rulings, 2026-10-01 ("agree with both your decisions"):**
  - The Render click renders ALL shots for now; the shot-pick popup comes in P5.1.
  - On finish, show a notification with a link and do NOT auto-open the folder (this changes P4.5's "open folder on
    exit 0").
- **Lead, 2026-10-01:** "render button was greyed out" (P1.3 visual: PASS). "i can't check the settings page from
  theatre as we have turned off access to it. we'll need to come up with our own version of the settings page, but
  that's a call for later, not now."
  - A Theatre-native settings page for `UTheatreRenderSettings` is DEFERRED. Until then the values are edited in
    `DefaultTheatre.ini`.
- **Plugin parity (Theatre.exe vs child on cor.uproject):**
  - Diffed the `LogPluginManager: Mounting` lists. Sources: Theatre.exe `Engine/Source/Programs/TheatreEditor/Saved/Logs/TheatreEditor.log`
    (`-showprojectpath=...cor.uproject`), and the child's `renders/sc_01/sh001/v002/render.log`. Theatre.exe mounts 192,
    the child 324.
  - **11 only in Theatre.exe:** ContextualAnimation, DataRegistry, GameplayAbilities, GameplayInteractions,
    LiveLinkControlRig, MovieSceneAnimMixer, NavCorridor, SmartObjects, TargetingSystem, UAFMirroring, WorldConditions
    (the Target.cs locomotion/content set).
    - The only visible effect in the child: one TheatreLocomotion SmartObjects asset that the asset registry could not
      read. None of them is on the USD translation or MRQ path.
  - **143 only in the child:** EnabledByDefault engine plugins (cor.uproject does not set DisableEnginePluginsByDefault).
    They are editor tooling, source control, telemetry, online and media, with no render effect found.
    - DECISION: leave them. Disabling EnabledByDefault plugins under content risks breaking references, for no
      rendering gain.
  - **FIX PROVEN:** a sh004 render on cor.uproject with `-EnablePlugins=<the 11>` (`render_spike/Tools/p3_plugin_parity_test.ps1`):
    - all 11 mount (335 total), EXIT 0 in 64 s, 121/121 complete;
    - unknown-custom-version assets: 0.
    - **P4.5 obligation:** the launcher passes `-EnablePlugins=` built from the lead editor's own enabled plugins
      (`IPluginManager::GetEnabledPlugins()`), so the child is always a superset of the lead's editor. It logs the list.
  - Pre-existing noise, present in BOTH logs and not caused by the child:
    - PythonScriptPlugin's pip version-check errors (16 vs 18);
    - PixelStreaming2 "Cannot set target window";
    - an ensure: native gameplay tag `Foley.Event.Jump` defined in the Editor-type Theatre module
      (`NativeGameplayTags.cpp:41`; 3 in Theatre.exe). The foley path is unused per memory; removing it is a cleanup
      candidate, not a render item.
### 2026-10-01 — Phase 4 BUILT (lead: "go for phase 4"); awaiting the lead's Theatre.exe build + click test
- **New module `TheatreRenderEditor`** (Editor; `Theatre.uplugin`).
  - Depends on Theatre + TheatreRender.
  - It does nothing in a render child.
  - It registers `FTheatreRenderLauncher` as `ITheatreRenderLauncher`, so the timeline Render button becomes live.
  - `ITheatreRenderLauncher` gained a virtual destructor.
- **`TheatreRender/Public/TheatreRenderUsdChecks.h`** (pxr in Private):
  - `ReadCameraFilmback` (live composed stage, value clips included; time-variance across the window);
  - `IsCameraOnStage` (shot root opened LoadNone);
  - `LayerHasTimeSamplesOnPrim` (cam_<scope> baked into the clip);
  - `LiveLayerDiffersFromDiskBeyondSubLayers`;
  - `ClaimVersionDir` (ADR 59 claim per shot).
  - TheatreRender now publicly depends on UnrealUSDWrapper, for the FUsdStage forward declarations only.
- **The launcher flow** (`TheatreRenderEditor/Private/TheatreRenderLauncher.cpp`):
  1. **Pre-save checks:**
     - V1 (no open shot) and V2 (CanLeaveCurrentShot);
     - MVL_PROJECT / MVL_SCOPE are set;
     - V3: exactly one loaded stage actor, root `…/{proj}/publish/sequences/{seq}/{seq}_scene.usda`; RootPath is
       derived from it and must equal UTheatreStageSettings::RootPath;
     - V12: child exe `Engine/Binaries/Win64/UnrealEditor.exe`, project from `-showprojectpath=` (else
       `<PackagesRoot>/<MVL_PROJECT>/<MVL_PROJECT>.uproject`);
     - the dirty-layer plan;
     - V10 / V11 warnings.
  2. **V4 save.** Saves dirty, non-anonymous, non-session layers. Each one must be under RootPath, otherwise refuse.
     - **NEVER the scene root.** exit_shot rewrites its subLayerPaths in memory and never saves it
       (`exit_shot.py:85-98`), so it is always dirty in scene view.
     - Instead, `LiveLayerDiffersFromDiskBeyondSubLayers` must be false. Any other unsaved root edit REFUSES the
       render, because the child reads the root from disk.
     - **MY DECISION; this replaces plan P4.2's literal "save every dirty layer", which would have published the
       clips insert.**
  3. **Post-save checks + manifest:**
     - V8 24/24;
     - V5 `ReadClipWindows` on the saved clips layer;
     - per shot: the window found by resolved clip path; V7 lay / edits not newer than the clip; V6 ActiveCamera
       on the shot root and cam_<scope> time-sampled in the clip; V14 filmback (time-varying refuses, unauthored
       falls back to 16:9 with a warning, Explicit mismatch > 0.5% warns) → `ResolveOutputResolution`;
     - stageActor tokens copied from the live actor.
  4. **Claim every shot's `v###`, THEN write the manifest into each.** The writer's output must first pass
     `ParseManifest`. Claimed versions are never deleted on a later failure.
  5. **Launch, detached:**
     - stock UnrealEditor.exe on the lead's project, `-TheatreRenderManifest=<first shot v###>`,
       `-EnablePlugins=<this editor's enabled plugins>`, `-abslog=<first shot v###>/render.log`;
     - the command line is logged;
     - polled at 2 Hz;
     - a pending notification with progress ("sh002 (2/5) frame 40/241") and a Cancel button (writes
       `cancel.request`; TerminateProc after 60 s and writes `state=killed` for unfinished shots);
     - on exit it reads every `render_result.json` and shows a success/fail notification with an "Open renders
       folder" hyperlink (no auto-open, RULED).
  - All errors are aggregated and named per shot. Failures go to the Output Log and a notification (first 6 shown).
- **Tests:** 10/10 PASS on cor.uproject. New: `Theatre.Render.Editor.ClaimVersionDir` (v001 / v002, junk ignored,
  the max wins, no staging left) and `Theatre.Render.Editor.RootLayerGuard` (a clean layer, a sublayer-only insert
  and a real edit all report correctly).
- **Known gaps:**
  - `render.log` lives only in the first shot's `v###` (one child, one log).
  - V7 checks lay / edits only, not take layers newer than the clip.
  - The editor-side flow is NOT exercised end to end: it needs the lead's Theatre.exe (rebuild for the new module)
    and a click.
- **END-TO-END VERIFIED BY THE LEAD (2026-10-01): "sweet this works!"**
  - Render clicked in the lead's Theatre.exe (scene view, cor sc_01). The launcher resolved the project from
    `-showprojectpath=` (cor.uproject) and the child from `Engine/Binaries/Win64/UnrealEditor.exe`.
  - **5 shots complete in 165 s** (sh001 361/361 in 25.6 s render … sh005 121/121). No layers needed saving.
    1 warning: V10.
  - **V10 always fires in Theatre.exe:** its scratch level is always dirty and never rendered. I proposed DROPPING
    V10 as noise; awaiting the lead.
- **NOT yet exercised:**
  - a shot failing mid-run while the next one still renders;
  - a never-save violation;
  - the timeout paths;
  - motion blur ON.
- **Old plan for Phase 3 (now built):**
  - P3.1 `UTheatreRenderDataSource`, ported from the spike;
  - P3.2 the executor (manifest-driven, N shots sequentially in one child);
  - P3.3 the code-built graph;
  - P3.5 the EXR rewrite;
  - P3.6 the hardening.

### Known open items
- The S5 agent may flag: 32-bit depth alongside half beauty in one EXR; the stage-loaded signal; whether
  `CurrentTimeInRoot` is reachable from a data source; whether PIE runs on an unsaved level.
- The refresh premise is unproven: note whether retranslate or reload fixes the next "edit didn't show" case. A
  stale-cached-asset case may need a cache flush.
- Viewport helper actors in the child (AC6) are to be confirmed by the S3 visual A/B.


---

## CHECKPOINT 2026-10-02 — RESUME HERE

**State: Phases 1–4 BUILT; the Render button works end to end.** Lead, 2026-10-01: "sweet this works!".
- Render clicked in the lead's Theatre.exe (scene view, cor sc_01) → **5 shots complete in 165 s**.
- The child is stock `UnrealEditor.exe` on cor.uproject (from `-showprojectpath=`), with `-EnablePlugins=<the lead
  editor's plugins>`.
- Output: `C:\projects\cor\renders\sc_01\{shot}\v###`.
- **NOTHING IS COMMITTED** in either repo (the lead's call). Phase 5 is not started.

### What exists (detail in the dated sections above)
- **`TheatreRender`** (UncookedOnly) — everything the child runs:
  - manifest v1 + strict reader (ADR 58), clip-window resolver, `UTheatreRenderSettings`;
  - USD preflight checks + `ClaimVersionDir`;
  - `Private/Child/`: data source, code-built graph, EXR rewrite, shot runner (per-shot PIE + topmost preview
    window), child driver (forced exit codes 10–14, per-shot `render_result.json` / `render_status.json` /
    `render_provenance.json`, cancel);
  - depends on UnrealEd; does NOT depend on Theatre.
- **`TheatreRenderEditor`** (Editor) — `FTheatreRenderLauncher` (`ITheatreRenderLauncher`):
  - preflight V1–V14 and the V4 save, which **never saves the scene root**. The root is always dirty in scene view
    from exit_shot's in-memory clips insert, so a root edit beyond subLayers refuses the render instead;
  - manifest from the live stage, claim-all-then-write, launch, 2 Hz poll, Cancel (60 s then kill),
    success/fail notification with an "Open renders folder" link.
- **`STheatreTimeline`**: Save → Render (Filmback icon). Disabled in shot view (RULED "fine for now") and when no
  launcher is registered. All shots on click (RULED; the picker is P5.1).
- **`Theatre`**: `ITheatreRenderLauncher.h`, `TheatreRenderChild.h`, and the S1d guards in Theatre / TheatreEditor /
  TheatreAgentBridge.
- **`Theatre.uplugin`** + **`TheatreEditor.Target.cs`**: the MRQ plugins and both new modules.
- **Earlier same-branch work, also uncommitted:**
  - the chat timeout (idle/total, cancel-on-destroy);
  - `TheatreStageRefreshLibrary`;
  - theatre_py `refresh_stage` / `layer_registry` / `ue_bridge` / tests.

### Open decision — V10 (asked 2026-10-02, NOT answered)
- V10 (doc 57 §7, ratified "warn") warns when the editor level has unsaved changes. In Theatre.exe that scratch
  level is always dirty, so it fires on every click.
- The child builds its own level from `RenderLevel` and never sees UE-level-only actors.
- Options: drop it / **narrow it (MY RECOMMENDATION:** warn only when the level holds actors other than the USD
  stage actor and the template's own) / keep it.

### Next (in my recommended order)
1. **Commit** (lead's call; suggested before Phase 5). Repos: the engine fork (Theatre plugin + Target.cs) and
   theatre_py.
2. **Phase 5:** the shot-pick popup (all ticked by default, never a range); progress + cancel in the timeline (today
   they are in the notification only).
3. **Untested paths:** a shot failing mid-run with the next still rendering; a never-save violation; the timeouts;
   motion blur ON; a real-editor cancel.
4. **Owed:**
   - re-measure S6 on the scene-linear output, then set the AC3'' beauty tolerance;
   - S3 bone parity (accepted known issue);
   - `gen_theatre_api.generate()` for `refresh_stage`;
   - the lead's tests of the chat-timeout / refresh changes (test docs in `.crew/`).
5. **Cleanups:**
   - V10 (above);
   - delete the unused `Foley.Event.Jump` native gameplay tag (ensure in the Editor-type Theatre module on every
     launch);
   - copy `render.log` into every shot's `v###` (today only the first);
   - V7 should also consider take layers.
6. **Deferred by the lead:** a Theatre-native settings page for `UTheatreRenderSettings` (edit `DefaultTheatre.ini`
   until then); S4 Cryptomatte (doc 63).

### How to test (all authorized for the main agent)
- **Build:**
  `& "C:\dev\UnrealEngine\Engine\Build\BatchFiles\Build.bat" UnrealEditor Win64 Development "-Project=C:\deployments\packages\TheatreProjects\cor\cor.uproject" -WaitMutex`
  - Theatre.exe (`TheatreEditor` target) is the LEAD's to build.
- **Tests (10):**
  `& "C:\dev\UnrealEngine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "C:\deployments\packages\TheatreProjects\cor\cor.uproject" "-TheatreRenderManifest=C:/projects/cor/render_spike/Saved/s1d_dummy_manifest.json" -TheatreRenderNoChild "-ExecCmds=Automation RunTests Theatre.Render;Quit" -unattended -nullrhi -nosplash -nop4 "-ini:Engine:[/Script/PythonScriptPlugin.PythonScriptPluginSettings]:bRunPipInstallOnStartup=False"`
- **Child without the editor**, from `C:\projects\cor\render_spike\Tools\`:
  - `p3_render.ps1 [-Shots ...] [-MotionBlur]` (claims + manifest via `p3_make_manifest.ps1`, then one child on
    cor.uproject);
  - `p3_tamper_test.ps1` (expects exit 11);
  - `p3_cancel_test.ps1` (expects exit 12);
  - `p3_plugin_parity_test.ps1`;
  - `attach_windows_probe.ps1` (visible-window timeline).
- **Note:** `TheatreRenderLauncher.cpp` and `p3_make_manifest.ps1` were reported changed on disk after my last write
  (2026-10-02). Re-read both before editing.
