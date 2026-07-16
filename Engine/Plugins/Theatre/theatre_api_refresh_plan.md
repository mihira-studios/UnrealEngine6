# Theatre Python: Auto-dispatch + Full Atomic Extraction + Agent-Callable API

## Context

Three pain points drive this refactor:

1. **Manual dispatch registration.** Every new script requires a wrapper function + `_REGISTRY` entry in `theatre_dispatch.py` (22 entries today, 3+ more queued). Repetitive and merge-prone.
2. **Compound-function monoliths.** `create_stage`, `create_shot`, `save_animation`, `update_master_clips`, `add_camera`, `add_asset` each do 8–12 USD mutations inline. An agentic system has no handle for sub-operations (e.g. "just set a camera's focal length").
3. **No machine-readable API surface.** Agents have to be hand-fed tool definitions, kept in sync by the developer.

**Outcome:** drop a file into `<lib>/`, get a dispatchable command for free. Compound flows compose atomics. A committed `theatre_api.pyi` enumerates the full surface from code.

## Design decisions

- **Atomic scope:** full extraction. Every compound becomes a thin orchestrator over primlib/animlib/stagelib atomics.
- **Command naming:** bare names preferred (C++ compat); `"lib.cmd"` form accepted for collisions.
- **`.pyi` lifecycle:** runtime-generated, **committed to git**.
- **Save policy:** atomics that mutate a single layer accept `save: bool = True`, default save. Orchestrators can batch mutations and pass `save=False` on intermediates.
- **Atomics are UE-free.** Anything importing `unreal` lives in `utils/ue_bridge.py`.

## Gotchas surfaced in exploration

- UE editor reload: `_LOADED.clear()` at top-level of dispatch to flush stale callables.
- Non-dispatchable helpers (`gen_unique_asset_name`): discovery filter requires a top-level callable matching the module stem, not underscore-prefixed.
- Docstring/param drift: `primlib/add_camera.py` has `orient` param vs `rotation` in the old wrapper — align signatures **before** first stub generation.
- Latent bug in `stagelib/create_stage.py:65`: calls `from ..primlib.add_asset import add_asset_to_stage` but the function is `add_asset`. Fix during orchestrator pass.
- `_decode_time_samples` is called on already-decoded kwargs in `save_animation` — idempotent today, mark with a comment.

---

## File layout after refactor

```
Content/Python/scripts/
├── __init__.py
├── theatre_dispatch.py                    # rewritten: auto-discovery
├── theatre_api.pyi                        # NEW: committed, auto-regenerated
├── config.py                              # unchanged
├── tools/
│   └── gen_theatre_api.py                 # NEW: stub generator
├── utils/
│   ├── usd_utils.py                       # unchanged
│   ├── usd_conversion_utils.py            # +ue_mm_to_usd_length, +usd_length_to_ue_mm
│   ├── version_utils.py                   # unchanged
│   └── ue_bridge.py                       # NEW: find_stage_actor, reload_stage_actor_root
├── primlib/
│   ├── define_prim.py                     # NEW atomic
│   ├── add_payload.py                     # fill placeholder
│   ├── build_prim_hierarchy_over.py       # NEW atomic
│   ├── set_xform_op_order.py              # NEW atomic
│   ├── set_time_sampled_attr.py           # NEW atomic
│   ├── set_camera_intrinsics.py           # NEW atomic
│   ├── set_prim_transform.py              # fill placeholder
│   ├── set_prim_attrs.py                  # fill placeholder
│   ├── get_prim_transform.py              # fill placeholder
│   ├── get_prim_bounds.py                 # fill placeholder
│   ├── add_asset.py                       # refactor → orchestrator
│   ├── add_camera.py                      # refactor → orchestrator (+ aperture)
│   ├── add_light.py                       # refactor → orchestrator
│   ├── delete_prim.py                     # minor: explicit save
│   ├── duplicate_prim.py                  # minor cleanup
│   ├── remove_payload.py                  # gain save param
│   └── swap_payload.py                    # refactor → uses remove_payload + add_payload
├── animlib/
│   ├── next_take_version.py               # NEW atomic
│   ├── list_takes_for_prim.py             # NEW atomic
│   ├── get_active_take.py                 # NEW atomic
│   ├── save_animation.py                  # refactor → orchestrator
│   ├── activate_take.py                   # refactor → uses ue_bridge + add_sublayer
│   ├── deactivate_take.py                 # refactor → uses ue_bridge + remove_sublayer
│   ├── create_anim_take.py                # refactor → uses build_prim_hierarchy_over + add_payload
│   └── load_skel_anim_to_layer.py         # refactor → uses build_prim_hierarchy_over + add_payload
├── stagelib/
│   ├── create_stage_file.py               # NEW atomic
│   ├── create_or_open_layer.py            # NEW atomic
│   ├── add_sublayer.py                    # NEW atomic
│   ├── set_stage_metadata.py              # NEW atomic
│   ├── set_stage_timecodes.py             # NEW atomic
│   ├── set_default_prim.py                # NEW atomic
│   ├── create_scope_hierarchy.py          # NEW atomic
│   ├── create_stage.py                    # refactor → orchestrator
│   ├── create_shot.py                     # refactor → orchestrator
│   ├── ensure_env_assembly.py             # keep
│   ├── flatten_stage_for_clip.py          # keep (already atomic)
│   ├── gen_unique_asset_name.py           # keep (internal)
│   ├── remove_sublayer.py                 # keep
│   ├── save_root_layer.py                 # keep
│   └── update_master_clips.py             # refactor — track camera_and_master_clips_refactor.md
├── querylib/
│   ├── do_raycast.py                      # implement
│   ├── get_distance_between.py            # implement
│   ├── get_look_at_angle.py               # implement
│   ├── is_facing.py                       # implement
│   ├── list_prims.py                      # NEW
│   ├── find_prims_by_name.py              # NEW
│   └── get_stage_bounds.py                # NEW
└── assetlib/                              # unchanged
```

No C++ changes. C++ callers keep using bare cmd strings.

---

# Part 1 — `theatre_dispatch.py` (complete rewrite)

```python
"""
theatre_dispatch.py — auto-discovery command dispatcher.

C++ calls theatre_dispatch(b64) with a base64-encoded JSON payload:
    {"cmd": "<name>", "args": [...], "kwargs": {...}}

Command resolution:
- Bare name "add_camera" -> scripts.<lib>.add_camera for any lib in _LIBS.
- Namespaced "primlib.add_camera" -> scripts.primlib.add_camera (escape hatch
  for name collisions across libs).
- Collisions detected at scan time; bare form raises with the candidate list.

A module is dispatchable iff:
- It lives in one of _LIBS.
- Its name does NOT start with "_".
- It exposes a top-level callable matching the module stem.

Typed-value decoding (vec3, quatf, transform, time_samples) is preserved
from the old dispatcher. Decoders lazy-import pxr so this module itself
can be imported before pxr is on sys.path.

UE editor reload note: UE re-executes this module on reload, which resets
_LOADED/_CMD_TO_DOTTED/etc. via _build_index() — no importlib.reload needed.
"""

from __future__ import annotations

import base64
import importlib
import json
import pkgutil
from typing import Any, Callable

# ---------------------------------------------------------------------------
# Lazy pxr import (decoders only — never at module load)
# ---------------------------------------------------------------------------
_pxr_imported = False

def _import_pxr():
    global _pxr_imported
    if not _pxr_imported:
        global Gf, Usd, Sdf, Vt
        from pxr import Gf, Usd, Sdf, Vt
        _pxr_imported = True


def _decode_vec3(value: dict) -> Any:
    _import_pxr()
    return Gf.Vec3f(value["x"], value["y"], value["z"])


def _decode_quatf(value: dict) -> Any:
    _import_pxr()
    return Gf.Quatf(value["w"], Gf.Vec3f(value["x"], value["y"], value["z"]))


def _decode_transform(value: dict) -> dict:
    _import_pxr()
    return {
        "location": _decode(value["location"]),
        "rotation": _decode(value["rotation"]),
        "scale":    _decode(value["scale"]),
    }


_DECODERS: dict[str, Callable[[dict], Any]] = {
    "vec3":      _decode_vec3,
    "quatf":     _decode_quatf,
    "transform": _decode_transform,
}


def _decode(value: Any) -> Any:
    """Recursively decode a JSON value into Python / pxr equivalents."""
    if isinstance(value, list):
        return [_decode(v) for v in value]
    if isinstance(value, dict):
        type_tag = value.get("__type__")
        if type_tag is not None:
            decoder = _DECODERS.get(type_tag)
            if decoder is None:
                raise ValueError(f"theatre_dispatch: unknown __type__ tag '{type_tag}'")
            return decoder(value)
        # Plain dict (e.g. time samples with string keys) — decode values recursively.
        return {k: _decode(v) for k, v in value.items()}
    return value  # str/int/float/bool pass through


def _decode_time_samples(obj: dict) -> dict[int, Any]:
    """
    Idempotent: _decode already recurses into the dict and rebuilds values.
    This pass is here to coerce the still-string keys back to ints.
    """
    return {int(k): (_decode(v) if not _is_pxr_value(v) else v) for k, v in obj.items()}


def _is_pxr_value(v) -> bool:
    """Guard for _decode_time_samples idempotency — don't re-decode pxr values."""
    try:
        _import_pxr()
        return isinstance(v, (Gf.Vec3f, Gf.Vec3d, Gf.Quatf, Gf.Quatd))
    except Exception:
        return False


# ---------------------------------------------------------------------------
# Auto-discovery
# ---------------------------------------------------------------------------
_LIBS = ("primlib", "animlib", "assetlib", "querylib", "stagelib")
_COLLISION_SENTINEL = object()

_CMD_TO_DOTTED: dict[str, Any] = {}   # "add_camera"          -> "scripts.primlib.add_camera" | _COLLISION_SENTINEL
_NAMESPACED:    dict[str, str] = {}   # "primlib.add_camera"  -> "scripts.primlib.add_camera"
_LOADED:        dict[str, Callable] = {}  # cmd -> resolved callable (lazy)
_COLLISIONS:    dict[str, list[str]] = {}


def _build_index() -> None:
    """
    Scan each lib subpackage for dispatchable modules.
    Does NOT execute module bodies — pkgutil.iter_modules is filesystem-only.
    """
    _CMD_TO_DOTTED.clear()
    _NAMESPACED.clear()
    _LOADED.clear()
    _COLLISIONS.clear()

    for lib in _LIBS:
        try:
            pkg = importlib.import_module(f"scripts.{lib}")
        except ModuleNotFoundError:
            continue
        for modinfo in pkgutil.iter_modules(pkg.__path__):
            name = modinfo.name
            if name.startswith("_"):
                continue
            dotted = f"scripts.{lib}.{name}"
            _NAMESPACED[f"{lib}.{name}"] = dotted

            current = _CMD_TO_DOTTED.get(name)
            if current is None:
                _CMD_TO_DOTTED[name] = dotted
            elif current is _COLLISION_SENTINEL:
                _COLLISIONS[name].append(dotted)
            else:
                _COLLISIONS[name] = [current, dotted]
                _CMD_TO_DOTTED[name] = _COLLISION_SENTINEL


def _resolve(cmd: str) -> Callable:
    fn = _LOADED.get(cmd)
    if fn is not None:
        return fn

    dotted: Any = _NAMESPACED.get(cmd)
    if dotted is None:
        bare = _CMD_TO_DOTTED.get(cmd)
        if bare is _COLLISION_SENTINEL:
            candidates = _COLLISIONS.get(cmd, [])
            raise ValueError(
                f"theatre_dispatch: ambiguous command '{cmd}' — "
                f"use 'lib.cmd' form. Candidates: {candidates}"
            )
        if bare is None:
            raise ValueError(f"theatre_dispatch: unknown command '{cmd}'")
        dotted = bare

    module = importlib.import_module(dotted)
    fn_name = cmd.split(".")[-1]
    fn = getattr(module, fn_name, None)
    if not callable(fn):
        raise ValueError(
            f"theatre_dispatch: module '{dotted}' has no callable '{fn_name}'"
        )
    _LOADED[cmd] = fn
    return fn


_build_index()


# ---------------------------------------------------------------------------
# Dispatch entry
# ---------------------------------------------------------------------------
def theatre_dispatch(b64_payload: str) -> str:
    json_str = base64.b64decode(b64_payload).decode("utf-8")
    payload = json.loads(json_str)

    cmd    = payload["cmd"]
    args   = payload.get("args", [])
    kwargs = payload.get("kwargs", {})

    handler = _resolve(cmd)

    decoded_args = [_decode(a) for a in args]

    decoded_kwargs: dict[str, Any] = {}
    for k, v in kwargs.items():
        decoded = _decode(v)
        if isinstance(v, dict) and v.get("__type__") == "transform":
            # Transform values expand into location/rotation/scale kwargs.
            decoded_kwargs.update(decoded)
        else:
            decoded_kwargs[k] = decoded

    result = handler(*decoded_args, **decoded_kwargs)

    if result is None:
        return ""
    if isinstance(result, str):
        return result
    return json.dumps(result)
```

