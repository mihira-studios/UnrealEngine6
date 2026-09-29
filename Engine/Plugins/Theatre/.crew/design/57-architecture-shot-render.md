# 57 — Architecture: Theatre Shot Render

**Status:** DRAFT, architect, 2026-09-28. **Planning only. Nothing is built.**
**Inputs:** brief `56-brief-shot-render.md`. **Outputs:** this doc, ADRs `58` (manifest schema v1), `59` (output path),
`60` (Cryptomatte ID naming), plan `61-plan-shot-render.md`.
**Ground truth:** UE 5.8.2 at `C:\dev\UnrealEngine`, Theatre at `...\Plugins\Theatre\Source`, `theatre_py` at
`C:\dev\python\theatre_py\python`. Every engine/source claim is cited `file:line`. Anything not read in source is
labelled **UNVERIFIED / spike**.

> **Provenance.** Only the decisions listed as "Ratified" in brief 56 are lead rulings. **No lead quote appears in
> this document.** Everything tagged **PROPOSED** is the architect's call and needs lead ratification. Where source
> contradicts a ratified decision, this doc says so and names the evidence; the lead still owns the call.

---

## 0. Read this first: four findings that change the brief

| # | Finding | Evidence | Consequence |
|---|---|---|---|
| F1 | **In `-game`, UE deliberately does not register the UsdSkel, Groom, GeometryCache or SpatialAudio translators.** Skinned characters are parsed as **static meshes**. | `USDImporter/Source/USDSchemas/Private/USDSchemasModule.cpp:68-81` (`if (GIsEditor)` around `FUsdSkelSkeletonTranslator` registration; Epic comment: "technically works in Standalone mode, but ... we artificially block it"). | The kill-shot assumption is **false as-is**: a GenAnim character renders in bind pose, no error. Mitigation: the render child re-registers `FUsdSkelSkeletonTranslator` itself (class and methods are exported, `USDSchemas/Public/USDSkelSkeletonTranslator.h:7-25`). Spike S2 must prove it poses. |
| F2 | **`TheatreMeshTranslator` is a pure performance memo.** Its stated invariant is byte-identical output to the engine translator; on any gate miss it falls through to the engine parse. | `TheatreMeshTranslator/Private/TheatreGeomMeshTranslator.h:11-37` ("a non-Theatre stage is byte-identical to today"); gates only decide memo eligibility. | **Contradicts the ratified "TheatreMeshTranslator must be available at runtime, else proxies render."** Without it the render uses the engine translators, which the memo exists to reproduce. Moving it into `-game` also adds risk: its Xformable probe derives from `FUsdGroomTranslator`, which the engine registers only under `GIsEditor` (`USDSchemasModule.cpp:75`; `TheatreGeomXformableTranslator.h:23-30`). **PROPOSED: do not ship the memo in the render child.** Needs lead ruling (Q2). |
| F3 | **AC3 "bit-identical EXRs" cannot hold as written.** MRQ writes wall-clock and machine-state metadata into every EXR header. | `Graph/MovieGraphPipeline.cpp:1603-1605` (`frameRenderStartTimeUTC/EndTimeUTC/Duration`); `MoviePipelineUtils.cpp:1099-1103` (`jobDate/jobTime`), `:1162-1166` (device temperature), `:1172-1186` (disk free, memory). | The bytes differ on every run. **PROPOSED AC3':** pixel-identical decoded channel data, headers excluded (§9). Needs lead ruling (Q3). |
| F4 | **The per-shot `ActiveCamera` prim is not what the scene stage is built to show.** Theatre bakes each shot's approved camera onto a fixed prim `cam_<scope>` inside that shot's clip. The scene-mode viewport possesses `cam_<scope>`, not `ActiveCamera`. | `animlib/_bake_active_camera_to_clip.py:1-21, 90-186`; `stagelib/add_shot_clip.py:65-75`; `Systems/TheatreTimeline.cpp:1125-1136, 1202-1205`. | Rendering `ActiveCamera` directly on the scene stage can go **silently wrong**. Its static opinions are authored in the shot's edits layer (`primlib/add_camera.py:57-76`), and the clip manifest strips any attr that has no time samples and no override marker (`stagelib/_manifest_utils.py:220-229`). A locked-off camera could then compose with no `xformOpOrder` on the scene stage and sit at the origin. **PROPOSED: render through `cam_<scope>`; use `ActiveCamera` for validation and provenance only.** This departs from the brief's literal wording, so it needs a lead ruling (Q1). |

