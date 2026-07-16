"""
DuniaRunner — scene compositor.

Flow:
1. LLM call with structured output → DuniaDecomposition (decides sub-agent routing).
2. Resolve scene context (prim names → summaries) via SceneContext.
3. Call NiepceRunner / OllieRunner for specialist intents.
4. Build Dunia's own FACE_TARGET proposals directly.
5. PlanCompiler merges all plans, assigns action_ids.
6. DeterministicExecutor runs the compiled plan.
7. Return (ExecutionSummary, text_response).
"""

from __future__ import annotations

import logging
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Awaitable, Callable

from langchain_core.messages import HumanMessage
from pydantic import BaseModel, Field

from agents.compiler import PlanCompiler
from agents.prompt_cache import cached_system
from agents.executor import DeterministicExecutor
from agents.lumiere import LumiereRunner
from agents.niepce import NiepceRunner
from agents.ollie import OllieRunner
from agents.scene_context import SceneContext
from agents.schemas.config import AgentAllowlist
from agents.schemas.execution import ExecutionSummary
from agents.schemas.planning import (
    ActionProposal,
    AgentPlan,
    CapabilityGap,
    ProposalKind,
    SemanticIntent,
    SemanticIntentType,
)

LOGGER = logging.getLogger("theatre.agents.dunia")

_PROMPTS_DIR = Path(__file__).resolve().parent / "system_prompts"

DispatchFn = Callable[[str, dict[str, Any]], Awaitable[str]]
EventSink = Callable[[dict[str, Any]], Awaitable[None]]
BeforeExecuteHook = Callable[[list[ActionProposal], str | None], Awaitable[str | None]]
AfterExecuteHook = Callable[[str | None, ExecutionSummary, str | None], Awaitable[None]]


@dataclass
class DuniaResult:
    summary: ExecutionSummary
    compiled_proposals: list[ActionProposal]
    stage_path: str | None
    text: str


# ---------------------------------------------------------------------------
# Dunia's internal decomposition schema (not exposed to the user)
# ---------------------------------------------------------------------------

class CameraTask(BaseModel):
    subject_name: str
    brief: str


class FaceTargetTask(BaseModel):
    source_name: str
    target_name: str
    preserve_up: bool = True


class AnimationTask(BaseModel):
    source_name: str
    target_name: str
    duration_seconds: float | None = None
    start_frame: int | None = None
    end_frame: int | None = None
    take_name: str | None = None
    interpolation: str = "linear"


class LightingTask(BaseModel):
    brief: str
    subject_name: str | None = None


class QueryTask(BaseModel):
    """A read-only USD query Dunia wants the executor to dispatch directly.

    Dunia owns all USD reads, queries, and inventories. Each QueryTask
    becomes one TOOL_CALL ActionProposal with agent="dunia", validated
    against Dunia's allowlist (`querylib.*`) and dispatched to the bridge.
    """
    tool_name: str                       # qualified, e.g. "querylib.list_prims"
    arguments: dict[str, Any] = Field(default_factory=dict)
    rationale: str = ""


class DuniaDecomposition(BaseModel):
    stage_path: str | None = None
    camera_tasks: list[CameraTask] = Field(default_factory=list)
    face_target_tasks: list[FaceTargetTask] = Field(default_factory=list)
    animation_tasks: list[AnimationTask] = Field(default_factory=list)
    lighting_tasks: list[LightingTask] = Field(default_factory=list)
    query_tasks: list[QueryTask] = Field(default_factory=list)
    notes: str = ""
    confidence: float = Field(default=1.0, ge=0.0, le=1.0)


# ---------------------------------------------------------------------------
# DuniaRunner
# ---------------------------------------------------------------------------

