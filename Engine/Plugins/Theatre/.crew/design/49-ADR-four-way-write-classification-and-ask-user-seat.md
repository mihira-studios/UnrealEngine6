# ADR 49 — A four-way write classification for the HITL table, keyed to write target, and how it is enforced

*(Filename retains the original `...-and-ask-user-seat` slug — it is cross-referenced by doc 47, ADR 48
and this run's ledger, and this pass had no mandate to move files. The **title** is what changed: the
`ask_user` seat was a property of the deprecated AgentHost and is no longer the mechanism. See the rev 2
banner.)*

**Status:** **PROPOSED — awaiting lead ratification.** A **genuine one-way door**: it changes a public
tool contract and the generated artifact a client is prompted against (`theatre_tools.json`) — the same
reason ADR 45 called itself one-way. Companion to architecture doc
`47-architecture-set-design-previz-agent-skills.md`; **amends** doc
`41-brief-theatre-mcp-cpp-server.md`'s read/write classification appendix.
**Revision:** **rev 3 (pass 3), 2026-09-10.** D1-D3 and D5-D9 are untouched. **D4 is re-argued a second
time and NARROWED** on a documentation-verified fact (`https://code.claude.com/docs/en/mcp`, fetched
2026-09-10): a **server-set** `_meta["anthropic/requiresUserInteraction"]` flag exists, is honoured *"even
in `acceptEdits`, `auto`, and `bypassPermissions` permission modes"*, and offers no "don't ask again" —
which **withdraws rev 2's per-client ground** and moves `assetlib.flatten_assembly` out of the cut. The
rev 2 banner's "the gate is per-client" limit is corrected. **Provenance: documentation, not a lead
ruling.** No brief-46 PROPOSED item is resolved. **rev 2** re-based the document onto the AgentHost
deprecation ruling; the four-way classification survived and strengthened, and the "where can the
question be asked" half was re-based onto the two seats that actually exist.
**Context version:** UE 5.8, OpenUSD 26.03, `theatre_py` at `C:\dev\python\theatre_py` (**ground
truth**), `TheatreAgentBridge` at `...\Source\TheatreAgentBridge` (**the shipped transport**), Claude
Code MCP documentation as fetched 2026-09-10. Every `theatre_py` claim below was verified by direct read
on 2026-09-10 and is recorded with `path:LINE` in `.crew\RUN-STATE-47-set-design-previz.md`; every
AgentHost claim is retained as **historical evidence about a deprecated system** and is labelled as such.

**One-line summary:** brief 46's D10 requires the HITL gate to distinguish an *instance-scoped* edit from
an *asset-scoped* one **at the tool level**. Doc 41's classification is **binary** (read-only /
mutating), so both land in one bucket and the gate has nothing to discriminate on. This ADR proposes four
classes keyed to the **write target** — a checkable fact rather than a judgement — plus the concrete
place that classification is written down, and an honest account of what does and does not enforce it.

> **Provenance.** Brief 46's **D10 is RULED** — two edit classes, the agent must not infer between them,
> it is an HITL question, and instance-edit and asset-regeneration must be separate handlers. That
> ruling is authoritative and is not re-litigated here. **What this ADR proposes is not D10 itself but
> its mechanism**: how many classes the table needs, and what enforces them. Both are unruled. **No lead
> ruling is recorded in this document and no verbatim quote is attributed to the lead**, other than the
> AgentHost deprecation quotes reproduced in doc 47's RULING banner, which are real and dated.

---

## rev 2 banner — what the AgentHost deprecation changed, and what it did not

