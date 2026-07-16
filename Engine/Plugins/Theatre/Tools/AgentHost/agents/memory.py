"""
SceneMemory — PyTorch-backed scene graph encode/decode with MessagePack persistence.

Tensor layouts (float32, row = one entity):
  camera  18 cols: focal_mm, sensor_w, sensor_h, clip_near, clip_far,
                   f_stop?(5), focus_dist?(6), projection_id(7),
                   tx,ty,tz, qw,qx,qy,qz, sx,sy,sz
  light   18 cols: light_type_id(0), intensity, r, g, b,
                   radius?(5), width?(6), height?(7),
                   tx,ty,tz, qw,qx,qy,qz, sx,sy,sz
  asset   17 cols: asset_category_id(0), bmin_x,y,z, bmax_x,y,z,
                   tx,ty,tz, qw,qx,qy,qz, sx,sy,sz

Optional columns use a null mask: (N × M) bit matrix, row-major, MSB first.
  k = i*M + j  →  byte[k//8] & (0x80 >> (k%8))
"""

from __future__ import annotations

import logging
import math
from datetime import datetime, timezone
from pathlib import Path
from typing import Any, Awaitable, Callable

import msgpack
import torch

from agents.schemas.execution import ErrorKind
from agents.schemas.memory import (
    EncodedEntityBlock,
    EncodedScene,
    EntityTensorLayout,
    MemoryStatus,
    QueryRequest,
    QueryResponse,
    QueryType,
)
from theatre_core.paths import memory_root as _default_memory_root, scene_file
from theatre_core.schemas.scene import (
    AnyNode,
    AssetNode,
    BasisVectors,
    CameraNode,
    LightNode,
    LightType,
    PrimType,
    Quatf,
    SceneGraph,
    SchemaMismatchError,
    ScopeNode,
    Transform,
    TransformNode,
    UnknownNode,
    Vec3f,
)

LOGGER = logging.getLogger("theatre.agents.memory")

SCENE_SCHEMA_VERSION = 1
ENCODED_SCHEMA_VERSION = 1

DispatchFn = Callable[[str, dict[str, Any]], Awaitable[str]]

# ---------------------------------------------------------------------------
# Static layouts
# ---------------------------------------------------------------------------

_PROJECTION_VOCAB: dict[str, int] = {"perspective": 0, "orthographic": 1}
_PROJECTION_VOCAB_INV: dict[int, str] = {v: k for k, v in _PROJECTION_VOCAB.items()}

_LIGHT_TYPE_VOCAB: dict[str, int] = {lt.value: i for i, lt in enumerate(LightType)}
_LIGHT_TYPE_VOCAB_INV: dict[int, str] = {v: k for k, v in _LIGHT_TYPE_VOCAB.items()}

CAMERA_LAYOUT = EntityTensorLayout(
    entity_type=PrimType.CAMERA,
    schema_version=1,
    field_names=[
        "focal_mm", "sensor_w", "sensor_h", "clip_near", "clip_far",
        "f_stop", "focus_dist", "projection_id",
        "tx", "ty", "tz", "qw", "qx", "qy", "qz", "sx", "sy", "sz",
    ],
    tensor_dim=18,
    categorical_fields={"projection_id": _PROJECTION_VOCAB},
    optional_field_indices=[5, 6],
)

LIGHT_LAYOUT = EntityTensorLayout(
    entity_type=PrimType.LIGHT,
    schema_version=1,
    field_names=[
        "light_type_id", "intensity", "r", "g", "b",
        "radius", "width", "height",
        "tx", "ty", "tz", "qw", "qx", "qy", "qz", "sx", "sy", "sz",
    ],
    tensor_dim=18,
    categorical_fields={"light_type_id": _LIGHT_TYPE_VOCAB},
    optional_field_indices=[5, 6, 7],
)

ASSET_LAYOUT = EntityTensorLayout(
    entity_type=PrimType.ASSET,
    schema_version=1,
    field_names=[
        "asset_category_id",
        "bmin_x", "bmin_y", "bmin_z", "bmax_x", "bmax_y", "bmax_z",
        "tx", "ty", "tz", "qw", "qx", "qy", "qz", "sx", "sy", "sz",
    ],
    tensor_dim=17,
    categorical_fields={"asset_category_id": {}},
    optional_field_indices=[],
)