Also found, all pre-existing, none fixed here (plan only). Three different frame-rounding rules feed the same
timeline:

- `(int32)` truncation: `TimelineObjects/TheatreShots.cpp:556-558`, `TheatreStatics.cpp:1213`.
- `CeilToInt`: `Systems/TheatreTimeline.cpp:1053, 783, 791`.
- Raw float `ShotStart + ShotDuration*Fps`: `TheatreTimeline/Private/Widgets/STheatreTimeline.cpp:116`.

On top of that, the clip windows carry a `+index` gap that the editor's `RecomputeShotStartFrame` never applies
(`add_shot_clip.py:105-116` vs `TheatreTimeline.cpp:1041-1055`). `GetShotForMasterFrame` also compares scene time
against the shot-local `ShotStartFrame` (1001) (`TheatreTimeline.cpp:1067-1068`). **This is why the render must
never derive frame ranges from `UTheatreShots` arithmetic** (§4).

---

## 1. Scope and shape

```
EDITOR PROCESS (Theatre.exe / UnrealEditor)            RENDER CHILD PROCESS (same binary, -game)
┌─────────────────────────────────────────┐            ┌──────────────────────────────────────────────┐
│ STheatreTimeline  [Render ▾] button      │            │ FMovieRenderPipelineCoreModule cmdline path   │
│   │ (IModularFeatures lookup, no link)   │            │   -MoviePipelineLocalExecutorClass=           │
│   ▼                                      │   argv +   │      /Script/TheatreRender.TheatreRenderExecutor
│ TheatreRenderEditor (Editor)             │  manifest  │   ▼                                           │
│   Preflight → Save dirty USD layers →    │ ─────────► │ UTheatreRenderExecutor (TheatreRender)        │
│   Resolve clip windows (TheatreRender) → │   file     │   load map ?game=MoviePipelineGameMode        │
│   Claim v### → write render_manifest.json│            │   repoint/spawn AUsdStageActor, apply settings│
│   → CreateProc(child)                    │ ◄───────── │   re-validate manifest vs disk                │
│   Poll render_status.json; cancel file;  │  status +  │   UMovieGraphPipeline::Initialize(job,        │
│   open folder on success                 │  exit code │     InitConfig{DataSourceClass=               │
└─────────────────────────────────────────┘            │       UTheatreRenderDataSource})              │
                                                       │ UTheatreRenderDataSource: SetTime-only driver │
                                                       │ writes v###/exr, crypto, movie, provenance    │
                                                       └──────────────────────────────────────────────┘
```

- **One child process per Render click.** Stage and world are loaded once. Shots render sequentially, one MRQ job
  per shot (§6).
- **The manifest is the only editor→child bridge** (ratified). The child never reads `UTheatreShots`/`UTheatreScene`
  `.uasset`s, has no Python, and loads no Theatre Editor-type module.

---

## 2. Module boundaries

| Module | Type | Owns | Depends on | Must NOT depend on |
|---|---|---|---|---|
| **`TheatreRender`** (new) | **UncookedOnly** (PROPOSED; brief ratified "Runtime", see §2.1) | Manifest USTRUCTs + strict JSON (de)serialiser + validator. Clip-window resolver (pxr, `Private/`). `UTheatreRenderDataSource`, `UTheatreRenderExecutor`. Code-built graph preset. Status/cancel channel. `-game` translator re-registration. Theatre Object-ID node (ADR 60). | Core, CoreUObject, Engine, Json, MovieScene (`FMovieSceneSequenceTransform`), MovieRenderPipelineCore, MovieRenderPipelineRenderPasses, MoviePipelineMaskRenderPass, USDStage, USDSchemas, USDClasses, USDUtilities, UnrealUSDWrapper | Theatre, TheatreEditor, TheatreTimeline, PythonScriptPlugin, UnrealEd |
| **`TheatreRenderEditor`** (new) | Editor | Preflight + validation aggregation. Dirty-layer save. Manifest assembly from `UTheatreScene`. `v###` claim. Child launch, poll, cancel. Notifications. Open folder. Registers `ITheatreRenderLauncher` as a modular feature. | TheatreRender, Theatre, UnrealEd, Slate, USDStage, UnrealUSDWrapper | TheatreTimeline (avoids a link cycle; see below) |
| `TheatreTimeline` (existing) | Editor | Render button + shot-pick popup only. Calls `ITheatreRenderLauncher` via `IModularFeatures`. | (no new link dep) | TheatreRenderEditor (link) |
| `TheatreMeshTranslator` (existing) | Editor, **unchanged** | — | — | PROPOSED per F2; lead ruling Q2 |
| `TheatreEditorLauncher` (program, existing) | — | **Possibly** an early `-game` branch (spike S1) | — | — |

