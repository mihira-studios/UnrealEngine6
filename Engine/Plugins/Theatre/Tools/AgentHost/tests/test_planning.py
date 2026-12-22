"""
Tests for agents/schemas/planning.py — AgentPlan structured output round-trip
via a mocked LLM, semantic intent and capability gap validation.
"""

from __future__ import annotations

import pytest

from agents.schemas.planning import (
    ActionProposal,
    AgentPlan,
    CapabilityGap,
    ProposalKind,
    SemanticIntent,
    SemanticIntentType,
)


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

class FakeStructuredLLM:
    """Simulates LLM.with_structured_output(AgentPlan).ainvoke() returning a
    validated AgentPlan without any network calls."""

    def __init__(self, plan: AgentPlan) -> None:
        self._plan = plan

    async def ainvoke(self, messages: list) -> AgentPlan:
        # Round-trip through JSON to simulate real serialization.
        return AgentPlan.model_validate_json(self._plan.model_dump_json())


# ---------------------------------------------------------------------------
# Schema basics
# ---------------------------------------------------------------------------

def test_agent_plan_defaults():
    plan = AgentPlan(agent="niepce", goal="place a camera", proposals=[])
    assert plan.confidence == 1.0
    assert plan.notes == ""


def test_agent_plan_json_round_trip():
    plan = AgentPlan(
        agent="niepce",
        goal="place camera",
        proposals=[
            ActionProposal(
                agent="niepce",
                proposal_kind=ProposalKind.TOOL_CALL,
                tool_name="primlib.add_camera",
                arguments={"stage_path": "/tmp/x.usda"},
                rationale="user asked for camera",
            )
        ],
    )
    restored = AgentPlan.model_validate_json(plan.model_dump_json())
    assert restored.proposals[0].tool_name == "primlib.add_camera"
    assert restored.proposals[0].arguments["stage_path"] == "/tmp/x.usda"


def test_action_proposal_default_kind_is_tool_call():
    p = ActionProposal(agent="niepce", rationale="")
    assert p.proposal_kind == ProposalKind.TOOL_CALL


def test_confidence_below_zero_raises():
    with pytest.raises(Exception):
        AgentPlan(agent="x", goal="y", proposals=[], confidence=-0.1)


def test_confidence_above_one_raises():
    with pytest.raises(Exception):
        AgentPlan(agent="x", goal="y", proposals=[], confidence=1.01)


def test_all_proposal_kinds_valid():
    for kind in ProposalKind:
        p = ActionProposal(agent="a", proposal_kind=kind, rationale="")
        assert p.proposal_kind == kind


# ---------------------------------------------------------------------------
# SemanticIntent proposals
# ---------------------------------------------------------------------------

def test_camera_placement_intent():
    proposal = ActionProposal(
        agent="niepce",
        proposal_kind=ProposalKind.SEMANTIC_INTENT,
        semantic_intent=SemanticIntent(
            intent_type=SemanticIntentType.CAMERA_PLACEMENT,
            payload={"subject_prim_id": "/World/Hero_01", "relation": "front"},
        ),
        rationale="front camera",
    )
    assert proposal.semantic_intent.intent_type == SemanticIntentType.CAMERA_PLACEMENT
    assert proposal.semantic_intent.payload["relation"] == "front"


def test_light_placement_intent_payload():
    intent = SemanticIntent(
        intent_type=SemanticIntentType.LIGHT_PLACEMENT,
        payload={
            "subject_prim_id": "/World/Hero_01",
            "light_role": "key",
            "relation": "front_left",
            "intensity": 8000.0,
        },
    )
    assert intent.payload["light_role"] == "key"
    assert intent.payload["relation"] == "front_left"


def test_face_target_intent():
    intent = SemanticIntent(
        intent_type=SemanticIntentType.FACE_TARGET,
        payload={"source_prim_id": "/Cam01", "target_prim_id": "/Hero_01"},
    )
    assert intent.intent_type == SemanticIntentType.FACE_TARGET


def test_animate_face_target_intent():
    intent = SemanticIntent(
        intent_type=SemanticIntentType.ANIMATE_FACE_TARGET,
        payload={
            "source_prim_id": "/Cam01",
            "target_prim_id": "/Hero_01",
            "start_frame": 1,
            "end_frame": 100,
        },
    )
    assert intent.payload["start_frame"] == 1


def test_all_semantic_intent_types_are_valid():
    for intent_type in SemanticIntentType:
        intent = SemanticIntent(intent_type=intent_type, payload={})
        assert intent.intent_type == intent_type


# ---------------------------------------------------------------------------
# CapabilityGap proposals
# ---------------------------------------------------------------------------

def test_capability_gap_blocking_default():
    gap = CapabilityGap(
        intended_action="animate face along spline",
        why_existing_tools_insufficient="no spline tool in animlib",
        suggested_signature="animlib.animate_face_spline(prim_id, spline_points)",
    )
    assert gap.blocking is True