Auto-regeneration hook (appended after `_build_index()`):

```python
# ---------------------------------------------------------------------------
# Auto-regenerate theatre_api.pyi when any lib module is newer than the stub.
# The stub is committed to git; devs see diffs when the surface changes.
# ---------------------------------------------------------------------------
try:
    from scripts.tools.gen_theatre_api import is_stale, generate as _gen_pyi
    if is_stale():
        _gen_pyi()
except Exception as _e:
    print(f"theatre_dispatch: stub generation skipped: {_e}")
```

---

# Part 2 — primlib atomics

## `primlib/define_prim.py` (new)

```python
"""Define (or re-open) a prim at prim_path with the given type."""
from __future__ import annotations
from ..utils.usd_utils import get_stage


def define_prim(stage_path: str, prim_path: str,
                prim_type: str = "Xform", save: bool = True) -> str:
    """
    Ensure a prim exists at prim_path with the given USD type.

    Args:
        stage_path: Absolute path to the stage root .usda.
        prim_path:  Full USD prim path, e.g. "/world/sq01/prp/table_1".
        prim_type:  USD prim type name (Xform, Scope, Camera, Mesh, ...).
        save:       If True, save the root layer after mutation.

    Returns:
        The prim_path that was defined.
    """
    stage = get_stage(stage_path)
    stage.DefinePrim(prim_path, prim_type)
    if save:
        stage.GetRootLayer().Save()
    return prim_path
```

## `primlib/add_payload.py`

```python
"""Add a prepended payload composition arc to a prim in a specific layer."""
from __future__ import annotations
import os
from pxr import Sdf


def add_payload(layer_path: str, prim_path: str,
                asset_path: str, target_prim_path: str = "/",
                make_relative: bool = True, save: bool = True) -> bool:
    """
    Append a payload to prim_path's prependedItems on layer_path.

    Args:
        layer_path:       Absolute path to the .usda layer that owns the prim spec.
        prim_path:        USD prim path receiving the payload.
        asset_path:       Path to the payload asset .usda.
        target_prim_path: Prim inside the payloaded asset to reference. Default "/"
                          uses the payload asset's defaultPrim.
        make_relative:    Rewrite absolute asset_path to a layer-relative asset ref.
        save:             Save the layer after mutation.
    """
    layer = Sdf.Layer.FindOrOpen(layer_path)
    if not layer:
        raise RuntimeError(f"add_payload: cannot open layer {layer_path}")

    prim_spec = layer.GetPrimAtPath(prim_path)
    if prim_spec is None:
        raise RuntimeError(f"add_payload: no prim at {prim_path} in {layer_path}")

    if make_relative and os.path.isabs(asset_path):
        asset_ref = os.path.relpath(asset_path, os.path.dirname(layer_path)).replace("\\", "/")
    else:
        asset_ref = asset_path

    payload = Sdf.Payload(asset_ref, target_prim_path)
    prim_spec.payloadList.prependedItems.append(payload)
    if save:
        layer.Save()
    return True
```

## `primlib/build_prim_hierarchy_over.py`

```python
"""Author an Over-specifier PrimSpec chain down to a leaf path."""
from __future__ import annotations
from pxr import Sdf


def build_prim_hierarchy_over(layer_path: str, prim_path: str,
                              save: bool = True) -> str:
    """
    Ensure PrimSpecs exist at every level of prim_path, created as SpecifierOver.
    Existing specs (def or over) are left alone.

    Used by take / override layers that only strengthen opinions on prims
    defined elsewhere.

    Returns the leaf prim_path.
    """
    layer = Sdf.Layer.FindOrOpen(layer_path)
    if not layer:
        raise RuntimeError(f"build_prim_hierarchy_over: cannot open {layer_path}")

    parts = [p for p in prim_path.strip("/").split("/") if p]
    with Sdf.ChangeBlock():
        parent_spec = None
        accumulated = ""
        for part in parts:
            accumulated += "/" + part
            existing = layer.GetPrimAtPath(accumulated)
            if existing is not None:
                parent_spec = existing
                continue
            if parent_spec is None:
                parent_spec = Sdf.PrimSpec(layer, part, Sdf.SpecifierOver)
            else:
                parent_spec = Sdf.PrimSpec(parent_spec, part, Sdf.SpecifierOver)

    if save:
        layer.Save()
    return prim_path
```

## `primlib/set_xform_op_order.py`

```python
"""Author xformOpOrder uniform attribute on a prim spec."""
from __future__ import annotations
from pxr import Sdf, Vt


def set_xform_op_order(layer_path: str, prim_path: str,
                       op_order: list, save: bool = True) -> bool:
    """
    Author uniform token[] xformOpOrder on the prim spec at prim_path.

    Args:
        layer_path: Layer containing the prim spec.
        prim_path:  Prim path to author the attribute on.
        op_order:   Ordered list of xform-op names, e.g.
                    ["xformOp:translate", "xformOp:orient"].
    """
    layer = Sdf.Layer.FindOrOpen(layer_path)
    if not layer:
        raise RuntimeError(f"set_xform_op_order: cannot open {layer_path}")
    prim_spec = layer.GetPrimAtPath(prim_path)
    if prim_spec is None:
        raise RuntimeError(f"set_xform_op_order: no prim at {prim_path}")

    attr = prim_spec.attributes.get("xformOpOrder")
    if attr is None:
        attr = Sdf.AttributeSpec(
            prim_spec, "xformOpOrder", Sdf.ValueTypeNames.TokenArray,
            variability=Sdf.VariabilityUniform,
        )
    attr.default = Vt.TokenArray(list(op_order))
    if save:
        layer.Save()
    return True
```

## `primlib/set_time_sampled_attr.py`

```python
"""Author a time-sampled attribute on a prim spec."""
from __future__ import annotations
from pxr import Sdf


def set_time_sampled_attr(layer_path: str, prim_path: str,
                          attr_name: str, value_type_name: str,
                          samples: dict, interpolation: str = "linear",
                          save: bool = True) -> bool:
    """
    Create (if missing) and populate a time-sampled attribute.

    Args:
        layer_path:      Layer to author into.
        prim_path:       Prim path receiving the attribute.
        attr_name:       Attribute name, e.g. "xformOp:translate" or "xformOp:orient".
        value_type_name: One of Sdf.ValueTypeNames.* as a string — resolved via
                         getattr(Sdf.ValueTypeNames, value_type_name).
                         Common: "Double3", "Float3", "Quatf", "Float".
        samples:         {int frame: value}. Values must match value_type_name.
        interpolation:   "linear" (default) or "held".
    """
    layer = Sdf.Layer.FindOrOpen(layer_path)
    if not layer:
        raise RuntimeError(f"set_time_sampled_attr: cannot open {layer_path}")
    prim_spec = layer.GetPrimAtPath(prim_path)
    if prim_spec is None:
        raise RuntimeError(f"set_time_sampled_attr: no prim at {prim_path}")

    type_name = getattr(Sdf.ValueTypeNames, value_type_name, None)
    if type_name is None:
        raise ValueError(f"set_time_sampled_attr: unknown value type '{value_type_name}'")

    with Sdf.ChangeBlock():
        attr = prim_spec.attributes.get(attr_name)
        if attr is None:
            attr = Sdf.AttributeSpec(prim_spec, attr_name, type_name)
        attr.interpolation = interpolation
        for tc, v in samples.items():
            layer.SetTimeSample(attr.path, float(tc), v)

    if save:
        layer.Save()
    return True
```

