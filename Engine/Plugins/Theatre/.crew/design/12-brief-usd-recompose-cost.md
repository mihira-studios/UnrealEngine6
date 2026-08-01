# Brief: USD re-composition cost — stage rebuild on layer-stack mutation

> ## RESOLVED 2026-07-31 — see `project_theatre_usd_recompose_collapse_memo` in the session memory
> ## dir for the durable record.
>
> **Root cause:** 26 asset-COLLAPSE ROOTS re-converting 190 static child Gprims. UE collapses static
> subtrees into one asset at the Xform above them, so no per-Mesh translator is created for the
> children — which is why the recovered `TheatreMeshTranslator` (registered for the `Mesh` schema) saw
> only 59 skinned prims and appeared to fail. Confirmed by two independent instruments agreeing on 26
> (plugin log + Insights `ConvertGeomMeshSubtree` count).
>
> **Fix:** `FTheatreGeomXformableTranslator` memoizes at the collapse root, keyed on subtree source
> identity. **Enter 47,742ms -> 12,557ms. Exit 44,614ms -> 949ms.** 26 roots collapse to 13 unique
> keys (11 `bantrc` trees share one). Visually verified clean.
>
> **Every direction in the body below was wrong**, including both of the author's. Directions 1 and 2
> are refuted with evidence in the memory note; do not retry them. Left intact as a record of the
> reasoning.

Status: **ideation complete, awaiting measurement spike**. Produced 2026-07-30 via a deliberately
fresh investigation (prior notes/docs on this topic were intentionally not consulted, at the user's
request, to avoid anchoring).

## Problem

Every Theatre operation that inserts a sublayer into `sc01_scene.usda`'s layer stack — notably
Enter/Exit Shot Design — costs approximately as much wall-clock as the **cold first stage open**,
despite adding only kilobytes of transform overs or clip metadata. Artists watch a full load
repeatedly during normal iteration.

**Diagnosed cause — it is NOT USD re-composition or payload re-reading.** Evidence, from
`Engine/Plugins/Importers/USDImporter/Source/USDStage/Private/USDStageActor.cpp`:

| Site | What happens |
|---|---|
| `OnUsdObjectsChanged` (~1304) | accumulates `ResyncChanges`, drained by `HandleAccumulatedNotices` |
| `RebuildCacheForSubtrees` (~1780) | info cache rebuilt for each resync path. **ERRATUM: the function itself is NOT in this file** - it lives in `Engine/Plugins/Runtime/USDCore/Source/USDUtilities/Private/Objects/USDInfoCache.cpp:2447`. See the floor below. |
| `RecursiveCollectPrimsToUpdate` (~1797) | expands each resync path to **all descendants** |
| `UnloadAssets(path, bForEntireSubtree=true)` (~1826) | **discards every translated UE asset** in the subtree. This is the `"Cleaning up old assets"` slow task users see |
| `LoadAssets` (~4979) | regenerates them — Nanite build, texture compression, materials |

A root-layer-stack mutation produces a USD resync at `/`, so the above runs over the entire stage.
**Cost is proportional to the stage, not to the diff.**

Confirmed by user A/B test: an attribute edit into an **already-present** sublayer is fast; inserting
a **new** sublayer is slow. Same files, same payloads, same geometry.

## MEASURED RESULTS (2026-07-30, Unreal Insights + harness log on a real bb3 sq01 shot)

**The spike is complete. Direction 2 is the answer; directions 1 and 3's premises are settled.**

Harness (`Theatre.MeasureRecompose`), notice drain in ms:

| Operation | Python authoring | Notice drain | Total |
|---|---|---|---|
| EnterShotDesign | 60 | **49,061** | 49,121 |
| ExitShotDesign | 34 | **44,273** | 44,307 |
| SetPrimTransform (real edit, verified `returned: 'true'`) | 17 | **0.60** | 17.3 |

Roughly **80,000x**. The A/B in this brief is confirmed quantitatively.

GameThread nesting for the Enter drain:

```
AUsdStageActor::HandleAccumulatedNotices              49.0s
└─ RegeneratingAssets                                47.3s   <- 96%
   └─ AUsdStageActor::LoadAssets                     47.3s
      └─ AUsdStageActor::CreateAssetsForPrims        47.0s
         └─ FUsdSchemaTranslationContext::CompleteTasks  47.0s (43.6s EXCLUSIVE - blocked, waiting)
```

Top exclusive timers (all-thread aggregate CPU, NOT wall-clock):

| Timer | Count | Excl |
|---|---|---|
| `UsdToUnreal::ConvertMeshData` | **97** | **7m 11s** |
| `FUsdSchemaTranslationContext::CompleteTasks` | 1 | 43.6s |
| `FWindowsPlatformFile_IterateDirectoryCommon_WithCallback` | 22,153 | 25.9s |
| `CreateStaticMesh::HashingMeshDescription` | 24 | 2.8s |

### What this settles

