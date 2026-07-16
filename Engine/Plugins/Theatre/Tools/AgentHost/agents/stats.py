"""
Per-turn telemetry: LLM invocations, token usage, tool dispatches, agents
involved, capability gaps, execution outcomes, wall clock.

Threaded through async tasks via a ContextVar so every LLM callback and the
dispatch caller can record into the same accumulator without explicit
parameter plumbing.

Wire format: a single `{"type": "stats", "data": {...}}` NDJSON event is
emitted at end-of-turn.
"""

from __future__ import annotations

import logging
from contextvars import ContextVar
from dataclasses import dataclass, field
from datetime import datetime, timezone
from typing import Any

from langchain_core.callbacks import AsyncCallbackHandler

_LOGGER = logging.getLogger("theatre.agents.stats")

# Set per-turn in service/api.py; None outside a request.
current_stats: ContextVar["TurnStats | None"] = ContextVar("turn_stats", default=None)


def _agent_from_action_id(action_id: str) -> str:
    """action_id format: <turn_id>.<agent>.<delegation_ord>.<proposal_ord>"""
    if not action_id:
        return ""
    parts = action_id.split(".")
    return parts[1] if len(parts) >= 2 else ""


@dataclass
class _AgentLLM:
    invocations: int = 0
    input_tokens: int = 0
    output_tokens: int = 0
    total_tokens: int = 0


