# ADR 50 — The MCP tool-name spelling is the transport contract

**Status:** **PROPOSED — awaiting lead ratification.** A **genuine one-way door**: the tool-name string
is simultaneously what skills reference, what permission rules key on, what `theatre_tools.json`
publishes, and what doc 41's future C++ server must reproduce for criterion 8. Changing it later breaks
all four at once, silently, one tool at a time.
**Blocked on a probe (doc 47 §12/W22), which is XS and should run first. pass 3 RE-SCOPED that probe:**
the dot's legality is now documentation-verified, so what remains unprobed is whether the dotted name
**matches** in an `allow` rule, a **`deny`** rule and a hook matcher **in the deployment mode we ship**.
Companion to architecture doc `47-architecture-set-design-previz-agent-skills.md` (rev 2); related to
ADR **49** (which classifies the tools this ADR names) and to doc `41-brief-theatre-mcp-cpp-server.md`
(whose server must honour whatever is ruled here).
**Context version:** UE 5.8, `theatre_py` at `C:\dev\python\theatre_py` (**ground truth**),
`TheatreAgentBridge` at `...\Source\TheatreAgentBridge` (**the shipped transport**), Claude Code MCP and
Agent Skills documentation as fetched 2026-09-10.
**Revision:** **rev 2 (pass 3), 2026-09-10.** Refined with documentation-verified facts from
`https://code.claude.com/docs/en/mcp`: the dot is **legal** in a tool name, plugin bundling **mangles**
it, the probe is re-scoped accordingly, and a fifth consumer (`SKILL.md` frontmatter tool pools) is
added. **Provenance: documentation, not a lead ruling.** No brief-46 PROPOSED item is resolved. rev 1
was written the same day and its dotted-name HYPOTHESIS is superseded by evidence, not by confidence.

**One-line summary:** with the AgentHost deprecated, nothing on this machine maps a `theatre_py` handler
to a model-facing tool name. Whatever does that next — the interim shim, or doc 41's C++ server — is
**choosing a public identifier**, and it will be choosing it while thinking it is writing plumbing.

> **Provenance.** This ADR exists because of a lead ruling on 2026-09-10 that deprecated the entire
> `Tools\AgentHost\` tree including its Python stdio MCP server; the three verbatim quotes are in doc
> 47's RULING banner. **No other lead ruling is recorded here, and no verbatim quote is attributed to
> the lead anywhere in this document.** Every brief-46 PROPOSED item remains open; nothing here resolves
> one. All recommendations below are **the architect's**.

---

## Context

### The mapping existed, and it died with the host

The deprecated `theatre_mcp\server.py:4-6,115-163` loaded
`Content\Python\scripts\theatre_tools.json` (88 tools; entries `{name, description, parameters, x-lib}`)
and **qualified each tool as `f"{lib}.{name}"`** — so `get_prim_bounds` in `querylib` became
`querylib.get_prim_bounds`. `agents\tools.py:27,50-57` reused the same loader.

That is the only implementation of this mapping that has ever existed in this project, and **ruling 3
deprecates it explicitly.** So the next thing to serve these tools re-decides the question from scratch,
with no surviving reference implementation — and the natural assumption is that a name is an
implementation detail.

### Five consumers key on the string (four in rev 2), and only one of them is obvious

| Consumer | How it uses the name | What breaks on a rename |
|---|---|---|
| **`SKILL.md` files** | doc 47 N15: every tool reference is a backticked qualified `lib.cmd` | the model calls a tool that does not exist. Fails per-tool, at call time, after the skill has already committed to a plan |
| **Permission rules** | `mcp__<server-name>__<tool-name>` (`mcp__plugin_<plugin>_<server>__<tool>` for plugin-bundled servers), per the MCP documentation | **a rule silently stops matching.** An `allow` rule stops helping — noisy but safe. **A `deny` rule stops protecting — silent and not safe** |
| **`theatre_tools.json`** | the generated tool surface; `{name, x-lib}` are the raw material the qualified name is built from | the published surface and the served surface diverge with no diff to show it |
| **Doc 41's C++ server** | must expose the same names for re-scoped criterion 8 to hold | criterion 8 fails without a symptom — every skill is "correct" and nothing works |
| **`SKILL.md` frontmatter tool pools** — **FIFTH CONSUMER, added in pass 3** | doc 47 §9.4/4 specifies `allowed-tools` / `disallowed-tools` per skill. Unlike prose references these are **machine-read and keyed on the client-side identifier** (`mcp__theatre__<lib>.<cmd>`), so they are **transport-coupled where the prose bodies are not** | the pool matches nothing. Under a restrictive reading the skill loses its tools; under a permissive one it loses a pre-approval it believes it has. **Either way the frontmatter still reads correct.** This is also the one part of a `SKILL.md` that re-scoped criterion 8 does *not* cover |

The second row is the one this ADR is really about. A tool name that looks like a label turns out to be
**half of a security identifier**, because it is what a `deny` rule matches on. **The fifth row is
pass 3's addition and it sharpens D2:** keeping prose in `lib.cmd` protects four consumers and not the
fifth, so the frontmatter blocks are the one place a spelling change must be swept by hand.

### The dot, which is the immediate problem

`theatre_py`'s natural qualified name contains a dot: `querylib.get_prim_bounds`. It is not decorative —
per the plugin's CLAUDE.md, `theatre_dispatch` accepts both a bare stem and the `lib.cmd` form, raises on
a bare stem that exists in two libs, and the `lib.cmd` string is exactly the `{"cmd"}` value
`POST /exec` forwards verbatim. So the dotted name is the **wire value**, and a skill writing
`` `querylib.get_prim_bounds` `` is writing the thing that actually travels.

### THE DOT IS LEGAL — documentation-verified, pass 3

**Superseding rev 2's hypothesis.** rev 2 recorded: *"Whether a dot survives as an MCP tool name… is NOT
VERIFIED. This is a HYPOTHESIS… the documentation's examples are all underscore-cased, which is
suggestive of a convention and is not a statement that dots are rejected."* That reasoning was correct
and its conclusion is now **superseded by direct evidence**, not by confidence.

**Documentation-verified 2026-09-10, source `https://code.claude.com/docs/en/mcp`.** Verbatim: *"Top-level
property names must be 1 to 64 characters long and use only ASCII letters and digits, `_`, `.`, and
`-`"*. **A dot is inside the documented character set.** So D1's `querylib.get_prim_bounds` is a legal
tool name, and rev 2's caution about underscore-only examples is resolved in D1's favour: **D1 now
stands on documented permission rather than on the absence of a prohibition.** The 64-character bound is
also worth noting and is not a risk here — the longest name in the design,
`querylib.report_asset_back_references` (37), has ample headroom.

