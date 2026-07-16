"""
Tests: DeterministicExecutor — allowlist validation, error kinds,
capability-gap blocking, dependency skip, no LLM calls.
"""

from __future__ import annotations

import pytest

from agents.compiler import PlanCompiler
from agents.executor import DeterministicExecutor
from agents.schemas.execution import ErrorKind, ExecutionStatus
from agents.schemas.planning import (
    ActionProposal,
    AgentPlan,
    CapabilityGap,
    ProposalKind,
    SemanticIntent,
    SemanticIntentType,
)


def _make_executor(allowed: list[str] | None = None) -> DeterministicExecutor:
    dispatched: list[tuple[str, dict]] = []

    async def mock_dispatch(tool: str, args: dict) -> str:
        dispatched.append((tool, args))
        return '{"ok": true}'

    ex = DeterministicExecutor(
        dispatch=mock_dispatch,
        allowed_tools=allowed or ["primlib.*", "querylib.*", "animlib.*"],
    )
    ex._dispatched = dispatched  # type: ignore[attr-defined]
    return ex


def _compiled(proposals: list[ActionProposal], turn_id: str = "turn_X") -> list[ActionProposal]:
    plans = []
    for p in proposals:
        plans.append(AgentPlan(agent=p.agent, goal="test", proposals=[p]))
    compiler = PlanCompiler(turn_id=turn_id)
    return compiler.compile(plans)


def _tool(agent: str, tool: str, local_ref: str | None = None, deps: list[str] | None = None) -> ActionProposal:
    return ActionProposal(
        agent=agent,
        proposal_kind=ProposalKind.TOOL_CALL,
        tool_name=tool,
        rationale="test",
        local_ref=local_ref,
        depends_on_local=deps or [],
    )


def _gap(agent: str, blocking: bool = True) -> ActionProposal:
    return ActionProposal(
        agent=agent,
        proposal_kind=ProposalKind.CAPABILITY_GAP,
        rationale="test",
        capability_gap=CapabilityGap(
            intended_action="test gap",
            why_existing_tools_insufficient="not implemented",
            suggested_signature="new_tool()",
            blocking=blocking,
        ),
    )


def _intent(agent: str, intent_type: SemanticIntentType, payload: dict) -> ActionProposal:
    return ActionProposal(
        agent=agent,
        proposal_kind=ProposalKind.SEMANTIC_INTENT,
        rationale="test",
        semantic_intent=SemanticIntent(intent_type=intent_type, payload=payload),
    )


class TestAllowlistValidation:
    @pytest.mark.asyncio
    async def test_allowed_tool_succeeds(self):
        ex = _make_executor(["primlib.*"])
        proposals = _compiled([_tool("niepce", "primlib.add_camera")])
        summary = await ex.run(proposals, agent="niepce", stage_path="/stage")
        assert summary.succeeded == 1
        assert summary.failed == 0

    @pytest.mark.asyncio
    async def test_disallowed_tool_fails(self):
        ex = _make_executor(["querylib.*"])
        proposals = _compiled([_tool("niepce", "primlib.add_camera")])
        summary = await ex.run(proposals, agent="niepce", stage_path="/stage")
        assert summary.failed == 1
        assert summary.results[0].error_kind == ErrorKind.ALLOWLIST_VIOLATION

    @pytest.mark.asyncio
    async def test_glob_pattern_allows(self):
        ex = _make_executor(["animlib.*"])
        proposals = _compiled([_tool("ollie", "animlib.create_anim_take")])
        summary = await ex.run(proposals, agent="ollie", stage_path="/stage")
        assert summary.succeeded == 1

    @pytest.mark.asyncio
    async def test_semantic_intent_uses_originating_agent_allowlist(self):
        dispatched: list[tuple[str, dict]] = []

        async def mock_dispatch(tool: str, args: dict) -> str:
            dispatched.append((tool, args))
            return '{"ok": true}'

        ex = DeterministicExecutor(
            dispatch=mock_dispatch,
            allowed_tools=["querylib.*", "primlib.*"],
            allowed_tools_by_agent={"niepce": ["querylib.*"]},
        )
        proposals = _compiled([
            _intent("niepce", SemanticIntentType.CAMERA_PLACEMENT, {
                "subject_prim_id": "/Root/CHR/Hero",
                "relation": "front",
            })
        ])
        summary = await ex.run(proposals, agent="dunia", stage_path="/stage")

        assert summary.failed == 1
        assert summary.results[0].error_kind == ErrorKind.ALLOWLIST_VIOLATION
        assert dispatched == []


