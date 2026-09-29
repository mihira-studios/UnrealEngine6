# Brief: Theatre Shot Render

Status: brief (ideation converged 2026-09-28). Next: 57-plan / 57-architecture. **Nothing built yet — lead instruction: plan only.**

## Problem
Leads/artists in shot design cannot get an editorial-ready movie, frame sequence, or comp passes out of
Theatre. The Theatre timeline is not a Level Sequence, so the stock Movie Render Queue workflow doesn't
apply; handing a shot to editorial/comp currently means leaving the tool.

## Goals
- A **Render** button on the scene (shot-design) timeline renders selected shots (default: all), each
  through its own `UTheatreShots::ActiveCamera`.
- Per-shot output: **multi-layer 16-bit half EXR** (beauty + world normal + scene depth), **Cryptomatte
  object-ID EXR**, optional **preview movie** (H.264; ProRes if the plugin is available).
- Renders are **reproducible from disk**: same files in → same frames out.
- The editor stays usable while a render runs.

## Non-goals (v1)
- Lighting / HDRI / look-dev UX (separate, undefined effort).
- User-configurable pass graph or render-settings UI — fixed preset.
- Single stitched multi-shot movie; EDL/FCPXML export (v2 stretch).
- Burn-ins (shot name / frame / camera) — MRQ burn-in node off. Likely early v2 ask from editorial.
- Rendering in-memory or unsaved state.
- Exposing Render on the `theatre_dispatch` / agent tool surface.
- Farm submission (design leaves room; not built).

## Users & key scenarios
- **Lead/artist:** finish shot design → Render → pick shots → progress → output folder opens with
  versioned per-shot outputs.
- **Compositor:** opens the EXR in Nuke, picks a character matte by its **USD prim path**.
- **Failure:** a selected shot has no valid camera → render refused, failing shots named.

## Constraints (verified against source, UE 5.8.2)
- Movie Render **Graph** (`MovieRenderPipelineCore`, `MoviePipelineMaskRenderPass`).
- Every Theatre module is `Type: Editor` → **none load under `-game`**
  (`Engine/Source/Runtime/Projects/Private/ModuleDescriptor.cpp:724-730`, gated on `GIsEditor`).
- MRQ requires a game world with a player controller (`MovieGraphCoreTimeStep.cpp:785` dereferences
  `GetFirstPlayerController()` unguarded; also `MovieGraphSequenceDataSource.cpp:384`,
  `MovieGraphImagePassBase.cpp:197`).
- Out-of-process executor launches `{GameNameOrProjectFile} {PlayWorld} -game …` via
  `FUnrealEdMisc::GetExecutableForCommandlets()` (`MoviePipelineNewProcessExecutor.cpp:218-222`).
- Stage = `{seq}_scene.usda` with `{seq}_scene_clips.usda` sublayered over master (value clips).
- Render process loads the **default Theatre map** (preloaded UE actors). Theatre never opens an empty level.
- All animation (cameras, GenAnim, prim anim, focus distance) is baked to USD time samples (lead-confirmed).
- Editor stage actor config (`Source/Theatre/Private/Actions/TheatreOpenUsdStage.cpp:50-52`):
  `SetMaterialPurpose("full")`, `SetPurposesToLoad(1)` = `EUsdPurpose::Proxy` (+Default implicit).

## Key decisions & rationale
- **Save-then-render, out-of-process `-game`** (lead ruling). Reproducible, crash-isolated, farm-ready.
  Cost: unsaved state isn't rendered.
- **Integrate via a custom `UMovieGraphDataSourceBase` subclass** (`MovieGraphDataTypes.h:274`, Epic's
  documented seam for non-Sequencer time sources; selected via `FMovieGraphInitConfig::DataSourceClass`,
  instantiated at `MovieGraphPipeline.cpp:119`). **No temporary `ULevelSequence`** is created or handed
  to MRQ (lead explicitly confirmed this requirement). Two-way door.
- **Custom executor required** — stock executors pass default `FMovieGraphInitConfig()`
  (`MoviePipelineInProcessExecutor.cpp:162`, `MoviePipelinePIEExecutor.cpp:335`).
