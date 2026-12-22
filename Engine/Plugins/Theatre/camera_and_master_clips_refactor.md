# Plan: Refactor camera authoring + split `update_master_clips`

## Context

Two follow-ups from the value-clip fix:

1. **`add_camera.py` doesn't author a full UsdGeomCamera.** Missing `horizontalAperture`/`verticalAperture` (DCCs fall back to non-matching defaults), and focalLength scaling is inline. Result: new cameras look wrong in Houdini and require the master to be hand-edited before clips resolve cleanly.

2. **`update_master_clips.py` is a 160-line monolith** doing shot discovery, flattening, clips authoring, manifest generation, and scene-root setup in one pass. Works, but there's no way for C++ to fire individual steps in response to individual UI actions (save-take vs save-sequence vs init-sequence), and the internal flow is hard to audit.

Fix both in this round. No C++ changes — all Python. C++ integration will follow once the Python surface is stable.

---

## Part A — `add_camera.py` changes

### Current state (from exploration)

- Authors `projection = perspective`, `focalLength = 35.0 / (metersPerUnit × 100)`.
- Sets transform via `AddTranslateOp` + `AddOrientOp` (implicitly writes `xformOpOrder`).
- **Does not author `horizontalAperture` or `verticalAperture`.**
- Splits authoring between root and an optional edits layer.

### Required changes

1. **Author aperture defaults** using the same `mm / (metersPerUnit × 100)` formula as focal length. Use full-frame cinema defaults (36 × 24 mm), which match UE's CineCamera "Full Frame" preset.

2. **Centralize the unit conversion** — pull the focal/aperture formula into `utils/usd_conversion_utils.py` to match where `ue_loc_to_usd` already lives:

   ```python
   # utils/usd_conversion_utils.py — new helpers
   def ue_mm_to_usd_length(mm: float, stage: Usd.Stage) -> float:
       """Convert UE millimeters to USD 'tenths of scene unit' per UsdGeomCamera spec."""
       return mm / (UsdGeom.GetStageMetersPerUnit(stage) * 100.0)

   def usd_length_to_ue_mm(usd_len: float, stage: Usd.Stage) -> float:
       """Inverse of ue_mm_to_usd_length — for reading back camera params to UE."""
       return usd_len * UsdGeom.GetStageMetersPerUnit(stage) * 100.0
   ```

3. **Explicit xformOpOrder.** Keep using `AddTranslateOp` + `AddOrientOp` — USD sets `xformOpOrder` correctly — but add an explicit `SetXformOpOrder([t, o])` call so future edits don't accidentally leave a camera without an order.

4. **Edit block in `add_camera`** (sketch):

   ```python
   from .utils.usd_conversion_utils import ue_mm_to_usd_length

   # After creating cam_prim / cam_xform …
   cam = UsdGeom.Camera(cam_prim)
   cam.CreateProjectionAttr(UsdGeom.Tokens.perspective)
   cam.CreateFocalLengthAttr(ue_mm_to_usd_length(35.0, stage))       # 35mm
   cam.CreateHorizontalApertureAttr(ue_mm_to_usd_length(36.0, stage)) # full-frame width
   cam.CreateVerticalApertureAttr(ue_mm_to_usd_length(24.0, stage))   # full-frame height

   t_op = cam_xform.AddTranslateOp()
   t_op.Set(ue_loc_to_usd(location, stage))
   o_op = cam_xform.AddOrientOp()
   o_op.Set(ue_rot_to_usd_cam(rotation, stage))
   cam_xform.SetXformOpOrder([t_op, o_op])
   ```

   The resulting USD matches the master template:
   ```usda
   def Camera "cameraN"
   {
       float focalLength = 0.35
       float horizontalAperture = 0.36
       float verticalAperture = 0.24
       token projection = "perspective"
       quatf xformOp:orient = (…)
       double3 xformOp:translate = (…)
       uniform token[] xformOpOrder = ["xformOp:translate", "xformOp:orient"]
   }
   ```

---

## Part B — Split `update_master_clips`

### Architectural goals

- **Atomic helpers** in `scripts/utils/master_clips_utils.py` — pure functions, no dispatch awareness, no UE awareness. Each does exactly one thing.
- **Dispatch entry points** — one thin file per command matching Theatre's existing `one file per dispatch command` convention (`add_camera.py`, `save_animation.py`, etc.). Each delegates to helpers.
- **Four public commands** exposed to C++ via the dispatch registry, fired from different UI actions:

  | Command | Fired when | What it does |
  |---|---|---|
  | `create_master_clips` | New sequence init | Author empty `{seq}_scene.usda` + empty `{seq}_scene_clips.usda` skeleton |
  | `update_master_clips` | Save-sequence / shot-list change | Regenerate clips layer + manifest + refresh scene endTimeCode |
  | `create_clip_file` | New shot committed | Flatten the shot's current layout into `{shot}/clip/{seq}_{shot}_clip.usda` |
  | `update_clip_file` | Take saved / shot layout changed | Re-flatten the same file (idempotent) |

