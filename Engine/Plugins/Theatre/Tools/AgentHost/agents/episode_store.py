from __future__ import annotations

import json
import logging
from datetime import datetime, timezone
from pathlib import Path
from typing import Protocol, runtime_checkable

import msgpack

from agents.schemas.episode_memory import EncodedEpisode, EpisodeStatus
from theatre_core.paths import slug_stage

_LOGGER = logging.getLogger("theatre.agents.episode_store")


def _pack(episode: EncodedEpisode) -> bytes:
    return msgpack.packb(episode.model_dump(mode="json"), use_bin_type=True)


def _unpack(raw: bytes) -> EncodedEpisode:
    return EncodedEpisode.model_validate(msgpack.unpackb(raw, raw=False))


@runtime_checkable
class EpisodeStore(Protocol):
    def append(self, episode: EncodedEpisode) -> None: ...

    def update(self, episode: EncodedEpisode) -> None: ...

    def get(self, episode_id: str) -> EncodedEpisode | None: ...

    def list(
        self,
        stage_path: str | None = None,
        statuses: list[EpisodeStatus] | None = None,
        updated_before: datetime | None = None,
        limit: int | None = None,
    ) -> list[EncodedEpisode]: ...

    def delete(self, episode_ids: list[str]) -> None: ...


class LocalEpisodeStore:
    """
    Filesystem-backed episode store.

    Layout under `root` (which should be .theatre/memory/episodes/):
        <stage_slug>.ndjson          — append-only audit journal per stage
        by_id/<episode_id>.msgpack   — random-access record per episode
    """

    def __init__(self, root: Path) -> None:
        self._root = root
        self._by_id = root / "by_id"
        self._by_id.mkdir(parents=True, exist_ok=True)

    # ------------------------------------------------------------------
    # Write path
    # ------------------------------------------------------------------

    def append(self, episode: EncodedEpisode) -> None:
        self._write_msgpack(episode)
        self._journal(episode.stage_path, "created", episode)

    def update(self, episode: EncodedEpisode) -> None:
        self._write_msgpack(episode)
        self._journal(episode.stage_path, "updated", episode)

    def delete(self, episode_ids: list[str]) -> None:
        for eid in episode_ids:
            ep = self.get(eid)
            if ep is None:
                continue
            path = self._msgpack_path(eid)
            path.unlink(missing_ok=True)
            self._journal(ep.stage_path, "deleted", None, episode_id=eid)
            _LOGGER.debug("deleted episode %s", eid)

    # ------------------------------------------------------------------
    # Read path
    # ------------------------------------------------------------------

    def get(self, episode_id: str) -> EncodedEpisode | None:
        path = self._msgpack_path(episode_id)
        if not path.exists():
            return None
        try:
            return _unpack(path.read_bytes())
        except Exception:
            _LOGGER.warning("failed to unpack episode %s", episode_id, exc_info=True)
            return None

    def list(
        self,
        stage_path: str | None = None,
        statuses: list[EpisodeStatus] | None = None,
        updated_before: datetime | None = None,
        limit: int | None = None,
    ) -> list[EncodedEpisode]:
        episodes: list[EncodedEpisode] = []
        for path in self._by_id.glob("*.msgpack"):
            try:
                ep = _unpack(path.read_bytes())
            except Exception:
                _LOGGER.warning("failed to unpack %s", path.name, exc_info=True)
                continue
            if stage_path is not None and ep.stage_path != stage_path:
                continue
            if statuses is not None and ep.status not in statuses:
                continue
            if updated_before is not None and ep.updated_at >= updated_before:
                continue
            episodes.append(ep)

        episodes.sort(key=lambda e: e.updated_at, reverse=True)

        if limit is not None:
            episodes = episodes[:limit]
        return episodes

    # ------------------------------------------------------------------
    # Internals
    # ------------------------------------------------------------------

    def _msgpack_path(self, episode_id: str) -> Path:
        return self._by_id / f"{episode_id}.msgpack"

    def _write_msgpack(self, episode: EncodedEpisode) -> None:
        path = self._msgpack_path(episode.episode_id)
        path.write_bytes(_pack(episode))

    def _journal(
        self,
        stage_path: str,
        event: str,
        episode: EncodedEpisode | None,
        *,
        episode_id: str | None = None,
    ) -> None:
        journal_path = self._root / f"{slug_stage(stage_path)}.ndjson"
        now = datetime.now(timezone.utc).isoformat()
        if episode is not None:
            record = {"_event": event, "_at": now, **episode.model_dump(mode="json")}
        else:
            record = {
                "_event": event,
                "_at": now,
                "episode_id": episode_id,
                "stage_path": stage_path,
            }
        try:
            with journal_path.open("a", encoding="utf-8") as fh:
                fh.write(json.dumps(record, ensure_ascii=False) + "\n")
        except OSError:
            _LOGGER.warning("failed to write journal for %s", stage_path, exc_info=True)