## `primlib/set_camera_intrinsics.py`

```python
"""Set focal length, aperture, and projection on a UsdGeomCamera prim."""
from __future__ import annotations
from pxr import UsdGeom
from ..utils.usd_utils import get_stage
from ..utils.usd_conversion_utils import ue_mm_to_usd_length


def set_camera_intrinsics(stage_path: str, prim_path: str,
                          focal_mm: float | None = None,
                          horizontal_aperture_mm: float | None = None,
                          vertical_aperture_mm: float | None = None,
                          projection: str | None = None,
                          save: bool = True) -> bool:
    """
    Author camera intrinsics on a UsdGeomCamera prim using UE millimeter inputs.
    Unit conversion follows USD's "tenths of scene unit" convention via
    ue_mm_to_usd_length.

    Any parameter left None is not authored.

    Args:
        focal_mm:               Focal length in millimeters (UE CineCamera units).
        horizontal_aperture_mm: Sensor width in mm (full-frame default is 36).
        vertical_aperture_mm:   Sensor height in mm (full-frame default is 24).
        projection:             "perspective" or "orthographic".
    """
    stage = get_stage(stage_path)
    prim = stage.GetPrimAtPath(prim_path)
    if not prim or not prim.IsA(UsdGeom.Camera):
        raise RuntimeError(f"set_camera_intrinsics: no UsdGeomCamera at {prim_path}")
    cam = UsdGeom.Camera(prim)

    if projection is not None:
        cam.CreateProjectionAttr().Set(projection)
    if focal_mm is not None:
        cam.CreateFocalLengthAttr().Set(ue_mm_to_usd_length(focal_mm, stage))
    if horizontal_aperture_mm is not None:
        cam.CreateHorizontalApertureAttr().Set(ue_mm_to_usd_length(horizontal_aperture_mm, stage))
    if vertical_aperture_mm is not None:
        cam.CreateVerticalApertureAttr().Set(ue_mm_to_usd_length(vertical_aperture_mm, stage))

    if save:
        stage.GetRootLayer().Save()
    return True
```

## `primlib/set_prim_transform.py`

```python
"""Author translate/rotate/scale xform ops on a prim in the stage's edit target."""
from __future__ import annotations
from pxr import UsdGeom, Gf
from ..utils.usd_utils import get_stage
from ..utils.usd_conversion_utils import ue_loc_to_usd


def set_prim_transform(stage_path: str, prim_path: str,
                       translate: list | None = None,
                       rotate: "Gf.Quatf | None" = None,
                       scale: list | None = None,
                       convert_from_ue: bool = True,
                       save: bool = True) -> bool:
    """
    Set TRS on prim_path. Any None arg is skipped. Existing ops of the same
    type are updated; otherwise added.

    Args:
        translate:       [x, y, z] world-space location (UE cm if convert_from_ue).
        rotate:          Gf.Quatf orient.
        scale:           [sx, sy, sz].
        convert_from_ue: If True (default), translate goes through ue_loc_to_usd.
    """
    stage = get_stage(stage_path)
    prim = stage.GetPrimAtPath(prim_path)
    if not prim:
        raise RuntimeError(f"set_prim_transform: no prim at {prim_path}")

    xformable = UsdGeom.Xformable(prim)
    existing_by_type = {op.GetOpType(): op for op in xformable.GetOrderedXformOps()}

    if translate is not None:
        val = ue_loc_to_usd(translate, stage) if convert_from_ue else Gf.Vec3f(*translate)
        op = existing_by_type.get(UsdGeom.XformOp.TypeTranslate) \
             or xformable.AddTranslateOp()
        op.Set(val)

    if rotate is not None:
        op = existing_by_type.get(UsdGeom.XformOp.TypeOrient) \
             or xformable.AddOrientOp()
        op.Set(rotate)

    if scale is not None:
        op = existing_by_type.get(UsdGeom.XformOp.TypeScale) \
             or xformable.AddScaleOp()
        op.Set(Gf.Vec3f(*scale))

    if save:
        stage.GetRootLayer().Save()
    return True
```

## `primlib/set_prim_attrs.py`

```python
"""Generic attribute setter with light type inference."""
from __future__ import annotations
from pxr import Sdf, Gf
from ..utils.usd_utils import get_stage


_TYPE_MAP = {
    bool:  Sdf.ValueTypeNames.Bool,
    int:   Sdf.ValueTypeNames.Int,
    float: Sdf.ValueTypeNames.Float,
    str:   Sdf.ValueTypeNames.String,
    Gf.Vec3f: Sdf.ValueTypeNames.Float3,
    Gf.Vec3d: Sdf.ValueTypeNames.Double3,
    Gf.Quatf: Sdf.ValueTypeNames.Quatf,
}


def set_prim_attrs(stage_path: str, prim_path: str, attrs: dict,
                   save: bool = True) -> bool:
    """
    Set multiple attributes on a prim in one batch. Infers USD type from the
    Python value. Unknown types raise.

    Args:
        attrs: {"attr_name": value, ...}. Values must be one of
               bool/int/float/str/Gf.Vec3f/Gf.Vec3d/Gf.Quatf.
    """
    stage = get_stage(stage_path)
    prim = stage.GetPrimAtPath(prim_path)
    if not prim:
        raise RuntimeError(f"set_prim_attrs: no prim at {prim_path}")

    for name, value in attrs.items():
        type_name = _TYPE_MAP.get(type(value))
        if type_name is None:
            raise ValueError(f"set_prim_attrs: unsupported value type {type(value)} for '{name}'")
        attr = prim.GetAttribute(name)
        if not attr:
            attr = prim.CreateAttribute(name, type_name)
        attr.Set(value)

    if save:
        stage.GetRootLayer().Save()
    return True
```

## `primlib/get_prim_transform.py`

```python
"""Read a prim's local-space transform (translate/rotate/scale)."""
from __future__ import annotations
from pxr import UsdGeom, Usd


def get_prim_transform(stage_path: str, prim_path: str,
                       time_code: float | None = None) -> dict:
    """
    Read local-space xform ops from a prim. Does not compose parents.

    Returns:
        {"translate": [x,y,z] | None,
         "rotate":    {"w": w, "x": x, "y": y, "z": z} | None,
         "scale":     [x,y,z] | None}
    """
    from ..utils.usd_utils import get_stage
    stage = get_stage(stage_path)
    prim = stage.GetPrimAtPath(prim_path)
    if not prim:
        raise RuntimeError(f"get_prim_transform: no prim at {prim_path}")

    xf = UsdGeom.Xformable(prim)
    tc = Usd.TimeCode.Default() if time_code is None else Usd.TimeCode(time_code)

    result = {"translate": None, "rotate": None, "scale": None}
    for op in xf.GetOrderedXformOps():
        t = op.GetOpType()
        v = op.Get(tc)
        if v is None:
            continue
        if t == UsdGeom.XformOp.TypeTranslate:
            result["translate"] = [v[0], v[1], v[2]]
        elif t == UsdGeom.XformOp.TypeOrient:
            q = v
            imag = q.GetImaginary()
            result["rotate"] = {"w": q.GetReal(), "x": imag[0], "y": imag[1], "z": imag[2]}
        elif t == UsdGeom.XformOp.TypeScale:
            result["scale"] = [v[0], v[1], v[2]]
    return result
```

## `primlib/get_prim_bounds.py`

```python
"""Compute world-space bounding box of a prim at a given time."""
from __future__ import annotations
from pxr import UsdGeom, Usd


def get_prim_bounds(stage_path: str, prim_path: str,
                    time_code: float | None = None,
                    purpose_tokens: tuple = ("default", "proxy")) -> dict:
    """
    Returns world-space AABB for the prim.

    Returns:
        {"min": [x,y,z], "max": [x,y,z]} or None if the bbox is empty/invalid.
    """
    from ..utils.usd_utils import get_stage
    stage = get_stage(stage_path)
    prim = stage.GetPrimAtPath(prim_path)
    if not prim:
        raise RuntimeError(f"get_prim_bounds: no prim at {prim_path}")

    tc = Usd.TimeCode.Default() if time_code is None else Usd.TimeCode(time_code)
    cache = UsdGeom.BBoxCache(tc, list(purpose_tokens), useExtentsHint=True)
    bbox = cache.ComputeWorldBound(prim).ComputeAlignedBox()
    if bbox.IsEmpty():
        return None
    mn, mx = bbox.GetMin(), bbox.GetMax()
    return {"min": [mn[0], mn[1], mn[2]], "max": [mx[0], mx[1], mx[2]]}
```

## `primlib/add_asset.py` (refactored orchestrator)

