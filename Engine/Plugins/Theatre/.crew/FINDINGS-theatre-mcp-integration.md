# Findings — hooking the new `theatre_mcp` into Theatre

**Date:** 2026-09-14. **Author:** this session. **Status:** findings + a recommendation.
**Nothing here is a lead ruling.** Every judgment below is mine unless it cites a `file:LINE`.
Read from source this session; no builds, no git operations.

## There are now THREE routes into Theatre's dispatch, not one

| # | Route | Surface | Tool names | Where |
|---|---|---|---|---|
| 1 | `theatre_py/tools/theatre_mcp_shim.py` | **103** tools (whole generated spec) | **bare** (`add_camera`) | MCP **stdio**, registered local-scope for `C:/dev/UnrealEngine` |
| 2 | `theatre_py/mcp_server/` (NEW, teammate) | **18** hand-written tools | **`theatre_`-prefixed** (`theatre_add_camera`) | MCP **HTTP**, FastMCP, port 8090 |
| 3 | `theatre-agents/.../dunia/theatre_bridge/dispatch.py` | direct, no MCP | n/a | its own HTTP client to `/exec` |

Routes 2 and 3 each carry their **own copy** of the bridge client. They are near-duplicates.

## What already lines up (verified, no work needed)

- **Port.** `bridge.py:24` defaults to `7878`; `TheatreAgentSettings.cpp:7` is `ToolBridgePort(7878)`. Match.
- **Auth header.** `bridge.py:88` sends `X-Theatre-Bridge-Token`; `TheatreAgentBridge.cpp:324` reads
  `x-theatre-bridge-token`. HTTP headers are case-insensitive. Match.
- **Wire shape.** `{"cmd", "args": [], "kwargs": {...}}` — matches `/exec` exactly.
- **`ok=false` handling.** `bridge.py:66-68` treats a 200-with-`ok:false` as a failure. This is
  **correct and non-obvious** — the plugin reports command-level failure inside a 200, so without it
  a rejected write returns `None` and reads as "did nothing" rather than "failed". Good catch by
  whoever wrote it; route 1's shim should be checked for the same.

## Blocker 1 — the default token path is dead, in BOTH new repos

`mcp_server/bridge.py:18-20` and `theatre-agents/.../dispatch.py:71` both default to:

    C:\Theatre\engine\2.2.0\Engine\Plugins\Theatre\Tools\AgentHost\.theatre_bridge_token

That is the **deprecated AgentHost path**. The shipped C++ moved off it deliberately —
`TheatreAgentBridge.cpp:125-133` resolves `FPlatformProcess::UserSettingsDir() / "Theatre" /
".bridge_token"`, i.e. `%LOCALAPPDATA%\Theatre\.bridge_token`. Note the **filename also differs**
(`.bridge_token`, not `.theatre_bridge_token`).

Consequence: `bridge_headers()` returns `{}`, the bridge answers 401, **every call fails** until
`THEATRE_BRIDGE_TOKEN_FILE` is set. The failure is at least loud (401), not silent.

**Fix (cheap):** set `THEATRE_BRIDGE_TOKEN_FILE=%LOCALAPPDATA%\Theatre\.bridge_token`, and change
both defaults to derive from `UserSettingsDir` rather than a hard-coded engine-versioned path. A
default that encodes `engine\2.2.0` is stale by construction at the next engine bump.

## Blocker 2 — tool names collide with ADR 50, and this breaks all five previz skills

ADR 50's whole thesis is that **the tool-name string IS the transport contract** — skills, permission
rules and hook matchers all key on it.

- Route 1 / `theatre_tools.json`: **bare** names (`get_scene_snapshot`).
- Route 2: **`theatre_`-prefixed** (`theatre_get_scene_snapshot`).

The five shipped `SKILL.md` files reference **29 distinct tool names, all bare** (verified verbatim
against `theatre_tools.json`; zero `lib.`-qualified references). **Under route 2, every one of those
references misses.** Skills would fail as "no such tool", which is at least loud.

Three of route 2's tools also break its own prefix convention: `validate_stage`, `check_prim_exists`,
`compute_camera_look_at_ue`.

**This is the one-way door.** Pick the spelling now, before more skills or permission rules are
written against either.

## Blocker 3 — 18 tools vs 103: the previz pipeline cannot run on route 2

Route 2's 18 tools do **not** include any of: `ensure_dprim`, `create_assembly_draft`,
`add_assembly_part`, `place_assembly_draft`, `flatten_assembly`, `publish_assembly`,
`list_blockout_tags`, `plan_blockout_sweep`, `apply_blockout_sweep`, `get_stage_bounds`,
`get_bounds_centroid`, `check_camera_los`.

That is the entire set-design/previz feature. A curated surface is a defensible choice — it is the
`atomic-first` argument in reverse, and 103 tools is a lot of context — but as it stands **route 2
cannot drive the work this track exists to deliver.**

## Blocker 4 — the read/write split is a SPLIT BRAIN, and this one fails quietly

This is the finding I would act on first.

- `tools_write.py` — **7** `exec_call`s. Writes go over the bridge, into the **editor's live stage**.
- `tools_read.py` — **zero**. Every read `import`s `theatre_py` and runs **in the server process**,
  composing **its own stage from disk**.