### But plugin bundling mangles it, and that is the residual risk

Verbatim, same source: *"Tools from a plugin-bundled MCP server include both the plugin name and the
server key in their callable name. The full form is
`mcp__plugin_<plugin-name>_<server-name>__<tool-name>`, where any character outside `A-Z`, `a-z`, `0-9`,
`_`, and `-` is replaced with `_`."* **A dot is outside that set.** So in the plugin-bundled deployment
mode — and **only** in that mode — `querylib.get_prim_bounds` is silently renamed to
`querylib_get_prim_bounds`, and every rule, matcher and reference written against the dotted form stops
matching without an error.

**The documentation carries a warning of exactly this class in the same family**, which is the reason to
take it seriously rather than treat it as a corner case: *"A hook matcher written against the bare server
key, such as `mcp__database-tools__.*`, never fires for a plugin-bundled server."* Same failure shape,
same silence, documented by the platform itself.

**Theatre does not ship a plugin-bundled server** (doc 47 R3/OD-14: the recommendation is a project-scoped
`.mcp.json`), so this is a **standing trigger rather than a present defect** — see the Consequences.

### Probe W22, RE-SCOPED

**The old question is answered; the probe is not thereby unnecessary — its subject changes.** It is no
longer *"does a dot survive at all"* (documented: yes) but ***"does the dotted name survive in the
deployment mode we ship, and does it match there in a permission rule and a hook matcher?"***

**Probe (doc 47 §12/W22, XS).** Register one tool named `querylib.get_prim_bounds` through the shim as a
**project-scoped `.mcp.json`** server — the shipping mode, not a convenient one — then:

1. confirm it appears in `/mcp`;
2. call it;
3. add `mcp__theatre__querylib.get_prim_bounds` to `permissions.allow` and confirm the prompt stops;
4. repeat (3) with a **`deny`** rule and confirm the call is refused;
5. write a **hook matcher** against `mcp__theatre__querylib\.get_prim_bounds` (and against a pattern form
   such as `mcp__theatre__querylib\..*`) and confirm it fires.

