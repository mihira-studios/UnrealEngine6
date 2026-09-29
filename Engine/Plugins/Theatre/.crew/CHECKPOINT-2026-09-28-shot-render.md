# CHECKPOINT 2026-09-28 — Theatre Shot Render (planning only)

**State: PLANNED, NOT BUILT.** Lead instruction: "DO NOT BUILD ANYTHING YET". No source, Build.cs,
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
