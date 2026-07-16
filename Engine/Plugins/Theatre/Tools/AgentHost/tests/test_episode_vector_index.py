from __future__ import annotations

from pathlib import Path

import pytest

from agents.episode_embedder import HashEmbedder
from agents.episode_vector_index import EpisodeVectorIndex, NumpyVectorIndex
from agents.schemas.episode_memory import EpisodeVectorRecord


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def _embedder() -> HashEmbedder:
    return HashEmbedder()


def _record(
    episode_id: str,
    field: str,
    text: str,
    stage_path: str = "/Root/Stage",
) -> EpisodeVectorRecord:
    e = _embedder()
    return EpisodeVectorRecord(
        vector_id=f"{episode_id}:{field}",
        episode_id=episode_id,
        field=field,  # type: ignore[arg-type]
        embedding=e.embed(text),
        embedding_model=e.embedding_model,
        embedding_version=e.embedding_version,
        metadata={"stage_path": stage_path},
    )


# ---------------------------------------------------------------------------
# Protocol
# ---------------------------------------------------------------------------

def test_protocol_satisfied(tmp_path: Path):
    idx = NumpyVectorIndex(tmp_path)
    assert isinstance(idx, EpisodeVectorIndex)


# ---------------------------------------------------------------------------
# Upsert / search / delete / rebuild
# ---------------------------------------------------------------------------

def test_upsert_and_search(tmp_path: Path):
    idx = NumpyVectorIndex(tmp_path)
    e = _embedder()
    r = _record("ep_001", "intent", "camera placement on hero actor")
    idx.upsert([r])

    hits = idx.search(
        embedding=e.embed("camera placement"),
        fields=["intent"],
        limit=5,
    )
    assert len(hits) == 1
    assert hits[0].episode_id == "ep_001"
    assert hits[0].field == "intent"
    assert -1.0 <= hits[0].score <= 1.0


def test_search_field_filter(tmp_path: Path):
    idx = NumpyVectorIndex(tmp_path)
    e = _embedder()
    idx.upsert([
        _record("ep_001", "intent", "key light placement"),
        _record("ep_001", "outcome", "two actions succeeded"),
    ])

    hits = idx.search(embedding=e.embed("light"), fields=["outcome"], limit=5)
    assert all(h.field == "outcome" for h in hits)


def test_search_stage_path_filter(tmp_path: Path):
    idx = NumpyVectorIndex(tmp_path)
    e = _embedder()
    idx.upsert([
        _record("ep_001", "intent", "camera left", stage_path="/Root/StageA"),
        _record("ep_002", "intent", "camera right", stage_path="/Root/StageB"),
    ])

    hits = idx.search(
        embedding=e.embed("camera"),
        fields=["intent"],
        limit=5,
        stage_path="/Root/StageA",
    )
    assert len(hits) == 1
    assert hits[0].episode_id == "ep_001"


def test_search_returns_top_k(tmp_path: Path):
    idx = NumpyVectorIndex(tmp_path)
    e = _embedder()
    for i in range(10):
        idx.upsert([_record(f"ep_{i:03d}", "intent", f"episode intent text {i}")])

    hits = idx.search(embedding=e.embed("intent text"), fields=["intent"], limit=3)
    assert len(hits) == 3


def test_search_scores_descending(tmp_path: Path):
    idx = NumpyVectorIndex(tmp_path)
    e = _embedder()
    idx.upsert([
        _record("ep_001", "intent", "apple orange banana"),
        _record("ep_002", "intent", "completely unrelated xyz"),
    ])

    hits = idx.search(embedding=e.embed("apple orange banana"), fields=["intent"], limit=5)
    scores = [h.score for h in hits]
    assert scores == sorted(scores, reverse=True)


def test_search_empty_index(tmp_path: Path):
    idx = NumpyVectorIndex(tmp_path)
    e = _embedder()
    hits = idx.search(embedding=e.embed("anything"), fields=["intent"], limit=5)
    assert hits == []


def test_delete_by_vector_id(tmp_path: Path):
    idx = NumpyVectorIndex(tmp_path)
    e = _embedder()
    r = _record("ep_001", "intent", "camera move")
    idx.upsert([r])
    idx.delete(vector_ids=["ep_001:intent"])

    hits = idx.search(embedding=e.embed("camera"), fields=["intent"], limit=5)
    assert hits == []


def test_delete_by_episode_id(tmp_path: Path):
    idx = NumpyVectorIndex(tmp_path)
    e = _embedder()
    idx.upsert([
        _record("ep_001", "intent", "light setup"),
        _record("ep_001", "outcome", "succeeded"),
        _record("ep_002", "intent", "camera placement"),
    ])
    idx.delete(episode_ids=["ep_001"])

    hits = idx.search(embedding=e.embed("anything"), fields=["intent", "outcome"], limit=10)
    assert all(h.episode_id == "ep_002" for h in hits)


def test_rebuild_is_deterministic(tmp_path: Path):
    e = _embedder()
    records = [
        _record("ep_001", "intent", "camera placement"),
        _record("ep_002", "intent", "light placement"),
    ]

    idx1 = NumpyVectorIndex(tmp_path / "idx1")
    idx1.rebuild(records)

    idx2 = NumpyVectorIndex(tmp_path / "idx2")
    idx2.rebuild(records)

    h1 = idx1.search(embedding=e.embed("placement"), fields=["intent"], limit=5)
    h2 = idx2.search(embedding=e.embed("placement"), fields=["intent"], limit=5)

    assert [h.vector_id for h in h1] == [h.vector_id for h in h2]
    assert [h.score for h in h1] == [h.score for h in h2]


def test_rebuild_replaces_all(tmp_path: Path):
    idx = NumpyVectorIndex(tmp_path)
    e = _embedder()
    idx.upsert([_record("ep_old", "intent", "old episode")])
    idx.rebuild([_record("ep_new", "intent", "new episode")])

    hits = idx.search(embedding=e.embed("episode"), fields=["intent"], limit=10)
    assert len(hits) == 1
    assert hits[0].episode_id == "ep_new"


# ---------------------------------------------------------------------------
# Status
# ---------------------------------------------------------------------------

def test_status_empty(tmp_path: Path):
    idx = NumpyVectorIndex(tmp_path)
    st = idx.status()
    assert st["backend"] == "numpy"
    assert st["count"] == 0
    assert st["dimensions"] == 0


def test_status_populated(tmp_path: Path):
    idx = NumpyVectorIndex(tmp_path)
    e = _embedder()
    idx.upsert([_record("ep_001", "intent", "camera")])
    st = idx.status()
    assert st["count"] == 1
    assert st["dimensions"] == e.embedding_dim
    assert st["embedding_model"] == e.embedding_model
    assert st["embedding_version"] == e.embedding_version
    assert st["stale"] is False


# ---------------------------------------------------------------------------
# Persistence across restarts
# ---------------------------------------------------------------------------

def test_persists_across_reload(tmp_path: Path):
    e = _embedder()
    r = _record("ep_001", "intent", "light test")

    idx1 = NumpyVectorIndex(tmp_path)
    idx1.upsert([r])

    idx2 = NumpyVectorIndex(tmp_path)
    hits = idx2.search(embedding=e.embed("light test"), fields=["intent"], limit=5)
    assert len(hits) == 1
    assert hits[0].episode_id == "ep_001"
