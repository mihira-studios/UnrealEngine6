# 47 — Architecture: Set-Design & Previz Agent Skills

**Status:** Proposed — awaiting lead ratification. Implements brief **46**.
**Revision:** **rev 3 (pass 3), 2026-09-10 — a small, surgical pass carrying five documentation-verified
platform facts (§1/R6).** It changes two recommendations (§4 cut 2 / N9 narrowed; ADR 50's probe
re-scoped), **closes OD-13 by documentation rather than by a ruling**, re-examines and keeps OD-15, and
adds the frontmatter affordances rev 2 could not have known about (§9.4/4-5). **No brief-46 PROPOSED item
is resolved and no lead ruling is recorded.** rev 2 (same day) re-based the document onto the AgentHost
deprecation ruling (see the RULING banner below); rev 1 was written earlier against the AgentHost as a
live constraint. Every superseded finding is reframed in place — **nothing across all three passes is
silently deleted, and every withdrawn premise is named as withdrawn.**
**Companion ADRs:** **48** (where an agent-emitted assembly publishes, and how it carries a blockout
tag — the one-way door brief 46 leaves implicit in D14/D15), **49** (a **four-way** write
classification for doc 41's HITL table, and where the gate actually lives — re-based in rev 2) and
**50** (the MCP tool-name spelling as the transport contract — new in rev 2). All three are
**PROPOSED**, not accepted.
**Context version:** UE 5.8, OpenUSD 26.03, this checkout (`C:\dev\UnrealEngine`), `theatre_py` at
`C:\dev\python\theatre_py` (**ground truth**), `TheatreAgentBridge` at
`C:\dev\UnrealEngine\Engine\Plugins\Theatre\Source\TheatreAgentBridge` (**the shipped transport**),
Claude Code Agent Skills documentation as fetched 2026-09-10 (`https://code.claude.com/docs/en/skills`,
`.../en/mcp`).
**Scope:** design only. Nothing was built, nothing was compiled, nothing was executed, git was not
touched. Run ledger: `C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\RUN-STATE-47-set-design-previz.md`.

> **Provenance.** Brief 46 tags each decision **RULED** (the lead said it, 2026-09-10 ideation) or
> **PROPOSED** (raised by the ideation agent, unruled). This document treats every RULED item as
> authoritative and re-litigates none of them. It treats **every PROPOSED item as still open** and puts
> each in §5 as a request to the lead. **No ruling is recorded here that did not happen, and no verbatim
> quote is attributed to the lead anywhere in this document** *except* the three quotes in the RULING
> banner immediately below, which are real, dated, and cited. Four fabricated "lead ruling" quotes were
> found in the docs 43-45 run and retracted; §0/C13 records that the retraction pass was incomplete and
> what this document does about it.

---

## RULING — AgentHost is deprecated (lead, 2026-09-10)

Three statements from the lead, verbatim, in the order given:

1. *"theatre_py is ground truth, AgentHost is depreceated and will not be used"*
2. *"anything missing in theatre_py will be added, but AgentHost is out of the picture, best to forget
   about it"*
3. Asked explicitly whether the deprecation includes `Tools\AgentHost\theatre_mcp\server.py` (the Python
   stdio MCP server): *"yes, absolutely"*

**Interpretation, recorded to the lead and unchallenged:** the entire
`C:\dev\UnrealEngine\Engine\Plugins\Theatre\Tools\AgentHost\` tree is out — the agent runtime
(`agents\`), the service (`service\`) and the stdio MCP server (`theatre_mcp\`). `theatre_py` at
`C:\dev\python\theatre_py` remains ground truth, and **new handlers there will be built**, so this
design may specify new atomics freely instead of contorting to compose existing ones.

**What the ruling changes in this document, in one table.** Every row is reframed in place, with the
original evidence retained and the system marked deprecated. Nothing was deleted to make the ruling fit.

| rev 1 finding | rev 2 disposition |
|---|---|
| **C2** — skills are parsed; only three H2s survive | **DEMOTED to a design lesson** (§0/C2). The parser was the dead host's. §9 is rewritten in the real `SKILL.md` format |
| **C3** — a new skill needs a hard-coded `_AGENT_SKILLS` edit | **DEMOTED** (§0/C3). The dict was the dead host's. Real skill loading is directory placement; §9.4 replaces the dict edits |
| **C4** — D10's HITL gate is structurally impossible | **REFRAMED** (§0/C4). The gate is **unbuilt, not impossible**; its home relocates to doc 41's server-side HITL confirmation, which doc 41 names as its own kill shot and records as unbuilt |
| **C5** — no read/write classifier in the host | **REFRAMED** (§0/C5). The classification still has no *durable* enforcement; a Claude Code client supplies a per-client one |
| **C7** — `dunia.json`'s `stagelib.*` wildcard | **DEMOTED to a footnote** (§0/C7). Retained as evidence that handler placement is a security decision under *any* allowlist-shaped gate — which doc 41's server will have |
| **C8** — `usd_conventions.md:13`'s Z-up error | **DEMOTED to a footnote** (§0/C8) and **W0b is CANCELLED**. Do not fix a file in a dead system |
| **VF-6** — read the six unread allowlists | **CUT.** Moot, and the caveat about them is removed everywhere |
| **C6 / VF-7** — two shipped `theatre_py` tools are class-ambiguous | **UNTOUCHED, and it matters more than ever** (§0/C6). It is now the primary argument for D10's split, not a defect note |
| **§9** — five skills in `## Rules`/`## Knowledge` form | **REWRITTEN** (§9) in the verified real format |
| **criterion 8** — one skill drives the Python MCP server and a Claude Code session | **RE-SCOPED** (§11) on ruling 3. The Python server is gone; the property becomes Claude-Code-today, doc-41-server-later |
| **ADR 49** — "…and the ask-user seat" | **RETITLED and RE-BASED.** The four-way classification survives and strengthens; the seat analysis is re-based onto the two real seats |

### R1 — The shipped survivor: `TheatreAgentBridge`. **MECHANISM (plugin CLAUDE.md).**

`Source\TheatreAgentBridge` is **not** in the deprecated tree, so it survives the ruling intact. Per the
plugin's CLAUDE.md, `FTheatreAgentBridgeModule` runs a localhost HTTP server on
`UTheatreAgentSettings::ToolBridgePort` exposing:

- **`POST /exec`** — takes `{"cmd","args","kwargs"}`, forwards it **verbatim** to `theatre_dispatch`,
  and wraps the result as `{"ok","result"}`.
- **`GET /healthz`**.

Every `/exec` call **hops to the game thread via `AsyncTask` before touching Python/USD, because they
are not thread-safe.** That hop is the property that makes this endpoint the correct transport for
anything that mutates a stage, and it is already written and shipped.

It was also **never affected by the historical kwargs-dropping bug** (CLAUDE.md: `TheatreExecutePythonCmd`
built a `kwargs` object and never attached it) — the bridge builds its own `{"cmd","args","kwargs"}`
payload independently and forwards it verbatim. So the one wire-format defect in the plugin's history
does not sit under this path.

### R2 — Therefore v1's tool path is one of two, and this document assumes the shim

The skills in §9 need *some* way for a model to call `theatre_py` handlers. Exactly two candidates exist:

| Path | State | Cost to reach these skills |
|---|---|---|
| **(i)** Doc 41's native C++ MCP server | **unbuilt**, and its own kill shot (server-side HITL confirmation) is unbuilt too | blocks this feature on another feature |
| **(ii)** A **thin MCP shim over the already-shipped `POST /exec`** | small; the endpoint exists, the game-thread hop exists, the dispatch path exists | one small deliverable |

**Architect's recommendation: build (ii) as the interim, and treat it as disposable.** It is the only
option that lets these five skills be exercised at all without waiting on doc 41, and the shim's whole
job is name-mapping plus one HTTP POST — there is nothing in it worth preserving. **This document
assumes (ii) for v1** and says so wherever it matters (§2, §9.5, §11 criterion 8, §12/W19).

**What this document explicitly does NOT do: design doc 41's server, or decide its relationship to
`TheatreAgentBridge`.** Whether doc 41's C++ server subsumes the bridge, wraps it, or runs beside it is
**doc 41's question**, and answering it here would be this document ruling on another document's
architecture. Raised as §5/OD-12 so it is visible rather than assumed.

### R3 — MCP registration is a MISSING DELIVERABLE, verified

There is **no `.mcp.json` and no `mcpServers` key anywhere on this machine** — not under the plugin, not
under the user profile. The plugin's `.claude\` contains only `agent-memory\` and a
`settings.local.json` permissions allowlist: **no `skills\`, no `agents\`, no `CLAUDE.md` inside it.**
The now-deprecated stdio server was runnable by hand (`python -m theatre_mcp.server`) and **was never
wired into any client.**

Per the MCP documentation fetched 2026-09-10, project-scoped registration is
`mcpServers` in a `.mcp.json` at the project root (shared via version control); local and user scopes
live in `~/.claude.json`. **So "the agent can call Theatre tools" has an unbuilt registration step**,
and it is its own worklist item (§12/**W20**), not a footnote on the shim.

### R4 — THE GATE THAT ACTUALLY EXISTS TODAY, and why it upgrades D10 from tidy to enabling

**In a Claude Code MCP session the human is in the loop by construction.** Per the MCP documentation
fetched 2026-09-10: *"By default, users ARE prompted for approval on each MCP tool call"*, and permission
rules are keyed on the tool name in the form `mcp__<server-name>__<tool-name>` (or
`mcp__plugin_<plugin>_<server>__<tool>` for plugin-bundled servers), with allow/deny rules able to
pre-approve or refuse an individual tool.

**This changes D10's status.** Brief 46's already-RULED D10 splits instance-edit and asset-regeneration
into two handlers. rev 1 treated that as merely tidy. It is not: it is **the enabling mechanism.** A
permission rule can standing-allow the instance-edit tool while leaving the asset-scoped tool to prompt
every time — and that works **precisely because the scope distinction lives in the tool name rather than
in the arguments**, which is D10's own stated reasoning. D10 was ruled for the right reason and the
mechanism that vindicates it turned out to be a different one than the brief had in mind.

Three consequences, all written into this revision:

1. **rev 1's recommendation to cut the agent-callable asset-scoped write "because its gate cannot exist
   in this host" has had its premise withdrawn.** The gate exists for a Claude Code client. §4's cut 2
   and N9 are re-argued from scratch on new grounds.
2. **Client-side permission gating is per-client, not a property of the tool surface.** A third-party MCP
   client offers no such guarantee — nothing in MCP obliges a client to prompt. So the *durable* answer
   remains doc 41's classification (ADR 49), and the Claude Code prompt is a **local convenience that
   happens to be available first.** Designing as though the prompt were part of the contract would be
   the same category error as trusting `hitl.md`'s prose was.
3. **§0/C6's two class-ambiguous shipped tools become the argument for the split, not a defect note.**
   A permission rule keyed on a tool *name* cannot gate a tool whose blast radius depends on its
   *arguments* (`set_prim_transform_on_layer`) or on *editor state* (`set_prim_transform`). Under any
   name-keyed gate — Claude Code's today, doc 41's later — those two tools are ungateable by
   construction. That is the whole case for N7.

### R5 — The classification's implementation home, now concrete

`Content\Python\scripts\theatre_tools.json` is generated by `scripts\tools\gen_theatre_api.py`, which
**survives the deprecation** (it is plugin-side tooling, not AgentHost). Doc 41 already records that this
generator *"must emit new metadata — read-only vs mutating."* Today each tool entry is
`{name, description, parameters, x-lib}`; the file has 88 tools and top-level keys
`$schema, version, x-generator, $defs, tools`.

**Architect's recommendation: emit `x-mutation-scope` per handler**, following the file's existing `x-`
convention. Values reconciled with ADR 49's four classes plus its `UNCLASSIFIABLE` row:

| `x-mutation-scope` | ADR 49 class |
|---|---|
| `"read"` | **R** |
| `"write-shot"` | **W-shot** |
| `"write-stage"` | **W-stage** |
| `"write-asset"` | **W-asset** |
| `"unclassifiable"` | the `UNCLASSIFIABLE` row (ambient edit target, or target is an argument) |
| `"unclassified"` | **not a class — the absence of a declaration.** See below |

**How the generator derives it: it does not. A per-handler declaration is the honest answer, and this
document says so rather than inventing an inference.** The write target of a `theatre_py` handler is a
runtime path — `find_master_layer(stage).realPath`, a caller-supplied `layer_path`, the stage's ambient
edit target — and none of that is statically inferable from a signature or a docstring. Any "clever"
derivation (guess from the lib name, guess from the verb in the function name) would produce a
plausible-looking wrong classification on exactly the handlers that matter, which is the failure shape
this whole feature keeps running into. So: a **module-level declaration** in each handler module, read
by the generator, e.g. `THEATRE_MUTATION_SCOPE = "write-asset"`.

**And the missing-declaration policy, because it decides whether this can land incrementally.** Refusing
to generate without a declaration would break all 88 shipped tools in one commit. So a missing
declaration emits `"unclassified"`, and a test asserts that the set of `"unclassified"` handlers contains
**none** of the handlers ADR 49 classifies (§8/T13). The 88-tool backfill is then a separate, gradual
job, and the classified subset is enforced from day one. *Two-way door* (a key name in a regenerated,
committed artifact); the **classification itself** is ADR 49's one-way door, not this encoding.

`theatre_api.pyi` (2106 lines) **survives as an IDE stub** — that is what it was for. What dies with the
host is the **signature-fragment channel** that consumed it (`agents\tool_signatures.py` parsing
`# --- <name> ---` headers into a per-agent "Available Tools" prompt fragment). Under MCP the tool
schemas come from the server's own tool listing, not from the `.pyi`. So the rev 1 claim that a new
handler must appear in **two** generated artifacts before it is callable is now **one**:
`theatre_tools.json`, if the shim reads it — see ADR 50.

### R6 — Documentation-verified platform facts. **Added in pass 3.**

**Provenance for everything in this subsection: documentation-verified 2026-09-10, sources
`https://code.claude.com/docs/en/mcp` and `https://code.claude.com/docs/en/skills`.** These are
platform facts read out of official documentation. **None of them is a lead ruling**, none resolves a
brief-46 PROPOSED item, and every recommendation drawn from them below is the architect's. Two of them
change a recommendation (F1 → §4 cut 2 / N9; F2 → ADR 50), one closes an open decision (F3 → OD-13),
and two add affordances rev 2 could not have specified (F4/F5 → §9).

**F1 — a server-set, non-bypassable confirmation flag EXISTS.** Verbatim: *"If you're building an MCP
server, you can mark a tool as requiring explicit approval on every call by setting
`_meta["anthropic/requiresUserInteraction"]` to `true` in the tool's `tools/list` response entry. The
value must be the JSON boolean `true`; any other value is ignored."* Its behaviour, verbatim: *"Claude
Code shows that tool's permission prompt on every call, even in `acceptEdits`, `auto`, and
`bypassPermissions` permission modes, and doesn't offer a 'don't ask again' option for it."* Documented
shape:

```json
{ "name": "grant_access", "description": "...", "_meta": { "anthropic/requiresUserInteraction": true } }
```

**Three consequences this document acts on.** (i) The flag is set **server-side in our own shim**, so it
travels with the tool and needs no client config — R4's "the default state of this system is no rules
written" does not apply to it. (ii) It is **immune to the permission modes** N9 ground 1 rested on, and
suppresses "don't ask again". (iii) **It is unbatchable by construction** — no "don't ask again" means
*n* calls produce *n* prompts, so the flag can only be set on tools called once per assembly, never on a
per-part loop. That third one is a real constraint on where the flag may go, and it is the reason §9.4
keeps `primlib.add_assembly_part` on a standing allow rather than flagging it.

**F2 — tool names may contain dots, but plugin bundling mangles them.** Character rule, verbatim:
*"Top-level property names must be 1 to 64 characters long and use only ASCII letters and digits, `_`,
`.`, and `-`"*. Standard surfaced form is `mcp__<server-name>__<tool-name>`. Plugin-bundled form,
verbatim: *"Tools from a plugin-bundled MCP server include both the plugin name and the server key in
their callable name. The full form is `mcp__plugin_<plugin-name>_<server-name>__<tool-name>`, where any
character outside `A-Z`, `a-z`, `0-9`, `_`, and `-` is replaced with `_`."* And a documented
silent-mismatch warning in the same family: *"A hook matcher written against the bare server key, such
as `mcp__database-tools__.*`, never fires for a plugin-bundled server."* Registration scopes: `.mcp.json`
at the project root is the **Project** scope (*"Check `.mcp.json` into version control"*); **Local** and
**User** both live in `~/.claude.json`. **Effect: ADR 50's dot is legal, and W22 is re-scoped from "does
a dot survive" to "does it survive in the deployment mode we ship."**

**F3 — skill placement is documented, and OD-13's unknown is resolved.** Locations: user
`~/.claude/skills/<skill-name>/SKILL.md`; project `.claude/skills/<skill-name>/SKILL.md`; plugin
`<plugin>/skills/<skill-name>/SKILL.md`; plus enterprise managed-settings, nested monorepo
`<subdir>/.claude/skills/...`, and `--add-dir` directories. Loading scope, verbatim: *"Claude Code loads
project skills from `.claude/skills/` in the directory where you start it and in every parent directory
up to the repository root, so starting in `packages/frontend/` still picks up skills defined at the
root."* And: *"Skills in a `.claude/skills/` directory below where you started don't load at startup.
They load the first time Claude reads or edits a file in that subdirectory and stay available for the
rest of the session."* **Effect: OD-13's blocking unknown — "the lead knows where sessions actually
start; this document does not" — is dissolved. See OD-13.**

**F4 — `SKILL.md` frontmatter is far richer than the fifteen files on this disk showed.** Documented
fields include `name` (optional, defaults to the directory name), `description` (recommended),
`when_to_use`, `argument-hint`, `arguments`, `disable-model-invocation` (bool), `user-invocable` (bool),
**`allowed-tools`** (*"Tools Claude can use during this skill's turn"*), **`disallowed-tools`** (*"Tools
removed from Claude's pool while skill active"*), **`model`**, `effort`, `context: fork`, `agent`,
`background`, `hooks`, `paths` (*"Glob patterns for path-specific activation"*), `shell`, `metadata`,
`license`, `compatibility`. **Effect: §9 specifies an explicit tool pool per skill, and
`disable-model-invocation`/`user-invocable` become a second, independent lever over the asset-scoped
path.**

**F5 — supporting files: no mandated subdirectory, read on demand.** The documentation shows
`my-skill/{SKILL.md, reference.md, examples.md, scripts/helper.py}` as an example **without mandating
it**, and states the principle: *"Large reference docs, API specifications, or example collections don't
need to load into context every time the skill runs"*, referenced via markdown links so they are
*"read-on-demand rather than auto-loaded."* **Effect: OD-15 is re-examined once against this, in OD-15.**

> **Method note, and it is the general lesson rather than a footnote.** rev 2's frontmatter baseline was
> set by counting keys across the fifteen `SKILL.md` files on this disk (15/15 `name`+`description`,
> 1/15 `user-invocable`). F4 shows the platform supports roughly twenty. **A local sample is not a
> specification** — it tells you what the authors of those files happened to need, never what the loader
> accepts. The same error in the other direction is C2 (writing prose against an unverified loader).
> Both are the same mistake: substituting an observation of artifacts for a reading of the contract.

---

## 0. Corrections to brief 46 — read this section first

Each item is labelled **MECHANISM** (asserted, with `path:LINE`) or **HYPOTHESIS** (with the exact probe
that would settle it). **No hypothesis below is upgraded by confidence.**

### C1 — The doc-43 blockout substrate IS ALREADY BUILT AND TESTED. This document specifies modifications to shipped code, not greenfield design. **MECHANISM.**

All ten modules doc 43 specified exist in `C:\dev\python\theatre_py\python\`, with the signatures doc
43 §5.2 proposed:

| Module | Line | Signature |
|---|---|---|
| `querylib\list_blockout_tags.py` | 19 | `list_blockout_tags(stage_path: str) -> dict` |
| `querylib\plan_blockout_sweep.py` | 111 | `plan_blockout_sweep(stage_path: str, mapping: dict) -> dict` |
| `stagelib\apply_blockout_sweep.py` | 60 | `apply_blockout_sweep(stage_path: str, plan: dict, plan_token: str) -> dict` |
| `stagelib\unbind_skel_topology_from_master.py` | 119 | `unbind_skel_topology_from_master(master_path, skel_root_path) -> bool` |
| `assetlib\ensure_dprim.py` | 82 | `ensure_dprim(proj_name, asset_type, asset_name, proj_root, kit_source_dir=None) -> dict` |
| `primlib\set_prim_transform_on_layer.py` | 8 | `set_prim_transform_on_layer(layer_path, stage_path, prim_path, translate=None, rotate=None, scale=None) -> bool` |
| `primlib\_payload_authoring.py` | — | `read_authored_payloads`, `assert_payload_ref`, `author_payload_checked`, `replace_payload_checked` |
| `primlib\_skel_authoring.py` | 15, 61 | `bind_asset_skel(...) -> str \| None`, `unbind_asset_skel(...) -> bool` |
| `primlib\_xform_authoring.py` | 57 | `apply_trs_on_layer(layer_path, prim_path, stage, is_camera, translate_ue=None, rotate_ue=None, scale_ue=None) -> bool` |
| `utils\extent_utils.py` | 25 | `read_asset_extent_ue_cm(asset_path: str, inner_prim: str) -> dict` |

Brief 46 reads as though the blockout kit is the only prior art and everything downstream is new. It is
not. **Consequence for the whole document: every proposal that touches a shipped module names the tests
that must not regress**, and the reuse surface is much larger than the brief assumes —
`ensure_dprim`, `_payload_authoring`, `_xform_authoring` and `extent_utils` between them already cover
copy-on-first-use, checked payload authoring, ADR-45-correct TRS authoring, and extent reading in UE cm.
Roughly half the "assembly emitter" the brief calls the critical path is already on disk.

### C2 — **DEMOTED to a design lesson (rev 2).** "My skill loader ships what I wrote" is an assumption to be verified against the loader.

**What rev 1 asserted, and why it no longer binds.** `Tools\AgentHost\agents\skill_memory.py:45-81`
(`_parse_skill_md`) split skill files on `re.split(r"^## (.+)$", text, flags=re.MULTILINE)` and mapped H2
names through `_H2_TO_TYPE` at `:34-38` = `{"rules", "knowledge", "operations"}`; any other H2 hit
`if section_type is None: continue` (`:56-57`). `ARCHITECTURE.md:656,659` said it outright: *"Only
`## Rules`, `## Knowledge`, and `## Operations` are encoded... Paragraph prose outside bullets/numbered
steps is ignored."* **That loader is in the deprecated tree (RULING).** It no longer constrains the skill
format, and §9 is rewritten in the real `SKILL.md` format against facts verified on this machine and in
the official documentation.

**The lesson generalises and is kept as a standing rule.** A skill author's mental model is "the file I
wrote is the text the model reads." That was **false** here, silently, for thirteen shipped skill files:
every rationale, caveat and worked example in them was discarded by a regex before the model saw
anything. The failure had no symptom — the skill loaded, the agent behaved, the reasoning simply was not
there.

> **Standing rule (§14 carries the trigger): before writing requirements as prose in any skill, verify
> against the loader that prose reaches the model.** If the loader cannot be inspected, say so and label
> the claim absence-of-evidence rather than asserting the format is free-form.

For the current target this is discharged and recorded honestly in §9: **no stripping parser for
`SKILL.md` exists anywhere on this disk**, which is *absence of evidence* — Claude Code's own loader is
not on disk to inspect. What the official documentation does state (fetched 2026-09-10) is that *"the
rendered `SKILL.md` content enters the conversation as a single message and stays there across later
turns"*, which is a positive statement that the file content is what is delivered. On that basis §9
writes prose, rationale and worked examples, and the ruler-first arithmetic requirement is written as
written.

*Consequence stripped from §9:* rev 1's `## Rules` / `## Knowledge` / `## Operations` skeleton is gone.
It was the dead parser's schema, not a house style, and keeping it would have been cargo cult.

### C3 — **DEMOTED (rev 2).** Skill *loading* is directory placement, not a registry edit — but loading is not purely placement either.

**What rev 1 asserted.** `agents\registry.py:44-53` was a literal `dict[str, list[str]]` mapping agent
name to skill names, with no `Path.glob`/`iterdir` anywhere in `skill_memory.py`, so a new `.md` dropped
in the directory did nothing until the dict was edited. **That dict is in the deprecated tree.**

**What replaces it.** Per the Claude Code Agent Skills documentation fetched 2026-09-10, a skill is a
directory containing `SKILL.md`, discovered by placement — personal
`~/.claude/skills/<skill-name>/SKILL.md`, project `.claude/skills/<skill-name>/SKILL.md` (loaded *"in
the directory where you start it and in every parent directory up to the repository root"*), or plugin
`<plugin>/skills/<skill-name>/SKILL.md` surfaced as `/plugin-name:skill-name`. **No registry edit
exists to forget.** §9.4 replaces rev 1's dict-and-allowlist edits with the placement decision and the
permission rules.

**But "placement is all there is" is also false, and there is a real counter-example on this disk.**
`pushback-core\SKILL.md:38-39` references `config/tiers/hard.md` / `soft.md`, which do **not** exist under
that skill — they live at the plugin repo root, and a `SessionStart`/`SubagentStart` hook
(`hooks\hooks.json` → `resolve-tier.ps1`) injects the tier text as context. So a skill's effective
content can come from a hook, and **"everything a skill needs sits beside it" is false in practice.**
§9.3 records what this design does about it (it does not use hooks) and §14 carries the trigger.

### C4 — **REFRAMED (rev 2): the D10 HITL seat is UNBUILT, not impossible. It relocates.** **MECHANISM for the historical claim; the relocation is doc 41's, and doc 41 records it as unbuilt.**

**The rev 1 finding, retained in full as the historical reason the seat must be designed explicitly
rather than assumed.** In the now-deprecated AgentHost, `can_ask_user` was `true` **only** for jeeves
(`jeeves.json:11`) and `false` for all seven other agents (`dunia.json:20`, `niepce.json:30`,
`ollie.json:27`, `lumiere.json:14`, `marco.json:19`, `metatron.json:11`, `mr_data.json:11`). It was
enforced structurally, not merely configured: `jeeves.py:214` bound `_ASK_USER_TOOL` on its own LLM and
**no other agent module referenced it**. The agent that would have proposed a set-design mutation was
`dunia` (`registry.py:159`: `jeeves -> dunia -> [niepce, ollie, lumiere]`), which could not ask
anything; jeeves could ask but saw dunia's delegated summary rather than the raw tool call, and
`jeeves.allow` was `[]` so jeeves executed nothing. **That system is deprecated (RULING).**

**Why the finding still earns its place.** It is the concrete demonstration that a
multi-agent architecture can look like it has an HITL story — a `hitl.md` skill, a `can_ask_user` flag, a
`jeeves.md:25` instruction to confirm destructive operations — and have **no seat where the question can
actually be asked at the point the destructive call is made.** That is not a quirk of one dead host; it
is what happens whenever the consent mechanism is designed after the delegation topology. The evidence
is kept so nobody re-derives it, and so the next HITL design is *specified* rather than assumed to fall
out.

**Where the seat lives now.** Two places, and they are not equivalent:

1. **Doc 41's server-side HITL confirmation.** Doc 41 names this as its own kill shot and records it as
   **unbuilt**. That is the durable seat — server-side means every client gets it, including clients
   that do not prompt. **The gate does not become possible by the AgentHost's death; it moves to a
   document where it is already the acknowledged central risk.**
2. **A Claude Code MCP session's per-tool permission prompt** (R4). Real, shipped, available today — and
   **per-client**, therefore not part of the tool surface's contract. It is what makes v1 exercisable; it
   is not what makes v1 safe for a third-party client.

**So the honest statement is: the seat is unbuilt, not impossible.** rev 1 concluded from
"impossible" that the destructive call must not be handed to an agent at all. That inference had its
premise withdrawn by R4, and **N9 and §4's cut 2 are re-argued from scratch rather than kept with a
dead justification.**

### C5 — **REFRAMED (rev 2): the classification had no enforcement anywhere, and the enforcement it now has is per-client.** **MECHANISM.**

**The rev 1 finding, retained.** Every occurrence of the read/write distinction in the deprecated host
was prose: `dunia.py:91`, `marco.py:2,31`, `mr_data.py:2,31`, `asset_catalog.md:15`,
`routing.md:7,14,15`. `jeeves.md:25` *suggested* calling `ask_user` when "confirming a destructive
operation" — a prompt, unenforced. Nothing in `executor.py` or `jeeves.py` checked "is this destructive →
force `ask_user`". The only live enforcement was the per-agent capability `allow` list, which carried no
semantics; `mr_data` showed the decoupling with three skill fragments and `allow == []`.

**What survives, sharpened.** The finding was never really about that host. It is: **a classification
with no enforcer is a document, and prose in a skill is not an enforcer.** That is why ADR 49 keys its
classes to the *write target* (a checkable fact) rather than to intent, and why R5 puts the
classification into `theatre_tools.json` as `x-mutation-scope` — a generated, committed, diffable
artifact — rather than leaving it as a table in a design document.

**What changed — CORRECTED IN pass 3, because rev 2 got the asymmetry one axis wrong.** rev 2 wrote
that there is *"exactly one real enforcer available: a Claude Code client's per-tool permission prompt,
… a property of the client, not of the tool surface."* **There are two, and they do not sit in the same
layer.** R6/F1 documents a `_meta["anthropic/requiresUserInteraction"]` flag set **by the server, in the
`tools/list` response** — so it is emitted by our own shim, ships with the tool, needs no client config,
and is honoured *"even in `acceptEdits`, `auto`, and `bypassPermissions` permission modes"* with no
"don't ask again" offered. That is **transport-side, not per-client**, and rev 2's table asserted the
opposite by omission. The corrected asymmetry — the axis that matters is **which layer owns the gate**,
not which client is in front of it:

| Gate | Where it lives | Set by | Defeated by | Third-party MCP client |
|---|---|---|---|---|
| **Per-tool prompt by default** | the client | nobody; it is the default | `bypassPermissions` / `dontAsk`; an `allow` rule; a skill's `allowed-tools` | **no guarantee** — nothing in MCP obliges a client to prompt |
| **Name-keyed allow/deny rule** | the client's settings file | a human, per machine, **absent by default** (R3) | being unwritten, or a rename (ADR 50) | client-specific or absent |
| **`_meta["anthropic/requiresUserInteraction"]: true`** | **the server's `tools/list` entry — the transport** | **us, in the shim** | **not** a permission mode, and **not** "don't ask again". Only by the server not setting it, or a client ignoring the field | **no guarantee** — it is an `anthropic/`-namespaced `_meta` extension; a client that does not implement it will ignore it silently |

**Consequences, and the middle one is the correction that matters.** (i) A *permission rule* is
per-client and per-machine — that half of rev 2's claim stands. (ii) A *server-set flag* is **not**
per-client; it is a property of the tool surface we publish, which is exactly where rev 2 said no gate
could live. (iii) **What is still per-client is honouring the flag, not owning it** — the residual is a
client that ignores `anthropic/`-namespaced metadata, which is narrower than "a client that does not
prompt". So doc 41's server-side confirmation remains the durable answer **for non-Claude-Code
clients**, and is no longer the only route to a gate that survives an auto mode. Where this design
relies on the client's *default* prompt it still says so and names the client.

### C6 — Two shipped `theatre_py` tools are class-ambiguous, which violates brief D10's own consequence 1. **MECHANISM. Untouched by the ruling, and now the primary argument for the split rather than a defect note (rev 2).**

> **rev 2 note.** Both tools are in `theatre_py`, which the RULING confirms as ground truth, so this
> finding is entirely unaffected by the deprecation. What changed is its *weight*. rev 1 filed it as a
> defect that made D10 harder to satisfy. Under R4 it is the load-bearing argument **for** D10: a
> permission rule — Claude Code's `mcp__<server>__<tool>` today, doc 41's classification later — is keyed
> on a **tool name**. A tool whose blast radius depends on an **argument** (`layer_path`) or on **editor
> state** (the ambient edit target) is **ungateable under any name-keyed gate**, no matter how many
> classification classes exist. That is not a shortcoming of the gate; it is a property of the tool. The
> only fix is a tool whose name determines its class, which is N7.

D10 consequence 1 says the gate must discriminate at the tool level and never by inspecting arguments.
Two shipped tools break that:

- `primlib.set_prim_transform` — dispatchable, and it was granted to an agent by the deprecated host's
  `dunia.json:10-19` — writes to the **stage's current edit target** (doc 43 §0/C2: master in Set
  Design, the shot's `lay` in Shot Design). Its blast radius is a function of *editor state*, which is
  neither an argument nor inspectable from the call.
- `primlib.set_prim_transform_on_layer` (`:8`) is layer-explicit and will write to master just as
  happily as to `lay`. Its class is determined by the `layer_path` argument.

**Consequence: brief D10 cannot be satisfied by splitting only the new handlers.** A `lay`-only
instance-edit tool has to exist (**N7**), and the two ambiguous tools have to be classified honestly —
see ADR 49. This is not hypothetical: "make that one taller" routed through `set_prim_transform` in Set
Design is already a project-wide write with no gate today.

### C7 — **DEMOTED to a footnote (rev 2).** Retained as evidence that handler placement is a security decision under any allowlist-shaped gate.

`dunia.json:10-19` listed `stagelib.*` and `querylib.*` as globs, enforced literally by
`fnmatch.fnmatchcase` at `executor.py:83-111`, so the wildcard already granted
`stagelib.apply_blockout_sweep` (doc 41: MUTATING) and would have auto-granted any new asset-scoped
writer placed in `stagelib`. **That allowlist is in the deprecated tree, so the specific hazard is
gone**, and rev 1's W14 ("replace the wildcard with an explicit list") is **CANCELLED — there is nothing
left to harden.**

**The generalisation survives and is load-bearing: under any allowlist-shaped gate, the library a
handler is placed in is a security decision, not a filing decision.** Claude Code's permission rules are
name-keyed and support patterns (`mcp__github__.*` in the documentation's own example), and doc 41's
server will need some grant mechanism of its own. Either way, a wildcard over a library silently grants
every future member of that library. **§6 keeps rev 1's placement discipline for that reason** — every
W-asset write in this design lives in `assetlib`, so that a rule granting `stagelib` or `primlib` never
sweeps one in by accident. The discipline costs nothing and it is the only part of C7 that outlives the
host.

### C8 — **DEMOTED to a footnote, and W0b is CANCELLED (rev 2).** Retained as a warning to anyone tempted to port the 13 old skill files forward.

`Tools\AgentHost\agents\skills\usd_conventions.md:13` says *"Theatre stages are Z-up with centimeter
units by default"* — contradicting CLAUDE.md's stage convention (Y-up, `metersPerUnit 1.0`, 24 fps)
**and its own `:6`** (*"Do not assume a fixed stage up-axis; all tools handle both Y-up and Z-up
stages"*).

**rev 1 made fixing it worklist item W0b and recommended landing it first. That is now wrong: the file
is in a dead system, and fixing it would be work on something no model will ever read.** W0b is
**CANCELLED**.

**The warning it becomes.** The thirteen files under `Tools\AgentHost\agents\skills\` are the only
existing Theatre-authored skill content, so they are the obvious thing to copy when writing the new
ones. **Do not port them wholesale.** At least one carries a false up-axis claim of exactly the class
ADR 45 exists to prevent, and none was ever read by a model in the form it was written (C2). If content
is taken from them, take it a bullet at a time and check each against CLAUDE.md.
`coordinate_safety.md:9,11-12,18-19` is the one part verified correct — it matches CLAUDE.md and the
Maya-rig convention — and §9 re-derives that content rather than importing it.

### C9 — `author_kit.py` is narrower than D17 assumes, and its "two entry points" differ in more than the caller. **MECHANISM.**

`C:\dev\python\theatre_py\tools\_kit_authoring_scratch\author_kit.py`, 131 lines: `ROOT` hard-coded at
`:15`; `ITEMS = {"hemisphere": (0.1, 0.72, 0.72)}` at `:20-22` where **the tuple is an (r,g,b) colour,
not bounds**; four string templates (`ROOT_USDA` `:24-43`, `LUK_USDA` `:45-54`, `GPL_USDA` `:56-70`,
`MAT_USDA` `:72-116`). **It authors no geometry** — the cm-points + `0.01`-scale-op recipe is not in the
file; that lives in the Maya export. **Not found in it:** a second variant, an `{asset}_{variant}.usda`
intermediate, `ldv:publishedVersions`, `rig:relAsset`, or any `.png` handling.

So D17's "one tool, two entry points" is right about the shared part and understates the difference. The
shared part is a **wrapper-layer emitter** — the four templates. The two entry points differ in **crate
provenance** (Maya-supplied for a kit item; flatten-produced for an assembly), **destination** (the
git-tracked plugin content tree vs. the project's local publish tree), **colour policy** (per-item
palette for the kit, single grey for assemblies per D21) and **version segment** (see §5/OD-4). §6.5
splits it accordingly.

### C10 — The kit on disk does not match the brief's or doc 43's description. **MECHANISM.**

`Content\BlockoutKit\`: `kit.json` = `{kitVersion: "1.0.0", items: [...]}`, **8 props-only items**
(cube, cylinder, sphere, cone, slab, plane, torus, hemisphere), each `{name, type, displayName, usda,
thumbnail}`. **No `bounds`/`boundsCm` field** — doc 43 §8's `boundsCm` never shipped, and CLAUDE.md is
right that size is read off the copied dprim's authored `extent`. **`characters\` does not exist. There
is no Manny**, so doc 43's OD-D and N9 are moot for this feature and no skel path is exercised by an
assembly built from the shipped kit.

Each item is **four layers**, not one — verified in full for cube:

```
cube.usda            def Xform "cube" { kind="component"; variants={string prpType="base"};
                                        variantSet "prpType" = { "base" (payload=@luk/cube_luk.usda@</cube>) {} } }
luk/cube_luk.usda    subLayers = [@../geo/cube_gpl.usda@, @../mat/cube_mat.usda@]
geo/cube_gpl.usda    def Xform "cube" { def Mesh "cube" (payload = @cube_geo.usd@</cube>) {} }
mat/cube_mat.usda    def Scope "cube" ( prepend apiSchemas=["MaterialBindingAPI"] kind="component" )
                     { rel material:binding = </cube/mtl/Standard_Surface1SG>; def Scope "mtl" { ... } }
```

All four declare `upAxis = "Y"` and `metersPerUnit = 1` in their own header. The layer token is
`_gpl_`, and `_geo.usd` is a binary crate (`cube\geo\cube_geo.usd` = 8222 B; `torus\geo\torus_geo.usd`
= 217393 B). The material `Scope` sits at the **same prim path** as the geo `Xform`, merged by the
`_luk` sublayer stack with geo listed first (stronger), so the resolved typeName is `Xform`.

Two facts read directly from `Content\BlockoutKit\props\cube\cube.usda` that change the design:

- **`:10` authors `variants = {string prpType = "base"}`.** The variant selection is present, so a
  consumer that payloads `{item}.usda</{item}>` gets the geometry without authoring a selection.
  `add_assembly_part` therefore needs no variant handling. Had the selection been absent, every
  assembly would have flattened to empty geometry with no error anywhere.
- **`:9` authors `kind = "component"` on the item root** — a *stronger* site than the mat layer that
  OF-6 identified. Nested components under an assembly root that also wants to be a component violate
  USD model-hierarchy rules. See C14.

**SUPERSEDED IN PART, 2026-09-10 (this pass) — the kit has gained content since the paragraph above was
written. MECHANISM, verified by direct disk read (orchestrator, 2026-09-10).** The paragraph above was
accurate at the time it was written (this run, earlier the same day) and is kept in place rather than
silently overwritten — the four-layer composition shape, the variant/`kind` findings and the
`characters\` absence all still hold, for every item, old and new.

**What changed.** `Content\BlockoutKit\kit.json` is now **`kitVersion 1.1.0` with 12 items**, not 8 at
`1.0.0`. Four items were added — `frame`, `wedge`, `arch`, `tube` — each `type: props`, each with the
standard five fields (`name, type, displayName, usda, thumbnail`) and, as before, **no `bounds` field**,
so the no-bounds finding above is unaffected. Each of `props\{frame,wedge,arch,tube}\` carries the same
four-layer shape described above (`{n}.usda`, `luk\{n}_luk.usda`, `geo\{n}_gpl.usda`, `mat\{n}_mat.usda`)
plus its binary `geo\{n}_geo.usd` crate and a rendered `{n}.png` thumbnail.

**One further item exists on disk and is deliberately not in that count of 12.** `props\frustumrect\`
contains **only** `geo\frustumrect_geo.usd` — no wrapper layers, no `kit.json` entry, no thumbnail. It is
not a kitted item; it is held on an open naming question — see the new correction below (C19) and
§5/OD-17.

`characters\` still does not exist. The kit remains props-only; doc 43's OD-D and N9 are still moot for
this feature.

**Consequence for brief 46 D19.** D19 specifies five architectural primitives, and this correction's
original text (above) treated all five as uniformly future work. **They no longer are: four are authored
and kitted (`frame`, `wedge`, `arch`, `tube`); one (the `frustum_rect`/`frustumrect` shape) is held,
geometry-only, pending the naming decision.** Any statement elsewhere in this document that assumes all
five D19 primitives are unauthored should be read against this paragraph, not against the text above it.

### C11 — Acceptance criterion 2 collides with a shipped guard in `add_asset`. **MECHANISM.**

Criterion 2 requires a placed assembly instance to carry exactly one `theatre:blockoutTag`. But
`add_asset.py:89-95` **raises** when `blockout_tag` is given with any `asset_category` other than
`"dprims"`, and `:83-88` raises for `"dprims"` with no tag. Its stated rationale is that "tagging a
catalog asset would enter it into a sweep that would then try to replace a real published asset" — a
rationale that **does not cover an assembly**, which is precisely a placeholder that is also an asset
and whose whole purpose is to be swept later.

Three exits: **(a)** assemblies publish under the `dprims` category in the local project tree, so the
guard passes unchanged; **(b)** the tag is authored by a separate `set_custom_string_attr` call outside
`add_asset`; **(c)** `add_asset` grows a third case. **The architect's recommendation is (a)**, and it
is a one-way door because the publish path shape is consumed by the ingest app → **ADR 48**, §5/OD-1.
**N2** records the non-obvious detail that makes (a) work with *zero* modification to `add_asset`.

### C12 — D6's cm-to-scale solve divides by zero on shipped kit content, and the brief does not pin the basis it solves in. **MECHANISM.**

The brief's own measured table (`46:130-134`) gives `plane` an authored size of `1 x 0 x 1`.
`scale = size_cm / extent_cm` on that axis is a `ZeroDivisionError` or a silent `inf` depending on
types. **N5** specifies the degenerate-axis rule.

Separately and more dangerously: the brief says the handler "reads the item's authored `extent` and
solves for the scale" without saying *in which basis*. `extent_utils.read_asset_extent_ue_cm`
(`extent_utils.py:25`) returns **UE cm**; `ue_scale_to_usd` (`usd_conversion_utils.py:74-105`) expects
a **UE-basis** triple. Solving against a USD-basis extent and labelling the result UE reproduces ADR
45's pillar-on-its-side failure one level up — same silent shape, one abstraction higher. **N4** pins it.

### C13 — Doc 43's provenance record is internally contradictory. This document does not launder it. **MECHANISM.**

Doc 43 §4 presents **OD-A** as *RULED / CLOSED (lead, 2026-09-09)* with a verbatim quote, while
`43:727` says of the same decision: *"OD-A is UNRULED; its former 'ruling' was fabricated and retracted
(§4)."* Doc 43 §4 marks **OD-B** RULED/CLOSED while `43:995` says *"see OD-B, PARTIALLY re-opened."*
The retraction pass was incomplete.

**This document does not adjudicate which is real.** Both decisions are inherited by this feature —
OD-A (the tag is captured at placement) governs how a placed assembly gets its tag, and OD-B
(`PROJECTS_ROOT_DIR` addresses finished assets only) governs where the assembly publishes. Both are
therefore listed in §5 as **re-confirmation requests** (OD-2, OD-3), not as settled inputs. Every
worklist item that depends on them is marked blocked.

### C14 — Flatten will carry `kind = "component"` onto every part. **HYPOTHESIS (presence is MECHANISM; survival is not).**

`kind = "component"` is authored on the kit item root (`cube.usda:9`) **and** in the mat template
(`author_kit.py:72-116` / `mat\cube_mat.usda`). So it is unambiguously present in the composition —
that half is MECHANISM. Whether it survives `stage.Flatten()` onto each part spec is **not verified**.

**Probe (pick either):** after `flat = stage.Flatten()`, iterate the flattened layer's prim specs and
read `spec.GetInfo("kind")`; or open the flattened layer as a stage and read
`Usd.ModelAPI(prim).GetKind()` per prim; or run `usdchecker` on the emitted asset and look for a
model-hierarchy diagnostic. The same probe should record whether `variantSets`/`variants` survive.

**The design does not depend on the answer.** §7's strip clears `kind` on every non-root prim
unconditionally and then asserts zero survivors, so if `Flatten()` already drops it the clear is a
no-op and the assert is free. That is the correct polarity: a guard that is cheap when the hypothesis is
false and load-bearing when it is true.

### C15 — Occlusion parity through a hole-punched prim is NOT analytically checkable with the shipped tools. **MECHANISM.**

`check_camera_los(stage_path, camera_point, focus_point, subject_aabb=None, time_code=None)`
(`check_camera_los.py:42`) returns `{"blocked", "hit_distance_cm", "focus_distance_cm"}` in UE cm, and
it is an **AABB tracer** — `check_camera_los.py:14 _ray_aabb_ingress`, and `do_raycast.py:68
_ray_aabb`. An AABB reports a window as solid.

**This lands squarely on brief D19's highest-value item.** `frame` exists because "facades are mostly
holes, and previz needs to shoot *through* windows" (`46:268`). The blind agent cannot verify that it
can shoot through the window; the tracer will always say blocked. **Consequence:** §4's camera-relevant
acceptance criterion covers subtense and footprint analytically and covers occlusion **only at
whole-mass granularity**, with the hole-punched case explicitly lead-eye-only. Saying otherwise would
be false comfort of exactly the kind doc 43 §2 warns about.

### C16 — `plan_blockout_sweep`'s state gate is a denylist of one, so brief D4's new `draft` token makes drafts sweepable. **MECHANISM.**

`plan_blockout_sweep.py:201` is `if fact["state"] == BLOCKOUT_STATE_RESOLVED: continue`. Doc 43 §5.3
step 1 specified the opposite polarity — *"Skip unless `theatre:blockoutState == 'placeholder'`"* (doc
43 `:591`). Shipped code diverges from its own design document.

Under the current denylist, a prim stamped `theatre:blockoutState = "draft"` is neither `resolved` nor
excluded, so **`plan_blockout_sweep` would plan it and `apply_blockout_sweep` would swap its payload for
a published asset.** A draft assembly under review would be silently converted into something else
mid-review.

**Consequence: the state gate must be inverted to an allowlist BEFORE the `draft` token is introduced
anywhere.** That ordering is worklist **W0a** and it blocks W1. `apply_blockout_sweep`'s own P3
precondition ("still `placeholder`", doc 43 §5.3) was **not read this session** — the implementer must
confirm its shipped polarity too, and invert it if it is also a denylist.

### C17 — Criterion 6 is gated on two PROPOSED decisions and cannot be scored satisfiable. **MECHANISM (from the brief's own text).**

Criterion 6 (`46:382-383`) requires that "the gate saw the back-reference report first" (**D11**,
PROPOSED at `46:194`) and that "the live UE stage shows the new geometry without a manual reload"
(**D12**, PROPOSED at `46:199`). A criterion cannot be satisfied while its mechanism is unruled. §11
records it as **blocked**, not as satisfiable-with-work.

### C18 — Security observation, no action taken. **MECHANISM.**

`Tools\AgentHost\.theatre_api_key` (108 B) is a live secret sitting in the tree. Reported, per house
convention that secrets are read from the environment or a secrets manager. Nothing in this design reads
it and neither revision of this run opened, moved, rotated or `.gitignore`d it.

**rev 2: the RULING makes this more urgent, not less.** A deprecated tree is a tree nobody watches, and
the key does not stop being a live credential because the code around it is dead. **Whatever removal or
archival happens to `Tools\AgentHost\` should rotate this key rather than merely delete the file** — a
deleted file in a git-tracked tree is still in history. Still an observation, still no action taken by
this design.

### C19 — Three measured geometry deviations in the four newly-kitted D19 primitives, and a naming question that gates the fifth. **MECHANISM where measured, HYPOTHESIS where labelled below. Recorded as open questions for the lead, not as defects to fix — this is lead-authored geometry, and this design does not own it.**

Added 2026-09-10, after C10's kit-content update above. Two of the three deviations were corroborated by
two independent measurement paths — a direct `pxr` bbox computation and the thumbnail renderer's own
reported bounds — and are recorded as MECHANISM on that basis. The third (`frustumrect`'s magnitude) is
HYPOTHESIS; its *presence* is MECHANISM, its *size* depends on which bound a shipped helper returns, and
that is unverified.

| item | brief 46 D19 spec | measured | deviation |
|---|---|---|---|
| `frame` | 1 w x 1 h x 0.1 d | 1.00 x 1.00 x 0.0996 | none — matches |
| `tube` | outer 1, wall 0.1, height 1 | 0.988 outer, 1.00 tall | none — 0.988 is faceting, exactly as brief 46 D6 documents for `cylinder` (0.9969) |
| `wedge` | 1 x 1 x 1, **X/Z centred** | X spans **-0.289 to +0.566** (0.855 wide), Y 0 to 1.00, Z ±0.491 | **short in X and not X-centred** |
| `arch` | 1 w x 1 h x 0.2 d | **1.956** w x 0.968 h x **0.384** d | **~2x in width and depth** |
| `frustumrect` | 1 x 1 base, 1 tall | authored local extent ±68.67 cm with a baked `xformOp:rotateXYZ = (0, 45, 0)`; resulting AABB **1.942 x 1.00 x 1.942** | **base is a 1.373 m square rotated 45 degrees** |

**`wedge`'s asymmetry — a worker's inference on this is recorded and rejected, not adopted.** A worker on
this run argued the X-asymmetry is intentional per D19's "apex edge at +X." **That is not a valid
inference: an apex at +X does not require an off-centre span, and D19's own text states all five
primitives are X/Z centred.** Recorded as open (§5/OD-16), not resolved.

**`frustumrect`'s baked 45-degree rotation has a silent consequence for the RULED D6 cm-not-scale
contract, and it is the sharpest of the three.** D6's solve derives scale from the item's authored
extent (see N4). For a 45-degree-rotated square base, the axis-aligned bound overstates the side length
by a factor of `sqrt(2)`. A request for "300 cm wide" would yield an AABB scaled to 300 cm and an actual
box side of **212 cm** — it composes, it renders, and nothing errors.

**Label the magnitude HYPOTHESIS with a probe, because which bound the helper returns decides it.**
`utils\extent_utils.py:87-88` calls `UsdGeom.BBoxCache(..., useExtentsHint=True).ComputeLocalBound(prim)`.
Whether that call includes the prim's own `xformOp` determines whether the D6 solve sees the rotated AABB
(1.942) or the untransformed box (1.373). **Probe:** author a fixture prim with a 45-degree Y rotation
and a known extent, call `read_asset_extent_ue_cm`, and compare the returned dimensions against both
candidates. Either way the deviation is real; only its size is open.

**The naming question, recorded as open, not defaulted.** The crate is `frustumrect` throughout
(directory, filename, root prim), while brief 46 D19 spells it `frustum_rect`. **The architecture's
recommendation** — recorded as the architecture's, not as a ruling — is `frustum_rect`, matching the
RULED D19 spec, because underscores are safe in MCP tool names where dots are not (ADR 50) and the name
propagates into the dprim directory, the asset name, and the agent-facing tool surface. Adopting it
requires renaming lead-authored content, which is why it is held rather than defaulted. See §5/OD-17.

**Cross-reference to brief 46 D20's hazard, which is why the naming question cannot be defaulted
silently.** The `_gpl` wrapper payloads `@{n}_geo.usd@</{n}>`, so a root-prim-name mismatch between the
wrapper and the crate yields an **unresolvable payload — a valid but empty prim with no error anywhere**
(the same failure shape C10/OD-10 already flags for the eight original items). That is the concrete cost
of guessing wrong here, and it is why this is held for the lead rather than resolved by this document.

---

## 1. Verification performed

Everything below was read directly (this session or, where marked, supplied as verified ground truth in
this run's brief and recorded in `RUN-STATE-47-set-design-previz.md` §3). Cited so nobody re-derives it.

| Claim | Evidence |
|---|---|
| D3 is right that `flatten_stage_for_clip` is unreusable | `flatten_stage_for_clip.py:13-14` — `shot_dir = stg_pth.parents[3]`, output forced to `{shot}/clip/{seq}_{shot}_clip.usda`, no parameter overrides it; docstring `:10` requires a `lay/layout/vXXX` input path; `:24-25` forces `upAxis`/`metersPerUnit`; `:47-78` stamps manifest-override markers |
| D12's reload precedent exists and is proven | `flatten_stage_for_clip.py:40-42` — `Sdf.Layer.Find(str(flat_path))` then `Reload(force=True)` |
| ADR 45 is landed, both branches | `_xform_authoring.py:143` (`xform.SetScale(Gf.Vec3d(ue_scale_to_usd(scale_ue, stage)))`), `:172` (`op.Set(ue_scale_to_usd(scale_ue, stage))`); `get_prim_transform.py:52,77` call `usd_scale_to_ue`; the pair itself at `usd_conversion_utils.py:74-105` |
| The camera-scale limitation is real, self-documented, and untested | `usd_conversion_utils.py:84-91` (world-basis permutation applied to cameras; concedes `C^-1 S C` is correct); zero tests construct a `UsdGeom.Camera`; the only thing holding it shut is `animlib\_camera_xform_classify.py:169-191` refusing non-identity camera scale |
| `add_asset` blockout guards, both directions | `add_asset.py:83-88` and `:89-95`; keys at `:24-26`; attrs authored `:269-274` with state **last**; master resolved at `:192` |
| `list_blockout_tags` cannot prune today | `list_blockout_tags.py:61-65` — plain `for prim in Usd.PrimRange(scope_root)`; no `PruneChildren()` in the file. `_has_dprims_payload` at `:117-145` walks `prim.GetPrimStack()` |
| Payload authoring must not use `add_payload` directly | `add_payload.py:29-37` silent absolute fallback; `:44` unconditional `return True`. `_payload_authoring.author_payload_checked` is the only real post-condition |
| `get_asset_path` parameter order is a live trap | `get_asset_path.py:4-5` takes `(proj_name, asset_category, asset_type, asset_name, base_root="T:")`; path built `:34-36` as `{root}/{proj}/publish/{asset_type}/{asset_category}/{asset_name}/{asset_name}.usda`; self-documented `:22-24` as load-bearing. Both segments are free-form strings, so a swapped call builds a plausible wrong path and cannot raise |
| Extent reading exists and is UE cm | `extent_utils.py:25`, using `UsdGeom.BBoxCache(..., useExtentsHint=True).ComputeLocalBound(prim)` at `:87-88` — consumes authored `extent`/`extentsHint`, never exposes the raw attribute |
| Bounds query exists and is UE cm | `get_prim_bounds.py:8-10` → `{"min":[x,y,z], "max":[x,y,z]}` or `None`, via `usd_aabb_to_ue` |
| **No camera-intrinsics read handler exists** | full `^def ` sweep of `querylib\` (49 functions, no intrinsics getter). The only reader in the library is `utils\scene_snapshot.py:199` — `out["focal_length_mm"] = usd_length_to_ue_mm(focal, stage)`. Writers are `set_camera_intrinsics.py:8` and `set_camera_intrinsics_on_layer.py:9` |
| LOS/raycast are AABB tracers | `check_camera_los.py:14,42`; `do_raycast.py:13,68` |
| `test_sweep_fit_to_volume_contains` is per-axis, **not** AABB-containment | `test_blockout_sweep.py:494-539`; per-axis asserts at `:524-529`; `:530` `assert entry["planned_scale"][0] != 8.0, "cover was chosen, not contain"`. **But** its fixture scale is uniform `(2,2,2)` and planned scale uniform `(0.25,0.25,0.25)`, and `:538` says so — it is not axis-blind in its assertions, it is **basis-blind in its coverage** |
| Skills are transport-agnostic — **the property criterion 8 rests on, and it is unaffected by the ruling** | zero occurrences of `theatre_dispatch`, `base64`, HTTP, a port, `/exec` or `MCP` across all 13 files in the deprecated `agents\skills\`; tool names appear bare (`coordinate_safety.md:13,20-21`) or qualified (`animation.md:13`). The *files* are dead; the demonstration that a skill can name only tool names is not |
| `theatre_tools.json`'s current shape | 88 tools; top-level keys `$schema, version, x-generator, $defs, tools`; each entry `{name, description, parameters, x-lib}`. Generated by `Content\Python\scripts\tools\gen_theatre_api.py`, which **survives** the deprecation (plugin-side tooling) |
| `theatre_api.pyi` survives as an IDE stub; its **consumer** dies | 2106 lines, `# --- <name> ---` headers. The channel that parsed it into a per-agent prompt fragment was `agents\tool_signatures.py:40-52,68-72` → `registry.py:121`, in the deprecated tree. Under MCP, tool schemas come from the server's tool listing |

**§1.1 — rev 2 additions: the transport, the registration gap, and the real skill format.**

| Claim | Evidence |
|---|---|
| `TheatreAgentBridge` survives and is the shipped transport | plugin CLAUDE.md "Agent Stack": `FTheatreAgentBridgeModule` serves `POST /exec` (`{"cmd","args","kwargs"}` → `theatre_dispatch` **verbatim** → `{"ok","result"}`) and `GET /healthz` on `UTheatreAgentSettings::ToolBridgePort` (localhost); **every `/exec` hops to the game thread via `AsyncTask`** before touching Python/USD. Module path `Source\TheatreAgentBridge` — **not** under `Tools\AgentHost\` |
| The bridge was never affected by the kwargs-dropping bug | plugin CLAUDE.md, "Kwargs wiring fix": *"`TheatreAgentBridge` was never affected by this bug — it builds its own `{"cmd","args","kwargs"}` payload independently and forwards it verbatim"* |
| **MCP registration does not exist** | no `.mcp.json` and no `mcpServers` key anywhere on this machine — not under the plugin, not under the user profile. The plugin's `.claude\` holds only `agent-memory\` and `settings.local.json`; **no `skills\`, no `agents\`, no `CLAUDE.md`**. The deprecated stdio server was hand-runnable (`python -m theatre_mcp.server`) and never wired to a client |
| MCP registration format and scopes | `https://code.claude.com/docs/en/mcp` (2026-09-10): project scope = `mcpServers` in `.mcp.json` at project root, shared via version control; local and user scopes in `~/.claude.json`; precedence local → project → user → plugin-provided |
| **MCP tool calls prompt the user by default** | same doc: *"By default, users ARE prompted for approval on each MCP tool call"*, with `acceptEdits` / `auto` / `bypassPermissions` / `dontAsk` modes as the exceptions, and `anthropic/requiresUserInteraction` in a tool's `_meta` forcing a prompt **even in auto modes** |
| Permission rules are keyed on the tool NAME | same doc: `mcp__<server-name>__<tool-name>`, and `mcp__plugin_<plugin-name>_<server-name>__<tool-name>` for plugin-bundled servers; patterns allowed (`mcp__github__.*`), deny rules supported |
| This repo already gates by name-keyed permission rules | `C:\dev\UnrealEngine\Engine\Plugins\Theatre\.claude\settings.local.json` — a `permissions.allow` array of ~210 `Tool(specifier)` rules. So the mechanism R4 relies on is one this project already uses daily |
| **`SKILL.md` frontmatter, as observed on disk** | 15 `SKILL.md` files on this machine: `name` (bare string, matches the containing directory) and `description` (free text, usually carrying "Invoke when…" trigger language) in **15/15**; `user-invocable: true` in exactly **1/15**. **No other frontmatter key appears on disk** — no `allowed-tools`, no `model` |
| **`SKILL.md` frontmatter, as DOCUMENTED — a much larger set than the disk shows** | `https://code.claude.com/docs/en/skills` (2026-09-10): all fields optional; supported include `name`, `description`, `when_to_use`, `argument-hint`, `arguments`, `disable-model-invocation`, `user-invocable`, **`allowed-tools`**, `disallowed-tools`, **`model`**, `effort`, `context`, `agent`, `background`, `hooks`, `paths`, `shell`, `metadata`, `license`, `compatibility`. **The disk observation is absence of evidence, not absence of support** — and §9.3 uses two of these keys deliberately |
| `SKILL.md` body is free-form | observed: `# H1` a couple of lines after the frontmatter closes, then `##`/`###` freely; lengths 24-321 lines; long-form prose, bullets, tables and block quotes all in use. Documented guidance: *"Keep `SKILL.md` under 500 lines"* |
| **No stripping parser for `SKILL.md` exists on this disk — labelled ABSENCE OF EVIDENCE** | a sweep of this machine finds no loader that parses `SKILL.md`; Claude Code's own loader is not on disk to inspect. The positive documented statement is that *"the rendered `SKILL.md` content enters the conversation as a single message and stays there across later turns"* and that Claude Code *"does not re-read the skill file on later turns"* |
| Two auxiliary-file conventions coexist on this disk | flat sibling: `openusd-reference\SKILL.md:11` — *"Start with `reference.md` (in this skill's directory) … Read it via the Read tool when you need the details."* Subdirectory: the vendored `fastapi` skill and several marketplace plugin skills use a `references/` directory with markdown links. The **documented** example shows flat siblings (`reference.md`, `examples.md`) plus a `scripts/` subdirectory for executables |
| A skill's files need not sit beside it; loading is not purely placement | `pushback-core\SKILL.md:38-39` references `config/tiers/hard.md` / `soft.md`, which do **not** exist under that skill — they live at the plugin repo root and a `SessionStart`/`SubagentStart` hook (`hooks\hooks.json` → `resolve-tier.ps1`) injects the tier text as context |
| **Skill placement scope on this machine cannot settle the project-vs-user question** | every skill directory here is **plugin-owned** (`C:\claude-agents\` with `.claude-plugin\plugin.json`, surfaced namespaced as `coding-crew:<skill>`). **No bare `.claude\skills\` directory exists anywhere**, repo- or user-scoped. Settled instead from the documentation — see the next row |
| Documented skill locations, verbatim paths | `https://code.claude.com/docs/en/skills` (2026-09-10): personal `~/.claude/skills/<skill-name>/SKILL.md`; project `.claude/skills/<skill-name>/SKILL.md`; nested `<subdir>/.claude/skills/<skill-name>/SKILL.md` invoked as `/subdir:skill-name`; plugin `<plugin>/skills/<skill-name>/SKILL.md` invoked as `/plugin-name:skill-name`. Monorepo discovery: *"Claude Code loads project skills from `.claude/skills/` in the directory where you start it and in every parent directory up to the repository root"* |
| MCP `prompts` has no local precedent | the `prompts` capability is present in the vendored MCP SDK and used by **nothing** Theatre-authored. Serving skills over `prompts` would be a new integration, not an extension of an existing one |
| Named-layer authoring primitives exist | `define_prim.py:6-7`, `set_custom_string_attr.py:17-18`, `remove_payload.py:6`, `swap_payload.py:7`. **No `add_reference`-style handler** — payload-only |
| `stagelib` layer/stage creation surface | `create_or_open_layer.py:7`, `create_stage_file.py:7`, `add_sublayer.py:7`, `save_root_layer.py:5`, `set_default_prim.py`, `set_stage_metadata.py`. **Not found by name:** `create_layer`, `create_stage`, `save_layer` |
| `get_context()` must not supply the local root | `config.py` — `Context.proj_root` comes from `PROJECTS_ROOT_DIR` (= `T:`); doc 43 §0 / ADR 44 establish `UTheatreStageSettings::RootPath` as the local tree root, threaded from C++ |

---

## 2. Architecture at a glance

Three halves and two seams. The middle half — the assembly pipeline — is the only genuinely new code.
**rev 2 replaces the right-hand column: the AgentHost is gone, and what stands in its place is a
client-side skill directory plus one thin MCP shim over an endpoint that already ships.**

```
  KIT (git, plugin content)          theatre_py (handlers, GROUND TRUTH)     CLIENT + TRANSPORT
  ────────────────────────           ─────────────────────                    ──────────────────
  Content/BlockoutKit/               stagelib/_wrapper_layers.py   NEW  ┐     .claude/skills/          NEW
    kit.json  (8 props items)          the four templates, ONE copy    │       previz-scale/SKILL.md
    {item}.usda      variantSet      assetlib/author_kit_item.py   NEW ├─D17    blockout-assembly/SKILL.md
    {item}/luk/…     aggregator        (lead-run; Maya crate in)      │         assembly-publish/SKILL.md
    {item}/geo/…     _gpl + crate     assetlib/publish_assembly.py  NEW┘        kit-ceiling/SKILL.md
    {item}/mat/…     mtlx + preview     (human-run; v000, base pinned)          previz-verification/SKILL.md
         │                           stagelib/create_assembly_draft.py NEW              │  (placement: OD-13)
         │ ensure_dprim (SHIPPED)    primlib/add_assembly_part.py      NEW              │
         │ copy-on-first-use         assetlib/flatten_assembly.py      NEW      .mcp.json               NEW (W20)
         ▼                           stagelib/_assembly_strip.py       NEW        mcpServers: theatre
  {RootPath}/{proj}/publish/           (material + kind strip + assert)                 │
    {type}/dprims/{item}/            primlib/place_assembly_draft.py   NEW              ▼
      … the dprim copy               primlib/set_shot_instance_transform.py NEW  MCP shim            NEW (W19)
    {type}/dprims/{asset}/           querylib/report_asset_back_refs.py NEW  BLOCKED     tool list <- theatre_tools.json
      draft/{asset}_draft.usda       querylib/compare_previz_fidelity.py NEW             call -> POST /exec
      {asset}.usda      interface    querylib/list_blockout_tags.py  MODIFIED            │
      {asset}_base.usda variant      querylib/plan_blockout_sweep.py MODIFIED (C16)      ▼
      geo|luk|mat/base/v000/…        + x-mutation-scope per handler (R5, ADR 49)  TheatreAgentBridge  SHIPPED
                                       via tools/gen_theatre_api.py                POST /exec, GET /healthz
                                                                                   AsyncTask -> game thread
                                                                                        │
                                                                                        ▼
                                                                                   theatre_dispatch
```

**The seam that matters, and the one thing the shim must not get wrong.** `POST /exec` forwards
`{"cmd","args","kwargs"}` **verbatim**, so the shim is a name-mapper and an HTTP client and nothing else.
It must not validate, coerce, re-order or "helpfully" reshape arguments — the moment it does, there are
two implementations of the wire format and the plugin's own kwargs-dropping history (CLAUDE.md) is the
precedent for how that ends. **The tool-name spelling the shim chooses is a public contract** and is the
subject of ADR 50.

**The assembly pipeline, in order.** Every arrow is one narrow handler that pins exactly one invariant
(OF-7's atomics-first doctrine; §3/N1 names the invariants):

```
  ruler (queried bound or typed prior)          <- REQUIRED ARGUMENT, not a prompt (N3)
        │
  create_assembly_draft   ── pins: one root Xform named for the asset, Y-up/mpu=1, ruler recorded
        │
  add_assembly_part × N   ── pins: cm-in / scale-solved-in-UE-basis, under the root, checked payload
        │                     (calls the SHIPPED ensure_dprim + author_payload_checked)
  place_assembly_draft    ── pins: state="draft", exactly one tag, payload -> the DRAFT layer
        │
        ├──► REJECT: delete_prim (shipped) removes the stage prim. Draft layer stays on disk.
        │
  compare_previz_fidelity ── read-only. the numbers the approval prompt is built from
        │
        ▼  HUMAN APPROVAL  (N9: a human action in v1, not a model tool call. Exit condition stated)
        │
  flatten_assembly        ── pins: pure geometry, single root, zero material bindings, crate format
        │
  publish_assembly        ── pins: v000, variant "base", the 4-layer published layout, ONE grey material
        │
        ▼
  add_asset (SHIPPED, unmodified)  asset_category="dprims", asset_name=<assembly>  -> a normal,
                                   tagged, sweepable placeholder (N2 is why this needs no change)
```

**The honest statement about the gate, in doc 43 §2's tradition — rewritten for rev 2.** Nothing inside
`theatre_py` can stop a caller invoking `publish_assembly`. The `overwrite_token` in §6.4 is a
**report-was-generated guard**, not a consent gate — it makes criterion 6's "the gate saw the
back-reference report first" mechanically true and nothing more. Claiming the token is the HITL gate
would be false comfort, and that has not changed.

**What has changed is that a real gate now exists for one client.** In a Claude Code MCP session the
asset-scoped tool prompts by default (R4), and a permission rule can standing-allow the instance-edit
tool while leaving the asset-scoped one prompting. So the gate is no longer "nowhere"; it is
**"somewhere, per-client, and not in the contract."** Three statements, in decreasing durability:

1. **Durable:** ADR 49's classification, encoded as `x-mutation-scope` in `theatre_tools.json` (R5), and
   doc 41's server-side confirmation when it is built. These bind every client.
2. **Real today, per-client:** Claude Code's per-tool permission prompt. Binds this client only.
3. **Not a gate at all:** the `overwrite_token`, and any prose in a skill file.

**N9 is re-argued on that basis** rather than on rev 1's withdrawn "no seat exists" premise.

---

## 3. Decisions this design makes that the brief did not cover

Numbered so they can be argued with individually. None of these re-open a RULED item, and none of them
resolves a PROPOSED one — those are in §5.

**N1 — One invariant per handler, and the invariant is named.** OF-7's standing preference (many small
atomics; narrow tools reduce hallucination) is in direct tension with D20's *"pin it in the handler; do
not rely on the agent remembering."* They are reconciled by making every handler narrow **and**
self-enforcing rather than choosing between the two:

| Handler | The one invariant it owns |
|---|---|
| `create_assembly_draft` | there is exactly one root Xform and it is named for the asset (D20) |
| `add_assembly_part` | dimensions are cm, solved against the copied dprim's extent, in the UE basis (D6, ADR 45) |
| `place_assembly_draft` | a draft on a stage carries `state="draft"` and exactly one tag (D4, criterion 2) |
| `flatten_assembly` | the crate is pure geometry with no material opinion and no nested `kind` (D21) |
| `publish_assembly` | the published layout is the ingest app's shape, at `base`/`v000` (D8, D14, D15) |
| `set_shot_instance_transform` | an instance edit reaches the shot's `lay` layer and nothing else (D10) |

*Rejected:* one `assemble_building(recipe)` orchestrator. It would put all six invariants behind one
argument blob, make every failure a single opaque raise, and — the decisive objection — give the D10
gate one tool whose class depends on its arguments, which is what D10 consequence 1 forbids.

**N2 — An assembly is placed by the SHIPPED `add_asset`, unmodified, and the mechanism that allows it is a `theatre:kitVersion` stamp.** Under ADR 48's recommended option (a), a published assembly lives at
`{RootPath}/{proj}/publish/{type}/dprims/{asset}/{asset}.usda` — the same path shape
`ensure_dprim` and `add_asset`'s blockout branch already address. `add_asset.py:89-95`'s guard is
satisfied because the category genuinely *is* `dprims`. The non-obvious part: doc 43 §5.2 step 3 has
`ensure_dprim` short-circuit when `{final}/{name}.usda` exists and then **verify at step 7 that the
layer carries `theatre:kitVersion`**. So `publish_assembly` must stamp `theatre:kitVersion` on the
assembly's interface layer or `ensure_dprim` will reject a perfectly good assembly.

Stamping it is not a hack — it is the **provenance the assembly actually has**: the kit version whose
vocabulary it was built from. Value = the `kitVersion` read from `kit.json` at draft time, carried
through the draft layer's `customData` and re-stamped on publish. *Consequence:* criterion 2 is closed
with **zero** modification to `add_asset` and zero new placement path, which is the cheapest of C11's
three exits by a wide margin. *Two-way door* in itself; it rests on ADR 48's one-way choice.

**N3 — D5's ruler is a REQUIRED ARGUMENT, not a skill instruction.** The brief calls ruler-first "a hard
refusal condition" (`46:118`) but locates it in agent behaviour. A `## Rules` bullet is a prompt; an LLM
under length pressure will skip it, and criterion 5 ("the agent refuses to author when it has neither a
queried ruler nor a typed prior") would then be untestable without an LLM in the loop.

`create_assembly_draft` therefore takes `ruler: dict` as a **required positional** and raises unless it
validates:

```python
{"kind": "queried" | "prior",
 "source": str,          # queried: the prim path measured. prior: the named prior, e.g. "storey"
 "measured_cm": float,   # > 0
 "derivation": str}      # the arithmetic, free text, >= 1 non-space char
```

`kind="queried"` additionally requires `source` to parse as an absolute prim path (`startswith("/")`).
*Consequence:* criterion 5 becomes a unit test with no model involved — `test_draft_refuses_without_ruler`.
The skill's job shrinks to *producing* a valid ruler, which is what skills are good at. *Two-way door*
(a signature on an unshipped handler).

*Rejected:* validating the arithmetic in `derivation`. Parsing free-text arithmetic to check it is
consistent with `measured_cm` is a plausible-sounding trap: it would either be a toy parser the agent
learns to satisfy syntactically, or a second implementation of the agent's reasoning. The value of
`derivation` is that a human reads it in the approval block (§9.6).

**N4 — The cm→scale solve runs in the UE basis, on `read_asset_extent_ue_cm`, and is written through `apply_trs_on_layer`.** Pinned, because C12 shows the brief does not say it and getting it wrong
reproduces ADR 45's exact failure shape one level up:

```
extent_cm  = read_asset_extent_ue_cm(dprim_interface_path, f"/{item}")   # UE cm, UE basis
size_ue    = [extent_cm["max"][i] - extent_cm["min"][i] for i in range(3)]
scale_ue   = [size_cm_requested[i] / size_ue[i] for i in range(3)]        # UE basis throughout
apply_trs_on_layer(draft_layer, part_path, draft_stage, is_camera=False,
                   translate_ue=location_cm, rotate_ue=rotate, scale_ue=scale_ue)
```

`apply_trs_on_layer` (`_xform_authoring.py:57`) applies `ue_scale_to_usd` on both branches (`:143`,
`:172`), so ADR 45 compliance is inherited rather than re-implemented. **No new code in this design
calls `Gf.Vec3f(*scale)` or `SetScale` directly** — that is the rule, and the review check for it is a
grep. `is_camera` is always `False`: an assembly part is never a camera, which is also what keeps this
design clear of GT-2's documented camera-scale limitation (see N10).

**N5 — Degenerate-axis rule for the solve, pinned as a refusal with one narrow exception.** For each
axis `i`, with `ZERO_EXTENT_CM = 1e-3`:

- `size_ue[i] >= ZERO_EXTENT_CM` → `scale_ue[i] = size_cm_requested[i] / size_ue[i]`.
- `size_ue[i] < ZERO_EXTENT_CM` **and** `size_cm_requested[i] < ZERO_EXTENT_CM` → `scale_ue[i] = 1.0`.
  A flat source asked to stay flat stays flat, and **1.0 not 0.0**, because a zero scale is a singular
  transform: degenerate normals, undefined winding, and a prim that renders as nothing or as garbage
  depending on the renderer.
- `size_ue[i] < ZERO_EXTENT_CM` **and** `size_cm_requested[i] >= ZERO_EXTENT_CM` → **raise**, naming the
  axis, the item, and the measured extent. Asking a `plane` to be 300 cm thick is a request the kit
  cannot serve, and D18's escalation exit is the correct answer to it.

*Reasoning for `1e-3` cm (10 µm) is in §10.* *Two-way door.*

**N6 — The four-way write classification is by WRITE TARGET, not by intent, and a handler that writes to the ambient edit target is unclassifiable.** OF-2 asked for three classes (read / shot-scoped write /
asset-scoped write). Three is not enough to describe the layers this codebase actually has, and the
missing one is where the workhorse lives:

| Class | Write target | Blast radius | Gate policy |
|---|---|---|---|
| **R** read | nothing | none | none |
| **W-shot** | the shot's `lay`/`edits` layer | one shot's layout | none (D10: this is the default) |
| **W-stage** | `master`, or a scene/sequence layer | every shot in the sequence | none in v1 — this is the existing workhorse and gating it would break every current flow. Named, so nobody mistakes it for W-shot |
| **W-asset** | a layer under `{root}/{proj}/publish/...` | every placement of that asset, in every shot, forever | **always gated.** Not agent-callable in v1 (N9) |

The classification is **mechanically derivable** from the write target, which is why it is worth
preferring over an intent taxonomy: a reviewer can check it, and a test can check it. Its immediate
consequence is uncomfortable and correct: `add_asset` is **W-stage**, not W-shot — it authors the prim
and payload into master (`add_asset.py:192`) — and `primlib.set_prim_transform` /
`primlib.set_prim_transform_on_layer` are **unclassifiable** (C6). *Presented as the architect's
recommendation and a one-way door: **ADR 49**, §5/OD-5.*

**N7 — `primlib.set_shot_instance_transform` is added so the D10 instance path has a tool of its own class.** Signature and refusal rules in §6.6. It resolves the shot's `lay` layer internally from
`(stage_path, shot)` and **refuses if the resolved layer is a master layer or lies under a publish
tree**. Without it, the instance path is `set_prim_transform_on_layer` with a caller-supplied
`layer_path`, and the gate would have to inspect that argument to know the call's class — precisely what
D10 consequence 1 forbids. *Consequence:* `set_prim_transform_on_layer` stays exactly as shipped, is
used only by the sweep and by C++, and is **not served to any model** (§9.4) — its class is its
`layer_path` argument, so no name-keyed rule can gate it.

**N8 — Every asset-scoped write lives in `assetlib`. (rev 2: the reason is now generic, and the wildcard half is cancelled.)** rev 1 justified this by `dunia.json`'s `stagelib.*` wildcard, which is
in the deprecated tree; that specific hazard is gone and rev 1's W14 wildcard-replacement item is
**CANCELLED** (C7). The **placement discipline is kept**, on the general form of the argument: under any
name-keyed grant mechanism — Claude Code's `mcp__<server>__<tool>` rules, which support patterns like
`mcp__github__.*`, or whatever doc 41's server adopts — **a rule written over a library silently grants
every future member of that library.** So `publish_assembly` and `author_kit_item` are `assetlib`
modules, and `flatten_assembly` — which writes only the crate, but writes it into the publish tree — is
moved out of `stagelib` for the same reason.

The cost of the discipline is zero (a module goes in one directory rather than another). The benefit is
that a future permission rule of the shape "allow all `primlib`/`stagelib` calls" cannot sweep in a
W-asset write. **`querylib` remains read-only by convention only, not by enforcement** — §14 keeps that
as a standing trigger, and it is now more relevant, not less: a pattern rule over `querylib` is exactly
the rule a user would write to stop being prompted for read-only queries. *Two-way door.*

**N9 — RE-ARGUED AGAIN IN pass 3, AND IT NO LONGER LANDS THE SAME WAY. The blanket cut is narrowed: two
of the three W-asset tools stay out of the surface on grounds independent of any client behaviour; the
third is recommended for exposure with the F1 flag set. rev 2's main ground is withdrawn.**

**rev 1's argument is withdrawn.** It read: only jeeves can ask, jeeves executes nothing, therefore the
question has no seat, therefore do not hand an agent the destructive call. R4 removes the premise — a
Claude Code MCP session prompts on every tool call by default, and a permission rule can force the
asset-scoped tool to keep prompting while the instance-edit tool is standing-allowed. **A recommendation
whose stated reason has been withdrawn must be re-argued or dropped.** Re-argued:

**Steelman for exposing it (the case rev 1 never had to answer).** With a name-keyed prompt, the shape
D10 asks for is *available*: the model proposes `publish_assembly`, the client shows the tool name and
arguments, the human presses one key. That is closer to D10's *"propose a reading, one keystroke to
confirm"* than anything the AgentHost could have done — and it is arguably **better** than a human
typing the call, because the client shows the exact arguments rather than the human retyping them from
an approval block. Denying the model the tool also denies the human the diff.

**What pass 3 withdraws, before anything is re-argued.** rev 2 rested this cut on two grounds that F1
(R6) defeats:

- ~~"The prompt is per-client and this design would be asserting it as a property of the tool
  surface."~~ **Withdrawn as the main leg.** A server-set `_meta["anthropic/requiresUserInteraction"]`
  is not per-client — the shim emits it in its own `tools/list` entry, and Claude Code honours it *"even
  in `acceptEdits`, `auto`, and `bypassPermissions` permission modes"* with no "don't ask again". The
  `bypassPermissions` killer is specifically killed. **What survives is a much narrower residual:** the
  flag is an `anthropic/`-namespaced `_meta` extension, so a third-party client may ignore it silently.
  That is a real gap and it is not the gap rev 2 described — it is "a client that ignores our metadata",
  not "a mode our own user turns on".
- ~~"A permission rule is per-machine, hand maintained, and absent by default — there is no `.mcp.json`
  at all today."~~ **Withdrawn entirely.** The flag needs no `.mcp.json`, no rule, and no user action.
  It defaults **on** because we ship it on.

**A recommendation whose stated premise is withdrawn must be re-argued or dropped, and pass 3 is not
allowed to keep it merely because it liked the conclusion — nor to reverse it merely because a new
mechanism appeared.** Re-argued from the tools themselves:

**Ground A — the flag's INPUT does not exist, and this is independent of the flag.** F1 makes the gate
available; it does not make it *correct*. The flag is only right if it is set on the right tools, and
what decides "the right tools" is ADR 49's classification — **Status PROPOSED, unratified**, with
`x-mutation-scope` unbuilt (R5/W21). Setting it today means hard-coding a tool list inside a
**disposable shim**, which relocates rev 2's own hazard rather than removing it: instead of a
hand-maintained rule in a settings file that at least a user can read, it becomes a hand-maintained
literal in throwaway source nobody will re-read, and a tool omitted from that list is unflagged
**silently, in the unsafe direction**. Nothing is correctly labelled yet, so nothing can be correctly
flagged yet. This ground would hold if F1 had never been documented.

**Ground B — a guaranteed prompt is consent, not recovery, and it is not legible enough to consent
with.** This is the ground that actually decides the two hard tools, and it is also independent of F1:

- `assetlib.publish_assembly` **overwrites `v000` with no undo.** A prompt asks a question; it does not
  give you the previous bytes back. And the payload a human is being asked to approve is a path plus an
  `overwrite_token` — which ADR 49's own consequences already call *"a report-was-generated guard, not
  consent"*. The thing that would make the prompt evaluable is **D11's back-reference report, which is
  PROPOSED and unruled (OD-9)**, and the published location and interior filenames it writes are
  themselves unruled (OD-1/ADR 48, OD-4). **You cannot set a non-bypassable confirmation on a tool whose
  write target has not been decided** — the prompt would be guaranteed to appear and guaranteed to be
  uninformative, which is the worst combination available: it manufactures the appearance of a gate.
- `assetlib.author_kit_item` writes into **git-tracked engine content**. A yes-click dirties the engine
  fork's working tree, and this project's standing rule is that agents do not touch git — so nothing in
  the loop can restore it. No prompt design fixes that; only not serving the tool does.

**Ground C — the exit condition survives and SHORTENS.** F1 confirms step (c) is real, documented, and
exactly as rev 2 hoped. So the remaining work is (a) ratify ADR 49 and (b) emit `x-mutation-scope` per
W21 — both already on the worklist, neither large. **Architect's recommendation unchanged on this point:
serve `publish_assembly` and `author_kit_item` the moment (a) and (b) land and the shim sets the flag
from `x-mutation-scope == "write-asset"`.** Ground B's undo/legibility problem is then the remaining
question, and D11's report is its answer — which is one more reason OD-9 deserves a ruling.

**And the part that changes: `assetlib.flatten_assembly` should be served, with the flag set.** rev 2
cut all three W-asset tools together, and pass 3 finds no stated distinction between `flatten_assembly`
and the two W-asset draft tools §9.4 already grants a **standing `allow`** to
(`stagelib.create_assembly_draft`, `primlib.add_assembly_part`), on the explicit reasoning that they are
*"off-stage and discardable — a draft nobody approved harms nothing"*. `flatten_assembly` writes the
crate **of a draft the model itself authored**; it overwrites no live geometry and no published asset.
So rev 2 served two tools of a category under a standing allow while cutting a third of the same
category entirely — an inconsistency, not a policy. **F1 gives the correct shape: serve it with
`requiresUserInteraction` set, which is strictly safer than the standing allow the other two draft
tools get**, and it is a once-per-assembly call so F1's unbatchability (R6/F1 consequence iii) costs one
prompt, not forty-two.

**Two conditions on that flip, stated so it is not read as unconditional.** (i) It holds **iff ADR 48
rules that drafts and crates live in a tree separable from published assets** — "writes only a draft's
crate" must be a fact about a path, not a hope about a caller. Until OD-1/ADR 48 is ruled,
`flatten_assembly`'s write target is as unruled as `publish_assembly`'s and the flip is not yet safe.
(ii) The flag must be set from `x-mutation-scope`, not from a literal in the shim (ground A) — so this
flip is also downstream of W21, and is therefore an **exit-condition item, not a v1 change.**

**So: the cut is narrowed rather than kept or reversed.** v1 does not serve `publish_assembly` or
`author_kit_item`, on grounds A and B, both of which would hold with no F1 at all. `flatten_assembly`
moves from "not served" to "served with the flag, after ADR 48 and W21" — the one place where a new
mechanism genuinely changed the answer. Recorded in §5/OD-5 for the lead; all of it is the architect's
recommendation and none of it is a ruling.

**A consequence that must be designed for, not discovered — restated for the new transport.** rev 1's
version of this was about the AgentHost's allowlist producing a dispatch failure rather than a clean
refusal. The new failure mode is different and softer: a tool that is not in the MCP server's tool list
**does not exist** from the model's point of view, so naming it in a skill makes the model attempt a
call that the client rejects as an unknown tool. Not silent, but not informative either. So
`assembly-publish/SKILL.md` still names the trio explicitly **as the human's action**, with the first
rule stating that the model cannot call them and must stop at the approval block. §9.2 writes it that
way and §8/T6 keeps it honest.

**N10 — This design does NOT fix, and does not touch, the camera non-uniform-scale limitation. It characterizes it and adds a tripwire.** GT-2: `usd_conversion_utils.py:84-91` applies the world-basis
permutation to camera prims while conceding `C^-1 S C` is correct, and closes with "nothing in the
codebase authors [non-uniform camera scale] today". Zero tests construct a `UsdGeom.Camera`.

Attacking it: is this design that "nothing"? **No** — N4 pins `is_camera=False` for every part, and an
assembly root is an `Xform`. The refusal at `animlib\_camera_xform_classify.py:169-191` still holds the
camera path shut. So the limitation stays out of this feature's path.

But "no code path reaches it" is an unguarded assumption sitting under a *previz* feature whose entire
subject matter is cameras, and the docstring's own justification is the kind of sentence a later
cleanup deletes. So: **a characterization test that pins current behaviour and is named so it cannot be
mistaken for a correctness gate** (§8/T1), plus a §14 standing trigger. Fixing it is a change to a
ratified one-way door (ADR 45) for a case nothing exercises — wrong trade today, and §5/OD-6 raises it
so the lead can disagree.

**N11 — `flatten_assembly` never relies on the `.usd` extension meaning crate; it names the format and asserts it.** OF-7 flags the extension-default question. Rather than probe it, the design removes the
dependency:

```python
out = Sdf.Layer.CreateNew(out_crate_path, args={"format": "usdc"})
out.TransferContent(flat)          # flat = stage.Flatten(), post-strip
out.Save()
# post-condition, unconditional:
reopened = Sdf.Layer.FindOrOpen(out_crate_path)
assert reopened.GetFileFormat().GetFormatId() == "usdc"
```

*(The `formatId` spelling — `"usdc"` vs `"usd"` for the crate format plugin — is the one detail here the
implementer must confirm against the installed OpenUSD; the assert is written against whatever
`Sdf.Layer.CreateNew(..., args={"format":"usdc"})` actually produces, read back once.)* The probe
`Sdf.Layer.CreateNew("x.usd").GetFileFormat().formatId` remains useful for confirming the **existing
kit crates**, and is listed in §13 as a lead check, not as a dependency of this design. *Two-way door.*

**N12 — `flatten_assembly` is post-conditioned on geometry being present.** `stage.Flatten()` on a draft
whose dprim payloads failed to resolve produces a **valid, empty, publishable layer** — no error
anywhere, and the failure surfaces weeks later as a building that renders nothing. Given C10's finding
that the entire composition hangs off a variant selection at `cube.usda:10`, "the payloads resolved" is
not something to assume.

Assert, after the strip and before the export: the flattened layer contains **at least one prim spec
with `typeName == "Mesh"` per authored part**, and the assembly root's computed extent is non-degenerate
on at least two axes. Raise `AssemblyFlattenError` naming the parts with no mesh. *Consequence:* a
half-synced dprim tree fails loudly at flatten instead of publishing an empty asset — the same polarity
as doc 43's N3.

**N13 — The reject path removes the stage prim only; the draft layer stays on disk.** Brief D4's
corollary (`46:108-112`) requires a reject path so unflattened drafts do not accumulate on stages. The
minimal correct form is the **shipped** `primlib.delete_prim` on the placed draft prim: it removes the
only thing that makes the draft visible to `list_blockout_tags`, so D4's prune stays transient as the
brief intends.

Deleting the draft *layer* is deliberately not done: it is a file in the project tree, it is the only
record of what the agent built (and the input to a re-derivation), and adding a file-deleting handler to
close a housekeeping concern would be a W-asset tool with no gate. *Consequence:* draft directories
accumulate under `{...}/dprims/{asset}/draft/`. Named as a known, accepted cost in §15.

**N14 — Assemblies are sweepable, and flattening is exactly what makes them so.** Doc 43's N14 ruled
agent-assembled compositions non-sweepable in v1, because a group prim carrying a tag has children and
no payload, so "resolve" would mean delete-and-redefine. **A published assembly is not that shape.** It
is one prim with one payload and one tag (N2), so `replace_payload_checked` applies unchanged and doc
43's N14 does not bite. Recorded because the two documents otherwise appear to contradict each other:
doc 43 N14 governs *unflattened* multi-prim groups on a stage; this design never puts one there (D2).

**N15 — Tool names in skills are always fully qualified `lib.cmd` and always in backticks.** The
deprecated skill set had both idioms — bare at `coordinate_safety.md:13,20-21`, qualified at
`animation.md:13`. Three reasons to standardise on qualified: CLAUDE.md's dispatcher raises on a bare
name whose stem exists in two libs, so bare names are a latent ambiguity; it makes the tool references
in skills **machine-extractable**, which is what turns criterion 8 from a lead-verified claim into the
automated name-parity test in §8/T6; and — new in rev 2 — **the qualified `lib.cmd` name is the
`{"cmd"}` value `POST /exec` forwards verbatim**, so a skill that writes the qualified name is writing
the wire value rather than a description of it. *Two-way door.*

> **rev 2 caveat, and it is the reason ADR 50 exists.** `lib.cmd` contains a **dot**. Under MCP the
> permission rule is `mcp__<server-name>__<tool-name>`, so the tool name string becomes part of a
> permission-rule identifier. **Whether a dot in an MCP tool name is accepted by the server SDK, and
> whether it matches cleanly in a permission rule, is a HYPOTHESIS this design does not resolve** —
> **probe:** register one tool named `querylib.get_prim_bounds` through the shim, then attempt a
> `permissions.allow` entry of `mcp__theatre__querylib.get_prim_bounds` and confirm it (i) appears in
> `/mcp`, (ii) is callable, (iii) is matched by the rule. If dots are unusable, the mapping between the
> skill-facing `lib.cmd` name and the MCP tool name becomes a translation the shim owns — which is
> exactly the kind of quiet second spelling that breaks every skill reference at once. **ADR 50.**

---

## 4. Attacking the brief: the kill shot, and the acceptance criterion it actually needs

Brief 46 states its own kill shot (`46:339-346`): *"an approximate mass assembled from primitives is
good enough to make camera and blocking decisions that survive contact with the final asset" is
unproven.* Its mitigation is that the acceptance criterion must be camera-relevant, not "looks like a
building".

**Steelmanned, the premise is strong.** Previz decisions are decisions about *where the camera goes*,
*what lens*, and *where actors stand*. All three are functions of the subject's angular size and its
silhouette against the frame, not of its surface detail. A grey box of the right dimensions at the right
place constrains those three quantities as tightly as the final asset does.

**The unstated assumption:** that "right dimensions" is the whole of what a camera decision depends on.
It is not, and the brief's own D19 says so — `frame` exists because previz needs to shoot *through*
windows. The moment a decision depends on an aperture rather than a mass, dimensional fidelity stops
being sufficient.

**The probe, and where it lands.** C15 is the answer: the shipped tracers are AABB-based
(`check_camera_los.py:14`, `do_raycast.py:68`), so **the agent cannot verify a through-window sightline
at all** — the AABB reports the window as solid. So the feature's highest-value primitive is precisely
the one whose camera-relevance the blind agent cannot check. That is the kill shot's real edge, and it
is sharper than the brief's version of it.

**What follows, concretely.** The criterion has to be split by what is analytically checkable:

**KC-1 — Angular subtense at the shot's lens (analytic, sound).** For the placed assembly and the
shot's camera, compute the vertical and horizontal subtense
`2 * atan(size_cm / (2 * distance_cm))` and the frame-height fraction against the camera's vertical
FOV derived from `focalLength` / `verticalAperture`. **Pass condition: when the real asset lands, its
subtense is within `SUBTENSE_TOL = 0.10` of the blockout's.** Reasoning for 0.10 in §10 — it is a
3× margin under the smallest adjacent prime-lens ratio, so a previz *lens* decision survives the swap.
This is the criterion that makes the kill shot falsifiable.

**KC-2 — Ground footprint (analytic, sound).** Per-axis XY footprint from `get_prim_bounds`, within
`FOOTPRINT_TOL = 0.05`. This is what protects blocking distance and dolly clearance — the "too-small
street photographs exactly like a correct one from a too-close camera" failure in `46:122`.

**KC-3 — Whole-mass occlusion (analytic, coarse; the hole case is lead-eye-only).** `check_camera_los`
parity on a fixed ray fan from the shot camera. **Explicitly labelled `aabb_only: true` in the
handler's return**, with the hole-punched prims (`frame`, `arch`, `tube`) named as out of its reach.
Anything requiring a sightline *through* geometry is a lead visual check. Do not let a green KC-3 be
read as covering it.

`querylib.compare_previz_fidelity` (§6.7) computes all three. It is read-only, cheap, and it is the only
new handler in this design that exists purely to make an acceptance criterion testable.

**The timing problem, and why it upgrades D13.** KC-1 and KC-2 can only be *evaluated* when the final
asset exists — which by definition is after previz. So the numbers and the camera they were measured
against must be **recorded at authoring time** or the check is unrunnable later. That is exactly what
D13 (stamp the recipe as `customData`) provides, and it reframes D13 from "nice provenance" to **the
mechanism that makes the brief's own kill shot falsifiable at all**. D13 is PROPOSED; §5/OD-7 raises it
with that argument attached.

**Where this design says: do not build it in v1.** Three cuts, with reasoning:

1. **The Manhattan street is not the v1 proving ground.** The brief's own risk section says *"prove the
   pipeline on stairs before betting a street on it"* (`46:346`) and its criterion 1 is a stairs
   round-trip — but its problem statement is forty buildings. Those are different bets. **v1 proves
   stairs, then exactly one building type, and KC-1/KC-2 are measured on that one building against the
   first real asset that replaces it.** A street is v2, and the trigger to start it is a passing KC-1 on
   the single building — not a schedule.
2. **The model-invocable asset-scoped write** (N9). **pass 3: re-argued a second time, and NARROWED —
   this is no longer a blanket cut.** rev 1's ground ("no gate exists in this host") was withdrawn by
   R4. **rev 2's ground is now withdrawn too:** it read "the available gate is per-client and defeated by
   a documented `bypassPermissions`/`dontAsk` mode", and R6/F1 documents a **server-set**
   `_meta["anthropic/requiresUserInteraction"]` flag that our own shim emits, that needs no client
   config, and that Claude Code honours *even in* `bypassPermissions` — so the gate is transport-side,
   defaults on because we ship it on, and the `bypassPermissions` objection is dead. What is cut, and on
   grounds that hold with no F1 at all:
   - **`assetlib.publish_assembly` and `assetlib.author_kit_item` — still cut.** Not because a gate is
     unavailable, but because **nothing is correctly labelled yet** (ADR 49 is unratified,
     `x-mutation-scope` unbuilt, so the flag could only be driven from a hand-maintained literal in a
     disposable shim, unsafe by omission) and because **a guaranteed prompt is consent, not recovery** —
     `v000` overwrite has no undo, its payload is a path plus a `report-was-generated` token, D11's
     back-reference report that would make it evaluable is PROPOSED (OD-9), and `author_kit_item` writes
     git-tracked engine content that nothing in the loop can restore.
   - **`assetlib.flatten_assembly` — NO LONGER CUT.** It writes only the crate of a model-authored
     draft, i.e. the same discardable-draft category §9.4 already grants a standing `allow`, so cutting
     it while allowing `create_assembly_draft` and `add_assembly_part` was an inconsistency. Recommended
     **served with the F1 flag set** (strictly safer than the standing allow the other two get, and one
     prompt per assembly rather than per part) — **conditional on ADR 48 and W21**, so it is an
     exit-condition item rather than a v1 change.

   See N9 for the full re-argument, including what F1 does *not* fix (a third-party client may ignore an
   `anthropic/`-namespaced `_meta` field silently).
3. **A `regenerate_assembly` handler.** Regeneration in this design is *re-running the draft → flatten →
   publish trio*, with `publish_assembly` as the single gated write. A separate handler would be a
   second implementation of the same sequence differing only in that it overwrites — i.e. one handler
   whose class depends on whether the target exists, which is D10 consequence 1's failure mode again.

---

## 5. Open decisions requiring a lead ruling — presented, not buried

**Every item here is genuinely open, with one exception, and the exception is NOT a ruling.** Nothing
below has been ruled by the lead. **OD-13 is marked CLOSED BY DOCUMENTATION in pass 3** — its blocking
unknown was dissolved by R6/F3, and the placement it adopts is still only the architect's
recommendation, open to being overruled. Everything else remains a request to the lead. Recommendations
are labelled as the architect's and nothing else. Items OD-1 through OD-7 correspond to brief 46's PROPOSED tags and to the
one-way doors this design found; OD-8 through OD-11 are smaller and mostly two-way, listed so they are
not resolved silently.

> **rev 2: OD-12 through OD-15 are new**, all arising from the transport reality that replaced the
> AgentHost. **None is a one-way door except through ADR 50's tool-name spelling**, and three of them
> (OD-12, OD-13, OD-14) gate the four small transport items that in turn gate every model-facing
> acceptance criterion — so they are the cheapest high-value rulings on this list. **OD-5 was re-based**
> and lost its AgentHost-specific second half; **no pass-1 item was rendered moot**, and rev 2 resolves
> none of them by fiat.

### OD-1 — Where does an agent-emitted assembly publish, and how does it carry a tag? **(brief C11/OF-4; ONE-WAY DOOR; ADR 48)**

**Question.** Does an assembly publish under the `dprims` category in the local project tree —
`{RootPath}/{proj}/publish/{type}/dprims/{asset}/` — or somewhere else?

**Architect's recommendation: yes, `dprims`.** It satisfies `add_asset.py:89-95`'s shipped guard with no
code change (N2), it reuses `ensure_dprim` and the whole shipped placement path, and it keeps
`v000`-provenance and `dprims`-category provenance saying the same thing. The cost is that `dprims` then
means two things — "a copied kit primitive" and "an assembled placeholder" — which is a real semantic
smear and the reason this needs a ruling rather than a default.

**Why one-way:** the publish path shape is consumed by the ingest app (D14, RULED), which the lead owns
and this project does not. Moving it later means moving already-published assets and whatever the ingest
app has recorded about them. **Full alternatives, consequences and ratification checklist: ADR 48.**

### OD-2 — Re-confirm doc 43's OD-A: is the blockout tag captured at placement? **(OF-1; provenance repair)**

Doc 43 §4 records OD-A as RULED with a verbatim quote; `43:727` records the same decision as
*"UNRULED; its former 'ruling' was fabricated and retracted."* This design inherits it — `place_assembly_draft`
and `add_asset` both take the tag as a required argument on the blockout path, and criterion 2 depends
on exactly one tag existing at placement.

**No recommendation is offered on the substance**, because the substance may already have been ruled and
this document must not re-rule it. **The request is narrow: confirm (or deny) that the tag is captured
at placement, so doc 43's contradiction can be repaired and W1/W5 unblocked.** If it is confirmed, the
design is unchanged. If it is denied, `place_assembly_draft` needs a tag-after-placement path and D4's
prune becomes load-bearing for longer.

### OD-3 — Re-confirm doc 43's OD-B: `PROJECTS_ROOT_DIR` (`T:`) is for finished assets only. **(OF-1; provenance repair)**

Same contradiction: §4 marks OD-B RULED/CLOSED, `43:995` says *"see OD-B, PARTIALLY re-opened."* This
design depends on it twice — the draft and published assembly land under `RootPath`, never `T:`, and
`config.py`'s `Context.proj_root` (= `PROJECTS_ROOT_DIR`) is never read by any new handler. **Request:
confirm, so the dependency is on a ruling rather than on an ambiguous record.**

### OD-4 — The exact published interior filenames, including the crate and the version segment. **(D15 says the interior is a one-way door; ONE-WAY)**

D15 RULED the shape (`{asset}.usda` → `{asset}_{variant}.usda` → `{dept}/{variant}/{ver}/...`) and that
`_gpl_` is the layer token wrapping a binary `_geo.usd`. It does not spell out the versioned crate's
filename, and the kit's current crate (`cube_geo.usd`) has no variant or version segment.

**Architect's default, needs confirmation against the ingest app:**

```
{RootPath}/{proj}/publish/{type}/dprims/{asset}/
  {asset}.usda                                    interface; variantSet stub -> payload @./{asset}_base.usda@
  {asset}_base.usda                               -> payload @./luk/base/v000/{asset}_base_luk_v000.usda@
                                                  custom token[] ldv:publishedVersions = ["v000"]
                                                  custom string theatre:kitVersion = "<kit.json kitVersion>"   (N2)
  geo/base/v000/{asset}_base_gpl_v000.usda        thin wrapper -> payload @{asset}_base_geo_v000.usd@</{asset}>
  geo/base/v000/{asset}_base_geo_v000.usd         THE CRATE (flatten output)
  luk/base/v000/{asset}_base_luk_v000.usda        subLayers = [ ../../../geo/base/v000/..._gpl_v000.usda,
                                                                ../../../mat/base/v000/..._mat_v000.usda ]
  mat/base/v000/{asset}_base_mat_v000.usda        the single blockout material + one binding at the root
  draft/{asset}_draft.usda                        the pre-flatten draft (retained, N13)
```

**Two sub-questions inside it.** (i) Is the crate `{asset}_base_geo_v000.usd`? (ii) **What version
segment do *kit* items get** when D15's "must gain the version segment" is applied to them? D8 makes
`v000` mean "pre-publish previz-grade agent output", which a lead-authored kit item is not.
*Architect's default: kit items are `v001`* — hand-authored, hand-verified content, with `v000` reserved
as the agent-output provenance flag. Two-way at the kit (git-tracked, regenerable by `author_kit_item`)
but it interacts with D8's semantics, so it needs a word.

### OD-5 — Adopt a four-way write classification for doc 41, and decide when the asset-scoped writes become model-invocable. **(C4/C5/C6/OF-2; ONE-WAY DOOR; ADR 49 — RE-BASED in rev 2)**

**Question, three parts now.** (i) Does doc 41's HITL table adopt **R / W-shot / W-stage / W-asset**
(N6) instead of read-only/mutating? (ii) Is the classification encoded as `x-mutation-scope` in
`theatre_tools.json`, emitted from a **per-handler declaration** because nothing can be inferred (R5)?
(iii) Are the asset-scoped writes exposed as model-invocable tools in v1, or held back until the
classification is ratified and `anthropic/requiresUserInteraction` is set from it (N9)?

**Architect's recommendation, part (iii) REVISED IN pass 3:** adopt the four-way classification; encode
it as `x-mutation-scope` with a `"unclassified"` default so the 88-tool backfill can be gradual; and
**hold `publish_assembly` and `author_kit_item` back in v1 — but not `flatten_assembly`, which is
recommended for exposure with F1's `_meta` flag once ADR 48 and W21 land.** rev 2's recommendation here
was a blanket hold justified by "the available gate is per-client"; **R6/F1 withdraws that
justification** (the flag is server-set and survives `bypassPermissions`), so the hold now rests on two
F1-independent grounds — nothing is correctly labelled yet, and a guaranteed prompt is consent rather
than recovery on an undo-less `v000` overwrite. The exit condition is correspondingly **two steps, not
three** (ratify this ADR → emit `x-mutation-scope`; setting the flag is documented and small). Full
re-argument in N9.

**What rev 2 removed from this item.** rev 1's part (ii) asked the lead to choose between granting the
publish trio to `jeeves`, granting it to `dunia`, or changing the host to give `dunia` a `can_ask_user`
seat. **All three options are moot: they are options about the deprecated AgentHost.** They are not
deleted from ADR 49 — they are marked moot there with the reason, so a reader can see they were
considered.

**Why one-way:** the classification changes a public tool contract, and it changes the generated
artifact a client is prompted against (`theatre_tools.json`) — the same reason ADR 45 called itself
one-way. **Full record: ADR 49.**

### OD-6 — Does the camera non-uniform-scale limitation stay open? **(N10; touching it means amending ratified ADR 45)**

`usd_conversion_utils.py:84-91` applies the world-basis permutation to cameras and concedes `C^-1 S C`
is correct. Nothing in this design reaches it (N10). **Architect's recommendation: leave it, add the
characterization test (§8/T1) and the §14 trigger, do not amend ADR 45 for a case nothing exercises.**
Raised because it is an unguarded assumption underneath a feature about cameras, and because the lead
may prefer to close it while the context is loaded.

### OD-7 — D13: stamp the recipe as `customData` on the assembly root? **(brief PROPOSED at `46:205`; possibly one-way)**

The brief argues D13 on provenance grounds (destructive overwrite otherwise erases the only record).
**This design adds a second, stronger argument: §4's KC-1/KC-2 can only be evaluated after the real
asset lands, so the ruler, derived dimensions and the previz camera must be recorded at authoring time
or the kill-shot check is unrunnable.** Without D13, criterion 4 is checkable and the kill shot is not.

**Architect's recommendation: adopt it**, stamping `customData["theatre:recipe"] = {ruler, derived_cm,
parts: [...], kit_version, previz_camera, measured_subtense}` on the assembly root in the
`{asset}_base.usda` layer. **Possibly one-way:** `customData` on a published asset root is consumed —
or rejected — by the ingest app, which the lead owns. If the ingest app is strict about unknown
`customData`, the recipe needs a different home and this becomes a real decision rather than a free one.

### OD-8 — Is stairs the first assembly, and is one building the v2 trigger? **(brief PROPOSED at `46:50`; two-way)**

The brief lists "stairs as a kit primitive" in its non-goals with **PROPOSED — build it as the first
assembly instead**, and criterion 1 is written as a stairs round-trip. §4 goes further and cuts the
street from v1. **Architect's recommendation: stairs first (it exercises the whole pipeline with ~6
parts), then exactly one building type with KC-1/KC-2 measured against the first real asset that
replaces it, and only then a street.** Cheap to change; raised because §4's scope cut is a real
reduction against the brief's problem statement and should not be absorbed silently.

### OD-9 — D11's back-reference report and D12's overwrite mechanics. **(brief PROPOSED at `46:194`, `46:199`; both block criterion 6)**

Both are mechanisms this design has specified but cannot build unruled (C17).

- **D11.** Architect's recommendation: build `querylib.report_asset_back_references` (§6.8, read-only)
  and make `publish_assembly` **require** an `overwrite_token` derived from it whenever the target
  `v000` already exists. The token is a *report-was-generated* guard, in the proven shape of
  `plan_blockout_sweep.py:647`'s `compute_plan_token`; §2 states plainly that it is not consent.
- **D12.** Architect's recommendation: adopt both halves the brief names — `Sdf.Layer.Find` +
  `Reload(force=True)` after export (precedent verified at `flatten_stage_for_clip.py:40-42`) and
  `ensure_dprim`'s tmp-then-rename with its measured retry budget. The live-UE-reload half of criterion
  6 is **lead-verified-only** regardless of the ruling; no automated test in this suite reaches the
  editor.

### OD-10 — D20: single root Xform named for the asset. **(brief PROPOSED at `46:285`; two-way, but it is a silent-failure guard)**

The brief's reasoning is verified-adjacent and this design agrees: `geo/cube_gpl.usda` payloads
`@cube_geo.usd@</cube>` (C10), so the crate's root prim name and the `_gpl_` wrapper's payload target
must agree or the payload is unresolvable — an empty prim in the viewport with no error anywhere.
**Architect's recommendation: adopt, and pin it in `create_assembly_draft` rather than in a skill**
(exactly as D20 says). Raised only because it is tagged PROPOSED and the design leans on it hard: N1
gives `create_assembly_draft` this invariant as its whole job.

### OD-11 — Smaller items, defaults taken, all two-way, listed so they are visible

| # | Decision | Architect's default | Why it is cheap to change |
|---|---|---|---|
| a | Blockout grey value | linear `(0.18, 0.18, 0.18)`, `roughness 0.8`, `metallic 0` | a colour in a destructively regenerated file (§10) |
| b | `ASSEMBLY_PART_LIMIT` | 250 parts, refuse above | a refusal threshold in one unshipped handler (§10) |
| c | Part naming | `{kit_item}_{NNN}`, auto-suffixed, `^[a-z][a-z0-9_]*$` | internal to the draft; not a published path |
| d | Draft layer location | `{...}/dprims/{asset}/draft/{asset}_draft.usda` | not addressed by `get_asset_path`; invisible to the interface |
| e | Does `list_blockout_tags` report the draft ROOT? | **yes**, with `state: "draft"` — criterion 3 asks for zero *rogue* entries, not for invisibility (§8/T3 asserts both halves) | one branch in one handler |
| f | Kit item colour policy after D21 | unchanged — the per-item palette stays; D21's strip is assembly-only | D21's own text scopes the palette argument to "at kit level" |

### OD-12 — Which MCP server does v1's tool path use, and what is doc 41's server's relationship to `TheatreAgentBridge`? **(NEW in rev 2; R1/R2; the second half is DOC 41's question, not this document's)**

**Question, two parts.** (i) Does v1 build the thin MCP shim over the shipped `POST /exec` (R2 option
ii), or wait for doc 41's native C++ server (option i)? (ii) Once doc 41's server exists, does it
subsume `TheatreAgentBridge`, wrap it, or run beside it?

**Architect's recommendation on (i): build the shim, and treat it as disposable.** It is the only thing
that lets these five skills be exercised without blocking on another feature, its whole content is
name-mapping plus one HTTP POST, and the endpoint it wraps already ships with the game-thread hop that
makes stage mutation safe. *Two-way door* — the shim is throwaway by construction; ADR 50's tool-name
spelling is the part that is not.

**No recommendation is offered on (ii), deliberately.** `TheatreAgentBridge` is a shipped plugin module
and doc 41's server is doc 41's design. Answering it here would be this document ruling on another
document's architecture. **Raised so it is visible rather than assumed**, and flagged because the shim
makes it *look* answered: a reader could conclude from the §2 diagram that the bridge is the permanent
transport, and this document is not claiming that.

### OD-13 — ~~Where do the five `SKILL.md` directories live~~ **CLOSED BY DOCUMENTATION, pass 3.** Project scope, under the plugin's existing `.claude\`. **(NEW in rev 2; closed 2026-09-10 on R6/F3 — NOT by a lead ruling)**

> **How this closed, stated precisely because provenance discipline is the standing rule on this run.**
> **No lead ruling closed OD-13.** It was blocked on one unknown — *"the lead knows where sessions
> actually start; this document does not"* — and R6/F3 (documentation-verified 2026-09-10, source
> `https://code.claude.com/docs/en/skills`) shows that unknown **does not gate the answer in either
> direction**. The adopted placement is the **architect's recommendation**, unchanged from rev 2; what
> changed is that its one stated objection is dissolved. The lead may still overrule it.

**Adopted (architect's):**
`C:\dev\UnrealEngine\Engine\Plugins\Theatre\.claude\skills\<skill-name>\SKILL.md`, one directory per
skill. Three reasons, all previously stated and none of them the blocker:

1. **That directory already exists** — it holds `agent-memory\` and `settings.local.json` (R3), so this
   adds a sibling rather than a new convention.
2. **It rides in git with the plugin**, beside the `theatre_py` handlers the skills name, so a skill and
   the tool surface it references version together.
3. Personal scope would load Theatre skills in unrelated projects; a Theatre plugin buys namespacing at
   the cost of standing up a plugin, which is only worth it when the skills are distributed to other
   machines.

**Why the start-directory objection is dissolved — both directions, from F3's two verbatim rules.**
rev 2's blocker was that project skills load *"in the directory where you start it and in every parent
directory up to the repository root"*, and since the repository root is `C:\dev\UnrealEngine` with the
plugin several levels down, a session started at the engine root would not see them. That is true **at
startup only**, and F3 states what happens instead: *"Skills in a `.claude/skills/` directory below
where you started don't load at startup. They load the first time Claude reads or edits a file in that
subdirectory and stay available for the rest of the session."*

| Session started at | When the five skills load |
|---|---|
| The plugin, or anywhere below it | **at startup** — the plugin's `.claude\skills\` is at or above the start directory |
| `C:\dev\UnrealEngine` (the engine root) | **lazily, on the first read or edit of a file inside the plugin** — then available for the rest of the session |

**The second row is self-selecting rather than a failure**, and that is the whole argument: a session at
the engine root that never touches the Theatre plugin is a session in which these skills would be noise.
The trigger for loading them is the same event that makes them relevant.

**The one residual, stated rather than hidden: skills are not loaded from a path never visited in a
session.** So a Theatre task driven entirely through MCP tool calls — no file read, no file edit, purely
`querylib.*` and `primlib.*` against a live stage — started from the engine root, would **never touch a
file inside the plugin and would therefore never load these skills.** That is not hypothetical for this
feature: §9's whole point is a model driving `theatre_py` handlers, which touches no plugin file at all.
**Mitigation, and it is cheap:** the user invokes the skill by name (`/previz-scale`), or the session is
started inside the plugin, or the engine-root path gets a one-line pointer. Milestone 1.5 should check
this explicitly — see §13.

**Verified from the official documentation (2026-09-10), not from this disk** — every skill directory on
this machine is plugin-owned (`C:\claude-agents\`, namespaced `coding-crew:<skill>`) and **no bare
`.claude\skills\` exists anywhere**, so disk cannot settle it. The documented options:

| Option | Path | Invoked as | Shared via git |
|---|---|---|---|
| **(a) project** | `C:\dev\UnrealEngine\Engine\Plugins\Theatre\.claude\skills\<name>\SKILL.md` | `/<name>` | **yes** |
| (b) personal | `~/.claude/skills/<name>/SKILL.md` | `/<name>` | no |
| (c) Theatre plugin | `<plugin>/skills/<name>/SKILL.md` | `/theatre:<name>` | yes, via the plugin |

**pass 3 completes the option list from F3**, which documents more locations than rev 2 listed:
enterprise managed-settings, nested monorepo `<subdir>/.claude/skills/...` (invoked `/<subdir>:<name>`),
and `--add-dir` directories. **None changes the verdict** — managed settings are an enterprise
distribution mechanism, the nested form is what (a) already is relative to the engine root, and
`--add-dir` makes loading depend on how a session happens to be launched, which is the coupling the
adopted answer avoids. **Option (a) as adopted above stands; the recommendation paragraph rev 2 wrote
here is superseded by the CLOSED block at the top of this item and is not repeated.**

### OD-14 — Is `.mcp.json` project-scoped (committed) or local? **(NEW in rev 2; R3; two-way, but it has a secrets dimension)**

Project scope puts `mcpServers` in a committed `.mcp.json`; local and user scope put it in
`~/.claude.json`. **Architect's recommendation: project scope**, so the server definition travels with
the plugin and a new machine is one checkout from a working tool surface.

**The caveat that makes it worth asking.** The shim's target is
`http://localhost:<UTheatreAgentSettings::ToolBridgePort>/exec`, and the port is an editor
`Config = Editor` setting a user can change. A committed `.mcp.json` therefore hard-codes one machine's
port into version control, and a mismatch fails as "the tool list is empty" rather than as an error.
Options: commit the default port and accept the coupling; read it from an environment variable; or have
the shim discover it via `GET /healthz` across a small range. *Architect's default: commit the default
port and document it*, because the alternative is a discovery mechanism nobody needs yet. **No secret
belongs in this file** — unlike the MCP documentation's `headers: {Authorization: ...}` example, the
bridge is localhost-only and unauthenticated, which is itself worth the lead's attention (doc 41
records the auth model as an unratified one-way door).

### OD-15 — Do skills stay fully self-contained, or move to a two-tier shape served over MCP `prompts`? **(NEW in rev 2; the architect's call, two-way, recorded because it bears on criterion 8. pass 3: RE-EXAMINED against R6/F5 and KEPT at self-contained, on a narrower argument — hot-path vs cold-path material, not "references are worse")**

Progressive disclosure via a flat sibling `reference.md` — the documented pattern and the local crew
precedent (`openusd-reference\SKILL.md:11`) — **binds a skill to a filesystem and a `Read` tool.** A
Claude Code session has both. A third-party MCP client has neither.

- **(i) self-contained** — every skill is one `SKILL.md`, no sibling reads. Survives the transport swap
  untouched. Costs: the file carries everything, under the documented 500-line guidance.
- **(ii) two-tier** — `SKILL.md` plus `reference.md`, with doc 41's future C++ server serving the
  reference as an **MCP resource**. Richer, and **not transport-invariant**: a skill that reads a sibling
  file is not portable to a client without a filesystem.

**Decision taken in §9: (i) for all five skills**, because re-scoped criterion 8 asks precisely for
transport-invariance and a sibling read would forfeit it for a benefit none of the five needs — the
longest of them fits comfortably under 500 lines. **Recorded rather than assumed** because it is a real
fork, and because (ii) becomes the right answer the moment a skill needs a large table. **Note also that
MCP's `prompts` capability, while present in the vendored SDK, is used by nothing Theatre-authored** —
serving skills over `prompts` has **no local precedent** and would be a new integration, not an
extension of an existing one. Do not cost it as free.

**RE-EXAMINED ONCE IN pass 3 against R6/F5, and KEPT — on a different argument than rev 2's.** F5 is
the strongest case (i) has had to answer: read-on-demand references are **natively supported, not a
workaround**, and the documentation names *"large reference docs, API specifications, or example
collections"* as exactly the material that should not load every run — which sounds like a description of
the kit vocabulary table, the typed ruler priors and the worked arithmetic these five carry. But the
principle's premise is that the material is needed *sometimes*, and **all three of those are hot-path,
not cold-path**: the ruler priors are consulted on every sizing decision the skill exists to govern, the
kit vocabulary on every part placed, the worked arithmetic is the thing being taught rather than looked
up. Deferring material that is needed on every invocation converts one message into a message plus a
tool round-trip and saves nothing. So (i) is kept because the tables are **small and hot**, not because
references are inferior — and it keeps criterion 8's transport-invariance for free. **The bulky tables
therefore stay inline, in `SKILL.md`, counted against the 500-line guidance** — §9.1's five files are
sized on that basis. **Revisit trigger, and it is concrete now rather than vague:** the moment a table
goes cold or large — W16 taking the kit from 8 items to 14 with per-item authored extents, or a
per-typed-prior citation table — the material stops being hot-path and (ii) becomes correct. At that
point split *only the cold table*, not the skill.

### OD-16 — `wedge`'s measured geometry is short in X and not X/Z-centred, against brief 46 D19's explicit spec. Is that intentional? **(NEW, added 2026-09-10 with C19; two-way, but the content is lead-authored, not this design's to change)**

Measured: X spans -0.289 to +0.566 (0.855 wide, not 1.0) and is not centred on the origin; Y and Z match
spec. D19 states all five architectural primitives are X/Z centred. **A worker's inference that the
asymmetry is deliberate — because D19 also specifies an apex edge at +X — is recorded and rejected in
C19**: an apex at +X does not require an off-centre span, and D19 does not say otherwise. **No
recommendation is offered here.** This is lead-authored kit content; the architecture's role is to
surface the discrepancy, not to guess whether it is a defect in the crate or an intentional deviation
from the brief's own spec. Resolving it either way is cheap (re-author the crate, or amend D19's text)
but the crate must not be silently "fixed" against a guessed intent.

### OD-17 — Adopt `frustum_rect` (matching brief 46 D19) or keep the on-disk `frustumrect` spelling, and only then author its wrapper layers. **(NEW, added 2026-09-10 with C19; held pending the naming call because it requires renaming lead-authored content)**

The crate at `props\frustumrect\geo\frustumrect_geo.usd` has no wrapper layers, no `kit.json` entry and
no thumbnail yet — it is geometry only. **Architect's recommendation (not a ruling): adopt
`frustum_rect`**, matching D19's own spelling, because underscores survive MCP tool-name transport where
dots do not (ADR 50) and this name will propagate into a dprim directory, an asset name, and the
agent-facing tool surface — all places a later rename is expensive. **Held, not defaulted**, because
adopting it means renaming lead-authored content rather than a two-way documentation choice. Note
separately (C19) that the crate carries a baked 45-degree rotation whose consequence for the D6
cm-to-scale solve is a `sqrt(2)` HYPOTHESIS pending a probe — that is independent of the naming call and
does not block it either way.

---

## 6. The Python half — handler inventory

All new modules obey the auto-discovery rules from CLAUDE.md: dispatchable module **stem == public
function name**; `_`-prefixed modules are non-dispatchable; **all `pxr` imports inside function bodies**,
never at module level. Every handler is classified per N6 for doc 41's table (**R** / **W-shot** /
**W-stage** / **W-asset**).

**rev 2 addition: every new dispatchable module carries a module-level
`THEATRE_MUTATION_SCOPE = "<read|write-shot|write-stage|write-asset>"` declaration**, which
`tools\gen_theatre_api.py` emits as `x-mutation-scope` in `theatre_tools.json` (R5). It is a declaration
rather than an inference because a `theatre_py` handler's write target is a runtime path and is not
statically derivable — see R5 for why a "clever" derivation is worse than none. The declaration sits
beside the `_`-prefix and stem-matches-function rules as a house convention for new handlers; the 88
shipped tools default to `"unclassified"` and are backfilled separately (§8/T13).

**Two rules that apply to every item below.**
1. **No new code calls `get_asset_path` positionally.** Its `(category, type)` parameter order against a
   `(type, category)` path order (`get_asset_path.py:4-5` vs `:34-36`, self-documented `:22-24`) is
   load-bearing and must not be fixed — so the only safe defence is keyword arguments at every new call
   site. A swapped positional call builds a plausible wrong path and cannot raise.
2. **No new code calls `add_payload` directly.** `add_payload.py:29-37` falls back to an absolute path in
   silence and `:44` returns `True` unconditionally. Use `_payload_authoring.author_payload_checked`
   (`primlib\_payload_authoring.py`, shipped).

### 6.0 Inventory table

| Module | Signature | Class | Status |
|---|---|---|---|
| `stagelib/create_assembly_draft.py` | `create_assembly_draft(proj_root, proj_name, asset_type, asset_name, ruler: dict, kit_version: str) -> dict` | **W-asset** | NEW · blocked on OD-1 |
| `primlib/add_assembly_part.py` | `add_assembly_part(draft_layer, asset_name, kit_item, size_cm: list, location_cm: list, rotate=None, part_name=None, proj_root=None, proj_name=None, kit_source_dir=None) -> dict` | **W-asset** | NEW · blocked on OD-1 |
| `primlib/place_assembly_draft.py` | `place_assembly_draft(stage_path, draft_layer, asset_name, blockout_tag, location_cm) -> dict` | **W-stage** | NEW · blocked on OD-2 |
| `assetlib/flatten_assembly.py` | `flatten_assembly(draft_layer, out_crate_path) -> dict` | **W-asset** | NEW |
| `assetlib/publish_assembly.py` | `publish_assembly(proj_root, proj_name, asset_type, asset_name, crate_path, recipe: dict, overwrite_token: str \| None = None) -> dict` | **W-asset** | NEW · blocked on OD-1, OD-4, OD-9 |
| `assetlib/author_kit_item.py` | `author_kit_item(kit_root, item_name, item_type, crate_path, color_rgb: list, display_name=None) -> dict` | **W-asset** | NEW · blocked on OD-4(ii) |
| `primlib/set_shot_instance_transform.py` | `set_shot_instance_transform(stage_path, shot, prim_path, translate_cm=None, rotate=None, scale=None) -> bool` | **W-shot** | NEW |
| `querylib/compare_previz_fidelity.py` | `compare_previz_fidelity(stage_path, prim_path, camera_prim_path, published_asset_path=None) -> dict` | **R** | NEW |
| `querylib/report_asset_back_references.py` | `report_asset_back_references(stage_path, asset_path) -> dict` | **R** | NEW · **BLOCKED on OD-9 (D11)** |
| `querylib/list_blockout_tags.py` | signature unchanged; adds the D4 draft prune | **R** | MODIFIED |
| `querylib/plan_blockout_sweep.py` | signature unchanged; state gate inverted to an allowlist (C16) | **R** | MODIFIED — **must land first** |
| `stagelib/_wrapper_layers.py` | non-dispatchable: the four published-layout templates, one copy | — | NEW |
| `stagelib/_assembly_strip.py` | non-dispatchable: `strip_materials_and_kind(layer, root_name) -> dict` | — | NEW |
| `assetlib/ensure_dprim.py` | **unchanged, reused** by `add_assembly_part` | W-asset | SHIPPED |
| `primlib/_payload_authoring.py`, `_xform_authoring.py`, `utils/extent_utils.py` | **unchanged, reused** | — | SHIPPED |

### 6.1 `stagelib.create_assembly_draft` — owns the single-root invariant

```python
def create_assembly_draft(proj_root: str, proj_name: str, asset_type: str,
                          asset_name: str, ruler: dict, kit_version: str) -> dict:
    """Create the off-stage draft layer for a new assembly (brief D2, D20).

    proj_root  -- UTheatreStageSettings::RootPath, threaded from C++. NEVER read
                  from get_context() or PROJECTS_ROOT_DIR (doc 43 §0, ADR 44).
    ruler      -- REQUIRED. {"kind","source","measured_cm","derivation"}; see N3.
                  Raises RulerRequiredError when absent or malformed. This is what
                  makes brief D5 a mechanism instead of a prompt.

    Returns {"draft_layer", "root_prim", "ruler", "kit_version"}.
    """
```
Steps: validate `ruler` (N3) → resolve
`{proj_root}/{proj_name}/publish/{asset_type}/dprims/{asset_name}/draft/{asset_name}_draft.usda`
via `get_asset_path(..., base_root=proj_root)` **by keyword**, then substituting the `draft/` leaf →
`create_or_open_layer` (`create_or_open_layer.py:7`) → `set_stage_metadata` for `upAxis="Y"`,
`metersPerUnit=1.0` (matching C10's kit headers and CLAUDE.md's stage convention) →
`define_prim(draft_layer, f"/{asset_name}", "Xform")` (`define_prim.py:6-7`) →
`set_default_prim` to `/{asset_name}` → record `ruler` + `kit_version` in the layer's `customData`
(the draft's own record; the *published* stamp is D13/OD-7).

**Refusals:** existing draft layer with a *different* `asset_name` root; `asset_name` not matching
`^[a-z][a-z0-9_]*$`; `proj_root` empty.

### 6.2 `primlib.add_assembly_part` — owns the cm→scale contract

```python
def add_assembly_part(draft_layer: str, asset_name: str, kit_item: str,
                      size_cm: list, location_cm: list,
                      rotate: "Gf.Quatf | None" = None,
                      part_name: str | None = None,
                      proj_root: str | None = None, proj_name: str | None = None,
                      kit_source_dir: str | None = None) -> dict:
    """Add one blockout-kit primitive to an assembly draft, sized in UE cm.

    size_cm / location_cm are UE cm, Z-up, left-handed -- the agent surface
    contract. size_cm is a DIMENSION, never a scale factor (brief D6). The
    handler reads the copied dprim's authored extent and solves for the scale.

    Returns {"prim_path", "solved_scale_ue", "source_extent_cm", "notes"}.
    """
```
Steps, in order — **the copy fails before anything is authored**, mirroring doc 43's `add_asset` ordering:

1. `ensure_dprim(proj_name, asset_type="props", asset_name=kit_item, proj_root=proj_root, kit_source_dir=kit_source_dir)` — **shipped, unmodified** (`ensure_dprim.py:82`). Returns the dprim path and its `kit_version`.
2. `read_asset_extent_ue_cm(dprim_interface, f"/{kit_item}")` (`extent_utils.py:25`) → UE cm.
3. Solve `scale_ue` per N4, applying N5's degenerate-axis rule.
4. Resolve `part_name` — supplied, or `{kit_item}_{NNN}` with the lowest free `NNN`; validate against
   `^[a-z][a-z0-9_]*$`; refuse a duplicate.
5. Refuse if the draft already holds `ASSEMBLY_PART_LIMIT` parts (§10).
6. `define_prim(draft_layer, f"/{asset_name}/{part_name}", "Xform")`.
7. `author_payload_checked(draft_layer, part_path, dprim_interface, target_prim_path=f"/{kit_item}", expect_relative=True)` — relative because the dprim and the draft are both under `proj_root`, same volume; the assert is the only real post-condition (`add_payload.py:44` returns `True` unconditionally).
8. `apply_trs_on_layer(draft_layer, part_path, draft_stage, is_camera=False, translate_ue=location_cm, rotate_ue=rotate, scale_ue=scale_ue)` — `_xform_authoring.py:57`; ADR 45 conversion inherited at `:143`/`:172`.

**`draft_stage`** is `Usd.Stage.Open(draft_layer)` — `apply_trs_on_layer` needs a stage only for
unit/axis-aware conversion, and the draft layer carries `upAxis`/`metersPerUnit` from §6.1. No variant
selection is authored: C10 confirms the kit item carries its own at `cube.usda:10`.

### 6.3 `assetlib.flatten_assembly` — owns "pure geometry, one root, real geometry present"

```python
def flatten_assembly(draft_layer: str, out_crate_path: str) -> dict:
    """Flatten an assembly draft to a single binary crate of pure geometry.

    NOT stagelib.flatten_stage_for_clip: that one hard-wires the output path
    (flatten_stage_for_clip.py:13-14, no override), requires a
    lay/layout/vXXX input path (docstring :10 + the parents[3] walk), and
    stamps theatre_manifestOverride markers (:47-78). None of that applies.

    There is deliberately no strip_materials flag -- the strip is unconditional
    (brief D21), because a mode flag is a tool whose class depends on an
    argument (brief D10 consequence 1).

    Returns {"crate_path", "parts", "stripped": {...}, "format_id"}.
    """
```
Steps:
1. `stage = Usd.Stage.Open(draft_layer)` — payloads load by default, so the dprim geometry composes.
2. `flat = stage.Flatten()`.
3. Force `flat.pseudoRoot.SetInfo(UsdGeom.Tokens.upAxis, UsdGeom.Tokens.y)` and
   `SetInfo("metersPerUnit", 1.0)` — the same belt-and-braces as
   `flatten_stage_for_clip.py:24-25`. On a payloaded crate this metadata is ignored by composition; it
   matters when the crate is opened standalone in a DCC.
4. `strip_materials_and_kind(flat, root_name=asset_name)` — §7, including the assert.
5. **N12's geometry post-condition:** at least one `Mesh` prim spec per authored part; extent
   non-degenerate on ≥2 axes. Raise `AssemblyFlattenError` naming the empty parts.
6. **N11's format-explicit export** and the `formatId` read-back assert.
7. Assert exactly one prim spec directly under the pseudo-root and that it is named `asset_name` (D20).

### 6.4 `assetlib.publish_assembly` — owns the published layout

```python
def publish_assembly(proj_root: str, proj_name: str, asset_type: str,
                     asset_name: str, crate_path: str, recipe: dict,
                     overwrite_token: str | None = None) -> dict:
    """Emit the full published asset layout around a flattened crate.

    variant and version are NOT parameters. They are pinned to "base" and
    "v000" inside the handler: brief D8 rules v000 only, forever, and a
    version parameter is an invitation to author v001 (N1 -- pin the
    invariant, do not rely on the agent remembering it).

    overwrite_token -- REQUIRED (non-None) iff the target v000 already exists.
                       Obtained from querylib.report_asset_back_references.
                       BLOCKED on OD-9/D11. It is a report-was-generated guard,
                       NOT consent (see §2).

    Returns {"interface_path", "layers": [...], "overwrote": bool}.
    """
```
Emits OD-4's layout via `_wrapper_layers` (§6.5), plus:
- `theatre:kitVersion` on the interface/variant layer — **N2**, without which `ensure_dprim`'s step-7
  verification rejects the assembly and it cannot be placed.
- `ldv:publishedVersions = ["v000"]` per D15's verified `T:` shape.
- the single blockout material in `mat/base/v000/...`, bound **once** at the assembly root (§7.2).
- D13's recipe `customData`, if OD-7 is ruled in.
- D12's `Sdf.Layer.Find` + `Reload(force=True)` over every layer it overwrote, and the
  tmp-then-rename write, if OD-9 is ruled in.

**Refusals:** `crate_path` does not open, or its root prim is not `asset_name`; the resolved publish
root resolves to the same location as `T:` by **file identity** (`os.stat` `(st_dev, st_ino)` plus
`normcase(realpath)`), reusing `ensure_dprim`'s shipped collision guard rather than a second copy of it;
target `v000` exists and `overwrite_token` is absent or stale.

### 6.5 `stagelib._wrapper_layers` + `assetlib.author_kit_item` — D17's two entry points

`_wrapper_layers.py` is non-dispatchable and holds **one copy** of the four templates from C10 /
`author_kit.py:24-116`, parameterised by `(root_name, variant, version, payload_target, color_rgb,
subLayer_paths)`. Both entry points call it. This is D17's shared core, scoped honestly per C9:

| | `author_kit_item` (lead-run) | `publish_assembly` (agent output) |
|---|---|---|
| crate provenance | Maya export, supplied | `flatten_assembly` output |
| destination | `Content\BlockoutKit\{type}\{item}\` (git) | `{RootPath}/{proj}/publish/{type}/dprims/{asset}/` |
| colour | per-item palette, `color_rgb` argument (OD-11f) | pinned grey (§10) |
| version segment | OD-4(ii) — default `v001` | `v000`, pinned (D8) |
| materials | authored per item | **stripped then re-authored once** (D21) |
| `kit.json` | must be updated with the new item | not touched |

`author_kit_item` **authors no geometry** — like `author_kit.py`, it wraps a crate the lead exported
from Maya (C9). It is dispatchable so the lead can run it from the UE console or an MCP session, and it
is **not served to any model** (§9.4): it is the only W-asset handler that writes into git-tracked engine
content, which makes it the single most dangerous tool in this design.

### 6.6 `primlib.set_shot_instance_transform` — owns "instance edits reach `lay` and nothing else"

```python
def set_shot_instance_transform(stage_path: str, shot: str, prim_path: str,
                                translate_cm=None, rotate=None, scale=None) -> bool:
    """Author a transform OVER in a shot's lay layer. Brief D10's instance path.

    Resolves the lay layer itself and REFUSES if the resolved layer is a master
    layer or lies under a publish tree. That refusal is the point: the shipped
    set_prim_transform_on_layer will write to master just as happily (C6), so
    the D10 gate cannot discriminate at the tool level without this handler.

    Delegates to _xform_authoring.apply_trs_on_layer -- one decomposer, not two.
    """
```
Refusals: resolved layer name matches `*_master.usda`; resolved layer path lies under
`{proj_root}/{proj}/publish/`; the prim does not exist on the composed stage.
**Criterion 7 is this handler's test** (§8/T4), using the `ExportToString()` byte-compare.

### 6.7 `querylib.compare_previz_fidelity` — owns the kill-shot numbers (§4)

```python
def compare_previz_fidelity(stage_path: str, prim_path: str,
                            camera_prim_path: str,
                            published_asset_path: str | None = None) -> dict:
    """Read-only. The camera-relevant numbers §4's KC-1..KC-3 are scored on.

    published_asset_path=None  -> measure the placed prim only (authoring time).
    published_asset_path=<p>   -> also report deltas against that asset's extent
                                  and lens_step_safe (KC-1).

    Camera intrinsics are read off UsdGeom.Camera directly and converted with
    usd_length_to_ue_mm -- there is NO intrinsics read handler in querylib
    (verified: 49 functions, none). Precedent: utils/scene_snapshot.py:199.
    """
```
Returns, all UE cm / degrees:
```python
{"footprint_cm": [x, y],  "height_cm": float,  "bbox": {"min": [...], "max": [...]},
 "camera": {"focal_mm": float, "v_aperture_mm": float, "v_fov_deg": float,
            "distance_cm": float},
 "subtense_deg": {"h": float, "v": float},
 "frame_fraction": {"h": float, "v": float},
 "occlusion": {"rays": int, "blocked": int, "aabb_only": True,
               "caveat": "AABB tracer; a hole-punched prim reads as solid"},
 "delta": {"subtense_v": float, "footprint": [float, float],
           "lens_step_safe": bool} | None}
```
`occlusion` uses the shipped `check_camera_los` (`:42`) on a fixed deterministic ray fan (§10:
`LOS_RAY_FAN`). **`aabb_only` is a hard-coded `True`, not a computed field** — C15 means it can never be
anything else with the shipped tracers, and a field that could silently become `False` when someone
swaps the tracer is worse than a constant.

### 6.8 `querylib.report_asset_back_references` — **BLOCKED on OD-9 (D11)**

```python
def report_asset_back_references(stage_path: str, asset_path: str) -> dict:
    """Read-only. Who would an overwrite of this asset affect?

    Same shape as list_blockout_tags._has_dprims_payload (:117-145): walk
    Usd.PrimRange over /world/{scope}, inspect each prim's GetPrimStack(),
    and match payloadList explicit+prepended+appended items against
    asset_path after replace("\\\\","/").

    Returns {"asset_path", "prims": [...], "by_shot": {...}, "count": int,
             "overwrite_token": "<sha256>"}.
    """
```
`overwrite_token` is computed exactly like `plan_blockout_sweep.py:647`'s `compute_plan_token` —
deterministic, no wall clock, no ordering dependence — over `(normalised asset path, sorted referencing
prim paths, the target layer's identifier)`. **Do not build this before OD-9 is ruled**; it exists only
to serve `publish_assembly`'s gate and criterion 6.

### 6.9 `querylib.plan_blockout_sweep` — MODIFIED, and it must land FIRST

The only change: invert the state gate at `plan_blockout_sweep.py:201` from a denylist of one
(`if state == RESOLVED: continue`) to the allowlist doc 43 `:591` specified
(`if state != PLACEHOLDER: continue`). Per C16 this is a **prerequisite** for introducing the `draft`
token anywhere — otherwise a draft assembly under review is plannable and sweepable.

**Tests that must not regress:** `test_blockout_sweep.py` in full (notably
`test_sweep_is_idempotent`, which depends on `resolved` prims being skipped — an allowlist skips them
too, so the behaviour is preserved, but the test is the proof), plus
`test_sweep_flags_nonuniform_and_authors_nothing` (`:480-491`) and
`test_sweep_fit_to_volume_contains` (`:494-539`).
**Also confirm and, if needed, invert** `apply_blockout_sweep`'s P3 precondition — its shipped polarity
was not read this session.

---

## 7. The D21 material strip — concretely, against the kit's real shape

The failure this section exists to prevent has no error message: **a naive strip renders the assembly
BLACK in UE, not grey.** Removing `Material` prims while leaving a `rel material:binding` behind gives
UE's USD path an unresolved binding, which resolves to `FLinearColor::Black`
(memory `project_ue_usd_render_context_and_materialx_black`). The symptom is a black building and a
clean log.

### 7.1 `strip_materials_and_kind(layer, root_name) -> dict`

Operates on the **flattened `Sdf.Layer`** via the Sdf API, not the Usd API: no composition, fully
deterministic, and every opinion is visible as a spec. Collect first, mutate second — never mutate
during traversal.

**Pass 1 — collect** by recursing `primSpec.nameChildren` from the pseudo-root:

- `spec.typeName in {"Material", "NodeGraph", "Shader"}` → mark the **subtree** for deletion.
- every **relationship** spec whose name is `material:binding` **or** matches
  `^material:binding:` → mark for removal. This must cover the purpose-qualified
  (`material:binding:preview`, `:full`) **and** collection-qualified
  (`material:binding:collection:<name>`, and purpose+collection combinations) forms. Matching only the
  bare name is the most likely way this gets shipped broken; C10's kit only authors the bare form, so a
  bare-only implementation passes every test written against the current kit and fails the day a
  qualified binding appears.
- `apiSchemas`: read `spec.GetInfo("apiSchemas")` (an `Sdf.TokenListOp`) and remove
  `"MaterialBindingAPI"` from **all six** listOp fields — `explicitItems`, `prependedItems`,
  `appendedItems`, `deletedItems`, `addedItems`, `orderedItems`. The kit authors it as
  `prepend apiSchemas` (C10), so a prepended-only implementation looks correct against current content;
  `Flatten()` may normalise it into `explicitItems`, and either way an assumption about *which* field
  holds it is an assumption with no test behind it. If every field ends empty, `spec.ClearInfo("apiSchemas")`.
- `kind`: `spec.ClearInfo("kind")` on **every prim except the root** `/{root_name}` (C14/OF-6).
- `variantSetNames` / `variants`: clear if present (C14's probe covers whether `Flatten()` already
  dropped them; the clear is a free no-op if it did).

**Pass 2 — delete**, deepest-first (sort marked paths by component count descending), then **prune
empty ancestors upward** — a `Scope "mtl"` with no children and no properties goes; stop at the part
prim **exclusive**, because the part owns the geometry. Same shape as doc 43 §5.4's ancestor prune.

**Pass 3 — assert. This is the criterion, not the algorithm.** Re-traverse and require:

1. zero prim specs with `typeName` in `{Material, NodeGraph, Shader}`;
2. zero relationship specs matching `^material:binding(:.*)?$`;
3. zero `apiSchemas` listOps containing `MaterialBindingAPI` in **any** of the six fields;
4. zero `kind` opinions except at `/{root_name}`;
5. zero `variantSets`.

Raise `MaterialStripError` listing **every** survivor path (not the first). The algorithm can be wrong;
the assert cannot pass while it is. **Assertion 2 is criterion-grade** — it is the one whose failure mode
is a silent black building.

Then author `kind = "component"` **once**, on `/{root_name}`, so the assembly is a well-formed model and
the parts are not nested components.

### 7.2 The single blockout material

Authored by `publish_assembly` into `mat/base/v000/{asset}_base_mat_v000.usda`, templated **byte-for-byte
on C10's kit shape** so the kit and the assembly emitter agree (D16's binding constraint) and so one
template serves both entry points (D17):

- a `def Scope "{asset}"` at the **same prim path** as the geo root `Xform`, merged by the `_luk`
  sublayer stack with geo listed first so the resolved typeName stays `Xform` (C10);
- `prepend apiSchemas = ["MaterialBindingAPI"]` and **one** `rel material:binding =
  </{asset}/mtl/Standard_Surface1SG>` at the root — `material:binding` inherits down namespace, so one
  binding covers every part (D21 constraint 3);
- **both shaders**, non-negotiable: `ND_standard_surface_surfaceshader` on `outputs:mtlx:surface`
  **and** `UsdPreviewSurface` on `outputs:surface`. UE reads the preview surface; MaterialX-only is the
  other half of the black-render bug (D21 constraint 2, and the memory);
- `inputs:base_color` / `inputs:diffuseColor` = **linear `(0.18, 0.18, 0.18)`**, `roughness = 0.8`,
  `metallic = 0` (§10).

**No grey exists in the kit today** — cube's authored colour is `(1, 0, 0)` (C10) — so this value is
newly pinned here rather than copied.

---

## 8. The D4 prune, and the test strategy

### 8.1 The prune — replacing `list_blockout_tags.py:63`

Current (`:61-65`):
```python
    scope_root = stage.GetPrimAtPath(f"/world/{context.scope}")
    if scope_root and scope_root.IsValid():
        for prim in Usd.PrimRange(scope_root):
            if not prim.IsValid():
                continue
```
`Usd.PrimRange` in a plain `for` **cannot prune**, exactly as brief D4 (`46:102-107`) says — an
`if state == "draft": continue` skips the draft root and still visits all ~40 internal parts, each of
which `_has_dprims_payload` (`:117-145`) then reports as a rogue `untagged_dprims` entry. Pruning
requires holding the iterator:

```python
    scope_root = stage.GetPrimAtPath(f"/world/{context.scope}")
    if scope_root and scope_root.IsValid():
        it = iter(Usd.PrimRange(scope_root))
        for prim in it:
            if not prim.IsValid():
                continue
            if _get_authored_string(prim, _STATE_ATTR) == BLOCKOUT_STATE_DRAFT:
                _record_tagged(prim)     # the draft root IS reported (OD-11e)
                it.PruneChildren()       # its internal dprim parts are not
                continue
            # ... existing body unchanged ...
```

**HYPOTHESIS on the exact call shape.** `PruneChildren()` on the iterator returned by
`iter(Usd.PrimRange(...))` is the documented OpenUSD Python idiom, but **no `PruneChildren` exists
anywhere in this repository** (verified) and this run could not execute Python to confirm the binding.
**Probe:** `it = iter(Usd.PrimRange(prim)); next(it); it.PruneChildren()` in the rez OpenUSD env, or
`help(iter(Usd.PrimRange(p)))`. Two details for the implementer: `PruneChildren()` must be called while
the iterator is positioned on the prim (so it precedes the `continue`), and `Usd.PrimRange`'s default
predicate is `Usd.PrimDefaultPredicate` — the draft's parts are loaded and defined, so they *are*
visited without the prune.

**Does the draft root itself get reported? Yes** (OD-11e). Criterion 3 asks for zero *rogue* entries, not
for invisibility; a silently invisible draft is the invisible-orphan failure D9 exists to prevent. It is
reported in `tags` with `state: "draft"`, not in `untagged_dprims` — it carries a tag, so
`list_blockout_tags`' existing branch logic already puts it in the right bucket.

**Tests that must not regress:** `tests\test_list_blockout_tags.py` in full. **Prerequisite:** §6.9's
allowlist inversion (C16) — do not introduce `BLOCKOUT_STATE_DRAFT` before it.

### 8.2 New tests

Named against the house idiom recorded in the run ledger (dual-mode pytest + `_TESTS`/`main()`, per-file
`sys.path` insert, `tempfile.mkdtemp()` stages, **stages pinned via
`UsdUtils.StageCache.Get().Insert(stage)` plus a module-level `_PINNED` list**, `Gf.IsClose` never `==`,
env vars via the snapshot/restore contextmanager). **There is no `pytest.ini`/`pyproject.toml`/
`conftest.py` anywhere**, so discovery depends on invocation cwd — new files follow the dual-mode
pattern so they run either way.

| # | Test | Closes | Notes |
|---|---|---|---|
| **T1** | `test_camera_nonuniform_scale_matches_documented_limitation` | N10, OD-6 | **CHARACTERIZATION, NOT A GATE** — say so in the name, the docstring and an inline comment. Constructs a `UsdGeom.Camera` (the first test in the suite to do so), authors UE `[1,1,3]`, asserts the world-permutation result `(1,3,1)` off the layer with raw `pxr`, and cites `usd_conversion_utils.py:84-91`. Add a tracked-limitation entry so nobody "cleans up" the docstring |
| **T2** | `test_ue_scale_pillar_case_and_uniform_trap` | GT-10 gap 2 | Adds the literal `[0.4, 0.4, 3.0]` pillar case (absent today) **and** a uniform case explicitly labelled *demonstrating the trap, forbidden from being cited as coverage* — a uniform triple is permutation-invariant and proves nothing. Extends `test_ue_scale_authored_in_usd_basis.py`, `_EPS = 1e-5` |
| **T3** | `test_draft_assembly_reports_zero_rogue_dprims` | criterion 3 | Fixture: draft with ≥3 parts placed on a stage. Assert `untagged_dprims == []`, **and** that the draft root appears in `tags` with `state == "draft"` (OD-11e — both halves, or the test passes on a handler that hides drafts entirely) |
| **T4** | `test_instance_edit_authors_no_asset_write` | criterion 7 | **Absence-of-write mechanism: `Sdf.Layer.ExportToString()` captured before, compared byte-for-byte after.** Content identity, in-memory, no filesystem race. **mtime is unacceptable — a no-op `Save()` bumps it.** Assert the `over` landed in `lay` and that master and every publish-tree layer are byte-identical |
| **T5** | `test_strip_leaves_zero_material_bindings` | D21 | The §7.1 pass-3 assertions, over a fixture with the **bare** binding *and* a purpose-qualified one *and* a collection-qualified one — the kit only has the bare form, so a fixture built from kit content alone cannot catch a bare-only implementation. Plus: both shaders present after §7.2, and exactly one binding, at the root |
| **T6** | `test_skill_tool_names_exist_in_tool_spec` | criterion 8 | **RE-BASED in rev 2.** Extract every backticked `lib.cmd` token from the five `SKILL.md` files (N15 makes the extraction exact) and assert each is a `f"{x-lib}.{name}"` in `theatre_tools.json`. **The allowlist half of rev 1's version is CUT** — the per-agent `allow` files were in the deprecated tree, and the client-side replacement (a `permissions.allow` rule) is per-machine, absent by default (R3) and not a thing a repository test can assert about. What remains is the half that matters: a skill must never name a tool that does not exist. Keep the **exemption list** for tools deliberately named as the human's action (§9.2) — that list is the machine-readable record of N9 |
| **T7** | `test_assembly_bounds_match_derived_dimension` | criterion 4 | `get_prim_bounds` against the stated derived dimension at **`rtol=1e-3`, `atol=1e-4`** (§10) |
| **T8** | `test_draft_refuses_without_ruler` | criterion 5 | N3's validation, all four malformed shapes plus absent. **No LLM in the loop** — this is what makes criterion 5 testable |
| **T9** | `test_zero_extent_axis_rule` | N5, OF-5 | `plane` (0 in Y): flat-requested → `scale 1.0`; thickness-requested → raises, message names the axis. No `inf`, no `ZeroDivisionError`, no `0.0` scale |
| **T10** | `test_flatten_refuses_empty_geometry` | N12 | Draft whose part payload cannot resolve → `AssemblyFlattenError` naming the part, and **no crate written** |
| **T11** | `test_published_layout_shape` | criterion 1 (mechanical half) | Every file in OD-4's layout exists, the interface resolves through to a `Mesh`, `theatre:kitVersion` present (N2), `ldv:publishedVersions == ["v000"]`, and no `v001` anywhere |
| **T12** | `test_published_assembly_places_via_add_asset` | criterion 2 | Place the published assembly with the **unmodified** shipped `add_asset(asset_category="dprims", blockout_tag=...)`; assert exactly one `theatre:blockoutTag`, that `list_blockout_tags` reports one entry, and that `plan_blockout_sweep` plans exactly one. **This is the test that proves N2 and OD-1's option (a) work** |
| **T13** | `test_classified_handlers_declare_mutation_scope` | R5, ADR 49 | **NEW in rev 2.** Assert that every handler ADR 49 §D2 classifies carries a `THEATRE_MUTATION_SCOPE` declaration and that its emitted `x-mutation-scope` matches the ADR's class, and that none of that set emits `"unclassified"`. Deliberately does **not** require all 88 shipped tools to be declared — that backfill is gradual, and a test that fails on day one for 88 reasons is a test that gets deleted rather than fixed |

**Suites that must not regress:** `test_list_blockout_tags.py`, `test_blockout_sweep.py`,
`test_add_asset_blockout.py`, `test_ensure_dprim.py`, `test_read_asset_extent_ue_cm.py`,
`test_ue_scale_authored_in_usd_basis.py`.

**One coverage note worth recording, from VF-1.** `test_sweep_fit_to_volume_contains`
(`test_blockout_sweep.py:494-539`) asserts **per-axis** dimensions, not AABB containment, so it does not
carry the original scale bug's axis-blindness — good. **But its fixture scale is uniform `(2,2,2)` and
its planned scale uniform `(0.25,0.25,0.25)`, and the test says so itself at `:538`.** It is
*basis-blind in its coverage*: a uniform triple is invariant under the Y-up permutation, so this test
could not detect a permutation defect. T2 is what covers that, and this note exists so the fit-to-volume
test is never cited as basis coverage.

**Lead-verified-only, no automated test reaches these:** the UE viewport gizmo write-back shape; the
`theatre_dispatch` boundary itself (every test imports handlers directly, bypassing dispatch and
`THEATRE_PY_API`); `T:` reachability and the `RootPath`/published-root identity guard; the live UE stage
reload after an overwrite (criterion 6, D12); the ingest app accepting the layout (criterion 1); the
through-window sightline (C15); anything visual.

---

## 9. The skill half — REWRITTEN IN rev 2 IN THE REAL `SKILL.md` FORMAT

rev 1 wrote all five skills in the deprecated host's `## Rules` / `## Knowledge` / `## Operations`
bullet form, because that host's parser discarded everything else (C2). **That parser is gone, and its
schema was never a house style — it was one program's regex.** Everything below is rewritten against
the format verified on this machine (15 `SKILL.md` files) and in the official documentation fetched
2026-09-10 (§1.1 carries every citation).

**The format, stated once so the five specifications below can be read without re-deriving it.**

| Aspect | What was verified | Consequence for these five |
|---|---|---|
| Frontmatter | `name` and `description` in **15/15** files; `user-invocable: true` in **1/15**; no other key on disk. **R6/F4 documents the full set** — `name` (optional, defaults to the directory name), `description`, `when_to_use`, `argument-hint`, `arguments`, `disable-model-invocation`, `user-invocable`, `allowed-tools`, `disallowed-tools`, `model`, `effort`, `context`, `agent`, `background`, `hooks`, `paths`, `shell`, `metadata`, `license`, `compatibility` | **REVISED IN pass 3.** rev 2 set the baseline by counting keys on disk and landed on `name` + `description`; **that was a sample, not a specification** (R6's method note). The baseline is now `name` + `description` + **an explicit `allowed-tools` tool pool per skill**, plus `disallowed-tools` and `user-invocable` / `disable-model-invocation` where §9.4 specifies them |
| `name` | bare string, matches the containing directory name | directories are kebab-case: `previz-scale`, `blockout-assembly`, `assembly-publish`, `kit-ceiling`, `previz-verification` |
| `description` | free text, typically carrying "Invoke when…" trigger language; the model uses it for auto-invocation | every one below carries an explicit "Invoke when…" clause. This is the *only* mechanism that gets a skill loaded without the user typing its name |
| Body | free-form. `# H1` a couple of lines after the frontmatter closes, then `##`/`###` freely. Observed 24-321 lines; prose, bullets, tables and block quotes all in use. Documented guidance: keep under 500 lines | **prose, rationale and worked examples DO reach the model** — so D5's argument for why metric error is the whole failure, D19's fat-piers explanation and D21's black-render rationale are written *in the skill*, where they belong, instead of being exiled to this document |
| Loader | **no stripping parser for `SKILL.md` exists anywhere on this disk — ABSENCE OF EVIDENCE**, since Claude Code's own loader is not on disk to inspect. The positive documented statement is that the rendered content *"enters the conversation as a single message"* | write as written, and carry the §14 trigger that this is evidence-of-absence rather than a proof |
| Auxiliary files | two conventions coexist on disk: flat sibling `reference.md` (crew skills; `openusd-reference\SKILL.md:11`) and a `references/` subdirectory (vendored `fastapi`, marketplace plugins). **R6/F5: the documentation mandates NEITHER** — it shows `my-skill/{SKILL.md, reference.md, examples.md, scripts/helper.py}` as an example only, and states the principle that *"Large reference docs… don't need to load into context every time the skill runs"*, linked so they are *"read-on-demand rather than auto-loaded"* | **none of the five uses either — decision RE-EXAMINED and KEPT in pass 3**, on a narrower argument than rev 2's. F5 makes read-on-demand the *intended* pattern for exactly the bulky material these five carry, so the choice is a real trade and not an obvious one. See OD-15 |

**What is deliberately NOT carried over from rev 1.** The `### <op_name>` + numbered-steps "Operations"
shape existed because the dead parser needed a machine-readable operation name. Under the real format an
operation is just a named procedure in prose, so `derive_dimensions_from_reference` becomes a
`## Procedure` heading. **Do not reintroduce the schema as decoration** — a `## Operations` heading with
nothing parsing it is cargo cult, and it costs the reader a false impression that something machine-reads
it.

### 9.1 New skill files — five directories

**Placement is OD-13, CLOSED in pass 3 by documentation (R6/F3, not by a lead ruling):**
`<skills-root>` = `C:\dev\UnrealEngine\Engine\Plugins\Theatre\.claude\skills\`. The paths below are
written against `<skills-root>` anyway, so nothing here changes if the lead overrules it. rev 2's caveat
about the start directory is resolved in both directions — at or below the plugin they load at startup;
from the engine root they load lazily on the first read or edit of a plugin file. **The one residual
(OD-13): a purely tool-driven session that never touches a plugin file never loads them**, so the
user-invoked path (`/previz-scale`) matters more than rev 2 assumed.

---

#### `<skills-root>\previz-scale\SKILL.md` — the ruler discipline (D5, D6, D7)

```markdown
---
name: previz-scale
description: >-
  Deriving real-world dimensions in centimetres for Theatre previz blockout, from a
  queried on-stage measurement or a typed real-world prior. Invoke when sizing anything
  for a Theatre stage — buildings, stairs, props, set pieces — or when a request gives
  proportions ("six storeys", "twice as wide") rather than measurements.
---

# Previz scale — never author a dimension you cannot derive

Previz exists to make camera and blocking decisions that survive contact with the final
asset. Every one of those decisions is a function of **metric size**: how much of frame
the mass fills, how far the camera stands off, where an actor can walk. Surface detail is
irrelevant to all three, which is why a grey box is enough — and it is exactly why a *wrong
size* is fatal rather than cosmetic.

The failure mode has no error message. A street authored 20% too narrow photographs
identically to a correct one from a camera 20% too close. Nothing raises, nothing looks
wrong, and the mistake is found when the real assets land and every camera has to move.

So: **a dimension is either derived from a ruler, or it is not authored.**

## The two legal rulers

**A queried ruler** is a measurement off something already on this stage. Call
`querylib.get_prim_bounds` on a placed prim and quote both the prim path and the number.
This is always preferred — it ties the new geometry to the geometry that already exists.

**A typed prior** is one of the values in the table below, used when nothing measurable is
placed yet. Name which prior you used. A prior is a real-world constant, not a guess: it is
legitimate to say "a storey is 320 cm" and illegitimate to say "this building looks about
2000 cm tall".

There is no third option. If you have neither, **stop and ask** — do not proceed on an
invented number. `stagelib.create_assembly_draft` takes the ruler as a required argument
and will refuse the call, so an invented ruler wastes a round trip and an authored guess
is not reachable from here.

### Typed priors, in centimetres

| Thing | cm | Thing | cm |
|---|---|---|---|
| Storey height | 320 | Window sill height | 90 |
| Interior door height | 210 | Handrail height | 100 |
| Traffic lane width | 350 | Stair riser | 18 |
| Footpath width | 240 | Stair tread | 28 |
| Kerb height | 15 | | |

## Units and axes — the part that silently corrupts geometry

Every value you pass across the tool boundary is in **UE conventions**: centimetres, Z-up,
left-handed, `[x, y, z]` = forward, right, up.

- **Pass dimensions, never scale factors.** `primlib.add_assembly_part` takes `size_cm` —
  the size you want the part to be. It reads the kit item's authored extent and solves for
  the scale itself. Passing 3.0 when you meant 300 cm produces a part 1/100th of the
  intended size, and it will not raise.
- **A part's height is its z dimension.** "Make it taller" changes z. It never changes x
  or y.
- **Never pre-permute a scale triple.** Stages are Y-up internally and the tools permute
  for you. A hand-permuted triple gets permuted twice and the object arrives on its side,
  at the correct volume, with no error anywhere. This has happened: a pillar authored
  `[0.4, 0.4, 3.0]` came out lying down.

## Worked example

> Reference photo of a brownstone next to a footpath. A footpath is already placed on the
> stage at `/world/sq01/prp/footpath_1`.
>
> 1. `querylib.get_prim_bounds("/world/sq01/prp/footpath_1")` → width **240.0 cm**.
>    Queried ruler, source quoted.
> 2. In the photo the facade is about 8.1 footpath-widths tall.
>    **240.0 × 8.1 = 1944 cm** facade height.
> 3. Cross-check against a prior: 1944 / 320 = 6.1 storeys. Six storeys is plausible for a
>    brownstone, so the ruler and the prior agree to within a fifth of a storey. Proceed.
> 4. Every subsequent dimension is stated as arithmetic on 1944, one line each.

Step 3 is not optional decoration. **An image gives you ratios, never metres** — a ratio
times a ruler is a measurement, a ratio alone is nothing. Cross-checking the derived
number against an independent prior is what catches a misread ratio before it becomes
geometry.

## Procedure — derive_dimensions_from_reference

1. Query one dimension you can measure on this stage with `querylib.get_prim_bounds`.
   Quote the prim path and the number.
2. If nothing measurable is placed, choose a typed prior and say which one.
3. State the ratio you are reading off the reference, explicitly.
4. Multiply, and report every derived dimension in cm — one line of arithmetic per number.
5. Sanity-gate: if any derived dimension is more than 3× or less than 1/3 of its typed
   prior, stop and ask. A six-storey building is 1920 cm; a "building" that derives to
   200 cm or 20000 cm means the ratio was misread, and authoring it wastes the whole pass.

## What the kit will and will not do for you

- **Kit primitives are not unit-sized.** `plane` is 0 cm thick. `cylinder` measures
  99.69 cm across, not 100, because of faceting. Panel-like items are thin by design. Never
  assume a primitive is 1 cm or 100 cm in any axis — the tools read the real authored
  extent, which is why you pass a dimension and not a factor.
- **Every kit primitive sits base-at-ground, centred left-right and front-back.** A
  location is where the base goes, so no offset arithmetic is needed to stand something on
  the floor.
- **`primlib.add_assembly_part` returns the scale it solved for.** A solved scale far from
  1.0 — say beyond 10× or under 0.1× — means you picked the wrong primitive for the size.
  Read it and say so rather than ignoring it.
```

---

#### `<skills-root>\blockout-assembly\SKILL.md` — the vocabulary and the authoring loop (D2, D19, D20)

```markdown
---
name: blockout-assembly
description: >-
  Building a Theatre blockout assembly — a stand-in building, staircase or set piece
  composed only from blockout-kit primitives, authored into an off-stage draft layer.
  Invoke when asked to block out, rough in, stand in for or placeholder any set geometry
  that has no published asset yet.
---

# Blockout assembly — approximate mass, exact dimensions

A blockout assembly is a stand-in: a mass of the right size in the right place, built from
a small fixed vocabulary of primitives, so layout and camera work can start before the real
asset exists. Later a tag-resolve sweep swaps the whole thing for the published asset in one
operation.

Two things follow from that, and they pull in opposite directions:

- **The dimensions must be right**, because camera decisions are made against them
  (see the `previz-scale` skill).
- **The shape need only be approximate**, because nothing downstream depends on the
  silhouette's detail.

Spending effort on the second at the cost of the first is the characteristic way this goes
wrong.

## Hard constraints

**Assemble only from blockout-kit primitives.** Never generate a mesh, never import an
external model, never boolean anything together. The kit is the entire vocabulary. This is
not a stylistic preference: the sweep that later replaces the assembly works because the
published assembly is one prim with one payload, and geometry from anywhere else breaks
that contract.

**Author every part into the assembly draft layer, never onto a shot stage.** An assembly's
internal parts must not appear in a shot's scene graph. A draft is placed on a stage as one
prim for review, and its parts stay inside it.

**One assembly has one root, named for the asset.** `stagelib.create_assembly_draft` creates
it and every part goes under it. The root name and the eventual crate's root prim name have
to agree or the published payload resolves to nothing — an empty prim in the viewport, no
error in the log.

## The kit

Available today: `cube`, `cylinder`, `sphere`, `cone`, `slab`, `plane`, `torus`,
`hemisphere`.

Approved and being authored: `frame`, `wedge`, `frustum_rect`, `arch`, `tube`. **Check the
kit before assuming one of these exists** — if it is not there yet, that is a
`kit-ceiling` situation, not a reason to improvise.

### Tile hole-punched primitives; never stretch one

`frame`, `arch` and `tube` are the primitives with holes in them, and they exist because
facades are mostly holes and previz needs to shoot *through* windows.

**Scaling a hole-punched primitive non-uniformly scales its border by the same factor.** A
`frame` stretched 10× wide does not become a wide window — it becomes a window with
10×-fatter piers. The aperture you were trying to create is now mostly solid, and the
sightline you were trying to preserve is gone.

So: **tile several parts side by side to span a distance.** Six `frame` parts across a
facade, not one `frame` stretched six times.

> **You cannot verify this one yourself.** The line-of-sight tools trace bounding boxes, so
> a window always reads as solid whether or not it really is. Occlusion numbers through a
> hole-punched part are meaningless — say so, and leave that check to a person.

## Procedure — assemble

1. Run the `previz-scale` skill's `derive_dimensions_from_reference` procedure first. Do not
   start here.
2. `stagelib.create_assembly_draft` with the ruler you derived. It refuses without one.
3. `primlib.add_assembly_part` once per part, dimensions in cm, **largest masses first** —
   the big volumes set the bounds everything else is positioned against, and getting them
   last means re-deriving the small ones.
4. Read each call's returned solved scale. Anything far from 1.0 is a wrong-primitive
   signal; report it rather than absorbing it.
5. `primlib.place_assembly_draft` to put the draft on the stage for review.
6. Run the `previz-verification` skill's `report_previz_numbers` procedure, emit the
   approval block, and **stop.**

## Worked example — a six-storey brownstone facade

> Derived: facade 1944 cm tall, 1210 cm wide (from `previz-scale`'s worked example).
>
> - one `cube` for the main mass: `size_cm = [1210, 800, 1944]`
> - six `frame` parts per storey for windows, tiled — not one stretched frame
> - one `slab` per storey for the floor plate
> - one `cube` for the stoop, `size_cm = [300, 200, 90]` (sill height as the ruler)
>
> Roughly 42 parts. That is a normal count. If a facade is heading past ~250 parts,
> something has gone wrong — the tool will refuse, and the refusal is correct.
```

---

#### `<skills-root>\assembly-publish\SKILL.md` — the two edit classes and the hard stop (D10, N9)

```markdown
---
name: assembly-publish
description: >-
  The two edit classes for a placed Theatre blockout assembly — a per-shot instance edit
  versus an asset-wide regeneration — and the hard stop before publishing. Invoke when
  asked to change, move, resize, rebuild, republish or overwrite an assembly that is
  already placed on a stage.
disallowed-tools: assetlib.flatten_assembly assetlib.publish_assembly assetlib.author_kit_item
---

# Changing a placed assembly — two classes, and you must not guess between them

A request like "make that one taller" has two completely different meanings and no way to
tell them apart from the words:

| Class | What it means | Blast radius | Tool |
|---|---|---|---|
| **Instance edit** | this one placement, in this one shot, moves or resizes | one shot's layout | `primlib.set_shot_instance_transform` |
| **Regeneration** | the asset itself is rebuilt and republished | **every placement, in every shot, indefinitely** | a person runs the publish tools |

The asymmetry is the whole point. Reading a regeneration as an instance edit wastes a round
trip. Reading an instance edit as a regeneration **silently rewrites geometry in shots
nobody mentioned**, and there is no undo for that beyond restoring files.

**So do not infer between them. Propose your reading and get one word back.**

> I read this as an **instance edit** — transform only, on
> `/world/sq01/prp/brownstone_1` in shot_010. Reply `confirm`, or `regenerate` to change
> the asset for every shot.

**Whenever you propose a regeneration, say the blast radius in those words, every time.**
"This overwrites the asset for every shot in the project." Not once at the start of a
conversation — every time, because the person reading it may not have read the earlier one.

## You cannot publish. This is a hard stop, not a preference.

`assetlib.flatten_assembly`, `assetlib.publish_assembly` and `assetlib.author_kit_item` are
run **by a person**, from the UE console or their own session. They are named here so that
you know what happens next and can describe it — **not** so you can call them.

Your job ends at the approval block. Produce it (see the `previz-verification` skill) and
stop. Do not attempt the publish tools; do not offer to run them; do not treat a `confirm`
on an approval block as authorisation to publish, because it is not.

If the request turns out to be an instance edit, use `primlib.set_shot_instance_transform`
and **do not mention publishing at all** — raising it invites a `regenerate` reply to a
question that did not need asking.

## Versions

There is only ever **v000**. Never propose, request or author any other version of an
assembly.

`v000` is the provenance flag meaning *previz-grade, pre-publish, agent-assembled*. Real
published assets from the library start at v001, and an assembly is by construction not one
of those. Because there is only one version, **overwriting v000 updates every placement of
it everywhere** — that is the intended behaviour, and it is exactly why a regeneration needs
a person to agree first.

## Rejecting a draft

A draft that is not approved is removed with `primlib.delete_prim` on the placed draft prim.
That takes it off the stage. The draft layer stays on disk on purpose — it is the record of
what was built and the input to a re-derivation, so do not ask for it to be deleted.
```

> **Note on the `disallowed-tools` key, and its honest limits.** This is the one skill using
> a frontmatter key beyond `name`/`description`. Per the documentation, `disallowed-tools`
> removes the listed tools while the skill is active, and *"the restriction clears at the next
> message."* So it is a **backstop, not a gate**: it narrows the window in which a model that
> has just read "you cannot publish" could try anyway, and it does nothing after the next user
> turn. It is also a **no-op in v1**, because N9 keeps those three out of the tool surface
> entirely — which is the actual reason they are uncallable. It is written in anyway, because
> the day N9's exit condition is met and the tools *are* exposed, this line is already correct
> and nobody has to remember to add it. The spelling of the tool names here must match ADR 50's
> ruling; if the MCP names are not `lib.cmd`, this line needs updating with them.

---

#### `<skills-root>\kit-ceiling\SKILL.md` — the escalation exit (D18)

```markdown
---
name: kit-ceiling
description: >-
  What to do when the Theatre blockout kit cannot express a shape — request a new kit item
  instead of improvising one. Invoke when a blockout needs a form no kit primitive
  provides, or when you find yourself combining many primitives to imitate one shape.
---

# The kit is a hard ceiling — ask, do not improvise

The blockout kit is a deliberately small vocabulary. When it cannot express a shape, the
correct action is to **stop and request a kit item**, not to approximate.

## Why asking is cheap and faking is not

**Asking costs one round trip.** Someone authors the primitive, it enters the kit, and every
future assembly can use it.

**Faking one costs a rebuild of everything placed against it.** A shape improvised from
thirty primitives is wrong in its dimensions (nobody derived them), wrong in its part count
(it will hit the refusal limit), and wrong in its silhouette — and every camera placed
against it has to be redone when the real asset arrives at the right shape. The improvised
version is also indistinguishable from a deliberate assembly in the scene graph, so nobody
downstream knows to distrust it.

## What a request looks like

Three things, no more:

1. **The shape**, in plain words.
2. **Its nominal size in cm** — derived, per the `previz-scale` skill, not guessed.
3. **The one thing it must do that no current primitive does.** This is the important
   field: "a rectangular hole through a panel" is actionable; "a better window" is not.

> The facade needs a **frame**: a rectangular panel with a rectangular hole through it,
> nominally 180 × 20 × 210 cm. No current primitive has a hole, so a window aperture can
> only be faked by leaving a gap between four separate parts — which is four times the
> parts and still not a single mass.

## Two refusals, stated as limits rather than as advice

**Never substitute a visually similar primitive and carry on.** A `cube` where an `arch`
was needed is not a smaller error than stopping — it is a silent one. Say what is missing.

**Never assemble more than about 20 primitives to imitate a single form.** Twenty parts
imitating one shape is a missing kit item by definition. (This is a different thing from a
building legitimately made of 42 parts — the test is whether the parts are *components of a
structure* or *facets of one shape*.)
```

---

#### `<skills-root>\previz-verification\SKILL.md` — verification without eyes, and the approval block (§4)

```markdown
---
name: previz-verification
description: >-
  How to verify Theatre previz geometry you cannot see, and how to write the numbers-first
  approval block a person signs off. Invoke after authoring or placing any blockout
  assembly, and whenever asked whether previz geometry is correct or ready for review.
---

# You cannot see the stage. Measure instead.

There is no render, no screenshot, no viewport. You have queries and nothing else.

This is not a limitation to work around by being confident. It is the reason every claim
must be a quoted number: **"it looks right" is not a statement you are in a position to
make**, and a person reading it has to assume you guessed. A number they can check is worth
more than a verdict they cannot.

## Verify, then report both numbers

After authoring, call `querylib.get_prim_bounds` on the assembly root and compare it against
the dimension you derived. **Report both numbers — the derived one and the measured one —
not a verdict.** If they agree, the person sees they agree. If they do not, the person sees
the discrepancy instead of a false "verified".

Then call `querylib.compare_previz_fidelity` with the shot's camera prim path before asking
for approval. That is what produces the camera-relevant numbers, which are the ones a previz
decision actually turns on.

## What the camera numbers mean, and why they are the real check

**Angular subtense** is how much of the world the mass spans from the camera's position, in
degrees. It is what a lens choice depends on: the same building at 35 mm from 24 m and at
50 mm from 34 m fills frame identically, and a previz decision made on one survives being
shot as the other.

**Frame fraction** is how much of the frame the mass fills at the shot's lens. It is what
tells a person whether the mass *reads* — a building at 0.91 of frame height dominates the
shot; the same building at 0.15 is background.

Bounds alone do not tell you either. A dimensionally perfect mass in the wrong place is
useless for a camera decision, and subtense is the number that catches it.

## Occlusion is approximate, and say so every time

`querylib.compare_previz_fidelity` returns a `blocked` count for a fan of sightlines. **It
traces bounding boxes, not meshes.** Consequences:

- Whole-mass occlusion is meaningful: "the building is between the camera and the subject"
  is answered correctly.
- **Anything involving a hole is not.** A `frame`, `arch` or `tube` reads as **solid**, so a
  sightline through a window will always report blocked whether or not it really is.

Report the count with the caveat attached, every time. Never present it as a verified
sightline, and never conclude from it that a through-window shot is impossible — that check
belongs to a person's eye.

## The approval block

**Numbers first, one screen, and batchable.** Several assemblies can share one block —
twelve buildings in one approval block beats twelve round trips, and a person can scan a
column of numbers far faster than twelve conversations.

Field order, one per line:

1. the assembly name and its state (draft / not published)
2. the ruler and its source, marked `[queried]` or `[prior: <name>]`
3. the derivation arithmetic, one line per derived number
4. the authored bounds, measured, with the tool that measured them
5. the part count, broken down by primitive
6. the lens, the camera prim path, and the standoff distance
7. subtense, frame fraction, and the occlusion count with its caveat

## Procedure — report_previz_numbers

1. `querylib.get_prim_bounds` on the assembly root.
2. `querylib.compare_previz_fidelity` with the shot's camera prim path.
3. Emit the approval block in the field order above, one field per line.
4. **Stop.** Do not proceed to publish — see the `assembly-publish` skill.
```

### 9.2 Why `assembly-publish` names tools nothing can call

**The failure mode this guards, restated for rev 2.** rev 1's version was about the AgentHost allowlist:
a skill naming an unallowed tool produced a runtime dispatch failure at `executor.py:83-111` rather than
a clean refusal, so the agent called, failed and retried. Under MCP the shape is different and softer —
a tool absent from the server's tool list simply **does not exist** for the model, so naming it produces
an attempted call the client rejects as unknown. Not silent, but not informative either, and it burns a
turn.

The mitigation is the same and it survives: the skill names the trio **explicitly as the human's
action**, and its first substantive statement is that the model cannot call them and must stop at the
approval block. **pass 3: `disallowed-tools` is now a specified second layer, not a passing mention** —
§9.4/4 gives `assembly-publish` an explicit `disallowed-tools` list containing exactly the tools it must
refuse, so the refusal is a frontmatter fact as well as prose. It is still the weaker of the two: a tool
absent from the served list cannot be called at all, whereas `disallowed-tools` only removes it from the
pool while the skill is active. **Note also that pass 3 narrows "the trio" to a pair for v1** —
`flatten_assembly` is recommended for exposure once ADR 48 and W21 land (N9), so the skill's refusal text
should name `publish_assembly` and `author_kit_item` as the hard stop and treat `flatten_assembly`
separately rather than folding all three into one sentence that will go stale.

**T6 keeps it honest**, with one necessary carve-out: T6 asserts every backticked `lib.cmd` in a skill
exists in `theatre_tools.json`, and the trio *does* exist there — it is only absent from the *served*
tool list. So T6 needs an **exemption list naming exactly the tools deliberately referenced as human
actions**, and that list is the machine-readable record of N9. When N9's exit condition is met the
exemption list shrinks, which is the correct signal.

### 9.3 Edits to shipped skills — **ALL CANCELLED in rev 2**

rev 1 specified six edits to files under `Tools\AgentHost\agents\skills\`. **Every one is cancelled: the
files are in the deprecated tree** (RULING). Recorded rather than deleted so the intent is not lost, with
where each requirement went instead.

| rev 1 edit | Disposition |
|---|---|
| `usd_conventions.md` — fix the Z-up error at `:13` | **CANCELLED** (C8). This was **W0b** and rev 1 recommended landing it first; do not fix a file in a dead system. The correct up-axis content is written fresh into `previz-scale` |
| `coordinate_safety.md` — qualify bare tool names, add the never-pre-permute-a-scale-triple rule | **CANCELLED as an edit; the content is CARRIED FORWARD** into `previz-scale`'s "Units and axes" section, including the pillar-on-its-side example. This was the one file rev 1 verified as correct, and its content is the part worth re-deriving |
| `asset_catalog.md` — geometry comes from published assets, then a blockout assembly, and nothing else | **CANCELLED as an edit; content carried into** `blockout-assembly`'s hard constraints and `assembly-publish`'s version section (`v000` = previz-grade) |
| `hitl.md` — add the instance-vs-regeneration reading proposal | **CANCELLED as an edit; this was the most important one and it is now the core of `assembly-publish`**, where it belongs: the proposal is made by whatever reads that skill, not routed to a separate asking agent |
| `routing.md` — route set-design to dunia, camera questions to niepce, publish back to the user | **MOOT.** Multi-agent routing was the deprecated host's topology. There is no delegation graph to route within |
| `scene_graph.md` — an assembly's parts never appear on a shot stage | **CANCELLED as an edit; content carried into** `blockout-assembly`'s hard constraints |

**Nothing is lost.** Five of the six requirements moved into the new self-contained skills; the sixth
(routing) was a property of an architecture that no longer exists.

### 9.4 What replaces the registry and allowlist edits

rev 1's three-edits-per-skill (`.md` + `_AGENT_SKILLS` entry + agent allowlist) is gone with the host.
The replacement is **two artifacts and one hazard.**

**1. Placement.** Five directories, each containing one `SKILL.md`, at whichever root OD-13 rules.
No registration step — discovery is by placement (C3). The `description` field is what gets a skill
auto-loaded, so it is the closest thing to a registry entry and is written accordingly in §9.1.

**2. Permission rules.** Per R4, MCP tool calls prompt by default and rules are keyed
`mcp__<server-name>__<tool-name>`. The intended rule set, in this repository's existing
`permissions.allow` idiom (`.claude\settings.local.json` already holds ~210 such rules):

| Tool | Intended rule | Why |
|---|---|---|
| `querylib.*` (reads) | **allow** — pattern rule | Read-only; prompting on every bounds query makes the loop unusable. The documentation's own example uses a pattern (`mcp__github__.*`) |
| `primlib.set_shot_instance_transform` | **allow** | W-shot. D10's default: an instance edit needs no gate |
| `stagelib.create_assembly_draft`, `primlib.add_assembly_part` | **allow** | W-asset by write target, but off-stage and discardable — a draft nobody approved harms nothing |
| `primlib.place_assembly_draft` | **prompt** (no rule) | W-stage: it authors into master |
| `assetlib.publish_assembly`, `assetlib.author_kit_item` | **not served at all** in v1 (N9); **deny** rules as belt-and-braces if they ever are | W-asset, project-wide. Held back on N9 grounds A and B — no correct label yet, and no undo |
| `assetlib.flatten_assembly` | **not served in v1**, then **served with `_meta["anthropic/requiresUserInteraction"]: true` and NO permission rule** once ADR 48 and W21 land (N9, pass 3) | W-asset by write target, but the target is a model-authored draft's crate. The flag is the gate; a standing `allow` would be **weaker**, and F1 forbids "don't ask again", so it stays a prompt forever. Once per assembly, so unbatchability costs one prompt |
| `primlib.set_prim_transform`, `primlib.set_prim_transform_on_layer` | **not served** | `UNCLASSIFIABLE` (C6/ADR 49 D3). A name-keyed rule cannot express their blast radius |

*These are the architect's recommendation, not a ruling.* Two caveats that are not decoration: the
`querylib.*` pattern rule **depends on `querylib` staying read-only, which is convention only** (N8,
§14) — the rule is exactly what would silently grant a mutating handler dropped into `querylib`. And the
rule spellings above assume ADR 50 rules `lib.cmd`; if the MCP names differ, every row changes.

**3. The hazard, and it is new in rev 2.** A skill's frontmatter can carry **`allowed-tools`**, which
per the documentation *pre-approves* the listed tools for that turn. **A skill that lists a W-asset tool
in `allowed-tools` silently disables the only gate that exists** — the prompt R4 relies on — for as long
as the skill is active, and it does so from a line of YAML that reads like documentation rather than
like a permission grant.

> **Rule: no Theatre skill lists a `write-asset` or `UNCLASSIFIABLE` tool in `allowed-tools`. Ever.**
> `allowed-tools` is for making a read loop tolerable, never for making a write convenient. §14 carries
> the trigger, and a grep for `allowed-tools` across the skill directories is the check.

**4. An explicit tool pool per skill — NEW IN pass 3, from R6/F4.** `allowed-tools` and
`disallowed-tools` **natively recover the one genuinely useful thing the deprecated AgentHost had**: a
per-actor tool allowlist (`agents\allowlists\<name>.json`, enforced at `executor.py:83-111`). The scope
is different and the difference matters — **the old allowlist was per *agent*, for the life of the
agent; this is per *skill*, for the duration of that skill's turn.** So it is not a security boundary
around an actor, it is a narrowing of what is in reach while a particular discipline is loaded. Say that
plainly so nobody re-reads it as the allowlist returning.

**First, an ambiguity that must not be resolved by guessing.** F4 defines `allowed-tools` as *"Tools
Claude can use during this skill's turn"* and `disallowed-tools` as *"Tools removed from Claude's pool
while skill active"*. The second is unambiguously **restrictive**. The first is not: *"can use"* reads
either as **restrictive** (the pool is narrowed to this list) or as **permissive** (these are
pre-approved, which is how §9.4/3's hazard reads it). **HYPOTHESIS — not verified.** *Probe (XS, and it
belongs with W22 in the same editor session): put `allowed-tools: [mcp__theatre__querylib.get_prim_bounds]`
on a throwaway skill, invoke it, and (i) attempt a tool NOT on the list — if it is refused, the key is
restrictive; if it merely prompts, the key is permissive; (ii) call the listed tool and see whether the
prompt is suppressed.*

**The pools below are specified so that they are correct under BOTH readings**, which is why this
ambiguity does not block the design: every pool contains **only `R` and `W-shot` tools**, so under the
permissive reading nothing dangerous is pre-approved (§9.4/3's rule is satisfied by construction) and
under the restrictive reading nothing a skill needs is missing.

| Skill | `allowed-tools` | `disallowed-tools` | Why this pool |
|---|---|---|---|
| `previz-scale` | `querylib.get_prim_bounds`, `querylib.compare_previz_fidelity` | — | The ruler discipline is **read-only by nature**: it derives a dimension, it never authors one. A pool with no writer in it is the mechanical form of D5's "never author a dimension you cannot derive" |
| `blockout-assembly` | `querylib.get_prim_bounds`, `stagelib.create_assembly_draft`, `primlib.add_assembly_part`, `primlib.place_assembly_draft` | `assetlib.publish_assembly`, `assetlib.author_kit_item`, `assetlib.flatten_assembly` | The authoring loop. `place_assembly_draft` is **W-stage** and deliberately left OUT of any permissive pre-approval intent — see the caveat below |
| `assembly-publish` | `querylib.report_asset_back_references` (when OD-9 lands), `primlib.set_shot_instance_transform` | `assetlib.publish_assembly`, `assetlib.author_kit_item`, `assetlib.flatten_assembly`, `primlib.set_prim_transform`, `primlib.set_prim_transform_on_layer` | The instance-vs-regeneration decision skill. Its pool holds **exactly the instance path** and its `disallowed` list holds **exactly what it must refuse** — the refusal becomes a frontmatter fact, not only prose |
| `kit-ceiling` | — (none) | every `assetlib.*` writer, `stagelib.create_assembly_draft`, `primlib.add_assembly_part` | The escalation exit. Its whole content is "stop and ask"; a skill that teaches refusal should not carry the means to improvise. **An empty pool is a deliberate statement here**, not an omission |
| `previz-verification` | `querylib.compare_previz_fidelity`, `querylib.get_prim_bounds`, `querylib.check_camera_los` | every writer named above | Measurement only. Verification that can write is not verification |

**One caveat that keeps this honest, and it is the reason the pools are conservative.** If the key turns
out to be **permissive**, then `primlib.place_assembly_draft` in `blockout-assembly`'s pool would
pre-approve a **W-stage** write into master — which §9.4/2 deliberately leaves to prompt. **Under the
permissive reading, drop that one row.** It is listed because under the restrictive reading the skill
cannot function without it. This is not a hedge: it is the one cell whose correct value depends on the
probe, and it is named rather than averaged.

> **And a consequence for criterion 8 that pass 3 will not paper over.** The pools above are written in
> `lib.cmd` form for readability, but `allowed-tools` is a **machine-read field keyed on the client's
> tool identifier**, which per R6/F2 is `mcp__theatre__<lib>.<cmd>` — not the bare `lib.cmd` that ADR 50
> D2 guarantees skills may keep writing **in prose**. So frontmatter tool pools are the **one part of a
> `SKILL.md` that is transport-coupled**, and re-scoped criterion 8 ("survives the swap to doc 41's
> server with no edits") holds for the bodies and **not** for these five frontmatter blocks if the
> server name or the spelling changes. That is a real cost of adopting the affordance, it is charged
> here rather than assumed away, and it is a second reason W22 must run first. §14 carries the trigger;
> the mitigation is D3's single flat server name (`theatre`), which is what keeps the prefix stable.

**5. `disable-model-invocation` and `user-invocable` — a second, independent lever, and pass 3 does NOT
apply it to any of the five.** F4 documents both as booleans. Together they make a skill reachable
**only when the human types its name**, which is a genuine second layer over the asset-scoped path: an
asset-regeneration skill that only a human can load.

**How it composes with F1's flag — they are independent layers, and neither substitutes for the
classification.** `disable-model-invocation` gates **loading the skill**; F1's
`_meta["anthropic/requiresUserInteraction"]` gates **the tool call**. A model that never loads the skill
can still call the tool if the tool is served, and a human who loads the skill still gets prompted per
call. **Neither one labels anything.** What decides *which* tools deserve either treatment is ADR 49's
classification — unratified — and R5's `x-mutation-scope` — unbuilt. Presenting a frontmatter boolean as
the answer to "is this write dangerous?" would be C5's error in a new file format: **a gate is not a
classification, and two gates are not a classification either.**

**Why none of the five gets it.** The obvious candidate is `assembly-publish`, and it is the wrong one:
that skill exists so the model **knows it must stop at the approval block**, so it has to be
model-loadable — `disable-model-invocation: true` would withhold the refusal from the only party that
needs to read it. The lever's correct home is **the skill that does not exist yet**: when N9's exit
condition is met and `publish_assembly` is served, the procedural "how to run a regeneration" skill that
accompanies it should carry `disable-model-invocation: true` + `user-invocable: true`. **Recorded here so
it is designed rather than discovered**, and §14 carries the trigger.

### 9.5 How the skills survive the transport swap — criterion 8, RE-SCOPED

**Criterion 8's first half is void on the lead's ruling.** As written it asks that *"the same skill
drives both the Python MCP server and a Claude Code MCP session with no edits"*. Ruling 3 deprecates
`Tools\AgentHost\theatre_mcp\server.py` explicitly — *"yes, absolutely"* — so one of the two transports
in the criterion no longer exists.

**Re-scoped, keeping the property and dropping the dead transport:**

> **Criterion 8 (rev 2).** The same `SKILL.md` drives a **Claude Code MCP session today** — over the
> interim shim on `POST /exec` — and **survives the swap to doc 41's native C++ server with no edits.**

Same transferability property, one fewer transport. Recorded with the ruling as the reason, so nobody
later reads the change as scope creep or as quietly lowering the bar.

**The mechanism is name-binding, and the demonstration already exists.** Across all 13 files in the
deprecated skill set there were **zero** occurrences of `theatre_dispatch`, `base64`, HTTP, a port,
`/exec`, or `MCP` — tool references were bare or `lib.cmd` names only. The files are dead; the proof that
a skill can name nothing but tool names is not. The five new skills follow N15 (always qualified, always
backticked), which strengthens it, and none of them reads a sibling file (OD-15), so nothing in them
depends on having a filesystem either.

**The precondition, and it is now a single artifact rather than two.** The swap is safe **iff doc 41's
server exposes the same tool names.** rev 1 had to police two generated files because the dead host read
both; under MCP the tool schemas come from the server's own tool listing, so `theatre_api.pyi` drops out
of this path and remains an IDE stub (R5). What is left:

- `theatre_tools.json` stays the generated source of the tool surface — the interim shim reads it, and
  doc 41's server should too, or the two surfaces diverge with no diff to show it.
- **A rename or re-namespacing in doc 41's server that does not flow into `theatre_tools.json` breaks
  every skill reference silently, one tool at a time, at call time.** That is ADR 50's whole subject and
  §14 carries the trigger. **T6 is the mechanical detector** and it is the only automatable part of
  criterion 8 — the "survives the swap" half cannot be tested until there is a second server to swap to.

### 9.6 The approval block

Numbers first, one screen, batchable — this is the answer to "the agent is blind" (`46:347-352`):
```
ASSEMBLY  brownstone            (draft, not published)
ruler     placed footpath /world/sq01/prp/footpath_1, queried width 240.0 cm      [queried]
deriv     reference facade/footpath ratio 8.1  ->  facade 1944 cm
          6 storeys x 320 cm = 1920 cm                                            [prior: storey]
authored  bbox 1944.0 x 1210.0 x 1920.0 cm     (get_prim_bounds, UE cm)
parts     42   cube 24, slab 12, frame 6
at lens   35 mm on /world/sq01/cameras/cam_sq01 at 2400 cm
          v subtense 38.6 deg, frame fraction 0.91, occlusion 7/9 blocked (AABB, approximate)
reply     confirm  |  regenerate  |  a number to change
```

---

## 10. Parameters — every magic number, visible

| Parameter | Value | Basis |
|---|---|---|
| `BLOCKOUT_STATE_DRAFT` | `"draft"` | D4's third state token, alongside the shipped `placeholder`/`resolved` (`add_asset.py:25`). **Requires §6.9's allowlist inversion first** (C16) |
| blockout grey | linear `(0.18, 0.18, 0.18)` | The photographic 18 % grey card — the reflectance a DP meters against — so a previz mass reads at a familiar exposure. USD `diffuseColor`/`base_color` are linear, so 0.18 is the reflectance value directly, not an sRGB midpoint. Form reads better without colour (D21). **No grey exists in the kit today** (cube is `(1,0,0)`), so this is newly pinned. Two-way door |
| `roughness` / `metallic` | `0.8` / `0` | Reused verbatim from the kit's `Preview` shader (C10), already tuned. A flat 0.5-roughness grey reads worse under a default rig (D21 constraint 3) |
| `SUBTENSE_TOL` | `0.10` (relative) | **The number the kill shot turns on.** Adjacent prime-lens steps are ~1.33x at the tightest (18→24 mm; 24→35 is 1.46, 35→50 is 1.43, 50→85 is 1.7). An error that could change a lens choice is therefore ≳33 %. 0.10 is a 3x margin under that, so a previz lens decision survives the swap to the real asset. Not "looks like a building" |
| `FOOTPRINT_TOL` | `0.05` (relative) | Protects blocking distance and dolly clearance. On a 240 cm footpath that is 12 cm — under one footstep, so no blocking decision moves |
| bounds tolerance | `rtol = 1e-3`, `atol = 1e-4` | Four orders of margin over `Gf.Vec3f`'s ~1.2e-7 relative float32 floor, and 0.1 % is ~3 mm on a 300 cm prop — tighter than anything catchable by eye. A fixed absolute cm value was **rejected**: it cannot serve a 30 cm prop and a 3000 cm environment piece at once |
| `ZERO_EXTENT_CM` | `1e-3` cm (10 µm) | N5's degenerate-axis threshold. float32 relative error on a 100 cm prim is ~1.2e-5 cm, so 1e-3 sits ~100x above the noise floor and ~1e-5 of a prim — no real geometry is below it, and `plane`'s authored 0 is unambiguously below it |
| degenerate-axis scale | `1.0`, never `0.0` | A zero scale is a singular transform: degenerate normals, undefined winding, and a prim that renders as nothing or as garbage depending on the renderer. A flat source asked to stay flat stays flat at identity |
| `ASSEMBLY_PART_LIMIT` | `250` | The brief's own scale is ~40 parts per building. The realistic failure mode is an LLM authoring in a loop, and the cost of that is a publish-tree directory full of garbage. 250 is ~6x the expected worst case and well below anything that could be legitimate — an assembly past it is either a mistake or an environment, which the kit is not for (doc 43 N8). Two-way door |
| `LOS_RAY_FAN` | 9 rays: centre + 8 on a 0.5-frame-radius ring | Deterministic (no sampling, no clock), cheap, and enough to distinguish "the mass occludes the sightline" from "it does not". **Coarse by construction** — C15 means finer sampling buys nothing against an AABB tracer |
| variant / version | `"base"` / `"v000"`, **pinned, not parameters** | D8 rules `v000` only, forever. A version parameter is an invitation to author `v001` (N1) |
| kit item version segment | `v001` — **architect's default, OD-4(ii)** | `v000` is D8's provenance flag for agent output; a lead-authored, hand-verified kit item is not that |
| assembly `asset_category` | `"dprims"` — **architect's recommendation, OD-1/ADR 48** | Satisfies `add_asset.py:89-95` unchanged (N2) |
| `theatre:kitVersion` on a published assembly | the `kitVersion` from `kit.json` at draft time | **Required** by `ensure_dprim`'s step-7 verification, and genuine provenance: the vocabulary version the assembly was built from (N2) |
| draft layer path | `{RootPath}/{proj}/publish/{type}/dprims/{asset}/draft/{asset}_draft.usda` | Inside the eventual asset directory, so nothing needs a second root; not addressed by `get_asset_path`, so invisible to every existing caller. Two-way (OD-11d) |
| part name pattern | `^[a-z][a-z0-9_]*$`, auto-suffixed `{kit_item}_{NNN}` | Internal to the draft; never a published path segment. Two-way |

---

## 11. Acceptance criteria — all eight mapped

| # | Criterion | Verdict | Evidence / what is missing |
|---|---|---|---|
| 1 | A `stairs` assembly round-trips: recipe → draft → flatten → published `v000` → **the ingest app accepts it** | **partially satisfiable; the last hop is lead-verified-only and outside this repo** | The pipeline half is T11 (`test_published_layout_shape`) plus T10/T12. **The ingest app is not in this checkout and this design cannot test it** — D16 makes the ingest app the arbiter of the convention and the lead owns it. Also **blocked on OD-4**: if the interior filenames are not what the ingest app expects, the layout is wrong in a way no test here can detect. §13 milestone 3 is the check |
| 2 | With an assembly placed, `list_blockout_tags` reports **zero** rogue `untagged_dprims`, the instance carries **exactly one** tag, and `plan_blockout_sweep` plans one entry | **blocked on OD-1; then satisfiable with zero changes to `add_asset`** | C11 is the collision. N2 is the mechanism that clears it (the `theatre:kitVersion` stamp lets `ensure_dprim` accept the assembly, so the shipped `add_asset` blockout path works unmodified). **T12 is the test that proves it.** Cannot be built before OD-1 is ruled |
| 3 | A draft assembly awaiting approval also reports zero rogue entries (D4) | **satisfiable; ordering-critical** | §8.1's prune. **Prerequisite: §6.9's allowlist inversion (C16)** — introducing `BLOCKOUT_STATE_DRAFT` before it makes drafts *sweepable*, which is worse than the problem D4 solves. **T3** asserts both halves (zero rogue **and** the draft root visible) so the criterion cannot be passed by hiding drafts. The `PruneChildren()` call shape is a **HYPOTHESIS** with a probe (§8.1) |
| 4 | Authored bounds within tolerance of the stated derived dimension, via `get_prim_bounds` | **satisfiable** | **T7**, `rtol=1e-3 / atol=1e-4` (§10). `get_prim_bounds.py:8-10` already returns UE cm |
| 5 | The agent refuses to author with neither a queried ruler nor a typed prior, and says so (D5) | **satisfiable, and stronger than the brief specifies** | **N3 makes it a required argument, so it is a unit test with no LLM in the loop** (**T8**). As a skill rule alone it would be untestable and skippable. The *quality* of the ruler an agent chooses is still model behaviour and still needs the lead's eye |
| 6 | Regenerating overwrites `v000`, the live UE stage shows the new geometry without a manual reload, **and the gate saw the back-reference report first** | **BLOCKED — not satisfiable as written** | **C17/OF-3.** Its two mechanisms are both PROPOSED: D11 (the report) and D12 (the reload). §6.4/§6.8 specify both and §5/OD-9 asks for the rulings. Even ruled, the live-UE-reload half is **lead-verified-only** — no automated test in this suite reaches the editor |
| 7 | "Make it taller" produces an `over` in the shot's `lay` layer and **no** asset write (D10) | **satisfiable with N7; and rev 2 raises the stakes** | **T4**, using `Sdf.Layer.ExportToString()` byte-compare (mtime is unacceptable). **C6, re-weighted:** `primlib.set_prim_transform` writes to the *ambient edit target*, so in Set Design it is a sequence-wide write; `set_prim_transform_on_layer`'s class is its `layer_path`. Under a **name-keyed** permission gate — Claude Code's today, doc 41's later — **both are ungateable by construction**, so neither may be served (§9.4). N7's `set_shot_instance_transform` is not a convenience: it is the only tool in this design whose name determines its class, and therefore the only one this criterion can be enforced through |
| 8 | ~~The same skill drives both the Python MCP server and a Claude Code MCP session with no edits~~ → **RE-SCOPED (rev 2): the same `SKILL.md` drives a Claude Code MCP session today and survives the swap to doc 41's native C++ server with no edits** | **satisfiable now; automatable in part** | **Re-scoped on the RULING** — ruling 3 deprecates the Python stdio MCP server explicitly, so the criterion's first transport no longer exists (§9.5). The mechanism holds: the demonstration that a skill can name nothing but tool names is verified, and the five new skills add self-containment (OD-15) so they do not depend on a filesystem either. **T6** makes the name-binding half mechanical. The "survives the swap" half **cannot be tested until a second server exists** — its precondition is identical tool names flowing through `theatre_tools.json` (one artifact now, not two), which is ADR 50 and a §14 trigger |

**Honest summary.** Two of eight are blocked on unruled decisions (2 on OD-1, 6 on OD-9); one has a hop
this repository cannot test at all (1, the ingest app); one is violable by a shipped tool until N7 lands
(7). Four are cleanly satisfiable (3, 4, 5, 8). **And none of the eight is the brief's own kill shot** —
that is §4's KC-1/KC-2/KC-3, which the brief asks for in its risk section and does not carry into its
criteria list. This design recommends adding KC-1 and KC-2 to the criteria (OD-8).

**rev 2 addition: none of the eight is testable at all until the tool path exists.** Every criterion
above is scored against `theatre_py` handlers, which is correct — but criteria 3, 5, 7 and 8 are the
ones a *model* has to exercise, and a model can call nothing until the shim (W19) and the MCP
registration (W20) both land. That is not a new blocker on the handler work; it is a new blocker on the
end-to-end demonstration, and §13's milestone 2 depends on it entirely. rev 1 did not carry this because
it assumed a running agent host.

---

## 12. Implementation worklist — dispatch order

Sizes: **S** ≈ half a day, **M** ≈ 1-2 days, **L** ≈ 3+ days. **Blocked items must not be dispatched.**

| # | Item | Who | Size | Closes | Depends on |
|---|---|---|---|---|---|
| **W0a** | **Invert `plan_blockout_sweep.py:201`'s state gate to an allowlist** (`state != PLACEHOLDER → skip`) per doc 43 `:591`; confirm and if needed invert `apply_blockout_sweep`'s P3. **FIRST — C16: introducing the `draft` token before this makes drafts sweepable.** Full `test_blockout_sweep.py` must stay green | python-engineer | S | (unblocks 3) | — |
| ~~**W0b**~~ | ~~Fix `usd_conventions.md:13`~~ — **CANCELLED (rev 2).** The file is in the deprecated `Tools\AgentHost\` tree (C8). rev 1 recommended landing it first; do not fix a file in a dead system. The correct up-axis content is written fresh into `previz-scale` (§9.1) | — | — | — | — |
| W1 | `list_blockout_tags` D4 prune + the draft-root-visible decision; confirm the `PruneChildren()` idiom (§8.1 probe); **T3** | python-engineer | S | 3 | W0a, **OD-2** |
| W2 | `stagelib/_wrapper_layers.py` — the four templates, one copy (D17's shared core) | python-engineer | M | — | **OD-4** |
| W3 | `assetlib/author_kit_item.py` (entry point 1, lead-run). **Unblocks the brief's own sequencing worry** (`46:364-366`: author the five new prims *after* the generator is a real tool) | python-engineer | M | — | W2, **OD-4(ii)** |
| W4 | `stagelib/create_assembly_draft.py` incl. N3's ruler validation; **T8** | python-engineer | M | 5 | **OD-1**, OD-10 |
| W5 | `primlib/add_assembly_part.py` — N4's UE-basis solve, N5's zero-axis rule, part limit; **T9** | python-engineer | M | 4 (part) | W4 |
| W6 | `stagelib/_assembly_strip.py` — §7.1, all six listOp fields, all qualified binding forms, the pass-3 assert; **T5** | python-engineer | M | — | W2 |
| W7 | `assetlib/flatten_assembly.py` — N11's format-explicit export, N12's geometry post-condition; **T10** | python-engineer | M | 1 (part) | W6 |
| W8 | `primlib/place_assembly_draft.py`; **T3**'s fixture | python-engineer | S | 2, 3 | W4, **OD-2** |
| W9 | `assetlib/publish_assembly.py` — OD-4's layout, N2's `kitVersion` stamp, the single grey material; **T11, T12** | python-engineer | L | 1, 2 | W7, W2, **OD-1**, **OD-4**, OD-7 |
| W10 | `primlib/set_shot_instance_transform.py`; **T4** | python-engineer | S | 7 | — |
| W11 | `querylib/compare_previz_fidelity.py` — §4's KC-1..KC-3, camera attrs read directly (VF-2), `aabb_only` hard-coded | python-engineer | M | KC-1, KC-2 | — |
| W12 | **BLOCKED** — `querylib/report_asset_back_references.py` + `publish_assembly`'s `overwrite_token` + D12's reload/rename | python-engineer | M | 6 | **OD-9**, W9 |
| W13 | **RE-SCOPED (rev 2).** The five new `SKILL.md` files in the real format (§9.1), at OD-13's ruled root. **The six skill edits and the `_AGENT_SKILLS`/allowlist edits are CANCELLED** (§9.3, §9.4 — deprecated tree). Add the permission rules of §9.4, and **T6** | python-engineer | M | 8 | W4-W11 signatures frozen, **OD-13**, W19 |
| ~~W14~~ | ~~Replace `dunia.json`'s `stagelib.*` wildcard with an explicit list~~ — **CANCELLED (rev 2).** The allowlist is in the deprecated tree; there is nothing left to harden (C7). N8's placement discipline is kept in §6 and costs nothing | — | — | — | — |
| W15 | QA: **T1** (camera characterization), **T2** (pillar + uniform-trap cases), **T7** | qa-engineer | M | 4 | W5 |
| W16 | **Kit content, lead-owned:** re-author `slab` to 1 x 0.1 x 1 (`46:131`); author `frame`, `wedge`, `frustum_rect`, `arch`, `tube` (D19); update `kit.json`. **After W3** or five more items get hand-built in the old shape and redone | lead / content | M | — | W3 |
| W17 | Docs: CLAUDE.md handler table + the `dprims`-assembly category + the draft/publish layout; **doc 41's classification amendment (ADR 49)**; regenerate `theatre_tools.json` (and `theatre_api.pyi` as the IDE stub). **rev 2:** also record the AgentHost deprecation in CLAUDE.md's Agent Stack section, which currently documents the editor↔host NDJSON protocol as live | docs-writer | S | — | W9, **OD-5** |
| W18 | `.crew\design\00-INDEX.md` — add 47, 48, 49 **and 50**. Not done by either revision of this run (outside its permitted write set) | docs-writer | XS | — | — |
| **W19** | **NEW (rev 2). The interim MCP shim over `POST /exec`** — reads `theatre_tools.json` for the tool list, maps each entry to an MCP tool, forwards `{"cmd","args","kwargs"}` **verbatim** to the bridge, returns `result` on `ok`. **No validation, no coercion, no re-ordering** (§2). Emits `anthropic/requiresUserInteraction` for `x-mutation-scope: "write-asset"` once W21 lands. **Disposable by design** — do not invest in it | python-engineer | M | **prerequisite for every model-facing criterion** | **OD-12**, **ADR 50** |
| **W20** | **NEW (rev 2). MCP registration** — the `mcpServers` entry (`.mcp.json` at project scope, or local per **OD-14**) pointing at the shim, plus the §9.4 permission rules. **This is the step that has never existed**: the deprecated stdio server was hand-runnable and wired to no client (R3). Verify with `/mcp` showing the server and a `querylib.get_prim_bounds` call succeeding | python-engineer | S | — | W19, **OD-14** |
| **W21** | **NEW (rev 2). `x-mutation-scope` in `theatre_tools.json`** — add `THEATRE_MUTATION_SCOPE` declarations to the handlers ADR 49 §D2 classifies, teach `tools\tools\gen_theatre_api.py` to emit `x-mutation-scope` (default `"unclassified"`), regenerate; **T13**. The 88-tool backfill is explicitly **not** in scope | python-engineer | S | ADR 49 D1/D2 | **OD-5** |
| **W22** | **NEW (rev 2). ADR 50's probe — RE-SCOPED in pass 3.** R6/F2 documents that a dot **is legal** in a tool name, so "does a dot survive" is answered and no longer needs probing. What is unverified is whether it survives **in the deployment mode we ship**: register `querylib.get_prim_bounds` through the shim as a **project-scoped `.mcp.json`** server and confirm (i) it appears in `/mcp`, (ii) it is callable, (iii) `mcp__theatre__querylib.get_prim_bounds` matches as an **`allow`** rule, (iv) it matches as a **`deny`** rule — **(iv) is the one that matters** — and (v) it matches in a **hook matcher**, since the documentation records a hook matcher silently failing in the plugin-bundled case. **Do NOT probe the plugin-bundled form**; it is not the shipping mode, and F2's mangling rule already tells us the answer there | python-engineer | XS | **unblocks ADR 50** | W19 |
| **W22a** | **NEW (pass 3), XS, same session as W22.** The `allowed-tools` semantics probe (§9.4/4 / §13 step 7e2) — is the key **restrictive** or **permissive**? Decides one cell of `blockout-assembly`'s tool pool. **Also confirm the frontmatter pool takes the `mcp__theatre__<lib>.<cmd>` form, not bare `lib.cmd`** | python-engineer | XS | unblocks W13's frontmatter | W19, W22 |

**Parallelism, rev 2.** `W0a ∥ W2 ∥ W10 ∥ W11 ∥ W15 ∥ W18 ∥ W19` can start immediately — none is
blocked on a lead decision (W19 needs ADR 50 only for the name spelling, so its HTTP half can be built
while W22 settles the names). `W22` needs W19 and then unblocks ADR 50 and W13. `W20` needs W19 and
OD-14. `W21` needs OD-5. `W1` needs W0a and OD-2. The `W4 → W5 → W8` chain and `W9` need OD-1. `W16`
needs W3. `W12` cannot start until OD-9 is ruled. **`W13` now depends on the transport existing** — five
skill files naming tools nothing serves cannot be exercised. **pass 3: `W22a` runs with `W22` and also
gates `W13`, because W13 now writes frontmatter tool pools (§9.4/4) and one pool cell plus the whole
name form depend on it. `W13` no longer depends on OD-13, which is closed (R6/F3).**
**Unblocked today: W0a, W2 (partially — the template shape needs OD-4), W10, W11, W15, W18, W19.
pass 3 adds nothing to this list — every pass-3 item is downstream of W19.**

**The critical path changed in rev 2.** rev 1's critical path was OD-1 → W4/W5/W8/W9. That is still the
critical path *for the handlers*, but the **critical path for demonstrating anything is now
W19 → W22 → W20 → W13**, and none of it existed in rev 1 because rev 1 assumed a running agent host.
Four small items, no lead ruling required except OD-12/OD-13/OD-14 — and they gate every model-facing
acceptance criterion.

---

## 13. What the lead must build and check

No agent builds. Four milestones, one build each — except milestone 0, which needs none.

**Milestone 0 — no build required.**
1. Rule on §5's open decisions, at minimum **OD-1** (blocks W4/W5/W8/W9), **OD-2** (blocks W1/W8) and
   **OD-4** (blocks W2/W3/W9). Nothing on the handler critical path can start without OD-1.
   **rev 2 adds three that gate the demonstration rather than the handlers: OD-12** (shim or wait for
   doc 41), **OD-13** (where the five skill directories live — and specifically *where you normally
   start a Claude Code session on this project*, which this document cannot know), and **OD-14**
   (`.mcp.json` scope, and whether committing a port is acceptable).
2. Confirm or deny doc 43's OD-A / OD-B (OD-2, OD-3) so the contradiction at `43:727` / `43:995` can be
   repaired rather than inherited.
3. **Optional, cheap, and it removes a hypothesis:** run
   `Sdf.Layer.CreateNew("x.usd").GetFileFormat().formatId` in the rez OpenUSD env
   (`rez env OpenUSD-25.05 PySide6 python-3.11`) and report the string. It confirms what the kit's
   existing `_geo.usd` crates are; §6.3 does not depend on it (N11), but it closes OF-7's question.

**Milestone 1 — the strip and the flatten (after W2, W6, W7).**
4. Author a two-part draft by hand (or run W5 if it has landed) and flatten it.
5. Open the emitted crate **as text via `usdcat`**. Confirm: **zero** `material:binding`, **zero**
   `Material`/`NodeGraph`/`Shader` prims, **zero** `MaterialBindingAPI` in any `apiSchemas`, and `kind
   = "component"` on the root **only**. If any survive, W6's pass-3 assert did not run or is incomplete.
6. **Run `usdchecker` on it.** This is the probe for C14 — a model-hierarchy diagnostic means the `kind`
   clear is not covering everything.
7. Place the flattened crate through a `_gpl` wrapper in the editor and **confirm it renders GREY, not
   black.** Black means a binding or an `apiSchemas` entry survived, or the `UsdPreviewSurface` half of
   §7.2 is missing. There will be no error in the log either way.

**Milestone 1.5 — the transport, new in rev 2 (after W19, W22, W20). One editor session, no rebuild.**

Nothing model-facing below milestone 2 is reachable without this, and it did not exist in rev 1.

7a. With the editor running, `GET /healthz` on `UTheatreAgentSettings::ToolBridgePort` and confirm the
    bridge answers. If it does not, everything downstream is moot and the problem is the plugin, not the
    shim.
7b. Start a Claude Code session, run `/mcp`, and **confirm the theatre server appears and lists tools.**
    An empty tool list most likely means the shim could not read `theatre_tools.json` or the port is
    wrong (OD-14).
7c. Call one read tool (`querylib.get_prim_bounds` on any placed prim) and **confirm you were prompted
    for approval** — that prompt is the only gate this design has today (R4), and seeing it once is what
    makes N9's reasoning concrete rather than theoretical.
7d. **W22's probe — RE-SCOPED in pass 3.** R6/F2 settles that a dot is **legal** in a tool name
    (documented character set: ASCII letters and digits, `_`, `.`, `-`), so the question is no longer
    "does a dot survive at all". It is: **does the dotted name survive in the deployment mode we
    actually ship** — a project-scoped `.mcp.json` server — **and does it match there in (i) a
    permission `allow` rule, (ii) a permission `deny` rule, and (iii) a hook matcher?** Run all three;
    **(ii) is the one that matters**, because an allow rule that fails to match announces itself as a
    prompt while a deny rule that fails to match is invisible until something is overwritten. **Report
    the result — ADR 50 is blocked on it.**
7e2. **The `allowed-tools` semantics probe (§9.4/4, XS, same session).** Put
    `allowed-tools: [mcp__theatre__querylib.get_prim_bounds]` on a throwaway skill, invoke it, then
    attempt a tool **not** on the list. **Refused → the key is restrictive. Merely prompts → the key is
    permissive**, and §9.4/4's `primlib.place_assembly_draft` row must be dropped from
    `blockout-assembly`'s pool.
7f. **The OD-13 residual, and it is cheap to check here.** Start a session at
    `C:\dev\UnrealEngine` (the engine root), drive one `querylib` call through the shim **without
    reading or editing any file inside the plugin**, and confirm whether the five skills are absent —
    R6/F3 says they load only on the first read or edit inside the plugin subdirectory. If they are
    absent, the mitigation is the named invocation (`/previz-scale`) or starting inside the plugin;
    **the failure is silent, so this is worth seeing once.**
7e. Add the `querylib.*` pattern allow rule and confirm the prompt stops for reads and **continues** for
    `primlib.place_assembly_draft`. That asymmetry is the mechanism D10 turns on.

**Milestone 2 — the assembly and the numbers (after milestone 1.5, W4, W5, W8, W9, W11, W16).**
8. Drive a `stairs` assembly end to end **from a Claude Code MCP session** (rev 1 said "the agent chat
   panel"; that panel POSTs to the deprecated host's `ChatBackendUrl`). Confirm the model produces
   §9.6's approval block **with numbers**, and that it stops there rather than publishing (N9).
9. Ask it to build something with no ruler available. It must refuse (T8 proves the handler refuses;
   this checks the model reaches the refusal instead of inventing a ruler).
10. Ask it for an arch before W16 lands one. It must request a kit item, not fake one
    (`kit-ceiling/SKILL.md`).
10a. **rev 2: confirm the skills actually loaded.** OD-13's placement is the single most likely silent
    failure in this whole feature — a skill directory in the wrong root produces a model that behaves
    plausibly and has read none of the five files, with no error anywhere. Check by asking for a
    dimension with no ruler (step 9) *and* by asking the model to name the typed prior for a storey; if
    it answers 320 cm without being told, `previz-scale` loaded.
11. Place the published `stairs` and run `list_blockout_tags`. **Confirm zero `untagged_dprims` and
    exactly one tag** (criterion 2).
12. Place a *draft* on a stage and run `list_blockout_tags` again. Zero rogue entries, and the draft root
    visible with `state = "draft"` (criterion 3).
13. **Open the master `.usda` as text** and confirm the placed assembly's payload is **relative, with no
    drive letter** — `add_payload.py:29-37`'s silent absolute fallback is the failure mode.

**Milestone 3 — the ingest app and the kill shot (after milestone 2).**
14. **Feed the published `stairs` to the ingest app.** This is the only check for criterion 1's last hop
    and nothing in this repository can substitute for it. If it rejects the layout, OD-4's defaults are
    wrong and W2/W9 need re-pointing.
15. Say "make that one taller" on a placed assembly in **Shot Design**. Confirm the `over` lands in
    `lay` and that **master and the publish tree are byte-identical afterwards** (criterion 7). Then
    repeat in **Set Design** — per C6 the shipped `set_prim_transform` will write to master there, and
    seeing that happen is the argument for W10.
16. **The kill shot (§4).** On the first real asset that replaces a blockout assembly, run
    `compare_previz_fidelity` against both and compare KC-1 and KC-2. **If subtense differs by more than
    10 %, the previz lens decision did not survive and the premise of this whole feature is in
    question.** That is the number to watch, not the appearance.
17. **The hole case, which no test reaches (C15).** Once `frame` exists, place one, put a camera outside
    it, and confirm by eye that the intended sightline through the opening exists. The tracer will report
    it blocked regardless.

---

## 14. Standing triggers

| Trigger | Consequence | Detection |
|---|---|---|
| The native C++ MCP server renames or re-namespaces a command | **Every skill referencing it breaks silently, one tool at a time, at call time**, and every permission rule keyed on the old name silently stops matching — so a `write-asset` tool can lose its deny rule without anyone touching the rule. Criterion 8 fails without a symptom | **T6** (`test_skill_tool_names_exist_in_tool_spec`), and only if `theatre_tools.json` remains the generated source both servers read. **ADR 50** |
| Someone adds a mutating handler to `querylib` | A `querylib.*` **pattern permission rule** — exactly the rule §9.4 recommends so read loops are not prompt-storms — grants it instantly, with no prompt. **rev 2: this is now worse than in rev 1**, because the pattern rule is written by a *user* for convenience and nobody re-reads it | Nothing automated today. `querylib` is read-only **by convention only** — worth a T6-style lib-purity test asserting every `querylib` module declares `THEATRE_MUTATION_SCOPE = "read"` |
| **A skill lists a `write-asset` or `UNCLASSIFIABLE` tool in `allowed-tools`** | **The only gate that exists is silently disabled** for the duration of the skill (§9.4/3). `allowed-tools` pre-approves; it reads like documentation and behaves like a permission grant | A grep for `allowed-tools` across the skill directories. **NEW in rev 2. pass 3: whether `allowed-tools` is permissive (pre-approve) or restrictive (narrow the pool) is a HYPOTHESIS with a stated probe (§9.4/4) — §9.4's five pools are specified to be correct under both readings, so the trigger stands either way** |
| A skill's frontmatter tool pool is written in bare `lib.cmd` rather than `mcp__theatre__<lib>.<cmd>` | The pool **silently matches nothing.** Under the restrictive reading the skill loses its tools; under the permissive reading it loses a pre-approval it thinks it has. Either way the frontmatter reads correct | Compare each `allowed-tools` / `disallowed-tools` entry against the served tool list, not against `theatre_tools.json` — the prefix is a property of the server registration, not of the generated file. **NEW in pass 3 (§9.4/4)** |
| The MCP server name or tool spelling changes | **Every frontmatter tool pool in the five skills breaks silently**, and unlike the prose bodies they are *not* transport-invariant (§9.4/4). Re-scoped criterion 8 holds for bodies only | **ADR 50** D3/D5 (one flat server name, never rename a tool) plus a T6-style check extended to frontmatter, not just backticked prose. **NEW in pass 3** |
| A Theatre session is driven entirely through MCP tool calls, from the engine root, touching no plugin file | **The five skills never load** — R6/F3: skills below the start directory load on the first read or edit inside that subdirectory, and a purely tool-driven session performs neither. No error; the model simply behaves as though the disciplines do not exist | Milestone 1.5 step 7f. Mitigations: invoke by name (`/previz-scale`), start the session inside the plugin, or place a pointer at the engine root. **NEW in pass 3 (OD-13's residual)** |
| A session runs in `bypassPermissions` or `dontAsk` mode | The per-tool prompt R4 relies on does not happen — **for every tool that does not carry F1's flag.** This is a documented, user-facing convenience mode | **CORRECTED in pass 3.** rev 2 recorded the detection as "Nothing" and made this the specific reason N9 held the asset-scoped writes back; **that reason is withdrawn.** R6/F1: a server-set `_meta["anthropic/requiresUserInteraction"]: true` prompts *"even in `acceptEdits`, `auto`, and `bypassPermissions`"* and offers no "don't ask again". So the mitigation exists and is ours to emit (W19/W21). The residual trigger is now the narrower one below |
| A tool that needs a guaranteed prompt ships without F1's `_meta` flag | It is gated **only** by a client default that a convenience mode suppresses. The failure is silent and in the unsafe direction: nothing distinguishes "flag deliberately omitted" from "flag forgotten" | **T13**-adjacent: assert that every tool the shim serves with `x-mutation-scope == "write-asset"` carries `_meta["anthropic/requiresUserInteraction"] == true` in its `tools/list` entry, and that the value is the JSON boolean (F1: *"any other value is ignored"* — a string `"true"` would be silently inert). **NEW in pass 3** |
| A client that ignores `anthropic/`-namespaced `_meta` is pointed at the shim | F1's flag is silently ignored and the tool is ungated. This is the only part of rev 2's per-client objection that survives, and it is narrower: "ignores our metadata", not "does not prompt" | Nothing automated. **This is why doc 41's server-side confirmation is still the durable answer** and not a redundant second gate. **NEW in pass 3** |
| A skill is written as prose against a loader nobody inspected | The requirements silently never reach the model — no error, plausible behaviour, missing reasoning. This **already happened** to 13 shipped files (C2) | **Verify against the loader before writing prose, or label the claim absence-of-evidence.** For `SKILL.md` this is currently absence-of-evidence: no stripping parser exists on this disk, and Claude Code's loader is not on disk to inspect. **NEW in rev 2 (C2's demotion)** |
| A skill's content is moved out of `SKILL.md` — into a sibling `reference.md`, or injected by a hook | The skill stops being transport-invariant and **re-scoped criterion 8 quietly fails**. Real precedent on this disk: `pushback-core\SKILL.md:38-39` references `config/tiers/*.md` that live at the plugin root and arrive via a `SessionStart` hook | A grep for sibling-file references and for `hooks` frontmatter across the five skill directories. **NEW in rev 2 (C3/OD-15)** |
| Someone ports content forward from `Tools\AgentHost\agents\skills\` | At least one of the 13 files carries a **false up-axis claim** (C8: "Theatre stages are Z-up") of exactly the class ADR 45 exists to prevent, and none was ever read by a model in the form it was written | Read each bullet against CLAUDE.md before taking it. §9.3 records which content was carried forward and from where. **NEW in rev 2 (C8's demotion)** |
| Anyone re-adds `Tools\AgentHost\` as a dependency | It is deprecated by lead ruling 2026-09-10, including its stdio MCP server (ruling 3, *"yes, absolutely"*). Building against it means building on something the lead has said will not be used | The RULING banner at the top of this document. Also: **`.theatre_api_key` is a live credential in that tree** (C18) and should be **rotated**, not merely deleted — deletion leaves it in git history |
| Someone "cleans up" `usd_conversion_utils.py:84-91`'s camera docstring | The documented `C^-1 S C` limitation loses its record while the behaviour stays wrong | **T1**, the characterization test, which fails loudly if the behaviour changes and is named so it is never mistaken for a gate |
| A qualified `material:binding:*` or a collection-based binding appears in kit content | A bare-name-only strip leaves it, and the assembly renders **black with no error** | §7.1 pass-3 assertion 2, plus **T5**'s qualified-form fixtures. A fixture built from current kit content alone would not catch it |
| A new asset-scoped handler is placed in `stagelib` or `primlib` | A pattern permission rule over that library grants it with no prompt, before anyone notices. The deprecated host's `stagelib.*` wildcard was one instance of this; the shape recurs under any name-keyed gate | **N8's placement discipline** (every W-asset write goes in `assetlib`) plus **W21's `x-mutation-scope`** and **T13**, which is what makes a misplaced W-asset handler visible as a diff |
| The ingest app's expected interior layout changes | Every published `v000` assembly is in the wrong shape; D15 calls the interior a one-way door | Milestone 3 step 14, and nothing else |
| `RootPath` is re-pointed at the same store as `T:` | Assembly drafts and crates land in the managed publish store | `ensure_dprim`'s shipped `os.stat` `(st_dev, st_ino)` identity guard, reused by `publish_assembly` (§6.4) rather than reimplemented |
| A kit item is re-authored (e.g. W16's `slab` normalisation) | Already-placed dprims keep the old copy **on purpose** (ADR 44), so an assembly's parts may not match the current kit | `theatre:kitVersion` stamped per copy and carried onto the published assembly (N2). Diagnose by reading it, never by re-copying |
| Anything starts authoring non-uniform scale on a camera | GT-2's limitation stops being latent | `animlib\_camera_xform_classify.py:169-191`'s refusal is the current detector; **T1** documents what would happen if it were removed |

---

## 15. What is deliberately NOT in v1

- **No model-invocable `publish_assembly` or `author_kit_item`** (N9). **pass 3 narrowed this from "the
  publish trio" to two of the three** — `flatten_assembly` is recommended for exposure with F1's flag
  once ADR 48 and W21 land, so it is deferred rather than excluded. Both rev 1's ground ("no seat
  exists") and rev 2's ground ("the gate is per-client and `bypassPermissions` defeats it") are
  **withdrawn**; R6/F1's server-set flag is transport-side and survives every permission mode. The two
  tools are held back because **nothing is correctly labelled yet** (ADR 49 unratified,
  `x-mutation-scope` unbuilt) and because **a guaranteed prompt is consent, not recovery** — `v000` has
  no undo, its prompt payload is not evaluable while D11 is unruled (OD-9), and `author_kit_item`
  dirties git-tracked engine content. **The exit condition shortens to two steps** (ratify ADR 49 → emit
  `x-mutation-scope`; the third step, setting the flag, is now documented and cheap).
- **No design of doc 41's native C++ MCP server, and no ruling on its relationship to
  `TheatreAgentBridge`** (OD-12). This document assumes the interim shim and says so; the bridge-versus-
  server question is doc 41's, not doc 47's.
- **No skill served over MCP `prompts`** (OD-15). The capability exists in the vendored SDK and is used
  by nothing Theatre-authored, so there is no local precedent to extend. Skills are client-side files in
  v1.
- **No `reference.md` or other auxiliary file for any of the five skills** (OD-15). Self-contained, so
  re-scoped criterion 8's transport-invariance survives. The two-tier shape becomes right the moment a
  skill needs a large table.
- **No work on anything under `Tools\AgentHost\`** — deprecated by lead ruling, 2026-09-10. Specifically
  **not** the `usd_conventions.md` up-axis fix (rev 1's W0b), **not** the `stagelib.*` wildcard
  replacement (rev 1's W14), and **not** the six skill edits (rev 1's §9.3). All three were real
  improvements to a system that will not be used.
- **No backfill of `x-mutation-scope` across the 88 shipped tools** (R5, W21). Only the handlers ADR 49
  classifies are declared; the rest emit `"unclassified"` and T13 asserts the classified set is complete
  rather than the whole file.
- **No `regenerate_assembly` handler** (§4). Regeneration is re-running the trio, with
  `publish_assembly` as the single gated write. A separate handler would be one tool whose class depends
  on whether its target already exists.
- **No Manhattan street.** v1 proves `stairs`, then exactly one building type with KC-1/KC-2 measured
  against the first real asset that replaces it. The street is v2 and its trigger is a passing KC-1, not
  a date (OD-8).
- **No fix to the camera non-uniform-scale limitation** (N10, OD-6). Characterization test and a standing
  trigger instead. Nothing in this design reaches it.
- **No verification of sightlines through hole-punched geometry** (C15). The shipped tracers are AABB
  tracers; this is lead-eye-only and §13 step 17 is the check.
- **No draft-layer deletion** (N13). Reject removes the stage prim via the shipped `delete_prim`; draft
  directories accumulate under `{...}/dprims/{asset}/draft/`. Accepted cost — the alternative is a
  file-deleting W-asset tool to solve housekeeping.
- **No variant beyond `base`, no version beyond `v000`** (D8), and both are pinned in the handler rather
  than exposed as parameters.
- **No `mat` department content beyond the single grey material.** The department is retained (D16); its
  contents are one material.
- **No thumbnail for a published assembly.** The kit's thumbnails come from a separate
  `gen_kit_thumbnails.py` (C9) and a blind agent cannot produce one. An assembly will render the asset
  browser's fallback tile — cosmetic, and doc 43's C4/W11 is the precedent for fixing it later.
- **No change to `add_asset`** — N2 is specifically the design that avoids one, and doc 43's W0 warning
  (`add_camera`, `ensure_env_assembly` and the whole skel path sit on it) is why that is worth the effort.
- **No kit `characters` items and no skel path.** C10: `characters\` does not exist, there is no Manny,
  so doc 43's OD-D/N9 are moot here and no assembly built from the shipped kit touches skel binding.
- **No catalog write path** (brief non-goal, RULED). The ingest app promotes an assembly; this project
  never POSTs to the catalog.
- **No `.theatre_api_key` handling.** Reported as a security observation (C18) and otherwise untouched.
