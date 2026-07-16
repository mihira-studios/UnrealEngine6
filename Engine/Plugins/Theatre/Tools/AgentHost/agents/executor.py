"""
DeterministicExecutor — validates and runs compiled ActionProposals.
No LLM calls. Expands supported SemanticIntent types inline via bridge tools.

CAMERA_PLACEMENT expansion:
  find_camera_placements(stage_path, subject_prims=[subject_prim_id]) → candidates
  pick first non-blocked candidate
  add_camera(stage_path, location, rotation) → prim_path
  set_camera_intrinsics(stage_path, prim_path, ...)

FACE_TARGET: calls primlib.set_prim_lookat(stage_path, source_prim, target_prim, preserve_up).
ANIMATE_FACE_TARGET: calls primlib.animate_prim_lookat(stage_path, source_prim, target_prim, start_frame, end_frame, ...).
"""

from __future__ import annotations

import fnmatch
import json
import logging
from typing import Any, Awaitable, Callable

from agents.schemas.execution import (
    AllowlistViolation,
    ErrorKind,
    ExecutionResult,
    ExecutionStatus,
    ExecutionSummary,
    ValidationResult,
)
from agents.schemas.planning import ActionProposal, ProposalKind, SemanticIntentType

LOGGER = logging.getLogger("theatre.agents.executor")

DispatchFn = Callable[[str, dict[str, Any]], Awaitable[str]]
EventSink = Callable[[dict[str, Any]], Awaitable[None]]

_INTENT_REQUIRED_TOOLS: dict[SemanticIntentType, tuple[str, ...]] = {
    SemanticIntentType.CAMERA_PLACEMENT: (
        "querylib.find_camera_placements",
        "primlib.add_camera",
        "primlib.set_camera_intrinsics",
    ),
    SemanticIntentType.FACE_TARGET: ("primlib.set_prim_lookat",),
    SemanticIntentType.ANIMATE_FACE_TARGET: ("primlib.animate_prim_lookat",),
    SemanticIntentType.LIGHT_PLACEMENT: (
        "querylib.get_bounds_centroid",
        "primlib.add_light",
    ),
}


def _parse_result(raw: str | Any) -> Any:
    if isinstance(raw, str):
        try:
            return json.loads(raw)
        except Exception:
            return raw
    return raw


def _vec3_list(value: Any) -> list[float]:
    if isinstance(value, dict):
        return [float(value["x"]), float(value["y"]), float(value["z"])]
    if isinstance(value, (list, tuple)) and len(value) >= 3:
        return [float(value[0]), float(value[1]), float(value[2])]
    raise ValueError(f"Expected Vec3-like value, got {value!r}")


