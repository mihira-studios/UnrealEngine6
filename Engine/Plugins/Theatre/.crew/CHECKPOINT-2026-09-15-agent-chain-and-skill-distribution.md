# CHECKPOINT — 2026-09-15. Chat panel → agent host → Theatre works. Skill distribution decided.

Two things this session: the in-editor chat chain was made to work end to end (13 bugs, 3
repos), and "where do skills live so they reach Claude Code, SetDesg and a third-party MCP
client" got an answer derived from the existing release spec.

## 1. The chain, as it actually is

```
STheatreViewportAgentChat (UE, async HTTP, NDJSON)
  -> ChatBackendUrl http://localhost:8080/chat   (theatre-agents, FastAPI/uvicorn)
     -> TOOL_BACKEND=mcp     -> MCP server :8090/mcp -> /exec :7878
     -> TOOL_BACKEND=direct  -> /exec :7878 directly
```

The chat panel NEVER speaks MCP. It only knows `ChatBackendUrl`. `TOOL_BACKEND`
(`core/config.py`, default `direct`) selects the lower half.

Environment facts that cost time: `.env` is at `theatre-agents/mvl_agents/.env`, NOT the repo
root (`config.py` resolves `__file__.parent.parent`). uvicorn runs on system Python
`C:\Python\Python313`, not `theatre-agents/.venv`. `pyproject.toml` is fiction — stale pins,
and it never declared `langchain-mcp-adapters` at all, the MCP backend's one hard dependency.

## 2. Bugs fixed (all verified against a live editor)

| # | Bug | Where | Note |
|---|---|---|---|
| 1 | 9 MCP tool names still `theatre_`-prefixed vs ADR 50 bare names | theatre-agents, 3 files | every write raised "does not expose" |
| 2 | bridge timeouts 30s vs chat panel 600s | `bridge.py`, `dispatch.py` | now `BRIDGE_TIMEOUT_SECONDS`, env-overridable |
| 3 | no `.env` at all | `mvl_agents/.env` | created; `.env.example` stale on 3 counts |
| 4 | API key pasted into `.bridge_token` | `%LOCALAPPDATA%\Theatre` | restored 64-hex in place, preserving ACL |
| 5 | Jeeves routed ALL scene reads to the `mr_data` stub | `jeeves/system_prompt.py` | prompt gave mr_data "scene registry" |
| 6 | `langchain-mcp-adapters` not installed | system python | also absent from pyproject |
| 7 | `stage_file_path=` kwarg; handlers take `stage_path` | `read_scene.py`, `validate.py` ×4 | broke BOTH backends |
| 8 | `/exec` results are repr-wrapped | 3 sites, 2 repos | see below |
| 9–12 | `tools_read.py` composites | `validate_stage`, `check_prim_exists` | see below |
| 13 | only **3 of 14** tools swapped to MCP → reads ran locally against disk | `dunia/tools/theatre_read.py` | **the ADR 50 split brain**, see section 8 |

### The repr wrap (bug 8) — root cause, still unfixed in C++

`TheatreAgentBridge.cpp:48` runs `theatre_dispatch('<b64>')` as an EXPRESSION, so
`Ex.CommandResult` (:60) is the **repr()** of the JSON string theatre_dispatch returned. Every
`/exec` result on every path arrives quote-wrapped: `'{"a":1}'`, `'[]'`, `'C:/path'`.
`json.loads` dies at char 0 — which reads as "empty response", not "extra layer".
`theatre_dispatch.py:33` already documents that the C++ receives it "no quote", so the C++
violates a contract its Python half states.

Worked around in Python (lead ruling: both clients, no build) via `_unwrap_command_result` in
`theatre_py/mcp_server/bridge.py` and `theatre-agents/.../theatre_bridge/dispatch.py`, plus
applied at `server/app.py`'s stage-path resolver, which was storing `'C:/...'` WITH quotes into
`state.stage_path`. The helper only unwraps when char 0 is a quote, so it is a no-op once the
C++ is fixed and can be deleted at leisure. **THE C++ FIX IS STILL OWED.**

### tools_read.py (bugs 9–12)

