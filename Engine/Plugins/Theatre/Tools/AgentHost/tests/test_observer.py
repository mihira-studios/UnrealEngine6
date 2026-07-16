from __future__ import annotations

import json
from datetime import datetime, timezone
from pathlib import Path
from unittest.mock import MagicMock

import pytest

from agents.observer import StageObserver
from agents.schemas.observer import ChangeSource, ChangeType, SceneChangeEvent
from theatre_core.paths import slug_stage as _slug


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def _event(
    event_id: str = "ev_001",
    stage: str = "/Root/Stage",
    source: ChangeSource = ChangeSource.AGENT_TOOL,
    action_id: str | None = None,
    before_digest: str | None = None,
    after_digest: str = "abc123",
    change_type: ChangeType = ChangeType.MODIFIED,
) -> SceneChangeEvent:
    return SceneChangeEvent(
        event_id=event_id,
        stage_path=stage,
        timestamp=datetime.now(timezone.utc),
        source=source,
        action_id=action_id,
        before_digest=before_digest,
        after_digest=after_digest,
        change_type=change_type,
    )


# ---------------------------------------------------------------------------
# _slug
# ---------------------------------------------------------------------------

def test_slug_lowercases():
    assert _slug("/Root/MyStage") == "root_mystage"


def test_slug_replaces_non_alphanum():
    assert _slug("Stage A-B") == "stage_a_b"


# ---------------------------------------------------------------------------
# Basic ingest
# ---------------------------------------------------------------------------

def test_ingest_returns_accepted_count(tmp_path: Path):
    obs = StageObserver(root=tmp_path)
    n = obs.ingest([_event("ev_001"), _event("ev_002")])
    assert n == 2


def test_ingest_writes_journal(tmp_path: Path):
    obs = StageObserver(root=tmp_path)
    obs.ingest([_event("ev_001", stage="/Root/Stage")])

    journal = tmp_path / f"{_slug('/Root/Stage')}.ndjson"
    assert journal.exists()
    lines = [l for l in journal.read_text().splitlines() if l.strip()]
    assert len(lines) == 1
    data = json.loads(lines[0])
    assert data["event_id"] == "ev_001"


def test_ingest_appends_across_calls(tmp_path: Path):
    obs = StageObserver(root=tmp_path)
    obs.ingest([_event("ev_001")])
    obs.ingest([_event("ev_002")])

    journal = tmp_path / f"{_slug('/Root/Stage')}.ndjson"
    lines = [l for l in journal.read_text().splitlines() if l.strip()]
    assert len(lines) == 2


def test_ingest_multiple_stages(tmp_path: Path):
    obs = StageObserver(root=tmp_path)
    obs.ingest([
        _event("ev_A", stage="/Root/StageA"),
        _event("ev_B", stage="/Root/StageB"),
    ])

    j_a = tmp_path / f"{_slug('/Root/StageA')}.ndjson"
    j_b = tmp_path / f"{_slug('/Root/StageB')}.ndjson"
    assert j_a.exists()
    assert j_b.exists()


# ---------------------------------------------------------------------------
# Deduplication
# ---------------------------------------------------------------------------

def test_dedup_correlated_events(tmp_path: Path):
    """Agent and C++ both emit an event for the same action — only first accepted."""
    obs = StageObserver(root=tmp_path)
    ev1 = _event("ev_agent", action_id="action_42", before_digest="d0", after_digest="d1",
                  source=ChangeSource.AGENT_TOOL)
    ev2 = _event("ev_cpp", action_id="action_42", before_digest="d0", after_digest="d1",
                  source=ChangeSource.AGENT_TOOL)

    accepted = obs.ingest([ev1, ev2])
    assert accepted == 1


def test_dedup_different_action_ids_not_deduped(tmp_path: Path):
    obs = StageObserver(root=tmp_path)
    ev1 = _event("ev_001", action_id="action_1", after_digest="d1")
    ev2 = _event("ev_002", action_id="action_2", after_digest="d2")

    accepted = obs.ingest([ev1, ev2])
    assert accepted == 2


def test_dedup_no_action_id_never_deduped(tmp_path: Path):
    """Events without action_id (USER_EDIT, OFFLINE) are never deduplicated."""
    obs = StageObserver(root=tmp_path)
    ev1 = _event("ev_001", action_id=None, after_digest="same", source=ChangeSource.USER_EDIT)
    ev2 = _event("ev_002", action_id=None, after_digest="same", source=ChangeSource.USER_EDIT)

    accepted = obs.ingest([ev1, ev2])
    assert accepted == 2


def test_dedup_window_expired_allows_reingest(tmp_path: Path):
    """After the dedup window expires, the same key can be ingested again."""
    from agents.observer import _DEDUP_WINDOW_SECONDS
    import time

    obs = StageObserver(root=tmp_path)
    ev = _event("ev_001", action_id="action_X", after_digest="d1")
    obs.ingest([ev])

    # Manually backdate the dedup entry to expire it
    key = ("action_X", None, "d1")
    expired_ts = datetime(2000, 1, 1, tzinfo=timezone.utc)
    obs._dedup[key] = expired_ts

    ev2 = _event("ev_002", action_id="action_X", after_digest="d1")
    accepted = obs.ingest([ev2])
    assert accepted == 1


# ---------------------------------------------------------------------------
# SceneMemory integration
# ---------------------------------------------------------------------------

def test_ingest_notifies_scene_memory(tmp_path: Path):
    mock_memory = MagicMock()
    obs = StageObserver(root=tmp_path, scene_memory=mock_memory)

    obs.ingest([_event("ev_001", stage="/Root/Stage")])

    mock_memory.observe_change.assert_called_once()
    args = mock_memory.observe_change.call_args[0]
    assert args[0] == "/Root/Stage"
    assert len(args[1]) == 1


def test_ingest_no_memory_ok(tmp_path: Path):
    obs = StageObserver(root=tmp_path, scene_memory=None)
    n = obs.ingest([_event("ev_001")])
    assert n == 1


def test_ingest_groups_events_by_stage(tmp_path: Path):
    mock_memory = MagicMock()
    obs = StageObserver(root=tmp_path, scene_memory=mock_memory)

    obs.ingest([
        _event("ev_A1", stage="/Root/A"),
        _event("ev_A2", stage="/Root/A"),
        _event("ev_B1", stage="/Root/B"),
    ])

    calls = {c[0][0]: c[0][1] for c in mock_memory.observe_change.call_args_list}
    assert len(calls["/Root/A"]) == 2
    assert len(calls["/Root/B"]) == 1


# ---------------------------------------------------------------------------
# Offline drift detection path (source=OFFLINE)
# ---------------------------------------------------------------------------

def test_offline_source_events_journaled(tmp_path: Path):
    obs = StageObserver(root=tmp_path)
    ev = _event("ev_drift", source=ChangeSource.OFFLINE, after_digest="d_new")
    obs.ingest([ev])

    journal = tmp_path / f"{_slug('/Root/Stage')}.ndjson"
    data = json.loads(journal.read_text().strip())
    assert data["source"] == "offline"