A lead ruling on 2026-09-10 (three verbatim quotes in doc 47's RULING banner) deprecated the entire
`Tools\AgentHost\` tree — the agent runtime, the service, and the Python stdio MCP server — and confirmed
`theatre_py` as ground truth.

| Part of rev 1 | rev 2 disposition |
|---|---|
| **D1** four classes keyed to write target | **UNCHANGED, and strengthened.** Every input to it is a `theatre_py` fact |
| **D2** per-handler classification | **UNCHANGED.** Same handlers, same write targets |
| **D3** `UNCLASSIFIABLE` is a real row | **UNCHANGED, and now decisive** — see the rev 2 note in Context |
| **D4** no agent holds a W-asset tool in v1 | **RE-ARGUED on new grounds** (see D4). rev 1's ground was "only one agent can ask and it executes nothing"; that premise is withdrawn. **pass 3: rev 2's replacement ground is withdrawn too, and the cut is NARROWED to two of three tools** |
| **D5** W-asset handlers live in `assetlib`; replace `dunia.json`'s wildcard | **first half kept on a generic argument; second half CANCELLED** (the allowlist is in the dead tree) |
| **D6** a skill naming an unallowed tool fails at dispatch | **RE-BASED** — the failure mode under MCP is different |
| **D7** T6 enforces it | **RE-BASED** — the allowlist half of T6 is cut |
| **D8** `querylib` is read-only by convention only | **UNCHANGED, and now more exposed**, because the natural convenience rule is a pattern over `querylib` |
| **NEW D9** | the classification's **implementation home**: `x-mutation-scope` in `theatre_tools.json` |
| Alternatives about `jeeves` / `dunia` / `can_ask_user` | **MOOT — marked moot in the table with the reason, not deleted** |
| Ratification items 5 and 6 | **MOOT — same treatment** |

**The one substantive upgrade.** In a Claude Code MCP session the human is in the loop **by
construction**: per the documentation fetched 2026-09-10, *"By default, users ARE prompted for approval
on each MCP tool call"*, and permission rules are keyed `mcp__<server-name>__<tool-name>` with allow and
deny patterns. **So D10's two-handler split stops being merely tidy and becomes the enabling
mechanism** — a rule can standing-allow the instance-edit tool while the asset-scoped tool keeps
prompting, and that works *precisely because the scope distinction lives in the tool name rather than in
the arguments*, which is D10's own stated reasoning.

**And the corresponding limit — CORRECTED IN pass 3, because rev 2 stated it too broadly.** rev 2 wrote
that *"client-side permission gating is per-client, not a property of the tool surface"* and let that
carry D4. The first clause is true of **permission rules**; it is **false of a server-set `_meta`
flag**. Documentation-verified 2026-09-10 (source `https://code.claude.com/docs/en/mcp`): a server may
set `_meta["anthropic/requiresUserInteraction"]` to the JSON boolean `true` in its `tools/list` entry
(*"any other value is ignored"*), and Claude Code then *"shows that tool's permission prompt on every
call, even in `acceptEdits`, `auto`, and `bypassPermissions` permission modes, and doesn't offer a
'don't ask again' option for it."*

| Gate | Layer it lives in | Set by | Survives `bypassPermissions` |
|---|---|---|---|
| Per-tool prompt by default | client | nobody (default) | **no** |
| Name-keyed allow/deny rule | client settings, per machine, **absent by default** | a human | n/a — it *is* the suppression |
| `_meta["anthropic/requiresUserInteraction"]: true` | **the server's `tools/list` entry** | **us** | **yes**, documented |

**So the corrected statement is: the gate is transport-side and ours to emit; what remains per-client is
whether a client HONOURS an `anthropic/`-namespaced `_meta` extension.** That is a narrower residual
than "a client that does not prompt", and it is the only reason doc 41's server-side confirmation is
still the durable answer rather than a redundant second gate. **D4 is re-argued in pass 3 on grounds
that do not depend on any of this.**

---

## Context

### D10's requirement, and why splitting handlers is necessary but not sufficient

Brief 46 D10 consequence 1 (`46:185-188`): instance-edit and asset-regeneration must be **separate
handlers**, not one handler with a mode flag, because *"doc 41's read/write HITL classification gates at
the tool level; a single handler forces the gate to inspect arguments to decide whether a call is
project-mutating, which is exactly the kind of implicit classification the ruling exists to prevent."*

That is correct and doc 47 §6 obeys it. But it is not sufficient, because **doc 41's table has only two
rows to put the split handlers in.** Its appendix (dated 2026-09-09) classifies
`querylib.list_blockout_tags` and `querylib.plan_blockout_sweep` **read-only** and
`stagelib.apply_blockout_sweep` **MUTATING**. An instance-scoped `over` in a shot's `lay` layer and a
`v000` overwrite that rewrites project-wide geometry are **both writes**, so a binary table puts them in
the same bucket and the gate cannot discriminate between them however many handlers exist.

### Two shipped tools already violate D10's own consequence 1

- **`primlib.set_prim_transform`** is in dunia's allowlist (`agents\allowlists\dunia.json:10-19`) and
  writes to the **stage's current edit target**: master in Set Design, the shot's `lay` in Shot Design
  (doc 43 §0/C2, from `add_asset.py:54`). Its blast radius is a function of *editor state*, which is
  neither an argument nor visible from the call site. **"Make that one taller" in Set Design is already a
  sequence-wide write with no gate, today.**
- **`primlib.set_prim_transform_on_layer`** (`:8`) is layer-explicit and will write to master exactly as
  happily as to `lay`. Its class is determined by its `layer_path` argument.

So the classification cannot be completed by classifying only new handlers. Some shipped tools are
**unclassifiable in a tool-level scheme**, and saying so is part of the amendment.

> **rev 2 note — this is now the decisive finding in the document, not a footnote to it.** Under the
> gate that actually exists, a permission rule is keyed on a **tool name**
> (`mcp__<server-name>__<tool-name>`). A tool whose blast radius depends on an **argument**
> (`set_prim_transform_on_layer`'s `layer_path`) or on **editor state** (`set_prim_transform`'s ambient
> edit target) **cannot be gated by any name-keyed rule, at any number of classification classes.** rev 1
> presented these two as tools that made D10 awkward to satisfy. They are in fact the proof that D10's
> split is *necessary*: the only tool in this design whose name determines its class is
> `primlib.set_shot_instance_transform`, and it exists for exactly that reason. Consequence:
> **neither ambiguous tool may be served to a model** (doc 47 §9.4), and that is a hard exclusion rather
> than a preference.

### Handler placement is a security decision under any allowlist-shaped gate

**rev 2: the specific instance below is in the deprecated tree; the general form is not.**

*Historical (deprecated system):* `dunia.json:10-19` listed `stagelib.*` and `querylib.*` as globs,
enforced literally by `DeterministicExecutor._is_allowed` / `validate` at `agents\executor.py:83-111`
via `fnmatch.fnmatchcase`. It **already** granted `stagelib.apply_blockout_sweep` — doc 41's own MUTATING
example — and would have automatically granted any new asset-scoped writer placed in `stagelib`, to an
agent whose `can_ask_user` was `false`.

*Current:* Claude Code permission rules are name-keyed and support patterns — the documentation's own
example is `mcp__github__.*` — and doc 41's server will need some grant mechanism of its own. **So the
general hazard is unchanged: a rule written over a library silently grants every future member of that
library.** D5 keeps the placement discipline on that basis. What is cancelled is only the rev 1
deliverable of rewriting a JSON file that no longer runs.

### Nothing enforces a classification by itself, and the enforcement that exists is per-client

*Historical (deprecated system), retained because it is the clearest available demonstration that prose
is not a gate:* no read/write classifier existed anywhere in the agent host. Every occurrence of the
distinction was prose — `dunia.py:91`, `marco.py:2,31`, `mr_data.py:2,31`, `asset_catalog.md:15`,
`routing.md:7,14,15` — and `jeeves.md:25` *suggested* calling `ask_user` when "confirming a destructive
operation" while nothing in `executor.py` or `jeeves.py` checked it. The per-agent `allow` list was the
de facto read/write boundary: a capability allowlist with no semantics. `mr_data` showed the decoupling
with three skill fragments and `allow == []`.

*Historical, on the seat:* `can_ask_user` was `true` only for jeeves (`jeeves.json:11`) and `false` for
all seven others (`dunia.json:20`, `niepce.json:30`, `ollie.json:27`, `lumiere.json:14`,
`marco.json:19`, `metatron.json:11`, `mr_data.json:11`), enforced structurally — `jeeves.py:214` bound
`_ASK_USER_TOOL` on its own LLM and no other agent module referenced it — with the hierarchy
`jeeves -> dunia -> [niepce, ollie, lumiere]; jeeves -> [marco, metatron, mr_data]`
(`registry.py:159`) and `jeeves.allow == []`. So dunia proposed the set-design mutations and could not
ask anything; jeeves could ask, saw a delegated summary rather than the raw tool call, and executed
nothing.

**rev 1 concluded from this that D10's *"propose a reading, one keystroke to confirm"* (`46:190-193`) had
no seat and was structurally impossible. rev 2's correction: the seat was absent from that host, and the
gate does not become possible by that host's death — it RELOCATES.** Its two homes:

| Seat | State | Scope of the guarantee |
|---|---|---|
| **Doc 41's server-side HITL confirmation** | **UNBUILT.** Doc 41 names it as its own kill shot and records it as unbuilt | every client. **This is the durable answer** |
| **A Claude Code client's per-tool permission prompt** | **shipped, available today** | that client only, and suppressed by its documented `bypassPermissions` / `dontAsk` modes |

**So the honest statement is: the seat is unbuilt, not impossible.** The AgentHost evidence is retained
above as the historical reason the seat must be **designed explicitly rather than assumed to fall out of
the architecture** — which is precisely what happened there, and precisely what doc 41 is at risk of if
its confirmation stays unbuilt while its tool surface ships.

---

## Decision

**D1 — Doc 41's table adopts four classes, keyed to the WRITE TARGET rather than to intent.**

| Class | Write target | Blast radius | Gate policy |
|---|---|---|---|
| **R** — read | nothing | none | none |
| **W-shot** | the shot's `lay` / `edits` layer | one shot's layout | none. This is brief D10's default and the intended landing zone for "make that one taller" |
| **W-stage** | `master`, or a scene/sequence layer | every shot in the sequence | **none in v1.** This is where the existing workhorse lives and gating it would break every current flow. Named so it is never mistaken for W-shot |
| **W-asset** | a layer under `{root}/{proj}/publish/...` | every placement of that asset, in every shot, indefinitely | **always gated** |

**Keyed to the write target, not to intent, deliberately.** An intent taxonomy ("is this destructive?")
is a judgement call that a reviewer cannot check and a test cannot assert. A write target is a fact
about a path, so the class of a handler is **mechanically derivable and mechanically checkable**. That
is the property that makes the table worth having at all, given there is no runtime classifier (Context
above).

**Why four and not OF-2's three.** Three classes (read / shot-scoped / asset-scoped) omit `master`, and
`master` is where the single most-used write in the system lands. Collapsing W-stage into W-shot
understates a sequence-wide write as a per-shot one; collapsing it into W-asset would gate `add_asset`
and break every existing placement flow. The fourth row exists because the layer stack has four
meaningful tiers, not because more rows are better.

**D2 — Classification of every handler this feature touches.**

| Handler | Class | Note |
|---|---|---|
| `querylib.list_blockout_tags` | **R** | unchanged from doc 41 |
| `querylib.plan_blockout_sweep` | **R** | unchanged from doc 41 |
| `querylib.compare_previz_fidelity` | **R** | new |
| `querylib.report_asset_back_references` | **R** | new; blocked on doc 47 OD-9 / brief D11 |
| `primlib.set_shot_instance_transform` | **W-shot** | new. **The only W-shot tool in the design**, and the reason it exists |
| `primlib.place_assembly_draft` | **W-stage** | authors prim + payload into master, like `add_asset` |
| `primlib.add_asset` | **W-stage** | **reclassified.** Doc 41 has it as MUTATING; it authors prim + payload into master (`add_asset.py:192`), so its radius is the sequence, not the shot |
| `stagelib.apply_blockout_sweep` | **W-stage** | **reclassified from MUTATING.** Every write is layer-explicit to master (doc 43 §5.3), and it refuses a non-master edit target |
| `stagelib.create_assembly_draft` | **W-asset** | writes into the publish tree |
| `primlib.add_assembly_part` | **W-asset** | writes into the publish tree |
| `assetlib.flatten_assembly` | **W-asset** | writes the crate into the publish tree |
| `assetlib.publish_assembly` | **W-asset** | **the single gated write in the whole feature** |
| `assetlib.author_kit_item` | **W-asset** | writes into **git-tracked engine content** — the most dangerous tool in the design |
| `primlib.set_prim_transform` | **UNCLASSIFIABLE** | writes to the ambient edit target; class depends on editor state |
| `primlib.set_prim_transform_on_layer` | **UNCLASSIFIABLE** | class depends on the `layer_path` argument |

**D3 — `UNCLASSIFIABLE` is a real row in the table, not a gap in it.** A handler that writes to the
ambient edit target, or whose write target is a caller-supplied path, **has no tool-level class**. Such
a handler is either refactored to resolve and constrain its own target (as
`primlib.set_shot_instance_transform` does — it resolves the `lay` layer itself and refuses a master or
publish-tree path) or it is **excluded from every agent allowlist**. Recording the class as
`UNCLASSIFIABLE` rather than guessing at "probably mutating" is what keeps brief D10's
no-implicit-classification ruling honest.

**D4 — RE-ARGUED AGAIN IN pass 3, AND NARROWED. Two of the three W-asset tools stay out of the v1 tool
surface on grounds independent of any client or transport behaviour; the third is recommended for
exposure with the server-set confirmation flag. rev 2's per-client ground is withdrawn.**

**rev 1's argument is withdrawn**, and a recommendation whose stated reason has been withdrawn must be
re-argued or dropped. rev 1 read: only jeeves can ask, jeeves executes nothing, therefore consent cannot
be obtained at the point of the call, therefore do not hand the call to an agent. The Context's rev 2
correction removes that premise.

**Steelman for serving them (the case rev 1 never had to answer).** With a name-keyed prompt, D10's
shape is *available today*: the model proposes `assetlib.publish_assembly`, the client shows the tool
name and the exact arguments, the human presses one key. That is closer to D10's *"propose a reading,
one keystroke to confirm"* than the AgentHost could have managed, and arguably **better than a human
typing the call**, because the client displays the real arguments instead of the human re-keying them
from an approval block. Withholding the tool also withholds that diff.

**rev 2's ground 1 is WITHDRAWN IN pass 3, and it was rev 2's main leg.** It read: *"The prompt is
defeated by a documented convenience mode… serving the tool means asserting a client property as a
tool-surface property."* The corrected banner shows the flag is **set by the server, in our own
`tools/list` entry**, honoured *"even in… `bypassPermissions`"*, with no "don't ask again" — so it is a
tool-surface property, it needs no `.mcp.json` and no rule, and it defaults **on because we ship it
on**. rev 2's ground 2 (*"rules are per-machine, hand-maintained, and absent by default"*) is withdrawn
with it, for the same reason. **A recommendation whose stated premise is withdrawn must be re-argued or
dropped — and must not be reversed merely because a new mechanism appeared.** Re-argued:

**Ground A — the flag's INPUT does not exist, and this is independent of the flag.** The flag is only
correct if set on the right tools, and what decides that is **this ADR's classification, Status
PROPOSED**, with D9's `x-mutation-scope` unbuilt. Setting it today means a hard-coded tool list inside a
**disposable shim** — which relocates rev 2's hazard instead of removing it: a hand-maintained literal
in throwaway source is *less* visible than a hand-maintained rule in a settings file a user can read,
and a tool omitted from it is unflagged **silently, in the unsafe direction**. Nothing is correctly
labelled yet, therefore nothing can be correctly flagged yet. This ground would hold if the flag had
never been documented.

**Ground B — a guaranteed prompt is consent, not recovery, and it is not legible enough to consent
with.** `assetlib.publish_assembly` overwrites `v000` with **no undo**; a prompt asks a question, it
does not return the previous bytes. What the human would be approving is a path plus an
`overwrite_token` — which this ADR's own Consequences already call *"a report-was-generated guard, not
consent"* — while **D11's back-reference report that would make it evaluable is PROPOSED and unruled**
(doc 47 OD-9), and the published location and interior filenames are themselves unruled (doc 47
OD-1/ADR 48, OD-4). **A non-bypassable confirmation on a tool whose write target is undecided is
guaranteed to appear and guaranteed to be uninformative** — it manufactures the appearance of a gate,
which is worse than an honest absence. `assetlib.author_kit_item` is harder still: it writes into
**git-tracked engine content**, and nothing in this loop restores it.

**Ground C — the exit condition survives and SHORTENS to two steps.** The flag is documented and
available, so what remains is (a) ratify this ADR and (b) emit `x-mutation-scope` per D9. Setting the
flag from it is then small. **Recommendation: serve `publish_assembly` and `author_kit_item` once (a)
and (b) land**, with ground B's undo/legibility problem answered by D11 — one more reason doc 47 OD-9
deserves a ruling.

**And the part pass 3 changes: `assetlib.flatten_assembly` is no longer cut with the other two.** It
writes the crate **of a model-authored draft**, overwriting no live geometry and no published asset —
the same discardable-draft category doc 47 §9.4 already grants a standing `allow` to
(`stagelib.create_assembly_draft`, `primlib.add_assembly_part`, on the stated reasoning that *"a draft
nobody approved harms nothing"*). rev 2 therefore served two tools of a category under a standing allow
while cutting a third of the same category outright, with no distinction stated — an inconsistency, not
a policy. **Recommendation: serve it with `requiresUserInteraction` set and no permission rule**, which
is *stricter* than the standing allow the other two draft tools get, and which costs **one** prompt
because it is called once per assembly (the flag is unbatchable by construction — no "don't ask again").
**Conditional on two things:** ADR 48 ruling a draft/crate tree separable from published assets, so
"writes only a draft's crate" is a fact about a path rather than a hope about a caller; and the flag
being driven from `x-mutation-scope` rather than a shim literal (ground A). So it is an
**exit-condition item, not a v1 change.**

**So: the cut is narrowed, not kept and not reversed.** Concretely for v1: `assetlib.publish_assembly`
and `assetlib.author_kit_item` are **not served** by the interim shim, on grounds A and B — both of
which hold with no flag at all. `assetlib.flatten_assembly` moves from "not served" to "served with the
flag, after ADR 48 and D9/W21". Models author drafts (cheap, off-stage, discardable), place them for
review, and produce the numbers-first approval block; a human runs the publish pair from the UE console
or their own session.

**D5 — Every W-asset handler lives in `assetlib`. (rev 2: the reason is generalised; the wildcard
replacement is cancelled.)** rev 1 justified this by `dunia.json`'s `stagelib.*` glob, which is in the
deprecated tree — that hazard is gone and **doc 47's W14 is CANCELLED.** The discipline is kept on the
general form of the argument in the Context: under **any** name-keyed grant mechanism, a pattern rule
over a library grants every future member of that library. Placing every W-asset write in `assetlib`
costs nothing and means a rule of the shape "allow all `primlib`/`stagelib` calls" — the natural rule for
someone tired of prompts — cannot sweep one in.

**D6 — RE-BASED. A skill still names the W-asset tools as the human's action, with an explicit refusal
statement; the failure mode it guards has changed shape.** rev 1's version: nothing checked a skill's
references against the allowlist, so naming an unallowed tool produced a runtime dispatch failure at
`executor.py:83-111` and the agent called, failed and retried. **Under MCP the failure is different and
softer** — a tool absent from the served tool list simply does not exist for the model, so naming it
produces an attempted call the client rejects as unknown. Not silent, but not informative, and it burns a
turn. So `assembly-publish/SKILL.md` states as its first substantive point that the model cannot call
the trio and must stop at the approval block (doc 47 §9.2), and it additionally carries a
`disallowed-tools` frontmatter entry as a weak second layer — honest about being weak: per the
documentation that restriction *clears at the next message*.

**D6a — NEW in rev 2, and it is a real hazard rather than a note: no Theatre skill may list a W-asset or
`UNCLASSIFIABLE` tool in `allowed-tools`.** A skill's frontmatter can carry `allowed-tools`, which
**pre-approves** the listed tools for that turn. A skill that lists a W-asset tool there **silently
disables the only gate that exists**, from a line of YAML that reads like documentation and behaves like
a permission grant. `allowed-tools` is for making a read loop tolerable, never for making a write
convenient. Detection is a grep across the skill directories (doc 47 §14).

**D7 — RE-BASED. The classification is enforced by a test, because nothing else enforces it — but the
test can only assert half of what rev 1 claimed.** Doc 47 §8/T6
(`test_skill_tool_names_exist_in_tool_spec`) extracts every backticked `lib.cmd` reference from the
`SKILL.md` files and asserts each is present in `theatre_tools.json`, with an explicit exemption list for
tools deliberately named as human actions under D6. **The allowlist half of rev 1's T6 is CUT**: the
per-agent `allow` files are in the deprecated tree, and their client-side replacement — a
`permissions.allow` rule — is per-machine, absent by default, and not something a repository test can
assert about. The exemption list **is** the machine-readable record of D4, and it shrinks when D4's exit
condition is met. **New in rev 2: T13** (`test_classified_handlers_declare_mutation_scope`) is what
enforces D9.

**D8 — `querylib` is read-only by convention only, and rev 2 makes that convention MORE exposed, not
less.** rev 1's hazard was a `querylib.*` glob in an agent allowlist. The replacement hazard is worse in
one specific way: doc 47 §9.4 *recommends* a `querylib.*` pattern allow rule, because prompting on every
bounds query makes the authoring loop unusable — so **the rule that grants any future mutating
`querylib` handler is a rule this design tells the user to write, for good reasons, once, and never
re-read.** Recorded as a standing trigger (doc 47 §14) with a suggested lib-purity test: every
`querylib` module declares `THEATRE_MUTATION_SCOPE = "read"`.

**D9 — NEW in rev 2. The classification's implementation home is `x-mutation-scope` in
`theatre_tools.json`, emitted from a per-handler declaration, because nothing can be inferred.**

`Content\Python\scripts\theatre_tools.json` is generated by `scripts\tools\gen_theatre_api.py`, which
**survives the deprecation** (plugin-side tooling, not AgentHost). Doc 41 already records that this
generator *"must emit new metadata — read-only vs mutating."* Today each entry is
`{name, description, parameters, x-lib}` across 88 tools, under top-level keys
`$schema, version, x-generator, $defs, tools`. **Emit `x-mutation-scope` per handler**, following the
file's existing `x-` convention:

| `x-mutation-scope` | class |
|---|---|
| `"read"` / `"write-shot"` / `"write-stage"` / `"write-asset"` | D1's four |
| `"unclassifiable"` | D3's row |
| `"unclassified"` | **not a class — the absence of a declaration** |

**How the generator derives it: it does not.** A `theatre_py` handler's write target is a runtime path —
`find_master_layer(stage).realPath`, a caller-supplied `layer_path`, the stage's ambient edit target —
and none of it is statically derivable from a signature or a docstring. **A per-handler declaration is
the honest answer**, e.g. a module-level `THEATRE_MUTATION_SCOPE = "write-asset"` read by the generator.
Any inference (guess from the lib, guess from the verb) would produce a plausible-looking wrong class on
exactly the handlers that matter — which is the failure shape this whole feature keeps meeting.

**Missing-declaration policy, because it decides whether this lands incrementally.** Refusing to
generate without a declaration breaks all 88 shipped tools in one commit. So a missing declaration emits
`"unclassified"`, and **T13** asserts that none of the handlers D2 classifies is `"unclassified"` and
that each one's emitted value matches D2. The 88-tool backfill is a separate, gradual job.

*The key name and the `"unclassified"` default are two-way (doc 47 §10 records them as such). **The
classification itself — D1 and D2 — is this ADR's one-way door**, not its encoding.*

---

## Alternatives considered

| Option | Verdict |
|---|---|
| **Keep doc 41's binary table; rely on separate handlers alone** | **Rejected.** It satisfies the letter of brief D10 consequence 1 and defeats its purpose: two handlers in one bucket give the gate nothing to discriminate on. It would also leave `add_asset` and `apply_blockout_sweep` classified identically to a `v000` overwrite, which is the comparison that matters least and the one the table would be asserting |
| **Three classes (read / shot-scoped write / asset-scoped write)**, as OF-2 suggested | **Rejected on one specific ground:** it has no row for `master`, and `master` is where `add_asset` — the most-called write in the system — actually lands. Every candidate placement of `add_asset` in a three-row table is wrong: W-shot understates it, W-asset gates it and breaks every existing flow. The third option, leaving it unclassified, is the status quo |
| **Classify by intent** ("destructive" vs "safe") | **Rejected.** Not mechanically checkable, so it cannot be tested, cannot be reviewed reliably, and drifts. Given the Context establishes that nothing at runtime enforces the table, a table that cannot even be *statically* checked is a document nobody can act on |
| ~~**A runtime classifier in `executor.py`: intercept W-asset calls and force `ask_user`**~~ | **MOOT in rev 2 as written — `executor.py` is in the deprecated tree. But it was the right idea and it SURVIVES IN A BETTER FORM**, which is why it is not simply struck: the modern equivalent is the MCP server emitting `_meta: {"anthropic/requiresUserInteraction": true}` for every `x-mutation-scope: "write-asset"` tool. Per the documentation that flag *"Requires explicit approval on every call"* and prompts **even in auto modes**, i.e. it survives `bypassPermissions`. It needs no seat of its own — the client supplies the seat — so rev 1's second objection to it dissolves. **This is D4's exit condition (c)** and the recommended follow-up |
| ~~**Grant the publish trio to jeeves, the only `can_ask_user` agent**~~ | **MOOT — jeeves does not exist as a runtime any more.** Retained so the record shows it was considered. Its substance is worth one line: the option was rejected because it still left an LLM deciding when a project-wide destructive write is warranted **on the basis of a delegated summary rather than the call itself**. That objection is the one thing R4's per-tool prompt genuinely answers — the client shows the real arguments — and it is why D4 is re-argued rather than restated |
| ~~**Grant the trio to dunia and rely on `hitl.md`'s prose**~~ | **MOOT (no dunia, no `hitl.md` runtime), and its lesson is the most portable thing in this table: prose is not a gate.** `jeeves.md:25` already instructed the model to confirm destructive operations and nothing enforced it. **This is still the failure available today** — a `## Rules` bullet, a `SKILL.md` paragraph, or a `disallowed-tools` entry that clears at the next message are all prose-grade. It remains the option that reproduces the standing memory *"cameras went bad without HITL"* at asset scope |
| ~~**Give `dunia` `can_ask_user = true`**~~ | **MOOT — a host change to a deprecated host.** Retained because its *shape* was correct and the shape now comes for free: "put the question where the proposal is made" is exactly what a per-tool client prompt does, and it arrives without the control-flow problem rev 1 flagged (a sub-agent blocking on a human mid-delegation), because there is no delegation graph to block inside |
| **NEW: serve the W-asset tools and rely on the Claude Code prompt alone** | **Rejected for v1 — this is the option R4 newly makes available, and D4 answers it in full.** Short form: the prompt is defeated by documented `bypassPermissions` / `dontAsk` modes, absent entirely in a third-party client, and dependent on permission rules that do not exist by default (there is no `.mcp.json` on this machine at all). Serving the tool on that basis asserts a client property as a tool-surface property. **Accepted the moment `requiresUserInteraction` is wired from `x-mutation-scope`** |

---

## Why one-way

1. **It is a public tool contract.** Doc 41's classification table is what the MCP server, the HITL gate
   and every future tool consumer read to decide whether a call needs consent. Adding rows is cheap;
   *changing* the meaning of a row later means re-auditing every classified handler and every gate built
   on it.
2. **The generated artifact moves with it.** `theatre_tools.json` is regenerated on import and committed
   (CLAUDE.md), and it is what a client's tool surface is built from. A classification change shows as a
   diff in the model's function-calling spec. That is the correct behaviour and the reason it must be a
   deliberate, ratified change rather than a quiet fix folded into a feature — the identical argument
   ADR 45 made. **rev 2 narrows this from two artifacts to one:** rev 1 also counted `theatre_api.pyi`,
   because the deprecated host parsed it into a per-agent prompt fragment
   (`agents\tool_signatures.py:40-52,68-72` → `registry.py:121`). Under MCP the tool schemas come from
   the server's own tool listing, so the `.pyi` reverts to being purely an IDE stub and drops out of
   this door.
3. **`x-mutation-scope` becomes a field other things key on.** Per D4's exit condition, a server is
   meant to set `anthropic/requiresUserInteraction` from it. Once anything gates on the field, changing
   the meaning of a *value* means re-auditing every declared handler and every gate built on it. Adding
   values is cheap; redefining `"write-stage"` later is not. **rev 2 replaces rev 1's third reason**
   (which was about narrowing an agent allowlist that no longer exists).

**What is NOT one-way, so the door is not overstated:** **D4 is fully reversible** — it is which tools a
server serves, so re-including them costs one list edit plus whatever gate exists by then, and D4 now
states the exit condition explicitly. **D9's encoding is two-way**: the `x-mutation-scope` key name and
the `"unclassified"` default are a regenerated artifact's contents, changeable in one regeneration.
**The classification itself — D1's four classes and D2's per-handler assignment — is the one-way part.**

---

## Consequences

- **Brief 46 criterion 7 becomes enforceable at the tool level**, via
  `primlib.set_shot_instance_transform` (W-shot) and the `Sdf.Layer.ExportToString()` byte-compare test
  (doc 47 §8/T4 — **mtime is unacceptable, a no-op `Save()` bumps it**). **Until that handler lands the
  criterion is violable by a shipped tool**: `primlib.set_prim_transform` in Set Design writes to
  master.
- **Two reclassifications land on shipped handlers.** `primlib.add_asset` and
  `stagelib.apply_blockout_sweep` move from doc 41's MUTATING to **W-stage**. Neither changes behaviour;
  both change what the table says about them, which is the point.
- **Two shipped handlers are recorded as `UNCLASSIFIABLE`.** That is an honest finding, not a
  deliverable — converging `primlib.set_prim_transform` onto a classifiable shape is a follow-up ticket
  with its own blast radius (doc 43 §0/C2 establishes its current edit-target behaviour is **intended**
  and must not be "fixed" without a ruling). Recording it stops the next reader assuming the table is
  complete.
- **The gate for this feature is one tool.** `assetlib.publish_assembly` is the single W-asset call that
  overwrites live geometry, so regeneration needs no separate handler — which also removes the
  temptation to build one whose class depends on whether its target already exists. Its
  `overwrite_token` (doc 47 §6.4, blocked on OD-9 / brief D11) is a **report-was-generated guard, not
  consent**, and doc 47 §2 says so explicitly rather than letting the two-phase shape imply a gate that
  is not there — the same honesty doc 43 §2 applied to `plan_token`.
- **A skill can still name a tool nothing serves**, and the failure is an unknown-tool call rather than a
  refusal. D6 and D7 are the mitigation; nothing structural prevents it.
- **`theatre_tools.json` needs regenerating** once the new handlers land, and doc 41's appendix needs the
  amendment (doc 47 W17). **rev 2 simplifies rev 1's count:** a new handler is callable once it appears
  in `theatre_tools.json` **and** the server serves it — **two** conditions, not rev 1's three (the
  `.pyi` and the per-agent allowlist both drop out). `theatre_api.pyi` still wants regenerating, as an
  IDE stub.
- **The recommended follow-up is the rejected option, in its modern form:** have the MCP server emit
  `_meta: {"anthropic/requiresUserInteraction": true}` for every `x-mutation-scope: "write-asset"` tool.
  That turns this table from advisory into enforced **for clients that honour the flag**, survives
  `bypassPermissions`, and is **D4's exit condition (c)** — the thing that lets D4 be reversed with
  benefit rather than with risk. It does **not** cover a client that ignores MCP metadata, which is why
  doc 41's server-side confirmation is still the durable answer and not a redundant second gate.
  **pass 3 additions, from the documented behaviour.** (i) The value must be the **JSON boolean** `true`
  — *"any other value is ignored"* — so a string `"true"` is silently inert, which is a defect that
  looks like a working gate. Assert the type, not just the presence. (ii) The flag is **unbatchable by
  construction**: no "don't ask again" is offered, so *n* calls produce *n* prompts. It can therefore
  only be set on tools called **once per assembly**, never on the per-part loop
  (`primlib.add_assembly_part`), which is why doc 47 §9.4 keeps that one on a standing allow instead.
  (iii) Consequently the flag is **not** a general substitute for the classification — it is a per-tool
  affordance whose applicability is itself a function of call frequency.
- **rev 2's new consequence: the interim shim is now a load-bearing implementer of this ADR.** Whatever
  serves these tools decides which are served (D4), whether `requiresUserInteraction` is set (D4's exit),
  and what the tool names are (ADR 50). A shim written as "just plumbing" will implement none of it. Doc
  47 §12/W19 states the shim's scope with that in mind, and doc 47 OD-12 records that the shim-versus-
  doc-41-server question is doc 41's to answer.

---

## Ratification checklist

1. Accept the **four-way classification keyed to write target** — R / W-shot / W-stage / W-asset — as an
   amendment to doc 41's read-only/mutating appendix, including the reasoning that a write target is a
   checkable fact and an intent label is not.
2. Accept the **reclassification of `primlib.add_asset` and `stagelib.apply_blockout_sweep` to W-stage**,
   and that W-stage is **ungated in v1** because it is the existing workhorse.
3. Accept **`UNCLASSIFIABLE` as a real row**, and that `primlib.set_prim_transform` and
   `primlib.set_prim_transform_on_layer` occupy it — neither is fixed by this feature, and
   `set_prim_transform_on_layer` is excluded from every agent allowlist.
4. Accept **D4 as re-argued in pass 3**, noting that **both earlier grounds are withdrawn** (rev 1's "no
   seat exists" and rev 2's "the available gate is per-client and defeated by `bypassPermissions`" — the
   latter withdrawn because the confirmation flag is set by *our* server and survives every permission
   mode). Concretely: **`assetlib.publish_assembly` and `assetlib.author_kit_item` are not served to a
   model in v1** on the two F1-independent grounds — **nothing is correctly labelled yet** (this ADR is
   unratified, D9 unbuilt, so the flag could only be driven from a hand-maintained literal in a
   disposable shim) and **a guaranteed prompt is consent, not recovery** (undo-less `v000` overwrite,
   prompt payload not evaluable while D11/doc 47 OD-9 is unruled, `author_kit_item` dirtying git-tracked
   engine content). **Exit condition shortens to two steps:** ratify this ADR, emit `x-mutation-scope`.
4a. Accept or reject **pass 3's one reversal**: `assetlib.flatten_assembly` **is** served — with
   `_meta["anthropic/requiresUserInteraction"]: true` and no permission rule — once ADR 48 rules a
   draft/crate tree separable from published assets and D9 lands. Grounds: it writes only a
   model-authored draft's crate, i.e. the same discardable-draft category doc 47 §9.4 already grants a
   standing `allow`, so rev 2's blanket cut was an inconsistency rather than a policy; and the flag is
   **stricter** than that standing allow. **Reject this and the blanket cut returns — but then §9.4's
   standing allow on `create_assembly_draft` / `add_assembly_part` needs re-justifying too**, because
   the three tools are in one category.
5. Accept **D9**: the classification is encoded as `x-mutation-scope` in `theatre_tools.json`, emitted
   from a **per-handler declaration** because nothing is statically inferable, with a `"unclassified"`
   default so the 88-tool backfill can be gradual and **T13** asserting the classified subset is
   complete. *(NEW in rev 2.)*
6. Accept **D6a**: **no Theatre skill may list a W-asset or `UNCLASSIFIABLE` tool in `allowed-tools`** —
   that frontmatter key pre-approves tools and would silently disable the only gate that exists.
   *(NEW in rev 2.)*
7. Accept **D5**: every W-asset handler lives in `assetlib`. **rev 2: the second half of rev 1's item —
   replacing `dunia.json`'s `stagelib.*` wildcard — is CANCELLED**, along with doc 47's W14, because the
   allowlist is in the deprecated tree.
8. **Note two rev 1 items that are now MOOT rather than open** (they are marked moot in the Alternatives
   table with their reasons, not deleted): granting the publish trio to `jeeves`, and giving `dunia`
   `can_ask_user = true`. Both were decisions about the deprecated AgentHost. **No ruling is needed on
   either** — this item exists so their disappearance from the checklist is visible rather than silent.

**Until items 1-4 are ratified, doc 47's W17 must not be dispatched** — it regenerates the artifact a
model's tool surface is built from, and doing that against an unratified classification is how a contract
change becomes a quiet fix folded into a feature. **W21** (emitting `x-mutation-scope`) is blocked on
items 1, 2 and 5 for the same reason.
