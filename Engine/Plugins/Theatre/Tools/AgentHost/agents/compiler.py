"""
PlanCompiler — assigns action_ids, resolves local dependencies, validates
semantic intent payloads. Does not execute; does not call LLMs.

action_id format: turn_YYYYMMDDTHHMMSSffffffZ_<base32-40bit>.<agent>.<delegation_ordinal>.<proposal_ordinal>
"""

from __future__ import annotations

import base64
import logging
import os
from datetime import datetime, timezone

from agents.schemas.planning import (
    ActionProposal,
    AgentPlan,
    CapabilityGap,
    ProposalKind,
    SemanticIntentType,
)

LOGGER = logging.getLogger("theatre.agents.compiler")

# Minimum required payload keys per intent type.
_REQUIRED_KEYS: dict[SemanticIntentType, list[str]] = {
    # CAMERA_PLACEMENT requires `relation` plus EITHER `subject_prim_id` (single)
    # OR `subject_prim_ids` (list). Enforced separately in _validate_intent_payload.
    SemanticIntentType.CAMERA_PLACEMENT: ["relation"],
    SemanticIntentType.FACE_TARGET: ["source_prim_id", "target_prim_id"],
    SemanticIntentType.LIGHT_PLACEMENT: ["subject_prim_id", "light_role", "relation"],
    SemanticIntentType.ANIMATE_FACE_TARGET: ["source_prim_id", "target_prim_id", "start_frame", "end_frame"],
}


def _make_turn_id() -> str:
    now = datetime.now(timezone.utc)
    ts = now.strftime("%Y%m%dT%H%M%S%f") + "Z"
    rand_bytes = os.urandom(5)
    suffix = base64.b32encode(rand_bytes).decode("ascii").upper().rstrip("=")
    return f"turn_{ts}_{suffix}"


def _validate_intent_payload(proposal: ActionProposal) -> str | None:
    """Return an error message if the payload is invalid, else None."""
    intent = proposal.semantic_intent
    if intent is None:
        return "SEMANTIC_INTENT proposal has no semantic_intent field"
    required = _REQUIRED_KEYS.get(intent.intent_type, [])
    missing = [k for k in required if k not in intent.payload]
    if missing:
        return f"Missing required payload keys for {intent.intent_type.value}: {missing}"
    if intent.intent_type == SemanticIntentType.CAMERA_PLACEMENT:
        has_single = bool(intent.payload.get("subject_prim_id"))
        ids = intent.payload.get("subject_prim_ids")
        has_list = isinstance(ids, list) and len(ids) > 0
        if has_single and has_list:
            return (
                "CAMERA_PLACEMENT payload must set exactly one of "
                "`subject_prim_id` or `subject_prim_ids`, not both"
            )
        if not (has_single or has_list):
            return (
                "CAMERA_PLACEMENT payload must include either `subject_prim_id` "
                "(single SdfPath) or `subject_prim_ids` (non-empty list of SdfPaths)"
            )
        if "camera_offset_direction" in intent.payload and intent.payload["camera_offset_direction"] is not None:
            LOGGER.warning(
                "CAMERA_PLACEMENT proposal includes camera_offset_direction; "
                "only explicit expert overrides should set this"
            )
    return None


