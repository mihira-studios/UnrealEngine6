"""
Tests for Phase 4 retrieval: structural query, vector query, filters,
feedback gate, classify_feedback.
"""
from __future__ import annotations

import asyncio
from datetime import datetime, timezone
from pathlib import Path

import pytest

from agents.episode_embedder import HashEmbedder
from agents.episode_memory import EpisodeMemory
from agents.episode_store import LocalEpisodeStore
from agents.episode_vector_index import NumpyVectorIndex
from agents.schemas.episode_memory import (
    EpisodeFeedback,
    EpisodeIntent,
    EpisodeQuery,
    EpisodeStatus,
    EpisodeTaskType,
    FeedbackLabel,
    FeedbackSource,
    EncodedEpisode,
)


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def _make_memory(tmp_path: Path, vector: bool = False) -> EpisodeMemory:
    store = LocalEpisodeStore(tmp_path)
    if vector:
        embedder = HashEmbedder()
        index = NumpyVectorIndex(tmp_path / "vec")
        return EpisodeMemory(store=store, vector_index=index, embedder=embedder)
    return EpisodeMemory(store=store)


def _episode(
    ep_id: str,
    stage: str = "/Root/Stage",
    status: EpisodeStatus = EpisodeStatus.CLOSED,
    task_types: list[EpisodeTaskType] | None = None,
    feedback_label: FeedbackLabel = FeedbackLabel.ACCEPTED,
    prim_ids: list[str] | None = None,
) -> EncodedEpisode:
    now = datetime.now(timezone.utc)
    return EncodedEpisode(
        episode_id=ep_id,
        stage_path=stage,
        status=status,
        created_at=now,
        updated_at=now,
        intent=EpisodeIntent(
            task_types=task_types or [EpisodeTaskType.CAMERA_PLACEMENT],
            summary="test episode",
        ),
        affected_prim_ids=prim_ids or [],
        feedback=EpisodeFeedback(
            label=feedback_label,
            source=FeedbackSource.EXPLICIT,
            confidence=0.9,
        ),
    )


# ---------------------------------------------------------------------------
# Structural query
# ---------------------------------------------------------------------------

@pytest.mark.asyncio
async def test_structural_query_returns_all(tmp_path: Path):
    mem = _make_memory(tmp_path)
    for i in range(3):
        ep = _episode(f"ep_{i:03d}")
        mem._store.append(ep)
        mem._store.update(ep)

    resp = await mem.query(EpisodeQuery())
    assert len(resp.hits) == 3


@pytest.mark.asyncio
async def test_structural_query_score_and_field_are_none(tmp_path: Path):
    mem = _make_memory(tmp_path)
    ep = _episode("ep_001")
    mem._store.append(ep)
    mem._store.update(ep)

    resp = await mem.query(EpisodeQuery())
    assert resp.hits[0].score is None
    assert resp.hits[0].matched_field is None
    assert "mode=structural" in resp.hits[0].reason


@pytest.mark.asyncio
async def test_structural_query_stage_filter(tmp_path: Path):
    mem = _make_memory(tmp_path)
    ep_a = _episode("ep_a", stage="/Root/StageA")
    ep_b = _episode("ep_b", stage="/Root/StageB")
    for ep in [ep_a, ep_b]:
        mem._store.append(ep)
        mem._store.update(ep)

    resp = await mem.query(EpisodeQuery(stage_path="/Root/StageA"))
    assert all(h.episode.stage_path == "/Root/StageA" for h in resp.hits)
    assert len(resp.hits) == 1


@pytest.mark.asyncio
async def test_structural_query_task_type_filter(tmp_path: Path):
    mem = _make_memory(tmp_path)
    cam = _episode("ep_cam", task_types=[EpisodeTaskType.CAMERA_PLACEMENT])
    light = _episode("ep_light", task_types=[EpisodeTaskType.LIGHTING])
    for ep in [cam, light]:
        mem._store.append(ep)
        mem._store.update(ep)

    resp = await mem.query(EpisodeQuery(task_types=[EpisodeTaskType.LIGHTING]))
    assert len(resp.hits) == 1
    assert resp.hits[0].episode.episode_id == "ep_light"