```python
"""Add a USD asset as a payload under /world/{scope}/{type_dir}/."""
from __future__ import annotations
from ..config import get_context
from ..stagelib.gen_unique_asset_name import gen_unique_asset_name
from ..assetlib.get_type_for_asset import get_type_for_asset
from ..assetlib.get_asset_path import get_asset_path
from ..utils.usd_utils import get_stage
from .define_prim import define_prim
from .add_payload import add_payload
from .set_prim_transform import set_prim_transform


def add_asset(stage_path: str, asset_type: str, asset_category: str,
              asset_name: str, location: list) -> bool:
    """
    Orchestrator: resolve type/path, generate unique prim name, define prim,
    add payload, set translate, save once.

    Args:
        stage_path:     Absolute path to the shot/sequence stage .usda.
        asset_type:     "props", "environments", "characters", ...
        asset_category: Asset category under its type.
        asset_name:     Asset name (also used as the inner prim for env assemblies).
        location:       [x,y,z] UE world-space in cm.
    """
    ctx = get_context()
    stage = get_stage(stage_path)

    if asset_type == "environments":
        from ..stagelib.ensure_env_assembly import ensure_env_assembly
        payload_path = ensure_env_assembly(asset_category)
        type_dir = "env"
        inner_prim = f"/{asset_category}"
        asset_id = gen_unique_asset_name(stage, f"/world/{ctx.scope}/{type_dir}", asset_category)
    else:
        type_dir = get_type_for_asset(asset_type)
        payload_path = get_asset_path(ctx.proj, asset_category, asset_type, asset_name)
        inner_prim = f"/{asset_name}"
        asset_id = gen_unique_asset_name(stage, f"/world/{ctx.scope}/{type_dir}", asset_name)

    prim_path = f"/world/{ctx.scope}/{type_dir}/{asset_id}"

    define_prim(stage_path, prim_path, prim_type="Xform", save=False)
    add_payload(str(stage.GetRootLayer().realPath), prim_path,
                str(payload_path), inner_prim, make_relative=False, save=False)
    set_prim_transform(stage_path, prim_path, translate=location,
                       convert_from_ue=True, save=False)
    stage.GetRootLayer().Save()
    return True
```

## `primlib/add_camera.py` (refactored orchestrator)

```python
"""Define a UsdGeomCamera under /world/{scope}/cameras/ with UE-compatible intrinsics."""
from __future__ import annotations
from pxr import Usd, UsdGeom, Gf

from ..config import get_context
from ..stagelib.gen_unique_asset_name import gen_unique_asset_name
from ..utils.usd_utils import get_stage, find_layer
from ..utils.usd_conversion_utils import ue_loc_to_usd, ue_rot_to_usd_cam
from .set_camera_intrinsics import set_camera_intrinsics


# Full-frame cinema defaults; matches UE CineCamera "Full Frame" preset.
_DEFAULT_FOCAL_MM = 35.0
_DEFAULT_H_APERTURE_MM = 36.0
_DEFAULT_V_APERTURE_MM = 24.0


def add_camera(stage_path: str, edit_layer_path: str | None,
               location: list, rotation: Gf.Quatf) -> bool:
    """
    Create a camera prim on the stage and author intrinsics + transform.

    When edit_layer_path is None, authoring goes straight into the root layer.
    When supplied, the camera prim is defined in the layout layer and xform
    opinions + intrinsics land in the edits layer.

    Args:
        stage_path:      Stage root .usda.
        edit_layer_path: Edits layer path, or None to author directly.
        location:        [x,y,z] UE world-space cm.
        rotation:        Gf.Quatf — UE camera orientation.
    """
    ctx = get_context()
    stage = get_stage(stage_path)

    asset_id = gen_unique_asset_name(stage, f"/world/{ctx.scope}/cameras", "camera")
    prim_path = f"/world/{ctx.scope}/cameras/{asset_id}"

    if edit_layer_path:
        lay_layer_path = f"{edit_layer_path.split('_edits.')[0]}.usda"
        lay_layer = find_layer(stage, lay_layer_path)
        edits_layer = find_layer(stage, edit_layer_path)

        with Usd.EditContext(stage, lay_layer):
            UsdGeom.Camera.Define(stage, prim_path)

        with Usd.EditContext(stage, edits_layer):
            set_camera_intrinsics(
                stage_path, prim_path,
                focal_mm=_DEFAULT_FOCAL_MM,
                horizontal_aperture_mm=_DEFAULT_H_APERTURE_MM,
                vertical_aperture_mm=_DEFAULT_V_APERTURE_MM,
                projection=UsdGeom.Tokens.perspective,
                save=False,
            )

            xformable = UsdGeom.Xformable(stage.GetPrimAtPath(prim_path))
            xformable.ClearXformOpOrder()
            t_op = xformable.AddTranslateOp()
            t_op.Set(ue_loc_to_usd(location, stage))
            o_op = xformable.AddOrientOp()
            o_op.Set(ue_rot_to_usd_cam(rotation, stage))
            xformable.SetXformOpOrder([t_op, o_op])

        lay_layer.Save()
        edits_layer.Save()
    else:
        UsdGeom.Camera.Define(stage, prim_path)
        set_camera_intrinsics(
            stage_path, prim_path,
            focal_mm=_DEFAULT_FOCAL_MM,
            horizontal_aperture_mm=_DEFAULT_H_APERTURE_MM,
            vertical_aperture_mm=_DEFAULT_V_APERTURE_MM,
            projection=UsdGeom.Tokens.perspective,
            save=False,
        )

        xformable = UsdGeom.Xformable(stage.GetPrimAtPath(prim_path))
        xformable.ClearXformOpOrder()
        t_op = xformable.AddTranslateOp()
        t_op.Set(ue_loc_to_usd(location, stage))
        o_op = xformable.AddOrientOp()
        o_op.Set(ue_rot_to_usd_cam(rotation, stage))
        xformable.SetXformOpOrder([t_op, o_op])

        stage.GetRootLayer().Save()

    return True
```

## `primlib/add_light.py` (refactored)

```python
"""Add a UsdLux light under /world/{scope}/lightrig/."""
from __future__ import annotations
from pxr import UsdLux, UsdGeom

from ..config import get_context
from ..stagelib.gen_unique_asset_name import gen_unique_asset_name
from ..utils.usd_utils import get_stage
from ..utils.usd_conversion_utils import ue_loc_to_usd

_LIGHT_TYPES = {
    "Disk":     UsdLux.DiskLight,
    "Rect":     UsdLux.RectLight,
    "Distance": UsdLux.DistantLight,
    "Dome":     UsdLux.DomeLight,
    "Sphere":   UsdLux.SphereLight,
}


def add_light(stage_path: str, light_type: str, location: list) -> bool:
    ctx = get_context()
    stage = get_stage(stage_path)

    cls = _LIGHT_TYPES.get(light_type)
    if cls is None:
        return False

    name = gen_unique_asset_name(stage, f"/world/{ctx.scope}/lightrig", light_type.lower())
    prim_path = f"/world/{ctx.scope}/lightrig/{name}"
    light = cls.Define(stage, prim_path)
    light.CreateIntensityAttr(500.0)

    xformable = UsdGeom.Xformable(light.GetPrim())
    xformable.AddTranslateOp().Set(ue_loc_to_usd(location, stage))

    stage.GetRootLayer().Save()
    return True
```

## `primlib/swap_payload.py` (refactored)

```python
"""Replace all payloads on a prim with a single new skeletal-animation payload."""
from __future__ import annotations
from .remove_payload import remove_payload
from .add_payload import add_payload


def swap_payload(layer_path: str, prim_path: str, skel_anim_path: str) -> bool:
    """
    Clear existing payloads on prim_path, then prepend skel_anim_path.
    Saves the layer once (via add_payload).
    """
    remove_payload(layer_path, prim_path, save=False)
    return add_payload(layer_path, prim_path, skel_anim_path,
                       target_prim_path="/", make_relative=True, save=True)
```

## `primlib/remove_payload.py` (gains `save` parameter)

```python
"""Clear all prepended payload items on prim_path in layer_path."""
from __future__ import annotations
from pxr import Sdf


def remove_payload(layer_path: str, prim_path: str, save: bool = True) -> bool:
    layer = Sdf.Layer.FindOrOpen(layer_path)
    if not layer:
        raise RuntimeError(f"remove_payload: cannot open {layer_path}")

    prim_spec = layer.GetPrimAtPath(prim_path)
    if prim_spec is None:
        return False

    prim_spec.payloadList.prependedItems.clear()
    if save:
        layer.Save()
    return True
```

## `primlib/delete_prim.py` (explicit save)

```python
"""Remove a prim from the stage."""
from __future__ import annotations
from ..utils.usd_utils import get_stage


def delete_prim(stage_path: str, prim_path: str, save: bool = True) -> bool:
    stage = get_stage(stage_path)
    if not stage.GetPrimAtPath(prim_path):
        return False
    stage.RemovePrim(prim_path)
    if save:
        stage.GetRootLayer().Save()
    return True
```

## `primlib/duplicate_prim.py`

Keep existing body; add `save: bool = True` parameter and conditional `Save()` call for consistency.

---

# Part 3 — animlib atomics

## `animlib/next_take_version.py`

```python
"""Return the next versioned take filename in takes_dir."""
from __future__ import annotations
import re
from pathlib import Path


def next_take_version(takes_dir: str, prefix: str = "take") -> str:
    """
    Scan takes_dir for files named "{prefix}_vNNN.usda" and return the
    next version string, e.g. "take_v004".

    Args:
        takes_dir: Directory to scan. Does not need to exist.
        prefix:    Filename prefix before _vNNN. Use "vcam" for camera takes,
                   "take" for general animation takes.
    """
    d = Path(takes_dir)
    pattern = re.compile(rf"^{re.escape(prefix)}_v(\d+)\.usda$", re.IGNORECASE)
    nums = []
    if d.exists():
        for f in d.iterdir():
            m = pattern.match(f.name)
            if m:
                nums.append(int(m.group(1)))
    n = max(nums) + 1 if nums else 1
    return f"{prefix}_v{n:03d}"
```

## `animlib/list_takes_for_prim.py`

```python
"""List take .usda files associated with a prim."""
from __future__ import annotations
from pathlib import Path


def list_takes_for_prim(layout_layer_path: str, prim_path: str) -> list[str]:
    """
    Return absolute paths to every .usda file under {layout_dir}/takes/{prim_name}/.
    """
    prim_name = prim_path.strip("/").split("/")[-1]
    takes_dir = Path(layout_layer_path).parent / "takes" / prim_name
    if not takes_dir.exists():
        return []
    return sorted(str(p) for p in takes_dir.iterdir() if p.suffix.lower() == ".usda")
```

