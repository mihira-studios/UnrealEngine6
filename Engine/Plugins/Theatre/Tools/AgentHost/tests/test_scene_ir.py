"""
Tests for theatre_core/schemas/scene.py — discriminated union deserialization,
canonical digest golden vectors, prim_id integrity, SchemaMismatchError.
"""

from __future__ import annotations

import hashlib
import json
from datetime import datetime

import pytest
from pydantic import TypeAdapter

from theatre_core.schemas.scene import (
    SCHEMA_VERSION,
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


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def _xform(tx: float = 0.0, ty: float = 0.0, tz: float = 0.0) -> Transform:
    return Transform(
        translation=Vec3f(x=tx, y=ty, z=tz),
        rotation=Quatf(w=1.0, x=0.0, y=0.0, z=0.0),
    )


def _camera(prim_id: str = "/Root/Cam01") -> CameraNode:
    return CameraNode(
        prim_id=prim_id,
        name=prim_id.rsplit("/", 1)[-1],
        focal_mm=50.0,
        sensor_width_mm=23.8,
        sensor_height_mm=13.4,
        clipping_near_cm=10.0,
        clipping_far_cm=100000.0,
        transform=_xform(),
    )


def _light(prim_id: str = "/Root/Key") -> LightNode:
    return LightNode(
        prim_id=prim_id,
        name=prim_id.rsplit("/", 1)[-1],
        light_type=LightType.RECT,
        intensity=5000.0,
        color=Vec3f(x=1.0, y=1.0, z=1.0),
        transform=_xform(),
    )


def _asset(prim_id: str = "/Root/Prop01") -> AssetNode:
    return AssetNode(
        prim_id=prim_id,
        name=prim_id.rsplit("/", 1)[-1],
        asset_path="T:/Props/Prop01.usd",
        transform=_xform(),
        bound_min=Vec3f(x=-50.0, y=-50.0, z=0.0),
        bound_max=Vec3f(x=50.0, y=50.0, z=200.0),
    )


def _empty_graph(**kwargs) -> SceneGraph:
    return SceneGraph(stage_path="/tmp/stage.usda", nodes={}, **kwargs)


_NODE_ADAPTER: TypeAdapter = TypeAdapter(AnyNode)


# ---------------------------------------------------------------------------
# Primitive types
# ---------------------------------------------------------------------------

def test_vec3f_roundtrip():
    v = Vec3f(x=1.0, y=2.0, z=3.0)
    assert Vec3f.model_validate_json(v.model_dump_json()) == v


def test_quatf_roundtrip():
    q = Quatf(w=1.0, x=0.0, y=0.0, z=0.0)
    assert Quatf.model_validate_json(q.model_dump_json()) == q


def test_transform_default_scale_is_unit():
    t = _xform()
    assert t.scale == Vec3f(x=1.0, y=1.0, z=1.0)


def test_transform_explicit_scale():
    t = Transform(
        translation=Vec3f(x=0, y=0, z=0),
        rotation=Quatf(w=1, x=0, y=0, z=0),
        scale=Vec3f(x=2.0, y=2.0, z=2.0),
    )
    assert t.scale.x == pytest.approx(2.0)


# ---------------------------------------------------------------------------
# Discriminated union — each node type deserializes to the correct class
# ---------------------------------------------------------------------------

def test_camera_node_discriminates():
    raw = json.loads(_camera().model_dump_json())
    restored = _NODE_ADAPTER.validate_python(raw)
    assert isinstance(restored, CameraNode)
    assert restored.focal_mm == pytest.approx(50.0)
    assert restored.prim_type == PrimType.CAMERA


def test_light_node_discriminates():
    raw = json.loads(_light().model_dump_json())
    restored = _NODE_ADAPTER.validate_python(raw)
    assert isinstance(restored, LightNode)
    assert restored.light_type == LightType.RECT
    assert restored.prim_type == PrimType.LIGHT


def test_asset_node_discriminates():
    raw = json.loads(_asset().model_dump_json())
    restored = _NODE_ADAPTER.validate_python(raw)
    assert isinstance(restored, AssetNode)
    assert restored.asset_path == "T:/Props/Prop01.usd"
    assert restored.prim_type == PrimType.ASSET


def test_scope_node_discriminates():
    scope = ScopeNode(prim_id="/Root/Scope", name="Scope", prim_type=PrimType.SCOPE)
    raw = json.loads(scope.model_dump_json())
    restored = _NODE_ADAPTER.validate_python(raw)
    assert isinstance(restored, ScopeNode)
    assert restored.prim_type == PrimType.SCOPE


def test_transform_node_discriminates():
    tn = TransformNode(prim_id="/Root/XF", name="XF", prim_type=PrimType.TRANSFORM, transform=_xform())
    raw = json.loads(tn.model_dump_json())
    restored = _NODE_ADAPTER.validate_python(raw)
    assert isinstance(restored, TransformNode)
    assert restored.prim_type == PrimType.TRANSFORM


def test_unknown_node_discriminates():
    un = UnknownNode(prim_id="/Root/???", name="???", prim_type=PrimType.UNKNOWN)
    raw = json.loads(un.model_dump_json())
    restored = _NODE_ADAPTER.validate_python(raw)
    assert isinstance(restored, UnknownNode)
    assert restored.prim_type == PrimType.UNKNOWN


def test_unknown_node_has_no_transform():
    un = UnknownNode(prim_id="/Root/X", name="X", prim_type=PrimType.UNKNOWN)
    assert not hasattr(un, "transform") or getattr(un, "transform", None) is None


# ---------------------------------------------------------------------------
# SceneGraph round-trip with mixed node types
# ---------------------------------------------------------------------------

def test_scene_graph_round_trips_all_node_types():
    graph = SceneGraph(
        stage_path="/tmp/test.usda",
        nodes={
            "/Root/Cam01": _camera("/Root/Cam01"),
            "/Root/Key": _light("/Root/Key"),
            "/Root/Prop01": _asset("/Root/Prop01"),
            "/Root/Scope": ScopeNode(prim_id="/Root/Scope", name="Scope", prim_type=PrimType.SCOPE),
            "/Root/XF": TransformNode(prim_id="/Root/XF", name="XF", prim_type=PrimType.TRANSFORM, transform=_xform()),
            "/Root/Unk": UnknownNode(prim_id="/Root/Unk", name="Unk", prim_type=PrimType.UNKNOWN),
        },
    )
    restored = SceneGraph.model_validate_json(graph.model_dump_json())
    assert isinstance(restored.nodes["/Root/Cam01"], CameraNode)
    assert isinstance(restored.nodes["/Root/Key"], LightNode)
    assert isinstance(restored.nodes["/Root/Prop01"], AssetNode)
    assert isinstance(restored.nodes["/Root/Scope"], ScopeNode)
    assert isinstance(restored.nodes["/Root/XF"], TransformNode)
    assert isinstance(restored.nodes["/Root/Unk"], UnknownNode)


def test_optional_camera_fields_survive_roundtrip():
    cam = CameraNode(
        prim_id="/Root/Cam",
        name="Cam",
        focal_mm=85.0,
        sensor_width_mm=23.8,
        sensor_height_mm=13.4,
        clipping_near_cm=10.0,
        clipping_far_cm=100000.0,
        f_stop=2.8,
        focus_distance_cm=300.0,
        transform=_xform(),
    )
    graph = SceneGraph(stage_path="/s.usda", nodes={cam.prim_id: cam})
    restored = SceneGraph.model_validate_json(graph.model_dump_json())
    cam_r = restored.nodes[cam.prim_id]
    assert isinstance(cam_r, CameraNode)
    assert cam_r.f_stop == pytest.approx(2.8)
    assert cam_r.focus_distance_cm == pytest.approx(300.0)


def test_optional_light_fields_survive_roundtrip():
    light = LightNode(
        prim_id="/Root/Key",
        name="Key",
        light_type=LightType.RECT,
        intensity=5000.0,
        color=Vec3f(x=1.0, y=0.95, z=0.9),
        width_cm=100.0,
        height_cm=60.0,
        transform=_xform(),
    )
    graph = SceneGraph(stage_path="/s.usda", nodes={light.prim_id: light})
    restored = SceneGraph.model_validate_json(graph.model_dump_json())
    light_r = restored.nodes[light.prim_id]
    assert isinstance(light_r, LightNode)
    assert light_r.width_cm == pytest.approx(100.0)
    assert light_r.height_cm == pytest.approx(60.0)


# ---------------------------------------------------------------------------
# prim_id integrity — SdfPath strings as primary key
# ---------------------------------------------------------------------------

def test_prim_id_is_primary_key():
    cam = _camera("/Root/Cameras/Shot_01")
    graph = SceneGraph(stage_path="/s.usda", nodes={cam.prim_id: cam})
    assert "/Root/Cameras/Shot_01" in graph.nodes
    restored = SceneGraph.model_validate_json(graph.model_dump_json())
    assert "/Root/Cameras/Shot_01" in restored.nodes


def test_prim_id_matches_node_field():
    cam = _camera("/Root/Cameras/Shot_01")
    graph = SceneGraph(stage_path="/s.usda", nodes={cam.prim_id: cam})
    node = graph.nodes["/Root/Cameras/Shot_01"]
    assert node.prim_id == "/Root/Cameras/Shot_01"


def test_multiple_prim_ids_are_independent():
    g = SceneGraph(
        stage_path="/s.usda",
        nodes={
            "/Root/A": _camera("/Root/A"),
            "/Root/B": _camera("/Root/B"),
        },
    )
    assert g.nodes["/Root/A"].prim_id == "/Root/A"
    assert g.nodes["/Root/B"].prim_id == "/Root/B"


# ---------------------------------------------------------------------------
# Canonical digest — excludes world_bases, captured_at, digest field itself
# ---------------------------------------------------------------------------

def test_digest_is_deterministic():
    g1 = _empty_graph()
    g2 = _empty_graph()
    assert g1.compute_digest() == g2.compute_digest()


def test_digest_excludes_world_bases():
    g = SceneGraph(stage_path="/s.usda", nodes={"/Root/Cam": _camera("/Root/Cam")})
    d_without = g.compute_digest()
    g2 = g.model_copy(update={
        "world_bases": {
            "/Root/Cam": BasisVectors(
                forward=Vec3f(x=1, y=0, z=0),
                right=Vec3f(x=0, y=1, z=0),
                up=Vec3f(x=0, y=0, z=1),
            )
        }
    })
    assert g2.compute_digest() == d_without


def test_digest_excludes_captured_at():
    g1 = SceneGraph(stage_path="/s.usda", nodes={}, captured_at=datetime(2024, 1, 1))
    g2 = SceneGraph(stage_path="/s.usda", nodes={}, captured_at=datetime(2026, 6, 1))
    assert g1.compute_digest() == g2.compute_digest()


def test_digest_excludes_existing_digest_field():
    g = _empty_graph()
    d = g.compute_digest()
    g2 = g.model_copy(update={"digest": "some-old-value"})
    assert g2.compute_digest() == d


def test_with_digest_stamps_and_is_consistent():
    g = _empty_graph()
    stamped = g.with_digest()
    assert stamped.digest != ""
    assert stamped.digest == stamped.compute_digest()


def test_digest_changes_when_node_added():
    g1 = _empty_graph()
    g2 = SceneGraph(stage_path="/tmp/stage.usda", nodes={"/Root/Cam": _camera("/Root/Cam")})
    assert g1.compute_digest() != g2.compute_digest()


def test_digest_changes_when_stage_path_changes():
    g1 = SceneGraph(stage_path="/stage_a.usda", nodes={})
    g2 = SceneGraph(stage_path="/stage_b.usda", nodes={})
    assert g1.compute_digest() != g2.compute_digest()


def test_digest_changes_when_schema_version_changes():
    g1 = SceneGraph(stage_path="/s.usda", nodes={}, schema_version=1)
    g2 = g1.model_copy(update={"schema_version": 2})
    assert g1.compute_digest() != g2.compute_digest()


def test_digest_golden_vector_empty_graph():
    """Regression: the digest algorithm must match an independently computed SHA-256."""
    g = SceneGraph(stage_path="/s.usda", nodes={}, schema_version=1)
    data = g.model_dump(mode="json", exclude={"digest", "captured_at", "world_bases"})
    canonical = json.dumps(data, sort_keys=True, separators=(",", ":"), ensure_ascii=False, allow_nan=False)
    expected = hashlib.sha256(canonical.encode("utf-8")).hexdigest()
    assert g.compute_digest() == expected


def test_digest_golden_vector_single_camera():
    """Regression: graph with one camera produces a stable digest."""
    g = SceneGraph(
        stage_path="/s.usda",
        schema_version=1,
        nodes={"/Root/Cam": _camera("/Root/Cam")},
    )
    data = g.model_dump(mode="json", exclude={"digest", "captured_at", "world_bases"})
    canonical = json.dumps(data, sort_keys=True, separators=(",", ":"), ensure_ascii=False, allow_nan=False)
    expected = hashlib.sha256(canonical.encode("utf-8")).hexdigest()
    assert g.compute_digest() == expected


# ---------------------------------------------------------------------------
# SchemaMismatchError
# ---------------------------------------------------------------------------

def test_schema_mismatch_error_message():
    exc = SchemaMismatchError(expected_version=1, received_version=2, schema_name="SceneGraph")
    assert "SceneGraph" in str(exc)
    assert "expected 1" in str(exc)
    assert "received 2" in str(exc)


def test_schema_mismatch_error_attributes():
    exc = SchemaMismatchError(expected_version=1, received_version=99, schema_name="EncodedScene")
    assert exc.expected_version == 1
    assert exc.received_version == 99
    assert exc.schema_name == "EncodedScene"


def test_schema_mismatch_is_exception():
    exc = SchemaMismatchError(expected_version=1, received_version=2, schema_name="SceneGraph")
    assert isinstance(exc, Exception)


# ---------------------------------------------------------------------------
# Schema version constant
# ---------------------------------------------------------------------------

def test_schema_version_constant_is_one():
    assert SCHEMA_VERSION == 1


def test_scene_graph_default_schema_version():
    g = _empty_graph()
    assert g.schema_version == SCHEMA_VERSION
