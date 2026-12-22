"""
API key loader. Supports file-based, env-based, and legacy Theatre key file.

api_key_source formats (used by llm_factory):
  "file:<path>"  — relative to AgentHost root, or absolute
  "env:<VAR>"    — environment variable
  "none"         — no key required (Ollama / local)

Legacy Theatre key (load_api_key) continues to work for backward compat.
Resolution order:
  1. THEATRE_API_KEY_FILE env var
  2. <plugin>/Tools/AgentHost/.theatre_api_key
"""

from __future__ import annotations

import logging
import os
from pathlib import Path

LOGGER = logging.getLogger("theatre.agents.key")


class TheatreApiKeyError(RuntimeError):
    """Raised when the Theatre API key cannot be loaded."""


def _default_key_path() -> Path:
    here = Path(__file__).resolve()
    plugin_root = here.parents[3]
    return plugin_root / "Tools" / "AgentHost" / ".theatre_api_key"


def resolve_key_path() -> Path:
    env = os.environ.get("THEATRE_API_KEY_FILE")
    if env:
        return Path(env).expanduser().resolve()
    return _default_key_path()


def load_api_key() -> str:
    """Return the API key from the Theatre key file."""
    path = resolve_key_path()
    if not path.is_file():
        raise TheatreApiKeyError(
            f"Theatre API key file not found at {path}. "
            "Create the file containing the API key, or set THEATRE_API_KEY_FILE."
        )
    try:
        contents = path.read_text(encoding="utf-8")
    except OSError as exc:
        raise TheatreApiKeyError(f"Could not read Theatre API key file at {path}: {exc}") from exc
    key = contents.strip()
    if not key:
        raise TheatreApiKeyError(f"Theatre API key file at {path} is empty.")
    LOGGER.info("Loaded Theatre API key from %s (length: %d)", path, len(key))
    return key
