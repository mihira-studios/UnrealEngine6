from __future__ import annotations

import asyncio
from datetime import datetime, timezone
from pathlib import Path

import pytest

from agents.episode_memory import EpisodeMemory, _extract_intent, _new_episode_id
from agents.episode_store import LocalEpisodeStore
from agents.schemas.episode_memory import (
    EncodedEpisode,
    EpisodeFeedback,
    EpisodeIntent,
    EpisodeQuery,
    EpisodeStatus,
    EpisodeTaskType,
    FeedbackLabel,
    FeedbackSource,
)
from agents.schemas.execution import ExecutionResult, ExecutionStatus, ExecutionSummary
from agents.schemas.planning import (
    ActionProposal,
    ProposalKind,
    SemanticIntent,
    SemanticIntentType,
)


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def _memory(tmp_path: Path) -> EpisodeMemory:
    store = LocalEpisodeStore(tmp_path)
    return EpisodeMemory(store=store)


def _proposal(kind: ProposalKind = ProposalKind.TOOL_CALL, **kwargs) -> ActionProposal:
    defaults = dict(agent="niepce", rationale="test")
    if kind == ProposalKind.TOOL_CALL:
        defaults["tool_name"] = "primlib.add_camera"
        defaults["arguments"] = {}
    elif kind == ProposalKind.SEMANTIC_INTENT:
        defaults["semantic_intent"] = SemanticIntent(
            intent_type=SemanticIntentType.CAMERA_PLACEMENT,
            payload={"subject_prim_id": "/Root/Hero"},
        )
    defaults.update(kwargs)
    return ActionProposal(proposal_kind=kind, **defaults)


def _summary(succeeded: int = 1, failed: int = 0) -> ExecutionSummary:
    results = []
    for i in range(succeeded):
        results.append(
            ExecutionResult(
                action_id=f"act_{i}",
                tool_name="primlib.add_camera",
                status=ExecutionStatus.SUCCESS,
                result="ok",
            )
        )
    for i in range(failed):
        results.append(
            ExecutionResult(
                action_id=f"act_fail_{i}",
                tool_name="primlib.add_camera",
                status=ExecutionStatus.FAILED,
                error="bridge error",
            )
        )
    total = succeeded + failed
    return ExecutionSummary(
        agent="niepce",
        total=total,
        succeeded=succeeded,
        failed=failed,
        skipped=0,
        results=results,
    )


# ---------------------------------------------------------------------------
# _new_episode_id
# ---------------------------------------------------------------------------

def test_episode_id_prefix():
    assert _new_episode_id().startswith("ep_")


def test_episode_id_unique():
    ids = {_new_episode_id() for _ in range(50)}
    assert len(ids) == 50


# ---------------------------------------------------------------------------
# _extract_intent
# ---------------------------------------------------------------------------

def test_extract_intent_from_semantic_proposal():
    p = _proposal(kind=ProposalKind.SEMANTIC_INTENT)
    intent = _extract_intent([p])
    assert EpisodeTaskType.CAMERA_PLACEMENT in intent.task_types
    assert "/Root/Hero" in intent.subject_refs


def test_extract_intent_deduplicates_task_types():
    p1 = _proposal(kind=ProposalKind.SEMANTIC_INTENT)
    p2 = _proposal(kind=ProposalKind.SEMANTIC_INTENT)
    intent = _extract_intent([p1, p2])
    assert intent.task_types.count(EpisodeTaskType.CAMERA_PLACEMENT) == 1


def test_extract_intent_empty_proposals_has_summary():
    intent = _extract_intent([])
    assert "no proposals" in intent.summary


# ---------------------------------------------------------------------------
# create_episode_shell
# ---------------------------------------------------------------------------

def test_create_shell_is_persisted(tmp_path):
    mem = _memory(tmp_path)
    ep = asyncio.run(mem.create_episode_shell(
        conversation_id="conv_1",
        stage_path="/Root/Stage",
        before_digest="abc123",
        compiled_plan=[_proposal()],
    ))
    loaded = mem._store.get(ep.episode_id)
    assert loaded is not None
    assert loaded.episode_id == ep.episode_id


