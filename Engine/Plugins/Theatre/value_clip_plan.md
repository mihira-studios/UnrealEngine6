# Value Clip Fix — Flatten Layout Layers for Clip Assets

## 1. Context

Theatre stitches per-shot USD layers into a sequence-level scene using USD value clips. The scene layer (`{seq}_scene.usda`) sublayers a clips-metadata layer (`{seq}_scene_clips.usda`) and the master layer. The clips metadata tells USD "for any descendant of `/world`, look for time-sampled attribute values in these asset files, remapping stage time to clip time."

Currently those asset files are **layout layers** (e.g. `sh001/lay/layout/v001/sq01_sh001_lay_v001.usda`). A layout layer has no direct time samples — it sublayers the take files (`takes/camera2/vcam_vNNN.usda`) which contain the actual animation, and it sublayers the edits layer which contains defaults.

### Observed failure

When opening `{seq}_scene.usda`, camera2's attributes resolve to master defaults:
- `xformOp:translate.Get(0)` → `(0, 0, 0)` (master default)
- `xformOp:translate.GetNumTimeSamples()` → `0` (no samples visible to the scene)

Yet opening the layout layer directly as a stage shows 133 time samples for camera2. The clip asset contains the data, but value clip resolution doesn't see it.

### Root cause

USD's value clip resolver opens the clip asset and reads time samples. Composition of **sublayers inside the clip asset** is handled inconsistently across runtimes — in UE's USD fork and Houdini's fork, samples authored in sublayers of the clip asset are not reliably discovered. A clip asset with direct time samples works; a clip asset that proxies samples via sublayering does not.

### Fix

Before using a layout layer as a clip asset, flatten its composition into a single baked USDA file. The flat file has direct time samples — no composition ambiguity — and value clip resolution works against it reliably across runtimes.

---

## 2. Scope decision: `Usd.Stage.Flatten()` on the layout

Three candidate scopes for "flatten":

| Scope | API | What gets baked |
|---|---|---|
| Minimal | `UsdUtils.FlattenLayerStack(stage)` on layout | sublayers only |
| **Chosen** | `Usd.Stage.Flatten()` on layout | all composition arcs (sublayers, references, payloads, variants) |
| Maximal | `Usd.Stage.Flatten()` on shot root | above + master + character/prop/env payloads |

**Why `Stage.Flatten()` on the layout**:
- The layout has no references or payloads today, so it behaves identically to `FlattenLayerStack` for the current file shape.
- It is **future-robust**: if artists introduce references or variants into the layout later, `Stage.Flatten()` bakes them correctly without code changes.
- It avoids the Maximal pitfalls: no character/prop/env geometry inlined, no massive flat files, no eager payload resolution.

**Caveat**: `Stage.Flatten()` writes effective stage metadata into the flat file. The layout has no authored `upAxis` or `metersPerUnit`, so `Stage.Flatten()` bakes USD defaults (`Z-up`, `metersPerUnit = 0.01`). Left uncorrected, the flat file would render rotated and scaled in any viewer that honors its stage metadata. Value clip resolution doesn't care, but downstream direct inspection would be misleading. Mitigation: explicitly set `upAxis = Y` and `metersPerUnit = 1.0` on the flat pseudoRoot before export, matching the sequence convention.

---

## 3. File-by-file changes

### 3.1 `Content/Python/scripts/utils/usd_utils.py` — add `flatten_layout_layer`

New helper. Pure Python, lazy imports, ~15 LOC.

```python
def flatten_layout_layer(layout_path: str) -> str:
    """
    Flatten a layout stage into a single baked USDA file.

    The flat file is written alongside the source with a `_flat` suffix, e.g.
        sq01_sh001_lay_v001.usda  ->  sq01_sh001_lay_v001_flat.usda

    Uses Usd.Stage.Flatten() so that any future composition arcs
    (references / payloads / variants) in the layout are baked, not just
    sublayers. The layout layer today has no such arcs; this is a
    forward-compatible choice.

    The layout layer does not author stage metadata (upAxis, metersPerUnit,
    timeCodesPerSecond). Stage.Flatten would otherwise bake the stage's
    effective defaults (Z-up, 0.01 m/unit) into the flat file, which would
    mis-render if the flat were opened directly. We explicitly author Y-up
    and 1 m/unit to match the sequence convention.

    Args:
        layout_path: Absolute path to the layout layer .usda file.

    Returns:
        Absolute path to the flat file (same directory, `_flat.usda` suffix).

    Raises:
        RuntimeError: if the layout layer cannot be opened.
    """
    from pxr import Usd, UsdGeom  # lazy import
    from pathlib import Path

    layout = Path(layout_path)
    flat_path = layout.with_name(f"{layout.stem}_flat.usda")

    stage = Usd.Stage.Open(str(layout))
    if not stage:
        raise RuntimeError(f"flatten_layout_layer: cannot open {layout_path}")

    flat = stage.Flatten()

    # Explicit stage metadata — see module docstring rationale
    flat.pseudoRoot.SetInfo(UsdGeom.Tokens.upAxis, UsdGeom.Tokens.y)
    flat.pseudoRoot.SetInfo("metersPerUnit", 1.0)

    flat.Export(str(flat_path))
    return str(flat_path)
```