@dataclass
class TurnStats:
    started_at: datetime = field(default_factory=lambda: datetime.now(timezone.utc))
    ended_at: datetime | None = None

    llm_total_invocations: int = 0
    llm_by_agent: dict[str, _AgentLLM] = field(default_factory=dict)
    llm_input_tokens: int = 0
    llm_output_tokens: int = 0
    llm_total_tokens: int = 0

    tool_invocations: int = 0
    tool_by_name: dict[str, int] = field(default_factory=dict)
    tool_by_agent: dict[str, dict[str, int]] = field(default_factory=dict)
    tool_failures: dict[str, int] = field(default_factory=dict)
    tool_skipped: dict[str, int] = field(default_factory=dict)

    agents_in_order: list[str] = field(default_factory=list)
    _agents_seen: set[str] = field(default_factory=set)

    capability_gaps: list[str] = field(default_factory=list)

    proposals_succeeded: int = 0
    proposals_failed: int = 0
    proposals_skipped: int = 0

    # ------------------------------------------------------------------
    # Recorders
    # ------------------------------------------------------------------

    def record_agent(self, agent: str) -> None:
        if not agent or agent in self._agents_seen:
            return
        self._agents_seen.add(agent)
        self.agents_in_order.append(agent)

    def record_llm(self, agent: str, input_tokens: int, output_tokens: int, total_tokens: int) -> None:
        self.llm_total_invocations += 1
        self.llm_input_tokens += input_tokens
        self.llm_output_tokens += output_tokens
        self.llm_total_tokens += total_tokens
        key = agent or "unknown"
        bucket = self.llm_by_agent.setdefault(key, _AgentLLM())
        bucket.invocations += 1
        bucket.input_tokens += input_tokens
        bucket.output_tokens += output_tokens
        bucket.total_tokens += total_tokens
        if agent:
            self.record_agent(agent)

    def record_tool(self, tool_name: str, status: str, agent: str = "") -> None:
        self.tool_invocations += 1
        self.tool_by_name[tool_name] = self.tool_by_name.get(tool_name, 0) + 1
        if status == "failed":
            self.tool_failures[tool_name] = self.tool_failures.get(tool_name, 0) + 1
        elif status == "skipped":
            self.tool_skipped[tool_name] = self.tool_skipped.get(tool_name, 0) + 1
        if agent:
            per_agent = self.tool_by_agent.setdefault(agent, {})
            per_agent[tool_name] = per_agent.get(tool_name, 0) + 1
            self.record_agent(agent)

    def record_exec_step(self, status: str) -> None:
        if status == "success":
            self.proposals_succeeded += 1
        elif status == "failed":
            self.proposals_failed += 1
        elif status == "skipped":
            self.proposals_skipped += 1

    def record_capability_gap(self, summary: str) -> None:
        if summary:
            self.capability_gaps.append(summary[:200])

    def observe_event(self, ev: dict[str, Any]) -> None:
        """Update from observable NDJSON events fired by the runner."""
        etype = ev.get("type")
        if etype == "delegate":
            self.record_agent(ev.get("child", ""))
        elif etype == "plan":
            self.record_agent(ev.get("agent", ""))
        elif etype == "exec_step":
            status = ev.get("status", "")
            tool = ev.get("tool") or ev.get("label") or "?"
            agent = _agent_from_action_id(ev.get("action_id", ""))
            if status in ("success", "failed", "skipped"):
                # `running`/`expanding` are intermediate; only count terminal states.
                self.record_tool(tool, status, agent)
                self.record_exec_step(status)
            if ev.get("error_kind") == "capability_gap":
                self.record_capability_gap(ev.get("error", ""))

    # ------------------------------------------------------------------
    # Lifecycle
    # ------------------------------------------------------------------

    def finalize(self) -> None:
        if self.ended_at is None:
            self.ended_at = datetime.now(timezone.utc)

    def wall_clock_ms(self) -> float:
        end = self.ended_at or datetime.now(timezone.utc)
        return (end - self.started_at).total_seconds() * 1000.0

    def to_dict(self) -> dict[str, Any]:
        self.finalize()
        return {
            "wall_clock_ms": round(self.wall_clock_ms(), 2),
            "llm": {
                "invocations": self.llm_total_invocations,
                "input_tokens": self.llm_input_tokens,
                "output_tokens": self.llm_output_tokens,
                "total_tokens": self.llm_total_tokens,
                "by_agent": {
                    agent: {
                        "invocations": v.invocations,
                        "input_tokens": v.input_tokens,
                        "output_tokens": v.output_tokens,
                        "total_tokens": v.total_tokens,
                    }
                    for agent, v in self.llm_by_agent.items()
                },
            },
            "tools": {
                "invocations": self.tool_invocations,
                "by_name": dict(self.tool_by_name),
                "by_agent": {a: dict(v) for a, v in self.tool_by_agent.items()},
                "failures": dict(self.tool_failures),
                "skipped": dict(self.tool_skipped),
            },
            "execution": {
                "succeeded": self.proposals_succeeded,
                "failed": self.proposals_failed,
                "skipped": self.proposals_skipped,
                "capability_gaps": len(self.capability_gaps),
            },
            "agents_involved": list(self.agents_in_order),
            "capability_gap_summaries": list(self.capability_gaps),
        }

    def format_human(self) -> str:
        """One-screen dev-readable summary for stdout."""
        d = self.to_dict()
        lines = [
            f"[stats] {d['wall_clock_ms']:.0f} ms",
            f"[stats] LLM: {d['llm']['invocations']} calls, "
            f"{d['llm']['input_tokens']} in / {d['llm']['output_tokens']} out "
            f"/ {d['llm']['total_tokens']} total tokens",
        ]
        for agent, v in d["llm"]["by_agent"].items():
            lines.append(
                f"[stats]   {agent}: {v['invocations']} calls, "
                f"{v['input_tokens']} in / {v['output_tokens']} out / {v['total_tokens']} total"
            )
        lines.append(
            f"[stats] Tools: {d['tools']['invocations']} dispatched"
        )
        for tool, count in d["tools"]["by_name"].items():
            fail = d["tools"]["failures"].get(tool, 0)
            skip = d["tools"]["skipped"].get(tool, 0)
            suffix = ""
            if fail or skip:
                suffix = f"  ({fail} failed, {skip} skipped)"
            lines.append(f"[stats]   {tool}: {count}{suffix}")
        if d["tools"]["by_agent"]:
            lines.append("[stats] Tools by agent:")
            for agent, tools in d["tools"]["by_agent"].items():
                pieces = ", ".join(f"{t}={n}" for t, n in tools.items())
                lines.append(f"[stats]   {agent}: {pieces}")
        lines.append(
            f"[stats] Execution: {d['execution']['succeeded']} ok / "
            f"{d['execution']['failed']} fail / "
            f"{d['execution']['skipped']} skip / "
            f"{d['execution']['capability_gaps']} capability gap(s)"
        )
        lines.append(
            f"[stats] Agents involved: {', '.join(d['agents_involved']) or '(none)'}"
        )
        return "\n".join(lines)


