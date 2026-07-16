"""
FastAPI service — /healthz, /chat, /chat/reset, /memory/*, /episodes/*, /observer/events.

Wire format: NDJSON stream. Each line is a JSON event:
  {"type": "tool_call", "agent": "...", "name": "...", ...}
  {"type": "tool_result", "agent": "...", "name": "...", ...}
  {"type": "delegate", "parent": "...", "child": "...", "task": "..."}
  {"type": "assistant_text", "agent": "...", "text": "..."}
  {"type": "ask_user", "question": "..."}
  {"type": "plan", "agent": "...", "proposals": N}
  {"type": "exec_step", "action_id": "...", "label": "...", "tool": "...", "status": "..."}
  {"type": "exec_done", "agent": "...", "succeeded": N, "failed": N}
  {"type": "final", "text": "..."}
  {"type": "error", "text": "..."}
  {"type": "heartbeat"}
"""

from __future__ import annotations

import asyncio
import json
import logging
import os
from contextlib import asynccontextmanager
from pathlib import Path
from typing import Any, AsyncIterator

import httpx
from fastapi import FastAPI, HTTPException, Request
from fastapi.responses import StreamingResponse
from pydantic import BaseModel

from agents.episode_embedder import HashEmbedder
from agents.episode_memory import EpisodeMaintenanceTask, EpisodeMemory
from agents.episode_store import LocalEpisodeStore
from agents.episode_vector_index import NumpyVectorIndex
from agents.jeeves import JeevesRunner
from agents.memory import SceneMemory
from agents.observer import StageObserver
from agents.registry import build_jeeves
from agents.runtime import PendingAskUser, SuspendForUser
from agents.stats import TurnStats, current_stats
from agents.schemas.episode_memory import (
    EpisodeFeedback,
    EpisodeQuery,
    EpisodeQueryResponse,
    FeedbackSource,
)
from agents.schemas.memory import QueryRequest
from agents.schemas.observer import SceneChangeEvent
from theatre_core.paths import episodes_root, memory_root, observer_root, scenes_root, skills_root, vectors_root

LOGGER = logging.getLogger("theatre.service")

DEFAULT_CONVERSATION = "__default__"
NDJSON = "application/x-ndjson"
HEARTBEAT_INTERVAL = 10.0


class ChatRequest(BaseModel):
    prompt: str
    conversation_id: str | None = None


class RefreshRequest(BaseModel):
    stage_path: str


@asynccontextmanager
async def lifespan(app: FastAPI):
    LOGGER.info("Starting Theatre agent host (v2 — LangChain)")
    print(
        "[theatre] memory_root  = " + str(memory_root()) + "\n"
        "          scenes       = " + str(scenes_root()) + "\n"
        "          skills       = " + str(skills_root()) + "\n"
        "          episodes     = " + str(episodes_root()) + "\n"
        "          observer     = " + str(observer_root()) + "\n"
        "          vectors      = " + str(vectors_root()),
        flush=True,
    )
    app.state.http_client = httpx.AsyncClient()

    store = LocalEpisodeStore(episodes_root())
    embedder = HashEmbedder()
    vector_index = NumpyVectorIndex(vectors_root(), index_name="episodes")
    episode_memory = EpisodeMemory(store=store, vector_index=vector_index, embedder=embedder)
    app.state.episode_memory: EpisodeMemory = episode_memory

    maintenance = EpisodeMaintenanceTask(store=store, vector_index=vector_index, embedder=embedder)
    app.state.maintenance_task = maintenance
    maintenance.start()

    app.state.observer = StageObserver(root=observer_root())

    app.state.jeeves: JeevesRunner = build_jeeves(
        http_client=app.state.http_client,
        episode_memory=episode_memory,
    )
    # Wire observer → scene_memory so cache is invalidated on UE events.
    scene_memory = _get_memory_from_jeeves(app.state.jeeves)
    if scene_memory is not None:
        app.state.observer._scene_memory = scene_memory

    app.state.history: dict[str, list[Any]] = {}
    app.state.pending: dict[str, PendingAskUser] = {}
    app.state.lock = asyncio.Lock()
    try:
        yield
    finally:
        await maintenance.stop()
        await app.state.http_client.aclose()
        LOGGER.info("Theatre agent host stopped")


app = FastAPI(title="Theatre Agent Host", version="2.0.0", lifespan=lifespan)


def _get_memory_from_jeeves(jeeves: JeevesRunner) -> SceneMemory | None:
    return getattr(jeeves, "scene_memory", None)


def _get_memory(request: Request) -> SceneMemory | None:
    return _get_memory_from_jeeves(request.app.state.jeeves)


