from __future__ import annotations

import asyncio
import base64
import logging
import secrets
from datetime import datetime, timezone
from typing import Any, Iterable, Literal

import msgpack

from agents.episode_store import EpisodeStore
from agents.schemas.episode_memory import (
    EncodedEpisode,
    EpisodeActionSummary,
    EpisodeFeedback,
    EpisodeHit,
    EpisodeIntent,
    EpisodeQuery,
    EpisodeQueryResponse,
    EpisodeRetrievalText,
    EpisodeStatus,
    EpisodeTaskType,
    EpisodeVectorRecord,
    FeedbackLabel,
    FeedbackSource,
)
from agents.schemas.execution import ExecutionStatus, ExecutionSummary
from agents.schemas.planning import ActionProposal, ProposalKind, SemanticIntentType

_LOGGER = logging.getLogger("theatre.agents.episode_memory")

_INTENT_TO_TASK: dict[SemanticIntentType, EpisodeTaskType] = {
    SemanticIntentType.CAMERA_PLACEMENT: EpisodeTaskType.CAMERA_PLACEMENT,
    SemanticIntentType.FACE_TARGET: EpisodeTaskType.FACE_TARGET,
    SemanticIntentType.LIGHT_PLACEMENT: EpisodeTaskType.LIGHTING,
    SemanticIntentType.ANIMATE_FACE_TARGET: EpisodeTaskType.ANIMATION,
}

# Keyword cue lists for classify_feedback().
_ACCEPTED_CUES = [
    "looks good", "perfect", "keep that", "that works", "great", "nice",
    "love it", "yes that", "exactly", "well done", "nailed it", "that's it",
    "love this", "this is good",
]
_ADJUSTED_CUES = [
    "make it", "move it", "change it", "closer", "not quite", "a bit",
    "bit more", "bit less", "slightly", "higher", "lower", "left", "right",
    "tighter", "wider", "rotate", "pull back", "push forward", "adjust",
    "bring it", "shift it",
]
_REJECTED_CUES = [
    "undo that", "revert", "go back", "that's wrong", "not what i wanted",
    "wrong", "no that", "cancel", "reset",
]

# Gate cues used by feedback_gate_open().
_GATE_CUES = frozenset(
    [c.split()[0] for c in _ACCEPTED_CUES + _ADJUSTED_CUES + _REJECTED_CUES if c]
)


def _new_episode_id() -> str:
    now = datetime.now(timezone.utc)
    ts = now.strftime("%Y%m%dT%H%M%S") + f"{now.microsecond:06d}Z"
    rand = base64.b32encode(secrets.token_bytes(5)).decode()
    return f"ep_{ts}_{rand}"


def _extract_intent(proposals: list[ActionProposal]) -> EpisodeIntent:
    task_types: list[EpisodeTaskType] = []
    subject_refs: list[str] = []
    seen_tasks: set[EpisodeTaskType] = set()
    seen_subjects: set[str] = set()

    for p in proposals:
        if p.proposal_kind == ProposalKind.SEMANTIC_INTENT and p.semantic_intent:
            tt = _INTENT_TO_TASK.get(p.semantic_intent.intent_type)
            if tt and tt not in seen_tasks:
                task_types.append(tt)
                seen_tasks.add(tt)
            for key in ("subject_prim_id", "source_prim_id", "prim_id"):
                val = p.semantic_intent.payload.get(key)
                if val and val not in seen_subjects:
                    subject_refs.append(val)
                    seen_subjects.add(val)
        elif p.proposal_kind == ProposalKind.TOOL_CALL:
            for key in ("prim_path", "prim_id", "subject_prim_id"):
                val = p.arguments.get(key)
                if val and val not in seen_subjects:
                    subject_refs.append(val)
                    seen_subjects.add(val)

    counts: dict[str, int] = {}
    for p in proposals:
        counts[p.proposal_kind.value] = counts.get(p.proposal_kind.value, 0) + 1
    summary_parts = [f"{v} {k}" for k, v in sorted(counts.items())]
    summary = f"{len(proposals)} proposal(s): {', '.join(summary_parts)}" if proposals else "no proposals"

    return EpisodeIntent(task_types=task_types, subject_refs=subject_refs, summary=summary)