### 3.2 `Content/Python/scripts/save_animation.py` — flatten after take activation

When a new VCam take is saved, `save_animation` writes the take file, inserts it as `subLayerPaths[0]` on the layout, and saves the layout. After that, the layout's composed state has changed — the flat file (if any exists) is stale. Regenerate it.

Insert the flatten call after `layout_lyr.Save()` (currently line 128), **before** the `_reload` slate callback is registered, so the stage reloads against a fresh flat file.

```python
# Existing code …
layout_lyr.Save()

# NEW — regenerate the flat sibling so value clips see the new take
from .utils.usd_utils import flatten_layout_layer
flatten_layout_layer(layout_layer_path)

# Existing code — slate reload callback …
if stage_actor and current_root:
    def _reload(dt, _actor=stage_actor, _root=current_root):
        _actor.set_editor_property("RootLayer", _root)
    unreal.register_slate_post_tick_callback(_reload)
```

**Note**: `flatten_layout_layer` is safe to call unconditionally. It overwrites any existing `_flat.usda`. Failure is fatal (raises) — handle upstream if desired, or let it propagate to the dispatch layer.

Import note: `save_animation.py` already imports from `.utils.usd_utils` (`get_stage` on line 7). Add `flatten_layout_layer` to the existing import or use a lazy import inside the function body to keep module load cheap:

```python
# Option A — top of file, combined import
from .utils.usd_utils import get_stage, flatten_layout_layer

# Option B — lazy, inside save_animation()
from .utils.usd_utils import flatten_layout_layer
```

Option B is consistent with the pattern of lazy `pxr` imports used elsewhere in the scripts (e.g., `update_master_clips.py:10`) and keeps module load paths minimal.

### 3.3 `Content/Python/scripts/update_master_clips.py` — derive layout path, use flat as clip asset

Two substantive edits in the shot loop.

#### 3.3a — derive layout, ensure flat exists, collect flat paths

Currently (lines 28-35) the script takes `shot["path"]` (the shot root) and uses it directly as the clip asset. It needs to:
1. Derive the layout path from the shot root.
2. Ensure the flat file exists (regenerate if missing — `save_animation.py` regenerates on new takes, but the flat may not exist yet for a shot that had no takes recorded under the new code).
3. Use the flat path in `asset_paths`.

```python
from .utils.version_utils import get_latest_version
from .utils.usd_utils import flatten_layout_layer

# … inside update_master_clips, after shots validation …

for i, shot in enumerate(shots):
    raw_path = shot["path"].strip('"')
    shot_root = Path(raw_path)
    shot_dir  = shot_root.parent

    # Derive the layout layer path.
    # Convention (established by create_shot.py):
    #   shot_root.parent / "lay" / "layout" / {latest_ver} / {shot_root.stem}_lay_{ver}.usda
    lay_base = shot_dir / "lay" / "layout"
    version  = get_latest_version(lay_base)
    if version is None:
        # Shot has no layout directory; skip it (defensive — should not happen
        # for shots created via create_shot.py)
        continue
    layout_path = lay_base / version / f"{shot_root.stem}_lay_{version}.usda"
    if not layout_path.exists():
        continue

    # Flatten (always — cheap, guarantees freshness)
    flat_path = Path(flatten_layout_layer(str(layout_path)))

    rel_path = _relative_to(flat_path, seq_dir)
    asset_paths.append(rel_path)

    # --- existing active/times code, unchanged ---
    active.append((float(shot["master_start"]), float(i)))
    master_start = float(shot["master_start"])
    shot_start   = float(shot["shot_start"])
    shot_end     = float(shot["shot_end"])
    duration     = shot_end - shot_start
    master_end   = master_start + duration
    times.append((master_start, shot_start))
    times.append((master_end,   shot_end))
```

