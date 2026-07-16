from __future__ import annotations

from datetime import datetime, timezone
from pathlib import Path

import pytest

from agents.episode_store import LocalEpisodeStore
from theatre_core.paths import slug_stage as _slug
from agents.schemas.episode_memory import (
    EncodedEpisode,
    EpisodeFeedback,
    EpisodeIntent,
    EpisodeRetrievalText,
    EpisodeStatus,
    EpisodeTaskType,
    FeedbackLabel,
    FeedbackSource,
)


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def _episode(
    ep_id: str = "ep_test_001",
    stage: str = "/Root/Stage",
    status: EpisodeStatus = EpisodeStatus.OPEN,
) -> EncodedEpisode:
    now = datetime.now(timezone.utc)
    return EncodedEpisode(
        episode_id=ep_id,
        stage_path=stage,
        status=status,
        created_at=now,
        updated_at=now,
        intent=EpisodeIntent(
            task_types=[EpisodeTaskType.CAMERA_PLACEMENT],
            summary="1 proposal(s): semantic_intent × 1",
        ),
    )


# ---------------------------------------------------------------------------
# _slug
# ---------------------------------------------------------------------------

def test_slug_strips_leading_slash():
    assert _slug("/Root/Stage") == "root_stage"


def test_slug_lowercases():
    assert _slug("/Root/MyStage") == "root_mystage"


def test_slug_replaces_special_chars():
    assert _slug("/Root/my-stage!v2") == "root_my_stage_v2"


def test_slug_empty_produces_default():
    assert _slug("/") == "default"


# ---------------------------------------------------------------------------
# append / get
# ---------------------------------------------------------------------------

def test_append_then_get(tmp_path):
    store = LocalEpisodeStore(tmp_path)
    ep = _episode()
    store.append(ep)
    loaded = store.get(ep.episode_id)
    assert loaded is not None
    assert loaded.episode_id == ep.episode_id
    assert loaded.stage_path == ep.stage_path
    assert loaded.status == EpisodeStatus.OPEN


def test_get_missing_returns_none(tmp_path):
    store = LocalEpisodeStore(tmp_path)
    assert store.get("ep_nonexistent") is None


def test_get_survives_fresh_process(tmp_path):
    store1 = LocalEpisodeStore(tmp_path)
    ep = _episode()
    store1.append(ep)

    store2 = LocalEpisodeStore(tmp_path)
    loaded = store2.get(ep.episode_id)
    assert loaded is not None
    assert loaded.episode_id == ep.episode_id


# ---------------------------------------------------------------------------
# update
# ---------------------------------------------------------------------------

def test_update_overwrites_msgpack(tmp_path):
    store = LocalEpisodeStore(tmp_path)
    ep = _episode()
    store.append(ep)

    updated = ep.model_copy(update={"status": EpisodeStatus.RECORDED})
    store.update(updated)

    loaded = store.get(ep.episode_id)
    assert loaded is not None
    assert loaded.status == EpisodeStatus.RECORDED


# ---------------------------------------------------------------------------
# list
# ---------------------------------------------------------------------------

def test_list_returns_all(tmp_path):
    store = LocalEpisodeStore(tmp_path)
    ep1 = _episode("ep_001")
    ep2 = _episode("ep_002")
    store.append(ep1)
    store.append(ep2)

    result = store.list()
    ids = {e.episode_id for e in result}
    assert {"ep_001", "ep_002"} == ids


def test_list_filters_by_stage(tmp_path):
    store = LocalEpisodeStore(tmp_path)
    ep1 = _episode("ep_001", stage="/Root/A")
    ep2 = _episode("ep_002", stage="/Root/B")
    store.append(ep1)
    store.append(ep2)

    result = store.list(stage_path="/Root/A")
    assert len(result) == 1
    assert result[0].episode_id == "ep_001"