**Step (4) is still the one that matters** — an allow rule that fails to match is visible immediately as
a prompt; a deny rule that fails to match is invisible until something is overwritten. **Step (5) is new
in pass 3**, added because the documentation's own silent-mismatch example is a hook matcher, and because
the dot is a regex metacharacter in matcher position — whether a matcher needs `\.` is a distinct
question from whether a rule needs it, and neither is settled by reading.

**Do NOT probe the plugin-bundled form.** It is not the shipping mode and F2's mangling rule already
states the answer; probing it would spend the session confirming documentation instead of testing the
configuration we ship. **HYPOTHESIS, unprobed, and labelled: everything in steps 3-5.** Only the
character-set legality is verified.

### Why this is worth an ADR rather than a two-way note

The shim itself is **disposable** — doc 47 R2 recommends building it precisely because it is throwaway.
**Its tool names are not disposable.** By the time doc 41's server replaces the shim there will be five
`SKILL.md` files, a `permissions.allow` block, and a set of habits all keyed on whatever the shim chose.
That is the asymmetry this ADR exists to name: *a throwaway component can establish a permanent
contract*, and the moment to decide it is before five files are written against it (doc 47 W22 is
sequenced before W13 for exactly this reason).

---

## Decision

**D1 — The model-facing tool name is the fully qualified `lib.cmd`, matching the `{"cmd"}` value
`theatre_dispatch` accepts.** Recommended spelling: `querylib.get_prim_bounds`, `primlib.add_asset`,
`stagelib.create_assembly_draft`.

**Reasons, in strength order.** (a) **One spelling, not two.** The name a skill writes, the name in
`theatre_tools.json` (as `f"{x-lib}.{name}"`), and the string on the wire are the same characters, so
there is no translation table to drift. (b) It is the spelling the deprecated server already used
(`theatre_mcp\server.py:115-163`), so any surviving habit or note is already correct. (c) Bare stems are
a **latent ambiguity by CLAUDE.md's own account** — the dispatcher raises when a stem exists in two libs
— so an unqualified surface is a name collision waiting for the 89th handler. (d) It makes doc 47 §8/T6's
name-parity test exact: extract backticked `lib.cmd` tokens, compare against `f"{x-lib}.{name}"`.

**(e) pass 3: the dot is documented-legal**, so D1's reason list no longer rests on the absence of a
prohibition. Reasons (a)-(d) were already independent of the dot question; this removes the one soft spot
under them.

