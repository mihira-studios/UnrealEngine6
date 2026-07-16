from __future__ import annotations

import logging
from pathlib import Path
from typing import Any, Iterable, Literal, Protocol, runtime_checkable

import msgpack
import numpy as np

from agents.schemas.episode_memory import EpisodeVectorHit, EpisodeVectorRecord

_LOGGER = logging.getLogger("theatre.agents.episode_vector_index")


@runtime_checkable
class EpisodeVectorIndex(Protocol):
    def upsert(self, records: list[EpisodeVectorRecord]) -> None: ...

    def search(
        self,
        embedding: list[float],
        fields: list[Literal["intent", "outcome", "preference"]],
        limit: int,
        stage_path: str | None = None,
    ) -> list[EpisodeVectorHit]: ...

    def delete(
        self,
        vector_ids: list[str] | None = None,
        episode_ids: list[str] | None = None,
    ) -> None: ...

    def rebuild(self, records: Iterable[EpisodeVectorRecord]) -> None: ...

    def status(self) -> dict[str, Any]: ...


class NumpyVectorIndex:
    """
    In-process brute-force cosine-similarity index backed by NumPy.
    State is persisted to MessagePack so it survives process restarts.

    Layout under `root`:
        <index_name>/records.msgpack
    """

    def __init__(self, root: Path, index_name: str = "episode") -> None:
        self._dir = root / index_name
        self._dir.mkdir(parents=True, exist_ok=True)
        self._path = self._dir / "records.msgpack"
        self._records: dict[str, EpisodeVectorRecord] = {}
        self._load()

    # ------------------------------------------------------------------
    # Write path
    # ------------------------------------------------------------------

    def upsert(self, records: list[EpisodeVectorRecord]) -> None:
        for r in records:
            self._records[r.vector_id] = r
        self._save()

    def delete(
        self,
        vector_ids: list[str] | None = None,
        episode_ids: list[str] | None = None,
    ) -> None:
        if vector_ids:
            for vid in vector_ids:
                self._records.pop(vid, None)
        if episode_ids:
            eids = set(episode_ids)
            self._records = {k: v for k, v in self._records.items() if v.episode_id not in eids}
        self._save()

    def rebuild(self, records: Iterable[EpisodeVectorRecord]) -> None:
        self._records = {r.vector_id: r for r in records}
        self._save()

    # ------------------------------------------------------------------
    # Read path
    # ------------------------------------------------------------------

    def search(
        self,
        embedding: list[float],
        fields: list[Literal["intent", "outcome", "preference"]],
        limit: int,
        stage_path: str | None = None,
    ) -> list[EpisodeVectorHit]:
        field_set = set(fields)
        candidates = [
            r for r in self._records.values()
            if r.field in field_set
            and (stage_path is None or r.metadata.get("stage_path") == stage_path)
        ]
        if not candidates:
            return []

        query = np.array(embedding, dtype=np.float32)
        qnorm = float(np.linalg.norm(query))
        if qnorm > 0:
            query = query / qnorm

        matrix = np.array([r.embedding for r in candidates], dtype=np.float32)
        norms = np.linalg.norm(matrix, axis=1, keepdims=True)
        norms = np.where(norms > 0, norms, 1.0)
        matrix = matrix / norms

        scores: np.ndarray = matrix @ query
        top_k = min(limit, len(candidates))
        top_indices = np.argsort(scores)[::-1][:top_k]

        return [
            EpisodeVectorHit(
                vector_id=candidates[i].vector_id,
                episode_id=candidates[i].episode_id,
                field=candidates[i].field,
                score=float(scores[i]),
                metadata=candidates[i].metadata,
            )
            for i in top_indices
        ]

    def status(self) -> dict[str, Any]:
        if not self._records:
            return {
                "backend": "numpy",
                "embedding_model": "",
                "embedding_version": "",
                "dimensions": 0,
                "count": 0,
                "stale": False,
            }
        sample = next(iter(self._records.values()))
        return {
            "backend": "numpy",
            "embedding_model": sample.embedding_model,
            "embedding_version": sample.embedding_version,
            "dimensions": len(sample.embedding),
            "count": len(self._records),
            "stale": False,
        }

    # ------------------------------------------------------------------
    # Persistence
    # ------------------------------------------------------------------

    def _save(self) -> None:
        rows = [r.model_dump(mode="json") for r in self._records.values()]
        self._path.write_bytes(msgpack.packb(rows, use_bin_type=True))

    def _load(self) -> None:
        if not self._path.exists():
            return
        try:
            rows = msgpack.unpackb(self._path.read_bytes(), raw=False)
            self._records = {
                r["vector_id"]: EpisodeVectorRecord.model_validate(r)
                for r in rows
            }
        except Exception:
            _LOGGER.warning("failed to load vector index from %s", self._path, exc_info=True)
            self._records = {}