def _build_action_summaries(summary: ExecutionSummary) -> list[EpisodeActionSummary]:
    out: list[EpisodeActionSummary] = []
    for r in summary.results:
        affected = _extract_prim_ids(r.result)
        if r.status == ExecutionStatus.SUCCESS:
            text = str(r.result)[:200] if r.result else "ok"
        else:
            text = f"{r.error_kind.value}: {r.error}" if r.error_kind and r.error else (r.error or "failed")
        out.append(EpisodeActionSummary(
            action_id=r.action_id,
            agent=summary.agent,
            tool_name=r.tool_name,
            affected_prim_ids=affected,
            status=r.status,
            summary=text,
        ))
    return out


def _extract_prim_ids(value: Any) -> list[str]:
    prim_ids: list[str] = []
    seen: set[str] = set()

    def _add(raw: Any) -> None:
        if isinstance(raw, str) and raw.startswith("/") and raw not in seen:
            seen.add(raw)
            prim_ids.append(raw)

    def _walk(raw: Any) -> None:
        if isinstance(raw, dict):
            for key in (
                "prim_path",
                "prim_id",
                "source_prim_id",
                "target_prim_id",
                "subject_prim_id",
                "source_prim",
                "target_prim",
            ):
                _add(raw.get(key))
            for nested in raw.values():
                if isinstance(nested, (dict, list, tuple)):
                    _walk(nested)
        elif isinstance(raw, (list, tuple)):
            for item in raw:
                _walk(item)
        else:
            _add(raw)

    _walk(value)
    return prim_ids


def _build_intent_text(episode: EncodedEpisode) -> str | None:
    parts: list[str] = []
    if episode.intent.task_types:
        parts.append(", ".join(tt.value for tt in episode.intent.task_types))
    if episode.intent.subject_refs:
        parts.append("on " + ", ".join(episode.intent.subject_refs[:3]))
    if episode.intent.style_tags:
        parts.append(" ".join(episode.intent.style_tags[:3]))
    return "; ".join(parts) if parts else None


def _build_outcome_text(episode: EncodedEpisode, summary: ExecutionSummary | None) -> str | None:
    parts: list[str] = []
    if summary is not None:
        if summary.total == 0:
            parts.append("No executable proposals were compiled.")
        else:
            parts.append(f"{summary.succeeded}/{summary.total} actions succeeded")
        if summary.failure_boundary:
            parts.append(f"first failure at {summary.failure_boundary}")
    elif episode.actions:
        n_ok = sum(1 for a in episode.actions if a.status == ExecutionStatus.SUCCESS)
        parts.append(f"{n_ok}/{len(episode.actions)} actions succeeded")
    return "; ".join(parts) if parts else None


def _build_preference_text(episode: EncodedEpisode) -> str | None:
    fb = episode.feedback
    if fb.label == FeedbackLabel.UNKNOWN:
        return None
    parts = [f"outcome: {fb.label.value}"]
    if fb.evidence_summary:
        parts.append(fb.evidence_summary)
    return "; ".join(parts)


def _structural_reason(applied: list[str]) -> str:
    return f"mode=structural; sort=updated_at_desc; filters={','.join(applied) or 'none'}"


def pack_episode(episode: EncodedEpisode) -> bytes:
    return msgpack.packb(episode.model_dump(mode="json"), use_bin_type=True)


def unpack_episode(payload: bytes) -> EncodedEpisode:
    return EncodedEpisode.model_validate(msgpack.unpackb(payload, raw=False))


# ---------------------------------------------------------------------------
# EpisodeMemory
# ---------------------------------------------------------------------------

