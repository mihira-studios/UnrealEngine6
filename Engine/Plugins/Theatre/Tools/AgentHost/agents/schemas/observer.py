from __future__ import annotations

from datetime import datetime
from enum import Enum

from pydantic import BaseModel, Field


class ChangeSource(str, Enum):
    AGENT_TOOL = "agent_tool"
    USER_EDIT = "user_edit"
    OFFLINE = "offline"


class ChangeType(str, Enum):
    ADDED = "added"
    REMOVED = "removed"
    MODIFIED = "modified"
    MOVED = "moved"


class SceneChangeEvent(BaseModel):
    event_id: str
    stage_path: str
    root_layer: str | None = None
    timestamp: datetime
    source: ChangeSource
    agent_name: str | None = None
    action_id: str | None = None
    changed_layers: list[str] = Field(default_factory=list)
    affected_prims: list[str] = Field(default_factory=list)
    change_type: ChangeType
    before_digest: str | None = None
    after_digest: str
    transaction_label: str | None = None


class EventJournal(BaseModel):
    stage_path: str
    schema_version: int = 1
    events: list[SceneChangeEvent] = Field(default_factory=list)