`bridge.py:5-8` documents this ("unlike this server process, which composes its own stage from
disk"), so it is a known choice, not an oversight. But combine it with Theatre's authoring model:

- Most atomics **deliberately do not save** (house no-save contract).
- `utils/layer_registry.py` **pins layers in the editor process** so chained no-save atomics
  accumulate in memory.

Therefore: **write → read returns the PRE-WRITE state.** No error, no warning, plausible-looking
numbers. An agent that places a prim and then measures it gets the old answer and proceeds on it.
That is exactly the silently-incorrect class this project keeps getting bitten by (ADR 45's scale
permutation, the M3 layer-registry loss, `is_facing`'s inverted axis).

`theatre_save_root_layer` is exposed, so the workaround is write → save → read. But that **inverts
the no-save contract**: it forces a disk write after every mutation purely so the reader can see it.

**My recommendation: route reads through `/exec` as well.** It costs a localhost round-trip and
removes the entire failure class. If in-process reads must stay for speed, they should at minimum
refuse to answer when the editor holds unsaved state for that layer — a loud failure instead of a
quiet wrong number.

## Recommended shape

1. **One bridge client, not three.** Promote `mcp_server/bridge.py` to a shared module and have
   `theatre-agents` import it. The duplicated stale token path is what a single copy prevents.
2. **Settle the tool-name spelling under ADR 50 before anything else.** My call, if it is mine to
   make: keep the **bare** generated names. They are what `theatre_tools.json` publishes, what the
   five skills already use, and what the future C++ server must reproduce. Route 2's prefix buys
   disambiguation that MCP's own server namespacing already provides.
3. **Generate route 2's tool list from `theatre_tools.json`** rather than hand-writing 18 wrappers.
   Hand-written wrappers drift — `add_assembly_part`'s docstring was found five weeks stale once
   already. If a curated subset is wanted, curate by an allowlist over the generated spec.
4. **Close the split brain** (blocker 4) before any agent runs a measure-after-write workflow.
5. **Then retire route 1's shim** — it says so itself: *"This file dies the moment the separate-repo
   MCP server serves the same tool list."* It does not serve the same list yet, so it stays for now.

## Open question I could not settle from source

Whether the curated 18 is a deliberate v1 scope or simply how far the teammate got. That changes
whether item 3 is "generate them all" or "grow the allowlist". Worth one question to them.

---

# IMPLEMENTED 2026-09-14 — all four rulings applied

Lead ruled all four blockers the same day. What landed:

| Ruling | Change | File |
|---|---|---|
| 1 — close the split brain | Every stage-touching tool now dispatches through `/exec`. The in-process read path is gone. | `mcp_server/tools_generated.py`, `tools_read.py` |
| 2 — keep names bare | Tool names come from `theatre_tools.json` verbatim. Zero `theatre_`-prefixed tools remain (except the server's own `theatre_health`, which is not a theatre_py handler and collides with nothing). | `tools_generated.py` |
| 3 — no stale token default | `_DEFAULT_TOKEN_FILE` removed in **both** repos. `THEATRE_BRIDGE_TOKEN_FILE` is now required. | `mcp_server/bridge.py`, `theatre-agents/.../theatre_bridge/dispatch.py` |
| 4 — include the previz work | Whole surface generated from the spec: **104 tools**, every previz handler included. | `tools_generated.py` |

**Verified:** 108 tools exposed (104 generated + 3 composites + `theatre_health`), no duplicates,
no prefixed leftovers, `set_prim_transform` schema intact. `theatre_py` suite: **360 passed**.

**Design notes worth keeping**

- *Generated, not hand-written.* `mcp.add_tool` derives each schema by introspecting the
  signature, so each tool is compiled as a real `async def` rather than a `**kwargs` closure —
  a closure would publish a tool that accepts anything and documents nothing.
- *`x-pxr-type` is what made generation possible.* The spec's `$defs` carry `x-pxr-type`
  (`quatf`, `vec3`), so the generated wrapper stamps `__type__` automatically. Without that the
  hand-written wrappers would have been irreplaceable, because typed USD args would have had to
  be encoded per tool.
- *Bare name on the MCP surface, namespaced `lib.cmd` on the wire.* A bare stem present in two
  libs is ambiguous and `theatre_dispatch` raises on it. The name is the contract; the wire
  spelling is internal.
- *Missing env var raises; missing token FILE still returns `{}`.* A 401 for an unset variable
  would report "auth failed" for what is really "you did not set the variable".
- *One legitimate in-process exception:* `compute_camera_look_at_ue` touches no stage, so there
  is no stage state for it to be stale about.

**NOT done — needs the lead**

1. **Nothing has been exercised against a live editor.** Registration is proven; the `/exec`
   round-trip is not — no editor was running. This needs a real run before it is trusted.
2. **The C++ bridge change is still UNCOMPILED** (token path move). Until it is built, the
   shipped binary may still read the old location.
3. **Route 1 can now be retired.** `tools/theatre_mcp_shim.py` states its own delete trigger:
   *"This file dies the moment the separate-repo MCP server serves the same tool list."* It now
   does, under identical bare names. Both cannot be registered as `theatre` at once. Decide which
   one the client points at.
4. **Route 3 (`theatre-agents`) was not migrated** onto the MCP server — it keeps its own
   `dispatch.py`. Only its stale token default was fixed. Consolidating it onto the shared bridge
   client is the remaining duplication.
