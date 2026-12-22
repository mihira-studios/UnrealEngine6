"""
JeevesRunner — LangChain-based orchestrator with HITL support.

Tool calling loop:
  - delegate_to_dunia → invokes DuniaRunner, injects result as ToolMessage
  - ask_user → raises SuspendForUser (caught by service/api.py)
  - Loops until the LLM produces a text-only response (no tool calls)

History format: list of LangChain message objects (no SystemMessage).
"""

from __future__ import annotations

import asyncio
import json
import logging
from pathlib import Path
from typing import Any, Awaitable, Callable

from langchain_core.messages import (
    AIMessage,
    HumanMessage,
    ToolMessage,
)

from agents.dunia import DuniaRunner
from agents.prompt_cache import as_anthropic_tool, cached_system, cached_tool
from agents.runtime import PendingAskUser, SuspendForUser
from agents.schemas.config import AgentAllowlist

# EpisodeMemory and SceneMemory imported lazily to avoid circular imports at module load.


LOGGER = logging.getLogger("theatre.agents.jeeves")

_PROMPTS_DIR = Path(__file__).resolve().parent / "system_prompts"

EventSink = Callable[[dict[str, Any]], Awaitable[None]]

TURN_LIMIT = 12

# History compaction thresholds. Tool results from earlier user turns
# (especially Dunia's full delegation summary, which can carry scene reads)
# travel verbatim on every subsequent Jeeves LLM call. After their immediate
# round-trip they're rarely re-referenced, so on entry to a new turn we
# replace the content of any ToolMessage older than _KEEP_RECENT_TOOL_MESSAGES
# that exceeds _MAX_TOOL_MESSAGE_CHARS with a one-line placeholder.
#
# Linkage to the matching AIMessage tool_use is preserved via tool_call_id,
# so the model still sees the call/result pairing in history — just with
# the bulky body elided.
_KEEP_RECENT_TOOL_MESSAGES = 4
_MAX_TOOL_MESSAGE_CHARS = 800


def _compact_stale_tool_messages(history: list[Any]) -> list[Any]:
    if not history:
        return history
    tool_msg_indices = [i for i, m in enumerate(history) if isinstance(m, ToolMessage)]
    if len(tool_msg_indices) <= _KEEP_RECENT_TOOL_MESSAGES:
        return history
    recent_threshold = tool_msg_indices[-_KEEP_RECENT_TOOL_MESSAGES]
    out: list[Any] = []
    for i, msg in enumerate(history):
        if i < recent_threshold and isinstance(msg, ToolMessage):
            content = msg.content if isinstance(msg.content, str) else ""
            if len(content) > _MAX_TOOL_MESSAGE_CHARS:
                head = content[:200].replace("\n", " ").rstrip()
                placeholder = (
                    f"[compacted older tool result: {len(content)} chars elided] "
                    f"head: {head}…"
                )
                out.append(ToolMessage(content=placeholder, tool_call_id=msg.tool_call_id))
                continue
        out.append(msg)
    return out

_DELEGATE_TO_DUNIA_TOOL = {
    "name": "delegate_to_dunia",
    "description": (
        "Delegate a scene edit task to Dunia, the scene compositor. "
        "Pass a self-contained natural-language brief describing what you need done. "
        "Dunia handles cameras (via Niepce), character facing (direct), animation (via Ollie), "
        "and lighting (via Lumiere). "
        "Bake in all relevant context: subject names, mood, stage path if known."
    ),
    "parameters": {
        "type": "object",
        "properties": {
            "task": {
                "type": "string",
                "description": "Self-contained brief for Dunia.",
            }
        },
        "required": ["task"],
        "additionalProperties": False,
    },
}

_DELEGATE_TO_MARCO_TOOL = {
    "name": "delegate_to_marco",
    "description": (
        "Delegate to Marco ONLY when the user wants to add an asset to the stage that is "
        "not already present. Marco searches the asset catalog for matching candidates and "
        "returns their library references. Do NOT use Marco for general lookups of what is "
        "already in the scene, for prim paths of existing actors/cameras/lights, or for any "
        "read-only inventory question — those require no agent. If the asset turns out to "
        "be already in the stage, stop and tell the user; do not call Marco."
    ),
    "parameters": {
        "type": "object",
        "properties": {
            "task": {
                "type": "string",
                "description": (
                    "What asset to add and any relevant constraints "
                    "(name, category, role in the scene)."
                ),
            }
        },
        "required": ["task"],
        "additionalProperties": False,
    },
}

_DELEGATE_TO_METATRON_TOOL = {
    "name": "delegate_to_metatron",
    "description": (
        "Delegate a script or scene description to Metatron for breakdown. "
        "Use this when the user provides screenplay text or a scene description and wants "
        "a structured list of characters, locations, props, VFX, or a suggested shot list."
    ),
    "parameters": {
        "type": "object",
        "properties": {
            "task": {"type": "string", "description": "Script or scene description text for Metatron."}
        },
        "required": ["task"],
        "additionalProperties": False,
    },
}

