# ADR 58 — `render_manifest.json` schema v1 and versioning policy

**Status:** ~~**PROPOSED — awaiting lead ratification.**~~ **RATIFIED (lead, 2026-10-01): "adrs stand ratified".**
The ratified text includes everything added on 2026-10-01 below (`world.*` semantics, `preset.motionBlur`,
`preset.toneCurve`, the EXR conventions, the child-constants list). One-way door: the manifest is the only contract
between the editor and the render child (brief 56, ratified), and it is what a future farm worker will parse. Once
renders exist on disk with a v1 manifest beside them, the meaning of every v1 field is frozen.
**Companion:** `57-architecture-shot-render.md` §3–§9. **Provenance:** all field
choices are the architect's, except where a lead ruling is quoted inline (Q4 n+1, sub-frame times, Q8', and the
2026-10-01 rulings below). ~~Status remains PROPOSED after the 2026-09-30 fold-in.~~ Later 2026-09-30: Q8' (lead: "ok, do
this, but see if you can make this configurable; pretty sure this is not a one way gate") added `shots[].output`.

**2026-10-14 — manifestVersion 2 (user request, needs the lead's sign-off):** adds `preset.imageFormat` (`exr` | `png`), chosen from a menu on the timeline Render button. `exr` is the v1 behaviour. `png` writes every layer of each frame as its own PNG sequence under `{outputDir}/png/{layer}/{seq}_{shot}_v###_{layer}.{frame}.png` (beauty sRGB 8-bit, depth 16-bit grey scaled over the shot with near/far in `png/depth/depth_range.json`, normal 8-bit, tag mattes 8-bit RGBA straight alpha in the palette colour); the EXRs are an intermediate and are deleted. The reader reads version 2 only (nothing re-reads a finished render's manifest).