class EpisodeMemory:
    def __init__(
        self,
        store: EpisodeStore,
        vector_index: Any = None,
        embedder: Any = None,
        feedback_window_seconds: int = 600,
    ) -> None:
        self._store = store
        self._vector_index = vector_index
        self._embedder = embedder
        self._feedback_window = feedback_window_seconds

    # ------------------------------------------------------------------
    # Creation
    # ------------------------------------------------------------------

    async def create_episode_shell(
        self,
        conversation_id: str | None,
        stage_path: str,
        before_digest: str | None,
        compiled_plan: list[ActionProposal],
    ) -> EncodedEpisode:
        now = datetime.now(timezone.utc)
        intent = _extract_intent(compiled_plan)
        if not intent.task_types:
            intent = EpisodeIntent(task_types=[EpisodeTaskType.UNKNOWN], summary=intent.summary)

        episode = EncodedEpisode(
            episode_id=_new_episode_id(),
            status=EpisodeStatus.OPEN,
            conversation_id=conversation_id,
            stage_path=stage_path,
            before_digest=before_digest,
            created_at=now,
            updated_at=now,
            intent=intent,
        )
        self._store.append(episode)
        _LOGGER.debug("created episode shell %s", episode.episode_id)
        return episode

    # ------------------------------------------------------------------
    # Execution linkage
    # ------------------------------------------------------------------

    async def record_execution(
        self,
        episode_id: str,
        summary: ExecutionSummary,
        after_digest: str | None,
    ) -> EncodedEpisode:
        episode = self._store.get(episode_id)
        if episode is None:
            raise KeyError(f"episode {episode_id!r} not found")

        now = datetime.now(timezone.utc)
        actions = _build_action_summaries(summary)
        affected = list({pid for a in actions for pid in a.affected_prim_ids})

        updated = episode.model_copy(update={
            "status": EpisodeStatus.RECORDED,
            "after_digest": after_digest,
            "actions": actions,
            "affected_prim_ids": affected,
            "updated_at": now,
        })
        self._store.update(updated)
        _LOGGER.debug("recorded execution for %s (%d actions)", episode_id, len(actions))
        return updated

    # ------------------------------------------------------------------
    # Feedback
    # ------------------------------------------------------------------

    async def record_feedback(
        self,
        episode_id: str,
        feedback: EpisodeFeedback,
    ) -> EncodedEpisode:
        episode = self._store.get(episode_id)
        if episode is None:
            raise KeyError(f"episode {episode_id!r} not found")

        now = datetime.now(timezone.utc)
        updated = episode.model_copy(update={
            "status": EpisodeStatus.CLOSED,
            "feedback": feedback,
            "updated_at": now,
        })
        self._store.update(updated)

        # Re-index preference field now that we have a feedback label.
        if self._embedder is not None and self._vector_index is not None:
            pref_text = _build_preference_text(updated)
            if pref_text:
                await self._upsert_field(updated, "preference", pref_text)

        _LOGGER.debug("recorded feedback %s for %s", feedback.label.value, episode_id)
        return updated

    async def classify_feedback(
        self,
        episode_id: str,
        user_reply: str,
    ) -> EpisodeFeedback:
        """Classify user reply into a feedback label using keyword heuristics."""
        text = user_reply.lower().strip()

        def _score(cues: list[str]) -> int:
            return sum(1 for cue in cues if cue in text)

        acc = _score(_ACCEPTED_CUES)
        adj = _score(_ADJUSTED_CUES)
        rej = _score(_REJECTED_CUES)

        if not (acc or adj or rej):
            return EpisodeFeedback(
                label=FeedbackLabel.UNKNOWN,
                source=FeedbackSource.INFERRED,
                confidence=0.0,
                evidence_summary="no classification signal",
            )

        total = max(1, acc + adj + rej)
        if rej > acc and rej >= adj:
            return EpisodeFeedback(
                label=FeedbackLabel.REJECTED,
                source=FeedbackSource.INFERRED,
                confidence=min(0.9, 0.5 + (rej / total) * 0.5),
                evidence_summary=f"rejection cues: {rej}",
            )
        if acc > adj:
            return EpisodeFeedback(
                label=FeedbackLabel.ACCEPTED,
                source=FeedbackSource.INFERRED,
                confidence=min(0.9, 0.6 + (acc / total) * 0.4),
                evidence_summary=f"acceptance cues: {acc}",
            )
        return EpisodeFeedback(
            label=FeedbackLabel.ADJUSTED,
            source=FeedbackSource.INFERRED,
            confidence=min(0.85, 0.4 + (adj / total) * 0.5),
            evidence_summary=f"adjustment cues: {adj}",
        )

    @staticmethod
    def feedback_gate_open(user_reply: str, prev_episode: EncodedEpisode | None) -> bool:
        """True when feedback classification should be attempted for prev_episode."""
        if prev_episode is None or prev_episode.status not in (
            EpisodeStatus.RECORDED, EpisodeStatus.OPEN
        ):
            return False
        text = user_reply.lower()
        if any(cue in text for cue in _GATE_CUES):
            return True
        for ref in prev_episode.intent.subject_refs[:5]:
            name = ref.split("/")[-1].lower()
            if name and name in text:
                return True
        return False

    # ------------------------------------------------------------------
    # Enrichment
    # ------------------------------------------------------------------

    async def enrich_episode(
        self,
        episode_id: str,
        decomp: Any = None,
        compiled_plan: list[ActionProposal] | None = None,
        summary: ExecutionSummary | None = None,
    ) -> EncodedEpisode:
        episode = self._store.get(episode_id)
        if episode is None:
            raise KeyError(f"episode {episode_id!r} not found")

        intent_text = _build_intent_text(episode)
        outcome_text = _build_outcome_text(episode, summary)
        preference_text = _build_preference_text(episode)

        embedding_refs: dict[str, str] = dict(episode.embedding_refs)

        if self._embedder is not None and self._vector_index is not None:
            records: list[EpisodeVectorRecord] = []
            for field, text in [
                ("intent", intent_text),
                ("outcome", outcome_text),
                ("preference", preference_text),
            ]:
                if not text:
                    continue
                try:
                    vec = self._embedder.embed(text)
                    vid = f"{episode_id}:{field}"
                    records.append(EpisodeVectorRecord(
                        vector_id=vid,
                        episode_id=episode_id,
                        field=field,  # type: ignore[arg-type]
                        embedding=vec,
                        embedding_model=self._embedder.embedding_model,
                        embedding_version=self._embedder.embedding_version,
                        metadata={"stage_path": episode.stage_path},
                    ))
                    embedding_refs[field] = vid
                except Exception:
                    _LOGGER.warning("embed failed for field=%s ep=%s", field, episode_id, exc_info=True)

            if records:
                try:
                    self._vector_index.upsert(records)
                except Exception:
                    _LOGGER.warning("vector upsert failed for ep=%s", episode_id, exc_info=True)

        now = datetime.now(timezone.utc)
        updated = episode.model_copy(update={
            "retrieval_text": EpisodeRetrievalText(
                intent_text=intent_text,
                outcome_text=outcome_text,
                preference_text=preference_text,
            ),
            "embedding_refs": embedding_refs,
            "updated_at": now,
        })
        self._store.update(updated)
        return updated

    async def _upsert_field(
        self,
        episode: EncodedEpisode,
        field: Literal["intent", "outcome", "preference"],
        text: str,
    ) -> None:
        try:
            vec = self._embedder.embed(text)
            vid = f"{episode.episode_id}:{field}"
            self._vector_index.upsert([EpisodeVectorRecord(
                vector_id=vid,
                episode_id=episode.episode_id,
                field=field,
                embedding=vec,
                embedding_model=self._embedder.embedding_model,
                embedding_version=self._embedder.embedding_version,
                metadata={"stage_path": episode.stage_path},
            )])
        except Exception:
            _LOGGER.warning("upsert_field failed for ep=%s field=%s", episode.episode_id, field, exc_info=True)

    # ------------------------------------------------------------------
    # Query
    # ------------------------------------------------------------------

    async def query(self, req: EpisodeQuery) -> EpisodeQueryResponse:
        default_statuses = [EpisodeStatus.RECORDED, EpisodeStatus.CLOSED]
        statuses = req.statuses if req.statuses is not None else default_statuses

        applied: list[str] = []
        if req.stage_path:
            applied.append("stage_path")
        applied.append("statuses")
        if req.task_types:
            applied.append("task_types")
        if req.prim_ids:
            applied.append("prim_ids")
        if req.feedback_labels:
            applied.append("feedback_labels")
        if req.min_feedback_confidence > 0.0:
            applied.append("min_feedback_confidence")

        # Vector path
        if req.text is not None and self._embedder is not None and self._vector_index is not None:
            return await self._vector_query(req, statuses, applied)

        if req.text is not None:
            _LOGGER.warning("vector index/embedder not configured; falling back to structural query")

        return self._structural_query(req, statuses, applied)

    def _structural_query(
        self,
        req: EpisodeQuery,
        statuses: list[EpisodeStatus],
        applied: list[str],
    ) -> EpisodeQueryResponse:
        episodes = self._store.list(stage_path=req.stage_path, statuses=statuses)
        episodes = self._apply_filters(episodes, req)
        episodes = episodes[: req.limit]
        reason = _structural_reason(applied)
        hits = [EpisodeHit(episode=e, score=None, matched_field=None, reason=reason) for e in episodes]
        return EpisodeQueryResponse(query=req, hits=hits)

    async def _vector_query(
        self,
        req: EpisodeQuery,
        statuses: list[EpisodeStatus],
        applied: list[str],
    ) -> EpisodeQueryResponse:
        embedding = self._embedder.embed(req.text)
        raw_hits = self._vector_index.search(
            embedding=embedding,
            fields=req.vector_fields,
            limit=req.limit * 3,
            stage_path=req.stage_path,
        )

        hits: list[EpisodeHit] = []
        seen: set[str] = set()
        for vh in raw_hits:
            if vh.episode_id in seen:
                continue
            episode = self._store.get(vh.episode_id)
            if episode is None:
                continue
            if episode.status not in statuses:
                continue
            filtered = self._apply_filters([episode], req)
            if not filtered:
                continue
            filters_str = ",".join(applied) or "none"
            reason = (
                f"mode=vector; field={vh.field}; score={vh.score:.4f}; "
                f"filters={filters_str}"
            )
            hits.append(EpisodeHit(episode=episode, score=vh.score, matched_field=vh.field, reason=reason))
            seen.add(vh.episode_id)
            if len(hits) >= req.limit:
                break

        return EpisodeQueryResponse(query=req, hits=hits)

    def _apply_filters(
        self,
        episodes: list[EncodedEpisode],
        req: EpisodeQuery,
    ) -> list[EncodedEpisode]:
        if req.task_types:
            episodes = [e for e in episodes if any(tt in e.intent.task_types for tt in req.task_types)]
        if req.prim_ids:
            prim_set = set(req.prim_ids)
            episodes = [
                e for e in episodes
                if prim_set & set(e.affected_prim_ids) or prim_set & set(e.intent.subject_refs)
            ]
        if req.feedback_labels:
            episodes = [e for e in episodes if e.feedback.label in req.feedback_labels]
        if req.min_feedback_confidence > 0.0:
            episodes = [e for e in episodes if e.feedback.confidence >= req.min_feedback_confidence]
        return episodes

    # ------------------------------------------------------------------
    # Index rebuild
    # ------------------------------------------------------------------

    def rebuild_index(self, stage_path: str | None = None) -> None:
        if self._vector_index is None or self._embedder is None:
            _LOGGER.debug("rebuild_index: vector index or embedder not configured, skipping")
            return

        episodes = self._store.list(stage_path=stage_path)
        ep_by_id = {ep.episode_id: ep for ep in episodes}

        triples: list[tuple[str, str, str]] = []
        for ep in episodes:
            rt = ep.retrieval_text
            if rt.intent_text:
                triples.append((ep.episode_id, "intent", rt.intent_text))
            if rt.outcome_text:
                triples.append((ep.episode_id, "outcome", rt.outcome_text))
            if rt.preference_text:
                triples.append((ep.episode_id, "preference", rt.preference_text))

        if not triples:
            self._vector_index.rebuild([])
            return

        texts = [t for _, _, t in triples]
        try:
            embeddings = self._embedder.embed_batch(texts)
        except Exception:
            _LOGGER.warning("rebuild_index: embedding failed", exc_info=True)
            return

        records: list[EpisodeVectorRecord] = [
            EpisodeVectorRecord(
                vector_id=f"{ep_id}:{field}",
                episode_id=ep_id,
                field=field,  # type: ignore[arg-type]
                embedding=embedding,
                embedding_model=self._embedder.embedding_model,
                embedding_version=self._embedder.embedding_version,
                metadata={"stage_path": ep_by_id[ep_id].stage_path},
            )
            for (ep_id, field, _), embedding in zip(triples, embeddings)
        ]

        self._vector_index.rebuild(records)
        _LOGGER.info("rebuild_index: %d vectors from %d episodes", len(records), len(episodes))


