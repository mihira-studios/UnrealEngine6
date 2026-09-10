# Brief: Theatre MCP — editor-hosted C++ MCP server

**Status:** approved brief, awaiting architecture. Not yet dispatched to the orchestrator.
**Authored:** 2026-09-08. Source: `/coding-crew:ideate` session (adversarial, hard tier).
**Prior art read during ideation:** `Engine/Plugins/Experimental/ModelContextProtocol` (Epic, 6
modules, ~90 source files, 3 of them test modules) and its `ToolsetRegistry` dependency;
`Source/TheatreAgentBridge`; `Tools/AgentHost/theatre_mcp/{server,wire}.py`;
`Tools/AgentHost/ARCHITECTURE.md`; `Content/Python/scripts/theatre_tools.json`.

---

## Problem

Theatre's agent surface today is `Tools/AgentHost/theatre_mcp/server.py`: a Python **stdio** MCP
server that reads the generated `theatre_tools.json` (88 tools, 118 KB), stamps `__type__`
envelopes (`wire.py`), and POSTs to `TheatreAgentBridge` `/exec`. Two things break against the
product intent — *users connect to Theatre via their agent of choice*:

1. **stdio cannot serve it.** One client, client-launched process. There is no editor-hosted
   endpoint a third-party MCP client can be pointed at.
2. **The flat 88-tool catalog is a product defect, not merely a cost.** ~30k tokens of schema in
   the customer's context every turn. Epic's Unreal MCP, loaded in the *same client*, presents
   **three** tools (`bEnableToolSearch` defaults true) and discovers the rest on demand. Side by
   side, Theatre is the server bloating the customer's context.

Evidence the second consumer is real and not aspirational: `theatre-mcp` is a published console
entry point in `Tools/AgentHost/pyproject.toml`; `ARCHITECTURE.md` names "MCP-only mode" (§ skill
memory) and "users who only run the MCP server" (dependency-extras rationale), and deliberately
holds the stdio server unchanged through the LangChain refactor.

## Goals

- Editor-hosted MCP server in **C++**, spec-compliant enough for Claude Desktop / Claude Code /
  Cursor **and** Jeeves as clients.
- Tool catalog **derived from `theatre_tools.json` at startup** — a new Python handler appears over
  MCP after regeneration, with no C++ edit and no rebuild.
- **Progressive disclosure**: `list_toolsets` / `describe_toolset` / `call_tool` over the five
  existing libs (`primlib`, `stagelib`, `animlib`, `querylib`, `assetlib`).
- **Server-side HITL confirmation** before any stage-mutating tool executes.
- **Per-caller authorization with scopes.**
- **Zero production dependency** on Epic's `ModelContextProtocol` / `ToolsetRegistry` plugins.

## Non-goals (explicitly out of scope for v1)

- SSE / progress notifications. Epic's own server returns **405 on GET** — there is no persistent
  server-push channel — and streams only as a POST response body when a `progressToken` is
  present. `notifications/cancelled` is an ordinary POST, so cancellation survives the cut.
- `resources/*` (e.g. scene snapshot as a resource URI) — v2.
- Adopting `UToolsetDefinition` / `UAgentSkill`, or any reflection-derived tool authoring.
- Proxying to, linking against, or shipping Epic's MCP plugin **in production, ever**.
- Hand-authored per-tool C++ classes.
- Retiring the Python stdio server before the C++ path reaches parity.
- Non-loopback / remote binding.

## Users & key scenarios

- **Jeeves (primary).** The in-house orchestrator, acting as a **multi-server MCP client**. It
  connects to Theatre MCP; in dev only, also to Unreal MCP. Theatre MCP has no knowledge of
  Unreal MCP and never calls it.
- **Third-party MCP client (product).** Same machine. Connects to Theatre MCP, gets the
  progressive tool surface, and hits the editor's HITL confirmation on mutating calls.
- **Dev-time capability discovery.** Unreal MCP is configured alongside as a distinctly-labelled
  **dev-only** server. Anything Jeeves reaches for there is a missing Theatre feature; it is
  recorded and then **ported to Theatre MCP as a native tool** shaped to Theatre's workflows.
  Feeds the existing pipeline: `CapabilityGap` (`ProposalKind.CAPABILITY_GAP`,
  `agents/schemas/planning.py`) → `Tools/AgentHost/_capability_requests/`, which already holds 16
  real records from May 2026 (niepce, dunia, ollie, marco).

## Constraints

