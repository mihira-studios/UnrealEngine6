"""
SceneContext — compact scene query facade for agent runners.

Phase 1 bootstrap: all queries go through the bridge dispatcher.
After SceneMemory is populated (Step 4), wires through SceneMemory.query().
Agents never call the bridge directly; all access goes through this facade.
"""

from __future__ import annotations

import logging
from typing import Any, Awaitable, Callable

from pydantic import BaseModel

from theatre_core.schemas.scene import BasisVectors, Vec3f

LOGGER = logging.getLogger("theatre.agents.scene_context")

DispatchFn = Callable[[str, dict[str, Any]], Awaitable[str]]


class PrimSummary(BaseModel):
    prim_id: str
    name: str
    prim_type: str
    parent_id: str | None = None
    asset_path: str | None = None
    centroid_ue: Vec3f | None = None
    bound_min_ue: Vec3f | None = None
    bound_max_ue: Vec3f | None = None
    forward_ue: Vec3f | None = None
    right_ue: Vec3f | None = None
    up_ue: Vec3f | None = None


class BoundsSummary(BaseModel):
    prim_id: str
    centroid_ue: Vec3f
    bound_min_ue: Vec3f
    bound_max_ue: Vec3f
    size_ue: Vec3f


class AnimationContext(BaseModel):
    fps: float
    start_frame: int
    end_frame: int
    current_frame: int | None = None
    default_duration_frames: int


import json
from typing import TYPE_CHECKING

from agents.schemas.memory import QueryRequest, QueryType

if TYPE_CHECKING:
    from agents.memory import SceneMemory


def _parse_json(raw: str | Any) -> Any:
    if not isinstance(raw, str):
        return raw
    try:
        return json.loads(raw)
    except Exception:
        return raw


def _normalize_group_name(name: str) -> str:
    """Strip leading 'all '/'the ' and a single trailing 's' to make a
    semantic group reference searchable. 'all characters' -> 'character'."""
    s = name.strip().lower()
    for prefix in ("all the ", "all ", "the "):
        if s.startswith(prefix):
            s = s[len(prefix):]
            break
    if len(s) > 3 and s.endswith("s") and not s.endswith("ss"):
        s = s[:-1]
    return s


def _clean_stage_path(value: str) -> str:
    """Normalize a stage_path returned by the bridge.

    The bridge sometimes hands back values pre-quoted (e.g. `"'C:/foo.usda'"`)
    because something upstream `repr()`-stringified the path. USD's layer
    opener treats those quotes as part of the filename and fails. Strip
    whitespace and a single matching pair of surrounding quotes; bail out
    early on empty input.
    """
    s = value.strip()
    if len(s) >= 2 and s[0] == s[-1] and s[0] in ("'", '"'):
        s = s[1:-1].strip()
    return s


def _vec3(value: Any, keys: tuple[str, str, str] = ("x", "y", "z")) -> Vec3f:
    if isinstance(value, Vec3f):
        return value
    if isinstance(value, dict):
        return Vec3f(x=float(value[keys[0]]), y=float(value[keys[1]]), z=float(value[keys[2]]))
    if isinstance(value, (list, tuple)) and len(value) >= 3:
        return Vec3f(x=float(value[0]), y=float(value[1]), z=float(value[2]))
    raise ValueError(f"Expected Vec3-like value, got {value!r}")


def _prim_record_to_summary(record: Any, fallback: str) -> PrimSummary:
    if isinstance(record, str):
        prim_id = record
        return PrimSummary(prim_id=prim_id, name=prim_id.split("/")[-1], prim_type="unknown")
    if not isinstance(record, dict):
        prim_id = fallback
        return PrimSummary(prim_id=prim_id, name=prim_id.split("/")[-1], prim_type="unknown")

    prim_id = record.get("prim_path") or record.get("prim_id") or record.get("path") or fallback
    return PrimSummary(
        prim_id=prim_id,
        name=record.get("name") or prim_id.split("/")[-1],
        prim_type=str(record.get("prim_type", "unknown")),
        parent_id=record.get("parent_path") or record.get("parent_id"),
        asset_path=record.get("asset_path"),
    )