# ---------------------------------------------------------------------------
# LangChain callback — attributes token usage to the active TurnStats
# ---------------------------------------------------------------------------

_AGENT_TAG_PREFIX = "agent:"


def _agent_from_tags(tags: list[str] | None) -> str:
    for t in tags or []:
        if isinstance(t, str) and t.startswith(_AGENT_TAG_PREFIX):
            return t[len(_AGENT_TAG_PREFIX):]
    return ""


class StatsCallback(AsyncCallbackHandler):
    """Reads `usage_metadata` from chat-model responses into the current TurnStats.

    Inherits from AsyncCallbackHandler so the callback runs in the same asyncio
    task as the dispatching code — ContextVar (`current_stats`) is preserved.
    Sync callbacks would be dispatched to an executor thread where the
    ContextVar would be missing.
    """

    raise_error = False

    async def on_llm_end(self, response: Any, *, tags: list[str] | None = None, **kwargs: Any) -> None:  # type: ignore[override]
        stats = current_stats.get()
        if stats is None:
            _LOGGER.debug("StatsCallback fired but no current_stats was set")
            return
        agent = _agent_from_tags(tags)
        try:
            usage = self._extract_usage(response)
        except Exception:
            _LOGGER.debug("StatsCallback usage extraction failed", exc_info=True)
            usage = (0, 0, 0)
        in_tok, out_tok, total = usage
        stats.record_llm(agent, in_tok, out_tok, total)
        if in_tok == 0 and out_tok == 0:
            _LOGGER.debug(
                "StatsCallback got zero token usage from response of type %s",
                type(response).__name__,
            )

    @staticmethod
    def _extract_usage(response: Any) -> tuple[int, int, int]:
        # langchain-core LLMResult: response.generations is list[list[Generation]]
        generations = getattr(response, "generations", None) or []
        for batch in generations:
            for gen in batch:
                msg = getattr(gen, "message", None)
                if msg is None:
                    continue
                usage = getattr(msg, "usage_metadata", None)
                if usage:
                    return (
                        int(usage.get("input_tokens", 0) or 0),
                        int(usage.get("output_tokens", 0) or 0),
                        int(usage.get("total_tokens", 0) or 0),
                    )
                # Anthropic/OpenAI legacy: response_metadata or additional_kwargs
                rm = getattr(msg, "response_metadata", None) or {}
                u = rm.get("usage") or rm.get("token_usage") or {}
                if u:
                    in_t = int(u.get("input_tokens", u.get("prompt_tokens", 0)) or 0)
                    out_t = int(u.get("output_tokens", u.get("completion_tokens", 0)) or 0)
                    return (in_t, out_t, in_t + out_t)
        # llm_output fallback
        llm_output = getattr(response, "llm_output", None) or {}
        u = llm_output.get("token_usage") or llm_output.get("usage") or {}
        if u:
            in_t = int(u.get("input_tokens", u.get("prompt_tokens", 0)) or 0)
            out_t = int(u.get("output_tokens", u.get("completion_tokens", 0)) or 0)
            return (in_t, out_t, in_t + out_t)
        return (0, 0, 0)