class PlanCompiler:
    """Merge and compile one or more AgentPlans into a flat executable plan."""

    def __init__(self, turn_id: str | None = None) -> None:
        self.turn_id = turn_id or _make_turn_id()
        self._delegation_counter = 0

    def compile(self, plans: list[AgentPlan]) -> list[ActionProposal]:
        """Merge plans from multiple agents, assign action_ids, resolve deps.

        Returns a flat list of ActionProposals with:
          - action_id set
          - depends_on populated from depends_on_local references
          - SEMANTIC_INTENT payloads validated (invalid → CAPABILITY_GAP)
        """
        # Pass 1: assign action_ids and keep local_ref maps scoped to each AgentPlan.
        # local_ref is intentionally not global across agents or delegation calls.
        plan_batches: list[tuple[list[ActionProposal], dict[str, str]]] = []

        for plan in plans:
            delegation_ord = self._delegation_counter
            self._delegation_counter += 1
            local_ref_map: dict[str, str] = {}
            plan_props: list[ActionProposal] = []
            for prop_ord, proposal in enumerate(plan.proposals):
                action_id = f"{self.turn_id}.{proposal.agent}.{delegation_ord}.{prop_ord}"
                proposal = proposal.model_copy(update={"action_id": action_id})

                if proposal.local_ref:
                    if proposal.local_ref in local_ref_map:
                        LOGGER.warning(
                            "Duplicate local_ref %r in plan %s; later dependency resolution will use the latest one",
                            proposal.local_ref,
                            delegation_ord,
                        )
                    local_ref_map[proposal.local_ref] = action_id

                plan_props.append(proposal)
            plan_batches.append((plan_props, local_ref_map))

        # Pass 2: resolve depends_on_local → depends_on within the originating AgentPlan only.
        resolved: list[ActionProposal] = []
        for plan_props, local_ref_map in plan_batches:
            for proposal in plan_props:
                if proposal.depends_on_local:
                    dep_ids: list[str] = []
                    unresolved_refs: list[str] = []
                    for ref in proposal.depends_on_local:
                        aid = local_ref_map.get(ref)
                        if aid is None:
                            unresolved_refs.append(ref)
                        else:
                            dep_ids.append(aid)
                    if unresolved_refs:
                        LOGGER.warning(
                            "Action %s: unresolvable depends_on_local refs %r",
                            proposal.action_id,
                            unresolved_refs,
                        )
                        gap = CapabilityGap(
                            intended_action=proposal.label or proposal.tool_name or proposal.proposal_kind.value,
                            why_existing_tools_insufficient=(
                                "Unresolvable local dependency refs: "
                                + ", ".join(unresolved_refs)
                            ),
                            suggested_signature="Use depends_on_local values declared earlier in the same AgentPlan.",
                            blocking=True,
                        )
                        proposal = proposal.model_copy(update={
                            "proposal_kind": ProposalKind.CAPABILITY_GAP,
                            "capability_gap": gap,
                            "tool_name": None,
                            "semantic_intent": None,
                            "depends_on": [],
                            "depends_on_local": [],
                        })
                    else:
                        proposal = proposal.model_copy(update={"depends_on": dep_ids, "depends_on_local": []})
                resolved.append(proposal)

        # Pass 3: validate SEMANTIC_INTENT payloads; convert invalid ones to CAPABILITY_GAP
        final: list[ActionProposal] = []
        for proposal in resolved:
            if proposal.proposal_kind == ProposalKind.SEMANTIC_INTENT:
                err = _validate_intent_payload(proposal)
                if err:
                    LOGGER.error("Invalid semantic intent %s: %s", proposal.action_id, err)
                    gap = CapabilityGap(
                        intended_action=str(proposal.semantic_intent),
                        why_existing_tools_insufficient=err,
                        suggested_signature="Fix the payload sent by the planning agent.",
                        blocking=True,
                    )
                    proposal = proposal.model_copy(update={
                        "proposal_kind": ProposalKind.CAPABILITY_GAP,
                        "capability_gap": gap,
                        "semantic_intent": None,
                    })
            final.append(proposal)

        return _topological_sort(final)


def _topological_sort(proposals: list[ActionProposal]) -> list[ActionProposal]:
    """Return proposals in dependency order, preserving input order where possible.

    Cycles are converted into blocking capability gaps. At this point unresolved
    local refs have already been handled, so a cycle is the only remaining
    dependency shape that cannot be executed deterministically.
    """
    by_id = {p.action_id: p for p in proposals if p.action_id}
    original_index = {p.action_id: i for i, p in enumerate(proposals) if p.action_id}
    incoming: dict[str, set[str]] = {}
    outgoing: dict[str, set[str]] = {}

    for proposal in proposals:
        if not proposal.action_id:
            continue
        deps = {dep for dep in proposal.depends_on if dep in by_id}
        incoming[proposal.action_id] = deps
        for dep in deps:
            outgoing.setdefault(dep, set()).add(proposal.action_id)

    ready = sorted(
        [aid for aid, deps in incoming.items() if not deps],
        key=lambda aid: original_index[aid],
    )
    ordered_ids: list[str] = []

    while ready:
        aid = ready.pop(0)
        ordered_ids.append(aid)
        for child in sorted(outgoing.get(aid, set()), key=lambda x: original_index[x]):
            incoming[child].discard(aid)
            if not incoming[child] and child not in ordered_ids and child not in ready:
                ready.append(child)
        ready.sort(key=lambda x: original_index[x])

    cyclic_ids = [aid for aid, deps in incoming.items() if deps and aid not in ordered_ids]
    sorted_proposals: list[ActionProposal] = [by_id[aid] for aid in ordered_ids]

    for aid in sorted(cyclic_ids, key=lambda x: original_index[x]):
        proposal = by_id[aid]
        gap = CapabilityGap(
            intended_action=proposal.label or proposal.tool_name or proposal.proposal_kind.value,
            why_existing_tools_insufficient="Cyclic action dependency detected.",
            suggested_signature="Remove the dependency cycle before execution.",
            blocking=True,
        )
        sorted_proposals.append(proposal.model_copy(update={
            "proposal_kind": ProposalKind.CAPABILITY_GAP,
            "capability_gap": gap,
            "tool_name": None,
            "semantic_intent": None,
            "depends_on": [],
            "depends_on_local": [],
        }))

    no_id = [p for p in proposals if not p.action_id]
    return sorted_proposals + no_id