@app.get("/healthz")
async def healthz() -> dict[str, Any]:
    return {"ok": True, "version": "2.0.0"}


@app.post("/chat")
async def chat(req: ChatRequest, request: Request) -> StreamingResponse:
    state = request.app.state
    conv_id = req.conversation_id or DEFAULT_CONVERSATION
    jeeves: JeevesRunner = state.jeeves

    async with state.lock:
        pending = state.pending.pop(conv_id, None)
        history = list(state.history.get(conv_id, []))

    LOGGER.info(
        "[%s] user (%s): %s",
        conv_id,
        "resuming ask_user" if pending else "new turn",
        req.prompt[:200],
    )

    async def event_stream() -> AsyncIterator[bytes]:
        queue: asyncio.Queue[dict[str, Any] | None] = asyncio.Queue()
        stats = TurnStats()
        token = current_stats.set(stats)

        async def sink(ev: dict[str, Any]) -> None:
            stats.observe_event(ev)
            await queue.put(ev)

        async def emit_stats() -> None:
            stats.finalize()
            data = stats.to_dict()
            await sink({"type": "stats", "data": data})
            # Also print to stdout so the dev console gets it on every turn.
            print(stats.format_human(), flush=True)

        async def runner() -> None:
            try:
                result, updated = await jeeves.run(
                    req.prompt,
                    history=history,
                    resume_pending=pending,
                    event_sink=sink,
                    conversation_id=conv_id,
                )
                async with state.lock:
                    state.history[conv_id] = updated
                if isinstance(result, PendingAskUser):
                    async with state.lock:
                        state.pending[conv_id] = result
                    await sink({"type": "ask_user", "question": result.question})
                else:
                    await emit_stats()
                    await sink({"type": "final", "text": result})
            except SuspendForUser as sus:
                async with state.lock:
                    state.pending[conv_id] = PendingAskUser(
                        question=sus.question,
                        ask_use_id=sus.tool_call_id,
                        pending_results=[],
                        history=sus.history,
                    )
                    state.history[conv_id] = sus.history
                await sink({"type": "ask_user", "question": sus.question})
            except Exception as exc:
                LOGGER.exception("Jeeves crashed")
                await emit_stats()
                await sink({"type": "error", "text": f"Agent host error: {exc}"})
            finally:
                current_stats.reset(token)
                await queue.put(None)

        task = asyncio.create_task(runner())
        try:
            while True:
                try:
                    ev = await asyncio.wait_for(queue.get(), timeout=HEARTBEAT_INTERVAL)
                except asyncio.TimeoutError:
                    yield b'{"type":"heartbeat"}\n'
                    continue
                if ev is None:
                    break
                yield (json.dumps(ev, default=str) + "\n").encode("utf-8")
        finally:
            await task

    return StreamingResponse(event_stream(), media_type=NDJSON)


@app.post("/chat/reset")
async def reset(req: ChatRequest, request: Request) -> dict[str, Any]:
    state = request.app.state
    conv_id = req.conversation_id or DEFAULT_CONVERSATION
    async with state.lock:
        state.history.pop(conv_id, None)
        state.pending.pop(conv_id, None)
    return {"ok": True, "conversation_id": conv_id}


@app.post("/memory/refresh")
async def memory_refresh(req: RefreshRequest, request: Request) -> dict[str, Any]:
    """Pull a fresh SceneGraph from the bridge, encode into tensors, and persist."""
    memory = _get_memory(request)
    if memory is None:
        return {"ok": False, "error": "SceneMemory not initialized"}
    try:
        graph = await memory.refresh(req.stage_path)
        return {
            "ok": True,
            "stage_path": req.stage_path,
            "nodes": len(graph.nodes),
            "digest": graph.digest,
        }
    except Exception as exc:
        LOGGER.exception("memory.refresh failed for %s", req.stage_path)
        return {"ok": False, "error": str(exc)}


@app.post("/memory/query")
async def memory_query(req: QueryRequest, request: Request) -> dict[str, Any]:
    """Sync compact scene query."""
    memory = _get_memory(request)
    if memory is None:
        return {
            "query": req.model_dump(),
            "results": [],
            "total_matched": 0,
            "next_cursor": None,
            "note": "SceneMemory not initialized — call /memory/refresh first",
        }
    resp = await memory.query(req)
    return resp.model_dump(mode="json")