class SceneContext:
    """Facade over bridge/query tools.

    Bootstrap: queries go to existing bridge tools.
    Final form: reads from SceneMemory.query().
    """

    def __init__(self, dispatch: DispatchFn, scene_memory: "SceneMemory | None" = None) -> None:
        self._dispatch = dispatch
        self._memory = scene_memory
        self._stage_path: str | None = None

    async def _get_stage(self) -> str:
        if self._stage_path is None:
            raw = await self._dispatch("querylib.get_current_usd_stage", {})
            data = _parse_json(raw)
            if isinstance(data, dict):
                candidate = data.get("stage_path") or data.get("result") or str(data)
            else:
                candidate = str(data)
            self._stage_path = _clean_stage_path(candidate)
        return self._stage_path

    async def resolve_subjects(self, name_or_group: str) -> list[PrimSummary]:
        """Resolve a name or group reference into one-or-more concrete prims.

        Strategies, in order:
          1. Direct single-prim hit via `resolve_prim`. If the hit is a group
             container (scope/transform), expand to its asset children.
          2. Strip leading "all "/"the " and a trailing "s", retry resolve.
          3. SceneMemory BY_NAME for the normalized needle, filtered to assets.

        Returns an empty list when nothing resolves — callers should treat
        that as a CAPABILITY_GAP rather than shipping the semantic string.
        """
        stage = await self._get_stage()

        # Strategy 1 — direct hit, possibly a group container
        single = await self.resolve_prim(name_or_group)
        if single is not None:
            children = await self._expand_group_container(stage, single)
            if children:
                return children
            return [single]

        # Strategy 2 — normalize "all the X(s)" → "X"
        normalized = _normalize_group_name(name_or_group)
        if normalized and normalized != name_or_group:
            single = await self.resolve_prim(normalized)
            if single is not None:
                children = await self._expand_group_container(stage, single)
                if children:
                    return children
                return [single]

        # Strategy 3 — SceneMemory by-name across asset prims
        memory_hits = await self._memory_assets_matching(stage, normalized or name_or_group)
        return memory_hits

    async def _expand_group_container(
        self, stage: str, candidate: PrimSummary
    ) -> list[PrimSummary]:
        """If `candidate` is a scope/transform with asset children, return the
        children. Otherwise return an empty list."""
        if candidate.prim_type not in ("scope", "transform"):
            return []
        if self._memory is None:
            return []
        try:
            resp = await self._memory.query(QueryRequest(
                stage_path=stage,
                query_type=QueryType.BY_PARENT,
                filters={"parent_id": candidate.prim_id},
                limit=200,
            ))
        except Exception as exc:
            LOGGER.debug("group expansion failed for %s: %s", candidate.prim_id, exc)
            return []
        children: list[PrimSummary] = []
        for node in resp.results:
            ptype = node.prim_type.value if hasattr(node.prim_type, "value") else str(node.prim_type)
            if ptype == "asset":
                children.append(_node_to_summary(node))
        return children

    async def _memory_assets_matching(
        self, stage: str, needle: str
    ) -> list[PrimSummary]:
        """Search SceneMemory for asset prims whose name contains `needle`."""
        if self._memory is None or not needle:
            return []
        try:
            resp = await self._memory.query(QueryRequest(
                stage_path=stage,
                query_type=QueryType.BY_NAME,
                filters={"name_contains": needle},
                limit=200,
            ))
        except Exception as exc:
            LOGGER.debug("SceneMemory asset-match failed for %r: %s", needle, exc)
            return []
        out: list[PrimSummary] = []
        for node in resp.results:
            ptype = node.prim_type.value if hasattr(node.prim_type, "value") else str(node.prim_type)
            if ptype == "asset":
                out.append(_node_to_summary(node))
        return out

    async def resolve_prim(self, name_or_path: str) -> PrimSummary | None:
        """Find a prim by name glob or SdfPath. Returns None if not found."""
        stage = await self._get_stage()
        memory_hit = await self._resolve_prim_from_memory(stage, name_or_path, refresh_on_miss=True)
        if memory_hit is not None:
            return memory_hit

        raw = await self._dispatch("querylib.find_prims_by_name", {
            "stage_path": stage,
            "name_glob": name_or_path,
        })
        data = _parse_json(raw)
        results = data if isinstance(data, list) else data.get("results", []) if isinstance(data, dict) else []
        if not results:
            return None
        first = results[0]
        summary = _prim_record_to_summary(first, name_or_path)
        prim_id = summary.prim_id
        try:
            summary = await self._enrich_with_bounds(summary, stage)
            summary = await self._enrich_with_basis(summary, stage)
        except Exception as exc:
            LOGGER.debug("Could not enrich prim %s: %s", prim_id, exc)
        return summary

    async def _resolve_prim_from_memory(
        self,
        stage: str,
        name_or_path: str,
        refresh_on_miss: bool,
    ) -> PrimSummary | None:
        if self._memory is None:
            return None
        try:
            summary = await self._query_memory_for_prim(stage, name_or_path)
            if summary is not None:
                return summary
            if refresh_on_miss:
                await self._memory.refresh(stage)
                return await self._query_memory_for_prim(stage, name_or_path)
        except Exception as exc:
            LOGGER.debug("SceneMemory prim resolution failed for %s: %s", name_or_path, exc)
        return None

    async def _query_memory_for_prim(self, stage: str, name_or_path: str) -> PrimSummary | None:
        assert self._memory is not None
        needle = name_or_path.split("/")[-1] if name_or_path.startswith("/") else name_or_path
        resp = await self._memory.query(QueryRequest(
            stage_path=stage,
            query_type=QueryType.BY_NAME,
            filters={"name_contains": needle},
            limit=100,
        ))
        for node in resp.results:
            if node.prim_id == name_or_path or node.name == needle:
                return _node_to_summary(node)
        if resp.results and not name_or_path.startswith("/"):
            return _node_to_summary(resp.results[0])
        return None

    async def _enrich_with_bounds(self, summary: PrimSummary, stage: str) -> PrimSummary:
        raw = await self._dispatch("querylib.get_bounds_centroid", {
            "stage_path": stage,
            "prim_paths": [summary.prim_id],
        })
        data = _parse_json(raw)
        if not isinstance(data, dict):
            return summary
        centroid = data.get("centroid")
        aabb = data.get("aggregate_aabb") or {}
        if centroid:
            summary = summary.model_copy(update={"centroid_ue": _vec3(centroid)})
        if aabb:
            bmin = aabb.get("min") or aabb.get("bound_min")
            bmax = aabb.get("max") or aabb.get("bound_max")
            if bmin:
                summary = summary.model_copy(update={"bound_min_ue": _vec3(bmin)})
            if bmax:
                summary = summary.model_copy(update={"bound_max_ue": _vec3(bmax)})
        return summary

    async def _enrich_with_basis(self, summary: PrimSummary, stage: str) -> PrimSummary:
        raw = await self._dispatch("querylib.get_prim_basis_vectors", {
            "stage_path": stage,
            "prim_path": summary.prim_id,
        })
        data = _parse_json(raw)
        if not isinstance(data, dict):
            return summary
        fwd = data.get("forward")
        rgt = data.get("right")
        up = data.get("up")
        updates: dict = {}
        if fwd:
            updates["forward_ue"] = _vec3(fwd)
        if rgt:
            updates["right_ue"] = _vec3(rgt)
        if up:
            updates["up_ue"] = _vec3(up)
        return summary.model_copy(update=updates) if updates else summary

    async def get_basis(self, prim_id: str) -> BasisVectors | None:
        stage = await self._get_stage()
        try:
            raw = await self._dispatch("querylib.get_prim_basis_vectors", {
                "stage_path": stage,
                "prim_path": prim_id,
            })
            data = _parse_json(raw)
            if isinstance(data, dict):
                return BasisVectors(
                    forward=_vec3(data["forward"]),
                    right=_vec3(data["right"]),
                    up=_vec3(data["up"]),
                )
        except Exception as exc:
            LOGGER.warning("get_basis(%s) failed: %s", prim_id, exc)
        return None

    async def get_bounds(self, prim_id: str) -> BoundsSummary | None:
        stage = await self._get_stage()
        try:
            raw = await self._dispatch("querylib.get_bounds_centroid", {
                "stage_path": stage,
                "prim_paths": [prim_id],
            })
            data = _parse_json(raw)
            if not isinstance(data, dict):
                return None
            centroid = data.get("centroid", {})
            aabb = data.get("aggregate_aabb") or {}
            bmin = aabb.get("min") or aabb.get("bound_min") or {}
            bmax = aabb.get("max") or aabb.get("bound_max") or {}
            if not centroid:
                return None
            c = _vec3(centroid)
            mn = _vec3(bmin) if bmin else c
            mx = _vec3(bmax) if bmax else c
            return BoundsSummary(
                prim_id=prim_id,
                centroid_ue=c,
                bound_min_ue=mn,
                bound_max_ue=mx,
                size_ue=Vec3f(
                    x=mx.x - mn.x,
                    y=mx.y - mn.y,
                    z=mx.z - mn.z,
                ),
            )
        except Exception as exc:
            LOGGER.warning("get_bounds(%s) failed: %s", prim_id, exc)
        return None

    async def get_animation_context(self) -> AnimationContext | None:
        stage = await self._get_stage()
        try:
            raw = await self._dispatch("querylib.get_scene_snapshot", {"stage_path": stage})
            data = _parse_json(raw)
            if isinstance(data, dict):
                anim = data.get("animation") or data.get("timeline") or {}
                return AnimationContext(
                    fps=float(anim.get("fps", 24.0)),
                    start_frame=int(anim.get("start_frame", 0)),
                    end_frame=int(anim.get("end_frame", 96)),
                    current_frame=anim.get("current_frame"),
                    default_duration_frames=int(anim.get("end_frame", 96)),
                )
        except Exception as exc:
            LOGGER.warning("get_animation_context failed: %s", exc)
        return None

    async def get_stage_path(self) -> str:
        return await self._get_stage()

    def invalidate_stage_cache(self) -> None:
        self._stage_path = None


def _node_to_summary(node: Any) -> PrimSummary:
    updates: dict[str, Any] = {}
    if hasattr(node, "transform"):
        updates["centroid_ue"] = node.transform.translation
    if hasattr(node, "bound_min"):
        updates["bound_min_ue"] = node.bound_min
    if hasattr(node, "bound_max"):
        updates["bound_max_ue"] = node.bound_max
    return PrimSummary(
        prim_id=node.prim_id,
        name=node.name,
        prim_type=node.prim_type.value if hasattr(node.prim_type, "value") else str(node.prim_type),
        parent_id=node.parent_id,
        asset_path=getattr(node, "asset_path", None),
        **updates,
    )
