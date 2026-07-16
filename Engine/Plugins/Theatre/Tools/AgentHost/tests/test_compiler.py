"""Tests: PlanCompiler — action_id generation, dependency resolution, intent validation."""

import re

import pytest

from agents.compiler import PlanCompiler
from agents.schemas.planning import (
    ActionProposal,
    AgentPlan,
    CapabilityGap,
    ProposalKind,
    SemanticIntent,
    SemanticIntentType,
)


def _tool_proposal(agent: str, tool: str, local_ref: str | None = None, deps: list[str] | None = None) -> ActionProposal:
    return ActionProposal(
        agent=agent,
        proposal_kind=ProposalKind.TOOL_CALL,
        tool_name=tool,
        rationale="test",
        local_ref=local_ref,
        depends_on_local=deps or [],
    )


def _intent_proposal(agent: str, intent_type: SemanticIntentType, payload: dict, local_ref: str | None = None) -> ActionProposal:
    return ActionProposal(
        agent=agent,
        proposal_kind=ProposalKind.SEMANTIC_INTENT,
        rationale="test",
        local_ref=local_ref,
        semantic_intent=SemanticIntent(intent_type=intent_type, payload=payload),
    )


def _plan(agent: str, proposals: list[ActionProposal]) -> AgentPlan:
    return AgentPlan(agent=agent, goal="test", proposals=proposals)


class TestActionIdFormat:
    def test_format(self):
        compiler = PlanCompiler(turn_id="turn_20260509T120000000000Z_ABCDE")
        plan = _plan("niepce", [_tool_proposal("niepce", "primlib.add_camera")])
        result = compiler.compile([plan])
        assert len(result) == 1
        aid = result[0].action_id
        # turn_<ts>_<rand>.<agent>.<delegation>.<proposal>
        assert aid.startswith("turn_20260509T120000000000Z_ABCDE.niepce.")
        parts = aid.split(".")
        assert parts[-2] == "0"  # delegation_ordinal
        assert parts[-1] == "0"  # proposal_ordinal

    def test_multi_agent_increments_delegation(self):
        compiler = PlanCompiler(turn_id="turn_X")
        plan_a = _plan("niepce", [_tool_proposal("niepce", "primlib.add_camera")])
        plan_b = _plan("ollie", [_tool_proposal("ollie", "animlib.create_anim_take")])
        result = compiler.compile([plan_a, plan_b])
        assert result[0].action_id == "turn_X.niepce.0.0"
        assert result[1].action_id == "turn_X.ollie.1.0"

    def test_multi_proposal_increments_ordinal(self):
        compiler = PlanCompiler(turn_id="turn_X")
        plan = _plan("niepce", [
            _tool_proposal("niepce", "primlib.add_camera"),
            _tool_proposal("niepce", "primlib.set_camera_intrinsics"),
        ])
        result = compiler.compile([plan])
        assert result[0].action_id == "turn_X.niepce.0.0"
        assert result[1].action_id == "turn_X.niepce.0.1"

    def test_turn_id_auto_generated(self):
        compiler = PlanCompiler()
        assert re.match(r"turn_\d{8}T\d{6}\d{6}Z_[A-Z0-9]+", compiler.turn_id)