def test_list_filters_by_status(tmp_path):
    store = LocalEpisodeStore(tmp_path)
    ep_open = _episode("ep_open", status=EpisodeStatus.OPEN)
    ep_rec = _episode("ep_rec", status=EpisodeStatus.RECORDED)
    store.append(ep_open)
    store.append(ep_rec)

    result = store.list(statuses=[EpisodeStatus.RECORDED])
    assert len(result) == 1
    assert result[0].episode_id == "ep_rec"


def test_list_newest_first(tmp_path):
    from datetime import timedelta

    store = LocalEpisodeStore(tmp_path)
    now = datetime.now(timezone.utc)
    ep_old = _episode("ep_old")
    ep_old = ep_old.model_copy(update={"updated_at": now - timedelta(seconds=10)})
    ep_new = _episode("ep_new")
    ep_new = ep_new.model_copy(update={"updated_at": now})
    store.append(ep_old)
    store.append(ep_new)

    result = store.list()
    assert result[0].episode_id == "ep_new"
    assert result[1].episode_id == "ep_old"


def test_list_updated_before_filter(tmp_path):
    from datetime import timedelta

    store = LocalEpisodeStore(tmp_path)
    now = datetime.now(timezone.utc)
    ep_old = _episode("ep_old")
    ep_old = ep_old.model_copy(update={"updated_at": now - timedelta(seconds=120)})
    ep_recent = _episode("ep_recent")
    ep_recent = ep_recent.model_copy(update={"updated_at": now - timedelta(seconds=30)})
    store.append(ep_old)
    store.append(ep_recent)

    cutoff = now - timedelta(seconds=60)
    result = store.list(updated_before=cutoff)
    assert len(result) == 1
    assert result[0].episode_id == "ep_old"


def test_list_limit(tmp_path):
    store = LocalEpisodeStore(tmp_path)
    for i in range(5):
        store.append(_episode(f"ep_{i:03d}"))
    result = store.list(limit=3)
    assert len(result) == 3


# ---------------------------------------------------------------------------
# delete / tombstone
# ---------------------------------------------------------------------------

def test_delete_removes_msgpack(tmp_path):
    store = LocalEpisodeStore(tmp_path)
    ep = _episode()
    store.append(ep)
    store.delete([ep.episode_id])
    assert store.get(ep.episode_id) is None


def test_delete_writes_tombstone_to_journal(tmp_path):
    import json

    store = LocalEpisodeStore(tmp_path)
    ep = _episode(stage="/Root/Stage")
    store.append(ep)
    store.delete([ep.episode_id])

    journal = tmp_path / "root_stage.ndjson"
    events = [json.loads(line) for line in journal.read_text().splitlines() if line.strip()]
    tombstones = [e for e in events if e["_event"] == "deleted"]
    assert len(tombstones) == 1
    assert tombstones[0]["episode_id"] == ep.episode_id


def test_delete_missing_id_is_noop(tmp_path):
    store = LocalEpisodeStore(tmp_path)
    store.delete(["ep_nonexistent"])  # must not raise


# ---------------------------------------------------------------------------
# NDJSON journal
# ---------------------------------------------------------------------------

def test_journal_contains_created_event(tmp_path):
    import json

    store = LocalEpisodeStore(tmp_path)
    ep = _episode(stage="/Root/Stage")
    store.append(ep)

    journal = tmp_path / "root_stage.ndjson"
    lines = [json.loads(l) for l in journal.read_text().splitlines() if l.strip()]
    created = [l for l in lines if l["_event"] == "created"]
    assert len(created) == 1
    assert created[0]["episode_id"] == ep.episode_id


def test_journal_contains_updated_event(tmp_path):
    import json

    store = LocalEpisodeStore(tmp_path)
    ep = _episode(stage="/Root/Stage")
    store.append(ep)
    store.update(ep.model_copy(update={"status": EpisodeStatus.RECORDED}))

    journal = tmp_path / "root_stage.ndjson"
    lines = [json.loads(l) for l in journal.read_text().splitlines() if l.strip()]
    assert any(l["_event"] == "updated" for l in lines)