Why the modular feature: `Theatre` already includes a `TheatreTimeline` header (`TimelineObjects/TheatreShots.h:7`).
`TheatreRenderEditor → Theatre → TheatreTimeline → TheatreRenderEditor` would close a link cycle. **Two-way door.**

### 2.1 Why `TheatreRender` is UncookedOnly, not Runtime (PROPOSED, deviates from the ratified wording)

- The child is the **editor binary** in `-game`, so `WITH_EDITOR=1` and `GIsEditor=false`. UncookedOnly modules load
  there (`Projects/Private/ModuleDescriptor.cpp:707-708`). Editor modules do not (`:724-731`).
- Skeleton posing only exists under `WITH_EDITOR`: `USDSkelSkeletonTranslator.cpp:2091-2184`. The `SetPosition`/
  `TickAnimation` pose path is at `:2147-2176`. A cooked Runtime build can therefore never pose a character.
  "Runtime" buys nothing.
- The Cryptomatte pass lives in `MoviePipelineMaskRenderPass`, which is itself **UncookedOnly**
  (`MoviePipelineMaskRenderPass.uplugin:30-31`). A Runtime module linking it is at best mis-typed.
  UBT's exact enforcement is **UNVERIFIED**; the lead's build will show it.
- Farm consequence: render workers run the uncooked editor binary. That is true for stock MRQ `-game` renders too.

### 2.2 Plugin enablement

Neither MRQ plugin is enabled today:

- `MovieRenderPipeline.uplugin:16` and `MoviePipelineMaskRenderPass.uplugin:17` are both `EnabledByDefault:false`.
- `TheatreEditor.uproject:9` sets `DisableEnginePluginsByDefault`.
- `TheatreEditor.Target.cs:46-81` lists neither plugin.

Plan task P1.1 adds them to `Theatre.uplugin` "Plugins", and to `Target.cs` `EnablePlugins` for explicitness, matching
the target's own stated policy (`Target.cs:84-104`).

---

## 3. Stage and camera contract

| Aspect | Decision | Status |
|---|---|---|
| Stage opened by the child | `{seq}_scene.usda` (subLayers `[scene_clips, master]`, `update_master_clips.py:154`) | Ratified (brief) |
| Time driver | `AUsdStageActor::SetTime(float)` only (`USDStageActor.cpp:2829-2846`). Chain: `Refresh()` broadcasts `OnTimeChanged` (`:3497-3500`) → `AnimatePrims` bound at `:1060` → `UpdateComponents` per animated prim (`:5093-5108`) | Ratified |
| Skeleton pose under SetTime | Translator samples its baked `UAnimSequence` at `Context->Time / ImportFileFramerate` (`USDSkelSkeletonTranslator.cpp:2147-2176`). Requires F1 re-registration. | Source-verified; **spike S2** |
| Internal LevelSequence | No autoplay path in USDStage. Players are only created on bake/edit paths (`USDLevelSequenceHelper.cpp:311-326, 4849-4852`). The data source still asserts `GetTime()` == last set value after every set. | Ratified guard; "holds after scrutiny" |
| Render camera | `/world/{scope}/cameras/cam_{scope}` (`TheatreTimeline.cpp:1202-1205`), re-resolved every frame via `GetGeneratedComponent` (value-clip switches may regenerate it, `TheatreTimeline.h:422-428`) | **PROPOSED (F4), Q1** |
| `ActiveCamera` | `FString` prim path (`TheatreShots.h:92-94`). Validated to exist as `UsdGeomCamera` on the **shot root stage** `{seq}_{shot}.usda`, which composes lay + master and is where it lives (`_bake_active_camera_to_clip.py:69-71`). Recorded in the manifest as provenance. | PROPOSED |
| Camera → MRQ | `GetCameraInformation` returns the `UCineCameraComponent::GetCameraView` of `cam_<scope>`. The data source also calls `PlayerController->SetViewTarget(camActor)`, because MRQ reads `PlayerCameraManager` for motion-blur and post-process blends (`MovieGraphCoreTimeStep.cpp:785`, `MovieGraphImagePassBase.cpp:195-221`, default source `MovieGraphSequenceDataSource.cpp:382-390`). | PROPOSED |