class TestDependencyResolution:
    def test_local_dep_resolved(self):
        compiler = PlanCompiler(turn_id="turn_X")
        p1 = _tool_proposal("niepce", "primlib.add_camera", local_ref="cam_create")
        p2 = _tool_proposal("niepce", "primlib.set_camera_intrinsics", deps=["cam_create"])
        plan = _plan("niepce", [p1, p2])
        result = compiler.compile([plan])
        assert result[1].depends_on == ["turn_X.niepce.0.0"]
        assert result[1].depends_on_local == []

    def test_unknown_local_ref_is_skipped(self):
        compiler = PlanCompiler(turn_id="turn_X")
        p = _tool_proposal("niepce", "primlib.set_camera_intrinsics", deps=["nonexistent"])
        plan = _plan("niepce", [p])
        result = compiler.compile([plan])
        # unresolvable ref → blocking gap, not executable work
        assert result[0].proposal_kind == ProposalKind.CAPABILITY_GAP
        assert result[0].capability_gap is not None
        assert "nonexistent" in result[0].capability_gap.why_existing_tools_insufficient

    def test_local_refs_are_scoped_per_agent_plan(self):
        compiler = PlanCompiler(turn_id="turn_X")
        plan_a = _plan("niepce", [
            _tool_proposal("niepce", "primlib.add_camera", local_ref="shared"),
        ])
        plan_b = _plan("ollie", [
            _tool_proposal("ollie", "primlib.animate_prim_lookat", deps=["shared"]),
        ])
        result = compiler.compile([plan_a, plan_b])
        assert result[1].proposal_kind == ProposalKind.CAPABILITY_GAP

    def test_compile_topologically_sorts_dependencies(self):
        compiler = PlanCompiler(turn_id="turn_X")
        dependent = _tool_proposal("niepce", "primlib.set_camera_intrinsics", deps=["cam"])
        dependency = _tool_proposal("niepce", "primlib.add_camera", local_ref="cam")
        result = compiler.compile([_plan("niepce", [dependent, dependency])])

        assert [p.tool_name for p in result] == [
            "primlib.add_camera",
            "primlib.set_camera_intrinsics",
        ]
        assert result[1].depends_on == [result[0].action_id]

    def test_dependency_cycle_becomes_capability_gap(self):
        compiler = PlanCompiler(turn_id="turn_X")
        p1 = _tool_proposal("niepce", "primlib.add_camera", local_ref="a", deps=["b"])
        p2 = _tool_proposal("niepce", "primlib.set_camera_intrinsics", local_ref="b", deps=["a"])
        result = compiler.compile([_plan("niepce", [p1, p2])])

        assert all(p.proposal_kind == ProposalKind.CAPABILITY_GAP for p in result)
        assert "Cyclic action dependency" in result[0].capability_gap.why_existing_tools_insufficient


class TestSemanticIntentValidation:
    def test_valid_camera_placement(self):
        compiler = PlanCompiler(turn_id="turn_X")
        p = _intent_proposal("niepce", SemanticIntentType.CAMERA_PLACEMENT, {
            "subject_prim_id": "/Root/CHR/Hero",
            "relation": "front",
        })
        result = compiler.compile([_plan("niepce", [p])])
        assert result[0].proposal_kind == ProposalKind.SEMANTIC_INTENT

    def test_invalid_camera_placement_missing_key(self):
        compiler = PlanCompiler(turn_id="turn_X")
        p = _intent_proposal("niepce", SemanticIntentType.CAMERA_PLACEMENT, {
            "subject_prim_id": "/Root/CHR/Hero",
            # missing "relation"
        })
        result = compiler.compile([_plan("niepce", [p])])
        # Invalid payload → converted to CAPABILITY_GAP
        assert result[0].proposal_kind == ProposalKind.CAPABILITY_GAP
        assert result[0].capability_gap is not None

    def test_valid_face_target(self):
        compiler = PlanCompiler(turn_id="turn_X")
        p = _intent_proposal("dunia", SemanticIntentType.FACE_TARGET, {
            "source_prim_id": "/Root/CHR/Hero",
            "target_prim_id": "/Root/CHR/Villain",
        })
        result = compiler.compile([_plan("dunia", [p])])
        assert result[0].proposal_kind == ProposalKind.SEMANTIC_INTENT

    def test_valid_animate_face_target(self):
        compiler = PlanCompiler(turn_id="turn_X")
        p = _intent_proposal("ollie", SemanticIntentType.ANIMATE_FACE_TARGET, {
            "source_prim_id": "/Root/CHR/Hero",
            "target_prim_id": "/Root/CHR/Villain",
            "start_frame": 0,
            "end_frame": 48,
        })
        result = compiler.compile([_plan("ollie", [p])])
        assert result[0].proposal_kind == ProposalKind.SEMANTIC_INTENT

    def test_capability_gap_passes_through(self):
        compiler = PlanCompiler(turn_id="turn_X")
        p = ActionProposal(
            agent="niepce",
            proposal_kind=ProposalKind.CAPABILITY_GAP,
            rationale="no suitable helper",
            capability_gap=CapabilityGap(
                intended_action="Place overhead drone camera",
                why_existing_tools_insufficient="No top-down rail support",
                suggested_signature="add_drone_camera(stage_path, height_cm)",
            ),
        )
        result = compiler.compile([_plan("niepce", [p])])
        assert result[0].proposal_kind == ProposalKind.CAPABILITY_GAP