1. **The cost is re-translating EVERY MESH.** 97 `ConvertMeshData` calls for a change that added only a
   sublayer. The game thread blocks 43.6s in `CompleteTasks` while workers convert.
2. **Direction 1 (asset cache) is DEAD, now empirically.** Hashing is 2.8s; conversion is the cost, and
   conversion runs *before* the hash exists. A 100%-hit cache would still pay the whole conversion. The
   three `Discarding old hash` warnings are a real oddity but NOT the cost - do not chase them.
3. **The "whole-stage floor" fear was WRONG.** Everything outside `RegeneratingAssets` is ~1.7s total,
   including the 1.4s ensure - so the info-cache tail is ~0.3s. Direction 2 is NOT capped. Both the
   author of this brief and the spike orchestrator over-weighted a path read but never measured.
4. **Direction 2 is the only lever that touches the 47s.** Since the cost is "re-translate everything",
   the only fix is to not trigger re-translation.

### Two side findings, each worth its own ticket

- **22,153 directory enumerations costing 25.9s.** Not mesh work. Smells like repeated asset-registry or
  USD asset-resolution scanning. May or may not be part of this problem.
- **A failed ensure costs ~1.4s per re-compose.** `Ensure condition failed: ParentNode` in
  `FUsdLevelSequenceHelperImpl::CreateSequenceAndParentsRecursively` (via `AddSkeletalTracks` <-
  `AddPrim` <- `ExpandPrim` <- `UpdatePrim` <- `HandleAccumulatedNotices`), plus
  `Failed to find LevelSequence '/Engine/Transient.sq01_scene_manifest_0' in SequenceHierarchyCache`.
  A broken invariant on the value-clip manifest path; `FDebug::EnsureFailed` = 1.36s, mostly crash-report
  submission.

### Measurement notes for whoever repeats this

- `-trace=cpu,bookmark` alone traces **to memory** and writes NO file. A destination is required:
  `-tracefile=<path>` or `-tracehost=localhost` (`TraceAuxiliary.cpp:1966`).
- Headless `TimingInsights.Export*` via `-ExecOnAnalysisCompleteCmd` did **not** work under `-NoUI`;
  the handler appears to require the session viewer. The GUI was used instead.
- The Theatre Log window needed both a `Cmd` console executor (this shell skips `EditorInit`, which is
  where UnrealEd registers it) and `[OutputLog] PreferredCommandExecutor=Cmd`.

## EARLIER FINDINGS (2026-07-30, from engine source reading - superseded in part by the above)

Three corrections to this brief. All three were verified by reading the engine source directly, not
taken on a subagent's report.

**1. Direction 1 (persistent asset cache) is DEAD.** Not for the feared reason (hash instability -
hashes are in fact stable; `bShareAssetsForIdenticalPrims` defaults true and the key is purely
content-addressed). It dies because **the expensive work happens before the hash exists**. In
`USDGeomMeshTranslator.cpp` the *first* task in the chain is "Create mesh descriptions" (~1800) - the
full USD geometry read and MeshDescription construction - and the cache-hit early-out `return bIsNew`
(~1770) sits in a *later* task that only skips the build tail. **A 100%-hit cache cannot elide the
conversion.** The "unclaimed ground / safest option" framing above was wrong on both counts.

**2. There is a WHOLE-STAGE FLOOR that no Theatre-side fix can remove.**
`FUsdInfoCache::RebuildCacheForSubtrees` (`USDInfoCache.cpp:2447`) does its scoped work
(`CleanUpInfoMapSubtree` / `RepopulateInfoMapSubtree` over `ProcessedRootPaths`) and then falls
through **unconditionally** to a block that restarts from `PseudoRootIndex = 0`:
`RecursivePropagateVertexAndMaterialSlotCounts`, `UpdateInfoForPointInstancers`,
`CheckForGeometryCache`, `RecursiveQueryCollapsesChildren`, `RegisterInstanceableAuxPrims`,
`RecursiveCollectMaterialSlotCounts`. Per-Gprim vertex counts and stage-wide material-binding
resolution, **however narrow the resync was**. Asset-cache-immune, resync-scope-immune, engine-side.

**3. CRITICAL REFINEMENT to (2) - the floor is gated on RESYNC, not on change.** `AUsdStageActor`
calls the above under `if (UsdInfoCache && bHasResync)`. An **info-only** change (a plain attribute
value edit) never reaches it. This is very likely why transform edits into an existing sublayer are
fast, and it sharpens the target: **direction 2 must aim for "produces no resync at all", not merely
"produces a narrow resync".** A narrow resync still pays the whole-stage floor. Whether clip
metadata edits resync is now the pivotal unknown.

Net: direction 2 is the only survivor, and it is only worth doing if it can reach the info-only
regime. Direction 3's viability is still unknown (needs a public targeted-update API on
`AUsdStageActor`; if `UpdatePrim`/`ExpandPrim` are private it is unbuildable without engine edits).

## Goals

- Layer-stack operations (mode switch, shot edits, clip registration) stop rebuilding geometry that
  has not changed.