Staleness of the bake: `cam_<scope>` values are re-baked on every shot exit (`exit_shot.py:75-78` → `add_shot_clip.py:75`).
Render is only offered in scene mode, so every shot has been exited since its last edit. Preflight also checks clip
freshness (§7, V7).

---

## 4. Time base: the silent-wrong risk, pinned

**Source of truth = the saved `{seq}_scene_clips.usda` `clips["set1"]` metadata.** It is never `UTheatreShots`
arithmetic (see the rounding findings in §0).

For each shot:

1. **Clip index `k`** = the index of `assetPaths` whose resolved path is `{shotDir}/clip/{seq}_{shot}_clip.usda`. Match
   by path, not by list position; `add_shot_clip` upserts by path (`add_shot_clip.py:91-103`).
2. **`stageStart`** = the `active` entry `(t, k)` (`add_shot_clip.py:118-121`).
3. **Local mapping** = the two `times` pairs `(eff_start, shot_start)` and `(eff_end, shot_end)` (`:128-132`).
   **Validate:** slope exactly 1; both local values are integers; `eff_start == stageStart`.
4. **Next boundary** = the next `active` time; it must be strictly greater than `eff_end`.

The manifest stores **both** bases, as integer inclusive ranges with explicit names:

```
stageRange = {first, last}   # scene-stage time codes; what SetTime() receives
localRange = {first, last}   # shot-local frames (1001-based); used for output frame numbers
invariant: localRange.first - stageRange.first == localRange.last - stageRange.last
```

The child re-derives both from the clip metadata it opens itself. **Any mismatch refuses the render.**

**Open, HALT-worthy (Q4): is the shot's last frame `shot_end` or `shot_end - 1`?** Both readings are defensible in
source:

