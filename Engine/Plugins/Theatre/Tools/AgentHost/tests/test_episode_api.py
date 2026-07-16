"""
Integration tests for /episodes/* endpoints.

Uses FastAPI TestClient with a real (tmp_path) LocalEpisodeStore.
Jeeves / Dunia are not invoked — we pre-populate episodes directly.
"""
from __future__ import annotations

import asyncio
from datetime import datetime, timezone
from pathlib import Path

import pytest
from fastapi.testclient import TestClient

from agents.episode_memory import EpisodeMaintenanceTask, EpisodeMemory
from agents.episode_store import LocalEpisodeStore
from agents.schemas.episode_memory import (
    EncodedEpisode,
    EpisodeFeedback,
    EpisodeIntent,
    EpisodeStatus,
    EpisodeTaskType,
    FeedbackLabel,
    FeedbackSource,
)


# ---------------------------------------------------------------------------
# Fixtures
# ---------------------------------------------------------------------------

def _episode(ep_id: str, stage: str = "/Root/Stage", status: EpisodeStatus = EpisodeStatus.RECORDED) -> EncodedEpisode:
    now = datetime.now(timezone.utc)
    return EncodedEpisode(
        episode_id=ep_id,
        stage_path=stage,
        status=status,
        created_at=now,
        updated_at=now,
        intent=EpisodeIntent(
            task_types=[EpisodeTaskType.CAMERA_PLACEMENT],
            summary="test episode",
        ),
    )


@pytest.fixture
def client(tmp_path, monkeypatch):
    from service.api import app, lifespan

    monkeypatch.setenv("THEATRE_MEMORY_ROOT", str(tmp_path / "memory"))

    with TestClient(app) as c:
        yield c


@pytest.fixture
def populated_client(tmp_path, monkeypatch):
    """Client with two pre-populated episodes in the store."""
    from service.api import app

    monkeypatch.setenv("THEATRE_MEMORY_ROOT", str(tmp_path / "memory"))

    with TestClient(app) as c:
        mem: EpisodeMemory = c.app.state.episode_memory
        ep1 = _episode("ep_001", stage="/Root/Stage", status=EpisodeStatus.RECORDED)
        ep2 = _episode("ep_002", stage="/Root/Stage", status=EpisodeStatus.CLOSED)
        mem._store.append(ep1)
        mem._store.append(ep2)
        yield c


# ---------------------------------------------------------------------------
# GET /episodes/{episode_id}
# ---------------------------------------------------------------------------

def test_get_episode_returns_record(populated_client):
    resp = populated_client.get("/episodes/ep_001")
    assert resp.status_code == 200
    data = resp.json()
    assert data["episode_id"] == "ep_001"
    assert data["stage_path"] == "/Root/Stage"


def test_get_episode_not_found(client):
    resp = client.get("/episodes/ep_nonexistent")
    assert resp.status_code == 404


# ---------------------------------------------------------------------------
# POST /episodes/query
# ---------------------------------------------------------------------------

def test_query_returns_recorded_episodes(populated_client):
    resp = populated_client.post("/episodes/query", json={"stage_path": "/Root/Stage"})
    assert resp.status_code == 200
    data = resp.json()
    ids = {h["episode"]["episode_id"] for h in data["hits"]}
    assert "ep_001" in ids
    assert "ep_002" in ids


def test_query_filters_by_status(populated_client):
    resp = populated_client.post("/episodes/query", json={
        "stage_path": "/Root/Stage",
        "statuses": ["closed"],
    })
    assert resp.status_code == 200
    data = resp.json()
    ids = {h["episode"]["episode_id"] for h in data["hits"]}
    assert "ep_002" in ids
    assert "ep_001" not in ids


def test_query_structural_hits_have_no_score(populated_client):
    resp = populated_client.post("/episodes/query", json={"stage_path": "/Root/Stage"})
    assert resp.status_code == 200
    for hit in resp.json()["hits"]:
        assert hit["score"] is None
        assert hit["matched_field"] is None


def test_query_empty_store_returns_no_hits(client):
    resp = client.post("/episodes/query", json={"stage_path": "/Root/Stage"})
    assert resp.status_code == 200
    assert resp.json()["hits"] == []


def test_query_respects_limit(populated_client):
    resp = populated_client.post("/episodes/query", json={
        "stage_path": "/Root/Stage",
        "limit": 1,
    })
    assert resp.status_code == 200
    assert len(resp.json()["hits"]) <= 1


# ---------------------------------------------------------------------------
# POST /episodes/{episode_id}/feedback
# ---------------------------------------------------------------------------

def test_feedback_accepted_closes_episode(populated_client):
    resp = populated_client.post("/episodes/ep_001/feedback", json={
        "label": "accepted",
        "source": "explicit",
        "confidence": 1.0,
    })
    assert resp.status_code == 200
    data = resp.json()
    assert data["status"] == "closed"
    assert data["feedback"]["label"] == "accepted"
    assert data["feedback"]["source"] == "explicit"


def test_feedback_persisted_across_requests(populated_client):
    populated_client.post("/episodes/ep_001/feedback", json={
        "label": "rejected",
        "source": "explicit",
        "confidence": 0.9,
        "evidence_summary": "too wide",
    })
    # Re-fetch and verify persistence.
    resp = populated_client.get("/episodes/ep_001")
    data = resp.json()
    assert data["feedback"]["label"] == "rejected"
    assert data["feedback"]["evidence_summary"] == "too wide"


def test_feedback_not_found_returns_404(client):
    resp = client.post("/episodes/ep_nonexistent/feedback", json={
        "label": "accepted",
        "source": "explicit",
    })
    assert resp.status_code == 404


def test_feedback_invalid_label_returns_422(populated_client):
    resp = populated_client.post("/episodes/ep_001/feedback", json={
        "label": "superb",  # not a valid FeedbackLabel
        "source": "explicit",
    })
    assert resp.status_code == 422


def test_feedback_invalid_source_returns_422(populated_client):
    resp = populated_client.post("/episodes/ep_001/feedback", json={
        "label": "accepted",
        "source": "telepathy",  # not a valid FeedbackSource
    })
    assert resp.status_code == 422


# ---------------------------------------------------------------------------
# Maintenance task lifecycle
# ---------------------------------------------------------------------------

def test_maintenance_task_running_during_lifespan(client):
    maint: EpisodeMaintenanceTask = client.app.state.maintenance_task
    assert maint._task is not None
    assert not maint._task.done()


def test_maintenance_task_stopped_after_lifespan(tmp_path, monkeypatch):
    from service.api import app

    monkeypatch.setenv("THEATRE_MEMORY_ROOT", str(tmp_path / "memory"))

    task_ref = None
    with TestClient(app) as c:
        task_ref = c.app.state.maintenance_task._task

    # After the lifespan exits, the task must be done.
    assert task_ref is not None
    assert task_ref.done()