## `animlib/get_active_take.py`

```python
"""Return the currently-active take file for a prim on the given layout layer, if any."""
from __future__ import annotations
import os
from pxr import Sdf


def get_active_take(layout_layer_path: str, prim_path: str) -> str | None:
    """
    A take is "active" if its relative path sits in layout_layer's subLayerPaths
    AND lives in the takes/{prim_name}/ directory.

    Returns the absolute take path or None.
    """
    layer = Sdf.Layer.FindOrOpen(layout_layer_path)
    if not layer:
        return None

    prim_name = prim_path.strip("/").split("/")[-1]
    expected_dir = f"takes/{prim_name}/"

    for rel in layer.subLayerPaths:
        if expected_dir in rel.replace("\\", "/"):
            return os.path.abspath(
                os.path.join(os.path.dirname(layout_layer_path), rel)
            )
    return None
```

## `animlib/save_animation.py` (refactored orchestrator)

```python
"""Author VCam animation samples into a take file and activate the take."""
from __future__ import annotations
import os
from pathlib import Path
from pxr import Sdf

from ..primlib.build_prim_hierarchy_over import build_prim_hierarchy_over
from ..primlib.set_time_sampled_attr import set_time_sampled_attr
from ..primlib.set_xform_op_order import set_xform_op_order
from ..stagelib.create_or_open_layer import create_or_open_layer
from ..stagelib.add_sublayer import add_sublayer
from ..stagelib.flatten_stage_for_clip import flatten_stage_for_clip
from ..utils.usd_utils import get_stage
from ..utils.usd_conversion_utils import ue_loc_to_usd, ue_rot_to_usd_cam
from ..utils.ue_bridge import reload_stage_actor_root
from .next_take_version import next_take_version


def save_animation(stage_path: str, layout_layer_path: str, prim_path: str,
                   t_anim_data: dict, r_anim_data: dict) -> str:
    """
    Write VCam time-sampled xform overrides to a new take file, activate it,
    then re-flatten the layout for value-clip playback.

    Args:
        stage_path:        Stage root .usda (needed for axis-aware conversion).
        layout_layer_path: Layout layer .usda (take dir lives alongside).
        prim_path:         Prim being animated, e.g. "/world/sq01/cameras/camera1".
        t_anim_data:       {int frame: Gf.Vec3f} translation samples (UE world-space).
        r_anim_data:       {int frame: Gf.Quatf} orient samples (UE camera space).

    Returns:
        Absolute path to the created take .usda.
    """
    stage = get_stage(stage_path)

    prim_name = prim_path.strip("/").split("/")[-1]
    takes_dir = Path(layout_layer_path).parent / "takes" / prim_name
    takes_dir.mkdir(parents=True, exist_ok=True)

    take_name = next_take_version(str(takes_dir), prefix="vcam")
    take_path = takes_dir / f"{take_name}.usda"

    create_or_open_layer(str(take_path))
    build_prim_hierarchy_over(str(take_path), prim_path, save=False)

    translate_samples = {int(tc): ue_loc_to_usd(v, stage) for tc, v in t_anim_data.items()}
    orient_samples    = {int(tc): ue_rot_to_usd_cam(v, stage) for tc, v in r_anim_data.items()}

    set_time_sampled_attr(str(take_path), prim_path,
                          "xformOp:translate", "Double3",
                          translate_samples, interpolation="linear", save=False)
    set_time_sampled_attr(str(take_path), prim_path,
                          "xformOp:orient", "Quatf",
                          orient_samples, interpolation="linear", save=False)
    set_xform_op_order(str(take_path), prim_path,
                       ["xformOp:translate", "xformOp:orient"], save=True)

    take_rel = os.path.relpath(str(take_path), os.path.dirname(layout_layer_path)).replace("\\", "/")
    layout_lyr = Sdf.Layer.FindOrOpen(layout_layer_path)
    if take_rel not in list(layout_lyr.subLayerPaths):
        with reload_stage_actor_root():
            add_sublayer(layout_layer_path, str(take_path), index=0, save=True)
        flatten_stage_for_clip(layout_layer_path)

    return str(take_path)
```

## `animlib/activate_take.py` (refactored)

```python
"""Activate an existing take: insert it as layout sublayer[0]."""
from __future__ import annotations
import os
from pxr import Sdf
from ..stagelib.add_sublayer import add_sublayer
from ..utils.ue_bridge import reload_stage_actor_root


def activate_take(layout_layer_path: str, take_file_path: str) -> None:
    layout_lyr = Sdf.Layer.FindOrOpen(layout_layer_path)
    if not layout_lyr:
        raise RuntimeError(f"activate_take: cannot open {layout_layer_path}")

    rel = os.path.relpath(take_file_path, os.path.dirname(layout_layer_path)).replace("\\", "/")
    if rel in list(layout_lyr.subLayerPaths):
        return

    with reload_stage_actor_root():
        add_sublayer(layout_layer_path, take_file_path, index=0, save=True)
```

## `animlib/deactivate_take.py` (refactored)

```python
"""Deactivate a take: remove its path from layout sublayers."""
from __future__ import annotations
import os
from pxr import Sdf
from ..utils.ue_bridge import reload_stage_actor_root


def deactivate_take(layout_layer_path: str, take_file_path: str) -> None:
    layout_lyr = Sdf.Layer.FindOrOpen(layout_layer_path)
    if not layout_lyr:
        raise RuntimeError(f"deactivate_take: cannot open {layout_layer_path}")

    rel = os.path.relpath(take_file_path, os.path.dirname(layout_layer_path)).replace("\\", "/")
    paths = list(layout_lyr.subLayerPaths)
    if rel not in paths:
        return

    with reload_stage_actor_root():
        paths.remove(rel)
        layout_lyr.subLayerPaths = paths
        layout_lyr.Save()
```

## `animlib/create_anim_take.py` (refactored)

```python
"""Create a take .usda that payloads an animation cache onto a prim."""
from __future__ import annotations
from pathlib import Path

from ..primlib.build_prim_hierarchy_over import build_prim_hierarchy_over
from ..primlib.add_payload import add_payload
from ..stagelib.create_or_open_layer import create_or_open_layer
from .next_take_version import next_take_version


def create_anim_take(layout_layer_path: str, prim_path: str,
                     anim_file_path: str) -> str:
    """
    Returns absolute path to the created take .usda.
    """
    layout_dir = Path(layout_layer_path).parent
    prim_name = prim_path.strip("/").split("/")[-1]

    takes_dir = layout_dir / "takes" / prim_name
    takes_dir.mkdir(parents=True, exist_ok=True)

    take_name = next_take_version(str(takes_dir), prefix="take")
    take_path = takes_dir / f"{take_name}.usda"

    create_or_open_layer(str(take_path))
    build_prim_hierarchy_over(str(take_path), prim_path, save=False)
    add_payload(str(take_path), prim_path, anim_file_path,
                target_prim_path=f"/{prim_name}",
                make_relative=True, save=True)
    return str(take_path)
```

## `animlib/load_skel_anim_to_layer.py` (refactored)

```python
"""Payload a skeletal animation cache onto a prim in a specific layer."""
from __future__ import annotations
from ..primlib.build_prim_hierarchy_over import build_prim_hierarchy_over
from ..primlib.add_payload import add_payload
from ..stagelib.create_or_open_layer import create_or_open_layer


def load_skel_anim_to_layer(layer_path: str, prim_path: str,
                            skel_anim_path: str) -> bool:
    create_or_open_layer(layer_path)
    build_prim_hierarchy_over(layer_path, prim_path, save=False)
    add_payload(layer_path, prim_path, skel_anim_path,
                target_prim_path="/", make_relative=True, save=True)
    return True
```

---

# Part 4 — stagelib atomics

## `stagelib/create_stage_file.py`

```python
"""Create a new .usda stage file, refusing to overwrite."""
from __future__ import annotations
from pathlib import Path
from pxr import Usd


def create_stage_file(stage_path: str, overwrite: bool = False) -> str:
    """
    Wrap Usd.Stage.CreateNew with an overwrite guard.
    Returns the stage_path on success.
    """
    p = Path(stage_path)
    if p.exists() and not overwrite:
        raise RuntimeError(f"create_stage_file: stage already exists at {stage_path}")
    if p.exists() and overwrite:
        p.unlink()
    p.parent.mkdir(parents=True, exist_ok=True)

    stage = Usd.Stage.CreateNew(stage_path)
    if not stage:
        raise RuntimeError(f"create_stage_file: could not create stage at {stage_path}")
    stage.GetRootLayer().Save()
    return stage_path
```

## `stagelib/create_or_open_layer.py`

```python
"""Create a .usda layer if missing, or open existing, and return its identifier."""
from __future__ import annotations
from pathlib import Path
from pxr import Sdf


def create_or_open_layer(layer_path: str) -> str:
    """Idempotent layer creation. Returns the absolute layer_path."""
    p = Path(layer_path)
    p.parent.mkdir(parents=True, exist_ok=True)

    if p.exists():
        layer = Sdf.Layer.FindOrOpen(layer_path)
    else:
        layer = Sdf.Layer.CreateNew(layer_path)
        if layer:
            layer.Save()

    if not layer:
        raise RuntimeError(f"create_or_open_layer: could not create/open {layer_path}")
    return layer_path
```

## `stagelib/add_sublayer.py`

