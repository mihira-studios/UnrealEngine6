"""
Build a LangChain BaseChatModel from an AgentAllowlist config.
No direct Anthropic/OpenAI SDK imports outside this file.
"""

from __future__ import annotations

import logging
import os
from pathlib import Path

from langchain_core.language_models.chat_models import BaseChatModel

from agents.schemas.config import AgentAllowlist, LLMProvider, LLMProviderConfig

LOGGER = logging.getLogger("theatre.agents.llm_factory")

_AGENTHOST_ROOT = Path(__file__).resolve().parent.parent


def _load_key(source: str) -> str | None:
    """Resolve api_key_source to a key string.

    Formats:
      "file:<relative-or-absolute-path>"  — reads from file
      "env:<VAR_NAME>"                    — reads from environment variable
      "none"                              — no key (Ollama / local models)
    """
    if source == "none" or not source:
        return None
    if source.startswith("file:"):
        path = Path(source[5:])
        if not path.is_absolute():
            path = _AGENTHOST_ROOT / path
        key = path.read_text(encoding="utf-8").strip()
        if not key:
            raise ValueError(f"API key file is empty: {path}")
        return key
    if source.startswith("env:"):
        var = source[4:]
        key = os.environ.get(var)
        if not key:
            raise ValueError(f"Environment variable {var!r} is not set or empty")
        return key
    raise ValueError(f"Unknown api_key_source format: {source!r}")


def build_chat_model(config: LLMProviderConfig) -> BaseChatModel:
    api_key = _load_key(config.api_key_source)
    kwargs = {"temperature": config.temperature, **config.extra}

    match config.provider:
        case LLMProvider.ANTHROPIC:
            from langchain_anthropic import ChatAnthropic
            return ChatAnthropic(
                model=config.model,
                api_key=api_key,
                max_tokens=config.max_tokens,
                **kwargs,
            )
        case LLMProvider.OPENAI:
            from langchain_openai import ChatOpenAI
            return ChatOpenAI(
                model=config.model,
                api_key=api_key,
                max_tokens=config.max_tokens,
                **kwargs,
            )
        case LLMProvider.AZURE_OPENAI:
            from langchain_openai import AzureChatOpenAI
            return AzureChatOpenAI(
                azure_deployment=config.model,
                azure_endpoint=config.extra["azure_endpoint"],
                api_version=config.extra.get("api_version", "2024-05-01-preview"),
                api_key=api_key,
                max_tokens=config.max_tokens,
                **{k: v for k, v in config.extra.items() if k not in ("azure_endpoint", "api_version")},
            )
        case LLMProvider.GOOGLE:
            from langchain_google_genai import ChatGoogleGenerativeAI
            return ChatGoogleGenerativeAI(
                model=config.model,
                google_api_key=api_key,
                max_output_tokens=config.max_tokens,
                **kwargs,
            )
        case LLMProvider.OLLAMA:
            from langchain_ollama import ChatOllama
            return ChatOllama(model=config.model, **config.extra)
        case _:
            raise ValueError(f"Unknown LLM provider: {config.provider!r}")


def build_from_allowlist(allowlist: AgentAllowlist) -> BaseChatModel:
    LOGGER.info(
        "Building LLM for agent %r: provider=%s model=%s",
        allowlist.name, allowlist.llm.provider, allowlist.llm.model,
    )
    return build_chat_model(allowlist.llm)