# ---------------------------------------------------------------------------
# EpisodeMaintenanceTask
# ---------------------------------------------------------------------------

class EpisodeMaintenanceTask:
    def __init__(
        self,
        store: EpisodeStore,
        vector_index: Any = None,
        embedder: Any = None,
        feedback_window_seconds: int = 600,
        interval_seconds: int = 60,
    ) -> None:
        self._store = store
        self._vector_index = vector_index
        self._embedder = embedder
        self._feedback_window = feedback_window_seconds
        self._interval = interval_seconds
        self._startup_time = datetime.now(timezone.utc)
        self._task: asyncio.Task | None = None

    def start(self) -> asyncio.Task:
        self._task = asyncio.create_task(self._run(), name="episode-maintenance")
        return self._task

    async def stop(self) -> None:
        if self._task and not self._task.done():
            self._task.cancel()
            try:
                await self._task
            except asyncio.CancelledError:
                pass
        self._task = None
        _LOGGER.debug("episode maintenance task stopped")

    async def _run(self) -> None:
        first = True
        while True:
            try:
                if first:
                    self._orphan_sweep()
                    first = False
                self._close_expired()
                self._check_vector_stale()
            except Exception:
                _LOGGER.warning("maintenance sweep error", exc_info=True)
            await asyncio.sleep(self._interval)

    def _orphan_sweep(self) -> None:
        orphaned = 0
        for ep in self._store.list(statuses=[EpisodeStatus.OPEN]):
            if ep.updated_at < self._startup_time:
                self._store.update(ep.model_copy(update={
                    "status": EpisodeStatus.ORPHANED,
                    "feedback": EpisodeFeedback(
                        label=FeedbackLabel.UNKNOWN,
                        source=FeedbackSource.SYSTEM,
                    ),
                    "updated_at": datetime.now(timezone.utc),
                }))
                orphaned += 1
        if orphaned:
            _LOGGER.info("startup orphan sweep: marked %d episode(s) ORPHANED", orphaned)

    def _close_expired(self) -> None:
        now = datetime.now(timezone.utc)
        closed = 0
        for ep in self._store.list(statuses=[EpisodeStatus.RECORDED]):
            if (now - ep.updated_at).total_seconds() >= self._feedback_window:
                self._store.update(ep.model_copy(update={
                    "status": EpisodeStatus.CLOSED,
                    "feedback": EpisodeFeedback(
                        label=FeedbackLabel.UNKNOWN,
                        source=FeedbackSource.SYSTEM,
                        confidence=0.0,
                        evidence_summary="feedback window expired",
                    ),
                    "updated_at": now,
                }))
                closed += 1
        if closed:
            _LOGGER.debug("maintenance: closed %d expired episode(s)", closed)

    def _check_vector_stale(self) -> None:
        if self._vector_index is None or self._embedder is None:
            return
        try:
            st = self._vector_index.status()
            if st.get("count", 0) == 0:
                return
            if (st.get("embedding_model") != self._embedder.embedding_model
                    or st.get("embedding_version") != self._embedder.embedding_version):
                _LOGGER.warning(
                    "vector index stale: index model=%s v=%s, embedder model=%s v=%s — run /episodes/rebuild-index",
                    st.get("embedding_model"), st.get("embedding_version"),
                    self._embedder.embedding_model, self._embedder.embedding_version,
                )
        except Exception:
            _LOGGER.warning("failed to check vector index staleness", exc_info=True)