#### 3.3b — manifest generation uses flat layers

Currently (lines 87-90) the manifest is generated from `asset_paths` layers. With those paths now pointing at flat layers that have direct time samples, `GenerateClipManifestFromLayers` will correctly discover attributes to declare. No code change to this block — it keeps working, but now actually produces a populated manifest instead of empty output.

```python
# Unchanged code — but now `asset_paths` holds flat file paths
manifest_path = seq_dir / f"{seq_name}_scene_manifest.usda"
clip_layers = [Sdf.Layer.FindOrOpen(str(seq_dir / p)) for p in asset_paths]
manifest = Usd.ClipsAPI.GenerateClipManifestFromLayers(clip_layers, "/world")
manifest.Export(str(manifest_path))

clips_api.SetClipManifestAssetPath(Sdf.AssetPath(manifest_path.name))
```

---

## 4. Why each change is necessary

| Change | Reason |
|---|---|
| `flatten_layout_layer` helper | Single source of truth for how Theatre flattens layouts. Centralizes the stage-metadata fix-up and the path convention (`_flat.usda` suffix) so both callers (`save_animation.py` and `update_master_clips.py`) stay consistent. |
| Flatten on take save | Takes are the only things that introduce new time samples to the layout. Regenerating the flat here ensures the flat never lags behind the layout after a recording. Without this, the first scene-update after recording would use stale clip data. |
| Flatten in update_master_clips | Defensive: shots present in the sequence but without a fresh flat (e.g., flats deleted, shots imported from another project, new shots added before any take was recorded) would otherwise point at a nonexistent flat. Running flatten here is cheap and guarantees correctness. |
| Point clip asset at flat, not layout | The core fix — gives value clip resolution an asset with direct time samples, sidestepping the sublayer-composition ambiguity. |
| Stage.Flatten (vs FlattenLayerStack) | Forward-robust: if refs/payloads/variants are ever added to layouts, flats will still be correct. Today it's a no-op over FlattenLayerStack. |
| Y-up / 1 m/unit on the flat | Layout authors no stage metadata; without this the flat bakes USD defaults (Z-up, 0.01 m/unit) and would render wrong if inspected standalone. Irrelevant to clip resolution but important for anyone opening the flat file directly for debugging. |

---

## 5. What stays the same

- **Scene layer (`{seq}_scene.usda`)** — no changes. Still sublayers `{seq}_scene_clips.usda` and master.
- **Master layer** — no changes. Camera prims remain the source of truth for prim definitions and default values.
- **C++ `UpdateMasterClips` in `TheatreStatics.cpp`** — no changes. Still sends shot dict with `path` = shot root, `master_start`, `shot_start`, `shot_end`.
- **Take file format** — no changes. VCam captures still write to `takes/{prim}/vcam_vNNN.usda` with time-sampled orient + translate.
- **Layout layer** — no changes. Still sublayers takes and edits. Still the source of truth; the flat is a derived artifact.

---

## 6. Verification

### 6.1 Pre-flight — clean stale artifacts

```bash
rm C:/projects/bb3/publish/sequences/sq01/sq01_scene_clips.usda
rm C:/projects/bb3/publish/sequences/sq01/sq01_scene_manifest.usda
rm C:/projects/bb3/publish/sequences/sq01/sh*/lay/layout/v*/sq01_sh*_lay_v*_flat.usda
```

### 6.2 Trigger regeneration

Through Theatre's UI: open the sequence scene and trigger whatever action invokes `UpdateMasterClips` from C++ (scene refresh / save).

### 6.3 Verify flat file is correct

```python
from pxr import Usd, UsdGeom
stage = Usd.Stage.Open(
    "C:/projects/bb3/publish/sequences/sq01/sh001/lay/layout/v001/sq01_sh001_lay_v001_flat.usda"
)
cam = stage.GetPrimAtPath("/world/sq01/cameras/camera2")
trans = cam.GetAttribute("xformOp:translate")

print(f"samples:       {trans.GetNumTimeSamples()}")       # Expected: 133
print(f"value@1001:    {trans.Get(1001)}")                 # Expected: non-origin vec
print(f"upAxis:        {UsdGeom.GetStageUpAxis(stage)}")   # Expected: 'Y'
print(f"metersPerUnit: {UsdGeom.GetStageMetersPerUnit(stage)}")  # Expected: 1.0
```

