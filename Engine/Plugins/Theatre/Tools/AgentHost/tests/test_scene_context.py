from __future__ import annotations

import pytest

from agents.scene_context import SceneContext


@pytest.mark.asyncio
async def test_resolve_prim_accepts_bridge_string_results_and_list_vectors():
    async def dispatch(tool: str, args: dict) -> str:
        if tool == "querylib.get_current_usd_stage":
            return '"/stage"'
        if tool == "querylib.find_prims_by_name":
            return '["/Root/CHR/Hero"]'
        if tool == "querylib.get_bounds_centroid":
            return (
                '{"centroid":[1,2,3],'
                '"aggregate_aabb":{"min":[0,0,0],"max":[2,4,6]}}'
            )
        if tool == "querylib.get_prim_basis_vectors":
            return '{"forward":[0,1,0],"right":[-1,0,0],"up":[0,0,1]}'
        raise AssertionError(f"Unexpected tool call: {tool}")

    ctx = SceneContext(dispatch=dispatch)

    summary = await ctx.resolve_prim("Hero")

    assert summary is not None
    assert summary.prim_id == "/Root/CHR/Hero"
    assert summary.centroid_ue.x == 1.0
    assert summary.bound_max_ue.z == 6.0
    assert summary.forward_ue.y == 1.0


@pytest.mark.asyncio
async def test_get_bounds_accepts_list_vectors():
    async def dispatch(tool: str, args: dict) -> str:
        if tool == "querylib.get_current_usd_stage":
            return '"/stage"'
        if tool == "querylib.get_bounds_centroid":
            return (
                '{"centroid":[1,2,3],'
                '"aggregate_aabb":{"min":[0,0,0],"max":[2,4,6]}}'
            )
        raise AssertionError(f"Unexpected tool call: {tool}")

    ctx = SceneContext(dispatch=dispatch)

    bounds = await ctx.get_bounds("/Root/CHR/Hero")

    assert bounds is not None
    assert bounds.size_ue.x == 2.0
    assert bounds.size_ue.y == 4.0
    assert bounds.size_ue.z == 6.0
