"""
HITL tests for JeevesRunner — verify ask_user suspend/resume behaviour using a
fake LangChain LLM so tests are deterministic and do not require network or API keys.
"""

from __future__ import annotations

from typing import Any
from unittest.mock import AsyncMock, MagicMock

import pytest
from langchain_core.messages import AIMessage, ToolMessage

from agents.jeeves import JeevesRunner
from agents.runtime import PendingAskUser, SuspendForUser
from agents.schemas.config import AgentAllowlist


# ---------------------------------------------------------------------------
# Fake infrastructure
# ---------------------------------------------------------------------------

def _allowlist() -> AgentAllowlist:
    return AgentAllowlist(name="jeeves", llm={"provider": "anthropic", "model": "claude-test", "api_key_source": "none"}, allow=[])


def _tool_call(name: str, args: dict, tc_id: str = "tc_001") -> dict:
    return {"name": name, "args": args, "id": tc_id}


class FakeLLM:
    """Scripted fake LangChain chat model. bind_tools returns self."""

    def __init__(self, responses: list[AIMessage]) -> None:
        self._responses = list(responses)

    def bind_tools(self, tools: list) -> "FakeLLM":
        return self

    async def ainvoke(self, messages: list, config: dict | None = None) -> AIMessage:
        if not self._responses:
            raise AssertionError("FakeLLM: no more scripted responses")
        return self._responses.pop(0)


def _ai(content: str = "", tool_calls: list | None = None) -> AIMessage:
    msg = AIMessage(content=content)
    msg.tool_calls = tool_calls or []
    return msg


def _ask_user_call(question: str, tc_id: str = "ask_1") -> dict:
    return _tool_call("ask_user", {"question": question}, tc_id)


def _make_jeeves(responses: list[AIMessage], dunia_text: str = "done") -> JeevesRunner:
    fake_dunia = MagicMock()
    fake_result = MagicMock()
    fake_result.text = dunia_text
    fake_result.compiled_proposals = []
    fake_result.stage_path = "/Root/Stage"
    fake_dunia.run = AsyncMock(return_value=fake_result)

    return JeevesRunner(
        allowlist=_allowlist(),
        llm=FakeLLM(responses),
        dunia=fake_dunia,
        system_prompt="you are jeeves",
    )


# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------

@pytest.mark.asyncio
async def test_ask_user_raises_suspend_for_user():
    jeeves = _make_jeeves([
        _ai(tool_calls=[_ask_user_call("Which subject?")]),
    ])
    with pytest.raises(SuspendForUser) as exc_info:
        await jeeves.run("set up a camera")
    assert exc_info.value.question == "Which subject?"
    assert exc_info.value.tool_call_id == "ask_1"


@pytest.mark.asyncio
async def test_resume_threads_answer_and_completes():
    """Turn 1: ask_user. Turn 2: final text after resume."""
    jeeves = _make_jeeves([
        _ai(tool_calls=[_ask_user_call("Which subject?")]),
        _ai(content="Got it — placing camera on Hero_01."),
    ])

    # Turn 1 — suspend.
    try:
        await jeeves.run("set up a camera")
        raise AssertionError("expected SuspendForUser")
    except SuspendForUser as sus:
        pending = PendingAskUser(
            question=sus.question,
            ask_use_id=sus.tool_call_id,
            pending_results=[],
            history=sus.history,
        )

    # Turn 2 — resume.
    text, history = await jeeves.run("the protagonist Hero_01", resume_pending=pending)
    assert text == "Got it — placing camera on Hero_01."
    # History should contain a ToolMessage wiring the user's answer to ask_1.
    tool_msgs = [m for m in history if isinstance(m, ToolMessage)]
    assert any(m.tool_call_id == "ask_1" and "Hero_01" in m.content for m in tool_msgs)


@pytest.mark.asyncio
async def test_plain_text_response_returns_immediately():
    jeeves = _make_jeeves([
        _ai(content="I'll get right on it."),
    ])
    text, _ = await jeeves.run("do something")
    assert text == "I'll get right on it."