- C++, editor-only. Must load in **Theatre.exe** — an *Editor* target, so plugins gate on
  `DisableEnginePluginsByDefault` and the fix is `EnablePlugins` in `Target.cs`. Theatre.exe also
  **skips `EditorInit()`**, so anything UnrealEd registers there is silently absent.
- UE's `HTTPServer` has **no chunked-transfer path**; streaming requires
  `EHttpServerResponseFlags::MultipleWriteStream | HasAdditionalWrites` (Epic's mechanism, worth
  reading if/when SSE is added).
- Every tool call must hop to the **game thread** — Python and USD are not thread-safe.
- `TheatreAgentBridge`'s existing dependencies (`HTTPServer`, `Json`, `JsonUtilities`, `Sockets`,
  `Projects`, `DeveloperSettings`, `PythonScriptPlugin`, `Theatre`) already cover this work —
  **no new module dependencies required.**
- The listener bind address comes from the **global** `[HTTPServer.Listeners]` config, shared with
  Remote Control and every other `FHttpServerModule` consumer → verify the peer is loopback
  per request, as `/exec` already does.
- `theatre_tools.json` is generated by `scripts/tools/gen_theatre_api.py` and committed; the
  dispatcher requires the `THEATRE_PY_API` env var (handler libs live in the external
  `theatre_py` repo, not in this plugin).
- **`gen_theatre_api` must emit new metadata** — read-only vs mutating, and toolset grouping.
  This is on the critical path: the C++ cannot be finalised before the artifact shape is fixed.
- Epic ships **no authentication** in its MCP server: no `Authorization`, no bearer, no token, no
  peer check. `ValidateOriginHeader` explicitly allows any request with **no** `Origin` header —
  i.e. every non-browser client — so it is DNS-rebinding defence only. Nothing to copy; the
  existing `/exec` bridge (fail-closed token, constant-time compare, raw-IP loopback check) is
  already more hardened than the thing being modelled.

## Key decisions & rationale

- **Own C++ server; no Epic dependency in prod.** The MCP surface *is* the product API and cannot
  have its lifecycle owned by an experimental, `NoRedist`, `EnabledByDefault: false` plugin that
  already deprecated one tool-authoring path (`UModelContextProtocolToolLibrary`) within a single
  version. *Effectively one-way (public product contract) — **decided**.*
- **Jeeves is a multi-server MCP client; Theatre MCP knows nothing of Unreal MCP.** Proxy and
  catalog-passthrough designs were considered and **rejected**: proxying binds you to Epic's
  churning *tool catalog* (a far larger and less stable surface than the `IModelContextProtocolTool`
  interface, and now routed through a second experimental plugin), and converts what would be a
  build-time compile error into a runtime failure in front of a customer. *Two-way door.*
- **Unreal MCP is a dev-time discovery instrument only**, never a production dependency. Gaps it
  reveals are ported to Theatre MCP as native tools compatible with Theatre's workflows.
  *Two-way door.*
- **Catalog is schema-driven from `theatre_tools.json`, not hand-authored.** Hand-authoring 88 C++
  tool classes would reintroduce the `_REGISTRY` + thin-wrapper pattern that CLAUDE.md states is
  gone, and would make every new Python handler require a C++ edit and a rebuild — destroying the
  filesystem auto-discovery property (`_build_index()`) that was deliberately built. `wire.py`'s
  `__type__` stamping becomes ~100 lines of C++ walking `$defs` / `$ref` in the same artifact.
  *One-way-ish (defines the tool contract) — **decided**.*
- **POST-only v1, no SSE.** Matches what Epic actually shipped, removes the hardest engine-level
  work, and leaves cancellation intact. *Two-way door.*
- **Auth: connect-time editor approval with scopes (primary) + static token (headless).**
  `clientInfo.name` / `version` from `initialize` is **self-asserted by the client** and worthless
  for authorization. A pre-provisioned secret cannot be pushed into a customer's client config
  without making them hand-edit JSON, which kills "agent of choice."
  *ONE-WAY DOOR — recommended, **not yet ratified by the lead**.*
- **New `TheatreMcp` module vs. extending `TheatreAgentBridge`.** Leaning a new module for
  independent product versioning and room for `resources/*`; extending is less work and inherits
  security code that has clearly been through review. *Two-way door — architect's call.*

## Risks & open questions