### New module: `scripts/utils/master_clips_utils.py`

```python
from __future__ import annotations
from pathlib import Path


def collect_shot_specs(shots: list, seq_dir: Path) -> list[dict]:
    """
    For each shot dict sent from C++, derive the layout layer path, flatten it
    to a clip file, and return a normalized record with everything downstream
    helpers need. Skips shots whose layout is missing (with a warning).

    Returns:
        [{'index': int, 'flat_rel': str, 'master_start': float,
          'shot_start': float, 'shot_end': float}, ...]
    """
    from .version_utils import get_latest_version
    from ..flatten_stage_for_clip import flatten_stage_for_clip

    specs = []
    for i, shot in enumerate(shots):
        raw = shot["path"].strip('"')
        shot_root = Path(raw)
        lay_base = shot_root.parent / "lay" / "layout"
        version = get_latest_version(lay_base)
        if not version:
            print(f"[collect_shot_specs] no layout for {shot.get('name', raw)}")
            continue
        layout_path = lay_base / version / f"{shot_root.stem}_lay_{version}.usda"
        if not layout_path.exists():
            print(f"[collect_shot_specs] missing layout: {layout_path}")
            continue
        flat_path = Path(flatten_stage_for_clip(str(layout_path)))
        try:
            rel = flat_path.relative_to(seq_dir).as_posix()
        except ValueError:
            rel = flat_path.as_posix()
        specs.append({
            "index":        i,
            "flat_rel":     rel,
            "master_start": float(shot["master_start"]),
            "shot_start":   float(shot["shot_start"]),
            "shot_end":     float(shot["shot_end"]),
        })
    return specs


def write_clips_layer(clips_path: Path, specs: list[dict],
                      manifest_rel: str, set_name: str = "set1") -> None:
    """
    Author `{seq}_scene_clips.usda` in the canonical value-clip form:
      def "world" (clips = {dictionary set1 = {...}} clipSets = ["set1"]) {}
    """
    from pxr import Sdf, Usd

    if clips_path.exists():
        clips_path.unlink()
    layer = Sdf.Layer.CreateNew(str(clips_path))
    with Sdf.ChangeBlock():
        Sdf.PrimSpec(layer, "world", Sdf.SpecifierDef)
    layer.Save()

    stage = Usd.Stage.Open(str(clips_path))
    api = Usd.ClipsAPI(stage.GetPrimAtPath("/world"))

    asset_paths = [Sdf.AssetPath(f"./{s['flat_rel']}") for s in specs]
    active = [(s["master_start"], float(s["index"])) for s in specs]
    times = []
    for s in specs:
        duration = s["shot_end"] - s["shot_start"]
        times.append((s["master_start"], s["shot_start"]))
        times.append((s["master_start"] + duration, s["shot_end"]))

    api.SetClipAssetPaths(asset_paths, set_name)
    api.SetClipActive(active, set_name)
    api.SetClipTimes(times, set_name)
    api.SetClipPrimPath("/world", set_name)
    api.SetClipManifestAssetPath(Sdf.AssetPath(f"./{manifest_rel}"), set_name)
    api.SetClipSets(Sdf.StringListOp.CreateExplicit([set_name]))

    stage.GetRootLayer().Save()


def write_manifest(manifest_path: Path, flat_layers: list,
                   prim_path: str = "/world") -> None:
    """Auto-generate manifest from flat clip layers, normalize to `def` typeless."""
    from pxr import Sdf, Usd
    manifest = Usd.ClipsAPI.GenerateClipManifestFromLayers(flat_layers, prim_path)
    _normalize_manifest(manifest.GetPrimAtPath(prim_path))
    manifest.Export(str(manifest_path))


def _normalize_manifest(prim_spec) -> None:
    """Recursively promote specs to `def` and clear type names."""
    from pxr import Sdf
    if prim_spec is None:
        return
    prim_spec.specifier = Sdf.SpecifierDef
    if prim_spec.typeName:
        prim_spec.typeName = ""
    for child in prim_spec.nameChildren:
        _normalize_manifest(child)


def write_scene_layer(scene_path: Path, seq_name: str,
                      end_time_code: float) -> None:
    """
    Create `{seq}_scene.usda` if missing with canonical sublayers and stage metadata.
    If it exists, refresh endTimeCode + stage metadata (idempotent).
    """
    from pxr import Sdf

    if not scene_path.exists():
        layer = Sdf.Layer.CreateNew(str(scene_path))
        layer.subLayerPaths = [
            f"{seq_name}_scene_clips.usda",
            f"master/lay/layout/{seq_name}_master.usda",
        ]
        layer.defaultPrim = "world"
        layer.startTimeCode = 0.0
    else:
        layer = Sdf.Layer.FindOrOpen(str(scene_path))
        if not layer:
            return

    layer.endTimeCode = end_time_code
    layer.timeCodesPerSecond = 24.0
    layer.metersPerUnit = 1.0
    layer.upAxis = "Y"
    layer.Save()


def write_empty_clips_layer(clips_path: Path) -> None:
    """Author a minimal `def "world" {}` clips file with no clips metadata yet."""
    from pxr import Sdf
    if clips_path.exists():
        return
    layer = Sdf.Layer.CreateNew(str(clips_path))
    with Sdf.ChangeBlock():
        Sdf.PrimSpec(layer, "world", Sdf.SpecifierDef)
    layer.Save()
```