`bridge.exec_call` returns the JSON STRING theatre_dispatch produced, never a parsed object.
Both composites indexed it directly. Fixed with `_decoded()`. Two of the four were SILENT:
`validate_stage` reported `passed: False` on every clean stage (`not '[]'` is False), and
warned "no focalLength set" on every camera (the snapshot key is `focal_length_mm`).

## 3. The pattern worth remembering

**The bugs were stacked, not parallel.** Routing sent scene reads to a stub → hid the wrong
kwarg name → hid the repr wrap → hid the composite bugs. Each fix exposed the next. The
assumption "direct works, MCP is the risky new thing" was WRONG: the read path had never
completed on either backend, so the A/B switch was never testing anything. **When a path has
never run green, "the old way works" is unverified, not evidence.**

Five of the thirteen returned confident, well-formed, WRONG answers rather than failing. This
surface fails quietly by default.

## 4. Skill distribution — DECIDED

Problem: the 5 previz skills (1334 lines, `Theatre/.claude/skills/`) are Claude Code-only.
`.claude/` will not survive BuildUAT — confirmed, there are ZERO `RuntimeDependencies` in any
Build.cs. They must reach Claude Code, SetDesg, and third-party MCP clients (GPT Astra).

**Decision: canonical copy moves to `theatre_py/skills/`, shipping in the `api` component.**

Derived from `C:\deployments\packaging\release.spec.json`, not invented:

- `engine` — 30GB whole-platform ship per edit. Disqualified: a skill is pure text, and the
  stated bright line is that only a C++ surface change forces a platform ship.
- `agents` — pinned `platform: "==$PLATFORM"`, AND invisible to a third-party MCP client,
  which connects to the MCP server rather than the agent host. Disqualified.
- **`api`** — `platform: ">=1.0"` (loosest), `injectPythonPath: true`, already resolved
  everywhere via `THEATRE_PY_API`, and it is where the MCP server lives. A skill edit ships as
  an `api` bump with no engine traffic.

Distribution shape:

```
theatre_py/skills/*/SKILL.md        <- ONE canonical copy, ships in `api`
   |- MCP server (same tree) --@mcp.prompt--> SetDesg, GPT Astra, any MCP client
   |- projection --> Theatre/.claude/skills/  <- GENERATED, Claude Code only
```

Claude Code keeps `.claude/skills/` as a projection (junction from `Theatre_Setup.bat`, or a
generated copy at install) because its lazy description-matched loading beats injecting 18k
tokens per turn. Mark the projection generated so nobody edits it and loses the change.

### ONE-WAY DOOR, unratified

**MCP prompt names become a public contract the moment a third-party client binds to them** —
exactly as ADR 50 made tool names the transport contract, which then broke every write in
theatre-agents because it held the old spelling. A GPT client is not in our repo and cannot be
grepped. Settle BEFORE building: the prompt name, whether YAML frontmatter is in the served
payload, and one-prompt-per-skill vs one bundle.

Recommendation: one prompt per skill, named exactly as the directory, frontmatter INCLUDED —
`description` is what any client needs to pick which skill to load, and that is the mechanism
that keeps a 1334-line corpus affordable.

## 5. Open, in priority order

1. **C++ repr unwrap** (`TheatreAgentBridge.cpp:48,60`). Needs a build. The only thing keeping
   two copies of a workaround alive.
2. **`_MCP_WRITE_TOOLS` maps 7 of 108** and does a bare `dict[cmd]` → hard `KeyError`. Nothing
   in the previz surface is reachable from the chat panel. Needs a design call.
3. **`theatre_exec_call` never checks `ok`** — on `direct`, a rejected write is
   indistinguishable from a success. `bridge.py` does check, and says why.
4. ~~Skills move + MCP prompt registration + `.claude` projection~~ — **BUILT 2026-09-15**,
   see sections 7 and 9. One manual cutover step remains (delete the old tracked copy).
4b. **Niepce extraction** — the remaining half of the camera move, see section 9.
4c. **`previz-verification` carries a stale caveat** about `get_prim_basis_vectors` under
    non-uniform scale. It is fixed; the skill tells agents to distrust a working tool.
    See section 10.