- **Time driver = `AUsdStageActor::SetTime` only.** `SetTime → Refresh → AnimatePrims`
  (`USDStageActor.cpp:2829`, `:5055`) re-translates from the composed stage, so value clips resolve in
  USD. The actor's own internal `LevelSequence` (`USDStageActor.h:488`) must be detached/stopped during
  render; data source asserts `GetTime()` equals its last set time.
- **Editor writes a versioned `render_manifest.json`** (`manifestVersion`, stage root, fps, per-shot
  range + camera prim path, output settings, **stage-actor settings**) — the only bridge between
  editor-world Theatre objects and the render process.
- **Stage-actor settings travel in the manifest** (`purposes`, `materialPurpose`, `renderContext`),
  copied from the live editor stage actor, never hard-coded twice. v1 = viewport parity (Proxy + `full`).
- **New `TheatreRender` module, `Type: Runtime`** — data source (+ executor-facing game code); depends
  only on USDStage + MRQ core. No Theatre/Python/timeline dependency.
- **`TheatreMeshTranslator` must be available at runtime** (retype or equivalent) — otherwise the render
  silently shows collision/draw-mode proxy geometry.
- **Camera validation:** `ActiveCamera` must resolve to a `UsdGeomCamera` in the composed stage; any
  failure refuses the whole render (never silent skip).
- **Output `{shot}/render/v###/`, never overwrite.** One-way door (downstream tools will hard-code it);
  lead accepted the default.
- **Dirty level → warn**; in-session edits to preloaded UE actors are not rendered until the map is saved.
- **Viewport UI never renders**: MRQ renders its own offscreen view family, and all card/mark/path
  helpers live in Editor-type modules that don't load under `-game`.

## Risks & open questions
- **Kill-shot assumption:** stage-in-`-game` (stage actor on default map, runtime translators, skel
  binding, value clips) comes up pixel-equivalent to the editor viewport. **Day-one spike**: render one
  clip-driven shot with a GenAnim character.
- **Object-ID naming:** MRQ grouping (`MoviePipelineObjectIdUtils.h:23`: Full/Material/Actor/
  ActorWithHierarchy/Folder). The whole stage is one `AUsdStageActor`, so `Actor` = one matte for
  everything; `Full` labels by UE component name, not prim path. May need prim-path relabelling.
- If the default map already contains an `AUsdStageActor`, repoint it — don't spawn a second (double render).
- Does `TheatreMeshTranslator` touch editor-only APIs? (decides retype vs duplicate)
- Per-temporal-sample `AnimatePrims` cost on heavy skinned shots with motion blur — benchmark.
- Which exe `-game` launches vs the Theatre.exe shell; plugin enablement parity (USD, Python not needed).
- Missing-class load warnings from Theatre editor helpers saved into the default map.
- Progress reporting + cancellation from child process to editor UI.

## Acceptance criteria
- A shot animated **only via value clips** renders with correct motion.
- Beauty + normal + depth are layers of one multi-layer EXR; Cryptomatte EXR lets Nuke pick
  `/world/{scope}/chr/<char>` by prim path.
- Rendering the same saved state twice yields bit-identical EXRs (deterministic sampling).
- A shot with an unresolvable `ActiveCamera` blocks the render and is named in the error.
- No temporary `ULevelSequence` asset created, saved, or handed to MRQ.
- Render geometry matches viewport — no collision/draw-mode proxies; no viewport UI, cards, marks or
  path splines in any pass.
- A prim with only `purpose = render` geometry is absent from a v1 render; changing manifest `purposes`
  makes it appear.
- Outputs land in `{shot}/render/v###/`; a second render creates `v###+1`.
- Editor remains interactive during render.

## Suggested next step
Orchestrator → architect: design doc + ADRs (manifest schema, module split, executor/data-source
contract, translator runtime move). Sequence the **stage-in-`-game` parity spike** before any UI work.
Disciplines: Unreal (TheatreRender module, data source, executor, timeline button, progress UI);
Python only if the editor-side save/manifest goes through `theatre_dispatch`.
