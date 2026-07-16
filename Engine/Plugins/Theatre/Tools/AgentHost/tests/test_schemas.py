"""Tests: SceneGraph discriminated union, canonical digest, SchemaMismatchError."""

import hashlib
import json
from datetime import datetime

import pytest

from theatre_core.schemas.scene import (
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
    UnknownNode,
    Vec3f,
)


def _make_camera(prim_id: str = "/Root/Cameras/Cam01") -> CameraNode:
    return CameraNode(
        prim_id=prim_id,
        name="Cam01",
        focal_mm=85.0,
        sensor_width_mm=23.8,
        sensor_height_mm=13.4,
        clipping_near_cm=10.0,
        clipping_far_cm=100000.0,
        f_stop=2.0,
        focus_distance_cm=350.0,
        transform=Transform(
            translation=Vec3f(x=0.0, y=200.0, z=160.0),
            rotation=Quatf(w=1.0, x=0.0, y=0.0, z=0.0),
        ),
    )


def _make_light(prim_id: str = "/Root/Lights/KeyLight") -> LightNode:
    return LightNode(
        prim_id=prim_id,
        name="KeyLight",
        light_type=LightType.RECT,
        intensity=5000.0,
        color=Vec3f(x=1.0, y=0.95, z=0.9),
        width_cm=100.0,
        height_cm=50.0,
        transform=Transform(
            translation=Vec3f(x=100.0, y=50.0, z=200.0),
            rotation=Quatf(w=1.0, x=0.0, y=0.0, z=0.0),
        ),
    )


def _make_graph(with_world_bases: bool = False) -> SceneGraph:
    cam = _make_camera()
    light = _make_light()
    bases = {}
    if with_world_bases:
        bases[cam.prim_id] = BasisVectors(
            forward=Vec3f(x=1.0, y=0.0, z=0.0),
            right=Vec3f(x=0.0, y=1.0, z=0.0),
            up=Vec3f(x=0.0, y=0.0, z=1.0),
        )
    return SceneGraph(
        stage_path="/Game/TestStage",
        nodes={cam.prim_id: cam, light.prim_id: light},
        world_bases=bases,
    )


class TestDiscriminatedUnion:
    def test_camera_roundtrip(self):
        graph = _make_graph()
        dumped = graph.model_dump(mode="json")
        restored = SceneGraph.model_validate(dumped)
        cam = restored.nodes["/Root/Cameras/Cam01"]
        assert isinstance(cam, CameraNode)
        assert cam.focal_mm == 85.0

    def test_light_roundtrip(self):
        graph = _make_graph()
        dumped = graph.model_dump(mode="json")
        restored = SceneGraph.model_validate(dumped)
        light = restored.nodes["/Root/Lights/KeyLight"]
        assert isinstance(light, LightNode)
        assert light.light_type == LightType.RECT

    def test_unknown_node(self):
        node = UnknownNode(prim_id="/Root/Mystery", name="Mystery")
        assert node.prim_type == PrimType.UNKNOWN

    def test_scope_node(self):
        node = ScopeNode(prim_id="/Root/Scopes/CHR", name="CHR")
        assert node.prim_type == PrimType.SCOPE


class TestDigest:
    def test_digest_excludes_world_bases(self):
        graph_no_bases = _make_graph(with_world_bases=False)
        graph_with_bases = _make_graph(with_world_bases=True)
        d1 = graph_no_bases.compute_digest()
        d2 = graph_with_bases.compute_digest()
        assert d1 == d2, "world_bases must not affect digest"

    def test_digest_excludes_captured_at(self):
        graph = _make_graph()
        g1 = graph.model_copy(update={"captured_at": datetime(2026, 1, 1)})
        g2 = graph.model_copy(update={"captured_at": datetime(2026, 6, 1)})
        assert g1.compute_digest() == g2.compute_digest()

    def test_digest_excludes_self(self):
        graph = _make_graph()
        g_empty = graph.model_copy(update={"digest": ""})
        g_set = graph.model_copy(update={"digest": "abc123"})
        assert g_empty.compute_digest() == g_set.compute_digest()

    def test_digest_is_sha256_hex(self):
        graph = _make_graph()
        d = graph.compute_digest()
        assert len(d) == 64
        int(d, 16)  # must be valid hex

    def test_digest_is_canonical(self):
        """Same graph data → same digest regardless of node insertion order."""
        cam = _make_camera()
        light = _make_light()
        g1 = SceneGraph(
            stage_path="/Game/TestStage",
            nodes={cam.prim_id: cam, light.prim_id: light},
        )
        g2 = SceneGraph(
            stage_path="/Game/TestStage",
            nodes={light.prim_id: light, cam.prim_id: cam},
        )
        assert g1.compute_digest() == g2.compute_digest()

    def test_with_digest_returns_copy(self):
        graph = _make_graph()
        result = graph.with_digest()
        assert result.digest == result.compute_digest()
        assert graph.digest == ""  # original unchanged

    def test_stage_path_change_changes_digest(self):
        g1 = _make_graph()
        g2 = g1.model_copy(update={"stage_path": "/Game/OtherStage"})
        assert g1.compute_digest() != g2.compute_digest()


class TestSchemaMismatchError:
    def test_is_exception(self):
        err = SchemaMismatchError(1, 2, "SceneGraph")
        assert isinstance(err, Exception)

    def test_message(self):
        err = SchemaMismatchError(1, 2, "SceneGraph")
        assert "SceneGraph" in str(err)
        assert "1" in str(err)
        assert "2" in str(err)

    def test_attributes(self):
        err = SchemaMismatchError(1, 99, "EncodedScene")
        assert err.expected_version == 1
        assert err.received_version == 99
        assert err.schema_name == "EncodedScene"

    def test_raise_and_catch(self):
        with pytest.raises(SchemaMismatchError) as exc_info:
            raise SchemaMismatchError(1, 2, "TestSchema")
        assert exc_info.value.expected_version == 1