```python
"""Insert a sublayer path into a parent layer at the given index."""
from __future__ import annotations
import os
from pxr import Sdf


def add_sublayer(parent_layer_path: str, sublayer_path: str,
                 index: int = 0, make_relative: bool = True,
                 save: bool = True) -> bool:
    """
    Insert sublayer_path into parent_layer_path's subLayerPaths at index.
    index=-1 appends to the end.
    No-ops (and returns False) if the entry is already present.
    """
    parent = Sdf.Layer.FindOrOpen(parent_layer_path)
    if not parent:
        raise RuntimeError(f"add_sublayer: cannot open parent layer {parent_layer_path}")

    if make_relative and os.path.isabs(sublayer_path):
        entry = os.path.relpath(sublayer_path, os.path.dirname(parent_layer_path)).replace("\\", "/")
    else:
        entry = sublayer_path

    if entry in list(parent.subLayerPaths):
        return False

    with Sdf.ChangeBlock():
        if index == -1:
            parent.subLayerPaths.append(entry)
        else:
            parent.subLayerPaths.insert(index, entry)
    if save:
        parent.Save()
    return True
```

## `stagelib/set_stage_metadata.py`

```python
"""Set upAxis / metersPerUnit / fps on a stage."""
from __future__ import annotations
from pxr import UsdGeom
from ..utils.usd_utils import get_stage


def set_stage_metadata(stage_path: str, up_axis: str = "Y",
                       meters_per_unit: float = 1.0,
                       fps: float = 24.0, save: bool = True) -> bool:
    stage = get_stage(stage_path)

    axis_token = UsdGeom.Tokens.y if up_axis.upper() == "Y" else UsdGeom.Tokens.z
    UsdGeom.SetStageUpAxis(stage, axis_token)
    UsdGeom.SetStageMetersPerUnit(stage, meters_per_unit)
    stage.SetTimeCodesPerSecond(fps)
    stage.SetFramesPerSecond(fps)

    if save:
        stage.GetRootLayer().Save()
    return True
```

## `stagelib/set_stage_timecodes.py`

```python
"""Set startTimeCode / endTimeCode on a stage."""
from __future__ import annotations
from ..utils.usd_utils import get_stage


def set_stage_timecodes(stage_path: str, start: float, end: float,
                        save: bool = True) -> bool:
    stage = get_stage(stage_path)
    stage.SetStartTimeCode(float(start))
    stage.SetEndTimeCode(float(end))
    if save:
        stage.GetRootLayer().Save()
    return True
```

## `stagelib/set_default_prim.py`

```python
"""Set the stage's defaultPrim metadata."""
from __future__ import annotations
from ..utils.usd_utils import get_stage


def set_default_prim(stage_path: str, prim_path: str, save: bool = True) -> bool:
    stage = get_stage(stage_path)
    prim = stage.GetPrimAtPath(prim_path)
    if not prim:
        raise RuntimeError(f"set_default_prim: no prim at {prim_path}")
    stage.SetDefaultPrim(prim)
    if save:
        stage.GetRootLayer().Save()
    return True
```

## `stagelib/create_scope_hierarchy.py`

```python
"""Author the canonical /world/{scope}/{chr,prp,env,cameras,lightrig} Scope tree."""
from __future__ import annotations
from ..utils.usd_utils import get_stage


def create_scope_hierarchy(stage_path: str, scope: str,
                           children: tuple = ("chr", "prp", "env", "cameras", "lightrig"),
                           save: bool = True) -> str:
    """
    Define /world and /world/{scope}/{child} Scope prims.
    Returns the /world prim path.
    """
    stage = get_stage(stage_path)
    stage.DefinePrim("/world", "Scope")
    stage.DefinePrim(f"/world/{scope}", "Scope")
    for c in children:
        stage.DefinePrim(f"/world/{scope}/{c}", "Scope")
    if save:
        stage.GetRootLayer().Save()
    return "/world"
```

## `stagelib/create_stage.py` (refactored orchestrator, fixes latent bug)

```python
"""Create a new shot/sequence stage with the standard scope hierarchy."""
from __future__ import annotations

from ..config import get_context
from .create_stage_file import create_stage_file
from .create_scope_hierarchy import create_scope_hierarchy
from .set_stage_metadata import set_stage_metadata
from .set_default_prim import set_default_prim


def create_stage(stage_path: str,
                 environment: str | None = None,
                 characters: list[str] | None = None) -> bool:
    """
    Create a stage, set metadata, author /world/{scope}/... and optionally
    seed environment/characters as payloads.
    """
    ctx = get_context()

    create_stage_file(stage_path, overwrite=False)
    create_scope_hierarchy(stage_path, ctx.scope, save=False)
    set_default_prim(stage_path, "/world", save=False)
    set_stage_metadata(stage_path, up_axis="Y", meters_per_unit=1.0, fps=24.0, save=True)

    if environment or characters:
        from ..primlib.add_asset import add_asset
        if environment:
            add_asset(stage_path, "environments", environment, environment, [0, 0, 0])
        if characters:
            for char_name in characters:
                cat, code = char_name.split("|")
                add_asset(stage_path, "characters", cat, code, [0, 0, 0])

    return True
```

## `stagelib/create_shot.py` (refactored orchestrator)

```python
"""Create (or open) the layer stack for a shot."""
from __future__ import annotations

import os
from pathlib import Path

from ..utils.version_utils import get_latest_version
from .create_or_open_layer import create_or_open_layer
from .add_sublayer import add_sublayer
from .set_stage_metadata import set_stage_metadata
from .set_stage_timecodes import set_stage_timecodes


def create_shot(proj_root: str, shot_name: str,
                start_frame: int = 1001, end_frame: int = 1120,
                fps: float = 24.0) -> str:
    """
    Build the shot-root / layout / edits layer stack for a shot and return
    the shot root .usda path.
    """
    proj_root = os.environ.get("PROJECTS_ROOT_DIR", "") if proj_root == "" else proj_root
    proj     = os.environ.get("MVL_PROJECT", "")
    seq_name = os.environ.get("MVL_SCOPE", "")
    if not (proj_root and proj and seq_name):
        raise RuntimeError(
            f"create_shot: required env vars not set. "
            f"PROJECTS_ROOT_DIR={proj_root!r} MVL_PROJECT={proj!r} MVL_SCOPE={seq_name!r}"
        )

    shot_root = Path(proj_root) / proj / "publish" / "sequences" / seq_name / shot_name
    lay_base  = shot_root / "lay" / "layout"
    version   = get_latest_version(lay_base) or "v001"
    lay_dir   = lay_base / version

    sht_path    = shot_root / f"{seq_name}_{shot_name}.usda"
    lay_path    = lay_dir   / f"{seq_name}_{shot_name}_lay_{version}.usda"
    edits_path  = lay_dir   / f"{seq_name}_{shot_name}_lay_{version}_edits.usda"
    master_path = (
        Path(proj_root) / proj / "publish" / "sequences" / seq_name
        / "master" / "lay" / "layout" / f"{seq_name}_master.usda"
    )

    create_or_open_layer(str(edits_path))
    create_or_open_layer(str(lay_path))
    add_sublayer(str(lay_path), str(edits_path), index=0, save=True)

    create_or_open_layer(str(sht_path))
    add_sublayer(str(sht_path), str(lay_path), index=0, save=False)
    add_sublayer(str(sht_path), str(master_path), index=-1, save=True)

    set_stage_metadata(str(sht_path), up_axis="Y", meters_per_unit=1.0, fps=fps, save=False)
    set_stage_timecodes(str(sht_path), start=start_frame, end=end_frame, save=True)

    print(f"create_shot: layer stack built at {sht_path}")
    return sht_path.as_posix()
```

## `stagelib/update_master_clips.py`

Refactored per `camera_and_master_clips_refactor.md` Part B — that in-flight plan decomposes this into `stagelib/master_clips/` helpers. When landing that plan, use the new atomics from this refactor (`create_or_open_layer`, `set_stage_metadata`, `set_stage_timecodes`, `set_default_prim`).

## `stagelib/ensure_env_assembly.py` / `flatten_stage_for_clip.py` / `gen_unique_asset_name.py` / `remove_sublayer.py` / `save_root_layer.py`

Unchanged — already atomic.

---

# Part 5 — querylib (all new / placeholders filled)

## `querylib/list_prims.py`

```python
"""Enumerate prims in the composed stage, optionally filtered by type and subtree."""
from __future__ import annotations
from ..utils.usd_utils import get_stage


def list_prims(stage_path: str, type_name: str | None = None,
               path_prefix: str = "/") -> list[str]:
    """
    Walk the stage under path_prefix and return prim paths.

    Args:
        type_name: If given, only prims whose GetTypeName() matches (e.g. "Camera", "Mesh").
    """
    stage = get_stage(stage_path)
    start = stage.GetPrimAtPath(path_prefix) if path_prefix != "/" else stage.GetPseudoRoot()
    out = []
    for p in start.GetAllChildren() if start == stage.GetPseudoRoot() else [start]:
        for d in [p] + list(p.GetAllDescendants()):
            if not d.IsValid() or d == stage.GetPseudoRoot():
                continue
            if type_name is None or d.GetTypeName() == type_name:
                out.append(str(d.GetPath()))
    return out
```

## `querylib/find_prims_by_name.py`

```python
"""Find prims by glob on their leaf name."""
from __future__ import annotations
import fnmatch
from ..utils.usd_utils import get_stage


def find_prims_by_name(stage_path: str, name_glob: str) -> list[str]:
    stage = get_stage(stage_path)
    out = []
    for prim in stage.Traverse():
        if fnmatch.fnmatch(prim.GetName(), name_glob):
            out.append(str(prim.GetPath()))
    return out
```

## `querylib/get_stage_bounds.py`

```python
"""World-space AABB of the whole stage."""
from __future__ import annotations
from pxr import UsdGeom, Usd
from ..utils.usd_utils import get_stage


def get_stage_bounds(stage_path: str, time_code: float | None = None) -> dict | None:
    stage = get_stage(stage_path)
    tc = Usd.TimeCode.Default() if time_code is None else Usd.TimeCode(time_code)
    cache = UsdGeom.BBoxCache(tc, ["default", "proxy"], useExtentsHint=True)
    bbox = cache.ComputeWorldBound(stage.GetPseudoRoot()).ComputeAlignedBox()
    if bbox.IsEmpty():
        return None
    mn, mx = bbox.GetMin(), bbox.GetMax()
    return {"min": [mn[0], mn[1], mn[2]], "max": [mx[0], mx[1], mx[2]]}
```