class TestCapabilityGap:
    @pytest.mark.asyncio
    async def test_blocking_gap_fails(self):
        ex = _make_executor()
        proposals = _compiled([_gap("niepce", blocking=True)])
        summary = await ex.run(proposals, agent="niepce", stage_path="/stage")
        assert summary.failed == 1
        assert summary.results[0].error_kind == ErrorKind.CAPABILITY_GAP

    @pytest.mark.asyncio
    async def test_non_blocking_gap_does_not_fail(self):
        ex = _make_executor()
        proposals = _compiled([_gap("niepce", blocking=False)])
        summary = await ex.run(proposals, agent="niepce", stage_path="/stage")
        assert summary.failed == 0
        assert summary.results[0].status == ExecutionStatus.SUCCESS


class TestDependencySkip:
    @pytest.mark.asyncio
    async def test_downstream_skipped_on_failure(self):
        ex = _make_executor(["animlib.*"])  # only animlib allowed

        p1 = _tool("niepce", "primlib.add_camera", local_ref="cam")  # will fail (not allowed)
        p2 = _tool("niepce", "primlib.set_camera_intrinsics", deps=["cam"])  # should be skipped

        # Compile two separate plans to avoid sharing delegation_ordinal
        compiler = PlanCompiler(turn_id="turn_X")
        plan1 = AgentPlan(agent="niepce", goal="test", proposals=[p1, p2])
        compiled = compiler.compile([plan1])
        summary = await ex.run(compiled, agent="niepce", stage_path="/stage")
        assert summary.failed == 1
        assert summary.skipped == 1
        assert summary.results[1].status == ExecutionStatus.SKIPPED
        assert summary.results[1].error_kind == ErrorKind.DEPENDENCY_SKIP

    @pytest.mark.asyncio
    async def test_independent_proposal_not_skipped(self):
        """A proposal with no deps to the failed one still runs."""
        ex = _make_executor(["querylib.*"])

        p1 = _tool("dunia", "primlib.add_asset")   # fails (not allowed)
        p2 = _tool("dunia", "querylib.get_scene_snapshot")  # no dep → still runs

        compiler = PlanCompiler(turn_id="turn_X")
        plan = AgentPlan(agent="dunia", goal="test", proposals=[p1, p2])
        compiled = compiler.compile([plan])
        summary = await ex.run(compiled, agent="dunia", stage_path="/stage")
        assert summary.failed == 1
        assert summary.succeeded == 1
        assert summary.skipped == 0


class TestNoLLMCalls:
    @pytest.mark.asyncio
    async def test_executor_never_calls_llm(self):
        """The executor must only call dispatch (bridge), never an LLM."""
        called_llm = []

        async def mock_dispatch(tool: str, args: dict) -> str:
            if "llm" in tool or "anthropic" in tool or "openai" in tool:
                called_llm.append(tool)
            return '{"ok": true}'

        ex = DeterministicExecutor(dispatch=mock_dispatch, allowed_tools=["primlib.*", "querylib.*"])
        proposals = _compiled([
            _tool("niepce", "primlib.add_camera"),
            _tool("niepce", "querylib.find_camera_placements"),
        ])
        await ex.run(proposals, agent="niepce", stage_path="/stage")
        assert called_llm == [], f"Executor called LLM tools: {called_llm}"


class TestBridgeError:
    @pytest.mark.asyncio
    async def test_bridge_exception_becomes_failed(self):
        async def failing_dispatch(tool: str, args: dict) -> str:
            raise RuntimeError("UE bridge is offline")

        ex = DeterministicExecutor(dispatch=failing_dispatch, allowed_tools=["primlib.*"])
        proposals = _compiled([_tool("niepce", "primlib.add_camera")])
        summary = await ex.run(proposals, agent="niepce", stage_path="/stage")
        assert summary.failed == 1
        assert summary.results[0].error_kind == ErrorKind.BRIDGE_ERROR
        assert "bridge is offline" in (summary.results[0].error or "")