class DuniaRunner:
    def __init__(
        self,
        allowlist: AgentAllowlist,
        llm: Any,
        dispatch: DispatchFn,
        niepce: NiepceRunner,
        ollie: OllieRunner,
        scene_context: SceneContext,
        lumiere: LumiereRunner | None = None,
        system_prompt: str | None = None,
        invoke_config: dict | None = None,
    ) -> None:
        self._allowlist = allowlist
        self._system_prompt = system_prompt or (_PROMPTS_DIR / "dunia.md").read_text(encoding="utf-8")
        self._llm_decompose = llm.with_structured_output(DuniaDecomposition)
        self._invoke_config = invoke_config or {}
        self._dispatch = dispatch
        self._niepce = niepce
        self._ollie = ollie
        self._lumiere = lumiere
        self._scene_ctx = scene_context
        allowed_by_agent = {
            allowlist.name: allowlist.allow,
            getattr(niepce, "_allowlist").name: getattr(niepce, "_allowlist").allow,
            getattr(ollie, "_allowlist").name: getattr(ollie, "_allowlist").allow,
        }
        if lumiere is not None:
            allowed_by_agent[getattr(lumiere, "_allowlist").name] = getattr(lumiere, "_allowlist").allow
        self._executor = DeterministicExecutor(
            dispatch=dispatch,
            allowed_tools=allowlist.allow,
            allowed_tools_by_agent=allowed_by_agent,
        )

    async def get_stage_path(self) -> str | None:
        """Lightweight stage-path lookup exposed for Jeeves. No LLM call."""
        try:
            return await self._scene_ctx.get_stage_path()
        except Exception:
            LOGGER.warning("[dunia] get_stage_path failed", exc_info=True)
            return None

    async def run(
        self,
        task: str,
        event_sink: EventSink | None = None,
        before_execute: BeforeExecuteHook | None = None,
        after_execute: AfterExecuteHook | None = None,
    ) -> DuniaResult:
        """Decompose, plan, compile, and execute the task. Returns (summary, text)."""
        LOGGER.info("[dunia] task: %s", task[:120])

        # Step 1: Decompose the task via LLM structured output.
        decomp = await self._decompose(task)
        stage_path = decomp.stage_path or await self._scene_ctx.get_stage_path()

        if event_sink:
            await event_sink({"type": "plan", "agent": "dunia", "stage_path": stage_path})

        all_plans: list[AgentPlan] = []

        # Step 2: Camera tasks → Niepce.
        for ct in decomp.camera_tasks:
            subjects = await self._scene_ctx.resolve_subjects(ct.subject_name)
            if not subjects:
                gap_prop = ActionProposal(
                    agent="dunia",
                    proposal_kind=ProposalKind.CAPABILITY_GAP,
                    rationale=(
                        f"Could not resolve subject {ct.subject_name!r} to any prim "
                        f"in the current stage memory."
                    ),
                    capability_gap=CapabilityGap(
                        intended_action=f"Frame {ct.subject_name}",
                        why_existing_tools_insufficient=(
                            f"No prim or group matched {ct.subject_name!r} via "
                            f"SceneContext.resolve_subjects (direct lookup, "
                            f"normalized lookup, and SceneMemory BY_NAME asset "
                            f"search all returned empty)."
                        ),
                        suggested_signature=(
                            "Provide an exact SdfPath, a parent group prim path, "
                            "or a unique subject name that exists in the stage."
                        ),
                        blocking=True,
                    ),
                )
                all_plans.append(AgentPlan(
                    agent="dunia",
                    goal=f"camera: {ct.subject_name}",
                    proposals=[gap_prop],
                ))
                continue

            primary = subjects[0]
            prim_ids = [s.prim_id for s in subjects]
            context_blob = _format_subjects_context(subjects)
            id_clause = (
                f"Subject prim IDs (resolved): {prim_ids}\n"
                f"Use these EXACT prim IDs — do not paraphrase, group, or rename. "
                f"Set `subject_prim_ids` (list) in the CAMERA_PLACEMENT payload."
                if len(subjects) > 1
                else f"Subject prim ID (resolved): {primary.prim_id}\n"
                     f"Use this EXACT prim ID. Set `subject_prim_id` in the payload."
            )
            niepce_brief = (
                f"Stage: {stage_path}\n"
                f"Task: {ct.brief}\n"
                f"{id_clause}\n"
                f"Subject context:\n{context_blob}\n"
                "Return a CAMERA_PLACEMENT AgentPlan."
            )
            if event_sink:
                await event_sink({"type": "plan", "agent": "niepce", "proposals": 1})
            niepce_plan = await self._niepce.run(niepce_brief)
            all_plans.append(niepce_plan)

        # Step 3: Face-target tasks → Dunia direct FACE_TARGET proposals.
        for ft in decomp.face_target_tasks:
            source_prim = await self._scene_ctx.resolve_prim(ft.source_name)
            target_prim = await self._scene_ctx.resolve_prim(ft.target_name)
            if source_prim is None or target_prim is None:
                gap_prop = ActionProposal(
                    agent="dunia",
                    proposal_kind=ProposalKind.CAPABILITY_GAP,
                    rationale=f"Could not resolve prims: source={ft.source_name}, target={ft.target_name}",
                    capability_gap=CapabilityGap(
                        intended_action=f"Make {ft.source_name} face {ft.target_name}",
                        why_existing_tools_insufficient="Prim name resolution failed",
                        suggested_signature="Provide exact SdfPath for source and target",
                        blocking=True,
                    ),
                )
                all_plans.append(AgentPlan(
                    agent="dunia", goal=f"face_target: {ft.source_name}→{ft.target_name}",
                    proposals=[gap_prop],
                ))
            else:
                ft_prop = ActionProposal(
                    agent="dunia",
                    proposal_kind=ProposalKind.SEMANTIC_INTENT,
                    label="face_target",
                    rationale=f"{ft.source_name} faces {ft.target_name}",
                    semantic_intent=SemanticIntent(
                        intent_type=SemanticIntentType.FACE_TARGET,
                        payload={
                            "source_prim_id": source_prim.prim_id,
                            "target_prim_id": target_prim.prim_id,
                            "preserve_up": ft.preserve_up,
                        },
                    ),
                )
                all_plans.append(AgentPlan(
                    agent="dunia",
                    goal=f"face_target: {ft.source_name}→{ft.target_name}",
                    proposals=[ft_prop],
                ))

        # Step 4: Animation tasks → Ollie.
        for at in decomp.animation_tasks:
            source_prim = await self._scene_ctx.resolve_prim(at.source_name)
            target_prim = await self._scene_ctx.resolve_prim(at.target_name)
            anim_ctx = await self._scene_ctx.get_animation_context()
            fps = anim_ctx.fps if anim_ctx else 24.0
            start = at.start_frame if at.start_frame is not None else (anim_ctx.start_frame if anim_ctx else 0)
            if at.end_frame is not None:
                end = at.end_frame
            elif at.duration_seconds is not None:
                end = start + int(at.duration_seconds * fps)
            else:
                end = start + int(2.0 * fps)

            source_id = source_prim.prim_id if source_prim else at.source_name
            target_id = target_prim.prim_id if target_prim else at.target_name
            ollie_brief = (
                f"Stage: {stage_path}\n"
                f"Source prim: {source_id} (name: {at.source_name})\n"
                f"Target prim: {target_id} (name: {at.target_name})\n"
                f"Animation: face target from frame {start} to {end} @ {fps}fps\n"
                f"Interpolation: {at.interpolation}\n"
                f"Take name: {at.take_name or 'face_target_take'}\n"
                "Return an ANIMATE_FACE_TARGET AgentPlan."
            )
            if event_sink:
                await event_sink({"type": "plan", "agent": "ollie", "proposals": 1})
            ollie_plan = await self._ollie.run(ollie_brief)
            all_plans.append(ollie_plan)

        # Step 4b: Lighting tasks → Lumiere (if available).
        for lt in decomp.lighting_tasks:
            subject_id: str | None = None
            if lt.subject_name:
                prim = await self._scene_ctx.resolve_prim(lt.subject_name)
                subject_id = prim.prim_id if prim else lt.subject_name
            if self._lumiere is None:
                gap_prop = ActionProposal(
                    agent="dunia",
                    proposal_kind=ProposalKind.CAPABILITY_GAP,
                    rationale="Lumiere (lighting specialist) is not wired in",
                    capability_gap=CapabilityGap(
                        intended_action=lt.brief,
                        why_existing_tools_insufficient="Lumiere agent not configured",
                        suggested_signature="Wire LumiereRunner into DuniaRunner",
                        blocking=False,
                    ),
                )
                all_plans.append(AgentPlan(agent="dunia", goal=f"lighting: {lt.brief[:60]}", proposals=[gap_prop]))
            else:
                lumiere_brief = (
                    f"Stage: {stage_path}\n"
                    f"Task: {lt.brief}\n"
                    + (f"Subject prim: {subject_id}\n" if subject_id else "")
                    + "Return a LIGHT_PLACEMENT AgentPlan."
                )
                if event_sink:
                    await event_sink({"type": "plan", "agent": "lumiere", "proposals": 1})
                lumiere_plan = await self._lumiere.run(lumiere_brief)
                all_plans.append(lumiere_plan)

        # Step 4c: Read queries → direct TOOL_CALL proposals owned by Dunia.
        if decomp.query_tasks:
            query_proposals: list[ActionProposal] = []
            for qt in decomp.query_tasks:
                if not qt.tool_name:
                    continue
                query_proposals.append(ActionProposal(
                    agent="dunia",
                    proposal_kind=ProposalKind.TOOL_CALL,
                    label=qt.tool_name.rsplit(".", 1)[-1],
                    tool_name=qt.tool_name,
                    arguments=dict(qt.arguments),
                    rationale=qt.rationale or f"USD read via {qt.tool_name}",
                ))
            if query_proposals:
                if event_sink:
                    await event_sink({
                        "type": "plan", "agent": "dunia",
                        "proposals": len(query_proposals),
                    })
                all_plans.append(AgentPlan(
                    agent="dunia",
                    goal="read/query/inventory ops",
                    proposals=query_proposals,
                ))

        # Fallback: nothing to do.
        if not all_plans:
            summary = ExecutionSummary(agent="dunia", total=0, succeeded=0, failed=0, skipped=0)
            episode_id = await before_execute([], stage_path) if before_execute else None
            if after_execute:
                await after_execute(episode_id, summary, stage_path)
            return DuniaResult(
                summary=summary,
                compiled_proposals=[],
                stage_path=stage_path,
                text=decomp.notes or "No actionable tasks found in the request.",
            )

        # Step 5: Compile all plans.
        compiler = PlanCompiler()
        compiled_proposals = compiler.compile(all_plans)
        episode_id = await before_execute(compiled_proposals, stage_path) if before_execute else None

        # Step 6: Execute.
        summary = await self._executor.run(
            proposals=compiled_proposals,
            agent="dunia",
            stage_path=stage_path,
            event_sink=event_sink,
        )
        if after_execute:
            await after_execute(episode_id, summary, stage_path)

        # Step 7: Build response text.
        text = _summarize(summary, decomp.notes)
        return DuniaResult(
            summary=summary,
            compiled_proposals=compiled_proposals,
            stage_path=stage_path,
            text=text,
        )

    async def _decompose(self, task: str) -> DuniaDecomposition:
        messages = [
            cached_system(self._system_prompt),
            HumanMessage(content=(
                f"{task}\n\n"
                "Return a DuniaDecomposition JSON identifying camera_tasks, face_target_tasks, "
                "animation_tasks. Use the prim names as given by the user — the runner resolves them."
            )),
        ]
        decomp: DuniaDecomposition = await self._llm_decompose.ainvoke(messages, config=self._invoke_config)
        LOGGER.info(
            "[dunia] decomp: %d camera, %d face, %d anim, %d lighting tasks",
            len(decomp.camera_tasks), len(decomp.face_target_tasks),
            len(decomp.animation_tasks), len(decomp.lighting_tasks),
        )
        return decomp