**D2 — D1 is CONDITIONAL on the W22 probe, and pass 3 NARROWS the condition.** The probe can no longer
show that "dots are rejected" — R6/F2 documents them as legal (*"only ASCII letters and digits, `_`, `.`,
and `-`"*). The surviving conditions are the operational ones: the dotted name failing to **match** in a
permission `allow`/`deny` rule or in a hook matcher, in the project-scoped `.mcp.json` mode we ship. If
any of those fails, then:

- the MCP tool name becomes `querylib__get_prim_bounds` (double underscore, mirroring MCP's own
  `mcp__server__tool` separator so the composed rule reads consistently);
- **the transformation lives in one function in the server, applied in both directions, with a
  round-trip assertion** — never open-coded at call sites;
- **`SKILL.md` files keep writing `lib.cmd`.** Skills describe intent in the project's vocabulary; the
  server maps it. This preserves re-scoped criterion 8: a skill written today survives a server that
  spells names differently, because the skill never spelled the MCP name.
- T6 is then testing the *skill-facing* vocabulary against `theatre_tools.json`, which is still the right
  thing to test.

*Rejected alternative to D2: change the skills to the underscore form.* It couples five prose files to
one server's escaping rule, and it is the change that would have to be repeated the next time a transport
has a different constraint.

**D3 — The MCP server name is `theatre`, one server, flat.** So rules read
`mcp__theatre__querylib.get_prim_bounds`. **No per-lib servers** (`theatre-query`, `theatre-prim`, …):
splitting would put the library into the *server* field, which reads as tidier and costs the property
D1 buys — the tool name would no longer be the wire value, and the lib would appear in two places that
can disagree. *Two-way in principle; one-way in practice once rules are written against it, because the
server name is half of every permission rule.*

**D4 — `theatre_tools.json` remains the single generated source of the tool surface, and both the shim
and doc 41's server read it.** Two servers building their surfaces independently is how the published
surface and the served surface diverge with no diff. This is also what makes doc 47 §8/T6 meaningful:
the test compares skills against the generated file, which is only a proxy for the served surface if the
served surface is built from it.

**D5 — No tool is renamed to "improve" it. Ever.** A rename is a permission-rule break and a skill break,
both silent. If a handler's name is wrong, the correct move is a new handler and a deprecation of the old
name, not an edit. **This is the one-way half of this ADR**, and it applies from the first served tool.

---

## Alternatives considered

| Option | Verdict |
|---|---|
| **Bare stems (`get_prim_bounds`)** | **Rejected.** Shorter and reads well, and it is what `coordinate_safety.md:13,20-21` did. But CLAUDE.md states the dispatcher **raises** on a bare stem present in two libs, so the surface has a name collision built into it — and the failure arrives when someone adds an innocuous handler to a second lib, not when the ambiguous name is introduced. A tool surface should not have a growth condition |
| **Underscore form everywhere, including in skills (`querylib__get_prim_bounds`)** | **Rejected as the default, retained as D2's fallback for the MCP layer only.** It is unambiguous and certainly safe in a rule. The objection is that it puts a transport escaping rule into five prose files, which forfeits exactly the transport-invariance re-scoped criterion 8 asks for |
| **One MCP server per lib** | **Rejected (D3).** It makes rules read pleasantly (`mcp__theatre-query__.*`) and it makes the read/write split *look* like it is in the topology. It is not — `querylib` is read-only by convention only (ADR 49 D8), so the tidy appearance would be misleading, and the lib would live in two fields that can disagree |
| **Name tools by ADR 49 class (`read__get_prim_bounds`, `write_asset__publish_assembly`)** | **Rejected, and it is the tempting one, because it would make the gate legible in the name.** Two decisive objections. It **encodes a classification into an identifier that D5 forbids renaming** — so the day a handler's class is corrected, the name is either wrong or the rename breaks every rule. And it **duplicates `x-mutation-scope`** (ADR 49 D9), which is the right home: a field can be corrected in one regeneration, a name cannot |
| **Let the shim choose and decide properly later** | **Rejected, and this is the option that would happen by default.** The shim is disposable; its names are not. Five `SKILL.md` files, a permission block and a set of habits will exist before doc 41's server does. Doc 47 sequences W22 before W13 specifically to prevent this |

---

## Why one-way

1. **A tool name is half of a security identifier.** Permission rules key on
   `mcp__<server>__<tool>`. A rename does not error — it makes rules stop matching. An `allow` rule that
   stops matching is noisy and safe; **a `deny` rule that stops matching is silent and not safe**, and
   ADR 49 D4's exit condition contemplates deny rules on the W-asset tools.
2. **It is what every skill reference is written against.** doc 47 N15 makes every tool reference a
   backticked `lib.cmd`. A rename breaks them one tool at a time, at call time, after the model has
   committed to a plan — the failure shape doc 47 §14 already carries a trigger for.
3. **Re-scoped criterion 8 is literally a statement about these names.** "The same `SKILL.md` survives
   the swap to doc 41's native C++ server with no edits" is true **iff** the names match. The names are
   therefore the interface between two documents' architectures, and interfaces between documents are the
   things nobody owns unless someone writes them down.

**What is NOT one-way, so the door is not overstated.** The **shim** is fully disposable (doc 47 R2) and
nothing here argues otherwise. **D2's transformation function** is two-way if it stays in one place with
a round-trip assertion. **`x-mutation-scope`'s key name and values** are ADR 49's business and are
two-way there. And **adding** a tool is always cheap — it is renaming and removing that are not.

---

## Consequences

- **The W22 probe becomes a gate on writing the five skill files** (doc 47 W13). It is XS. Running it out
  of order means either five files written against a spelling that does not work, or a translation layer
  introduced after the fact — which is D2's fallback arriving by accident instead of by decision.
- **`theatre_tools.json` gains a second role.** It was an OpenAI-style function-calling spec for the dead
  host's `bind_tools()`; under D4 it is the source of truth for a served MCP surface. Its generator
  (`scripts\tools\gen_theatre_api.py`) therefore matters more than its origins suggest, and it is the
  same generator ADR 49 D9 extends with `x-mutation-scope`. **Two features now depend on one script that
  nothing tests.**
- **Doc 41 inherits a constraint it did not choose.** Its C++ server must expose `lib.cmd` names (or D2's
  fallback) and read `theatre_tools.json`. That is a real imposition from this document onto that one, and
  it is stated here rather than assumed. **Doc 47 OD-12 records that the reverse question — what doc 41's
  server's relationship to `TheatreAgentBridge` is — belongs to doc 41 and is not answered here.**
- **A deprecation path is now required and does not exist.** D5 forbids renames, so the only correct way
  to fix a bad name is add-new-and-deprecate-old. Nothing in `theatre_py`, `theatre_tools.json` or
  `gen_theatre_api.py` has any notion of a deprecated handler today. **This is an unmet need, named
  rather than solved** — the first time it is wanted will be the first time anyone notices.
- **The interim shim is not "just plumbing."** It decides which tools are served (ADR 49 D4), whether
  `anthropic/requiresUserInteraction` is set (ADR 49 D4's exit condition), and the names (this ADR).
  A shim scoped as plumbing implements none of the three.

### STANDING TRIGGER — NEW IN pass 3 (documentation-verified 2026-09-10, source `https://code.claude.com/docs/en/mcp`)

> **If Theatre's MCP server is ever repackaged as a plugin-bundled server, every dotted tool name,
> permission rule, hook matcher and skill reference must be re-verified before that packaging ships.**
>
> **Mechanism, not a worry.** The plugin-bundled callable name is
> `mcp__plugin_<plugin-name>_<server-name>__<tool-name>`, and *"any character outside `A-Z`, `a-z`,
> `0-9`, `_`, and `-` is replaced with `_`."* A dot is outside that set, so `querylib.get_prim_bounds`
> becomes `querylib_get_prim_bounds` **and nothing errors**. Concretely, all four consumers in the
> Context table break at once, silently: every `mcp__theatre__<lib>.<cmd>` `allow` rule stops helping,
> every **`deny`** rule stops protecting, every hook matcher stops firing (the documentation's own
> example of this: *"A hook matcher written against the bare server key, such as
> `mcp__database-tools__.*`, never fires for a plugin-bundled server"*), and doc 47 §9.4/4's frontmatter
> tool pools — which are keyed on the client-side identifier, unlike prose references — stop matching.
>
> **Checklist for that day:** re-derive every identifier from the mangled form; grep `permissions.allow`
> / `permissions.deny`, `hooks.json`, and every `allowed-tools` / `disallowed-tools` block; re-run W22's
> steps 3-5 against the bundled form; and decide explicitly whether to adopt D2's `lib__cmd` fallback at
> that point rather than maintaining two spellings. **`SKILL.md` prose bodies are the only consumer that
> survives untouched**, because D2 keeps them writing `lib.cmd` regardless — which is that decision
> earning its keep.
>
> **This is a trigger, not a defect.** Theatre ships a project-scoped `.mcp.json` server (doc 47
> R3/OD-14), where the mangling rule does not apply.

---

## Ratification checklist

1. Accept **D1**: the model-facing tool name is the fully qualified `lib.cmd`, identical to the `{"cmd"}`
   value `theatre_dispatch` accepts and to `f"{x-lib}.{name}"` in `theatre_tools.json`.
2. Accept **D2 as narrowed in pass 3**: the dot is **documented-legal** (R6/F2), so D1 is conditional
   only on the *operational* half of the W22 probe — matching in an `allow` rule, a **`deny`** rule, and
   a hook matcher, in the project-scoped `.mcp.json` mode. If any of those fails the MCP layer falls back
   to `lib__cmd` **with the transformation in one function with a round-trip assertion**, and **`SKILL.md`
   prose keeps writing `lib.cmd` regardless.**
2a. Note the **new standing trigger** (Consequences): plugin bundling replaces any character outside
   `A-Z a-z 0-9 _ -`, so repackaging as a plugin-bundled server silently renames every dotted tool and
   breaks every rule, matcher, frontmatter tool pool and hook keyed on it at once. Direct whether that
   packaging mode is ruled out, or accepted with the re-verification checklist as a precondition.
3. Accept **D3**: one MCP server named `theatre`, flat, so rules read
   `mcp__theatre__<lib>.<cmd>`.
4. Accept **D4**: `theatre_tools.json` is the single generated source of the served surface, read by both
   the interim shim and doc 41's server.
5. Accept **D5**: **no tool is ever renamed.** Corrections are add-new-plus-deprecate-old, and note that
   **the deprecation mechanism does not exist yet** and is an accepted unmet need rather than a hidden
   assumption.
6. Note that this ADR **imposes a constraint on doc 41** (items 1-4) and direct whether that is accepted
   there or renegotiated.

**Until items 1-3 are ratified, doc 47's W13 should not be dispatched** — it writes five prose files full
of tool names, and writing them against an unruled spelling is how a throwaway component's incidental
choice becomes a permanent contract.