# ---------------------------------------------------------------------------
# Null mask helpers
# ---------------------------------------------------------------------------

def _set_mask_bit(buf: bytearray, i: int, j: int, M: int) -> None:
    k = i * M + j
    buf[k // 8] |= 0x80 >> (k % 8)


def _get_mask_bit(buf: bytes | bytearray, i: int, j: int, M: int) -> bool:
    k = i * M + j
    return bool(buf[k // 8] & (0x80 >> (k % 8)))


# ---------------------------------------------------------------------------
# Transform helpers
# ---------------------------------------------------------------------------

def _write_transform(row: torch.Tensor, offset: int, t: Transform) -> None:
    row[offset + 0] = t.translation.x
    row[offset + 1] = t.translation.y
    row[offset + 2] = t.translation.z
    row[offset + 3] = t.rotation.w
    row[offset + 4] = t.rotation.x
    row[offset + 5] = t.rotation.y
    row[offset + 6] = t.rotation.z
    row[offset + 7] = t.scale.x
    row[offset + 8] = t.scale.y
    row[offset + 9] = t.scale.z


def _read_transform(row: torch.Tensor, offset: int) -> Transform:
    return Transform(
        translation=Vec3f(x=float(row[offset]), y=float(row[offset + 1]), z=float(row[offset + 2])),
        rotation=Quatf(
            w=float(row[offset + 3]), x=float(row[offset + 4]),
            y=float(row[offset + 5]), z=float(row[offset + 6]),
        ),
        scale=Vec3f(x=float(row[offset + 7]), y=float(row[offset + 8]), z=float(row[offset + 9])),
    )


# ---------------------------------------------------------------------------
# Camera encode/decode
# ---------------------------------------------------------------------------

def _encode_camera_block(nodes: list[CameraNode]) -> EncodedEntityBlock:
    N = len(nodes)
    M = len(CAMERA_LAYOUT.optional_field_indices)
    tensor = torch.zeros(N, 18, dtype=torch.float32)
    null_buf = bytearray(math.ceil(N * M / 8)) if M else bytearray()

    for i, n in enumerate(nodes):
        tensor[i, 0] = n.focal_mm
        tensor[i, 1] = n.sensor_width_mm
        tensor[i, 2] = n.sensor_height_mm
        tensor[i, 3] = n.clipping_near_cm
        tensor[i, 4] = n.clipping_far_cm
        if n.f_stop is not None:
            tensor[i, 5] = n.f_stop
            _set_mask_bit(null_buf, i, 0, M)
        if n.focus_distance_cm is not None:
            tensor[i, 6] = n.focus_distance_cm
            _set_mask_bit(null_buf, i, 1, M)
        tensor[i, 7] = _PROJECTION_VOCAB.get(n.projection, 0)
        _write_transform(tensor[i], 8, n.transform)

    return EncodedEntityBlock(
        entity_type=PrimType.CAMERA,
        prim_ids=[n.prim_id for n in nodes],
        tensor_bytes=tensor.numpy().tobytes(),
        tensor_shape=(N, 18),
        null_mask_bytes=bytes(null_buf) if M else None,
        layout=CAMERA_LAYOUT,
    )


def _decode_camera_block(block: EncodedEntityBlock, graph: SceneGraph) -> list[CameraNode]:
    N, D = block.tensor_shape
    raw = torch.frombuffer(bytearray(block.tensor_bytes), dtype=torch.float32).reshape(N, D)
    M = len(block.layout.optional_field_indices)
    mask = block.null_mask_bytes or b""
    out: list[CameraNode] = []

    for i in range(N):
        row = raw[i]
        node = graph.nodes.get(block.prim_ids[i])
        f_stop = float(row[5]) if M and _get_mask_bit(mask, i, 0, M) else None
        focus = float(row[6]) if M and _get_mask_bit(mask, i, 1, M) else None
        proj = _PROJECTION_VOCAB_INV.get(int(row[7].item()), "perspective")
        parent_id = node.parent_id if isinstance(node, CameraNode) else None
        children = node.children if isinstance(node, CameraNode) else []
        out.append(CameraNode(
            prim_id=block.prim_ids[i],
            name=block.prim_ids[i].split("/")[-1],
            parent_id=parent_id,
            children=children,
            focal_mm=float(row[0]),
            sensor_width_mm=float(row[1]),
            sensor_height_mm=float(row[2]),
            clipping_near_cm=float(row[3]),
            clipping_far_cm=float(row[4]),
            f_stop=f_stop,
            focus_distance_cm=focus,
            projection=proj,
            transform=_read_transform(row, 8),
        ))
    return out


# ---------------------------------------------------------------------------
# Light encode/decode
# ---------------------------------------------------------------------------

def _encode_light_block(nodes: list[LightNode]) -> EncodedEntityBlock:
    N = len(nodes)
    M = len(LIGHT_LAYOUT.optional_field_indices)
    tensor = torch.zeros(N, 18, dtype=torch.float32)
    null_buf = bytearray(math.ceil(N * M / 8)) if M else bytearray()

    for i, n in enumerate(nodes):
        tensor[i, 0] = _LIGHT_TYPE_VOCAB.get(n.light_type.value, 0)
        tensor[i, 1] = n.intensity
        tensor[i, 2] = n.color.x
        tensor[i, 3] = n.color.y
        tensor[i, 4] = n.color.z
        if n.radius_cm is not None:
            tensor[i, 5] = n.radius_cm
            _set_mask_bit(null_buf, i, 0, M)
        if n.width_cm is not None:
            tensor[i, 6] = n.width_cm
            _set_mask_bit(null_buf, i, 1, M)
        if n.height_cm is not None:
            tensor[i, 7] = n.height_cm
            _set_mask_bit(null_buf, i, 2, M)
        _write_transform(tensor[i], 8, n.transform)

    return EncodedEntityBlock(
        entity_type=PrimType.LIGHT,
        prim_ids=[n.prim_id for n in nodes],
        tensor_bytes=tensor.numpy().tobytes(),
        tensor_shape=(N, 18),
        null_mask_bytes=bytes(null_buf) if M else None,
        layout=LIGHT_LAYOUT,
    )


def _decode_light_block(block: EncodedEntityBlock, graph: SceneGraph) -> list[LightNode]:
    N, D = block.tensor_shape
    raw = torch.frombuffer(bytearray(block.tensor_bytes), dtype=torch.float32).reshape(N, D)
    M = len(block.layout.optional_field_indices)
    mask = block.null_mask_bytes or b""
    out: list[LightNode] = []

    for i in range(N):
        row = raw[i]
        lt_id = int(row[0].item())
        lt_str = _LIGHT_TYPE_VOCAB_INV.get(lt_id, "sphere")
        lt = LightType(lt_str)
        node = graph.nodes.get(block.prim_ids[i])
        parent_id = node.parent_id if isinstance(node, LightNode) else None
        children = node.children if isinstance(node, LightNode) else []
        radius = float(row[5]) if M and _get_mask_bit(mask, i, 0, M) else None
        width = float(row[6]) if M and _get_mask_bit(mask, i, 1, M) else None
        height = float(row[7]) if M and _get_mask_bit(mask, i, 2, M) else None
        out.append(LightNode(
            prim_id=block.prim_ids[i],
            name=block.prim_ids[i].split("/")[-1],
            parent_id=parent_id,
            children=children,
            light_type=lt,
            intensity=float(row[1]),
            color=Vec3f(x=float(row[2]), y=float(row[3]), z=float(row[4])),
            radius_cm=radius,
            width_cm=width,
            height_cm=height,
            transform=_read_transform(row, 8),
        ))
    return out


# ---------------------------------------------------------------------------
# Asset encode/decode (dynamic category vocabulary)
# ---------------------------------------------------------------------------

def _build_asset_vocab(nodes: list[AssetNode]) -> dict[str, int]:
    cats = sorted({n.asset_category for n in nodes})
    return {c: i for i, c in enumerate(cats)}


def _encode_asset_block(nodes: list[AssetNode]) -> EncodedEntityBlock:
    N = len(nodes)
    cat_vocab = _build_asset_vocab(nodes)
    tensor = torch.zeros(N, 17, dtype=torch.float32)

    for i, n in enumerate(nodes):
        tensor[i, 0] = cat_vocab.get(n.asset_category, 0)
        tensor[i, 1] = n.bound_min.x
        tensor[i, 2] = n.bound_min.y
        tensor[i, 3] = n.bound_min.z
        tensor[i, 4] = n.bound_max.x
        tensor[i, 5] = n.bound_max.y
        tensor[i, 6] = n.bound_max.z
        _write_transform(tensor[i], 7, n.transform)

    layout = ASSET_LAYOUT.model_copy(update={"categorical_fields": {"asset_category_id": cat_vocab}})
    return EncodedEntityBlock(
        entity_type=PrimType.ASSET,
        prim_ids=[n.prim_id for n in nodes],
        tensor_bytes=tensor.numpy().tobytes(),
        tensor_shape=(N, 17),
        null_mask_bytes=None,
        layout=layout,
    )


def _decode_asset_block(block: EncodedEntityBlock, graph: SceneGraph) -> list[AssetNode]:
    N, D = block.tensor_shape
    raw = torch.frombuffer(bytearray(block.tensor_bytes), dtype=torch.float32).reshape(N, D)
    cat_vocab_inv = {v: k for k, v in block.layout.categorical_fields.get("asset_category_id", {}).items()}
    out: list[AssetNode] = []

    for i in range(N):
        row = raw[i]
        cat = cat_vocab_inv.get(int(row[0].item()), "unknown")
        node = graph.nodes.get(block.prim_ids[i])
        parent_id = node.parent_id if isinstance(node, AssetNode) else None
        children = node.children if isinstance(node, AssetNode) else []
        asset_path = node.asset_path if isinstance(node, AssetNode) else ""
        out.append(AssetNode(
            prim_id=block.prim_ids[i],
            name=block.prim_ids[i].split("/")[-1],
            parent_id=parent_id,
            children=children,
            asset_path=asset_path,
            asset_category=cat,
            bound_min=Vec3f(x=float(row[1]), y=float(row[2]), z=float(row[3])),
            bound_max=Vec3f(x=float(row[4]), y=float(row[5]), z=float(row[6])),
            transform=_read_transform(row, 7),
        ))
    return out


# ---------------------------------------------------------------------------
# Msgpack serialization of EncodedScene
# ---------------------------------------------------------------------------

def _pack_scene(encoded: EncodedScene) -> bytes:
    blocks_packed = {}
    for key, block in encoded.blocks.items():
        blocks_packed[key] = {
            "entity_type": block.entity_type.value,
            "prim_ids": block.prim_ids,
            "tensor_bytes": block.tensor_bytes,
            "tensor_shape": list(block.tensor_shape),
            "null_mask_bytes": block.null_mask_bytes,
            "layout": {
                "entity_type": block.layout.entity_type.value,
                "schema_version": block.layout.schema_version,
                "field_names": block.layout.field_names,
                "tensor_dim": block.layout.tensor_dim,
                "categorical_fields": block.layout.categorical_fields,
                "optional_field_indices": block.layout.optional_field_indices,
            },
        }
    doc = {
        "stage_path": encoded.stage_path,
        "schema_version": encoded.schema_version,
        "blocks": blocks_packed,
        "node_records": encoded.node_records,
        "world_bases": encoded.world_bases,
        "digest": encoded.digest,
        "encoded_at": encoded.encoded_at.isoformat(),
    }
    return msgpack.packb(doc, use_bin_type=True)


def _unpack_scene(data: bytes) -> EncodedScene:
    doc = msgpack.unpackb(data, raw=False)
    if doc.get("schema_version", 1) != ENCODED_SCHEMA_VERSION:
        raise SchemaMismatchError(ENCODED_SCHEMA_VERSION, doc["schema_version"], "EncodedScene")
    blocks: dict[str, EncodedEntityBlock] = {}
    for key, b in doc["blocks"].items():
        layout_d = b["layout"]
        layout = EntityTensorLayout(
            entity_type=PrimType(layout_d["entity_type"]),
            schema_version=layout_d["schema_version"],
            field_names=layout_d["field_names"],
            tensor_dim=layout_d["tensor_dim"],
            categorical_fields=layout_d["categorical_fields"],
            optional_field_indices=layout_d["optional_field_indices"],
        )
        blocks[key] = EncodedEntityBlock(
            entity_type=PrimType(b["entity_type"]),
            prim_ids=b["prim_ids"],
            tensor_bytes=bytes(b["tensor_bytes"]),
            tensor_shape=tuple(b["tensor_shape"]),  # type: ignore[arg-type]
            null_mask_bytes=bytes(b["null_mask_bytes"]) if b["null_mask_bytes"] else None,
            layout=layout,
        )
    return EncodedScene(
        stage_path=doc["stage_path"],
        schema_version=doc["schema_version"],
        blocks=blocks,
        node_records=doc.get("node_records", {}),
        world_bases=doc.get("world_bases", {}),
        digest=doc["digest"],
        encoded_at=datetime.fromisoformat(doc["encoded_at"]),
    )


def _decode_node_record(record: dict[str, Any]) -> AnyNode:
    prim_type = record.get("prim_type")
    if prim_type == PrimType.CAMERA.value:
        return CameraNode.model_validate(record)
    if prim_type == PrimType.LIGHT.value:
        return LightNode.model_validate(record)
    if prim_type == PrimType.ASSET.value:
        return AssetNode.model_validate(record)
    if prim_type == PrimType.SCOPE.value:
        return ScopeNode.model_validate(record)
    if prim_type == PrimType.TRANSFORM.value:
        return TransformNode.model_validate(record)
    return UnknownNode.model_validate(record)


# ---------------------------------------------------------------------------
# SceneMemory
# ---------------------------------------------------------------------------

class SceneMemory:
    def __init__(
        self,
        dispatch: DispatchFn | None = None,
        memory_root: Path | None = None,
    ) -> None:
        self._dispatch = dispatch
        self._memory_root = memory_root or _default_memory_root()
        self._cache: dict[str, EncodedScene] = {}
        self._last_observed: dict[str, datetime] = {}

    def _scene_file(self, stage_path: str) -> Path:
        # Honor the constructor override when provided; otherwise route through
        # theatre_core.paths so tests and prod share a single layout.
        if self._memory_root == _default_memory_root():
            return scene_file(stage_path)
        from theatre_core.paths import slug_stage
        return self._memory_root / "scenes" / f"{slug_stage(stage_path)}.msgpack"

    def encode(self, graph: SceneGraph) -> EncodedScene:
        """Encode a SceneGraph into tensor blocks."""
        if graph.schema_version != SCENE_SCHEMA_VERSION:
            raise SchemaMismatchError(SCENE_SCHEMA_VERSION, graph.schema_version, "SceneGraph")

        digest = graph.digest or graph.compute_digest()

        cameras: list[CameraNode] = []
        lights: list[LightNode] = []
        assets: list[AssetNode] = []

        for node in graph.nodes.values():
            if isinstance(node, CameraNode):
                cameras.append(node)
            elif isinstance(node, LightNode):
                lights.append(node)
            elif isinstance(node, AssetNode):
                assets.append(node)

        blocks: dict[str, EncodedEntityBlock] = {}
        if cameras:
            blocks[PrimType.CAMERA.value] = _encode_camera_block(cameras)
        if lights:
            blocks[PrimType.LIGHT.value] = _encode_light_block(lights)
        if assets:
            blocks[PrimType.ASSET.value] = _encode_asset_block(assets)

        encoded = EncodedScene(
            stage_path=graph.stage_path,
            schema_version=ENCODED_SCHEMA_VERSION,
            blocks=blocks,
            node_records={
                prim_id: node.model_dump(mode="json")
                for prim_id, node in graph.nodes.items()
            },
            world_bases={
                prim_id: basis.model_dump(mode="json")
                for prim_id, basis in graph.world_bases.items()
            },
            digest=digest,
            encoded_at=datetime.now(timezone.utc),
        )
        self._cache[graph.stage_path] = encoded
        return encoded

    def decode(self, encoded: EncodedScene) -> SceneGraph:
        """Reconstruct a SceneGraph from an EncodedScene."""
        if encoded.schema_version != ENCODED_SCHEMA_VERSION:
            raise SchemaMismatchError(ENCODED_SCHEMA_VERSION, encoded.schema_version, "EncodedScene")

        nodes: dict[str, AnyNode] = {
            prim_id: _decode_node_record(record)
            for prim_id, record in encoded.node_records.items()
        }

        metadata_graph = SceneGraph(stage_path=encoded.stage_path, nodes=nodes, digest=encoded.digest)

        for block_key, block in encoded.blocks.items():
            entity_type = block.entity_type
            if entity_type == PrimType.CAMERA:
                for n in _decode_camera_block(block, metadata_graph):
                    nodes[n.prim_id] = n
            elif entity_type == PrimType.LIGHT:
                for n in _decode_light_block(block, metadata_graph):
                    nodes[n.prim_id] = n
            elif entity_type == PrimType.ASSET:
                for n in _decode_asset_block(block, metadata_graph):
                    nodes[n.prim_id] = n

        world_bases = {
            prim_id: BasisVectors.model_validate(raw)
            for prim_id, raw in encoded.world_bases.items()
        }

        return SceneGraph(
            stage_path=encoded.stage_path,
            schema_version=SCENE_SCHEMA_VERSION,
            nodes=nodes,
            world_bases=world_bases,
            digest=encoded.digest,
        )

    def persist(self, encoded: EncodedScene) -> None:
        path = self._scene_file(encoded.stage_path)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(_pack_scene(encoded))
        LOGGER.debug("Persisted scene %s → %s", encoded.stage_path, path)

    def load(self, stage_path: str) -> EncodedScene | None:
        path = self._scene_file(stage_path)
        if not path.is_file():
            return None
        try:
            return _unpack_scene(path.read_bytes())
        except SchemaMismatchError:
            raise
        except Exception as exc:
            LOGGER.warning("Failed to load scene from %s: %s", path, exc)
            return None

    async def refresh(self, stage_path: str) -> SceneGraph:
        """Pull fresh SceneGraph from bridge, encode, and persist."""
        if self._dispatch is None:
            raise RuntimeError("SceneMemory.refresh requires a dispatch function")
        import json as _json

        raw = await self._dispatch("querylib.get_scene_snapshot", {"stage_path": stage_path})
        snapshot = _json.loads(raw) if isinstance(raw, str) else raw
        graph = _snapshot_to_scene_graph(stage_path, snapshot)
        graph = graph.with_digest()
        encoded = self.encode(graph)
        self.persist(encoded)
        self._last_observed[stage_path] = datetime.now(timezone.utc)
        LOGGER.info("Refreshed scene %s: %d nodes, digest=%s", stage_path, len(graph.nodes), graph.digest[:12])
        return graph

    async def query(self, req: QueryRequest) -> QueryResponse:
        """Answer compact queries from cached encoded scene."""
        encoded = self._cache.get(req.stage_path) or self.load(req.stage_path)
        if encoded is None:
            return QueryResponse(
                query=req, results=[], total_matched=0, encoded_at=datetime.now(timezone.utc)
            )
        graph = self.decode(encoded)
        results = _apply_query(graph, req)
        total = len(results)
        page, cursor = _paginate(results, req)
        return QueryResponse(
            query=req,
            results=page,
            total_matched=total,
            next_cursor=cursor,
            encoded_at=encoded.encoded_at,
        )

    async def status(self, stage_path: str) -> MemoryStatus:
        encoded = self._cache.get(stage_path) or self.load(stage_path)
        if encoded is None:
            return MemoryStatus(stage_path=stage_path, schema_version=ENCODED_SCHEMA_VERSION)
        counts = {k: len(b.prim_ids) for k, b in encoded.blocks.items()}
        return MemoryStatus(
            stage_path=stage_path,
            schema_version=encoded.schema_version,
            last_encoded_at=encoded.encoded_at,
            last_observed_at=self._last_observed.get(stage_path),
            digest=encoded.digest,
            entity_counts=counts,
        )

    def observe_change(self, stage_path: str, batch: list) -> None:
        """Invalidate the in-memory cache for stage_path after an observed change."""
        self._cache.pop(stage_path, None)
        self._last_observed[stage_path] = datetime.now(timezone.utc)
        LOGGER.debug("observe_change: cache invalidated for %s (%d events)", stage_path, len(batch))

    def export_debug_json(self, stage_path: str) -> str:
        import json
        encoded = self._cache.get(stage_path) or self.load(stage_path)
        if encoded is None:
            return json.dumps({"stage_path": stage_path, "error": "no encoded scene"})
        graph = self.decode(encoded)
        return graph.model_dump_json(indent=2)


# ---------------------------------------------------------------------------
# Snapshot → SceneGraph conversion
# ---------------------------------------------------------------------------

def _snapshot_to_scene_graph(stage_path: str, snapshot: dict) -> SceneGraph:
    """Convert a querylib.get_scene_snapshot response to a typed SceneGraph."""
    import json as _j

    prims = snapshot.get("prims") or snapshot.get("scene") or []
    if isinstance(prims, str):
        prims = _j.loads(prims)

    nodes: dict[str, AnyNode] = {}

    for prim in prims:
        prim_id = prim.get("prim_path") or prim.get("prim_id") or prim.get("path", "")
        if not prim_id:
            continue
        prim_type_str = str(prim.get("prim_type", "unknown")).lower()
        name = prim_id.split("/")[-1]
        parent_id = prim.get("parent_path")
        children = prim.get("children", [])

        transform = _parse_transform(prim)
        node: AnyNode

        if prim_type_str == "camera":
            intrinsics = prim.get("camera_intrinsics") or {}
            node = CameraNode(
                prim_id=prim_id, name=name, parent_id=parent_id, children=children,
                focal_mm=float(intrinsics.get("focal_mm", intrinsics.get("focal_length", 35.0))),
                sensor_width_mm=float(intrinsics.get("horizontal_aperture_mm", intrinsics.get("sensor_width_mm", 23.8))),
                sensor_height_mm=float(intrinsics.get("vertical_aperture_mm", intrinsics.get("sensor_height_mm", 13.4))),
                clipping_near_cm=float(intrinsics.get("near_clip_cm", intrinsics.get("clipping_near_cm", 10.0))),
                clipping_far_cm=float(intrinsics.get("far_clip_cm", intrinsics.get("clipping_far_cm", 100000.0))),
                f_stop=intrinsics.get("f_stop"),
                focus_distance_cm=intrinsics.get("focus_distance_cm"),
                transform=transform,
            )
        elif prim_type_str == "light":
            lt_str = str(prim.get("light_type", "sphere")).lower()
            try:
                lt = LightType(lt_str)
            except ValueError:
                lt = LightType.SPHERE
            color_raw = prim.get("color") or [1.0, 1.0, 1.0]
            node = LightNode(
                prim_id=prim_id, name=name, parent_id=parent_id, children=children,
                light_type=lt,
                intensity=float(prim.get("intensity", 1.0)),
                color=_vec3_from_any(color_raw, default=(1.0, 1.0, 1.0)),
                radius_cm=prim.get("radius_cm"),
                width_cm=prim.get("width_cm"),
                height_cm=prim.get("height_cm"),
                transform=transform,
            )
        elif prim_type_str in ("asset", "skeletal_mesh", "static_mesh", "actor"):
            bmin_raw = prim.get("bound_min") or prim.get("bounds_min") or [0.0, 0.0, 0.0]
            bmax_raw = prim.get("bound_max") or prim.get("bounds_max") or [0.0, 0.0, 0.0]
            node = AssetNode(
                prim_id=prim_id, name=name, parent_id=parent_id, children=children,
                asset_path=prim.get("asset_path", ""),
                asset_category=prim.get("asset_category", prim_type_str),
                transform=transform,
                bound_min=_vec3_from_any(bmin_raw),
                bound_max=_vec3_from_any(bmax_raw),
            )
        elif prim_type_str == "scope":
            node = ScopeNode(prim_id=prim_id, name=name, parent_id=parent_id, children=children)
        elif prim_type_str in ("transform", "xform"):
            node = TransformNode(
                prim_id=prim_id, name=name, parent_id=parent_id, children=children,
                transform=transform,
            )
        else:
            node = UnknownNode(prim_id=prim_id, name=name, parent_id=parent_id, children=children)

        nodes[prim_id] = node

    return SceneGraph(stage_path=stage_path, nodes=nodes)


def _parse_transform(prim: dict) -> Transform:
    loc = prim.get("location") or prim.get("translation") or {}
    rot = prim.get("rotation") or {}
    scale = prim.get("scale") or {}
    return Transform(
        translation=_vec3_from_any(loc),
        rotation=_quat_from_any(rot),
        scale=_vec3_from_any(scale, default=(1.0, 1.0, 1.0)),
    )


def _seq_get(value: Any, index: int, default: float) -> float:
    try:
        return float(value[index])
    except Exception:
        return default


def _vec3_from_any(value: Any, default: tuple[float, float, float] = (0.0, 0.0, 0.0)) -> Vec3f:
    if isinstance(value, Vec3f):
        return value
    if isinstance(value, dict):
        return Vec3f(
            x=float(value.get("x", default[0])),
            y=float(value.get("y", default[1])),
            z=float(value.get("z", default[2])),
        )
    return Vec3f(
        x=_seq_get(value, 0, default[0]),
        y=_seq_get(value, 1, default[1]),
        z=_seq_get(value, 2, default[2]),
    )


def _quat_from_any(value: Any) -> Quatf:
    if isinstance(value, Quatf):
        return value
    if isinstance(value, dict):
        return Quatf(
            w=float(value.get("w", 1.0)),
            x=float(value.get("x", 0.0)),
            y=float(value.get("y", 0.0)),
            z=float(value.get("z", 0.0)),
        )
    return Quatf(
        w=_seq_get(value, 0, 1.0),
        x=_seq_get(value, 1, 0.0),
        y=_seq_get(value, 2, 0.0),
        z=_seq_get(value, 3, 0.0),
    )


# ---------------------------------------------------------------------------
# Query implementation
# ---------------------------------------------------------------------------

def _apply_query(graph: SceneGraph, req: QueryRequest) -> list[AnyNode]:
    nodes = list(graph.nodes.values())
    filters = req.filters

    if req.query_type == QueryType.BY_TYPE:
        pt = filters.get("prim_type", "")
        nodes = [n for n in nodes if n.prim_type.value == pt]

    elif req.query_type == QueryType.BY_NAME:
        needle = str(filters.get("name_contains", "")).lower()
        nodes = [n for n in nodes if needle in n.name.lower()]

    elif req.query_type == QueryType.BY_PARENT:
        parent = filters.get("parent_id", "")
        nodes = [n for n in nodes if n.parent_id == parent]

    elif req.query_type == QueryType.BY_PROXIMITY:
        center_d = filters.get("center", {})
        cx, cy, cz = float(center_d.get("x", 0)), float(center_d.get("y", 0)), float(center_d.get("z", 0))
        radius = float(filters.get("radius_cm", 1e9))
        prim_types = filters.get("prim_types", [])

        filtered = []
        for n in nodes:
            if prim_types and n.prim_type.value not in prim_types:
                continue
            if hasattr(n, "transform"):
                t = n.transform.translation  # type: ignore[union-attr]
                dist2 = (t.x - cx) ** 2 + (t.y - cy) ** 2 + (t.z - cz) ** 2
                if dist2 <= radius ** 2:
                    filtered.append(n)
        nodes = filtered

    return nodes


def _paginate(results: list[AnyNode], req: QueryRequest) -> tuple[list[AnyNode], str | None]:
    offset = 0
    if req.cursor:
        try:
            offset = int(req.cursor)
        except ValueError:
            offset = 0
    page = results[offset: offset + req.limit]
    next_cursor = str(offset + req.limit) if offset + req.limit < len(results) else None
    return page, next_cursor
