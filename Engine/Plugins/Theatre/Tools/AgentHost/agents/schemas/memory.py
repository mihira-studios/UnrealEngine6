from __future__ import annotations

from datetime import datetime
from enum import Enum
from typing import Any, Literal

from pydantic import BaseModel, Field

from theatre_core.schemas.scene import AnyNode, PrimType


class EntityTensorLayout(BaseModel):
    entity_type: PrimType
    schema_version: int = 1
    field_names: list[str]
    tensor_dim: int
    categorical_fields: dict[str, dict[str, int]] = Field(default_factory=dict)
    optional_field_indices: list[int] = Field(default_factory=list)


class EncodedEntityBlock(BaseModel):
    entity_type: PrimType
    prim_ids: list[str]
    tensor_bytes: bytes
    tensor_shape: tuple[int, int]
    tensor_dtype: Literal["float32"] = "float32"
    byte_order: Literal["little"] = "little"
    null_mask_bytes: bytes | None = None
    layout: EntityTensorLayout


class EncodedScene(BaseModel):
    stage_path: str
    schema_version: int = 1
    blocks: dict[str, EncodedEntityBlock] = Field(default_factory=dict)
    node_records: dict[str, dict[str, Any]] = Field(default_factory=dict)
    world_bases: dict[str, dict[str, Any]] = Field(default_factory=dict)
    digest: str
    encoded_at: datetime


class MemoryStatus(BaseModel):
    stage_path: str
    schema_version: int
    last_encoded_at: datetime | None = None
    last_observed_at: datetime | None = None
    digest: str | None = None
    entity_counts: dict[str, int] = Field(default_factory=dict)


class QueryType(str, Enum):
    BY_TYPE = "by_type"
    BY_NAME = "by_name"
    BY_PROXIMITY = "by_proximity"
    BY_PARENT = "by_parent"


class QueryRequest(BaseModel):
    stage_path: str
    query_type: QueryType
    filters: dict[str, Any] = Field(default_factory=dict)
    limit: int = 50
    cursor: str | None = None


class QueryResponse(BaseModel):
    query: QueryRequest
    results: list[AnyNode]
    total_matched: int
    next_cursor: str | None = None
    encoded_at: datetime