def test_capability_gap_non_blocking():
    gap = CapabilityGap(
        intended_action="export USD to cloud",
        why_existing_tools_insufficient="no export bridge",
        suggested_signature="exportlib.push_to_cloud(stage_path, bucket)",
        blocking=False,
    )
    assert gap.blocking is False


def test_capability_gap_proposal_round_trip():
    plan = AgentPlan(
        agent="ollie",
        goal="animate along custom spline",
        proposals=[
            ActionProposal(
                agent="ollie",
                proposal_kind=ProposalKind.CAPABILITY_GAP,
                capability_gap=CapabilityGap(
                    intended_action="spline animation",
                    why_existing_tools_insufficient="no spline tool",
                    suggested_signature="animlib.spline_animate(prim_id, spline)",
                    blocking=True,
                ),
                rationale="missing spline tool",
            ),
        ],
    )
    restored = AgentPlan.model_validate_json(plan.model_dump_json())
    assert restored.proposals[0].capability_gap.blocking is True
    assert "spline" in restored.proposals[0].capability_gap.intended_action


# ---------------------------------------------------------------------------
# Dependency fields
# ---------------------------------------------------------------------------

def test_depends_on_local_and_depends_on_are_independent():
    p = ActionProposal(
        agent="niepce",
        local_ref="cam_intrinsics",
        depends_on_local=["cam_create"],
        depends_on=["turn_001.niepce.0.0"],
        rationale="intrinsics after camera created",
    )
    assert p.depends_on_local == ["cam_create"]
    assert p.depends_on == ["turn_001.niepce.0.0"]


def test_local_ref_is_optional():
    p = ActionProposal(agent="niepce", rationale="")
    assert p.local_ref is None
    assert p.action_id is None


# ---------------------------------------------------------------------------
# Mocked LLM structured-output round-trips
# ---------------------------------------------------------------------------

@pytest.mark.asyncio
async def test_mocked_llm_camera_placement_round_trip():
    plan = AgentPlan(
        agent="niepce",
        goal="place camera on Hero_01",
        proposals=[
            ActionProposal(
                agent="niepce",
                proposal_kind=ProposalKind.SEMANTIC_INTENT,
                semantic_intent=SemanticIntent(
                    intent_type=SemanticIntentType.CAMERA_PLACEMENT,
                    payload={"subject_prim_id": "/World/Hero_01", "relation": "front"},
                ),
                rationale="front camera on hero",
            ),
        ],
        confidence=0.95,
    )
    llm = FakeStructuredLLM(plan)
    result = await llm.ainvoke([])
    assert result.agent == "niepce"
    assert result.confidence == pytest.approx(0.95)
    p = result.proposals[0]
    assert p.proposal_kind == ProposalKind.SEMANTIC_INTENT
    assert p.semantic_intent.intent_type == SemanticIntentType.CAMERA_PLACEMENT
    assert p.semantic_intent.payload["relation"] == "front"


@pytest.mark.asyncio
async def test_mocked_llm_capability_gap_round_trip():
    plan = AgentPlan(
        agent="ollie",
        goal="animate face along spline",
        proposals=[
            ActionProposal(
                agent="ollie",
                proposal_kind=ProposalKind.CAPABILITY_GAP,
                capability_gap=CapabilityGap(
                    intended_action="spline animation",
                    why_existing_tools_insufficient="no spline tool",
                    suggested_signature="animlib.spline_animate(prim_id, spline)",
                    blocking=True,
                ),
                rationale="missing tool",
            ),
        ],
        notes="blocking capability gap — cannot execute",
    )
    llm = FakeStructuredLLM(plan)
    result = await llm.ainvoke([])
    assert result.notes == "blocking capability gap — cannot execute"
    assert result.proposals[0].capability_gap.blocking is True


@pytest.mark.asyncio
async def test_mocked_llm_mixed_proposals_round_trip():
    """Plan with both TOOL_CALL and SEMANTIC_INTENT proposals."""
    plan = AgentPlan(
        agent="niepce",
        goal="create and face camera",
        proposals=[
            ActionProposal(
                agent="niepce",
                local_ref="cam",
                proposal_kind=ProposalKind.TOOL_CALL,
                tool_name="primlib.add_camera",
                arguments={"stage_path": "/tmp/s.usda"},
                rationale="create camera prim",
            ),
            ActionProposal(
                agent="niepce",
                proposal_kind=ProposalKind.SEMANTIC_INTENT,
                depends_on_local=["cam"],
                semantic_intent=SemanticIntent(
                    intent_type=SemanticIntentType.FACE_TARGET,
                    payload={"source_prim_id": "/Cam01", "target_prim_id": "/Hero_01"},
                ),
                rationale="face camera at hero",
            ),
        ],
    )
    llm = FakeStructuredLLM(plan)
    result = await llm.ainvoke([])
    assert len(result.proposals) == 2
    assert result.proposals[0].proposal_kind == ProposalKind.TOOL_CALL
    assert result.proposals[1].proposal_kind == ProposalKind.SEMANTIC_INTENT
    assert result.proposals[1].depends_on_local == ["cam"]