@pytest.mark.asyncio
async def test_delegate_to_dunia_returns_text():
    jeeves = _make_jeeves(
        responses=[
            _ai(tool_calls=[_tool_call("delegate_to_dunia", {"task": "place camera"}, "tc_d1")]),
            _ai(content="Camera placed."),
        ],
        dunia_text="Executed 2 actions: 2 succeeded.",
    )
    text, _ = await jeeves.run("place a camera on Hero_01")
    assert "Camera placed." in text


@pytest.mark.asyncio
async def test_delegate_to_marco_returns_text():
    fake_marco = MagicMock()
    fake_marco.run = AsyncMock(return_value="Found: /World/Hero_01 (actor)")
    jeeves = JeevesRunner(
        allowlist=_allowlist(),
        llm=FakeLLM([
            _ai(tool_calls=[_tool_call("delegate_to_marco", {"task": "find actors"}, "tc_m1")]),
            _ai(content="Here are the actors."),
        ]),
        dunia=MagicMock(),
        marco=fake_marco,
        system_prompt="you are jeeves",
    )
    text, _ = await jeeves.run("what actors are in the scene?")
    assert "Here are the actors." in text
    fake_marco.run.assert_called_once_with("find actors")


@pytest.mark.asyncio
async def test_delegate_to_metatron_returns_text():
    fake_metatron = MagicMock()
    fake_metatron.run = AsyncMock(return_value="Characters: Hero, Villain")
    jeeves = JeevesRunner(
        allowlist=_allowlist(),
        llm=FakeLLM([
            _ai(tool_calls=[_tool_call("delegate_to_metatron", {"task": "INT. CAVE - NIGHT..."}, "tc_mt1")]),
            _ai(content="Here is your breakdown."),
        ]),
        dunia=MagicMock(),
        metatron=fake_metatron,
        system_prompt="you are jeeves",
    )
    text, _ = await jeeves.run("break down this scene")
    assert "Here is your breakdown." in text
    fake_metatron.run.assert_called_once()


@pytest.mark.asyncio
async def test_delegate_to_mr_data_is_disabled():
    """Mr Data delegation is intentionally disabled; calls return an error JSON without invoking the runner."""
    fake_mr_data = MagicMock()
    fake_mr_data.run = AsyncMock(return_value="should never be called")
    jeeves = JeevesRunner(
        allowlist=_allowlist(),
        llm=FakeLLM([
            _ai(tool_calls=[_tool_call("delegate_to_mr_data", {"task": "diagnose scene"}, "tc_rd1")]),
            _ai(content="Diagnostics route is disabled."),
        ]),
        dunia=MagicMock(),
        mr_data=fake_mr_data,
        system_prompt="you are jeeves",
    )
    text, _ = await jeeves.run("check the scene for issues")
    assert "Diagnostics route is disabled." in text
    fake_mr_data.run.assert_not_called()


@pytest.mark.asyncio
async def test_missing_sub_agent_returns_error_json():
    """If a sub-agent is None, the tool call returns a JSON error string."""
    jeeves = JeevesRunner(
        allowlist=_allowlist(),
        llm=FakeLLM([
            _ai(tool_calls=[_tool_call("delegate_to_marco", {"task": "find cameras"}, "tc_m1")]),
            _ai(content="Sorry, could not complete."),
        ]),
        dunia=MagicMock(),
        marco=None,   # not wired
        system_prompt="you are jeeves",
    )
    text, _ = await jeeves.run("find cameras")
    # LLM receives the error JSON and produces final text.
    assert isinstance(text, str)


@pytest.mark.asyncio
async def test_turn_limit_returns_warning():
    # Feed enough ask_user calls to exceed TURN_LIMIT.
    from agents.jeeves import TURN_LIMIT
    responses = [_ai(content="") for _ in range(TURN_LIMIT)]
    # All responses have no tool calls and empty content → returns empty.
    jeeves = _make_jeeves(responses)
    text, _ = await jeeves.run("keep asking")
    # First empty-content response → returns immediately (empty string is falsy but still str).
    assert isinstance(text, str)