def _format_prim_context(prim, fallback_id: str) -> str:
    if prim is None:
        return f"prim_id={fallback_id} (unresolved)"
    parts = [f"prim_id={prim.prim_id}", f"name={prim.name}", f"type={prim.prim_type}"]
    if prim.centroid_ue:
        c = prim.centroid_ue
        parts.append(f"centroid=({c.x:.1f}, {c.y:.1f}, {c.z:.1f}) cm")
    if prim.forward_ue:
        f = prim.forward_ue
        parts.append(f"forward=({f.x:.3f}, {f.y:.3f}, {f.z:.3f})")
    return "\n".join(parts)


def _format_subjects_context(subjects: list) -> str:
    if not subjects:
        return "(no subjects resolved)"
    lines: list[str] = []
    for s in subjects:
        bits = [f"  - prim_id={s.prim_id}", f"name={s.name}", f"type={s.prim_type}"]
        if s.centroid_ue:
            c = s.centroid_ue
            bits.append(f"centroid=({c.x:.1f}, {c.y:.1f}, {c.z:.1f}) cm")
        if s.forward_ue:
            f = s.forward_ue
            bits.append(f"forward=({f.x:.3f}, {f.y:.3f}, {f.z:.3f})")
        lines.append(" | ".join(bits))
    return "\n".join(lines)