**2026-10-01 fold-in (before ratification, same day).** Fields and conventions added, all inside v1 because no
production render with a v1 manifest exists yet (the spike's output under `Saved/SpikeOut*` is not a `v###` render):
- `world.map` is now the **resolved render level** (Q6, RULED), and `world.gameMode` is the mandatory **no-pawn** game
  mode (§3).
- `preset.motionBlur` (configurable, default off) and `preset.toneCurve` (scene-linear, RULED).
- `preset.beautyLayerName` and `preset.depthChannels` (EXR conventions, RULED; mechanism built and verified in the spike, 2026-10-01).
- A list of **child constants that are deliberately NOT manifest fields** (§3), including the priming frames.

## Context
- ~~The child cannot see Theatre objects (Theatre modules are `Type: Editor`, gated on `GIsEditor`,
  `ModuleDescriptor.cpp:724-731`).~~ [SUPERSEDED 2026-09-30 — child route RULED editor mode + PIE (doc 57); Theatre
  modules DO load in the child.] The decision still holds on a different ground: the child is a separate process
  and cannot see the lead's LIVE editor state (unsaved layers, UTheatreShots, selection). Everything the render needs
  must be in the manifest or in the saved USD layers; the child must not read Theatre settings/state as a side channel.
- **Frame math has three incompatible rounding rules and two time bases** (doc 57 §0). A manifest that carries one
  ambiguous "range" renders the wrong frames with no error.
- The brief's stage-actor list (`purposes`, `materialPurpose`, `renderContext`) is incomplete. `AUsdStageActor` has
  further translation-affecting properties: `InitialLoadSet`, `InterpolationType`, `GeometryCacheImport`,
  `KindsToCollapse`, `NaniteTriangleThreshold`, `RootMotionHandling`, `SubdivisionLevel` (`USDStageActor.h:96-170`).
  `InterpolationType` alone changes every sub-frame motion-blur sample. [Annotation 2026-09-30 — that rationale no
  longer applies to v1 sampling: temporal sample count is 1 and only integer frame times reach `SetTime` (lead: "i
  don't think we're ever recording those, so i think we're good."). The field stays in the schema for strictness.]

## Decision

### 1. Versioning policy
- `manifestVersion`: integer. v1 = this document.
- **Readers are strict.** An unknown `manifestVersion`, an unknown field at any depth, a missing required field, or a
  wrong type → refuse with exit code 2 and a message naming the JSON path. *Rationale:* a reader that silently ignores
  an output-affecting field it does not understand is exactly the failure this pipeline exists to prevent. The cost
  is that older workers refuse newer manifests, which is the correct behaviour.
- **Any** added, removed or re-meant field increments `manifestVersion`. Writers emit exactly one version. Readers
  may support several, each explicitly.
- `writer.*` and `renderId` are provenance and are excluded from "same inputs" comparison (doc 57 §9).

### 2. Schema (v1)
All paths are forward-slash strings **relative to `project.rootPath`** unless the field says otherwise. All frame
values are integers.

```jsonc
{
  "manifestVersion": 1,
  "renderId": "7c0e…",                        // GUID; provenance only
  "writer": { "tool": "Theatre", "pluginVersion": "1.0", "engineBuild": "5.8.2-…", "writtenUtc": "2026-09-28T10:00:00Z" },

  "project": {
    "rootPath": "C:/projects/cor",            // ABSOLUTE; the only machine-specific value (farm remaps this one)
    "proj": "cor",
    "scope": "sq01"
  },

  "world": {
    // [2026-10-01, Q6 RULED] the RESOLVED UTheatreRenderSettings::RenderLevel: a TEMPLATE long package name. The child
    // creates an UNSAVED level from it (NewMapFromTemplate(path, false)); it never opens or saves this path as a map.
    "map": "/Engine/Maps/Templates/Template_Default",
    // [2026-10-01] MANDATORY no-pawn game mode (null DefaultPawn/Spectator/HUD). The class path below is illustrative:
    // the spike class is ATheatreRenderSpikeGameMode; the production class name is an implementation detail.
    // ~~"/Script/MovieRenderPipelineCore.MoviePipelineGameMode"~~ (MRQ's own mode only HIDES the pawn)
    "gameMode": "/Script/TheatreRender.TheatreRenderGameMode"
  },

  "stage": {
    "rootLayer": "cor/publish/sequences/sq01/sq01_scene.usda",
    "clipsLayer": "cor/publish/sequences/sq01/sq01_scene_clips.usda",
    "clipSet": "set1",
    "clipPrimPath": "/world",
    "timeCodesPerSecond": 24,
    "framesPerSecond": 24,
    "savedLayers": ["cor/publish/sequences/sq01/master/sq01_master.usda"]   // layers V4 saved; informational
  },

  "stageActor": {                              // copied from the live editor AUsdStageActor, never re-derived
    "purposes": ["default", "proxy"],          // USD purpose tokens; "default" always present
    "materialPurpose": "full",                 // token; "" = allPurpose
    "renderContext": "",                       // "" = universal
    "initialLoadSet": "loadAll",               // loadAll | loadNone
    "interpolationType": "linear",             // linear | held
    "kindsToCollapse": ["component"],          // USD kind tokens
    "naniteTriangleThreshold": 2147483647,
    "subdivisionLevel": 0,
    "geometryCacheImport": "never",            // enum token
    "rootMotionHandling": "noAdditionalRootMotion"
  },

  // [2026-09-30, Q8' RULED] resolution moved out of the preset: it is now resolved PER SHOT (see shots[].output).
  "preset": {
    "id": "theatre.shot.v1",
    "movie": "h264",                           // "none" | "h264" | "prores"   (was: "resolution": [1920, 1080])
    "motionBlur": false,                       // [2026-10-01, RULED "configurable please"] engine velocity blur only; default off
    "toneCurve": "disabled",                   // [2026-10-01, RULED "4. make it scene linear"] v1 accepts only "disabled"
    "beautyLayerName": "beauty",               // [2026-10-01, RULED "5. yes and yes"] EXR part name; NOT "FinalImage"
    "depthChannels": "Z"                       // [2026-10-01, RULED "5. yes and yes"] one float32 channel; NOT RGBA
  },

  "shots": [
    {
      "name": "sh010",
      "shotDir": "cor/publish/sequences/sq01/sh010",
      "clip": { "assetPath": "./sh010/clip/sq01_sh010_clip.usda", "index": 0 },
      // Ranges follow the n+1 ruling (Q4): a 5 s shot at 24 fps is 121 frames. The values below are the
      // range of cor sc_01 sh001 (stage 0..360 = 361 frames); shot/sequence names in this example are illustrative.
      "stageRange": { "first": 0,    "last": 360 },    // INCLUSIVE scene-stage time codes (SetTime values)
      "localRange": { "first": 1001, "last": 1361 },   // INCLUSIVE shot-local frames (file frame numbers)
      "camera": {
        "renderPrimPath": "/world/sq01/cameras/cam_sq01",        // what MRQ renders through (doc 57 §3, Q1)
        "sourceActiveCamera": "/world/sq01/cameras/camera1"      // UTheatreShots::ActiveCamera, provenance
      },
      "outputDir": "cor/renders/sq01/sh010/v003", // claimed per ADR 59 (Q9 RULED 2026-09-30; was cor/publish/sequences/sq01/sh010/render/v003)
      "output": {                                 // Q8' RULED 2026-09-30: the RESOLVED size for this shot + provenance
        "resolution": { "width": 1920, "height": 804 },          // what the child renders; positive integers
        "resolutionPolicy": {                                    // provenance of the above; the child never reads UTheatreRenderSettings
          "mode": "fitWidth",                                    // fitWidth | fitHeight | explicit
          "anchor": 1920,                                        // recorded verbatim from settings (unused by "explicit")
          "roundToEven": true,
          "filmbackAspect": 2.391                                // width/height = hAp/vAp = 24.89/10.41
        }
      }
    }
  ]
}
```

### 3. Semantics that are frozen in v1
- **`stageRange` and `localRange` are derived from the saved `clips[clipSet]` metadata of `clipsLayer`, never from
  `UTheatreShots` fields.** `clip.index` is found by matching `assetPath`, not by list position.
  Invariant: `localRange.first - stageRange.first == localRange.last - stageRange.last`, with clip-times slope
  exactly 1. The child re-derives both and **refuses on mismatch**.
- **Ranges are inclusive** (named `first`/`last`, never `start`/`end`).
  ~~The writer's rule for `last` (`shot_end - 1` vs `shot_end`) is open question Q4 in doc 57 §4. The rule the writer
  adopted is recorded as `"rangeRule"` in the plan and pinned before P3.2 ships.~~
  [SUPERSEDED 2026-09-30 — Q4 RULED n+1 (lead: "we can easily roll with the n+1 thing, and if can always roll it back
  in case its wrong.").] `last` = the clip's authored end. There is **no render-side range rule**; the render reads
  the windows from scene_clips. A 5 s shot is 121 frames (local 1001..1121). The `rangeRule` plan record is dropped.
  - **MRQ ranges are half-open** (`MovieGraphCoreTimeStep.cpp:369`). The data source converts the inclusive manifest
    range to `TotalOutputRangeRoot = [first, last+1)`. The +1 happens in the data source only; the manifest keeps
    inclusive `first/last`.
  - **Rollback.** Changing to `1001+n-1` later is a data change (regenerate clips), not a render code change. Renders
    already made under n+1 persist in never-overwritten `v###` folders (ADR 59).
- **`purposes` are USD tokens, not `EUsdPurpose` bitmask ints** (`UnrealUSDWrapper.h:91-97`: Default=0, Proxy=1,
  Render=2, Guide=4). *Rationale:* stable across UE versions and readable in Nuke-side tooling. v1 parity value =
  `["default","proxy"]`, i.e. `SetPurposesToLoad(1)` (`TheatreOpenUsdStage.cpp:52`). AC7 is exercised by editing only
  this field.
- `camera.renderPrimPath` must resolve to `UsdGeomCamera` on the composed scene stage. Otherwise refuse, naming
  the shot.
- ~~`outputDir` must lie under `{shotDir}/render/` and match `v\d{3,}`. Otherwise refuse.~~
  [SUPERSEDED 2026-09-30 — Q9 RULED, see ADR 59.] `outputDir` must be exactly `{proj}/renders/{seq}/{shot}/v\d{3,}`
  (i.e. under `{RootPath}/{proj}/renders/{seq}/{shot}/`, NOT under `publish/` or `shotDir`). Otherwise refuse.

- **Resolution is resolved by the writer, per shot, and carried as data (Q8' RULED 2026-09-30; lead: "ok, do this, but
  see if you can make this configurable; pretty sure this is not a one way gate").** `shots[].output.resolution
  {width, height}` is the size the child renders. `shots[].output.resolutionPolicy {mode, anchor, roundToEven,
  filmbackAspect}` is provenance only. **The child never reads `UTheatreRenderSettings`** (manifest-as-sole-input).
  Because policy lives in editor settings and the manifest carries only the resolved result, changing the policy
  (modes, defaults, rounding) needs no schema change; that is why this is a two-way door. `filmbackAspect` is the
  width/height ratio `hAp/vAp` of the render camera at the shot's first frame (2.391 for cor sc_01). The child
  validates `width` and `height` as **positive integers, and even when `roundToEven` is true**, and refuses otherwise
  (exit code 2, JSON path named). It does not recompute the size from the aspect. `roundToEven` is an addition to the
  four-field list in the ruling's design (`mode`, `anchor`, `filmbackAspect`): without it the child cannot know
  whether evenness was requested. `preset.resolution` (the old fixed `[1920, 1080]`) is removed. Preflight rules that
  produce these values (time-varying aperture refuses, unauthored filmback falls back to 16:9 with a warning) are
  doc 57 V14.
  **Proven 2026-10-01 (S5):** `FitWidth`, anchor 1920, filmback 24.89 x 10.41 mm rendered at **1920x804** with no bands
  (`render_result.json` status `complete`).

- **Render level (`world.map`), Q6 RULED 2026-10-01.** Lead: "3. make that configurable in the DefaultTheatre.ini, with
  the default being set to the Template_Default map".
  - The editor reads `UTheatreRenderSettings::RenderLevel` and writes the resolved value into `world.map`. Default
    `/Engine/Maps/Templates/Template_Default`. **The child still never reads `UTheatreRenderSettings`**: the value
    reaches it only through the manifest, so manifest-as-sole-input holds.
  - The setting lives on `UTheatreRenderSettings`, declared `UCLASS(Config=Theatre, DefaultConfig)` in the **`TheatreRender`
    module** (plan 61 P1.2/P1.6), so the file is `DefaultTheatre.ini`, section `[/Script/TheatreRender.TheatreRenderSettings]`,
    key `RenderLevel=/Engine/Maps/Templates/Template_Default` (also the code default when the key is absent).
    ~~`Config=Editor`~~ and ~~the `TheatreRenderEditor` module~~ in the Q8' text above and in doc 57 / plan 61 P1.6 are
    superseded: a `UCLASS` has one config category, and the same class holds the resolution policy
    (`ResolutionMode` / `ResolutionAnchor` / `ExplicitResolution` / `bRoundToEven`), `RenderLevel` and `bMotionBlur`
    (default false). (An earlier relay of this ruling named a `[/Script/Theatre...]` section; that is wrong and is
    superseded by this text.)
  - `world.map` is a **template**. The child creates an UNSAVED level from it with
    `UEditorLoadingAndSavingUtils::NewMapFromTemplate(path, false)`. It must NOT use `ULevelEditorSubsystem::NewLevelFromTemplate`,
    which always saves (`LevelEditorSubsystem.cpp:528-533`) and so would write a package the user never asked for.
  - **Verified 2026-10-01** (spike shot 843-963, cor settings): the child logs `render level
    '/Engine/Maps/Templates/Template_Default' (from DefaultTheatre.ini)`; the key is read from section
    `[/Script/TheatreRender.TheatreRenderSettings]` `RenderLevel` in the Theatre config branch.
  - Parity note: the other Template_Default actors (`Floor`, `PlayerStart`, sky/fog/lighting) exist in the child. They match
    the lead's blank-shell default map, so parity holds for the default value. A non-default `RenderLevel` carries
    its own parity risk, which the setting's owner accepts by changing it.
- **Game mode (`world.gameMode`) is MANDATORY no-pawn (2026-10-01).** PIE's default game mode spawns `ADefaultPawn` (a
  35 cm sphere) at the template's `PlayerStart` (the "stray sphere"). MRQ's own `AMoviePipelineGameMode` only hides the
  pawn. On the real project it is worse: cor's `GlobalDefaultGameMode` is `BP_ThirdPersonGameMode`, which would spawn a
  third-person CHARACTER. The child passes the no-pawn mode as `FRequestPlaySessionParams::GameModeOverride`
  (`DefaultPawnClass` / `SpectatorClass` / `HUDClass` = null). The reader refuses a manifest whose `gameMode` is empty.
- **`preset.motionBlur` (2026-10-01, RULED).** Lead: "configurable please". Source: `UTheatreRenderSettings::bMotionBlur`,
  **default off**; the resolved value is written here (the earlier "ADR 58 field to add" is this field).
  - `false`: the child sets `r.MotionBlurQuality 0` at `SetByCode` priority (beats the scalability value, 4 in cor)
    and restores it after the run. Verified in the spike log: `Motion blur: OFF (r.MotionBlurQuality 4 -> 0)`.
  - `true`: the project's value is left alone.
  - This is **engine velocity blur only**. It does not change the sub-frame constraint: temporal sample count stays 1
    and only integer frame times reach `AUsdStageActor::SetTime` (lead: "i don't think we're ever recording those, so i
    think we're good."). Evidence for why it matters: with the cor settings, characters rendered soft; lead: "imo that's
    the motion blur", confirmed by `r.MotionBlurQuality=0` giving a sharp frame 450.
- **`preset.toneCurve` (2026-10-01, RULED).** Lead: "4. make it scene linear". The deferred pass's tone curve is disabled
  (`bDisableToneCurve` on `UMovieGraphDeferredRenderPassNode`, with `bOverride_bDisableToneCurve`), so beauty is
  **scene-linear**. v1 accepts only `"disabled"`.
  - **CONFIRMED by data (2026-10-01, spike shot 843-963, cor settings):** beauty max is **2.6**, and **13-31% of pixels per
    channel exceed 1.0**; the old display-referred output peaked at 0.77.
  - **Viewing consequence (now measured, not guessed).** The 2026-10-01 DJV 2.0.8 setting (OCIO on, input Linear Rec.709
    (sRGB), display sRGB, view "Video (colorimetric)") suited the OLD output and is now **WRONG for beauty**: the values
    above 1.0 need a tone-mapping view, e.g. ACES 2.0 SDR 100 nits Rec.709 in the built-in cg-config. That view is the main
    agent's guidance, not a lead ruling; it has not been recorded as visually confirmed by the lead. Depth and normal: Raw.
  - Tolerances measured on the old output (plan 61 Q3) must be re-measured on scene-linear values.
- **EXR conventions (2026-10-01, RULED "5. yes and yes").**
  - (a) The beauty part is named `beauty`, not `FinalImage` (what the S5 EXR carried).
  - (b) Depth is ONE float32 channel, `Z`, not RGBA (S5 wrote 4 float channels, about 3x the depth bytes).
  - **Mechanism: the main agent's decision, NOT a lead ruling.** MRQ exposes no setting to rename the beauty part or to
    reduce depth to one channel. The only `LayerNameOverride` setter is the burn-in widget node
    (`MovieGraphWidgetRendererBaseNode.cpp:266`), and the EXR writer writes every channel the pass provides
    (`MoviePipelineEXROutput.cpp:507-517`). So the child runs a **post-render EXR rewrite per frame** using UE's bundled
    OpenEXR: part 0 `FinalImage` becomes `beauty`, its channels renamed `beauty.R/G/B/A`; the `depth` part becomes a single
    float32 channel `depth.Z` taken from `depth.R`; `normal` is unchanged; compression and metadata are preserved.
    **BUILT and VERIFIED 2026-10-01** (spike shot 843-963, cor settings): the EXR header reads part `beauty`
    (`beauty.R/G/B/A`, half), part `depth` (single float32 channel `depth.Z`) and part `normal` (float32 RGBA), ZIP,
    multi-part, 1920x804. The rewrite runs in parallel across frames: 121 frames in 4.5 s (about 37 ms/frame, against
    540 ms/frame single-threaded). **Any rewrite failure fails the run** via `render_result.json`.
  - **Compatibility consequence (recorded, not resolved):** after the rewrite the file has no unnamed primary RGBA layer,
    which MRQ keeps for reader compatibility (`MovieGraphImageSequenceOutputNode.cpp:910-912`). A Nuke Read therefore
    defaults to the first layer, or the artist picks `beauty`.
  - The fields `preset.beautyLayerName` and `preset.depthChannels` record the result. They are fixed by `theatre.shot.v1`: the
    v1 reader refuses any other value, so they are self-description for a farm worker or Nuke-side tool, not knobs.
    File-level conventions (multi-part, compression, normal layout) and the rewrite's interaction with the
    never-overwrite rule are in ADR 59.
- **Child constants that are NOT manifest fields.** They are fixed by `preset.id` and recorded in the child's
  `render_result.json`, not in the manifest:
  - **Priming frames: 2**, plus a shader-compile flush on every priming OUTPUT frame (`FlushRenderingCommands()` then
    `GShaderCompilingManager->FinishAllCompilation()`). Evidence (2026-10-01): output frames 1 and 2 of every shot carried
    a beauty-plus-vignette fallback in the `depth`/`normal` parts, because MRQ sets up its buffer-visualization dump only on
    output frames (`MovieGraphDeferredPass.cpp:663-713`) and the default post-process material was still compiling. Priming
    alone did not fix it (it is time-based async compilation, not a frame count); the flush did.
    Lead: "go ahead and prime the frames". Nothing found that makes this manifest-worthy; if a future preset changes the
    count it is a new `preset.id`.
  - `NumWarmUpFrames` 32 and first-frame emulation ON (doc 57 §8).
  - The USD "Save Layers" dialog guard: the child forces `UUsdProjectSettings::ShowSaveLayersDialogWhenClosing` and
    `...WhenSaving` to `NeverSave` in memory for the whole run (no `SaveConfig`) and restores them on exit.
- **Output frame check.** The data source's hard failure on a non-integer OUTPUT time uses
  `GetOwningGraph()->GetTimeStepInstance()->GetCalculatedTimeData().bDiscardOutput` together with
  `TemporalSampleCount == 1`, not a comparison against `ShotInfo.CurrentTimeInRoot` (research Q5: that is the shot cursor,
  not the sample's eval time). Proven in S5/S7: exactly 1 snap per shot (the discarded emulation sample) and no
  output-frame failure.

### 4. Where it lives
- Written by `TheatreRenderEditor` into the claimed `outputDir` of **each** shot. It is byte-identical across shots
  of one render.
- Its absolute path is passed to the child as `-TheatreRenderManifest=`.
- The USTRUCTs, serializer and validator live in `TheatreRender` (Public, pxr-free), so writer and reader share one
  implementation.

## Options considered
| Option | Rejected because |
|---|---|
| Single `frameRange` field | Ambiguous time base; this is the silent-wrong case. |
| Lenient reader (ignore unknown fields) | Silently drops output-affecting settings on version skew. |
| `EUsdPurpose` int bitmask | Couples the file to a UE enum's numeric values. |
| Absolute paths everywhere | Not farm-remappable; leaks machine layout into every field. |
| Recompute ranges from `ShotDuration` | Three rounding rules in source disagree (doc 57 §0). |

## Consequences
- Adding any output-affecting knob later is a v2 bump. That is intended. ~~(e.g. per-shot resolution)~~ [Per-shot
  resolution was folded into v1 on 2026-09-30 (Q8'); this ADR is still PROPOSED and no v1 render exists on disk, so
  no bump is needed.]
- **Rejected alternative (Q8'):** turn CineCamera constrain-aspect off and render a fixed 16:9. UE would fill the
  frame by extending the vertical FOV beyond the filmback, showing content outside the composed frame with no
  error. Constrain-aspect stays ON in every mode: a no-op when aspects match, a visible letterbox rather than silent
  reframing when they do not (`Explicit` mode with a mismatched aspect).
- **2026-10-01 consequences.**
  - `preset.motionBlur` is the one per-render, user-facing knob that changes pixels. Two renders of the same shot with
    different values are different renders; "same inputs" comparison (doc 57 §9) includes it.
  - `preset.toneCurve = "disabled"` changes how every downstream viewer must be set up (see the viewing consequence in §3).
  - Because `world.map` is a template path and `gameMode` is mandatory, a manifest cannot silently fall back to the
    project's default map or game mode.
  - The EXR post-render rewrite is child-side work the manifest only describes; if it is dropped or changed, the
    `preset.beautyLayerName` / `preset.depthChannels` values stop being true and the preset id must change.
- The writer must read clip metadata with pxr, so `TheatreRender/Private` is RTTI-enabled like
  `TheatreMeshTranslator.Build.cs:12-17`.
- If Q1 resolves to "render `ActiveCamera` directly", `renderPrimPath` simply carries that path. No schema change.
  [Annotation 2026-09-30 — Q1 ACCEPTED as `cam_<scope>`; `renderPrimPath` carries it and `sourceActiveCamera` is provenance.]