| Reading | Frames | Supporting evidence |
|---|---|---|
| **Inclusive end** | `ShotDuration*24 + 1` | Playback lands on `EndFrame` before pausing (`TheatreTimeline.cpp:129-136`). |
| **Half-open** | `ShotDuration*24` | `EndFrame = start + duration` (`TheatreShots.cpp:558`). UE ranges are half-open (MRQ's own warning: `MovieGraphSequenceDataSource.cpp:111`). |

The wrong pick adds or drops one frame per shot, silently.

- **Architect's recommendation:** half-open. 5 s at 24 fps = 120 frames, `last = shot_end - 1`.
- **The schema is unambiguous either way.** Only the writer's rule is open.
- **This blocks P3.2** (manifest writer). It does **not** block the spike.

**Non-integral `shot_end`:** `ExitShot` passes the raw float (`STheatreTimeline.cpp:116`), so a 5.1 s shot writes
local `1123.4`. v1 **refuses** such a shot with a named error. A loud refusal beats a silent round. Two-way door.

**Frame rate:** read `timeCodesPerSecond` and `framesPerSecond` from the saved scene root layer. The writer authors
only TCPS=24 (`update_master_clips.py:158, 167`); FPS falls back to 24. v1 requires TCPS == FPS == 24, otherwise it
refuses. `DisplayRate = 24/1`, `TickResolution = 24000/1`. SetTime receives `stageTime = stageFirst + (localTime -
localFirst)` as a float. Float32 precision is ample for scene lengths below 10^5 frames.

**Out-of-window evaluation is clamped (PROPOSED, important).** MRQ evaluates before the first frame for warm-up,
handles and temporal-sample expansion (`MovieGraphSequenceDataSource.cpp:232-237`; `MovieGraphPipeline.cpp:603-610`).
On the scene stage, "before `stageFirst`" is **the previous shot's clip**. The data source therefore clamps every
requested time to `[stageFirst, stageLast + 1)`: earlier requests hold at `stageFirst`, and each clamp is logged once
per shot. Shutter timing is `FrameOpen` (`MovieGraphCoreTimeStep.cpp:767-768`), so sub-frame samples of the last frame
stay inside clip `k`. The next shot starts at least one frame later because of the `+index` gap
(`add_shot_clip.py:114-116`).

---

## 5. Data source contract — `UTheatreRenderDataSource : UMovieGraphDataSourceBase` (`MovieGraphDataTypes.h:273-321`)

| Override | Behaviour |
|---|---|
| `CacheDataPreJob` | Disables screen messages and game-viewport world rendering, mirroring `MovieGraphSequenceDataSource.cpp:27-37`. Locates the prepared `AUsdStageActor` (set up by the executor, §6). Asserts that no player of its `LevelSequence` is playing. |
| `UpdateShotList` | Builds one `UMoviePipelineExecutorShot` for the job's shot. `ShotInfo` fields are public (`MovieRenderPipelineDataTypes.h:522-597`). `TotalOutputRangeRoot` is in **local** ticks, so MRQ's `{frame_number}` = shot-local 1001-based. `OuterToInnerTransform` = identity. `SubSectionHierarchy` = null (tolerated, `MovieGraphPipeline.cpp:583`). |
| `GetTickResolution` / `GetDisplayRate` | `24000/1` / `24/1` (v1 validation guarantees these). |
| `SyncDataSourceTime(t)` | local → clamp (§4) → stage → `SetTime` → assert `GetTime()`. |
| `JumpDataSource` / `InitializeShot` | Same path as Sync, like the stock source (`MovieGraphSequenceDataSource.cpp:350-374`). |
| `Play/Pause/StopDataSource` | No-ops. No player exists. |
| `ExpandShot` | No-op. The pipeline's own expansion still widens the range; the clamp neutralises it. |
| `GetCameraInformation` | §3 camera row. Sidecar cameras: empty array of the right size. |

---

## 6. Child executor contract — `UTheatreRenderExecutor`

- **Selected by** `-MoviePipelineLocalExecutorClass=/Script/TheatreRender.TheatreRenderExecutor` (option 2 at
  `MovieRenderPipelineCommandLine.cpp:212-216`, parsed `:159`, loaded `:91-116`). A queue is optional for custom
  executors (`:331-335`), so none is passed. `-TheatreRenderManifest="<abs path>"` points to the manifest.
- **Why stock executors cannot be used:**
  - The in-process executor hard-fails on a null `Job->Sequence` (`MoviePipelineInProcessExecutor.cpp:46-56, 289`).
  - It passes a default `FMovieGraphInitConfig()` (`:162`).
  - Its delayed-init graph path is commented out (`:186`).
- **This is the only place `DataSourceClass` is set, and it runs inside the child** (answers orchestrator point 4).
- **Sequence:**
  1. Parse and validate the manifest. Strict per ADR 58; any failure exits with a validation code.
  2. The world comes from the command-line URL `"<map>?game=/Script/MovieRenderPipelineCore.MoviePipelineGameMode"`,
     the same trick as `MoviePipelineNewProcessExecutor.cpp:88, 209`.
  3. Register the `-game` translators (F1), gated on `-TheatreRenderManifest` so ordinary games are unaffected.
     This must happen before any stage load.
  4. Stage actor: **exactly one** → repoint; **zero** → spawn; **two or more** → refuse, because a double render is
     ambiguous. Apply all manifest `stageActor` fields **before** `SetRootLayer`. Each setter otherwise triggers
     `LoadUsdStage` (`USDStageActor.cpp:2652-2710`).
  5. Wait until the stage is `OpenedAndLoaded` and asset tasks are done. Re-derive clip windows and compare with the
     manifest. Resolve `cam_<scope>`.
  6. Write `render_provenance.json`: every used layer with SHA-256, engine build, plugin version.
  7. For each shot, a job whose graph is the code-built preset (§8) with per-shot output directory:
     `NewObject<UMovieGraphPipeline>(World)` → `Initialize(Job, InitConfig{DataSourceClass=UTheatreRenderDataSource})`.
     `Job->Sequence` stays null. Tokens that read it (`MovieGraphConfig.cpp:412`) are not used.
  8. Each frame: update `render_status.json` and poll `cancel.request`. On cancel call `RequestShutdown()` then
     `Shutdown()`, the documented graceful path (`MoviePipelineInProcessExecutor.cpp:213-214`).
  9. Exit via `RequestExitWithStatus` with an explicit code (§10).
- **AC5:** Theatre code creates no `ULevelSequence`, and none is handed to MRQ. `AUsdStageActor` still owns its own
  transient internal one (`USDStageActor.h:488`). That object is not an asset, is never saved, and is never passed to
  MRQ; the AC5 test must state this.

---

## 7. Editor-side preflight (TheatreRenderEditor). All-or-nothing; failures aggregated and named per shot (AC4)

| ID | Check | Result |
|---|---|---|
| V1 | Timeline is in scene mode (no `CurrentShot`) | refuse |
| V2 | No GenAnim bake running (same guard family as `CanLeaveCurrentShot`, `TheatreTimeline.h:294-301`) | refuse |
| V3 | Exactly one `AUsdStageActor`, loaded, `RootLayer` = `{seq}_scene.usda` | refuse |
| V4 | Save every **dirty, non-anonymous, non-session** layer in the stage's used-layer set (C++ `UE::FSdfLayer`; Python-authored edits share the same Sdf registry in-process). Any save failure refuses. Saved layers are listed in the manifest. | refuse on fail |
| V5 | Clip metadata resolves per §4 (index by path, slope 1, integral, ordered) | refuse |
| V6 | `ActiveCamera` non-empty and `UsdGeomCamera` on the shot root stage. `cam_<scope>` is `UsdGeomCamera` on the scene stage. The shot's clip layer authors time samples on `cam_<scope>.xformOp:translate` (bake happened, `_bake_active_camera_to_clip.py:102-107` can no-op). | refuse |
| V7 | Clip freshness: the shot's `lay`/`edits` layers are not newer (mtime) than its `_clip.usda` | refuse ("enter and exit the shot") |
| V8 | TCPS == FPS == 24 | refuse |
| V9 | Shot dir writable; `v###` claimed (ADR 59) | refuse |
| V10 | Editor world package dirty, or an untitled template instance with added actors | **warn** (ratified) |
| V11 | Session layer has opinions (e.g. outliner visibility / payload toggles). These are not rendered. | warn |
| V12 | Child executable resolves (spike S1) | refuse |

**No Python/`theatre_dispatch` on this path** (point 12). Every read above goes through `UE::FUsdStage`/`FSdfLayer`
wrappers or `pxr` in `TheatreRender/Private`, which is RTTI-confined like `TheatreMeshTranslator.Build.cs:12-17`.

**Which map (ratified "default Theatre map"; source adds a wrinkle).**

- In the blank shell, the editor world is an **untitled template instance** of `/Engine/Maps/Templates/Template_Default`
  (`TheatreEditorRun.cpp:604-633`). It has no package on disk.
- With an external show project, it is that project's own startup map.
- **PROPOSED:** `world.map` = the editor world's package if it exists on disk; otherwise a Theatre setting
  `RenderFallbackMap`, default `Template_Default`, plus a V10 warning. The Theatre stage actor is spawned at runtime
  (`TheatreOpenUsdStage.cpp:41-53`), so the blank-shell child spawns its own. Lead to confirm (Q6).

---

## 8. Fixed render preset v1 (PROPOSED; two-way door, versioned as `preset.id` in the manifest)

| Item | v1 value | Note |
|---|---|---|
| Graph | Built in C++ via `ConstructRuntimeNode` + `AddLabeledEdge` (`MovieGraphConfig.h:666, 722, 1037`) | Reviewable, no binary asset. **Spike S5:** a transient config survives `DuplicateJobAndConfiguration` (`MovieGraphPipeline.cpp:195-274`). Fallback: a lead-authored `.uasset` in plugin Content. |
| Beauty + normal + depth | One multi-layer EXR (`UMovieGraphImageSequenceOutputNode_MultiLayerEXR`, `MovieGraphImageSequenceOutputNode.h:252`). Normal/depth via MRQ's post-process materials `MovieRenderQueue_WorldNormal` / `_WorldDepth` (`MovieRenderPipeline/Content/Materials/`). | **Half-float depth loses precision** (about 8 cm step near 100 m). The brief asked for half for the whole file. Q7. |
| Cryptomatte | Separate EXR. Theatre Object-ID node (ADR 60), 32-bit, lossless (forced by `GetForceLosslessCompression`, `MovieGraphObjectIdNode.h:28`) | spike S4 |
| Resolution | 1920×1080 | Warn when camera filmback aspect ≠ 16:9 by more than 1%. Silent framing change otherwise. Q8. |
| Sampling | Spatial 1, temporal 8, AA override none, shutter `FrameOpen` | Determinism + motion blur. Cost is 8 × `AnimatePrims` per frame; spike S7 measures. Fallback: temporal 1 + TSR. |
| Warm-up | 32 engine warm-up frames, clamped to the first frame (§4) | Lumen/TSR history from the shot's own content only |
| Handles | 0 | Handles would read neighbouring shots on the scene stage |
| Burn-ins, audio | Off | Non-goals |
| Preview movie | `MovieRenderPipelineMP4Encoder` (Runtime, `MovieRenderPipeline.uplugin:80-85`) H.264. ProRes only if the ProRes plugin is enabled. | optional |

---

## 9. Reproducibility and AC3' (PROPOSED)

- `v###/render_manifest.json` = the exact manifest the child executed, copied in before launch.
- `v###/render_provenance.json`, written by the child: every layer USD actually opened (root, sublayers, clip assets,
  clip manifest, payload and reference targets) with SHA-256, plus engine build, GPU and driver (the same fields MRQ
  puts in the header, `MoviePipelineUtils.cpp:1120-1140`).
- **"Same files in"** = equal manifest (ignoring `writer.*` and `renderId`) **and** equal provenance hash set.
- **AC3' definition (Q3):** for two renders with same-files-in on the same machine and driver, **every decoded channel
  of every EXR is pixel-identical** (e.g. `oiiotool --diff` failthresh 0). EXR headers are excluded. The Cryptomatte
  manifest attribute is compared separately for equality. If spike S6 shows Lumen/GPU nondeterminism, fall back to a
  tolerance on beauty only (exact on depth, normal and crypto). **The fallback needs a lead ruling.**
- Paths: all paths are relative to `project.rootPath`, which is the only machine-specific value. A farm worker remaps
  that one field. Absolute `T:` paths inside USD layers are out of scope (CLAUDE.md, sweep refs are absolute).

---

## 10. Progress, cancel, exit (PROPOSED; two-way door)

The stock new-process executor offers nothing here: only a return code, and cancel is `TerminateProc`
(`MoviePipelineNewProcessExecutor.cpp:258-302`). Its `-messaging` flag (`:71`) is not a progress API we can rely on.

**File channel, inside the claimed `v###`:**

- `render_status.json`: `{state, shotIndex, shotCount, frame, framesTotal, updatedUtc, message}`. The child rewrites
  it at most 4 Hz. The editor polls it at 2 Hz on a core ticker and treats an unreadable file as "no update".
- `cancel.request`: the editor creates it. The child sees it within one frame and shuts down gracefully. After a 60 s
  timeout the editor calls `TerminateProc` and records `state=killed`.
- **Exit codes:** 0 ok, 2 manifest invalid, 3 validation mismatch, 4 cancelled, 5 pipeline error. Anything else is a
  crash.
- Final state is written to `render_status.json`. The editor opens the folder only on 0.
- **AC9:** the editor never blocks. Launch is `bLaunchDetached`; all polling is on a ticker. **Risk:** GPU contention,
  because the editor disables CPU throttling so its viewport keeps rendering (`TheatreEditorRun.cpp:598-601`).

---

## 11. Child executable (orchestrator point "which exe"). **Spike S1**

- `GetExecutableForCommandlets()` returns **the running executable** (optionally `-Cmd`)
  (`LauncherServices/Private/LauncherServicesModule.cpp:72-99`). Under the shell that is **`Theatre.exe`**.
  `bBuildAdditionalConsoleApp=false` (`TheatreEditor.Target.cs:35`), so there is no `-Cmd` variant.
- `Theatre.exe` uses a custom launch module that never calls `EditorInit()` and builds its own window
  (`TheatreEditorRun.cpp:411-416, 649+`). Whether it survives `-game` is **UNVERIFIED**.
- **PROPOSED order of preference:**
  - **(a)** Same binary as the parent with `-game`, plus an early branch in `TheatreEditorLauncher` that runs a
    stock `-game` loop with the same `/Game` repoint (`TheatreEditorRun.cpp:643-647`). Plugin and module parity is
    automatic.
  - **(b)** `UnrealEditor-Cmd.exe <project> -game`. Plugin parity then relies on `.uproject` + `.uplugin` alone,
    **not** `Target.cs EnablePlugins`, and parity must be proven.
- **Never hard-code (b) silently.** The launcher logs the resolved exe and full command line, as MRQ does
  (`MoviePipelineNewProcessExecutor.cpp:230-231`).

---

## 12. Cross-cutting

| Concern | Decision |
|---|---|
| Security | Manifest paths are resolved under `project.rootPath`. The child refuses any output dir outside `{shotDir}/render/`. No shell interpolation: `CreateProc` with a quoted argument string. |
| Observability | The child writes an absolute log into `v###/render.log` (`-abslog`). The editor surfaces the last status message and the log path on failure. |
| Performance | Two processes each hold the stage (2× RAM/VRAM). F1 skel bake at load. Temporal-sample cost (S7). |
| Farm room | Manifest + provenance + relative paths + an exit-code contract are farm-ready. Submission itself is not built. |
| Agent surface | None (non-goal). No `theatre_dispatch` handler. |

---

## 13. Orchestrator's 12 points: disposition

| # | Point | Resolution |
|---|---|---|
| 1 | Time base | **Resolved from source** (§4). Both bases carried, derived from clip metadata. Inclusive/exclusive end → Q4. |
| 2 | ActiveCamera type | **Resolved:** `FString` prim path (`TheatreShots.h:92-94`). Render camera → Q1 (F4). |
| 3 | AC3 | **Resolved:** bit-identical is impossible (F3). AC3' proposed; GPU determinism → spike S6. |
| 4 | Child executor / DataSourceClass | **Resolved:** custom executor via `-MoviePipelineLocalExecutorClass`, no queue, no Sequence required (§6). |
| 5 | Reproducibility | **Resolved (design):** manifest + provenance hashes + single root (§9). |
| 6 | `v###` race | **Resolved:** `CreateDirectory` is not exclusive (`WindowsPlatformFile.cpp:1798`), so claim by rename (`MoveFileW`, `:1218`) (ADR 59). |
| 7 | fps | **Resolved:** TCPS == FPS == 24 enforced; tick res 24000 (§4). |
| 8 | Cryptomatte by prim path | **Partially.** Default naming is actor label / component name (`MoviePipelineObjectIdUtils.h:113-205`, `Private/`). Component names are prim *names* made unique (`USDGeomXformableTranslator.cpp:538-543`). Prim path is recoverable via `AUsdStageActor::GetSourcePrimPath` (`USDStageActor.h:313`). Mechanism = spike S4; naming = ADR 60. |
| 9 | TheatreMeshTranslator | **Resolved, contradicts the brief** (F2). No editor-only API use found (grep: none). The real issue is that it is unnecessary for correctness. |
| 10 | Existing stage actor / helper actors | **Resolved:** one → repoint, many → refuse (§6). Theatre helper classes are in Editor modules, so they are missing in `-game` (load warnings only, no rendering). |
| 11 | Progress / cancel | **Resolved (default):** file channel (§10). |
| 12 | Python needed? | **Resolved: no** (§7). |

---

## 14. Open questions

`Q1`–`Q10` referenced above are defined, with recommendations and what each blocks, in
`61-plan-shot-render.md` → "Open questions for the lead". The full PROPOSED-decision list is in that doc's
"Assumptions / PROPOSED decisions" section.
