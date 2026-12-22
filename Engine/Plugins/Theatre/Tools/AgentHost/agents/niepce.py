"""
Niepce runner — returns CAMERA_PLACEMENT AgentPlan via structured output.
Called by DuniaRunner with a pre-enriched task brief including resolved prim IDs.
"""

from __future__ import annotations

import logging
from pathlib import Path
from typing import Any

from langchain_core.messages import HumanMessage

from agents.prompt_cache import cached_system
from agents.schemas.planning import AgentPlan
from agents.schemas.config import AgentAllowlist

LOGGER = logging.getLogger("theatre.agents.niepce")

_PROMPTS_DIR = Path(__file__).resolve().parent / "system_prompts"


class NiepceRunner:
    def __init__(
        self,
        allowlist: AgentAllowlist,
        llm: Any,
        system_prompt: str | None = None,
        invoke_config: dict | None = None,
    ) -> None:
        self._allowlist = allowlist
        self._system_prompt = system_prompt or (_PROMPTS_DIR / "niepce.md").read_text(encoding="utf-8")
        self._structured_llm = llm.with_structured_output(AgentPlan)
        self._invoke_config = invoke_config or {}

    async def run(self, task: str) -> AgentPlan:
        """Return a camera placement AgentPlan for the given task brief."""
        LOGGER.info("[niepce] planning: %s", task[:120])
        messages = [
            cached_system(self._system_prompt),
            HumanMessage(content=task),
        ]
        plan: AgentPlan = await self._structured_llm.ainvoke(messages, config=self._invoke_config)
        LOGGER.info(
            "[niepce] plan: %d proposals, confidence=%.2f",
            len(plan.proposals), plan.confidence,
        )
        return plan
