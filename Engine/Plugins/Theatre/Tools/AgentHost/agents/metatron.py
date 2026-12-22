"""
MetatronRunner — script breakdown specialist.
Called by JeevesRunner. Pure LLM analysis — no tool calls or scene mutations.
"""

from __future__ import annotations

import logging
from pathlib import Path
from typing import Any

from langchain_core.messages import HumanMessage

from agents.prompt_cache import cached_system
from agents.schemas.config import AgentAllowlist

LOGGER = logging.getLogger("theatre.agents.metatron")

_PROMPTS_DIR = Path(__file__).resolve().parent / "system_prompts"


class MetatronRunner:
    """
    Script breakdown agent. Receives raw screenplay or scene-description text and
    returns a structured breakdown as plain text. No bridge tool calls.
    """

    def __init__(
        self,
        allowlist: AgentAllowlist,
        llm: Any,
        system_prompt: str | None = None,
        invoke_config: dict | None = None,
    ) -> None:
        self._allowlist = allowlist
        self._system_prompt = system_prompt or (_PROMPTS_DIR / "metatron.md").read_text(encoding="utf-8")
        self._llm = llm
        self._invoke_config = invoke_config or {}

    async def run(self, task: str) -> str:
        LOGGER.info("[metatron] breakdown request: %s", task[:120])
        messages = [
            cached_system(self._system_prompt),
            HumanMessage(content=task),
        ]
        response = await self._llm.ainvoke(messages, config=self._invoke_config)
        text = response.content if isinstance(response.content, str) else ""
        LOGGER.info("[metatron] produced %d chars", len(text))
        return text