## `querylib/get_distance_between.py`

```python
"""Euclidean distance between the world-space origins of two prims."""
from __future__ import annotations
from pxr import UsdGeom, Usd, Gf
from ..utils.usd_utils import get_stage


def get_distance_between(stage_path: str, prim_a: str, prim_b: str,
                         time_code: float | None = None) -> float:
    stage = get_stage(stage_path)
    tc = Usd.TimeCode.Default() if time_code is None else Usd.TimeCode(time_code)
    a = stage.GetPrimAtPath(prim_a)
    b = stage.GetPrimAtPath(prim_b)
    if not a or not b:
        raise RuntimeError(f"get_distance_between: missing prim(s) a={bool(a)} b={bool(b)}")

    xc = UsdGeom.XformCache(tc)
    pa = xc.GetLocalToWorldTransform(a).ExtractTranslation()
    pb = xc.GetLocalToWorldTransform(b).ExtractTranslation()
    return float((Gf.Vec3d(pa) - Gf.Vec3d(pb)).GetLength())
```

## `querylib/get_look_at_angle.py`

```python
"""Yaw/pitch (degrees) from one prim's origin to look at another."""
from __future__ import annotations
import math
from pxr import UsdGeom, Usd, Gf
from ..utils.usd_utils import get_stage


def get_look_at_angle(stage_path: str, from_prim: str, to_prim: str,
                      time_code: float | None = None) -> dict:
    stage = get_stage(stage_path)
    tc = Usd.TimeCode.Default() if time_code is None else Usd.TimeCode(time_code)
    a = stage.GetPrimAtPath(from_prim)
    b = stage.GetPrimAtPath(to_prim)
    if not a or not b:
        raise RuntimeError("get_look_at_angle: missing prim(s)")

    xc = UsdGeom.XformCache(tc)
    pa = xc.GetLocalToWorldTransform(a).ExtractTranslation()
    pb = xc.GetLocalToWorldTransform(b).ExtractTranslation()
    d = Gf.Vec3d(pb) - Gf.Vec3d(pa)

    up_is_y = UsdGeom.GetStageUpAxis(stage) == UsdGeom.Tokens.y
    if up_is_y:
        yaw   = math.degrees(math.atan2(d[0], -d[2]))
        pitch = math.degrees(math.atan2(d[1], math.hypot(d[0], d[2])))
    else:
        yaw   = math.degrees(math.atan2(d[1], d[0]))
        pitch = math.degrees(math.atan2(d[2], math.hypot(d[0], d[1])))
    return {"yaw_deg": yaw, "pitch_deg": pitch}
```

## `querylib/is_facing.py`

```python
"""Is from_prim's forward axis pointing at to_prim within tolerance?"""
from __future__ import annotations
import math
from pxr import UsdGeom, Usd, Gf
from ..utils.usd_utils import get_stage


def is_facing(stage_path: str, from_prim: str, to_prim: str,
              tolerance_deg: float = 30.0,
              time_code: float | None = None) -> bool:
    stage = get_stage(stage_path)
    tc = Usd.TimeCode.Default() if time_code is None else Usd.TimeCode(time_code)
    a = stage.GetPrimAtPath(from_prim)
    b = stage.GetPrimAtPath(to_prim)
    if not a or not b:
        raise RuntimeError("is_facing: missing prim(s)")

    xc = UsdGeom.XformCache(tc)
    m_a = xc.GetLocalToWorldTransform(a)
    p_a = m_a.ExtractTranslation()
    p_b = xc.GetLocalToWorldTransform(b).ExtractTranslation()

    rot = m_a.ExtractRotationMatrix()
    fwd = Gf.Vec3d(rot[0][2], rot[1][2], rot[2][2]) * -1.0
    to  = (Gf.Vec3d(p_b) - Gf.Vec3d(p_a)).GetNormalized()

    dot = max(-1.0, min(1.0, fwd.GetNormalized() * to))
    angle = math.degrees(math.acos(dot))
    return angle <= tolerance_deg
```

## `querylib/do_raycast.py`

```python
"""Ray vs. stage AABBs — coarse first-hit using BBoxCache."""
from __future__ import annotations
from pxr import UsdGeom, Usd, Gf
from ..utils.usd_utils import get_stage


def do_raycast(stage_path: str, origin: list, direction: list,
               max_dist: float = 1e6,
               time_code: float | None = None) -> dict | None:
    """
    Coarse raycast against world-space prim AABBs. Returns the closest hit
    along the ray direction, or None.

    This is AABB-level, not mesh-level — intended for agent spatial
    reasoning ("what asset is generally in front of the camera?"),
    not for sub-mesh precision queries.

    Returns:
        {"prim": str, "distance": float, "position": [x,y,z]} | None
    """
    stage = get_stage(stage_path)
    tc = Usd.TimeCode.Default() if time_code is None else Usd.TimeCode(time_code)
    cache = UsdGeom.BBoxCache(tc, ["default", "proxy"], useExtentsHint=True)

    o = Gf.Vec3d(*origin)
    d = Gf.Vec3d(*direction).GetNormalized()

    best = None
    for prim in stage.Traverse():
        if not prim.IsA(UsdGeom.Imageable):
            continue
        bbox = cache.ComputeWorldBound(prim).ComputeAlignedBox()
        if bbox.IsEmpty():
            continue
        t = _ray_aabb(o, d, bbox)
        if t is not None and 0.0 <= t <= max_dist:
            if best is None or t < best[0]:
                best = (t, prim)
    if best is None:
        return None
    t, prim = best
    hit = o + d * t
    return {"prim": str(prim.GetPath()), "distance": float(t),
            "position": [hit[0], hit[1], hit[2]]}


def _ray_aabb(o: Gf.Vec3d, d: Gf.Vec3d, bbox) -> float | None:
    """Slab method. Returns tmin of the entry intersection, or None."""
    mn, mx = bbox.GetMin(), bbox.GetMax()
    tmin, tmax = -1e30, 1e30
    for i in range(3):
        if abs(d[i]) < 1e-12:
            if o[i] < mn[i] or o[i] > mx[i]:
                return None
            continue
        t1 = (mn[i] - o[i]) / d[i]
        t2 = (mx[i] - o[i]) / d[i]
        if t1 > t2:
            t1, t2 = t2, t1
        tmin = max(tmin, t1)
        tmax = min(tmax, t2)
        if tmin > tmax:
            return None
    return max(tmin, 0.0)
```

---

# Part 6 — utils additions

## `utils/ue_bridge.py` (new)

```python
"""Unreal Engine editor interop helpers — kept OUT of atomic modules."""
from __future__ import annotations
from contextlib import contextmanager

import unreal  # only imported when caller actually needs UE


def find_stage_actor():
    """Return the current AUsdStageActor in the level, or None."""
    try:
        for actor in unreal.EditorLevelLibrary.get_all_level_actors():
            if isinstance(actor, unreal.UsdStageActor):
                return actor
    except Exception:
        pass
    return None


@contextmanager
def reload_stage_actor_root():
    """
    Detach the stage actor's RootLayer while the `with` block runs, then
    schedule a slate-post-tick callback to re-attach it. This forces UE to
    recompose the stage after we mutate sublayers inside the block.

    No-op if no stage actor is present (e.g. headless).
    """
    actor = find_stage_actor()
    saved_root = None
    if actor:
        saved_root = actor.get_editor_property("RootLayer")
        actor.set_editor_property("RootLayer", "")
    try:
        yield
    finally:
        if actor and saved_root:
            def _reattach(dt, _a=actor, _r=saved_root):
                _a.set_editor_property("RootLayer", _r)
            unreal.register_slate_post_tick_callback(_reattach)
```

## `utils/usd_conversion_utils.py` (additions only — existing code unchanged)

```python
# Append to the existing file:

def ue_mm_to_usd_length(mm: float, stage) -> float:
    """
    Convert a UE millimeter measurement to the "tenths of scene unit" scalar
    expected by UsdGeomCamera's focalLength / {horizontal,vertical}Aperture.

    USD spec: these attributes live in "tenths of scene unit" regardless of
    stage metersPerUnit. The conversion from mm is:
        tenths_of_unit = mm / (metersPerUnit * 100)
    (i.e. mm -> m -> scene-unit -> tenths-of-unit)
    """
    from pxr import UsdGeom
    return mm / (UsdGeom.GetStageMetersPerUnit(stage) * 100.0)


def usd_length_to_ue_mm(usd_len: float, stage) -> float:
    """Inverse of ue_mm_to_usd_length — for reading USD cameras back to UE."""
    from pxr import UsdGeom
    return usd_len * UsdGeom.GetStageMetersPerUnit(stage) * 100.0
```

---

# Part 7 — `.pyi` generator

## `tools/__init__.py`

Empty. Required so `tools` is a package. **Important:** `tools` is not in `_LIBS`, so nothing inside it is dispatchable.

## `tools/gen_theatre_api.py`