def test_create_shell_status_is_open(tmp_path):
    mem = _memory(tmp_path)
    ep = asyncio.run(mem.create_episode_shell(
        conversation_id=None,
        stage_path="/Root/Stage",
        before_digest=None,
        compiled_plan=[],
    ))
    assert ep.status == EpisodeStatus.OPEN


def test_create_shell_empty_plan_gets_unknown_task(tmp_path):
    mem = _memory(tmp_path)
    ep = asyncio.run(mem.create_episode_shell(
        conversation_id=None,
        stage_path="/Root/Stage",
        before_digest=None,
        compiled_plan=[],
    ))
    assert EpisodeTaskType.UNKNOWN in ep.intent.task_types


def test_create_shell_no_raw_chat_stored(tmp_path):
    mem = _memory(tmp_path)
    ep = asyncio.run(mem.create_episode_shell(
        conversation_id="conv_1",
        stage_path="/Root/Stage",
        before_digest=None,
        compiled_plan=[_proposal()],
    ))
    data = ep.model_dump(mode="json")
    for field in ("intent", "retrieval_text"):
        assert "raw_chat" not in str(data[field])


def test_create_shell_stores_before_digest(tmp_path):
    mem = _memory(tmp_path)
    ep = asyncio.run(mem.create_episode_shell(
        conversation_id=None,
        stage_path="/Root/Stage",
        before_digest="deadbeef",
        compiled_plan=[],
    ))
    assert ep.before_digest == "deadbeef"


# ---------------------------------------------------------------------------
# record_execution
# ---------------------------------------------------------------------------

def test_record_execution_sets_recorded(tmp_path):
    mem = _memory(tmp_path)
    ep = asyncio.run(mem.create_episode_shell(None, "/Root/Stage", None, []))
    updated = asyncio.run(mem.record_execution(ep.episode_id, _summary(), "digest_after"))
    assert updated.status == EpisodeStatus.RECORDED


def test_record_execution_links_after_digest(tmp_path):
    mem = _memory(tmp_path)
    ep = asyncio.run(mem.create_episode_shell(None, "/Root/Stage", None, []))
    updated = asyncio.run(mem.record_execution(ep.episode_id, _summary(), "d_after"))
    assert updated.after_digest == "d_after"


def test_record_execution_stores_action_summaries(tmp_path):
    mem = _memory(tmp_path)
    ep = asyncio.run(mem.create_episode_shell(None, "/Root/Stage", None, []))
    updated = asyncio.run(mem.record_execution(ep.episode_id, _summary(succeeded=2, failed=1), None))
    assert len(updated.actions) == 3


def test_record_execution_missing_episode_raises(tmp_path):
    mem = _memory(tmp_path)
    with pytest.raises(KeyError):
        asyncio.run(mem.record_execution("ep_no_exist", _summary(), None))


# ---------------------------------------------------------------------------
# record_feedback
# ---------------------------------------------------------------------------

def test_record_feedback_sets_closed(tmp_path):
    mem = _memory(tmp_path)
    ep = asyncio.run(mem.create_episode_shell(None, "/Root/Stage", None, []))
    asyncio.run(mem.record_execution(ep.episode_id, _summary(), None))
    fb = EpisodeFeedback(label=FeedbackLabel.ACCEPTED, source=FeedbackSource.EXPLICIT, confidence=1.0)
    updated = asyncio.run(mem.record_feedback(ep.episode_id, fb))
    assert updated.status == EpisodeStatus.CLOSED
    assert updated.feedback.label == FeedbackLabel.ACCEPTED


def test_record_feedback_missing_episode_raises(tmp_path):
    mem = _memory(tmp_path)
    fb = EpisodeFeedback(label=FeedbackLabel.REJECTED, source=FeedbackSource.EXPLICIT)
    with pytest.raises(KeyError):
        asyncio.run(mem.record_feedback("ep_no_exist", fb))