- A captured baseline: per-phase timings for cold open vs re-compose, so any win is measured, not
  asserted.
- Correctness preserved — no scene state that silently diverges from the composed USD.

## Non-goals (explicitly out of scope)

- Speeding up the **cold first open**. That cost is accepted as legitimate.
- Changing the sequence layer layout contract (scene / clips / master / lay split, skel-binding
  responsibility split).
- Content-inspection heuristics that guess what a layer changed by diffing USD. Rejected — see
  decisions.
- Engine-file edits to `USDStageActor.cpp`, **including for diagnostics**.

## Users & key scenarios

Layout and animation artists in Theatre.exe. Core flows: Set <-> Shot Design switching, per-shot
transform edits, registering/updating value clips, adding assets mid-session.

## Constraints

- **Write surface is closed**: only Theatre's Python atomics write into lay/edits layers, today and
  after Houdini/Maya agents land (they will use the same atomics). Load-bearing for any
  intent-declaring design.
- `sc01_scene.usda` is the UE stage's **root layer**; `sc01_master.usda` is its bottom sublayer.
  Inserts go above master, i.e. into the **root** layer stack.
- USD resyncs `/` on any root-layer-stack mutation. Non-negotiable, upstream semantics — the resync
  is unavoidable, not mistargeted.
- No engine-file edits — they are reverted by resyncs (demonstrated 2026-07-30 by the XInputDevice
  gamepad regression, where an engine `.uplugin` edit was silently lost).
- Theatre already owns the sole USD-notice listener (`TheatreUsdOutlinerViewModels`), so notice-side
  instrumentation is free and plugin-local.

## Key decisions & rationale

- **Reframed from a USD-composition problem to a UE asset-lifetime problem.** Two-way door — revisit
  immediately if measurement contradicts it.
- **Rejected: naive "gate geometry re-translation".** One-way-ish door with a silent-failure mode.
  `load_skel_anim_to_layer` writes a *payload arc* into exactly the layers such a gate would classify
  as trivial, so characters could render at rest pose with no error surfaced anywhere. Also breaks
  `add_asset`, variant switches, and material/texture changes. The user asked for this directly; it
  was argued down on the basis of the skel-payload case, and the risk is recorded here should it be
  revisited.
- **Measure before choosing a direction.** The engine already carries the needed trace scopes
  (`RebuildCacheForSubtrees`, `CleaningUpAssets`, `CleaningUpComponents`, `LoadAssets`,
  `AnimatePrims`), so Unreal Insights yields per-phase cost with zero code change.
- **Three candidate directions, to be selected BY the measurement:**
  1. **Persistent hash-keyed asset cache.** Composition stays fully correct; identical assets become
     cache hits instead of rebuilds. Theatre currently configures **no** asset cache at all (the only
     `USDAssetCache3` reference in the plugin is an unrelated include in
     `AssetLibraryDragDropHelpers.cpp`), so this may be unclaimed ground. Safest option.
  2. **Stop mutating the root layer stack at runtime.** Pre-sublayer at open; switch modes via
     attribute/metadata edits, which are proven cheap. Note that value clips are **prim metadata**
     (`assetPaths` / `active` / `times` / `manifest`), *not* sublayers — so clip orchestration may not
     need a sublayer insert at all.
  3. **Declared-intent narrow update.** Theatre brackets its own mutation with
     `FScopedBlockNoticeListening` (the mechanism UE itself uses when writing to the stage from
     component changes) and drives a targeted update using the atomic's known semantic class. Viable
     only because the write surface is closed; Theatre then owns correctness.

## Risks & open questions

- **Kill shot: asset hash stability across re-composition.** If UE's asset hashes shift when a layer
  is added, direction 1 yields cache misses and dies. Verify EARLY — it invalidates the cheapest
  option.
- **Second kill shot: phase distribution.** If component/actor respawn dominates rather than asset
  rebuild, none of the three directions moves the needle and the problem needs re-scoping.
- The closed write surface must actually hold. If DCC agents ever write raw `pxr` instead of going
  through the atomics, direction 3 becomes unsafe.
- Unknown whether clip metadata edits resync narrowly enough to matter, given the clipped subtrees
  contain geometry.
- No target number yet; it should be set from the baseline rather than invented.

## Acceptance criteria

- Baseline captured: cold open vs re-compose, broken down by phase, with resync paths and prim counts
  logged.
- Chosen direction shows a measured reduction against that baseline on a real bb3 shot.
- No stale-state regressions across the matrix: `set_prim_transform`, `add_asset`,
  `load_skel_anim_to_layer`, variant switch, clip registration, Enter/Exit Shot Design.

## Suggested next step

Orchestrator -> **measurement spike first** (unreal-engineer): Unreal Insights capture plus
plugin-side notice/wall-clock logging, no engine edits. Then architect, with the direction chosen
from the data. Disciplines: Unreal (asset cache, notice handling), Python (atomics, clip authoring).