5. `USDOperation.operation_type`'s field description lists a LEGACY vocabulary
   (`create_camera_prim`, `set_xformop_*`) that `execute_ops` does not dispatch on. Dunia's
   prompt overrides it (line 205 forbids them), so not live — but it is a trap.
6. `.env.example` stale; `pyproject.toml` does not describe reality.
7. Previz defects re-confirmed live: the Manny ruler contradiction (`kind="queried"` demands a
   PRIM path, the skill mandates a FILE path); `THEATRE_BLOCKOUT_KIT_DIR` unset in the MCP
   server process, so every `add_assembly_part` fails until `kit_source_dir` is passed
   explicitly; mixed kit vintages recorded as one `kit_version`.

## 6. Scene state

`sq02` carries a Mauryan-city blockout: 6 assemblies (68 parts authored) placed 55 times, plus
3 reuses of `stupa_complex`. Census clean — 0 untagged, 0 near-misses, all `draft`. Nothing
published. The street runs +X from origin so `cam_sq02` looks straight down it; the palace
frontage at x=40000 overfills a 35mm frame (60.22° subtense vs 54.44° FOV). A `hero1_1` figure
(not mine) stands at ~(3753, 558) in the street.

## 7. Skill distribution — IMPLEMENTED 2026-09-15

Contract locked (the one-way door in section 4): **one prompt per skill, prompt name ==
directory name verbatim, whole file served including frontmatter, no prompt arguments in v1.**

| File | Role |
|---|---|
| `theatre_py/skills/<name>/SKILL.md` ×5 | canonical corpus; ships in `api` |
| `theatre_py/mcp_server/prompts_skills.py` | discovery, frontmatter parse, contract guard, `register()` |
| `theatre_py/mcp_server/server.py` | registers prompts; `theatre_health` gains `skill_prompts` |
| `theatre_py/tools/project_skills.py` | non-destructive `.claude/skills` projection (junction) |
| `theatre-agents/mvl_agents/core/skills.py` | index / `load_skill` / preamble / LangChain tool |

Verified: 5 discovered with byte-identical bodies; the contract guard raises on a
directory/frontmatter name mismatch; all 5 register and list over a real server; the projection
refuses a real directory (exit 1) and is idempotent; the agent-host loader indexes, loads,
raises on an unknown name, and builds a preamble.

**Measured:** index 2,356 chars (~589 tok) vs corpus 73,243 (~18,310) = **31x**. The hybrid
preamble (previz-scale + blockout-assembly in full, other three as index) is 32,644 chars
(~8,161 tok) = **45% of the corpus**.

`ALWAYS_LOAD = ("previz-scale", "blockout-assembly")` — the two whose absence is silent and
has no mechanical backstop. Rationale is in the `core/skills.py` module docstring; raise that
bar, never lower it.

### Remaining manual steps

1. Commit `theatre_py/skills/` + the three new modules; commit `core/skills.py` in
   theatre-agents.
2. **Cutover:** delete `Theatre/.claude/skills/` from the Theatre repo, then run
   `python -m theatre_py.tools.project_skills --target "<plugin>/.claude/skills"`.
   Until then TWO copies exist and can drift — the script refuses to link over the tracked
   one on purpose.
3. Add that same command as a step in `Theatre_Setup.bat` (guard on `THEATRE_PY_API`).
4. Bump + publish the `api` component. No engine ship.
5. Wire `build_skill_preamble()` + `make_load_skill_tool()` into SetDesg when it exists.
   NOT built — this is the mechanism only.

## 8. Bug 13 — the MCP split brain. Found while reading the camera prompt.

`_resolve_tools()` swaps a local tool for its MCP counterpart BY NAME and silently keeps
the local one on a miss. Measured before the fix: **3 of 14 tools swapped.** All seven
stage-reading tools in `agents/dunia/tools/theatre_read.py` carried the old
`theatre_`-prefixed names and therefore never swapped — the same ADR 50 drift that broke
the writes, in a file nobody had checked.

Consequence on `TOOL_BACKEND=mcp`: **writes went to the live editor while reads composed a
separate stage from disk.** This is verbatim the failure ADR 50 exists to prevent, quoting
`tools_generated.py`:

> EVERYTHING GOES THROUGH /exec (lead ruling 2026-09-14). Including reads. The earlier
> split — writes over the bridge, reads in this process against disk — is a split brain:
> most Theatre atomics deliberately do not save, and `layer_registry.py` pins layers in the
> EDITOR process, so a write followed by a read returned the PRE-WRITE state with no error
> and plausible-looking numbers.

So Dunia would place a camera, read back, and see the world before its own write.

**Fixed** by giving `@tool` an explicit bare name (`@tool("get_scene_snapshot")`) in
`theatre_read.py`. The PYTHON function keeps its `theatre_get_*` name, so no import
changed; only the tool name did, which is the only thing `_resolve_tools()` matches on.
Prompt and planner prose updated to the bare names. `operation_type` values were NOT
touched — they are the planner vocabulary, not tool names, and they legitimately keep the
prefix.

**Now 10 of 14 swap.** The 4 that stay local are correct to: `get_camera_property_info`,
`list_camera_properties`, `compute_camera_position_from_angle`,
`compute_distance_from_origin` touch no stage, so there is nothing for them to be stale
about — the same carve-out ADR 50 names for `compute_camera_look_at_ue`.

## 9. Camera skills — Dunia extracted, Niepce still to do

Refactor first: the skill READER moved out of the mcp-dependent module into
`theatre_py/skills/__init__.py` (pure stdlib). `mcp_server/prompts_skills.py` is now a thin
wrapper over it.

**Why:** the agent host has theatre_py on sys.path, so it reads the corpus off DISK. The
earlier MCP-only version meant an agent silently lost its discipline whenever the server
was down or on `TOOL_BACKEND=direct` — and the skills worth having are precisely the ones
whose absence yields plausible, well-formed, WRONG output. A local read cannot fail that
way. MCP stays the route for clients that are not this process.

`core/skills.py` now takes a per-agent always-load set rather than one module constant:

    PREVIZ_ALWAYS = ("previz-scale", "blockout-assembly")
    CAMERA_ALWAYS = ("camera-conventions",)

Membership is decided by "is the failure silent and unbacked", never by topic.

### camera-conventions — new skill, extracted from Dunia

Covers: UE Z-up space; aiming via `get_look_at_angle` / `compute_camera_look_at_ue` and
never by hand; **never author an identity rotation**; query facing with
`get_prim_basis_vectors` and never assume +Y; the DUAL basis convention (camera +X forward,
every other prim +Y forward / -X right, Maya rig convention); height used exactly, high/low
angle rules.

`agents/dunia/system_prompt.py`: **206 -> 174 lines.** `plan_operations.py` composes
`build_skill_preamble(CAMERA_ALWAYS) + DUNIA_SYSTEM_PROMPT` and binds a `load_skill` tool.

Verified: all 10 moved concepts present via the skill; all 3 plumbing concepts (operation
types, output schema, Niepce contract) stayed; **zero duplication** — a move, not a copy.
Composed prompt ~4,145 tok; camera preamble alone ~1,873 tok.

Two judgement calls to review:
- The dual-basis convention is NEW text, not in Dunia's prompt. Sourced from
  `get_prim_basis_vectors`'s own docstring. A camera skill omitting it is misleading, but
  it is an addition, not an extraction.
- `## CAMERA DISTANCE AND CENTROID` stayed in the prompt. The centroid math is portable but
  it is written entirely in `## CAMERA CONTEXT` field names, which is Niepce/Dunia pipeline
  contract. It extracts properly when Niepce moves.

### Niepce — NOT done

~238 portable lines (the 7-step cinematographic chain) + ~30 (ambiguity principle) against
~170 that stay (clarification-JSON builder, output format, field rules). The wrinkle: the 7
steps produce FIELDS for Niepce's output schema, so extraction needs reframing as reasoning
a client applies, with the schema left behind.

## 10. Also found, not fixed

**`previz-verification` carries a stale caveat.** It says `get_prim_basis_vectors` has a
"known, deliberately unfixed caveat under non-uniform scale". It is FIXED —
`GetOrthonormalized()` at `querylib/get_prim_basis_vectors.py:79`, with a comment noting it
is exact for pure non-uniform scale. The skill is telling agents not to trust a tool that
works. Correct the skill.