# ---------------------------------------------------------------------------
# Status transitions
# ---------------------------------------------------------------------------

def test_open_to_recorded_to_closed(tmp_path):
    mem = _memory(tmp_path)
    ep = asyncio.run(mem.create_episode_shell(None, "/Root/Stage", None, [_proposal()]))
    assert ep.status == EpisodeStatus.OPEN

    ep = asyncio.run(mem.record_execution(ep.episode_id, _summary(), None))
    assert ep.status == EpisodeStatus.RECORDED

    fb = EpisodeFeedback(label=FeedbackLabel.ACCEPTED, source=FeedbackSource.EXPLICIT, confidence=1.0)
    ep = asyncio.run(mem.record_feedback(ep.episode_id, fb))
    assert ep.status == EpisodeStatus.CLOSED


# ---------------------------------------------------------------------------
# query (structural)
# ---------------------------------------------------------------------------

def test_query_default_excludes_open(tmp_path):
    mem = _memory(tmp_path)
    ep = asyncio.run(mem.create_episode_shell(None, "/Root/Stage", None, []))
    # status = OPEN, default query excludes OPEN
    resp = asyncio.run(mem.query(EpisodeQuery(stage_path="/Root/Stage")))
    ids = {h.episode.episode_id for h in resp.hits}
    assert ep.episode_id not in ids


def test_query_recorded_in_default_results(tmp_path):
    mem = _memory(tmp_path)
    ep = asyncio.run(mem.create_episode_shell(None, "/Root/Stage", None, []))
    asyncio.run(mem.record_execution(ep.episode_id, _summary(), None))
    resp = asyncio.run(mem.query(EpisodeQuery(stage_path="/Root/Stage")))
    ids = {h.episode.episode_id for h in resp.hits}
    assert ep.episode_id in ids


def test_query_structural_hit_has_no_score(tmp_path):
    mem = _memory(tmp_path)
    ep = asyncio.run(mem.create_episode_shell(None, "/Root/Stage", None, []))
    asyncio.run(mem.record_execution(ep.episode_id, _summary(), None))
    resp = asyncio.run(mem.query(EpisodeQuery(stage_path="/Root/Stage")))
    assert all(h.score is None for h in resp.hits)
    assert all(h.matched_field is None for h in resp.hits)


def test_query_filters_by_task_type(tmp_path):
    mem = _memory(tmp_path)

    ep_cam = asyncio.run(mem.create_episode_shell(None, "/Root/Stage", None, [
        _proposal(kind=ProposalKind.SEMANTIC_INTENT)
    ]))
    asyncio.run(mem.record_execution(ep_cam.episode_id, _summary(), None))

    ep_other = asyncio.run(mem.create_episode_shell(None, "/Root/Stage", None, []))
    asyncio.run(mem.record_execution(ep_other.episode_id, _summary(), None))

    resp = asyncio.run(mem.query(EpisodeQuery(
        stage_path="/Root/Stage",
        task_types=[EpisodeTaskType.CAMERA_PLACEMENT],
    )))
    ids = {h.episode.episode_id for h in resp.hits}
    assert ep_cam.episode_id in ids
    assert ep_other.episode_id not in ids


def test_query_respects_limit(tmp_path):
    mem = _memory(tmp_path)
    for _ in range(5):
        ep = asyncio.run(mem.create_episode_shell(None, "/Root/Stage", None, []))
        asyncio.run(mem.record_execution(ep.episode_id, _summary(), None))
    resp = asyncio.run(mem.query(EpisodeQuery(stage_path="/Root/Stage", limit=3)))
    assert len(resp.hits) <= 3


def test_query_reason_is_structural(tmp_path):
    mem = _memory(tmp_path)
    ep = asyncio.run(mem.create_episode_shell(None, "/Root/Stage", None, []))
    asyncio.run(mem.record_execution(ep.episode_id, _summary(), None))
    resp = asyncio.run(mem.query(EpisodeQuery(stage_path="/Root/Stage")))
    assert all("mode=structural" in h.reason for h in resp.hits)
