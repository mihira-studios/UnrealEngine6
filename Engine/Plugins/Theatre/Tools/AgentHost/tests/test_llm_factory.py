"""
Tests for agents/llm_factory.py.
Each provider dispatches to the correct LangChain class; key loading handles
file, env, and none sources; unknown providers raise.
"""

from __future__ import annotations

from unittest.mock import MagicMock, patch

import pytest

from agents.llm_factory import _load_key, build_chat_model, build_from_allowlist
from agents.schemas.config import AgentAllowlist, LLMProvider, LLMProviderConfig


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def _cfg(provider: str, *, source: str = "none", **extra) -> LLMProviderConfig:
    return LLMProviderConfig(
        provider=provider,
        model="test-model",
        api_key_source=source,
        extra=extra,
    )


# ---------------------------------------------------------------------------
# _load_key
# ---------------------------------------------------------------------------

class TestLoadKey:
    def test_none_returns_none(self):
        assert _load_key("none") is None

    def test_empty_string_returns_none(self):
        assert _load_key("") is None

    def test_env_source_reads_variable(self, monkeypatch):
        monkeypatch.setenv("TEST_LLM_KEY_XYZ", "sk-test-abc")
        assert _load_key("env:TEST_LLM_KEY_XYZ") == "sk-test-abc"

    def test_env_missing_raises(self, monkeypatch):
        monkeypatch.delenv("MISSING_KEY_XYZ", raising=False)
        with pytest.raises(ValueError, match="not set or empty"):
            _load_key("env:MISSING_KEY_XYZ")

    def test_file_source_strips_whitespace(self, tmp_path):
        key_file = tmp_path / "mykey.txt"
        key_file.write_text("  sk-file-key-123\n", encoding="utf-8")
        assert _load_key(f"file:{key_file}") == "sk-file-key-123"

    def test_file_empty_raises(self, tmp_path):
        key_file = tmp_path / "empty.txt"
        key_file.write_text("   \n\t\n", encoding="utf-8")
        with pytest.raises(ValueError, match="empty"):
            _load_key(f"file:{key_file}")

    def test_unknown_format_raises(self):
        with pytest.raises(ValueError, match="Unknown api_key_source"):
            _load_key("s3://bucket/key")


# ---------------------------------------------------------------------------
# build_chat_model — provider dispatch
# ---------------------------------------------------------------------------

def _mock_provider(module_name: str, class_name: str):
    """Return a context manager that injects a mock class into sys.modules.

    This works even when the provider package is not installed, because
    build_chat_model uses lazy imports inside the match branches.
    """
    import sys
    mock_module = MagicMock()
    mock_cls = MagicMock()
    setattr(mock_module, class_name, mock_cls)
    return patch.dict("sys.modules", {module_name: mock_module}), mock_cls


class TestBuildChatModel:
    def test_anthropic_builds_with_correct_args(self):
        cfg = _cfg("anthropic")
        ctx, mock_cls = _mock_provider("langchain_anthropic", "ChatAnthropic")
        with ctx:
            build_chat_model(cfg)
        mock_cls.assert_called_once()
        _, kw = mock_cls.call_args
        assert kw["model"] == "test-model"

    def test_openai_builds(self):
        cfg = _cfg("openai")
        ctx, mock_cls = _mock_provider("langchain_openai", "ChatOpenAI")
        with ctx:
            build_chat_model(cfg)
        mock_cls.assert_called_once()
        _, kw = mock_cls.call_args
        assert kw["model"] == "test-model"

    def test_azure_openai_builds_with_endpoint(self):
        cfg = _cfg("azure_openai", azure_endpoint="https://my.openai.azure.com/")
        ctx, mock_cls = _mock_provider("langchain_openai", "AzureChatOpenAI")
        with ctx:
            build_chat_model(cfg)
        mock_cls.assert_called_once()
        _, kw = mock_cls.call_args
        assert kw["azure_endpoint"] == "https://my.openai.azure.com/"
        assert kw["azure_deployment"] == "test-model"

    def test_google_builds(self):
        cfg = _cfg("google")
        ctx, mock_cls = _mock_provider("langchain_google_genai", "ChatGoogleGenerativeAI")
        with ctx:
            build_chat_model(cfg)
        mock_cls.assert_called_once()
        _, kw = mock_cls.call_args
        assert kw["model"] == "test-model"

    def test_ollama_builds(self):
        cfg = _cfg("ollama")
        ctx, mock_cls = _mock_provider("langchain_ollama", "ChatOllama")
        with ctx:
            build_chat_model(cfg)
        mock_cls.assert_called_once()
        _, kw = mock_cls.call_args
        assert kw["model"] == "test-model"

    def test_unknown_provider_raises(self):
        cfg = _cfg("anthropic")
        # Force an invalid provider value bypassing Pydantic to hit the case _: branch.
        object.__setattr__(cfg, "provider", "totally_unknown_provider")
        with pytest.raises(ValueError, match="Unknown LLM provider"):
            build_chat_model(cfg)

    def test_anthropic_passes_temperature(self):
        cfg = LLMProviderConfig(
            provider=LLMProvider.ANTHROPIC,
            model="claude-sonnet-4-6",
            api_key_source="none",
            temperature=0.7,
        )
        ctx, mock_cls = _mock_provider("langchain_anthropic", "ChatAnthropic")
        with ctx:
            build_chat_model(cfg)
        _, kw = mock_cls.call_args
        assert kw["temperature"] == pytest.approx(0.7)

    def test_anthropic_passes_max_tokens(self):
        cfg = LLMProviderConfig(
            provider=LLMProvider.ANTHROPIC,
            model="claude-sonnet-4-6",
            api_key_source="none",
            max_tokens=4096,
        )
        ctx, mock_cls = _mock_provider("langchain_anthropic", "ChatAnthropic")
        with ctx:
            build_chat_model(cfg)
        _, kw = mock_cls.call_args
        assert kw["max_tokens"] == 4096


# ---------------------------------------------------------------------------
# build_from_allowlist
# ---------------------------------------------------------------------------

def test_build_from_allowlist_delegates_to_build_chat_model():
    allowlist = AgentAllowlist(
        name="niepce",
        llm={"provider": "anthropic", "model": "claude-sonnet-4-6", "api_key_source": "none"},
        allow=["primlib.*"],
    )
    ctx, mock_cls = _mock_provider("langchain_anthropic", "ChatAnthropic")
    with ctx:
        result = build_from_allowlist(allowlist)
    assert result is mock_cls.return_value


def test_unknown_provider_enum_rejected_by_pydantic():
    with pytest.raises(Exception):
        LLMProviderConfig(provider="nonexistent", model="x", api_key_source="none")
