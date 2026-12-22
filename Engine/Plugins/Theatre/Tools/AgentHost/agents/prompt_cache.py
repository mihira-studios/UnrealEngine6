"""
Helpers for opting into Anthropic ephemeral prompt caching.

Every agent's system prompt is large, static, and resent on every ainvoke —
role.md + skill fragments + the theatre_api.pyi signatures injected by
ToolSignatureCatalog. Without `cache_control` markers, langchain-anthropic
ships it as fresh input tokens each call.

Marking a content block with `{"cache_control": {"type": "ephemeral"}}`
tells the Anthropic API to cache the prefix for ~5 minutes. Subsequent
calls within that window pay ~10% of the input cost for the cached span
plus 1.25× write cost on the first miss. Worker agents that fire multiple
ainvoke() inside a single user turn (e.g. Dunia decompose → re-decompose
on retry; Niepce planning across multiple subjects) amortize the write
across all hits.

Budget: Anthropic allows at most 4 cache_control breakpoints per request.
We use 1 on each system prompt and (for Jeeves) 1 on the tools block.
"""

from __future__ import annotations

from typing import Any

from langchain_core.messages import SystemMessage

_EPHEMERAL: dict[str, Any] = {"cache_control": {"type": "ephemeral"}}


def cached_system(text: str) -> SystemMessage:
    """Build a SystemMessage whose text block carries an ephemeral cache marker."""
    return SystemMessage(content=[{"type": "text", "text": text, **_EPHEMERAL}])


def cached_tool(tool: dict[str, Any]) -> dict[str, Any]:
    """Return an Anthropic-native tool dict with cache_control on the schema.

    Caching tool definitions requires the dict to use the Anthropic-native
    field names (`name`, `description`, `input_schema`). If the caller
    passes the OpenAI-style `parameters` key, langchain-anthropic routes
    through `convert_to_openai_tool` and drops `cache_control` on the way.
    Normalize here so callers can write either form.
    """
    out: dict[str, Any] = {"name": tool["name"]}
    if "description" in tool:
        out["description"] = tool["description"]
    schema = tool.get("input_schema") or tool.get("parameters") or {}
    out["input_schema"] = schema
    out["cache_control"] = {"type": "ephemeral"}
    return out


def as_anthropic_tool(tool: dict[str, Any]) -> dict[str, Any]:
    """Same shape normalization as cached_tool but without the cache marker."""
    out: dict[str, Any] = {"name": tool["name"]}
    if "description" in tool:
        out["description"] = tool["description"]
    out["input_schema"] = tool.get("input_schema") or tool.get("parameters") or {}
    return out
