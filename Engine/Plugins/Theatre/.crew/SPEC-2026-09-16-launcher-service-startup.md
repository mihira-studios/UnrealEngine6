# SPEC — launching the MCP server and the agent host from mvl_launcher

Written 2026-09-16 for the launcher work. Every fact below was verified against source or
a running process this session; the "unverified" items are called out as such.

## 1. At a glance

| | MCP server | Agent host |
|---|---|---|
| Component it ships in | **`api`** (`theatre_py/mcp_server/`) | **`agents`** |
| Interpreter | bundled `python` component | bundled `python` component |
| Listens on | `127.0.0.1:8090` | `127.0.0.1:8080` |
| Entrypoint | `python -m theatre_py.mcp_server.server` | `uvicorn server.app:app --port 8080` |
| Working directory | the dir **containing** `theatre_py` | the `agents` component root |
| Needs Theatre running? | **No** to start; yes to be useful | **No** to start; yes to answer a prompt |
| Plain HTTP health | **NONE — see §6** | `GET /healthz` |

Both are optional to the editor: Theatre runs fine without either. Neither should be able
to block or fail the editor's startup.

## 2. Deployed layout is NOT the dev layout

Everything in this session ran from a dev checkout (`C:\dev\python`). The launcher runs
against the component tree, which is shaped differently.

From `C:\deployments\packaging\release.spec.json`:

- **`api`** — `injectPythonPath: true`. The launcher already sets `THEATRE_PY_API` to
  `api\<ver>`, and the package nests as `api\<ver>\theatre_py\__init__.py`. So the MCP
  server's working directory is **`api\<ver>`** — the directory containing `theatre_py`,
  exactly as its own module docstring requires.
- **`agents`** — `runsUnder: python`, `entrypoint: server.app:app`, `port: 8080`. The spec
  already anticipates the launcher running this one.
- **`python`** — a platform part, `pythonVersion: 3.11.9`. This is the interpreter for both.

**GAP: there is no run declaration for the MCP server.** `agents` has `entrypoint` and
`port`; nothing does for the MCP server, even though its code ships inside `api`. Either
add an equivalent block to `api`, or declare a separate service entry. Decide this before
wiring, because it determines whether the MCP server's version tracks `api` (it should —
that is where its code lives).

## 3. MCP server

```
cwd : <install>\api\<ver>
cmd : <install>\python\python.exe -m theatre_py.mcp_server.server
```

### Environment

| Variable | Required | Default | Notes |
|---|---|---|---|
| `THEATRE_TOOLS_JSON` | **YES** | none | `…\Theatre\Content\Python\scripts\theatre_tools.json`. Raises at import naming the variable. |
| `THEATRE_BRIDGE_TOKEN_FILE` | **YES** | none | `%LOCALAPPDATA%\Theatre\.bridge_token`. Raises naming the variable. |
| `THEATRE_MCP_HOST` | no | `127.0.0.1` | Keep loopback. |
| `THEATRE_MCP_PORT` | no | `8090` | |
| `THEATRE_BRIDGE_PORT` | no | `7878` | Must match `UTheatreAgentSettings::ToolBridgePort`. |
| `THEATRE_BRIDGE_TIMEOUT` | no | `600` | Seconds. Matches the chat panel's own timeout. |

Both REQUIRED variables deliberately have **no default** and raise naming themselves. Treat
a non-zero exit within ~2s as a configuration error and surface the stderr verbatim — it is
already a usable message.

### Python dependencies

`mcp`, `httpx`, **and `usd-core`**. The pxr dependency is not obvious from the mcp_server
imports — it arrives transitively through `theatre_py.python.utils` — but it is real:
importing the server loads `pxr` (verified). Do not size this as a lightweight service.

### Startup is not instant

Import registers 104 generated tools and 10 skill prompts before the socket opens. Poll for
readiness; do not assume the port is live the moment the process starts.

## 4. Agent host

```
cwd : <install>\agents\<ver>
cmd : <install>\python\python.exe -m uvicorn server.app:app --host 127.0.0.1 --port 8080
```

**Never pass `--reload`.** The app holds `state.stage_path`, conversation history and
pending clarifications in memory; a reload silently drops a user's in-flight clarification.

### Environment — pass as REAL environment variables, not a .env file

`core/config.py` reads `mvl_agents/.env` via pydantic-settings, but **process environment
variables take precedence**. For a launcher-managed service, set them in the environment and
ship no `.env` at all: one source of truth, nothing to drift, nothing to leave a key on disk.

| Variable | Required | Default | Notes |
|---|---|---|---|
| `ANTHROPIC_API_KEY` | **YES** | `""` | Passed explicitly to the client, so the SDK's own credential chain never runs. Empty = `TypeError` at the first LLM call, not at startup. |
| `THEATRE_PYTHON_PATH` | **YES** | `""` | `…\Theatre\Content\Python`. `ensure_theatre_importable()` raises at import. |
| `THEATRE_PY_API` | **YES** | `""` | `api\<ver>` — the same value the launcher already computes. |
| `LLM_PROVIDER` | no | `anthropic` | or `openrouter` (+ `OPENROUTER_API_KEY`). |
| `TOOL_BACKEND` | no | `direct` | **Set to `mcp`.** SetDesg *requires* it and raises otherwise. |
| `THEATRE_MCP_URL` | no | `http://127.0.0.1:8090/mcp` | Must track `THEATRE_MCP_PORT`. |
| `THEATRE_PROJ_ROOT` | for SetDesg | `""` | `UTheatreStageSettings::RootPath` — the LOCAL project tree, **never** `PROJECTS_ROOT_DIR`/`T:`. |
| `THEATRE_PROJ_NAME` | for SetDesg | `""` | e.g. `bb3`. |
| `THEATRE_KIT_ROOT` | for SetDesg | `""` | `…\Theatre\Content\BlockoutKit`. |
| `THEATRE_KIT_VERSION` | for SetDesg | `""` | From `kit.json`. |
| `DEFAULT_EDIT_LAYER_NAME` | no | `shot_edit.usda` | See §8 — the default is wrong for a scene stage with no shot. |
| `{DUNIA,NIEPCE,LUMIERE,JEEVES,SETDESG}_MODEL` | no | `claude-sonnet-4-6` | |
| `LANGSMITH_*` | no | off | Tracing only. |

