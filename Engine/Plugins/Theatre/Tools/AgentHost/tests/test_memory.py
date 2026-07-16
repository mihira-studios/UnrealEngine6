"""
Tests: SceneMemory encode/decode round-trip, null masks, schema mismatch,
digest stability, query filters, export_debug_json.
"""

import math

import pytest

from agents.memory import SceneMemory, _get_mask_bit, _set_mask_bit
from agents.schemas.memory import EncodedScene, EntityTensorLayout, QueryRequest, QueryType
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
    TransformNode,
    UnknownNode,
    Vec3f,
)
from datetime import datetime


def _default_transform(tx: float = 0.0, ty: float = 100.0, tz: float = 160.0) -> Transform:
    return Transform(
        translation=Vec3f(x=tx, y=ty, z=tz),
        rotation=Quatf(w=1.0, x=0.0, y=0.0, z=0.0),
    )


def _make_camera(prim_id: str = "/Root/Cameras/Cam01", f_stop: float | None = None, focus: float | None = None) -> CameraNode:
    return CameraNode(
        prim_id=prim_id,
        name=prim_id.split("/")[-1],
        focal_mm=85.0,
        sensor_width_mm=23.8,
        sensor_height_mm=13.4,
        clipping_near_cm=10.0,
        clipping_far_cm=100000.0,
        f_stop=f_stop,
        focus_distance_cm=focus,
        transform=_default_transform(),
    )


def _make_light(prim_id: str = "/Root/Lights/Key") -> LightNode:
    return LightNode(
        prim_id=prim_id,
        name=prim_id.split("/")[-1],
        light_type=LightType.RECT,
        intensity=5000.0,
        color=Vec3f(x=1.0, y=0.95, z=0.9),
        width_cm=100.0,
        height_cm=50.0,
        transform=_default_transform(tx=200.0),
    )


def _make_asset(prim_id: str = "/Root/CHR/Hero") -> AssetNode:
    return AssetNode(
        prim_id=prim_id,
        name=prim_id.split("/")[-1],
        asset_path="T:/Characters/Hero",
        asset_category="character",
        transform=_default_transform(tx=0.0, ty=0.0, tz=0.0),
        bound_min=Vec3f(x=-30.0, y=-30.0, z=0.0),
        bound_max=Vec3f(x=30.0, y=30.0, z=180.0),
    )


def _make_graph(*nodes) -> SceneGraph:
    node_map = {n.prim_id: n for n in nodes}
    g = SceneGraph(stage_path="/Game/Test", nodes=node_map)
    return g.with_digest()


class TestEncodeDecodeRoundTrip:
    def test_camera_roundtrip(self):
        cam = _make_camera(f_stop=2.0, focus=350.0)
        graph = _make_graph(cam)
        mem = SceneMemory()
        encoded = mem.encode(graph)
        decoded = mem.decode(encoded)
        cam_out = decoded.nodes[cam.prim_id]
        assert isinstance(cam_out, CameraNode)
        assert abs(cam_out.focal_mm - 85.0) < 0.001
        assert abs(cam_out.f_stop - 2.0) < 0.001
        assert abs(cam_out.focus_distance_cm - 350.0) < 0.001

    def test_light_roundtrip(self):
        light = _make_light()
        graph = _make_graph(light)
        mem = SceneMemory()
        encoded = mem.encode(graph)
        decoded = mem.decode(encoded)
        light_out = decoded.nodes[light.prim_id]
        assert isinstance(light_out, LightNode)
        assert light_out.light_type == LightType.RECT
        assert abs(light_out.intensity - 5000.0) < 1.0
        assert abs(light_out.width_cm - 100.0) < 0.1

    def test_asset_roundtrip(self):
        asset = _make_asset()
        graph = _make_graph(asset)
        mem = SceneMemory()
        encoded = mem.encode(graph)
        decoded = mem.decode(encoded)
        asset_out = decoded.nodes[asset.prim_id]
        assert isinstance(asset_out, AssetNode)
        assert asset_out.asset_category == "character"
        assert abs(asset_out.bound_max.z - 180.0) < 0.1

    def test_mixed_scene_roundtrip(self):
        cam = _make_camera(f_stop=2.8, focus=250.0)
        light = _make_light()
        asset = _make_asset()
        graph = _make_graph(cam, light, asset)
        mem = SceneMemory()
        encoded = mem.encode(graph)
        decoded = mem.decode(encoded)
        assert len(decoded.nodes) == 3
        assert isinstance(decoded.nodes[cam.prim_id], CameraNode)
        assert isinstance(decoded.nodes[light.prim_id], LightNode)
        assert isinstance(decoded.nodes[asset.prim_id], AssetNode)

    def test_metadata_nodes_and_world_bases_roundtrip(self):
        scope = ScopeNode(prim_id="/Root/Set", name="Set", children=["/Root/Set/Locator"])
        xform = TransformNode(
            prim_id="/Root/Set/Locator",
            name="Locator",
            parent_id="/Root/Set",
            transform=_default_transform(tx=10.0, ty=20.0, tz=30.0),
        )
        unknown = UnknownNode(prim_id="/Root/CustomPrim", name="CustomPrim")
        graph = _make_graph(scope, xform, unknown).model_copy(update={
            "world_bases": {
                xform.prim_id: BasisVectors(
                    forward=Vec3f(x=0.0, y=1.0, z=0.0),
                    right=Vec3f(x=-1.0, y=0.0, z=0.0),
                    up=Vec3f(x=0.0, y=0.0, z=1.0),
                )
            }
        })
        mem = SceneMemory()
        encoded = mem.encode(graph)
        decoded = mem.decode(encoded)

        assert isinstance(decoded.nodes[scope.prim_id], ScopeNode)
        assert isinstance(decoded.nodes[xform.prim_id], TransformNode)
        assert isinstance(decoded.nodes[unknown.prim_id], UnknownNode)
        assert decoded.nodes[xform.prim_id].transform.translation.x == 10.0
        assert decoded.world_bases[xform.prim_id].forward.y == 1.0

    def test_digest_preserved(self):
        cam = _make_camera()
        graph = _make_graph(cam)
        mem = SceneMemory()
        encoded = mem.encode(graph)
        assert encoded.digest == graph.digest
        decoded = mem.decode(encoded)
        assert decoded.digest == graph.digest


