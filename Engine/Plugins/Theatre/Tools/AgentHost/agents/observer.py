from __future__ import annotations

import logging
from datetime import datetime, timezone
from pathlib import Path
from typing import TYPE_CHECKING

from agents.schemas.observer import SceneChangeEvent
from theatre_core.paths import slug_stage

if TYPE_CHECKING:
    from agents.memory import SceneMemory

_LOGGER = logging.getLogger("theatre.agents.observer")

_DEDUP_WINDOW_SECONDS = 2.0


class StageObserver:
    """
    Receives SceneChangeEvent batches from UE, deduplicates correlated
    agent+C++ events within a 2-second window, journals to NDJSON per
    stage, and notifies SceneMemory to invalidate its cache.
    """

    def __init__(
        self,
        root: Path,
        scene_memory: SceneMemory | None = None,
    ) -> None:
        self._root = root
        self._root.mkdir(parents=True, exist_ok=True)
        self._scene_memory = scene_memory
        # Dedup cache: (action_id, before_digest, after_digest) -> seen_at
        self._dedup: dict[tuple[str | None, str | None, str], datetime] = {}

    def ingest(self, events: list[SceneChangeEvent]) -> int:
        """
        Ingest a batch of events. Returns count of accepted (non-deduplicated) events.

        Two events with the same (action_id, before_digest, after_digest) arriving
        within _DEDUP_WINDOW_SECONDS are considered duplicates; only the first is kept.
        Events with no action_id are never deduplicated.
        """
        now = datetime.now(timezone.utc)
        self._expire_dedup(now)

        accepted: list[SceneChangeEvent] = []
        stages: set[str] = set()

        for event in events:
            if event.action_id is not None:
                key = (event.action_id, event.before_digest, event.after_digest)
                if key in self._dedup:
                    _LOGGER.debug(
                        "deduplicated event %s (action_id=%s)", event.event_id, event.action_id
                    )
                    continue
                self._dedup[key] = now

            accepted.append(event)
            stages.add(event.stage_path)

        if accepted:
            self._journal_batch(accepted)
            if self._scene_memory is not None:
                for stage_path in stages:
                    stage_events = [e for e in accepted if e.stage_path == stage_path]
                    self._scene_memory.observe_change(stage_path, stage_events)

        return len(accepted)

    def _expire_dedup(self, now: datetime) -> None:
        stale = [
            k for k, ts in self._dedup.items()
            if (now - ts).total_seconds() > _DEDUP_WINDOW_SECONDS
        ]
        for k in stale:
            del self._dedup[k]

    def _journal_batch(self, events: list[SceneChangeEvent]) -> None:
        by_stage: dict[str, list[SceneChangeEvent]] = {}
        for event in events:
            by_stage.setdefault(event.stage_path, []).append(event)

        for stage_path, stage_events in by_stage.items():
            journal_path = self._root / f"{slug_stage(stage_path)}.ndjson"
            with journal_path.open("a", encoding="utf-8") as fh:
                for event in stage_events:
                    fh.write(event.model_dump_json() + "\n")
