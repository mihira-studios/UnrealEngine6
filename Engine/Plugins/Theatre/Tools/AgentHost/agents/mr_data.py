"""
MrDataRunner — read-only scene diagnostics agent.
Called by JeevesRunner. Returns a plan that is executed deterministically,
then returns a diagnostic report.
"""

from __future__ import annotations

import logging
from pathlib import Path
from typing import Any, Awaitable, Callable

from langchain_core.messages import HumanMessage

from agents.compiler import PlanCompiler
from agents.prompt_cache import cached_system
from agents.executor import DeterministicExecutor
from agents.schemas.config import AgentAllowlist
from agents.schemas.execution import ExecutionSummary
from agents.schemas.planning import AgentPlan

LOGGER = logging.getLogger("theatre.agents.mr_data")

_PROMPTS_DIR = Path(__file__).resolve().parent / "system_prompts"

DispatchFn = Callable[[str, dict[str, Any]], Awaitable[str]]


class MrDataRunner:
    """
    Read-only diagnostics agent. Produces an AgentPlan restricted to non-mutating
    querylib tools; deterministic execution owns bridge dispatch.
    """

    def __init__(
        self,
        allowlist: AgentAllowlist,
        llm: Any,
        dispatch: DispatchFn,
        system_prompt: str | None = None,
        invoke_config: dict | None = None,
    ) -> None:
        self._allowlist = allowlist
        self._dispatch = dispatch
        self._system_prompt = system_prompt or (_PROMPTS_DIR / "mr_data.md").read_text(encoding="utf-8")
        self._structured_llm = llm.with_structured_output(AgentPlan)
        self._invoke_config = invoke_config or {}
        self._executor = DeterministicExecutor(
            dispatch=dispatch,
            allowed_tools=allowlist.allow,
            allowed_tools_by_agent={allowlist.name: allowlist.allow},
        )

    async def run(self, task: str) -> str:
        LOGGER.info("[mr_data] diagnostic query: %s", task[:120])
        messages: list[Any] = [
            cached_system(self._system_prompt),
            HumanMessage(content=(
                f"{task}\n\n"
                "Return one AgentPlan. Use only TOOL_CALL proposals for allowlisted querylib tools. "
                "Set agent='mr_data'. Do not call tools directly."
            )),
        ]
        plan: AgentPlan = await self._structured_llm.ainvoke(messages, config=self._invoke_config)
        compiled = PlanCompiler().compile([plan])
        summary = await self._executor.run(compiled, agent="mr_data", stage_path="")
        return _summarize(summary)


def _summarize(summary: ExecutionSummary) -> str:
    if summary.total == 0:
        return "Mr Data found no diagnostic queries to run."
    parts = [
        f"Mr Data executed {summary.total} diagnostic actions: "
        f"{summary.succeeded} succeeded, {summary.failed} failed, {summary.skipped} skipped."
    ]
    for result in summary.results:
        if result.status.value == "success":
            parts.append(f"{result.tool_name}: {result.result}")
        elif result.error:
            parts.append(f"{result.tool_name or result.action_id}: {result.error}")
    return "\n".join(parts)
