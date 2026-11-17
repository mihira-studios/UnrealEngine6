"""Export context resolution (project / scope / container / target). Pure Python, stdlib only.

theatre_py's env vars: MVL_PROJECT (project code), MVL_SCOPE (scope = scene), MVL_CONTAINER
(container = shot). The resolver never guesses: it returns Resolved, Refusal (with both sides of
any mismatch), or NeedsPick (artist must choose from a closed list; no free text).
"""
from __future__ import annotations

import json
import os
import urllib.error
import urllib.parse
import urllib.request
from collections.abc import Callable, Mapping, Sequence
from dataclasses import dataclass, field
from typing import Protocol

DEFAULT_RECORDS_API = "https://v5djr21csh.execute-api.us-east-1.amazonaws.com/beta"
TARGETS = ("shot", "sequence_layout")
MAX_PAGES = 1000


class WarehouseUnreachable(Exception):
    """Network failure, timeout, or HTTP 5xx."""


class WarehouseError(Exception):
    """HTTP 4xx (or other non-success), or a response that is not the expected JSON."""


class Warehouse(Protocol):
    def list_project_codes(self) -> Sequence[str]: ...


@dataclass(frozen=True)
class Resolved:
    project: str
    scope: str
    container: str | None  # None when target is sequence_layout
    target: str  # "shot" | "sequence_layout"
    sources: dict[str, str] = field(default_factory=dict)  # field -> scene|env|stored|pick


@dataclass(frozen=True)
class Refusal:
    reason_code: str
    message: str
    values: dict[str, object] = field(default_factory=dict)


@dataclass(frozen=True)
class NeedsPick:
    field: str
    options: tuple[str, ...]


def _s(v: object) -> str | None:
    """Empty / whitespace-only / missing / non-string -> None."""
    return v if isinstance(v, str) and v.strip() != "" else None


def _pick_check(name: str, picks: Mapping[str, str], options: tuple[str, ...]) -> Refusal | str | None:
    """None = no pick supplied; str = valid pick; Refusal = not in the offered list."""
    if name not in picks or picks[name] in (None, ""):
        return None
    val = picks[name]
    if val not in options:
        return Refusal("PICK_NOT_IN_LIST", f"{name} {val!r} is not one of the offered options",
                       {"field": name, "pick": val, "options": options})
    return val


def resolve_context(
    env: Mapping[str, str],
    stored: Mapping[str, object] | None,
    scene_scopes: Sequence[str],
    warehouse: Warehouse,
    shot_options: Sequence[str] | None,
    picks: Mapping[str, str] | None = None,
) -> Resolved | Refusal | NeedsPick:
    picks = picks or {}
    stored = stored or {}
    sources: dict[str, str] = {}

    # --- scope: the scene is the authority
    if len(scene_scopes) != 1:
        return Refusal("SCENE_SCOPE",
                       f"|world must have exactly one child (the scope); found {len(scene_scopes)}",
                       {"scene_scopes": tuple(scene_scopes)})
    scope = scene_scopes[0]
    sources["scope"] = "scene"
    env_scope = _s(env.get("MVL_SCOPE"))
    if env_scope is not None and env_scope != scope:
        return Refusal("SCOPE_MISMATCH",
                       f"MVL_SCOPE is {env_scope!r} but the scene's scope is {scope!r}",
                       {"env": env_scope, "scene": scope})
    if stored and stored.get("scope") != scope:
        return Refusal("STORED_SCOPE_MISMATCH",
                       f"The stored export context is for scope {stored.get('scope')!r} but the scene's "
                       f"scope is {scope!r}; clear the stored context and try again",
                       {"stored": stored.get("scope"), "scene": scope})

    # --- project
    env_project = _s(env.get("MVL_PROJECT"))
    stored_project = _s(stored.get("project"))
    if env_project and stored_project and env_project != stored_project:
        return Refusal("PROJECT_MISMATCH",
                       f"MVL_PROJECT is {env_project!r} but the stored project is {stored_project!r}",
                       {"env": env_project, "stored": stored_project})
    try:
        codes = tuple(sorted(set(warehouse.list_project_codes())))
    except WarehouseUnreachable as exc:
        return Refusal("WAREHOUSE_UNREACHABLE", f"Cannot reach the warehouse: {exc}", {"error": str(exc)})
    except WarehouseError as exc:
        return Refusal("WAREHOUSE_ERROR", f"The warehouse returned an error: {exc}", {"error": str(exc)})

    project = env_project or stored_project
    if project is not None:
        sources["project"] = "env" if env_project else "stored"
        if project not in codes:
            return Refusal("PROJECT_UNKNOWN", f"Project {project!r} is not in the warehouse",
                           {"project": project, "source": sources["project"]})
    else:
        if not codes:
            return Refusal("WAREHOUSE_EMPTY", "The warehouse lists no projects")
        res = _pick_check("project", picks, codes)
        if isinstance(res, Refusal):
            return res
        if res is None:
            return NeedsPick("project", codes)
        project, sources["project"] = res, "pick"

    # --- container / target
    env_container = _s(env.get("MVL_CONTAINER"))
    stored_container = _s(stored.get("container"))
    stored_target = _s(stored.get("target"))
    if stored_target is not None and stored_target not in TARGETS:
        return Refusal("STORED_TARGET_INVALID", f"Stored target {stored_target!r} is not one of {TARGETS}",
                       {"stored": stored_target})

    if env_container is not None:
        # rez never triggers sequence-layout: an env container means a shot export.
        if stored_container and stored_container != env_container:
            return Refusal("CONTAINER_MISMATCH",
                           f"MVL_CONTAINER is {env_container!r} but the stored container is {stored_container!r}",
                           {"env": env_container, "stored": stored_container})
        if stored_target == "sequence_layout":
            return Refusal("TARGET_MISMATCH",
                           "MVL_CONTAINER is set (shot export) but the stored target is sequence_layout",
                           {"env": "shot", "stored": stored_target})
        sources["container"] = sources["target"] = "env"
        return Resolved(project, scope, env_container, "shot", sources)

    # no env container: target is stored, implied by a stored container, or picked
    if stored_target is not None:
        target, sources["target"] = stored_target, "stored"
    elif stored_container is not None:
        target, sources["target"] = "shot", "stored"  # a stored container only exists for shots
    else:
        res = _pick_check("target", picks, TARGETS)
        if isinstance(res, Refusal):
            return res
        if res is None:
            return NeedsPick("target", TARGETS)
        target, sources["target"] = res, "pick"

    if target == "sequence_layout":
        return Resolved(project, scope, None, target, sources)

    if stored_container is not None:
        sources["container"] = "stored"
        return Resolved(project, scope, stored_container, target, sources)
    if shot_options is None:
        return Refusal("SHOT_SOURCE_UNDECIDED",
                       "No shot list source is configured; set MVL_CONTAINER via rez")
    options = tuple(shot_options)
    res = _pick_check("container", picks, options)
    if isinstance(res, Refusal):
        return res
    if res is None:
        return NeedsPick("container", options)
    sources["container"] = "pick"
    return Resolved(project, scope, res, target, sources)


