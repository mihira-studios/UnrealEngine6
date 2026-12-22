"""
Tool catalog adapter.

Bridges three concerns:
  1. The Theatre tool catalog from `theatre_tools.json` (loaded by
     `theatre_mcp.server._load_tools`).
  2. Anthropic's Messages-API tool format — name regex is
     `^[a-zA-Z0-9_-]{1,64}$`, which means our `primlib.add_camera`
     names need translation.
  3. The wire-format rewriter that stamps __type__ envelopes.

Anthropic tool names use a `__` separator instead of `.`:
  primlib.add_camera   <->   primlib__add_camera
"""

from __future__ import annotations

import json
import logging
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Awaitable, Callable

import httpx

from theatre_mcp import wire
from theatre_mcp.server import ToolEntry, _find_tools_json, _forward_to_bridge, _load_tools

LOGGER = logging.getLogger("theatre.agents.tools")

ANTHROPIC_TOOL_SEPARATOR = "__"


def _to_anthropic_name(qualified: str) -> str:
    return qualified.replace(".", ANTHROPIC_TOOL_SEPARATOR)


def _from_anthropic_name(anthropic_name: str) -> str:
    # Reverse only the first separator so future cmd names with `__` survive.
    return anthropic_name.replace(ANTHROPIC_TOOL_SEPARATOR, ".", 1)


@dataclass
class ToolCatalog:
    entries: list[ToolEntry]
    by_qualified: dict[str, ToolEntry]
    bridge_url: str

    @classmethod
    def load(cls, tools_path: Path | None = None, bridge_url: str | None = None) -> "ToolCatalog":
        from theatre_mcp.server import DEFAULT_BRIDGE_URL  # local import to avoid cycle at module load
        import os

        path = tools_path or _find_tools_json()
        url = bridge_url or os.environ.get("THEATRE_BRIDGE_URL", DEFAULT_BRIDGE_URL)
        entries = _load_tools(path)
        return cls(entries=entries, by_qualified={e.name: e for e in entries}, bridge_url=url)

    def filter(self, allowed_qualified_names: list[str]) -> list[ToolEntry]:
        missing = [n for n in allowed_qualified_names if n not in self.by_qualified]
        if missing:
            raise ValueError(f"Tool allowlist references unknown commands: {missing}")
        return [self.by_qualified[n] for n in allowed_qualified_names]

    def to_anthropic_tools(self, entries: list[ToolEntry]) -> list[dict[str, Any]]:
        return [
            {
                "name": _to_anthropic_name(e.name),
                "description": e.description,
                "input_schema": e.parameters,
            }
            for e in entries
        ]


CallToolFn = Callable[[str, dict[str, Any]], Awaitable[str]]

# Kwarg names that carry filesystem-style or SdfPath strings. LLM-emitted
# TOOL_CALL proposals occasionally wrap these in repr-style quotes
# (`"'C:/foo.usda'"`), which USD then tries to open literally and fails.
_PATH_KEYS = {
    "stage_path", "prim_path", "asset_path",
    "source_prim", "target_prim",
    "subject_prim_id", "source_prim_id", "target_prim_id", "focus_target_prim_id",
    "root_layer",
}
_PATH_LIST_KEYS = {"prim_paths", "subject_prims"}


def _strip_quotes(value: Any) -> Any:
    if not isinstance(value, str):
        return value
    s = value.strip()
    if len(s) >= 2 and s[0] == s[-1] and s[0] in ("'", '"'):
        s = s[1:-1].strip()
    return s


def _sanitize_paths(args: dict[str, Any]) -> dict[str, Any]:
    """Strip stray surrounding quotes from path-shaped kwargs before dispatch."""
    out: dict[str, Any] = {}
    for k, v in args.items():
        if k in _PATH_KEYS:
            out[k] = _strip_quotes(v)
        elif k in _PATH_LIST_KEYS and isinstance(v, list):
            out[k] = [_strip_quotes(x) for x in v]
        else:
            out[k] = v
    return out


def _validate_kwargs(entry, args: dict[str, Any]) -> None:
    """Reject unknown kwargs early with a clear error.

    LLMs occasionally invent kwargs (e.g. `prim_type` when the real arg is
    `type_name`). Without this guard the bridge silently fails with
    `{ok: False, result: ''}` and the caller has no idea why. Validate
    against the tool's parameter schema so the agent sees a useful error
    on the next planning round.
    """
    props = (entry.parameters or {}).get("properties") if entry.parameters else None
    if not props:
        return
    allowed = set(props.keys())
    extra = sorted(k for k in args.keys() if k not in allowed)
    if extra:
        raise ValueError(
            f"unknown kwargs for tool {entry.name!r}: {extra}. "
            f"Allowed: {sorted(allowed)}"
        )


def _normalize_bridge_response(raw: Any) -> Any:
    """Strip one pair of stray surrounding matching quotes from a bridge
    response when the unwrapped form is more useful than the wrapped one.

    The Theatre C++ bridge appears to render Python return values through
    something like `PyObject_Repr`, which wraps every string in `'...'`. As
    a result:
        find_camera_placements returns dict      -> theatre_dispatch.py json.dumps -> '{...}'
        get_current_usd_stage returns 'C:/x.usda' -> 'C:/x.usda'  (literal quotes)
    Downstream code then either fails `json.loads` or passes the quoted
    string to USD which can't open the file.

    Strategy: if the outer wrapped form is NOT valid JSON, unwrap one layer.
    Legitimate JSON returns (like `\"hello\"` for a literal string) still
    pass `json.loads` unmodified, so they're never mangled.
    """
    if not isinstance(raw, str):
        return raw
    s = raw.strip()
    if len(s) < 2 or s[0] != s[-1] or s[0] not in ("'", '"'):
        return raw
    try:
        json.loads(s)
        return raw  # outer parses as JSON; leave alone
    except Exception:
        return s[1:-1]


def make_dispatch_caller(catalog: ToolCatalog, http_client: httpx.AsyncClient) -> CallToolFn:
    """Build the async function that executes an Anthropic tool call.

    Resolves the qualified name, sanitizes path args, applies wire stamping,
    forwards to the UE bridge, normalizes the response.
    """
    async def _call(anthropic_name: str, arguments: dict[str, Any]) -> str:
        qualified = _from_anthropic_name(anthropic_name)
        entry = catalog.by_qualified.get(qualified)
        if entry is None:
            raise ValueError(f"unknown tool: {anthropic_name} (resolved to {qualified})")
        _validate_kwargs(entry, arguments or {})
        cleaned = _sanitize_paths(arguments or {})
        stamped = wire.apply(cleaned, entry.rules)
        LOGGER.debug("dispatch %s args=%s", qualified, stamped)
        raw = await _forward_to_bridge(http_client, catalog.bridge_url, qualified, stamped)
        return _normalize_bridge_response(raw)

    return _call