class TestNullMasks:
    def test_optional_absent_stays_none(self):
        cam = _make_camera(f_stop=None, focus=None)
        graph = _make_graph(cam)
        mem = SceneMemory()
        encoded = mem.encode(graph)
        decoded = mem.decode(encoded)
        cam_out = decoded.nodes[cam.prim_id]
        assert isinstance(cam_out, CameraNode)
        assert cam_out.f_stop is None
        assert cam_out.focus_distance_cm is None

    def test_optional_present_survives(self):
        cam = _make_camera(f_stop=1.4, focus=120.0)
        graph = _make_graph(cam)
        mem = SceneMemory()
        encoded = mem.encode(graph)
        decoded = mem.decode(encoded)
        cam_out = decoded.nodes[cam.prim_id]
        assert isinstance(cam_out, CameraNode)
        assert cam_out.f_stop is not None
        assert abs(cam_out.f_stop - 1.4) < 0.001

    def test_zero_is_valid_authored_value(self):
        """f_stop=0.0 is not the same as absent."""
        cam_zero = _make_camera(f_stop=0.0)
        cam_none = _make_camera(prim_id="/Root/Cameras/Cam02", f_stop=None)
        graph = _make_graph(cam_zero, cam_none)
        mem = SceneMemory()
        encoded = mem.encode(graph)
        decoded = mem.decode(encoded)
        out_zero = decoded.nodes[cam_zero.prim_id]
        out_none = decoded.nodes[cam_none.prim_id]
        assert isinstance(out_zero, CameraNode)
        assert isinstance(out_none, CameraNode)
        assert out_zero.f_stop is not None  # authored 0.0 is present
        assert out_none.f_stop is None

    def test_light_optional_radius(self):
        light_with_radius = LightNode(
            prim_id="/Root/Lights/Sphere",
            name="Sphere",
            light_type=LightType.SPHERE,
            intensity=3000.0,
            color=Vec3f(x=1.0, y=1.0, z=1.0),
            radius_cm=25.0,
            transform=_default_transform(),
        )
        light_no_radius = LightNode(
            prim_id="/Root/Lights/Spot",
            name="Spot",
            light_type=LightType.DISK,
            intensity=2000.0,
            color=Vec3f(x=1.0, y=1.0, z=1.0),
            transform=_default_transform(tx=50.0),
        )
        graph = _make_graph(light_with_radius, light_no_radius)
        mem = SceneMemory()
        encoded = mem.encode(graph)
        decoded = mem.decode(encoded)
        out_sphere = decoded.nodes[light_with_radius.prim_id]
        out_spot = decoded.nodes[light_no_radius.prim_id]
        assert isinstance(out_sphere, LightNode)
        assert isinstance(out_spot, LightNode)
        assert out_sphere.radius_cm is not None
        assert abs(out_sphere.radius_cm - 25.0) < 0.1
        assert out_spot.radius_cm is None