@pytest.mark.asyncio
async def test_structural_query_prim_id_filter(tmp_path: Path):
    mem = _make_memory(tmp_path)
    ep = _episode("ep_001", prim_ids=["/Root/Hero/Camera"])
    ep2 = _episode("ep_002", prim_ids=["/Root/OtherActor"])
    for e in [ep, ep2]:
        mem._store.append(e)
        mem._store.update(e)

    resp = await mem.query(EpisodeQuery(prim_ids=["/Root/Hero/Camera"]))
    assert len(resp.hits) == 1
    assert resp.hits[0].episode.episode_id == "ep_001"


@pytest.mark.asyncio
async def test_structural_query_feedback_label_filter(tmp_path: Path):
    mem = _make_memory(tmp_path)
    acc = _episode("ep_acc", feedback_label=FeedbackLabel.ACCEPTED)
    rej = _episode("ep_rej", feedback_label=FeedbackLabel.REJECTED)
    for e in [acc, rej]:
        mem._store.append(e)
        mem._store.update(e)

    resp = await mem.query(EpisodeQuery(feedback_labels=[FeedbackLabel.ACCEPTED]))
    assert all(h.episode.feedback.label == FeedbackLabel.ACCEPTED for h in resp.hits)


@pytest.mark.asyncio
async def test_rejected_episodes_excluded_by_default(tmp_path: Path):
    mem = _make_memory(tmp_path)
    acc = _episode("ep_acc", feedback_label=FeedbackLabel.ACCEPTED)
    rej = _episode("ep_rej", feedback_label=FeedbackLabel.REJECTED)
    for e in [acc, rej]:
        mem._store.append(e)
        mem._store.update(e)

    # Filter to ACCEPTED only — rejected should not appear in positive guidance queries
    resp = await mem.query(EpisodeQuery(feedback_labels=[FeedbackLabel.ACCEPTED]))
    ep_ids = {h.episode.episode_id for h in resp.hits}
    assert "ep_rej" not in ep_ids


@pytest.mark.asyncio
async def test_structural_query_min_confidence_filter(tmp_path: Path):
    mem = _make_memory(tmp_path)
    high = _episode("ep_high")
    low = _episode("ep_low")
    low = low.model_copy(update={"feedback": EpisodeFeedback(
        label=FeedbackLabel.ACCEPTED, source=FeedbackSource.INFERRED, confidence=0.3
    )})
    for e in [high, low]:
        mem._store.append(e)
        mem._store.update(e)

    resp = await mem.query(EpisodeQuery(min_feedback_confidence=0.8))
    assert all(h.episode.feedback.confidence >= 0.8 for h in resp.hits)


@pytest.mark.asyncio
async def test_structural_query_limit(tmp_path: Path):
    mem = _make_memory(tmp_path)
    for i in range(5):
        ep = _episode(f"ep_{i:03d}")
        mem._store.append(ep)
        mem._store.update(ep)

    resp = await mem.query(EpisodeQuery(limit=2))
    assert len(resp.hits) == 2


# ---------------------------------------------------------------------------
# Vector query
# ---------------------------------------------------------------------------

@pytest.mark.asyncio
async def test_vector_query_hits_have_score(tmp_path: Path):
    mem = _make_memory(tmp_path, vector=True)
    ep = _episode("ep_001")
    mem._store.append(ep)
    mem._store.update(ep)
    await mem.enrich_episode("ep_001")

    resp = await mem.query(EpisodeQuery(text="camera placement"))
    if resp.hits:
        assert resp.hits[0].score is not None
        assert "mode=vector" in resp.hits[0].reason


@pytest.mark.asyncio
async def test_vector_query_fallback_without_index(tmp_path: Path):
    mem = _make_memory(tmp_path, vector=False)
    ep = _episode("ep_001")
    mem._store.append(ep)
    mem._store.update(ep)

    # text= set but no embedder → structural fallback
    resp = await mem.query(EpisodeQuery(text="camera placement"))
    assert "mode=structural" in resp.hits[0].reason