class DeterministicExecutor:
    def __init__(
        self,
        dispatch: DispatchFn,
        allowed_tools: list[str],
        allowed_tools_by_agent: dict[str, list[str]] | None = None,
    ) -> None:
        self._dispatch = dispatch
        self._allowed_patterns = allowed_tools
        self._allowed_patterns_by_agent = allowed_tools_by_agent or {}

    def _patterns_for_agent(self, agent: str) -> list[str]:
        return self._allowed_patterns_by_agent.get(agent, self._allowed_patterns)

    def _is_allowed(self, tool_name: str, agent: str = "") -> bool:
        return any(fnmatch.fnmatchcase(tool_name, pat) for pat in self._patterns_for_agent(agent))

    def _disallowed_tools_for_intent(self, proposal: ActionProposal) -> list[str]:
        if proposal.semantic_intent is None:
            return []
        required = _INTENT_REQUIRED_TOOLS.get(proposal.semantic_intent.intent_type, ())
        return [tool for tool in required if not self._is_allowed(tool, proposal.agent)]

    def validate(self, proposals: list[ActionProposal]) -> ValidationResult:
        violations: list[AllowlistViolation] = []
        for p in proposals:
            if p.proposal_kind == ProposalKind.TOOL_CALL and p.tool_name and not self._is_allowed(p.tool_name, p.agent):
                violations.append(AllowlistViolation(
                    action_id=p.action_id or "",
                    tool_name=p.tool_name or "",
                    reason=f"Tool {p.tool_name!r} not in allowlist for agent {p.agent!r}",
                ))
            elif p.proposal_kind == ProposalKind.SEMANTIC_INTENT:
                for tool_name in self._disallowed_tools_for_intent(p):
                    violations.append(AllowlistViolation(
                        action_id=p.action_id or "",
                        tool_name=tool_name,
                        reason=(
                            f"Semantic intent {p.semantic_intent.intent_type.value if p.semantic_intent else ''!r} "
                            f"requires tool {tool_name!r}, which is not in allowlist for agent {p.agent!r}"
                        ),
                    ))
        return ValidationResult(valid=not violations, violations=violations)

    async def run(
        self,
        proposals: list[ActionProposal],
        agent: str,
        stage_path: str,
        event_sink: EventSink | None = None,
    ) -> ExecutionSummary:
        results: list[ExecutionResult] = []
        failed_ids: set[str] = set()
        failure_boundary: str | None = None
        preflight = self.validate(proposals)
        violations_by_action: dict[str, list[AllowlistViolation]] = {}
        for violation in preflight.violations:
            violations_by_action.setdefault(violation.action_id, []).append(violation)

        # Topological order: proposals are already topologically sorted by compiler.
        for proposal in proposals:
            action_id = proposal.action_id or ""
            tool_label = proposal.label or proposal.tool_name or proposal.proposal_kind.value

            # Skip if any dependency failed.
            if any(dep in failed_ids for dep in proposal.depends_on):
                if event_sink:
                    await event_sink({
                        "type": "exec_step",
                        "action_id": action_id,
                        "label": tool_label,
                        "tool": proposal.tool_name or "",
                        "status": "skipped",
                    })
                results.append(ExecutionResult(
                    action_id=action_id,
                    tool_name=proposal.tool_name or "",
                    status=ExecutionStatus.SKIPPED,
                    error_kind=ErrorKind.DEPENDENCY_SKIP,
                    error="Upstream dependency failed",
                ))
                failed_ids.add(action_id)
                continue

            # Preflight allowlist violation: all proposals were checked before
            # reaching this point, so no bridge call can happen before policy
            # validation for the whole batch has completed.
            if action_id in violations_by_action:
                violations = violations_by_action[action_id]
                error = "; ".join(v.reason for v in violations)
                tool_name = violations[0].tool_name if violations else (proposal.tool_name or "")
                if event_sink:
                    await event_sink({
                        "type": "exec_step",
                        "action_id": action_id,
                        "label": tool_label,
                        "tool": tool_name,
                        "status": "failed",
                        "error_kind": "allowlist_violation",
                        "error": error,
                    })
                results.append(ExecutionResult(
                    action_id=action_id,
                    tool_name=tool_name,
                    status=ExecutionStatus.FAILED,
                    error_kind=ErrorKind.ALLOWLIST_VIOLATION,
                    error=error,
                ))
                failed_ids.add(action_id)
                if failure_boundary is None:
                    failure_boundary = action_id
                continue

            # CAPABILITY_GAP: surface, do not execute.
            if proposal.proposal_kind == ProposalKind.CAPABILITY_GAP:
                gap = proposal.capability_gap
                LOGGER.info("CapabilityGap [%s]: %s", action_id, gap.intended_action if gap else "")
                results.append(ExecutionResult(
                    action_id=action_id,
                    tool_name="",
                    status=ExecutionStatus.FAILED if (gap and gap.blocking) else ExecutionStatus.SUCCESS,
                    error_kind=ErrorKind.CAPABILITY_GAP,
                    error=gap.intended_action if gap else "capability gap",
                ))
                if gap and gap.blocking:
                    failed_ids.add(action_id)
                    if failure_boundary is None:
                        failure_boundary = action_id
                continue

            # SEMANTIC_INTENT: expand inline.
            if proposal.proposal_kind == ProposalKind.SEMANTIC_INTENT and proposal.semantic_intent:
                result = await self._expand_intent(proposal, stage_path, action_id, event_sink)
                results.append(result)
                if result.status == ExecutionStatus.FAILED:
                    failed_ids.add(action_id)
                    if failure_boundary is None:
                        failure_boundary = action_id
                continue

            # TOOL_CALL: validate then dispatch.
            if proposal.tool_name and not self._is_allowed(proposal.tool_name, proposal.agent):
                if event_sink:
                    await event_sink({
                        "type": "exec_step",
                        "action_id": action_id,
                        "label": tool_label,
                        "tool": proposal.tool_name,
                        "status": "failed",
                        "error_kind": "allowlist_violation",
                    })
                results.append(ExecutionResult(
                    action_id=action_id,
                    tool_name=proposal.tool_name,
                    status=ExecutionStatus.FAILED,
                    error_kind=ErrorKind.ALLOWLIST_VIOLATION,
                    error=f"Tool {proposal.tool_name!r} not in allowlist for agent {proposal.agent!r}",
                ))
                failed_ids.add(action_id)
                if failure_boundary is None:
                    failure_boundary = action_id
                continue

            if not proposal.tool_name:
                results.append(ExecutionResult(
                    action_id=action_id,
                    tool_name="",
                    status=ExecutionStatus.FAILED,
                    error_kind=ErrorKind.VALIDATION_ERROR,
                    error="TOOL_CALL proposal has no tool_name",
                ))
                failed_ids.add(action_id)
                continue

            if event_sink:
                await event_sink({
                    "type": "exec_step",
                    "action_id": action_id,
                    "label": tool_label,
                    "tool": proposal.tool_name,
                    "status": "running",
                })

            try:
                raw = await self._dispatch(proposal.tool_name, proposal.arguments)
                parsed = _parse_result(raw)
                if event_sink:
                    await event_sink({
                        "type": "exec_step",
                        "action_id": action_id,
                        "label": tool_label,
                        "tool": proposal.tool_name,
                        "status": "success",
                    })
                results.append(ExecutionResult(
                    action_id=action_id,
                    tool_name=proposal.tool_name,
                    status=ExecutionStatus.SUCCESS,
                    result=parsed,
                ))
            except Exception as exc:
                LOGGER.warning("[%s] Bridge error: %s", action_id, exc)
                if event_sink:
                    await event_sink({
                        "type": "exec_step",
                        "action_id": action_id,
                        "label": tool_label,
                        "tool": proposal.tool_name,
                        "status": "failed",
                        "error_kind": "bridge_error",
                        "error": str(exc),
                    })
                results.append(ExecutionResult(
                    action_id=action_id,
                    tool_name=proposal.tool_name,
                    status=ExecutionStatus.FAILED,
                    error_kind=ErrorKind.BRIDGE_ERROR,
                    error=str(exc),
                ))
                failed_ids.add(action_id)
                if failure_boundary is None:
                    failure_boundary = action_id

        succeeded = sum(1 for r in results if r.status == ExecutionStatus.SUCCESS)
        failed = sum(1 for r in results if r.status == ExecutionStatus.FAILED)
        skipped = sum(1 for r in results if r.status == ExecutionStatus.SKIPPED)

        if event_sink:
            await event_sink({
                "type": "exec_done",
                "agent": agent,
                "succeeded": succeeded,
                "failed": failed,
                "skipped": skipped,
            })

        return ExecutionSummary(
            agent=agent,
            total=len(results),
            succeeded=succeeded,
            failed=failed,
            skipped=skipped,
            failure_boundary=failure_boundary,
            results=results,
        )

    async def _expand_intent(
        self,
        proposal: ActionProposal,
        stage_path: str,
        action_id: str,
        event_sink: EventSink | None,
    ) -> ExecutionResult:
        intent = proposal.semantic_intent
        assert intent is not None

        if event_sink:
            await event_sink({
                "type": "exec_step",
                "action_id": action_id,
                "label": proposal.label or intent.intent_type.value,
                "tool": f"[intent:{intent.intent_type.value}]",
                "status": "expanding",
            })

        try:
            if intent.intent_type == SemanticIntentType.CAMERA_PLACEMENT:
                result = await self._expand_camera_placement(intent.payload, stage_path, action_id, event_sink)
            elif intent.intent_type == SemanticIntentType.FACE_TARGET:
                result = await self._expand_face_target(intent.payload, stage_path, action_id, event_sink)
            elif intent.intent_type == SemanticIntentType.ANIMATE_FACE_TARGET:
                result = await self._expand_animate_face_target(intent.payload, stage_path, action_id, event_sink)
            elif intent.intent_type == SemanticIntentType.LIGHT_PLACEMENT:
                result = await self._expand_light_placement(intent.payload, stage_path, action_id, event_sink)
            else:
                result = ExecutionResult(
                    action_id=action_id,
                    tool_name=intent.intent_type.value,
                    status=ExecutionStatus.FAILED,
                    error_kind=ErrorKind.CAPABILITY_GAP,
                    error=f"No expansion handler for {intent.intent_type.value}",
                )
        except Exception as exc:
            LOGGER.exception("Intent expansion failed %s: %s", action_id, exc)
            result = ExecutionResult(
                action_id=action_id,
                tool_name=intent.intent_type.value,
                status=ExecutionStatus.FAILED,
                error_kind=ErrorKind.BRIDGE_ERROR,
                error=str(exc),
            )

        return result

    async def _expand_camera_placement(
        self,
        payload: dict,
        stage_path: str,
        action_id: str,
        event_sink: EventSink | None,
    ) -> ExecutionResult:
        # Accept either a single subject_prim_id or a list of subject_prim_ids.
        # Compiler-side validation guarantees exactly one is set.
        if payload.get("subject_prim_ids"):
            subject_prims = [str(p) for p in payload["subject_prim_ids"]]
        else:
            subject_prims = [str(payload["subject_prim_id"])]

        # find_camera_placements: camera_offset_direction=None for frontal shots
        find_args: dict = {
            "stage_path": stage_path,
            "subject_prims": subject_prims,
        }
        if "camera_offset_direction" in payload and payload["camera_offset_direction"] is not None:
            find_args["camera_offset_direction"] = payload["camera_offset_direction"]
        if "distance_cm" in payload:
            find_args["distance_cm"] = payload["distance_cm"]

        # height_cm is a valid CAMERA_PLACEMENT payload key per the spec, but
        # querylib.find_camera_placements does not accept it. Height comes from
        # subject bounds plus min_ground_clearance_cm on that side. We apply the
        # override post-candidate against the chosen point's Z component below.
        height_cm = payload.get("height_cm")

        raw_placements = await self._dispatch("querylib.find_camera_placements", find_args)
        placements = _parse_result(raw_placements)
        if not isinstance(placements, dict):
            raise ValueError(f"Unexpected find_camera_placements response: {placements!r}")

        candidates = placements.get("candidates", [])
        chosen = next((c for c in candidates if not c.get("blocked")), None)
        if chosen is None:
            return ExecutionResult(
                action_id=action_id,
                tool_name="querylib.find_camera_placements",
                status=ExecutionStatus.FAILED,
                error_kind=ErrorKind.BRIDGE_ERROR,
                error="No unblocked camera placement candidates returned",
            )

        # add_camera: location as [x, y, z], rotation as {w, x, y, z}
        point = chosen["point"]
        lookat = chosen["lookat_quat"]
        location = _vec3_list(point)
        if height_cm is not None:
            # Override only the Z component; X/Y come from the chosen candidate
            # which already accounts for relation + distance.
            location[2] = float(height_cm)

        raw_add = await self._dispatch("primlib.add_camera", {
            "stage_path": stage_path,
            "location": location,
            "rotation": lookat,
        })
        add_result = _parse_result(raw_add)
        prim_path = (
            add_result.get("prim_path") or add_result.get("result")
            if isinstance(add_result, dict) else str(add_result)
        )

        # set_camera_intrinsics — bridge param names use horizontal/vertical_aperture_mm
        intrinsics_args: dict = {
            "stage_path": stage_path,
            "prim_path": prim_path,
        }
        if "focal_mm" in payload:
            intrinsics_args["focal_mm"] = payload["focal_mm"]
        if "f_stop" in payload:
            intrinsics_args["f_stop"] = payload["f_stop"]
        focus_prim = payload.get("focus_target_prim_id")
        focal_dist = chosen.get("focal_distance_cm")
        if focal_dist is not None:
            intrinsics_args["focus_distance_cm"] = focal_dist

        if len(intrinsics_args) > 2:  # beyond stage_path + prim_path
            await self._dispatch("primlib.set_camera_intrinsics", intrinsics_args)

        if event_sink:
            await event_sink({
                "type": "exec_step",
                "action_id": action_id,
                "label": "camera.create",
                "tool": "primlib.add_camera",
                "status": "success",
            })

        return ExecutionResult(
            action_id=action_id,
            tool_name="primlib.add_camera",
            status=ExecutionStatus.SUCCESS,
            result={"prim_path": prim_path, "chosen_candidate": chosen},
        )

    async def _expand_face_target(
        self,
        payload: dict,
        stage_path: str,
        action_id: str,
        event_sink: EventSink | None,
    ) -> ExecutionResult:
        source = payload["source_prim_id"]
        target = payload["target_prim_id"]
        preserve_up = bool(payload.get("preserve_up", True))

        raw = await self._dispatch("primlib.set_prim_lookat", {
            "stage_path": stage_path,
            "source_prim": source,
            "target_prim": target,
            "preserve_up": preserve_up,
        })
        parsed = _parse_result(raw)

        if event_sink:
            await event_sink({
                "type": "exec_step",
                "action_id": action_id,
                "label": "face_target",
                "tool": "primlib.set_prim_lookat",
                "status": "success",
            })

        return ExecutionResult(
            action_id=action_id,
            tool_name="primlib.set_prim_lookat",
            status=ExecutionStatus.SUCCESS,
            result=parsed,
        )

    async def _expand_light_placement(
        self,
        payload: dict,
        stage_path: str,
        action_id: str,
        event_sink: EventSink | None,
    ) -> ExecutionResult:
        subject_prim_id = payload["subject_prim_id"]
        bounds_raw = await self._dispatch("querylib.get_bounds_centroid", {
            "stage_path": stage_path,
            "prim_paths": [subject_prim_id],
        })
        bounds = _parse_result(bounds_raw)
        if not isinstance(bounds, dict) or bounds.get("centroid") is None:
            return ExecutionResult(
                action_id=action_id,
                tool_name="querylib.get_bounds_centroid",
                status=ExecutionStatus.FAILED,
                error_kind=ErrorKind.BRIDGE_ERROR,
                error=f"Could not resolve bounds for light subject {subject_prim_id!r}",
            )

        location = _light_location_from_relation(payload, bounds)
        light_type = _light_type_for_payload(payload)
        add_args: dict = {
            "stage_path": stage_path,
            "light_type": light_type,
            "location": location,
        }

        raw_add = await self._dispatch("primlib.add_light", add_args)
        add_result = _parse_result(raw_add)

        if event_sink:
            await event_sink({
                "type": "exec_step",
                "action_id": action_id,
                "label": f"light.create ({light_type})",
                "tool": "primlib.add_light",
                "status": "success",
            })

        return ExecutionResult(
            action_id=action_id,
            tool_name="primlib.add_light",
            status=ExecutionStatus.SUCCESS,
            result={
                "prim_path": add_result,
                "light_type": light_type,
                "location": location,
                "subject_prim_id": subject_prim_id,
                "light_role": payload.get("light_role"),
                "relation": payload.get("relation"),
            },
        )

    async def _expand_animate_face_target(
        self,
        payload: dict,
        stage_path: str,
        action_id: str,
        event_sink: EventSink | None,
    ) -> ExecutionResult:
        source = payload["source_prim_id"]
        target = payload["target_prim_id"]
        start_frame = int(payload["start_frame"])
        end_frame = int(payload["end_frame"])
        preserve_up = bool(payload.get("preserve_up", True))
        interpolation = payload.get("interpolation", "linear")
        args: dict = {
            "stage_path": stage_path,
            "source_prim": source,
            "target_prim": target,
            "start_frame": start_frame,
            "end_frame": end_frame,
            "preserve_up": preserve_up,
            "interpolation": interpolation,
        }
        raw = await self._dispatch("primlib.animate_prim_lookat", args)
        parsed = _parse_result(raw)

        if event_sink:
            await event_sink({
                "type": "exec_step",
                "action_id": action_id,
                "label": "animate_face_target",
                "tool": "primlib.animate_prim_lookat",
                "status": "success",
            })

        return ExecutionResult(
            action_id=action_id,
            tool_name="primlib.animate_prim_lookat",
            status=ExecutionStatus.SUCCESS,
            result=parsed,
        )


