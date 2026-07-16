"""
LumiereRunner — lighting specialist.
Called by DuniaRunner with a pre-enriched brief.
Returns a LIGHT_PLACEMENT AgentPlan via LLM structured output.
"""

from __future__ import annotations

import logging
from pathlib import Path
from typing import Any

from langchain_core.messages import HumanMessage

from agents.prompt_cache import cached_system
from agents.schemas.config import AgentAllowlist
from agents.schemas.planning import AgentPlan

LOGGER = logging.getLogger("theatre.agents.lumiere")

_PROMPTS_DIR = Path(__file__).resolve().parent / "system_prompts"


class LumiereRunner:
    def __init__(
        self,
        allowlist: AgentAllowlist,
        llm: Any,
        system_prompt: str | None = None,
        invoke_config: dict | None = None,
    ) -> None:
        self._allowlist = allowlist
        self._system_prompt = system_prompt or (_PROMPTS_DIR / "lumiere.md").read_text(encoding="utf-8")
        self._structured_llm = llm.with_structured_output(AgentPlan)
        self._invoke_config = invoke_config or {}

    async def run(self, task: str) -> AgentPlan:
        """Return a LIGHT_PLACEMENT AgentPlan for the given task brief."""
        LOGGER.info("[lumiere] planning: %s", task[:120])
        messages = [
            cached_system(self._system_prompt),
            HumanMessage(content=task),
        ]
        plan: AgentPlan = await self._structured_llm.ainvoke(messages, config=self._invoke_config)
        LOGGER.info(
            "[lumiere] plan: %d proposals, confidence=%.2f",
            len(plan.proposals), plan.confidence,
        )
        return plan