Also inspect the flat file as text — should contain prim specs and inline `timeSamples` blocks, **no `subLayers`** metadata.

### 6.4 Verify manifest is populated

Open `C:/projects/bb3/publish/sequences/sq01/sq01_scene_manifest.usda` and confirm it declares camera2 with `xformOp:translate` and `xformOp:orient`. The auto-generator will now find samples in the flat layers.

### 6.5 Verify scene composition delivers samples

```python
from pxr import Usd
stage = Usd.Stage.Open("C:/projects/bb3/publish/sequences/sq01/sq01_scene.usda")
cam = stage.GetPrimAtPath("/world/sq01/cameras/camera2")
trans = cam.GetAttribute("xformOp:translate")

print(f"samples: {trans.GetNumTimeSamples()}")  # Expected: > 0
print(f"value@0: {trans.Get(0)}")               # Expected: the recorded position at clip time 1001
```

This is the decisive test. If `numTimeSamples > 0` on the scene stage, value clips are wiring up correctly.

### 6.6 DCC confirmation

Reload the stage in UE and Houdini. Camera2 should:
- Appear in the outliner.
- Render at the recorded position (not origin).
- Animate when the timeline scrubs.

---

## 7. Edge cases & future considerations

### 7.1 Multi-take support

Current structure assumes one active take per camera per shot (`save_animation.py` inserts the newest take at `subLayerPaths[0]`). If the pipeline later supports multiple simultaneous active takes on different cameras, the flat file gracefully bakes whatever the layout composition yields. No change needed here.

### 7.2 Shots with no recorded takes

A shot that exists in the sequence but has never had a VCam recorded will have a layout whose only content is `def Camera "camera2" {}` (or similar empty defs). Flattening such a layout produces a valid flat with no time samples. The clips metadata will still point at it; value clips will find no samples for that time range and fall back to master defaults. This is the correct behavior — a camera with no animation should hold its base pose.

### 7.3 Stale flat detection

The current implementation always regenerates flats in `update_master_clips.py` (no mtime check). This is cheap for camera-only animation (< 1 sec per flat) and guarantees correctness. If shots ever contain heavy animation (skeletal, point-cached geometry) and flattening becomes expensive, add:

```python
if not flat_path.exists() or flat_path.stat().st_mtime < layout_path.stat().st_mtime:
    flat_path = Path(flatten_layout_layer(str(layout_path)))
```

Mind that this only compares against the layout file's mtime, not its sublayers. A more rigorous check walks the layout's sublayer identifiers (`layout_lyr.subLayerPaths`) and compares against the max of their mtimes. Overkill for now.

### 7.4 The shot root's `over "camera2"` with `xformOp:transform`

The shot root layer (`sq01_sh001.usda`) has historical overrides on camera2 that set `xformOp:transform` and `xformOpOrder = ["xformOp:transform"]`. These **do not propagate** into the flat — we flatten the layout, not the shot root. The shot root remains unchanged on disk but is no longer part of the clip asset chain.

If the shot root is itself opened as a stage elsewhere in the pipeline (e.g., for per-shot playback in UE), those overrides still apply there — no behavior change for shot-level use.

### 7.5 Cleanup of old clip assets

After the first run with the new code, `sq01_scene_clips.usda` will point at `_flat.usda` files. The layout files are no longer referenced by clips but are still referenced as composition sources for the flat. They stay on disk. No cleanup needed.

---

## 8. Rollback plan

If flattening causes unexpected issues:

1. Revert the three file changes (`usd_utils.py`, `save_animation.py`, `update_master_clips.py`).
2. Delete `*_flat.usda` files — they're derived artifacts and harmless if orphaned:
   ```bash
   find C:/projects/bb3/publish/sequences/sq01 -name "*_flat.usda" -delete
   ```
3. Delete stale `_scene_clips.usda` and `_scene_manifest.usda`; rerun `update_master_clips`.

Layout files and take files are untouched, so the source of truth is intact.

---

## 9. Estimated effort

- Code: ~30 minutes (one new helper, two edit sites).
- Testing: ~15 minutes (regenerate scene, run the verification diagnostics, confirm in UE and Houdini).
- Total: under an hour.