@app.post("/memory/query/stream")
async def memory_query_stream(req: QueryRequest, request: Request) -> StreamingResponse:
    """Auto-exhausting NDJSON query stream (one page per line until cursor is None)."""
    memory = _get_memory(request)

    async def pages() -> AsyncIterator[bytes]:
        if memory is None:
            yield (json.dumps({
                "query": req.model_dump(),
                "results": [],
                "total_matched": 0,
                "next_cursor": None,
            }, default=str) + "\n").encode("utf-8")
            return

        cursor: str | None = None
        while True:
            page_req = req.model_copy(update={"cursor": cursor})
            resp = await memory.query(page_req)
            yield (resp.model_dump_json() + "\n").encode("utf-8")
            cursor = resp.next_cursor
            if cursor is None:
                break

    return StreamingResponse(pages(), media_type=NDJSON)


@app.get("/memory/status")
async def memory_status(stage: str = "", request: Request = None) -> dict[str, Any]:
    memory = _get_memory(request)
    if memory is None or not stage:
        return {
            "stage_path": stage,
            "schema_version": 1,
            "last_encoded_at": None,
            "last_observed_at": None,
            "digest": None,
            "entity_counts": {},
        }
    status = await memory.status(stage)
    return status.model_dump(mode="json")


def _get_episode_memory(request: Request) -> EpisodeMemory:
    mem = getattr(request.app.state, "episode_memory", None)
    if mem is None:
        raise HTTPException(status_code=503, detail="Episode memory not initialized")
    return mem


class FeedbackRequest(BaseModel):
    label: str
    source: str = FeedbackSource.EXPLICIT
    confidence: float = 1.0
    evidence_summary: str = ""


@app.post("/episodes/query", response_model=EpisodeQueryResponse)
async def episodes_query(req: EpisodeQuery, request: Request) -> EpisodeQueryResponse:
    """Filter-first episode retrieval. Vector search requires Phase 4."""
    mem = _get_episode_memory(request)
    return await mem.query(req)


@app.get("/episodes/{episode_id}")
async def episodes_get(episode_id: str, request: Request) -> dict[str, Any]:
    """Fetch a single episode record by ID."""
    mem = _get_episode_memory(request)
    episode = mem._store.get(episode_id)
    if episode is None:
        raise HTTPException(status_code=404, detail=f"Episode {episode_id!r} not found")
    return episode.model_dump(mode="json")


@app.post("/episodes/{episode_id}/feedback")
async def episodes_feedback(
    episode_id: str,
    req: FeedbackRequest,
    request: Request,
) -> dict[str, Any]:
    """Record explicit feedback for an episode. Does not invoke the classifier."""
    from agents.schemas.episode_memory import FeedbackLabel, FeedbackSource as FS

    mem = _get_episode_memory(request)
    try:
        label = FeedbackLabel(req.label)
    except ValueError:
        raise HTTPException(status_code=422, detail=f"Unknown feedback label: {req.label!r}")
    try:
        source = FS(req.source)
    except ValueError:
        raise HTTPException(status_code=422, detail=f"Unknown feedback source: {req.source!r}")

    feedback = EpisodeFeedback(
        label=label,
        source=source,
        confidence=req.confidence,
        evidence_summary=req.evidence_summary,
    )
    try:
        updated = await mem.record_feedback(episode_id, feedback)
    except KeyError:
        raise HTTPException(status_code=404, detail=f"Episode {episode_id!r} not found")
    return updated.model_dump(mode="json")


class RebuildIndexRequest(BaseModel):
    stage_path: str | None = None


@app.post("/episodes/rebuild-index")
async def episodes_rebuild_index(req: RebuildIndexRequest, request: Request) -> dict[str, Any]:
    """Rebuild the vector index from persisted retrieval texts."""
    mem = _get_episode_memory(request)
    mem.rebuild_index(stage_path=req.stage_path)
    return {"ok": True, "stage_path": req.stage_path}


class ObserverBatch(BaseModel):
    events: list[SceneChangeEvent]


@app.post("/observer/events")
async def observer_events(req: ObserverBatch, request: Request) -> dict[str, Any]:
    """Ingest a batch of SceneChangeEvents from UE. Deduplicates correlated agent+C++ events."""
    observer: StageObserver = request.app.state.observer
    accepted = observer.ingest(req.events)
    return {"ok": True, "received": len(req.events), "accepted": accepted}


def main() -> None:
    import uvicorn

    logging.basicConfig(
        level=os.environ.get("THEATRE_LOG_LEVEL", "INFO").upper(),
        format="%(asctime)s %(levelname)s %(name)s: %(message)s",
    )
    host = os.environ.get("THEATRE_HOST", "127.0.0.1")
    port = int(os.environ.get("THEATRE_PORT", "8080"))
    uvicorn.run(app, host=host, port=port, log_level="info")


if __name__ == "__main__":
    main()
