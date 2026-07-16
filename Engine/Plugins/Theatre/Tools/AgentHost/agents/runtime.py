"""
Runtime types shared between agent runners and the service layer.

Contains:
- PendingAskUser / SuspendForUser: HITL state used by JeevesRunner and service/api.py
"""

from __future__ import annotations

import logging
from dataclasses import dataclass
from typing import Any, Union

LOGGER = logging.getLogger("theatre.agents.runtime")

# ---------------------------------------------------------------------------
# HITL types (used by JeevesRunner and service/api.py)
# ---------------------------------------------------------------------------

@dataclass
class PendingAskUser:
    """Stored by api.py between user turns when Jeeves suspends on ask_user."""
    question: str
    ask_use_id: str          # legacy field name (used by old tests)
    pending_results: list[Any]  # tool_result blocks for legacy Agent; empty for JeevesRunner
    history: list[Any]          # conversation messages (no SystemMessage)

    @property
    def ask_tool_call_id(self) -> str:
        """Alias used by JeevesRunner."""
        return self.ask_use_id


class SuspendForUser(Exception):
    """Raised by JeevesRunner to cleanly unwind the LangChain loop."""
    def __init__(self, question: str, tool_call_id: str, history: list[Any]) -> None:
        self.question = question
        self.tool_call_id = tool_call_id
        self.history = history
        super().__init__(question)


RunResult = Union[str, PendingAskUser]