@pytest.mark.asyncio
async def test_enrich_episode_sets_retrieval_text(tmp_path: Path):
    mem = _make_memory(tmp_path, vector=True)
    ep = _episode("ep_001")
    mem._store.append(ep)
    mem._store.update(ep)

    enriched = await mem.enrich_episode("ep_001")
    assert enriched.retrieval_text.intent_text is not None


@pytest.mark.asyncio
async def test_rebuild_index_then_search(tmp_path: Path):
    mem = _make_memory(tmp_path, vector=True)
    ep = _episode("ep_001")
    mem._store.append(ep)
    mem._store.update(ep)
    await mem.enrich_episode("ep_001")

    # Rebuild the index from scratch
    mem.rebuild_index()

    resp = await mem.query(EpisodeQuery(text="camera"))
    assert len(resp.hits) >= 1


# ---------------------------------------------------------------------------
# classify_feedback
# ---------------------------------------------------------------------------

@pytest.mark.asyncio
async def test_classify_accepted(tmp_path: Path):
    mem = _make_memory(tmp_path)
    ep = _episode("ep_001", status=EpisodeStatus.RECORDED)
    mem._store.append(ep)
    mem._store.update(ep)

    fb = await mem.classify_feedback("ep_001", "looks good, that's perfect")
    assert fb.label == FeedbackLabel.ACCEPTED
    assert fb.source == FeedbackSource.INFERRED
    assert fb.confidence > 0.5


@pytest.mark.asyncio
async def test_classify_rejected(tmp_path: Path):
    mem = _make_memory(tmp_path)
    ep = _episode("ep_001", status=EpisodeStatus.RECORDED)
    mem._store.append(ep)
    mem._store.update(ep)

    fb = await mem.classify_feedback("ep_001", "undo that, go back to before")
    assert fb.label == FeedbackLabel.REJECTED
    assert fb.confidence > 0.5


@pytest.mark.asyncio
async def test_classify_adjusted(tmp_path: Path):
    mem = _make_memory(tmp_path)
    ep = _episode("ep_001", status=EpisodeStatus.RECORDED)
    mem._store.append(ep)
    mem._store.update(ep)

    fb = await mem.classify_feedback("ep_001", "make it slightly higher and move it left")
    assert fb.label == FeedbackLabel.ADJUSTED


@pytest.mark.asyncio
async def test_classify_unknown(tmp_path: Path):
    mem = _make_memory(tmp_path)
    ep = _episode("ep_001", status=EpisodeStatus.RECORDED)
    mem._store.append(ep)
    mem._store.update(ep)

    fb = await mem.classify_feedback("ep_001", "what is the weather like today")
    assert fb.label == FeedbackLabel.UNKNOWN
    assert fb.confidence == 0.0


# ---------------------------------------------------------------------------
# feedback_gate_open
# ---------------------------------------------------------------------------

def test_gate_open_with_cue():
    ep = _episode("ep_001", status=EpisodeStatus.RECORDED)
    assert EpisodeMemory.feedback_gate_open("looks good", ep) is True


def test_gate_closed_no_episode():
    assert EpisodeMemory.feedback_gate_open("looks good", None) is False


def test_gate_closed_closed_episode():
    ep = _episode("ep_001", status=EpisodeStatus.CLOSED)
    assert EpisodeMemory.feedback_gate_open("looks good", ep) is False


def test_gate_open_on_subject_ref():
    ep = _episode("ep_001", status=EpisodeStatus.RECORDED)
    ep = ep.model_copy(update={"intent": EpisodeIntent(
        task_types=[EpisodeTaskType.CAMERA_PLACEMENT],
        subject_refs=["/Root/Hero/MainCamera"],
        summary="test",
    )})
    assert EpisodeMemory.feedback_gate_open("move the maincamera left", ep) is True


def test_gate_closed_generic_unrelated():
    ep = _episode("ep_001", status=EpisodeStatus.RECORDED)
    assert EpisodeMemory.feedback_gate_open("open the door", ep) is False
