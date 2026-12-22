from __future__ import annotations

from enum import Enum
from typing import Any

from pydantic import BaseModel, Field


class LLMProvider(str, Enum):
    ANTHROPIC = "anthropic"
    OPENAI = "openai"
    AZURE_OPENAI = "azure_openai"
    GOOGLE = "google"
    OLLAMA = "ollama"


class LLMProviderConfig(BaseModel):
    provider: LLMProvider
    model: str
    api_key_source: str = "none"
    temperature: float = 0.0
    max_tokens: int = 8192
    extra: dict[str, Any] = Field(default_factory=dict)


class AgentAllowlist(BaseModel):
    name: str
    llm: LLMProviderConfig
    allow: list[str] = Field(default_factory=list)
    can_ask_user: bool = False
    confidence_threshold: float = 0.5