class TestSchemaMismatch:
    def test_decode_raises_on_version_mismatch(self):
        cam = _make_camera()
        graph = _make_graph(cam)
        mem = SceneMemory()
        encoded = mem.encode(graph)
        bad = encoded.model_copy(update={"schema_version": 99})
        with pytest.raises(SchemaMismatchError) as exc_info:
            mem.decode(bad)
        assert exc_info.value.received_version == 99

    def test_encode_raises_on_graph_version_mismatch(self):
        cam = _make_camera()
        graph = SceneGraph(
            stage_path="/Game/Test",
            nodes={cam.prim_id: cam},
            schema_version=99,
        )
        mem = SceneMemory()
        with pytest.raises(SchemaMismatchError) as exc_info:
            mem.encode(graph)
        assert exc_info.value.received_version == 99


class TestNullMaskBitOps:
    def test_set_and_get(self):
        N, M = 3, 2
        buf = bytearray(math.ceil(N * M / 8))
        _set_mask_bit(buf, 1, 0, M)
        assert _get_mask_bit(buf, 1, 0, M)
        assert not _get_mask_bit(buf, 0, 0, M)
        assert not _get_mask_bit(buf, 1, 1, M)

    def test_padding_zero(self):
        """Unused trailing bits in the mask buffer must be 0."""
        N, M = 3, 3
        buf = bytearray(math.ceil(N * M / 8))
        # Set all valid bits
        for i in range(N):
            for j in range(M):
                _set_mask_bit(buf, i, j, M)
        # Check that only valid bits are set — no overflow
        total_bits = len(buf) * 8
        used_bits = N * M
        for bit_idx in range(used_bits, total_bits):
            byte_idx = bit_idx // 8
            bit_pos = 7 - (bit_idx % 8)
            val = (buf[byte_idx] >> bit_pos) & 1
            assert val == 0, f"Padding bit {bit_idx} is set"


class TestQuery:
    def _mem_with_scene(self) -> SceneMemory:
        cam = _make_camera()
        light = _make_light()
        asset = _make_asset()
        graph = _make_graph(cam, light, asset)
        mem = SceneMemory()
        mem.encode(graph)
        return mem

    @pytest.mark.asyncio
    async def test_by_type_camera(self):
        mem = self._mem_with_scene()
        resp = await mem.query(QueryRequest(
            stage_path="/Game/Test",
            query_type=QueryType.BY_TYPE,
            filters={"prim_type": "camera"},
        ))
        assert resp.total_matched == 1
        assert all(n.prim_type == PrimType.CAMERA for n in resp.results)

    @pytest.mark.asyncio
    async def test_by_type_light(self):
        mem = self._mem_with_scene()
        resp = await mem.query(QueryRequest(
            stage_path="/Game/Test",
            query_type=QueryType.BY_TYPE,
            filters={"prim_type": "light"},
        ))
        assert resp.total_matched == 1

    @pytest.mark.asyncio
    async def test_by_name(self):
        mem = self._mem_with_scene()
        resp = await mem.query(QueryRequest(
            stage_path="/Game/Test",
            query_type=QueryType.BY_NAME,
            filters={"name_contains": "Cam"},
        ))
        assert resp.total_matched == 1

    @pytest.mark.asyncio
    async def test_no_results_for_missing_stage(self):
        mem = SceneMemory()
        resp = await mem.query(QueryRequest(
            stage_path="/Game/DoesNotExist",
            query_type=QueryType.BY_TYPE,
            filters={"prim_type": "camera"},
        ))
        assert resp.total_matched == 0
        assert resp.results == []


class TestDebugExport:
    def test_export_is_valid_json(self):
        import json as _json
        cam = _make_camera()
        graph = _make_graph(cam)
        mem = SceneMemory()
        mem.encode(graph)
        raw = mem.export_debug_json("/Game/Test")
        parsed = _json.loads(raw)
        assert "stage_path" in parsed

    def test_export_missing_stage(self):
        import json as _json
        mem = SceneMemory()
        raw = mem.export_debug_json("/Game/DoesNotExist")
        parsed = _json.loads(raw)
        assert "error" in parsed
