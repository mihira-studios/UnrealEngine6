"""
Per-agent tool-signature catalog.

Reads `theatre_api.pyi` (auto-generated single source of truth for every
dispatchable command) and renders a filtered, per-allowlist prompt fragment.
Each agent's system prompt gets exactly the tools it can call, with the exact
kwarg names and types — eliminating drift between hand-written prompt
documentation and the actual bridge signatures.

Format injected into the system prompt:

    # Available Tools

    ## querylib.list_prims
    ```python
    def list_prims(stage_path: str, type_name: str | None = None,
                   path_prefix: str = '/') -> list[str]:
        ...
    ```

Caching is keyed by (pyi digest, frozenset of allowlist patterns). The .pyi
is small enough that we parse on construction and keep blocks in memory; no
disk persistence needed.
"""

from __future__ import annotations

import fnmatch
import hashlib
import logging
import re
from pathlib import Path

LOGGER = logging.getLogger("theatre.agents.tool_signatures")

# Matches lines like `# --- querylib.list_prims ---`
_HEADER = re.compile(r"^# --- (.+) ---\s*$", re.MULTILINE)


def _parse_pyi(text: str) -> dict[str, str]:
    """Split a theatre_api.pyi into {qualified_name: signature_block}."""
    parts = _HEADER.split(text)
    # parts pattern after split: [preamble, name1, body1, name2, body2, ...]
    out: dict[str, str] = {}
    i = 1
    while i < len(parts) - 1:
        name = parts[i].strip()
        body = parts[i + 1].rstrip()
        if name:
            out[name] = body
        i += 2
    return out


def _matches(name: str, patterns: list[str]) -> bool:
    return any(fnmatch.fnmatchcase(name, pat) for pat in patterns)


def _default_pyi_path() -> Path:
    """Locate theatre_api.pyi alongside theatre_tools.json."""
    from theatre_mcp.server import _find_tools_json
    return _find_tools_json().with_name("theatre_api.pyi")


class ToolSignatureCatalog:
    """Loads theatre_api.pyi once; serves filtered per-agent prompt fragments."""

    def __init__(self, pyi_path: Path | None = None) -> None:
        self._path = pyi_path or _default_pyi_path()
        text = self._path.read_text(encoding="utf-8")
        self._digest = hashlib.sha256(text.encode("utf-8")).hexdigest()
        self._blocks = _parse_pyi(text)
        self._cache: dict[frozenset[str], str] = {}
        LOGGER.info(
            "Loaded %d tool signatures from %s (digest=%s)",
            len(self._blocks), self._path, self._digest[:12],
        )

    @property
    def digest(self) -> str:
        return self._digest

    @property
    def tool_count(self) -> int:
        return len(self._blocks)

    def fragment_for(self, allowlist_patterns: list[str]) -> str:
        """Render a prompt fragment containing only the tools matching the allowlist."""
        key = frozenset(allowlist_patterns)
        cached = self._cache.get(key)
        if cached is not None:
            return cached

        matched = sorted(
            name for name in self._blocks
            if _matches(name, allowlist_patterns)
        )
        if not matched:
            self._cache[key] = ""
            return ""

        lines = [
            "# Available Tools",
            "",
            "These are the EXACT callable signatures generated from theatre_api.pyi.",
            "Match kwarg names and types verbatim. Unknown kwargs are rejected at",
            "dispatch with a ValueError listing the allowed kwargs for the tool.",
            "",
        ]
        for name in matched:
            lines.append(f"## {name}")
            lines.append("```python")
            lines.append(self._blocks[name])
            lines.append("```")
            lines.append("")
        fragment = "\n".join(lines).rstrip()
        self._cache[key] = fragment
        return fragment