# Mr Data is intentionally NOT bound on Jeeves right now. Keep the runner
# constructible elsewhere; just don't expose the delegation tool until we're
# ready to re-enable diagnostic queries.

_GET_CURRENT_STAGE_TOOL = {
    "name": "get_current_stage",
    "description": (
        "Resolve the currently-loaded USD stage path via Dunia's scene context. "
        "Cheap — no LLM call, no scene mutation. Call this once at the start of every "
        "user turn so subsequent routing decisions know what stage is open."
    ),
    "parameters": {
        "type": "object",
        "properties": {},
        "additionalProperties": False,
    },
}

_ASK_USER_TOOL = {
    "name": "ask_user",
    "description": (
        "Ask the user a clarifying question. The agent loop suspends; "
        "the question is shown to the user; their next message resumes this run. "
        "Use sparingly — only when you genuinely cannot proceed. "
        "Do NOT call ask_user alongside other tool calls in the same turn."
    ),
    "parameters": {
        "type": "object",
        "properties": {
            "question": {
                "type": "string",
                "description": "The exact text the user will see.",
            },
            "context": {
                "type": "string",
                "description": "Optional one-line cue for yourself across the suspend.",
            },
        },
        "required": ["question"],
        "additionalProperties": False,
    },
}


class JeevesRunner:
    def __init__(
        self,
        allowlist: AgentAllowlist,
        llm: Any,
        dunia: DuniaRunner,
        marco: Any = None,
        metatron: Any = None,
        mr_data: Any = None,
        system_prompt: str | None = None,
        scene_memory: Any = None,
        episode_memory: Any = None,
        invoke_config: dict | None = None,
    ) -> None:
        self._allowlist = allowlist
        self._system_prompt = system_prompt or (_PROMPTS_DIR / "jeeves.md").read_text(encoding="utf-8")
        # Cache the tools block (5 static tools, ~500 tokens). cached_tool also
        # normalizes the OpenAI-style `parameters` key to Anthropic's
        # `input_schema` so langchain-anthropic preserves cache_control instead
        # of running the dicts through convert_to_openai_tool and dropping it.
        _all_tools = [
            as_anthropic_tool(_GET_CURRENT_STAGE_TOOL),
            as_anthropic_tool(_DELEGATE_TO_DUNIA_TOOL),
            as_anthropic_tool(_DELEGATE_TO_MARCO_TOOL),
            as_anthropic_tool(_DELEGATE_TO_METATRON_TOOL),
            # Mr Data delegation intentionally disabled for now.
            # cache_control on the last tool covers the entire tools block.
            cached_tool(_ASK_USER_TOOL),
        ]
        self._llm = llm.bind_tools(_all_tools)
        self._invoke_config = invoke_config or {}
        self._dunia = dunia
        self._marco = marco
        self._metatron = metatron
        self._mr_data = mr_data
        self.scene_memory = scene_memory    # SceneMemory | None; accessible to service/api.py
        self.episode_memory = episode_memory  # EpisodeMemory | None; accessible to service/api.py

    async def run(
        self,
        prompt: str,
        history: list[Any] | None = None,
        resume_pending: PendingAskUser | None = None,
        event_sink: EventSink | None = None,
        conversation_id: str | None = None,
    ) -> tuple[str | PendingAskUser, list[Any]]:
        """Run one user turn. Returns (result, updated_history).

        result is:
          - str: final text response
          - PendingAskUser: Jeeves called ask_user; store this and resume on the next turn
        """
        system = cached_system(self._system_prompt)

        if resume_pending is not None:
            messages = _compact_stale_tool_messages(list(resume_pending.history))
            messages.append(ToolMessage(
                content=prompt,
                tool_call_id=resume_pending.ask_use_id,
            ))
            LOGGER.info("[jeeves] resuming from ask_user with: %s", prompt[:120])
        else:
            messages = _compact_stale_tool_messages(list(history) if history else [])
            messages.append(HumanMessage(content=prompt))

        for turn in range(TURN_LIMIT):
            response: AIMessage = await self._llm.ainvoke([system] + messages, config=self._invoke_config)
            messages.append(response)

            if event_sink and response.content:
                text_content = response.content if isinstance(response.content, str) else ""
                if text_content:
                    await event_sink({"type": "assistant_text", "agent": "jeeves", "text": text_content})

            tool_calls = getattr(response, "tool_calls", []) or []
            if not tool_calls:
                # No tool calls → final text response.
                final_text = response.content if isinstance(response.content, str) else ""
                return final_text, messages

            # Handle ask_user first (HITL).
            ask_calls = [tc for tc in tool_calls if tc["name"] == "ask_user"]
            if ask_calls:
                primary = ask_calls[0]
                question = primary["args"].get("question", "(no question)")
                LOGGER.info("[jeeves] suspending on ask_user: %s", question[:200])
                # Run any non-ask_user tool calls before suspending.
                non_ask = [tc for tc in tool_calls if tc["name"] != "ask_user"]
                for tc in non_ask:
                    result = await self._run_tool(tc, event_sink, conversation_id)
                    messages.append(ToolMessage(content=result, tool_call_id=tc["id"]))
                raise SuspendForUser(
                    question=question,
                    tool_call_id=primary["id"],
                    history=messages,
                )

            # Handle all other tool calls.
            for tc in tool_calls:
                result = await self._run_tool(tc, event_sink, conversation_id)
                messages.append(ToolMessage(content=result, tool_call_id=tc["id"]))

        warning = f"[jeeves] hit {TURN_LIMIT}-turn limit without producing a final answer."
        LOGGER.warning(warning)
        return warning, messages

    async def _run_tool(
        self,
        tc: dict,
        event_sink: EventSink | None,
        conversation_id: str | None = None,
    ) -> str:
        name = tc["name"]
        args = tc.get("args", {})

        if name == "get_current_stage":
            stage = await self._dunia.get_stage_path()
            if event_sink:
                await event_sink({"type": "stage", "stage_path": stage})
            return json.dumps({"stage_path": stage})

        if name == "delegate_to_dunia":
            task = args.get("task", "")
            LOGGER.info("[jeeves] → [dunia] delegate: %s", task[:120])
            if event_sink:
                await event_sink({"type": "delegate", "parent": "jeeves", "child": "dunia", "task": task})
            result = await self._dunia.run(
                task,
                event_sink=event_sink,
                before_execute=lambda compiled, stage: self._create_episode_shell(
                    compiled, stage, conversation_id
                ),
                after_execute=self._record_episode_execution,
            )
            return result.text

        if name == "delegate_to_marco":
            task = args.get("task", "")
            LOGGER.info("[jeeves] → [marco] delegate: %s", task[:120])
            if event_sink:
                await event_sink({"type": "delegate", "parent": "jeeves", "child": "marco", "task": task})
            if self._marco is None:
                return json.dumps({"error": "Marco agent not configured"})
            return await self._marco.run(task)

        if name == "delegate_to_metatron":
            task = args.get("task", "")
            LOGGER.info("[jeeves] → [metatron] delegate: %s", task[:120])
            if event_sink:
                await event_sink({"type": "delegate", "parent": "jeeves", "child": "metatron", "task": task})
            if self._metatron is None:
                return json.dumps({"error": "Metatron agent not configured"})
            return await self._metatron.run(task)

        if name == "delegate_to_mr_data":
            # Mr Data delegation is intentionally disabled for now.
            return json.dumps({"error": "Mr. Data delegation is disabled"})

        return json.dumps({"error": f"Unknown tool: {name}"})

    async def _create_episode_shell(
        self,
        compiled_proposals: list[Any],
        stage_path: str | None,
        conversation_id: str | None,
    ) -> str | None:
        mem = self.episode_memory
        if mem is None:
            return None
        stage = stage_path or "unknown"
        before_digest: str | None = None
        if self.scene_memory is not None and stage_path:
            try:
                status = await self.scene_memory.status(stage_path)
                before_digest = status.digest
            except Exception:
                LOGGER.debug("could not read before_digest for %s", stage_path, exc_info=True)
        try:
            episode = await mem.create_episode_shell(
                conversation_id=conversation_id,
                stage_path=stage,
                before_digest=before_digest,
                compiled_plan=compiled_proposals,
            )
            return episode.episode_id
        except Exception:
            LOGGER.warning("episode shell creation failed", exc_info=True)
            return None

    async def _record_episode_execution(
        self,
        episode_id: str | None,
        summary: Any,
        stage_path: str | None,
    ) -> None:
        if episode_id is None or self.episode_memory is None:
            return
        mem = self.episode_memory
        after_digest: str | None = None
        if self.scene_memory is not None and stage_path:
            try:
                graph = await self.scene_memory.refresh(stage_path)
                after_digest = graph.digest
            except Exception:
                LOGGER.debug("could not refresh after_digest for %s", stage_path, exc_info=True)
        try:
            await mem.record_execution(
                episode_id=episode_id,
                summary=summary,
                after_digest=after_digest,
            )
            asyncio.create_task(
                _background(mem.enrich_episode(
                    episode_id=episode_id,
                    summary=summary,
                )),
                name=f"enrich-{episode_id}",
            )
        except Exception:
            LOGGER.warning("episode execution recording failed", exc_info=True)


async def _background(coro: Any) -> None:
    try:
        await coro
    except Exception:
        LOGGER.warning("background episode task failed", exc_info=True)
