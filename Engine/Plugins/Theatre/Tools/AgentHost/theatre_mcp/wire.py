"""
Wire-format rewriter.

`theatre_dispatch.py` decodes JSON args using a `__type__` discriminator
(see `_DECODERS` at theatre_dispatch.py:78). Agents emit clean JSON
shapes — `{x,y,z}`, `{w,x,y,z}`, `{location, rotation, scale}` — without
that envelope. This module walks each tool's JSON schema once at
registration time, builds a list of arg-paths that need stamping, and
applies them at call time.

Only typed-USD args need stamping. A plain `"type": "array"` location
parameter (a simple `[x,y,z]` list) is decoded element-wise as a plain
Python list by the dispatcher and passed through to the handler — no
stamping needed.

`apply` is also tolerant of the two off-spec shapes the model sometimes
emits — a positional list (e.g. `[w, x, y, z]`) or a JSON-encoded string
of either shape — by normalizing them to the expected dict before
stamping. Without this, the dispatcher would forward the raw value to the
handler and either USD's type check or arithmetic would fail.
"""

from __future__ import annotations

import json
from dataclasses import dataclass
from typing import Any

from theatre_core.schemas.scene import Quatf, Transform, Vec3f


@dataclass(frozen=True)
class StampRule:
    """A single rewrite: at the given arg name, stamp `__type__: pxr_type`."""

    arg_name: str
    pxr_type: str  # "vec3" | "quatf" | "transform"


# Map a $defs name to the pxr type tag that theatre_dispatch._DECODERS expects.
# Keys are derived from theatre_core class names so a rename breaks here at
# import time rather than silently at runtime.
_DEF_TO_PXR_TYPE: dict[str, str] = {
    Vec3f.__name__: "vec3",
    "Vec3d": "vec3",        # legacy double-precision variant not in theatre_core
    Quatf.__name__: "quatf",
    "Quatd": "quatf",       # legacy double-precision variant not in theatre_core
    Transform.__name__: "transform",
}


def build_rules(parameters_schema: dict[str, Any]) -> list[StampRule]:
    """Inspect a tool's `parameters` JSON schema and return rewrite rules.

    Top-level only — the tools we care about don't nest typed USD shapes
    inside arrays/objects. If that ever changes, extend this walk.
    """
    rules: list[StampRule] = []
    properties = parameters_schema.get("properties", {}) if isinstance(parameters_schema, dict) else {}
    for arg_name, prop_schema in properties.items():
        pxr_type = _resolve_pxr_type(prop_schema)
        if pxr_type is not None:
            rules.append(StampRule(arg_name=arg_name, pxr_type=pxr_type))
    return rules


def _resolve_pxr_type(prop_schema: Any) -> str | None:
    """Return the pxr type tag for this property, or None if it doesn't need stamping."""
    if not isinstance(prop_schema, dict):
        return None

    ref = prop_schema.get("$ref")
    if isinstance(ref, str):
        # Format: "#/$defs/<DefName>"
        def_name = ref.rsplit("/", 1)[-1]
        return _DEF_TO_PXR_TYPE.get(def_name)

    # `oneOf: [Quatf, ...]` — if any branch is a typed shape, stamp it.
    one_of = prop_schema.get("oneOf")
    if isinstance(one_of, list):
        for branch in one_of:
            tag = _resolve_pxr_type(branch)
            if tag is not None:
                return tag

    return None


# Canonical key order per pxr type. Used to coerce positional lists like
# [w, x, y, z] or [x, y, z] into the dict shape `_DECODERS` expects.
_KEYS_BY_PXR_TYPE: dict[str, tuple[str, ...]] = {
    "vec3": ("x", "y", "z"),
    "quatf": ("w", "x", "y", "z"),
}


def _normalize(val: Any, pxr_type: str) -> Any:
    """Coerce a model-emitted value into the dict shape the dispatcher decodes.

    Accepts:
      - dict (passed through)
      - JSON-encoded string of dict or list (parsed, then re-normalized)
      - list/tuple of the right arity (mapped onto canonical keys)

    Anything else is returned unchanged so the dispatcher's decoder produces
    a clear error rather than this layer silently mangling it.
    """
    if isinstance(val, str):
        try:
            val = json.loads(val)
        except (TypeError, ValueError):
            return val

    keys = _KEYS_BY_PXR_TYPE.get(pxr_type)
    if keys is not None and isinstance(val, (list, tuple)) and len(val) == len(keys):
        return dict(zip(keys, val))

    return val


def apply(arguments: dict[str, Any], rules: list[StampRule]) -> dict[str, Any]:
    """Return a new dict with values normalized and `__type__` stamped onto
    matching args."""
    if not rules:
        return arguments

    out = dict(arguments)
    for rule in rules:
        if rule.arg_name not in out:
            continue
        val = _normalize(out[rule.arg_name], rule.pxr_type)
        if isinstance(val, dict) and "__type__" not in val:
            val = {**val, "__type__": rule.pxr_type}
        out[rule.arg_name] = val
    return out
