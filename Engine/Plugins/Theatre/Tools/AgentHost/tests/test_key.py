from pathlib import Path

import pytest

from agents.key import TheatreApiKeyError, load_api_key, resolve_key_path


def test_loads_from_env_path(tmp_path, monkeypatch):
    key_file = tmp_path / "key.txt"
    key_file.write_text("sk-ant-test-abc123\n", encoding="utf-8")
    monkeypatch.setenv("THEATRE_API_KEY_FILE", str(key_file))

    assert load_api_key() == "sk-ant-test-abc123"


def test_strips_surrounding_whitespace(tmp_path, monkeypatch):
    key_file = tmp_path / "key.txt"
    key_file.write_text("  \tsk-ant-test-xyz\n\n  ", encoding="utf-8")
    monkeypatch.setenv("THEATRE_API_KEY_FILE", str(key_file))

    assert load_api_key() == "sk-ant-test-xyz"


def test_missing_file_raises(tmp_path, monkeypatch):
    monkeypatch.setenv("THEATRE_API_KEY_FILE", str(tmp_path / "nope.txt"))

    with pytest.raises(TheatreApiKeyError, match="not found"):
        load_api_key()


def test_empty_file_raises(tmp_path, monkeypatch):
    key_file = tmp_path / "empty.txt"
    key_file.write_text("   \n\t\n", encoding="utf-8")
    monkeypatch.setenv("THEATRE_API_KEY_FILE", str(key_file))

    with pytest.raises(TheatreApiKeyError, match="empty"):
        load_api_key()


def test_resolve_path_default_when_unset(monkeypatch):
    monkeypatch.delenv("THEATRE_API_KEY_FILE", raising=False)
    p = resolve_key_path()
    assert p.name == ".theatre_api_key"
    # Default sits inside Tools/AgentHost.
    assert p.parent.name == "AgentHost"
