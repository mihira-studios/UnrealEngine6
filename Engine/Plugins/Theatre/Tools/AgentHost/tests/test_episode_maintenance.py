from __future__ import annotations

import asyncio
from datetime import datetime, timedelta, timezone
from pathlib import Path

import pytest

from agents.episode_memory import EpisodeMaintenanceTask
from agents.episode_store import LocalEpisodeStore
from agents.schemas.episode_memory import (
    EpisodeFeedback,
    EpisodeIntent,
    EpisodeStatus,
    EpisodeTaskType,
    FeedbackLabel,
    FeedbackSource,
)
from agents.schemas.episode_memory import EncodedEpisode


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def _open_episode(ep_id: str, stage: str, updated_at: datetime) -> EncodedEpisode:
    now = datetime.now(timezone.utc)
    return EncodedEpisode(
        episode_id=ep_id,
        stage_path=stage,
        status=EpisodeStatus.OPEN,
        created_at=updated_at,
        updated_at=updated_at,
        intent=EpisodeIntent(task_types=[EpisodeTaskType.UNKNOWN], summary="test"),
    )


def _recorded_episode(ep_id: str, stage: str, updated_at: datetime) -> EncodedEpisode:
    ep = _open_episode(ep_id, stage, updated_at)
    return ep.model_copy(update={"status": EpisodeStatus.RECORDED})


# ---------------------------------------------------------------------------
# Orphan sweep
# ---------------------------------------------------------------------------

def test_startup_sweep_orphans_old_open_episodes(tmp_path):
    store = LocalEpisodeStore(tmp_path)
    old_time = datetime.now(timezone.utc) - timedelta(seconds=120)
    ep = _open_episode("ep_old", "/Root/Stage", updated_at=old_time)
    store.append(ep)

    task = EpisodeMaintenanceTask(store=store, feedback_window_seconds=600, interval_seconds=3600)
    task._orphan_sweep()

    loaded = store.get("ep_old")
    assert loaded is not None
    assert loaded.status == EpisodeStatus.ORPHANED
    assert loaded.feedback.source == FeedbackSource.SYSTEM


def test_startup_sweep_spares_recent_open_episodes(tmp_path):
    store = LocalEpisodeStore(tmp_path)
    # Episode updated AFTER the maintenance task is created — simulates a live request.
    task = EpisodeMaintenanceTask(store=store, feedback_window_seconds=600, interval_seconds=3600)

    # Write the episode after task construction so its updated_at > task._startup_time.
    now = datetime.now(timezone.utc) + timedelta(seconds=1)
    ep = _open_episode("ep_new", "/Root/Stage", updated_at=now)
    store.append(ep)

    task._orphan_sweep()

    loaded = store.get("ep_new")
    assert loaded is not None
    assert loaded.status == EpisodeStatus.OPEN


# ---------------------------------------------------------------------------
# Feedback-window close
# ---------------------------------------------------------------------------

def test_close_expired_recorded_episodes(tmp_path):
    store = LocalEpisodeStore(tmp_path)
    old_time = datetime.now(timezone.utc) - timedelta(seconds=700)
    ep = _recorded_episode("ep_rec", "/Root/Stage", updated_at=old_time)
    store.append(ep)

    task = EpisodeMaintenanceTask(store=store, feedback_window_seconds=600)
    task._close_expired()

    loaded = store.get("ep_rec")
    assert loaded is not None
    assert loaded.status == EpisodeStatus.CLOSED
    assert loaded.feedback.label == FeedbackLabel.UNKNOWN
    assert loaded.feedback.source == FeedbackSource.SYSTEM


def test_close_expired_spares_recent_recorded(tmp_path):
    store = LocalEpisodeStore(tmp_path)
    recent = datetime.now(timezone.utc) - timedelta(seconds=30)
    ep = _recorded_episode("ep_fresh", "/Root/Stage", updated_at=recent)
    store.append(ep)

    task = EpisodeMaintenanceTask(store=store, feedback_window_seconds=600)
    task._close_expired()

    loaded = store.get("ep_fresh")
    assert loaded is not None
    assert loaded.status == EpisodeStatus.RECORDED


# ---------------------------------------------------------------------------
# Async start / stop
# ---------------------------------------------------------------------------

def test_task_starts_and_stops_cleanly(tmp_path):
    store = LocalEpisodeStore(tmp_path)

    async def run():
        task_obj = EpisodeMaintenanceTask(store=store, feedback_window_seconds=600, interval_seconds=3600)
        t = task_obj.start()
        assert not t.done()
        await task_obj.stop()
        assert t.done()

    asyncio.run(run())


def test_stop_is_idempotent(tmp_path):
    store = LocalEpisodeStore(tmp_path)

    async def run():
        task_obj = EpisodeMaintenanceTask(store=store, feedback_window_seconds=600, interval_seconds=3600)
        task_obj.start()
        await task_obj.stop()
        await task_obj.stop()  # second stop must not raise

    asyncio.run(run())