class TestSemanticIntentExpansion:
    @pytest.mark.asyncio
    async def test_camera_placement_uses_bridge_argument_contracts(self):
        dispatched: list[tuple[str, dict]] = []

        async def mock_dispatch(tool: str, args: dict) -> str:
            dispatched.append((tool, args))
            if tool == "querylib.find_camera_placements":
                return (
                    '{"candidates":[{"point":[1,2,3],"blocked":false,'
                    '"lookat_quat":{"w":1,"x":0,"y":0,"z":0},'
                    '"focal_distance_cm":450.0}]}'
                )
            if tool == "primlib.add_camera":
                return '"/Root/Cameras/Cam01"'
            return '{"ok": true}'

        ex = DeterministicExecutor(
            dispatch=mock_dispatch,
            allowed_tools=["primlib.*", "querylib.*"],
        )
        proposals = _compiled([
            _intent("niepce", SemanticIntentType.CAMERA_PLACEMENT, {
                "subject_prim_id": "/Root/CHR/Hero",
                "relation": "front",
                "focal_mm": 85.0,
            })
        ])

        summary = await ex.run(proposals, agent="niepce", stage_path="/stage")

        assert summary.succeeded == 1
        assert dispatched[0] == (
            "querylib.find_camera_placements",
            {"stage_path": "/stage", "subject_prims": ["/Root/CHR/Hero"]},
        )
        assert dispatched[1] == (
            "primlib.add_camera",
            {
                "stage_path": "/stage",
                "location": [1.0, 2.0, 3.0],
                "rotation": {"w": 1, "x": 0, "y": 0, "z": 0},
            },
        )
        assert dispatched[2][0] == "primlib.set_camera_intrinsics"
        assert dispatched[2][1]["focal_mm"] == 85.0
        assert "focal_length" not in dispatched[2][1]

    @pytest.mark.asyncio
    async def test_animate_face_target_does_not_create_anim_take(self):
        dispatched: list[tuple[str, dict]] = []

        async def mock_dispatch(tool: str, args: dict) -> str:
            dispatched.append((tool, args))
            return '{"ok": true}'

        ex = DeterministicExecutor(
            dispatch=mock_dispatch,
            allowed_tools=["primlib.*", "animlib.*"],
        )
        proposals = _compiled([
            _intent("ollie", SemanticIntentType.ANIMATE_FACE_TARGET, {
                "source_prim_id": "/Root/CHR/Hero",
                "target_prim_id": "/Root/CHR/Villain",
                "start_frame": 1,
                "end_frame": 12,
                "take_name": "face_target_take",
            })
        ])

        summary = await ex.run(proposals, agent="ollie", stage_path="/stage")

        assert summary.succeeded == 1
        assert [tool for tool, _ in dispatched] == ["primlib.animate_prim_lookat"]

    @pytest.mark.asyncio
    async def test_light_placement_uses_relationship_contract(self):
        dispatched: list[tuple[str, dict]] = []

        async def mock_dispatch(tool: str, args: dict) -> str:
            dispatched.append((tool, args))
            if tool == "querylib.get_bounds_centroid":
                return '{"centroid":[0,0,100],"aggregate_aabb":{"min":[-50,-50,0],"max":[50,50,200]},"missing":[]}'
            return '{"ok": true}'

        ex = DeterministicExecutor(
            dispatch=mock_dispatch,
            allowed_tools=["querylib.get_bounds_centroid", "primlib.add_light"],
        )
        proposals = _compiled([
            _intent("lumiere", SemanticIntentType.LIGHT_PLACEMENT, {
                "subject_prim_id": "/Root/CHR/Hero",
                "light_role": "key",
                "relation": "front",
                "light_type": "rect",
            })
        ])

        summary = await ex.run(proposals, agent="dunia", stage_path="/stage")

        assert summary.succeeded == 1
        assert [tool for tool, _ in dispatched] == ["querylib.get_bounds_centroid", "primlib.add_light"]
        assert dispatched[1][1]["light_type"] == "Rect"
        assert dispatched[1][1]["location"][2] > 200
