"""
Theatre MCP server.

Reads `Content/Python/scripts/theatre_tools.json` (the auto-generated
manifest produced by `scripts/tools/gen_theatre_api.py`) and registers
every entry as an MCP tool.

Tool calls are stamped with USD __type__ envelopes (see wire.py), then
forwarded over HTTP to the in-editor TheatreAgentBridge running at
`http://localhost:<ToolBridgePort>/exec` (default 7878).

Run as a stdio server:
    python -m theatre_mcp.server

Configurable via env vars:
    THEATRE_TOOLS_JSON           path to theatre_tools.json (auto-detected if unset)
    THEATRE_BRIDGE_URL           http://localhost:7878 (default)
    THEATRE_BRIDGE_TIMEOUT_S     per-call bridge timeout in seconds (default 120)
    THEATRE_LOG_LEVEL            debug|info|warning|error (default info)
"""

from __future__ import annotations

import asyncio
import json
import logging
import os
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Any

import httpx
from mcp.server import Server
from mcp.server.stdio import stdio_server
from mcp.types import TextContent, Tool

from . import wire

LOGGER = logging.getLogger("theatre_mcp")

DEFAULT_BRIDGE_URL = "http://localhost:7878"

# Per-call bridge timeout in seconds. USD writes (set_prim_lookat,
# add_camera, save_animation, etc.) can take a long time on heavy stages,
# especially the first time geometry has to be touched. Override via
# THEATRE_BRIDGE_TIMEOUT_S.
EXEC_TIMEOUT_SECONDS = float(os.environ.get("THEATRE_BRIDGE_TIMEOUT_S", "120"))


@dataclass
class ToolEntry:
    name: str
    description: str
    parameters: dict[str, Any]
    rules: list[wire.StampRule]
    lib: str


def _find_tools_json() -> Path:
    """Locate theatre_tools.json. Prefer THEATRE_TOOLS_JSON env, else
    walk up from this file looking for the canonical plugin layout."""
    env = os.environ.get("THEATRE_TOOLS_JSON")
    if env:
        path = Path(env).resolve()
        if not path.is_file():
            raise FileNotFoundError(f"THEATRE_TOOLS_JSON points to missing file: {path}")
        return path

    # This file lives under <plugin>/Tools/AgentHost/theatre_mcp/server.py
    # parents: [0]=theatre_mcp [1]=AgentHost [2]=Tools [3]=Theatre (plugin root)
    here = Path(__file__).resolve()
    plugin_root = here.parents[3]
    candidate = plugin_root / "Content" / "Python" / "scripts" / "theatre_tools.json"
    if candidate.is_file():
        return candidate

    raise FileNotFoundError(
        "Could not locate theatre_tools.json. Set THEATRE_TOOLS_JSON or "
        "run from within the Theatre plugin layout."
    )


def _load_tools(path: Path) -> list[ToolEntry]:
    """Parse theatre_tools.json into ToolEntry list with precomputed wire rules.

    Tool name uses the `<lib>.<cmd>` form so namespace collisions are impossible.
    The dispatcher accepts either `lib.cmd` or bare `cmd`; we always use the
    qualified form to be explicit.
    """
    raw = json.loads(path.read_text(encoding="utf-8"))
    entries: list[ToolEntry] = []
    for spec in raw.get("tools", []):
        name = spec["name"]
        lib = spec.get("x-lib", "")
        qualified = f"{lib}.{name}" if lib else name
        params = spec.get("parameters", {"type": "object", "properties": {}})
        entries.append(
            ToolEntry(
                name=qualified,
                description=spec.get("description") or f"Theatre {lib} command: {name}",
                parameters=params,
                rules=wire.build_rules(params),
                lib=lib,
            )
        )
    LOGGER.info("Loaded %d tools from %s", len(entries), path)
    return entries


async def _forward_to_bridge(
    client: httpx.AsyncClient,
    bridge_url: str,
    cmd: str,
    arguments: dict[str, Any],
) -> str:
    """POST {cmd, args, kwargs} to the UE bridge /exec and return its result string.

    The Theatre dispatcher accepts both args (positional) and kwargs (keyword).
    Tools always supply named arguments — pass them through as kwargs.
    """
    payload = {"cmd": cmd, "args": [], "kwargs": arguments}
    url = f"{bridge_url.rstrip('/')}/exec"
    try:
        resp = await client.post(url, json=payload, timeout=EXEC_TIMEOUT_SECONDS)
    except (httpx.ConnectError, httpx.ConnectTimeout) as exc:
        # Bridge was not reachable at all — UE process down, wrong port, firewall, etc.
        raise RuntimeError(f"bridge unreachable at {url} (connect failed): {exc}") from exc
    except (httpx.ReadTimeout, httpx.WriteTimeout, httpx.PoolTimeout) as exc:
        # Bridge accepted the request but didn't complete in time. Not a connectivity issue.
        raise RuntimeError(
            f"bridge timed out after {EXEC_TIMEOUT_SECONDS:.0f}s on cmd {cmd!r}. "
            f"The bridge is reachable; the call exceeded the timeout. "
            f"Set THEATRE_BRIDGE_TIMEOUT_S to override (currently {EXEC_TIMEOUT_SECONDS:.0f}s)."
        ) from exc
    except httpx.RequestError as exc:
        raise RuntimeError(f"bridge request error at {url}: {exc}") from exc

    if resp.status_code != 200:
        raise RuntimeError(f"bridge returned HTTP {resp.status_code}: {resp.text}")

    body = resp.json()
    if not body.get("ok"):
        raise RuntimeError(f"bridge reported failure for cmd '{cmd}': {body!r}")
    return body.get("result", "")


def build_server(
    tools_path: Path | None = None,
    bridge_url: str | None = None,
) -> Server:
    """Create an MCP Server wired to the Theatre tool catalog and UE bridge."""
    tools_path = tools_path or _find_tools_json()
    bridge_url = bridge_url or os.environ.get("THEATRE_BRIDGE_URL", DEFAULT_BRIDGE_URL)

    catalog = _load_tools(tools_path)
    by_name = {t.name: t for t in catalog}

    app: Server = Server("theatre")
    client = httpx.AsyncClient()

    @app.list_tools()
    async def list_tools() -> list[Tool]:
        return [
            Tool(name=t.name, description=t.description, inputSchema=t.parameters)
            for t in catalog
        ]

    @app.call_tool()
    async def call_tool(name: str, arguments: dict[str, Any]) -> list[TextContent]:
        entry = by_name.get(name)
        if entry is None:
            raise ValueError(f"unknown Theatre tool: {name}")
        stamped = wire.apply(arguments or {}, entry.rules)
        result = await _forward_to_bridge(client, bridge_url, entry.name, stamped)
        return [TextContent(type="text", text=result or "")]

    return app


async def _run() -> None:
    logging.basicConfig(
        level=os.environ.get("THEATRE_LOG_LEVEL", "INFO").upper(),
        format="%(asctime)s %(levelname)s %(name)s: %(message)s",
        stream=sys.stderr,
    )
    app = build_server()
    async with stdio_server() as (read, write):
        await app.run(read, write, app.create_initialization_options())


def main() -> None:
    asyncio.run(_run())


if __name__ == "__main__":
    main()
