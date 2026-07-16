from __future__ import annotations

from pathlib import Path

import pytest

from agents.tool_signatures import ToolSignatureCatalog, _matches, _parse_pyi


_PYI_SAMPLE = """\
# theatre_api.pyi
from typing import Any

# --- querylib.list_prims ---
def list_prims(
    stage_path: str,
    type_name: str | None = None,
    path_prefix: str = '/',
) -> list[str]:
    \"\"\"Walk the stage under path_prefix and return prim paths.\"\"\"
    ...

# --- querylib.get_scene_snapshot ---
def get_scene_snapshot(
    stage_path: str,
    force_refresh: bool = False,
) -> dict:
    ...

# --- primlib.add_camera ---
def add_camera(
    stage_path: str,
    location: list,
    rotation: dict,
) -> str:
    ...
"""


def _write_pyi(tmp_path: Path) -> Path:
    p = tmp_path / "theatre_api.pyi"
    p.write_text(_PYI_SAMPLE, encoding="utf-8")
    return p


def test_parse_pyi_extracts_each_tool_block():
    blocks = _parse_pyi(_PYI_SAMPLE)
    assert set(blocks.keys()) == {
        "querylib.list_prims",
        "querylib.get_scene_snapshot",
        "primlib.add_camera",
    }
    assert "def list_prims(" in blocks["querylib.list_prims"]
    assert "stage_path: str" in blocks["querylib.list_prims"]


def test_matches_handles_glob_patterns():
    assert _matches("querylib.list_prims", ["querylib.*"])
    assert _matches("primlib.add_camera", ["primlib.add_camera"])
    assert not _matches("animlib.activate_take", ["querylib.*", "primlib.*"])


def test_fragment_for_filters_to_allowlist(tmp_path: Path):
    cat = ToolSignatureCatalog(pyi_path=_write_pyi(tmp_path))
    fragment = cat.fragment_for(["querylib.*"])
    assert "## querylib.list_prims" in fragment
    assert "## querylib.get_scene_snapshot" in fragment
    assert "primlib.add_camera" not in fragment


def test_fragment_for_empty_when_no_match(tmp_path: Path):
    cat = ToolSignatureCatalog(pyi_path=_write_pyi(tmp_path))
    fragment = cat.fragment_for(["nonexistent.*"])
    assert fragment == ""


def test_fragment_caches_by_allowlist(tmp_path: Path):
    cat = ToolSignatureCatalog(pyi_path=_write_pyi(tmp_path))
    a = cat.fragment_for(["querylib.*"])
    b = cat.fragment_for(["querylib.*"])
    assert a is b   # identical object reference proves cache hit


def test_fragment_emits_python_code_block(tmp_path: Path):
    cat = ToolSignatureCatalog(pyi_path=_write_pyi(tmp_path))
    fragment = cat.fragment_for(["primlib.add_camera"])
    assert "```python" in fragment
    assert "def add_camera(" in fragment


def test_digest_changes_with_content(tmp_path: Path):
    a = ToolSignatureCatalog(pyi_path=_write_pyi(tmp_path))
    # Rewrite with a different body
    p = tmp_path / "theatre_api.pyi"
    p.write_text(_PYI_SAMPLE + "\n# --- primlib.delete_prim ---\ndef delete_prim(stage_path: str, prim_path: str) -> bool: ...\n", encoding="utf-8")
    b = ToolSignatureCatalog(pyi_path=p)
    assert a.digest != b.digest
    assert b.tool_count == 4


def test_real_pyi_loads_when_available():
    """If the real .pyi is reachable, ensure it parses non-trivially."""
    try:
        cat = ToolSignatureCatalog()
    except Exception:
        pytest.skip("Real theatre_api.pyi not reachable from this test env")
    assert cat.tool_count > 0