### Dispatch entry points

#### `scripts/create_master_clips.py` (new)

```python
from __future__ import annotations
from pathlib import Path


def create_master_clips(proj_root: str, proj: str, seq_name: str) -> str:
    """
    Scaffold a new sequence — scene root + empty clips layer. Idempotent:
    callable before any shots exist; later `update_master_clips` calls will
    populate the clips layer and refresh scene endTimeCode.

    Returns absolute path to {seq}_scene.usda.
    """
    from .utils.master_clips_utils import write_scene_layer, write_empty_clips_layer

    seq_dir = Path(proj_root) / proj / "publish" / "sequences" / seq_name
    seq_dir.mkdir(parents=True, exist_ok=True)

    scene_path = seq_dir / f"{seq_name}_scene.usda"
    clips_path = seq_dir / f"{seq_name}_scene_clips.usda"

    write_empty_clips_layer(clips_path)
    write_scene_layer(scene_path, seq_name, end_time_code=0.0)
    return scene_path.as_posix()
```

#### `scripts/update_master_clips.py` (refactored — becomes a thin orchestrator)

```python
from __future__ import annotations
from pathlib import Path


def update_master_clips(proj_root: str, proj: str, seq_name: str, shots: list) -> str:
    """
    Regenerate clips layer + manifest and refresh scene endTimeCode based on
    the current shots list. Flattens each shot's layout as a side effect.

    Returns absolute path to {seq}_scene.usda.
    """
    from pxr import Sdf
    from .utils.master_clips_utils import (
        collect_shot_specs, write_clips_layer, write_manifest, write_scene_layer,
    )

    seq_dir = Path(proj_root) / proj / "publish" / "sequences" / seq_name
    seq_dir.mkdir(parents=True, exist_ok=True)

    if not shots:
        return ""

    specs = collect_shot_specs(shots, seq_dir)
    if not specs:
        return ""

    manifest_path = seq_dir / f"{seq_name}_scene_manifest.usda"
    clips_path    = seq_dir / f"{seq_name}_scene_clips.usda"
    scene_path    = seq_dir / f"{seq_name}_scene.usda"

    flat_layers = [Sdf.Layer.FindOrOpen(str(seq_dir / s["flat_rel"])) for s in specs]
    write_manifest(manifest_path, flat_layers)
    write_clips_layer(clips_path, specs, manifest_path.name)

    last = specs[-1]
    end_tc = last["master_start"] + (last["shot_end"] - last["shot_start"])
    write_scene_layer(scene_path, seq_name, end_time_code=end_tc)

    return scene_path.as_posix()
```

#### `scripts/create_clip_file.py` (new)

```python
from __future__ import annotations
from pathlib import Path


def create_clip_file(shot_root_path: str) -> str:
    """
    Create the flat value-clip file for a shot's current layout.

    `shot_root_path` is the shot's root `.usda` (not the layout). The layout
    path is derived via the canonical {shot}/lay/layout/{latest}/...usda layout.

    Returns absolute path to the created flat file, or empty string on failure.
    """
    from .flatten_stage_for_clip import flatten_stage_for_clip
    from .utils.version_utils import get_latest_version

    shot_root = Path(shot_root_path.strip('"'))
    lay_base = shot_root.parent / "lay" / "layout"
    version = get_latest_version(lay_base)
    if not version:
        print(f"[create_clip_file] no layout for {shot_root}")
        return ""
    layout_path = lay_base / version / f"{shot_root.stem}_lay_{version}.usda"
    if not layout_path.exists():
        print(f"[create_clip_file] missing layout: {layout_path}")
        return ""
    return flatten_stage_for_clip(str(layout_path))
```

#### `scripts/update_clip_file.py` (new)

```python
from __future__ import annotations


def update_clip_file(shot_root_path: str) -> str:
    """
    Regenerate an existing flat clip file for a shot. Functionally identical
    to `create_clip_file` — flatten is idempotent — but exposed as a separate
    dispatch command so C++ can express intent (distinct callers for
    "new shot" vs "shot edited" flows).
    """
    from .create_clip_file import create_clip_file
    return create_clip_file(shot_root_path)
```