# ---------------------------------------------------------------------------------------------
Transport = Callable[[str], tuple[int, bytes]]


def _urllib_transport(timeout: float) -> Transport:
    def get(url: str) -> tuple[int, bytes]:
        req = urllib.request.Request(url, method="GET", headers={"Accept": "application/json"})
        try:
            with urllib.request.urlopen(req, timeout=timeout) as resp:  # noqa: S310 (https base)
                return resp.status, resp.read()
        except urllib.error.HTTPError as exc:
            return exc.code, exc.read()
    return get


class WarehouseClient:
    """Read-only imaginarium records API client (projects table only)."""

    def __init__(self, base_url: str | None = None, transport: Transport | None = None,
                 timeout: float = 30.0, env: Mapping[str, str] | None = None,
                 max_pages: int = MAX_PAGES) -> None:
        source = os.environ if env is None else env
        base = base_url or _s(source.get("MVL_IMAGINARIUM_RECORDS_API")) or DEFAULT_RECORDS_API
        self.base_url = base.rstrip("/")
        self._transport = transport or _urllib_transport(timeout)
        self._max_pages = max_pages

    def _get_page(self, offset: int) -> list[dict]:
        query = urllib.parse.urlencode({"table": "projects", "limit": 1000, "offset": offset})
        url = f"{self.base_url}/records?{query}"
        try:
            status, body = self._transport(url)
        except OSError as exc:  # URLError, TimeoutError, ConnectionError are all OSError
            raise WarehouseUnreachable(f"{type(exc).__name__}: {exc}") from exc
        if status >= 500:
            raise WarehouseUnreachable(f"HTTP {status}")
        if status != 200:
            raise WarehouseError(f"HTTP {status}")
        try:
            data = json.loads(body)
        except (ValueError, UnicodeDecodeError) as exc:
            raise WarehouseError(f"response is not valid JSON: {exc}") from exc
        items = data.get("items") if isinstance(data, dict) else None
        if not isinstance(items, list):
            raise WarehouseError("response has no 'items' list")
        return items

    def list_project_codes(self) -> list[str]:
        """All project codes. No total exists and the server silently clamps `limit`, so the page
        size is the FIRST page's length; stop on an empty page or one shorter than that."""
        codes: list[str] = []
        offset = 0
        page_size: int | None = None
        for _ in range(self._max_pages):
            items = self._get_page(offset)
            if not items:
                return codes
            if page_size is None:
                page_size = len(items)
            for row in items:
                code = row.get("code") if isinstance(row, dict) else None
                if isinstance(code, str) and code and code not in codes:
                    codes.append(code)
            if len(items) < page_size:
                return codes
            offset += len(items)
        raise WarehouseError(f"paging did not terminate after {self._max_pages} pages")