- **KILL SHOT — HITL.** If mutating tools execute unconfirmed for a foreign client, this ships the
  exact failure already on record ("cameras went bad without it"). It requires a read-only/mutating
  classification that **does not exist today and cannot be derived from the lib name** —
  `querylib` is read-only, but `primlib` / `stagelib` / `animlib` all mix reads and writes. If that
  classification is not trustworthy, the product is not safe to expose.
- **The auth model is the one-way door.** Once customers have configured a scheme, changing it
  breaks every installation. Must be ratified before the wire contract is frozen.
- **Dev-only Unreal MCP silently becoming permanent**, with Jeeves developed against tools prod
  does not have. Mitigation (process, not build): register it as a distinctly-labelled dev-only
  server and emit a `CapabilityGap` record on every call routed to it, so the port backlog
  generates itself and "does prod Jeeves depend on an unported tool?" is a query, not a hope.
- **No progress notifications.** Long calls (`flatten_stage_for_clip`, clip regeneration) may
  exceed third-party client timeouts. Trigger to revisit: the first real timeout report.
- **`gen_theatre_api` expansion blocks the C++.** Sequence the Python metadata work first.
- **Unknown:** what `NoRedist` permits for the *dev* workflow. Moot for prod under this plan;
  confirm before telling anyone outside the studio to enable Epic's plugin.
- **Open:** does the in-editor chat panel (`STheatreAgentChat` / `STheatreViewportAgentChat`)
  migrate onto MCP, or stay on the NDJSON `ChatBackendUrl` path? Affects whether MCP needs
  streaming sooner than v2.

## Acceptance criteria

- Claude Desktop (or Code / Cursor) configured against `http://localhost:<port>/mcp` completes
  `initialize`, and `tools/list` returns **three** tools, not 88.
- `describe_toolset("primlib")` returns valid JSON Schema for its tools; `call_tool` executes one
  end-to-end through `theatre_dispatch` and returns a result.
- A typed-USD argument (`Gf.Vec3f` / `Gf.Quatf` / transform) round-trips correctly through the C++
  stamping layer — parity with `theatre_mcp/wire.py`, verified against `tests/test_wire.py`.
- Adding a handler to `theatre_py/python/primlib/` and regenerating makes it callable over MCP
  **with no C++ change and no rebuild**.
- A mutating tool call from a third-party client raises an in-editor confirmation and does not
  touch the stage until approved; declining returns a clean MCP error.
- An unauthorized / unapproved client is rejected fail-closed; a non-loopback peer is rejected; a
  request carrying a foreign `Origin` is rejected.
- `notifications/cancelled` aborts an in-flight call.
- Two clients (Jeeves + a third-party) hold concurrent sessions without cross-talk.
- Jeeves runs against the C++ server with no regression versus the stdio server.

## Suggested next step

Hand to **orchestrator → architect** for system design and ADRs, sequencing the `gen_theatre_api`
metadata work ahead of the C++ module.

Disciplines: **Unreal C++** (primary — transport, sessions, auth, HITL, game-thread dispatch);
**Python** (`gen_theatre_api` metadata: read/write classification + toolset grouping; keep
`wire.py` as the parity oracle); **QA** (wire round-trip parity, auth fail-closed matrix,
concurrent sessions).

Per standing process, agents do not build — builds and visual QA are the lead's.

---

### 2026-09-09 — Mutation classification for the blockout tag-resolve sweep handlers (docs 42–45)

Scoped note, added during the docs pass for the blockout-primitives feature. Does not amend the
brief's design; records the classification this brief's kill-shot (HITL, above) requires once
`gen_theatre_api` grows the read-only/mutating metadata:

| Handler | Classification |
|---|---|
| `querylib.list_blockout_tags` | **read-only** |
| `querylib.plan_blockout_sweep` | **read-only** |
| `stagelib.apply_blockout_sweep` | **MUTATING** — requires confirmation |

`plan_blockout_sweep` returns a `plan_token`. That token is a plan-**freshness** guard only — it is
a hash of the stage's blockout state at plan time, and `apply_blockout_sweep` refuses a plan whose
stage has moved underneath it. **It is not a consent gate.** Nothing in `theatre_py` stops a caller
from calling `plan_blockout_sweep` and then immediately calling `apply_blockout_sweep` with the
token it just received — the token is data the caller already holds, and no amount of hashing turns
"the stage hasn't changed" into "a human approved this write." The actual HITL gate this brief's
kill-shot requires has to live in the editor's confirm dialog or in this server's read/write
classification (the table above) — not in the plan/apply split.