```python
"""
Generate theatre_api.pyi from every dispatchable module.

Walks the same _LIBS as theatre_dispatch._build_index(). Imports each module,
introspects the function whose name matches the module stem, and emits a
stub with converted pxr type hints and the function's docstring.

Run from the UE Python console:
    from scripts.tools.gen_theatre_api import generate
    generate()

Also invoked automatically by theatre_dispatch on import if any lib module's
mtime is newer than theatre_api.pyi.
"""
from __future__ import annotations

import importlib
import inspect
import pkgutil
import textwrap
from pathlib import Path

_LIBS = ("primlib", "animlib", "assetlib", "querylib", "stagelib")

# Map annotation strings to agent-safe Any + wire-format hint.
_PXR_HINTS = {
    "Gf.Vec3f":  ('Any', 'vec3: {"__type__":"vec3","x":float,"y":float,"z":float}'),
    "Gf.Vec3d":  ('Any', 'vec3 (double)'),
    "Gf.Quatf":  ('Any', 'quatf: {"__type__":"quatf","w":float,"x":float,"y":float,"z":float}'),
    "Sdf.Layer": ('Any', 'Sdf.Layer (internal)'),
}

_HEADER = """# theatre_api.pyi — AUTO-GENERATED by scripts/tools/gen_theatre_api.py
# Do not edit by hand. Re-run the generator after any lib module changes.
#
# This stub enumerates every command dispatchable through theatre_dispatch().
# pxr types are emitted as `Any` with a JSON wire-format comment because
# the agent produces JSON, not pxr Python objects.

from typing import Any
"""


def _iter_dispatchable_modules():
    for lib in _LIBS:
        try:
            pkg = importlib.import_module(f"scripts.{lib}")
        except ModuleNotFoundError:
            continue
        for modinfo in pkgutil.iter_modules(pkg.__path__):
            name = modinfo.name
            if name.startswith("_"):
                continue
            yield lib, name, f"scripts.{lib}.{name}"


def _format_annotation(ann) -> tuple[str, str | None]:
    """Return (rendered_type, optional_wire_comment)."""
    if ann is inspect.Parameter.empty:
        return "Any", None
    s = str(ann).replace("<class '", "").replace("'>", "")
    for key, (repl, hint) in _PXR_HINTS.items():
        if key in s:
            return repl, hint
    if ann in (str, int, float, bool, list, dict):
        return ann.__name__, None
    if s.startswith("typing."):
        return s.replace("typing.", ""), None
    return s, None


def _format_default(default) -> str:
    if default is inspect.Parameter.empty:
        return ""
    return f" = {default!r}"


def _render_function(fn, cmd_name: str) -> str:
    sig = inspect.signature(fn)
    parts = []
    comments = []
    for name, param in sig.parameters.items():
        if name == "self":
            continue
        rendered, hint = _format_annotation(param.annotation)
        default_str = _format_default(param.default)
        if hint:
            comments.append((name, hint))
        parts.append(f"    {name}: {rendered}{default_str},")

    ret_rendered, _ = _format_annotation(sig.return_annotation)

    body = [f"def {cmd_name}("]
    body += parts
    body.append(f") -> {ret_rendered}:")

    doc = inspect.getdoc(fn) or ""
    if doc:
        indented = textwrap.indent(doc, "    ")
        body.append(f'    """')
        for line in indented.splitlines():
            body.append(line)
        body.append(f'    """')
    if comments:
        body.append("    # Wire-format hints:")
        for name, hint in comments:
            body.append(f"    # - {name}: {hint}")
    body.append("    ...")
    return "\n".join(body) + "\n\n"


def generate(output_path: str | None = None) -> str:
    """Generate and write theatre_api.pyi. Returns the absolute output path."""
    if output_path is None:
        out = Path(__file__).resolve().parent.parent / "theatre_api.pyi"
    else:
        out = Path(output_path)

    blocks = [_HEADER, "\n"]
    for lib, name, dotted in sorted(_iter_dispatchable_modules()):
        try:
            module = importlib.import_module(dotted)
        except Exception as e:
            blocks.append(f"# SKIP {dotted}: {e}\n\n")
            continue
        fn = getattr(module, name, None)
        if not callable(fn):
            continue
        try:
            blocks.append(f"# --- {lib}.{name} ---\n")
            blocks.append(_render_function(fn, name))
        except Exception as e:
            blocks.append(f"# FAILED to render {dotted}: {e}\n\n")

    out.write_text("".join(blocks), encoding="utf-8")
    return str(out)


def is_stale() -> bool:
    """True iff any lib module mtime is newer than theatre_api.pyi."""
    out = Path(__file__).resolve().parent.parent / "theatre_api.pyi"
    if not out.exists():
        return True
    stub_mtime = out.stat().st_mtime

    scripts_root = Path(__file__).resolve().parent.parent
    for lib in _LIBS:
        lib_dir = scripts_root / lib
        if not lib_dir.exists():
            continue
        for f in lib_dir.iterdir():
            if f.suffix == ".py" and not f.name.startswith("_"):
                if f.stat().st_mtime > stub_mtime:
                    return True
    return False
```

---

# Part 8 — Example `theatre_api.pyi` output (excerpt)

After first generation the committed stub looks approximately like:

```python
# theatre_api.pyi — AUTO-GENERATED by scripts/tools/gen_theatre_api.py
# Do not edit by hand. Re-run the generator after any lib module changes.

from typing import Any


# --- primlib.add_asset ---
def add_asset(
    stage_path: str,
    asset_type: str,
    asset_category: str,
    asset_name: str,
    location: list,
) -> bool:
    """
    Orchestrator: resolve type/path, generate unique prim name, define prim,
    add payload, set translate, save once.
    ...
    """
    ...

# --- primlib.add_camera ---
def add_camera(
    stage_path: str,
    edit_layer_path: str | None,
    location: list,
    rotation: Any,
) -> bool:
    """
    Create a camera prim on the stage and author intrinsics + transform.
    ...
    """
    # Wire-format hints:
    # - rotation: quatf: {"__type__":"quatf","w":float,"x":float,"y":float,"z":float}
    ...

# --- primlib.set_camera_intrinsics ---
def set_camera_intrinsics(
    stage_path: str,
    prim_path: str,
    focal_mm: float = None,
    horizontal_aperture_mm: float = None,
    vertical_aperture_mm: float = None,
    projection: str = None,
    save: bool = True,
) -> bool:
    """
    Author camera intrinsics on a UsdGeomCamera prim using UE millimeter inputs.
    ...
    """
    ...

# ... one block per dispatchable command, alphabetized by lib.name ...
```

---

# Verification

Each phase is its own commit. Don't advance until the prior phase verifies.

### Phase 1: dispatch refactor in isolation

1. Replace `theatre_dispatch.py` with the Part 1 code. Do not touch any lib files yet.
2. From the UE Python console:
   ```python
   from scripts.theatre_dispatch import theatre_dispatch
   import base64, json
   def call(cmd, args=None, kwargs=None):
       p = {"cmd": cmd, "args": args or [], "kwargs": kwargs or {}}
       return theatre_dispatch(base64.b64encode(json.dumps(p).encode()).decode())
   ```
3. Run each of the existing 22 commands with representative inputs — every one must resolve and execute identically to pre-refactor behavior.
4. Verify `Theatre.ExecutePythonCmd` console command works unchanged (C++ integration).
5. Collision check: temporarily copy `primlib/add_camera.py` to `stagelib/add_camera.py` → reimport → dispatch `"add_camera"` must raise with candidate list → `"primlib.add_camera"` must still resolve. Delete the copy.
6. Namespaced filter check: add `stagelib/_internal_helper.py` with a callable → dispatch `"_internal_helper"` must raise "unknown command". Delete.

### Phase 2: atomic extraction, one compound at a time

Order — simplest decomposition first:
1. **save_animation** — record a VCam take in sq01/sh001, confirm `takes/camera1/vcam_v00N.usda` is authored with translate + orient time samples, take activates, UE plays the animation back.
2. **create_stage** + **create_shot** — create a new shot (e.g. `sq99/sh001`) with an environment. Diff the resulting `.usda` files against a pre-refactor backup (`Sdf.Layer.ExportToString()` comparison).
3. **add_asset** + **add_camera** — add chars, props, envs, cameras via the Theatre UI. Confirm payloads resolve. Camera specifically: inspect the authored USD for `horizontalAperture`, `verticalAperture`, `focalLength`, `xformOpOrder`, translate, orient. Confirm Houdini shows the camera at matching FOV.
4. **activate_take** / **deactivate_take** — toggle takes via Theatre UI, confirm stage-actor reload still works.
5. **add_light** / **delete_prim** / **duplicate_prim** / **remove_payload** / **swap_payload** — smoke via dispatcher + UI.

### Phase 3: querylib smoke

From the UE Python console, call `find_prims_by_name`, `get_prim_bounds`, `get_distance_between`, `do_raycast`, `is_facing` on the loaded sq01 stage. Sanity-check returned paths, distances, hits against known scene layout.

### Phase 4: stub generation + commit

1. From UE Python console:
   ```python
   from scripts.tools.gen_theatre_api import generate
   print(generate())
   ```
2. Confirm `scripts/theatre_api.pyi` exists and contains one block per dispatchable command.
3. Grep the stub for `# Wire-format hints:` (must appear on `add_camera`, `save_animation`, `add_asset`), `def add_asset(`, `def get_look_at_angle(`, `def create_master_clips(` (once `camera_and_master_clips_refactor.md` lands).
4. Touch any lib file → reimport `scripts.theatre_dispatch` → confirm stub regenerates (mtime newer).
5. Re-run generator with no changes → stub must be byte-identical (determinism check).
6. Commit the stub.

### Phase 5: camera_and_master_clips_refactor.md handoff

Land that plan on top of this refactor. Its three new commands (`create_master_clips`, `create_clip_file`, `update_clip_file`) drop in as dispatchable files — they appear in the next `.pyi` regeneration automatically, with zero dispatch code changes. This is the acceptance test that auto-discovery works.

### Phase 6: agent smoke test

Point the agentic system at the committed `.pyi`. Ask it to compose a two-step action ("add a camera at (100,200,300) and set its focal length to 50mm"). The agent should emit `add_camera` followed by `set_camera_intrinsics(focal_mm=50)` — not regenerate inline USD.

---

# Out of scope

- C++ changes in `UTheatreStatics`. New commands from this refactor become dispatchable automatically; only commands actually *invoked by a C++ UI action* need a static method in `UTheatreStatics`.
- Agent-side code. This plan delivers the `.pyi` and the atomic surface; how the agentic system consumes them is a separate project.
- `assetlib/` structural changes — already atomic.
- `remove_env_vars_plan.md` — tracked separately.
