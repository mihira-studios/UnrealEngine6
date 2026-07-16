from __future__ import annotations

from enum import Enum
from typing import Any

from pydantic import BaseModel, Field


class ProposalKind(str, Enum):
    TOOL_CALL = "tool_call"
    SEMANTIC_INTENT = "semantic_intent"
    CAPABILITY_GAP = "capability_gap"


class SemanticIntentType(str, Enum):
    CAMERA_PLACEMENT = "camera_placement"
    FACE_TARGET = "face_target"
    LIGHT_PLACEMENT = "light_placement"
    ANIMATE_FACE_TARGET = "animate_face_target"


class SemanticIntent(BaseModel):
    intent_type: SemanticIntentType
    payload: dict[str, Any] = Field(default_factory=dict)


class CapabilityGap(BaseModel):
    intended_action: str
    why_existing_tools_insufficient: str
    suggested_signature: str
    blocking: bool = True


class ActionProposal(BaseModel):
    action_id: str | None = None
    local_ref: str | None = None
    label: str | None = None
    agent: str
    proposal_kind: ProposalKind = ProposalKind.TOOL_CALL
    tool_name: str | None = None
    arguments: dict[str, Any] = Field(default_factory=dict)
    semantic_intent: SemanticIntent | None = None
    capability_gap: CapabilityGap | None = None
    depends_on_local: list[str] = Field(default_factory=list)
    depends_on: list[str] = Field(default_factory=list)
    rationale: str = ""


class AgentPlan(BaseModel):
    agent: str
    goal: str
    proposals: list[ActionProposal]
    confidence: float = Field(default=1.0, ge=0.0, le=1.0)
    notes: str = ""