def _light_type_for_payload(payload: dict) -> str:
    raw = str(payload.get("light_type") or "").lower()
    role = str(payload.get("light_role") or "").lower()
    mood = str(payload.get("mood") or "").lower()
    if raw in {"rect", "rectangle", "area"}:
        return "Rect"
    if raw in {"disk", "disc"}:
        return "Disk"
    if raw in {"distant", "distance", "directional"}:
        return "Distance"
    if raw == "dome":
        return "Dome"
    if raw in {"sphere", "point", "spot"}:
        return "Sphere"
    if role in {"key", "fill"} or "soft" in mood:
        return "Rect"
    if role in {"rim", "back"}:
        return "Disk"
    return "Sphere"


def _light_location_from_relation(payload: dict, bounds: dict) -> list[float]:
    centroid = _vec3_list(bounds["centroid"])
    aabb = bounds.get("aggregate_aabb") or {}
    mn = _vec3_list(aabb.get("min", centroid))
    mx = _vec3_list(aabb.get("max", centroid))
    size = [max(1.0, mx[i] - mn[i]) for i in range(3)]
    distance = float(payload.get("distance_cm") or max(250.0, max(size[0], size[1]) * 1.5))
    height = float(payload.get("height_cm") or max(150.0, size[2] * 1.25))
    relation = str(payload.get("relation") or "front").lower()
    role = str(payload.get("light_role") or "").lower()

    direction_by_relation: dict[str, tuple[float, float]] = {
        "front": (0.0, -1.0),
        "behind": (0.0, 1.0),
        "back": (0.0, 1.0),
        "backlight": (0.0, 1.0),
        "profile_left": (-1.0, 0.0),
        "left": (-1.0, 0.0),
        "profile_right": (1.0, 0.0),
        "right": (1.0, 0.0),
        "side": (-1.0, 0.0),
        "three_quarter_front": (-0.707, -0.707),
        "front_left": (-0.707, -0.707),
        "front_right": (0.707, -0.707),
        "rim": (0.0, 1.0),
        "practical": (0.0, 0.0),
        "above": (0.0, 0.0),
    }
    dx, dy = direction_by_relation.get(relation, direction_by_relation["front"])
    if role == "fill" and relation == "front":
        dx = 0.707
        dy = -0.707
    elif role == "key" and relation == "front":
        dx = -0.707
        dy = -0.707
    elif role in {"rim", "back"}:
        dx = 0.0
        dy = 1.0

    return [
        centroid[0] + dx * distance,
        centroid[1] + dy * distance,
        max(mx[2] + 25.0, centroid[2] + height),
    ]