# Max chars per inlined read result in the Dunia → Jeeves summary text.
# Sized to fit list_prims/find_prims_by_name/get_distance_between output
# verbatim while truncating get_scene_snapshot dumps.
_READ_RESULT_CHAR_CAP = 1500


def _clip_read_result(result: Any) -> str:
    s = result if isinstance(result, str) else str(result)
    if len(s) <= _READ_RESULT_CHAR_CAP:
        return s
    elided = len(s) - _READ_RESULT_CHAR_CAP
    return f"{s[:_READ_RESULT_CHAR_CAP]} …<elided {elided} chars; call the tool again if you need the rest>"


def _summarize(summary: ExecutionSummary, notes: str) -> str:
    lines = [
        f"Executed {summary.total} actions: "
        f"{summary.succeeded} succeeded, {summary.failed} failed, {summary.skipped} skipped."
    ]
    if summary.failure_boundary:
        lines.append(f"First failure at action {summary.failure_boundary}.")
    gaps = [
        r.error for r in summary.results
        if r.error_kind and r.error_kind.value == "capability_gap"
    ]
    if gaps:
        lines.append("Capability gaps: " + "; ".join(gaps[:3]))

    # Surface read results so callers (Jeeves) actually see what Dunia read.
    # Heuristic: anything in the querylib namespace is a read whose result
    # the user cares about.
    #
    # Large results (notably get_scene_snapshot, which can be tens of KB of
    # USD JSON) are capped before being inlined. Otherwise the full blob
    # rides Jeeves's transcript on every subsequent turn and dominates
    # input-token cost. The full result is still kept in r.result for any
    # downstream consumer that wants it; only the prompt-facing string is
    # truncated.
    read_lines: list[str] = []
    for r in summary.results:
        if (
            r.tool_name
            and r.tool_name.startswith("querylib.")
            and r.status.value == "success"
            and r.result is not None
        ):
            read_lines.append(f"{r.tool_name}: {_clip_read_result(r.result)}")
    if read_lines:
        lines.append("Reads:\n" + "\n".join(read_lines))

    if notes:
        lines.append(f"Notes: {notes}")
    return " ".join(lines)
