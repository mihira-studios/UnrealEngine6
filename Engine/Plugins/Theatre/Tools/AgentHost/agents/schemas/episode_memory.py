from __future__ import annotations

from datetime import datetime
from enum import Enum
from typing import Literal

from pydantic import BaseModel, Field

from agents.schemas.execution import ExecutionStatus
from agents.schemas.planning import SemanticIntentType


class FeedbackLabel(str, Enum):
    ACCEPTED = "accepted"
    REJECTED = "rejected"
    ADJUSTED = "adjusted"
    SUPERSEDED = "superseded"
    UNKNOWN = "unknown"


class FeedbackSource(str, Enum):
    EXPLICIT = "explicit"
    INFERRED = "inferred"
    SYSTEM = "system"
    UNKNOWN = "unknown"


class EpisodeStatus(str, Enum):
    OPEN = "open"
    RECORDED = "recorded"
    ORPHANED = "orphaned"
    CLOSED = "closed"


class EpisodeTaskType(str, Enum):
    CAMERA_PLACEMENT = "camera_placement"
    LIGHTING = "lighting"
    ASSET_PLACEMENT = "asset_placement"
    FACE_TARGET = "face_target"
    ANIMATION = "animation"
    SCENE_QUERY = "scene_query"
    UNKNOWN = "unknown"


class EpisodeIntent(BaseModel):
    task_types: list[EpisodeTaskType] = Field(default_factory=list)
    subject_refs: list[str] = Field(default_factory=list)
    style_tags: list[str] = Field(default_factory=list)
    constraints: list[str] = Field(default_factory=list)
    summary: str = ""


class EpisodeActionSummary(BaseModel):
    action_id: str
    agent: str
    tool_name: str | None = None
    semantic_intent_type: SemanticIntentType | None = None
    affected_prim_ids: list[str] = Field(default_factory=list)
    status: ExecutionStatus
    summary: str


class EpisodeFeedback(BaseModel):
    label: FeedbackLabel = FeedbackLabel.UNKNOWN
    source: FeedbackSource = FeedbackSource.UNKNOWN
    confidence: float = Field(default=0.0, ge=0.0, le=1.0)
    evidence_summary: str = ""


class EpisodeRetrievalText(BaseModel):
    intent_text: str | None = None
    outcome_text: str | None = None
    preference_text: str | None = None


class EncodedEpisode(BaseModel):
    episode_id: str
    schema_version: int = 1
    status: EpisodeStatus = EpisodeStatus.OPEN
    conversation_id: str | None = None
    stage_path: str
    before_digest: str | None = None
    after_digest: str | None = None
    supersedes_episode_id: str | None = None
    created_at: datetime
    updated_at: datetime
    intent: EpisodeIntent
    actions: list[EpisodeActionSummary] = Field(default_factory=list)
    affected_prim_ids: list[str] = Field(default_factory=list)
    feedback: EpisodeFeedback = Field(default_factory=EpisodeFeedback)
    retrieval_text: EpisodeRetrievalText = Field(default_factory=EpisodeRetrievalText)
    embedding_refs: dict[str, str] = Field(default_factory=dict)


# ---------------------------------------------------------------------------
# Vector index types (used by Phase 4 — defined here so schemas are stable)
# ---------------------------------------------------------------------------

class EpisodeVectorRecord(BaseModel):
    vector_id: str  # f"{episode_id}:{field}"
    episode_id: str
    field: Literal["intent", "outcome", "preference"]
    embedding: list[float]
    embedding_model: str
    embedding_version: str
    metadata: dict[str, str] = Field(default_factory=dict)


class EpisodeVectorHit(BaseModel):
    vector_id: str
    episode_id: str
    field: Literal["intent", "outcome", "preference"]
    score: float
    metadata: dict[str, str] = Field(default_factory=dict)


# ---------------------------------------------------------------------------
# Query / retrieval
# ---------------------------------------------------------------------------

class EpisodeQuery(BaseModel):
    stage_path: str | None = None
    current_scene_digest: str | None = None
    statuses: list[EpisodeStatus] | None = None
    task_types: list[EpisodeTaskType] = Field(default_factory=list)
    prim_ids: list[str] = Field(default_factory=list)
    feedback_labels: list[FeedbackLabel] = Field(default_factory=list)
    min_feedback_confidence: float = 0.0
    text: str | None = None
    vector_fields: list[Literal["intent", "outcome", "preference"]] = Field(
        default_factory=lambda: ["intent"]
    )
    limit: int = 8


class EpisodeHit(BaseModel):
    episode: EncodedEpisode
    score: float | None = None
    matched_field: str | None = None
    reason: str


class EpisodeQueryResponse(BaseModel):
    query: EpisodeQuery
    hits: list[EpisodeHit]
