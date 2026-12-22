# Brief: Theatre Shot Render

Status: brief (ideation converged 2026-09-28). Next: 57-plan / 57-architecture. ~~**Nothing built yet — lead instruction: plan only.**~~ [SUPERSEDED: Phase 0 spike built; GO ruled 2026-10-01 — see the last status bullet.]

> ### Status update 2026-09-30
> This brief is a historical record and is not rewritten. Where a line below was overtaken, it carries an inline
> `[SUPERSEDED 2026-09-30 — …]` note. Rulings so far (details: `57-architecture-shot-render.md`, `61-plan-shot-render.md`):
> - **Q1 ACCEPTED** — render via `cam_<scope>`; `ActiveCamera` = validation + provenance only. The lead said "fine" to the recommendation table; that one word covers Q1, Q2, Q3, Q5, Q7 and Q8.
> - **Q2 ACCEPTED** — the "TheatreMeshTranslator must be available at runtime" requirement is dropped.
> - **Q3 ACCEPTED** — AC3' = pixel-identical decoded channels, headers excluded, not bit-identical. ~~Tolerance fallback if spike S6 shows GPU nondeterminism is still **OPEN**.~~ [RULED 2026-10-01: AC3'', see the last status bullet.]
> - **Q4 RULED n+1.** Lead verbatim: "we can easily roll with the n+1 thing, and if can always roll it back in case its wrong." A 5 s shot is 121 frames (local 1001..1121). The render reads windows from scene_clips; `last` = the clip's authored end and the render code has no range rule of its own. Stage windows are contiguous (next shot's `active` = previous `eff_end + 1`), with no empty frame between shots. Worked evidence, cor `sc_01`: sh001 is stage 0..360 (361 frames); the scene is 0..1084 (1085 frames). Rollback to `1001+n-1` is a data change (regenerate clips), not a render code change; renders already made persist in never-overwritten `v###` folders.
> - **Q5 ACCEPTED** — `TheatreRender` is UncookedOnly, plus a `TheatreRenderEditor` Editor module.
> - ~~**Q6 DEFERRED**~~ **[RULED 2026-10-01, see the last status bullet]** — which map the render loads. Lead verbatim: "flag this, but don't worry about this as of now. we aren't using any actor settings in a meaningful way." Parity risk is recorded against both candidate options; phase 0 uses whichever loads; revisit before P4.
> - **Q7 ACCEPTED** — depth is 32-bit. Bit depth is per layer inside the one multi-layer EXR, so the "16-bit half for the whole file" premise below was wrong.
> - ~~**Q8 ACCEPTED** — fixed 1920x1080 in v1.~~ **Q8 REVERSED (lead, 2026-09-30): "ok, do this, but see if you can make this configurable; pretty sure this is not a one way gate".** Output resolution is now derived per shot from the render camera's filmback aspect (`vAp/hAp`), with policy in a new `UTheatreRenderSettings` (`FitWidth` default / `FitHeight` / `Explicit`). Reason: the spike rendered 1920x1080 through `cam_sc_01` (filmback 24.89 x 10.41 mm, aspect 2.391), and the CineCamera constrain-aspect letterboxed it (about 138 px black bands top and bottom); the lead: black bands never appear in their rendered images. sc_01 now gives 1920x804. See `57` §8, ADR 58, plan 61 (Q8 row, P1.6, P4.1, S5). No acceptance criterion below names a resolution, so none changes.
> - **Sub-frame times.** Lead verbatim: "i don't think we're ever recording those, so i think we're good." Consequence, HARD preset constraint: temporal sample count 1, shutter ~~FrameOpen~~ **FrameCenter** [SUPERSEDED 2026-09-30 by Q11, below], no non-integer frame time ever reaches `AUsdStageActor::SetTime`. No temporal-sample motion blur in v1. Engine velocity motion blur and AA method: OPEN. ~~A new source finding (MRQ adds a centering offset to every time it passes to the data source) needs a further ruling: **Q11, OPEN** (plan 61).~~
> - **Q11 RULED (lead, 2026-09-30): "agreed"** → temporal sample count 1 + ShutterTiming **FrameCenter**. This REVERSES the earlier ratified FrameOpen. Integer times reach `SyncDataSourceTime`; the non-integer assert is kept. Source support: MRQ graph's own fallback shutter is FrameCenter (`MovieGraphCoreTimeStep.cpp:745`) and `MovieGraphDefaultRenderer.h:48` defaults `TemporalSampleCount = 1`. Under FrameCenter with temporal = 1 the centering offset (`:775`) and the shutter offset (`:764`) cancel exactly at the default motion-blur amount; residual float caveat in doc 57 finding S-A (open).
> - **Spike DONE 2026-09-30 evening; render path works** (details: doc 57 "Spike result", plan 61 Phase 0). Effects on this brief: (1) **Warm-up RULED (lead: "agreed")** — MRQ first-frame motion-blur emulation stays ON so warm-up holds at the shot's first frame. (2) ~~the non-integer assert is kept~~ [SUPERSEDED for the assert only: **main agent's decision, not a lead ruling** — the data source snaps every time to `round(time)`, logs the residual, and fails hard only if the OUTPUT frame time is non-integer.] (3) The scene stage is `{seq}_scene.usda` with the clips layer inserted in memory (the real scene.usda lacks it), never saved. (4) The child's exit code is not a reliable success signal; a completion marker written before quit is. No acceptance criterion changes.
> - **Q9 RULED (lead, 2026-09-30):** "no, create a separate repo called renders under the project. for eg: C:\projects\cor\renders\sc_01\....." Confirmed: "go with {shot}/v###, repo -> directory". Renders are **not** under `publish/`; final layout `{RootPath}/{proj}/renders/{seq}/{shot}/v###/`, a plain directory (not git). See ADR 59.
> - **Q10 remains OPEN.**
> - **Child route RULED (lead, 2026-09-30): "it will *have* to be the editor route."** The render child is the stock `UnrealEditor.exe` in editor mode, rendering via PIE (the spike's configuration), NOT `-game`. Every `-game` line below is marked `[SUPERSEDED 2026-09-30 — editor route]`. Editor-route risks (Theatre modules load in the child and `TheatreAgentBridge` contends for port 7878; two editors on one `.uproject`, child never saves; Q6 pulled into phase 0; ~1.5 min boot) are the main agent's recommendations, not lead rulings (plan 61, doc 57).
> - **Shot-wise only RULED (lead, 2026-09-30): "i would prefer that, at all times, we are able to render only shot-wise"**; the interpretation was confirmed by the lead ("you got em all right"): the render unit is exactly one clip window; no scene/multi-shot-range mode; a range crossing a clip boundary is refused; N shots = N independent MRQ shots (own warm-up, own `v###`) run sequentially in one child, with per-shot failure reporting. A whole-sequence playblast would be a later post-render concat, not a render mode. Note the Goals line "renders selected shots (default: all)" is consistent: N independent per-shot renders.
> - **Standing principle:** "No LevelSequence" is a deliberate design choice, not an incidental one. Theatre drives everything through `AUsdStageActor::SetTime`.
> - **Status 2026-10-01 (supersedes "plan only", the Q3 fallback "OPEN" and the Q6 "DEFERRED" lines above):** the Phase 0 gate is RULED **GO** (lead: "GO") and ADRs 58/59/60 are RATIFIED (lead: "adrs stand ratified"; ADR 60 for the naming scheme only, its mechanism DEFERRED). **S4 Cryptomatte is deferred** (lead: "S4: we'll do it later; record it as a separate document, given its complications."; `63-deferred-S4-cryptomatte.md`), so AC2 is not met yet and **Q10 stays OPEN**. The spike now proves the render path end to end: the code-built graph renders 1920x804 (S5 PASS), all five sc_01 shots render shot-wise (about 47-70 ms/frame, about 42 s per child process, so one child runs N shots), the claim race is safe (S1b), a Theatre-enabled child neither binds the agent ports nor disturbs the lead's live Theatre (S1d), and the child's camera matches the live session to 0.0005 cm (S3 camera). Rulings: **Q3 = AC3''** ("1. agree": depth/normal and timing bit-identical, beauty within a proposed tolerance); **Q6 = a `RenderLevel` setting in `DefaultTheatre.ini`, default Template_Default** ("3. make that configurable in the DefaultTheatre.ini, with the default being set to the Template_Default map"); **beauty is scene-linear** ("4. make it scene linear", so viewers need a tone-mapping view); **EXR parts are `beauty` and a one-channel `depth.Z`** ("5. yes and yes"); engine motion blur is configurable, default off ("configurable please"); headless with a startup flash and a ~5 s dialog is acceptable ("6. yes"). Also found: the no-pawn game mode is mandatory, the cor project's renderer settings are the production config, and priming frames plus a shader-compile flush are needed for correct first-frame depth/normal. **Accepted known issues** (lead: "the rest of them, i'll live with the issues for now"; accepted, NOT resolved): the child restoring and writing back `EditorLayout.ini`, un-audited `Saved/` writes, the teardown crash after success, S3 bone-level parity not done, S4 deferred. Details: `57` (2026-10-01 section), `61` (Phase 0 status, gate evidence, risks), `58`, `59`.

## Problem
Leads/artists in shot design cannot get an editorial-ready movie, frame sequence, or comp passes out of
Theatre. The Theatre timeline is not a Level Sequence, so the stock Movie Render Queue workflow doesn't
apply; handing a shot to editorial/comp currently means leaving the tool.

## Goals
- A **Render** button on the scene (shot-design) timeline renders selected shots (default: all), each
  through its own `UTheatreShots::ActiveCamera`. [SUPERSEDED 2026-09-30 — Q1 ACCEPTED: render via `cam_<scope>`; `ActiveCamera` = validation + provenance only.]
- Per-shot output: **multi-layer 16-bit half EXR** [SUPERSEDED 2026-09-30 — Q7: depth is 32-bit, per layer, in the same multi-layer file; beauty/normal half is PROPOSED] (beauty + world normal + scene depth), **Cryptomatte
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
  [SUPERSEDED 2026-09-30 — editor route: the child is an editor (`GIsEditor=true`), so every Theatre Editor module DOES load in the child unless gated by a `-TheatreRenderManifest` flag (main agent's recommendation, plan 61 S1d).]
- MRQ requires a game world with a player controller (`MovieGraphCoreTimeStep.cpp:785` dereferences
  `GetFirstPlayerController()` unguarded; also `MovieGraphSequenceDataSource.cpp:384`,
  `MovieGraphImagePassBase.cpp:197`).
- Out-of-process executor launches `{GameNameOrProjectFile} {PlayWorld} -game …` via
  `FUnrealEdMisc::GetExecutableForCommandlets()` (`MoviePipelineNewProcessExecutor.cpp:218-222`).
  [SUPERSEDED 2026-09-30 — editor route: describes the stock executor, not the Theatre child. The child is `UnrealEditor.exe` in editor mode + PIE, resolved explicitly; `GetExecutableForCommandlets()` returns `Theatre.exe` under the shell.]
- Stage = `{seq}_scene.usda` with `{seq}_scene_clips.usda` sublayered over master (value clips).
- Render process loads the **default Theatre map** (preloaded UE actors). Theatre never opens an empty level. [Q6 DEFERRED 2026-09-30 — which map is undecided; see status update.]
- All animation (cameras, GenAnim, prim anim, focus distance) is baked to USD time samples (lead-confirmed).
- Editor stage actor config (`Source/Theatre/Private/Actions/TheatreOpenUsdStage.cpp:50-52`):
  `SetMaterialPurpose("full")`, `SetPurposesToLoad(1)` = `EUsdPurpose::Proxy` (+Default implicit).

## Key decisions & rationale
- **Save-then-render, out-of-process ~~`-game`~~ [SUPERSEDED 2026-09-30 — the lead ruled "it will *have* to be the editor route."; out-of-process editor-mode child via PIE]** (lead ruling). Reproducible, crash-isolated, farm-ready.
  Cost: unsaved state isn't rendered.
- **Integrate via a custom `UMovieGraphDataSourceBase` subclass** (`MovieGraphDataTypes.h:274`, Epic's
  documented seam for non-Sequencer time sources; selected via `FMovieGraphInitConfig::DataSourceClass`,
  instantiated at `MovieGraphPipeline.cpp:119`). **No temporary `ULevelSequence`** is created or handed
  to MRQ (lead explicitly confirmed this requirement). Two-way door. [Annotation 2026-09-30 — "No LevelSequence" is a deliberate design choice, not incidental. The render invariant is now hard: the stage actor's helper LevelSequence must never be EVALUATED in the render process (its creation cannot be prevented; see time-driver line below).]
- **Custom executor required** — stock executors pass default `FMovieGraphInitConfig()`
  (`MoviePipelineInProcessExecutor.cpp:162`, `MoviePipelinePIEExecutor.cpp:335`).
- **Time driver = `AUsdStageActor::SetTime` only.** `SetTime → Refresh → AnimatePrims`
  (`USDStageActor.cpp:2829`, `:5055`) re-translates from the composed stage, so value clips resolve in
  USD. The actor's own internal `LevelSequence` (`USDStageActor.h:488`) must be detached/stopped during
  render; data source asserts `GetTime()` equals its last set time. [SUPERSEDED 2026-09-30 — "detached/stopped" is not achievable: `RegenerateLevelSequence` runs on every stage load/reload (`USDStageActor.cpp:3252`) and no property, setter or CVar gates it. Hard invariant instead: the helper sequence is never EVALUATED in the render process; the child asserts no `ALevelSequenceActor` references it and nothing is playing. Lead-verified in vanilla 5.8.3: evaluating it does not move clip-driven `cam_<scope>`, while setting the stage actor's `Time` does.]
- **Editor writes a versioned `render_manifest.json`** (`manifestVersion`, stage root, fps, per-shot
  range + camera prim path, output settings, **stage-actor settings**) — the only bridge between
  editor-world Theatre objects and the render process.
- **Stage-actor settings travel in the manifest** (`purposes`, `materialPurpose`, `renderContext`),
  copied from the live editor stage actor, never hard-coded twice. v1 = viewport parity (Proxy + `full`).
- **New `TheatreRender` module, `Type: Runtime`** [SUPERSEDED 2026-09-30 — Q5 ACCEPTED: UncookedOnly, plus a `TheatreRenderEditor` Editor module] — data source (+ executor-facing game code); depends
  only on USDStage + MRQ core. No Theatre/Python/timeline dependency.
- **`TheatreMeshTranslator` must be available at runtime** (retype or equivalent) — otherwise the render
  silently shows collision/draw-mode proxy geometry. [SUPERSEDED 2026-09-30 — Q2 ACCEPTED: requirement dropped; the translator is not shipped in the child.]
- **Camera validation:** `ActiveCamera` must resolve to a `UsdGeomCamera` in the composed stage; any
  failure refuses the whole render (never silent skip).
- **Output ~~`{shot}/render/v###/`~~ `{RootPath}/{proj}/renders/{seq}/{shot}/v###/` [SUPERSEDED 2026-09-30 — Q9 RULED, see status update and ADR 59], never overwrite.** One-way door (downstream tools will hard-code it);
  lead accepted the default. [The default was overtaken by the Q9 ruling.]
- **Dirty level → warn**; in-session edits to preloaded UE actors are not rendered until the map is saved.
- **Viewport UI never renders**: MRQ renders its own offscreen view family, and all card/mark/path
  helpers live in Editor-type modules that don't load under `-game`. [SUPERSEDED premise 2026-09-30 — editor route: those Editor modules DO load in the child; the conclusion (MRQ's own offscreen view family) still needs confirming by the S3 visual A/B.]

## Risks & open questions
- **Kill-shot assumption:** stage-in-~~`-game`~~ [SUPERSEDED 2026-09-30 — editor-mode PIE child; the spike showed it works, parity numbers still owed by S3] (stage actor on default map, ~~runtime translators~~ [stock translators register natively under `GIsEditor`], skel
  binding, value clips) comes up pixel-equivalent to the editor viewport. **Day-one spike**: render one
  clip-driven shot with a GenAnim character.
- **Object-ID naming:** MRQ grouping (`MoviePipelineObjectIdUtils.h:23`: Full/Material/Actor/
  ActorWithHierarchy/Folder). The whole stage is one `AUsdStageActor`, so `Actor` = one matte for
  everything; `Full` labels by UE component name, not prim path. May need prim-path relabelling.
- Which map the render loads: Q6 DEFERRED 2026-09-30 (see status update). Parity risk is recorded against both candidate options.
- If the default map already contains an `AUsdStageActor`, repoint it — don't spawn a second (double render).
- Does `TheatreMeshTranslator` touch editor-only APIs? (decides retype vs duplicate)
- Per-temporal-sample `AnimatePrims` cost on heavy skinned shots with motion blur — benchmark.
- ~~Which exe `-game` launches vs the Theatre.exe shell; plugin enablement parity (USD, Python not needed).~~ [SUPERSEDED 2026-09-30 — editor route: child = `UnrealEditor.exe`; open items are the plugin-set parity log (S1) and Theatre-enabled boot without port contention (S1d). "Python not needed" is unresolved: the spike used `-ExecutePythonScript` as its trigger.]
- Missing-class load warnings from Theatre editor helpers saved into the default map.
- Progress reporting + cancellation from child process to editor UI.

## Acceptance criteria
- A shot animated **only via value clips** renders with correct motion.
- Beauty + normal + depth are layers of one multi-layer EXR; Cryptomatte EXR lets Nuke pick
  `/world/{scope}/chr/<char>` by prim path.
- Rendering the same saved state twice yields bit-identical EXRs (deterministic sampling). [SUPERSEDED 2026-09-30 — Q3 AC3': pixel-identical decoded channels, headers excluded. Tolerance fallback if S6 shows GPU nondeterminism: OPEN.]
- A shot with an unresolvable `ActiveCamera` blocks the render and is named in the error.
- No temporary `ULevelSequence` asset created, saved, or handed to MRQ.
- Render geometry matches viewport — no collision/draw-mode proxies; no viewport UI, cards, marks or
  path splines in any pass.
- A prim with only `purpose = render` geometry is absent from a v1 render; changing manifest `purposes`
  makes it appear.
- Outputs land in ~~`{shot}/render/v###/`~~ `{RootPath}/{proj}/renders/{seq}/{shot}/v###/` [SUPERSEDED 2026-09-30 — Q9]; a second render creates `v###+1`.
- Editor remains interactive during render.

## Suggested next step
Orchestrator → architect: design doc + ADRs (manifest schema, module split, executor/data-source
contract, translator runtime move). Sequence the **stage-in-~~`-game`~~ [SUPERSEDED 2026-09-30: editor-mode PIE child] parity spike** before any UI work.
Disciplines: Unreal (TheatreRender module, data source, executor, timeline button, progress UI);
Python only if the editor-side save/manifest goes through `theatre_dispatch`.
