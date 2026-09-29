# ADR 58 — `render_manifest.json` schema v1 and versioning policy

**Status:** **PROPOSED — awaiting lead ratification.** One-way door: the manifest is the only contract between the
editor and the render child (brief 56, ratified), and it is what a future farm worker will parse. Once renders exist
on disk with a v1 manifest beside them, the meaning of every v1 field is frozen.
**Companion:** `57-architecture-shot-render.md` §3–§9. **Provenance:** no lead quote appears here; all field
choices are the architect's.

## Context
- The child cannot see Theatre objects (Theatre modules are `Type: Editor`, gated on `GIsEditor`,
  `ModuleDescriptor.cpp:724-731`). Everything the render needs must be in the manifest or in the saved USD layers.
- **Frame math has three incompatible rounding rules and two time bases** (doc 57 §0). A manifest that carries one
  ambiguous "range" renders the wrong frames with no error.
- The brief's stage-actor list (`purposes`, `materialPurpose`, `renderContext`) is incomplete. `AUsdStageActor` has
  further translation-affecting properties: `InitialLoadSet`, `InterpolationType`, `GeometryCacheImport`,
  `KindsToCollapse`, `NaniteTriangleThreshold`, `RootMotionHandling`, `SubdivisionLevel` (`USDStageActor.h:96-170`).
  `InterpolationType` alone changes every sub-frame motion-blur sample.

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
    "map": "/Engine/Maps/Templates/Template_Default",        // long package name
    "gameMode": "/Script/MovieRenderPipelineCore.MoviePipelineGameMode"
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

  "preset": { "id": "theatre.shot.v1", "resolution": [1920, 1080], "movie": "h264" },  // "none" | "h264" | "prores"

  "shots": [
    {
      "name": "sh010",
      "shotDir": "cor/publish/sequences/sq01/sh010",
      "clip": { "assetPath": "./sh010/clip/sq01_sh010_clip.usda", "index": 0 },
      "stageRange": { "first": 0,    "last": 119 },    // INCLUSIVE scene-stage time codes (SetTime values)
      "localRange": { "first": 1001, "last": 1120 },   // INCLUSIVE shot-local frames (file frame numbers)
      "camera": {
        "renderPrimPath": "/world/sq01/cameras/cam_sq01",        // what MRQ renders through (doc 57 §3, Q1)
        "sourceActiveCamera": "/world/sq01/cameras/camera1"      // UTheatreShots::ActiveCamera, provenance
      },
      "outputDir": "cor/publish/sequences/sq01/sh010/render/v003" // claimed per ADR 59
    }
  ]
}
```

### 3. Semantics that are frozen in v1
- **`stageRange` and `localRange` are derived from the saved `clips[clipSet]` metadata of `clipsLayer`, never from
  `UTheatreShots` fields.** `clip.index` is found by matching `assetPath`, not by list position.
  Invariant: `localRange.first - stageRange.first == localRange.last - stageRange.last`, with clip-times slope
  exactly 1. The child re-derives both and **refuses on mismatch**.
- **Ranges are inclusive** (named `first`/`last`, never `start`/`end`). The writer's rule for `last`
  (`shot_end - 1` vs `shot_end`) is **open question Q4 in doc 57 §4**. The field meaning does not depend on the
  answer. The rule the writer adopted is recorded as `"rangeRule"` in the plan and pinned before P3.2 ships.
- **`purposes` are USD tokens, not `EUsdPurpose` bitmask ints** (`UnrealUSDWrapper.h:91-97`: Default=0, Proxy=1,
  Render=2, Guide=4). *Rationale:* stable across UE versions and readable in Nuke-side tooling. v1 parity value =
  `["default","proxy"]`, i.e. `SetPurposesToLoad(1)` (`TheatreOpenUsdStage.cpp:52`). AC7 is exercised by editing only
  this field.
- `camera.renderPrimPath` must resolve to `UsdGeomCamera` on the composed scene stage. Otherwise refuse, naming
  the shot.
- `outputDir` must lie under `{shotDir}/render/` and match `v\d{3,}`. Otherwise refuse.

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
- Adding any output-affecting knob later (e.g. per-shot resolution) is a v2 bump. That is intended.
- The writer must read clip metadata with pxr, so `TheatreRender/Private` is RTTI-enabled like
  `TheatreMeshTranslator.Build.cs:12-17`.
- If Q1 resolves to "render `ActiveCamera` directly", `renderPrimPath` simply carries that path. No schema change.
