"""
Shared scene graph types. Imported by theatre_mcp, agents, and tests.
Never import scene schemas from the agents package — this module is the
single source of truth so MCP and the agent runtime stay decoupled.
"""

from __future__ import annotations

import hashlib
import json
from datetime import datetime, timezone
from enum import Enum
from typing import Annotated, Literal

from pydantic import BaseModel, Field


SCHEMA_VERSION = 1


class Vec3f(BaseModel):
    x: float
    y: float
    z: float


class Quatf(BaseModel):
    w: float
    x: float
    y: float
    z: float


class Transform(BaseModel):
    translation: Vec3f
    rotation: Quatf
    scale: Vec3f = Field(default_factory=lambda: Vec3f(x=1.0, y=1.0, z=1.0))


class BasisVectors(BaseModel):
    forward: Vec3f
    right: Vec3f
    up: Vec3f


class PrimType(str, Enum):
    CAMERA = "camera"
    LIGHT = "light"
    ASSET = "asset"
    SCOPE = "scope"
    TRANSFORM = "transform"
    UNKNOWN = "unknown"


class LightType(str, Enum):
    RECT = "rect"
    SPHERE = "sphere"
    DISK = "disk"
    DISTANT = "distant"
    DOME = "dome"


class SceneNode(BaseModel):
    """Base record. Not a direct AnyNode variant — each subclass declares a Literal prim_type."""
    prim_id: str
    prim_type: PrimType
    name: str
    parent_id: str | None = None
    children: list[str] = Field(default_factory=list)


class CameraNode(SceneNode):
    prim_type: Literal[PrimType.CAMERA] = PrimType.CAMERA
    focal_mm: float
    sensor_width_mm: float
    sensor_height_mm: float
    clipping_near_cm: float
    clipping_far_cm: float
    f_stop: float | None = None
    focus_distance_cm: float | None = None
    projection: Literal["perspective", "orthographic"] = "perspective"
    transform: Transform


class LightNode(SceneNode):
    prim_type: Literal[PrimType.LIGHT] = PrimType.LIGHT
    light_type: LightType
    intensity: float
    color: Vec3f
    radius_cm: float | None = None
    width_cm: float | None = None
    height_cm: float | None = None
    transform: Transform


class AssetNode(SceneNode):
    prim_type: Literal[PrimType.ASSET] = PrimType.ASSET
    asset_path: str
    asset_category: str = "unknown"
    transform: Transform
    bound_min: Vec3f
    bound_max: Vec3f


class ScopeNode(SceneNode):
    prim_type: Literal[PrimType.SCOPE] = PrimType.SCOPE


class TransformNode(SceneNode):
    prim_type: Literal[PrimType.TRANSFORM] = PrimType.TRANSFORM
    transform: Transform


class UnknownNode(SceneNode):
    prim_type: Literal[PrimType.UNKNOWN] = PrimType.UNKNOWN


AnyNode = Annotated[
    CameraNode | LightNode | AssetNode | ScopeNode | TransformNode | UnknownNode,
    Field(discriminator="prim_type"),
]


class SceneGraph(BaseModel):
    stage_path: str
    schema_version: int = SCHEMA_VERSION
    nodes: dict[str, AnyNode]
    world_bases: dict[str, BasisVectors] = Field(default_factory=dict)
    digest: str = ""
    captured_at: datetime = Field(default_factory=lambda: datetime.now(timezone.utc))

    def compute_digest(self) -> str:
        """SHA-256 over canonical authored-scene JSON, excluding world_bases, digest, and captured_at."""
        data = self.model_dump(
            mode="json",
            exclude={"digest", "captured_at", "world_bases"},
        )
        canonical = json.dumps(
            data,
            sort_keys=True,
            separators=(",", ":"),
            ensure_ascii=False,
            allow_nan=False,
        )
        return hashlib.sha256(canonical.encode("utf-8")).hexdigest()

    def with_digest(self) -> "SceneGraph":
        """Return a copy with digest computed and set."""
        d = self.compute_digest()
        return self.model_copy(update={"digest": d})


class SchemaMismatchError(Exception):
    def __init__(self, expected_version: int, received_version: int, schema_name: str) -> None:
        self.expected_version = expected_version
        self.received_version = received_version
        self.schema_name = schema_name
        super().__init__(
            f"{schema_name} schema version mismatch: "
            f"expected {expected_version}, received {received_version}"
        )