The four `THEATRE_PROJ_*`/`KIT_*` values are **not discoverable from any tool** — SetDesg
refuses to run without them rather than infer a path, because a wrong `proj_root` aims a
previz payload at the managed network store instead of the project tree.

### Python dependencies

`fastapi`, `uvicorn`, `httpx`, `pydantic`, `pydantic-settings`, `langgraph`,
`langchain-core`, `langchain-anthropic`, `langchain-openai`, **`langchain-mcp-adapters`**,
`anthropic`, `usd-core`.

**`langchain-mcp-adapters` is missing from `pyproject.toml`** and is the MCP backend's one
hard dependency. Do not derive the install list from that file — its other pins are stale
too (it declares `langgraph ^0.2` and `anthropic ^0.34` against far newer working
versions). Pin from a known-good `pip freeze` instead.

## 5. Start order

```
Theatre (bridge :7878)  ->  MCP server (:8090)  ->  agent host (:8080)
```

Neither service *needs* its predecessor to start — both come up and fail per-call — but this
order avoids a first-request failure:

- The MCP server checks the bridge per call, so it starts fine without Theatre.
- The agent host caches the MCP tool list **once per process** on its first use. If the MCP
  server is down at that moment, the failure persists for the life of the host.

That cache is the reason for the ordering. Gate each step on the readiness check below
rather than on a fixed sleep.

## 6. Health checks

| Service | Check |
|---|---|
| Theatre bridge | `GET http://127.0.0.1:7878/healthz` |
| Agent host | `GET http://127.0.0.1:8080/healthz` |
| MCP server | **none exists** |

**The MCP server has no plain HTTP health route.** `theatre_health` is an MCP *tool*, so
calling it requires a full protocol handshake — far too heavy for a liveness poll.

Two options, in order of preference:

1. **Add one.** FastMCP supports a custom route; a `GET /healthz` returning 200 alongside
   the `/mcp` endpoint is a few lines in `server.py`. *(Unverified against the installed
   FastMCP version — confirm the decorator exists before promising it.)*
2. **TCP connect to 127.0.0.1:8090.** Proves the socket is bound, which is the thing the
   ordering in §5 actually depends on. Weaker, but needs no code change.

Do not poll by opening an MCP session: it is expensive and it will list 104 tools each time.

## 7. Shutdown

Both are plain processes; terminate and wait. Neither holds a lock or a file handle that
needs draining — the MCP server is stateless between calls, and the agent host's state is
in-memory and intentionally discardable.

**One caveat:** killing the agent host mid-request loses any pending clarification for that
conversation, so a user answering a proposal gets "no pending clarification" on their reply.
Prefer draining an in-flight `/chat` over killing it, if the launcher can tell.

## 8. Failure modes worth detecting

| Symptom | Cause | Fix |
|---|---|---|
| MCP exits ~immediately, stderr names a variable | `THEATRE_TOOLS_JSON` or `THEATRE_BRIDGE_TOKEN_FILE` unset | Surface stderr verbatim; it is already correct. |
| `SetDesg cannot run: THEATRE_PROJ_ROOT unset` | session params missing | §4 table. |
| Agent host raises on import re `THEATRE_PYTHON_PATH` | unset | §4 table. |
| `TypeError: Could not resolve authentication method` at first prompt | `ANTHROPIC_API_KEY` empty | Not caught at startup — consider a launcher-side preflight. |
| `add_assembly_part` returns `{'ok': False, 'result': ''}` | `THEATRE_BLOCKOUT_KIT_DIR` unset **in the editor's environment** | The handler runs inside Unreal, so this must be set for **Theatre.exe**, not for either service. Set it where the launcher spawns the editor. |
| `[dunia] tool backend=mcp — 3/14 tools from MCP` | tool-name drift | Low N means a split brain — reads hitting disk while writes hit the editor. |
| `Edit layer 'shot_edit.usda' NOT found in layer stack` | `DEFAULT_EDIT_LAYER_NAME` default vs a scene stage with no shot | Set per project, or create a shot. |

## 9. Open decisions for the launcher owner

1. **Where the MCP server's run declaration lives** (§2). Its code ships in `api`, so its
   version should track `api`.
2. **Whether to add `GET /healthz` to the MCP server** (§6). Recommended.
3. **Whether the services are supervised or fire-and-forget.** They are optional to the
   editor, so a crash must degrade the chat panel, never the editor. Consider restart-once
   then surface, rather than a restart loop — both fail fast and loudly on config errors,
   and a loop would hide that.