### Dispatch registry changes in `scripts/theatre_dispatch.py`

Add three new wrapper handlers and three new registry entries. Keep existing `update_master_clips` entry but point to the refactored function (no external signature change).

```python
# New handlers
def _create_master_clips(proj_root: str, proj: str, seq_name: str) -> str:
    from scripts.create_master_clips import create_master_clips
    return create_master_clips(proj_root, proj, seq_name)

def _create_clip_file(shot_root_path: str) -> str:
    from scripts.create_clip_file import create_clip_file
    return create_clip_file(shot_root_path)

def _update_clip_file(shot_root_path: str) -> str:
    from scripts.update_clip_file import update_clip_file
    return update_clip_file(shot_root_path)

# Registry additions (existing entries preserved)
_REGISTRY = {
    ...
    "update_master_clips": _update_master_clips,   # unchanged wiring
    "create_master_clips": _create_master_clips,   # NEW
    "create_clip_file":    _create_clip_file,      # NEW
    "update_clip_file":    _update_clip_file,      # NEW
}
```

---

## Files touched (summary)

### New files
- `Content/Python/scripts/utils/master_clips_utils.py` — atomic helpers
- `Content/Python/scripts/create_master_clips.py` — dispatch entry
- `Content/Python/scripts/create_clip_file.py` — dispatch entry
- `Content/Python/scripts/update_clip_file.py` — dispatch entry

### Modified files
- `Content/Python/scripts/update_master_clips.py` — slim orchestrator (was 168 lines → ~30)
- `Content/Python/scripts/add_camera.py` — add aperture, use helper functions
- `Content/Python/scripts/theatre_dispatch.py` — register 3 new commands
- `Content/Python/scripts/utils/usd_conversion_utils.py` — add `ue_mm_to_usd_length` + inverse

### Unchanged (intentionally)
- `Content/Python/scripts/flatten_stage_for_clip.py` — already atomic, reused
- All other handlers
- All C++ code — `update_master_clips`'s external signature preserved; other new commands will need C++ callers added in a follow-up

---

## Verification

Run these in the UE Python console after each change:

1. **add_camera**: Spawn a new camera via the Theatre workflow. Inspect the authored USD — confirm `horizontalAperture`, `verticalAperture`, `focalLength`, `xformOpOrder`, translate, orient are all present with correct values. Open the same USD in Houdini; the camera FOV should match UE's.

2. **create_master_clips** (smoke test — can only call via dispatcher from console until C++ caller lands):
   ```python
   from scripts.theatre_dispatch import theatre_dispatch
   import json, base64
   payload = base64.b64encode(json.dumps({
       "cmd": "create_master_clips",
       "args": ["C:/projects", "bb3", "sq99"],
   }).encode()).decode()
   theatre_dispatch(payload)
   ```
   Expected: `sq99/sq99_scene.usda` + `sq99/sq99_scene_clips.usda` on disk; both minimal but valid; scene endTimeCode = 0.

3. **create_clip_file**:
   ```python
   payload = base64.b64encode(json.dumps({
       "cmd": "create_clip_file",
       "args": ["C:/projects/bb3/publish/sequences/sq01/sh001/sq01_sh001.usda"],
   }).encode()).decode()
   theatre_dispatch(payload)
   ```
   Expected: `sh001/clip/sq01_sh001_clip.usda` exists with ≥1 time sample on camera prims.

4. **update_master_clips** (existing flow, should be byte-compatible with current output):
   Regenerate the sq01 sequence via the existing C++ action. Diff `sq01_scene_clips.usda` against a backup — should match except for sample counts reflecting any new takes.

5. **update_clip_file**: Record a new VCam take in an existing shot, then call:
   ```python
   payload = base64.b64encode(json.dumps({
       "cmd": "update_clip_file",
       "args": ["C:/projects/bb3/publish/sequences/sq01/sh001/sq01_sh001.usda"],
   }).encode()).decode()
   theatre_dispatch(payload)
   ```
   Expected: `sh001/clip/sq01_sh001_clip.usda` mtime updated, new take's time samples visible inside.

6. **End-to-end on sq01**: Open `sq01_scene.usda` in UE and Houdini after running `update_master_clips`. All cameras (camera1, camera2, camera3) should appear at the correct positions and animate per the takes.

---

## Open questions (to confirm before implementing)

1. **Sensor size default** in `add_camera.py` — full-frame 36×24 or UE's 16:9 digital 23.76×13.365? Defaulting to full-frame here; easy knob to flip.
2. **`create_master_clips` body vs empty** — should the initial `{seq}_scene_clips.usda` have `def "world" {}` (current plan) or fully-formed clips metadata with an empty shots array? Planning minimal form since empty metadata is undefined-behavior-ish.
