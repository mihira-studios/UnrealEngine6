# Triage — doc 47 §0 corrections C1–C19, checked against source

**What this is.** A verdict on each of the nineteen "corrections to brief 46" that
`.crew/design/47-architecture-set-design-previz-agent-skills.md` §0 asserts (doc 47 lines 271–720),
checked against the code and content as it exists on disk. Doc 47 itself is **not** edited by this
pass; this is a separate artifact.

**Date:** 2026-09-12.

**Attribution — read this before citing anything below.** Every verdict here is **the orchestrated
run's finding, not a lead ruling.** Nothing in this file closes a gate, ratifies an ADR, or speaks
for the lead. Where a lead ruling *is* invoked it is quoted verbatim from
`.crew/DECISION-SHEET-47-open-decisions.md` **with its line number**, and nowhere else. Every verdict
cites `file:LINE` for source opened on 2026-09-12. Nothing is cited from memory. Where a claim could
not be checked, the verdict says so rather than guessing.

**Scope, stated honestly.** This pass triages **§0 only** — doc 47's nineteen C-items. Doc 47 is 3020
lines; the other ~2570 were not audited, except where a §0 item pointed into them. The closing
section lists what turned up outside §0 incidentally, which is not the same as a review of it.

---

## Tally

| Verdict | Count | C-numbers |
|---|---|---|
| **STANDS** | **15** | C1, C2, C3, C4, C5, C6, C7, C8, C9, C12, C13, C14, C15, C17, C18 |
| **SUPERSEDED** | **4** | C10, C11, C16, C19 |
| **FALSE** | **0** | — |
| **UNVERIFIED** | **0** | — |

**The §0 list is well-formed.** It contains exactly nineteen items, numbered C1–C19 with no gaps and
no duplicates, each with a truth-evaluable claim. The `MECHANISM` / `HYPOTHESIS` labels are used
honestly — the one item labelled HYPOTHESIS (C14) really was unverified when written, and it named a
probe that has since been run. No item had to be skipped for vagueness. Pushback on the framing of
the four superseded items is recorded per item.

**Discrepancy against `00-INDEX.md` — reported, not reconciled.** `00-INDEX.md:475` states *"the lead
reports that AT LEAST 11 of its claims have been DISPROVEN."* Against §0 this pass finds **zero
disproven** and four superseded. The verdicts below were not bent to reach eleven. Two readings are
available and this pass cannot choose between them from disk: (a) the eleven live in the other ~2570
lines of doc 47, which §0-only triage does not cover — §5's seventeen open decisions and §9's skill
drafts are the obvious candidates, and several are demonstrably overtaken (see the closing section);
or (b) the count refers to something narrower than §0's corrections. **This needs the lead**, because
if the eleven are §0 items then this pass and the lead disagree about specific source reads, and that
is worth resolving before anyone trusts either.

---

## C1 — The doc-43 blockout substrate is already built and tested; doc 47 modifies shipped code, not greenfield

**VERDICT: STANDS** (substantively), with **four stale line numbers** that must not be re-cited.

**Evidence.** All ten modules exist with the claimed signatures:
`C:/dev/python/theatre_py/python/querylib/list_blockout_tags.py:61`,
`querylib/plan_blockout_sweep.py:128`, `stagelib/apply_blockout_sweep.py:61`,
`stagelib/unbind_skel_topology_from_master.py:119`, `assetlib/ensure_dprim.py:82`,
`primlib/set_prim_transform_on_layer.py:8`, `primlib/_payload_authoring.py:82,106,218,265`
(`read_authored_payloads`, `assert_payload_ref`, `author_payload_checked`,
`replace_payload_checked`), `primlib/_skel_authoring.py:14,60`, `primlib/_xform_authoring.py:57`
(`apply_trs_on_layer`), `utils/extent_utils.py:25` (`read_asset_extent_ue_cm`).

The claim is now **more** true than when written. The entire previz chain has since shipped too:
`stagelib/create_assembly_draft.py`, `primlib/add_assembly_part.py`, `primlib/place_assembly_draft.py`,
`stagelib/flatten_assembly.py`, `stagelib/_assembly_strip.py`, `stagelib/_wrapper_layers.py`,
`assetlib/publish_assembly.py`, `assetlib/author_kit_item.py`, `primlib/set_shot_instance_transform.py`,
`querylib/report_asset_back_references.py` — all present on disk.

**Stale cites in doc 47's table:** `list_blockout_tags` is at `:61` not `:19`; `plan_blockout_sweep`
at `:128` not `:111`; `apply_blockout_sweep` at `:61` not `:60`; `_skel_authoring` at `:14,60` not
`:15,61`. The files were edited after doc 47 was written.

**Consequence.** Trust the claim; re-resolve the line numbers before quoting them anywhere.

---

## C2 — "My skill loader ships what I wrote" is an assumption; the old loader silently discarded prose

**VERDICT: STANDS.** The historical mechanism verifies exactly, and the DEMOTED framing is correct.

**Evidence.** `Tools/AgentHost/agents/skill_memory.py:34-38` is `_H2_TO_TYPE` = `{"rules",
"knowledge", "operations"}`; `:45` `def _parse_skill_md`; `:48` `re.split(r"^## (.+)$", text,
flags=re.MULTILINE)`; `:55-57` `section_type = _H2_TO_TYPE.get(h2_key)` / `if section_type is None:
continue`. `Tools/AgentHost/ARCHITECTURE.md:656` — *"Only `## Rules`, `## Knowledge`, and `##
Operations` are encoded"* — and `:659` — *"Paragraph prose outside bullets/numbered steps is
ignored."* Both quoted verbatim and correctly. `Tools/AgentHost/agents/skills/` holds exactly **13**
`.md` files, matching "thirteen shipped skill files".

**Note:** the tree is deprecated but **still on disk** — the citations are live and re-checkable, and
`DECISION-SHEET-47-open-decisions.md:366-367` records that deleting it is now unblocked.

**Consequence.** Trust it, including the standing rule. The demotion to a design lesson is the right
call: the parser is dead, the lesson is not.

---

## C3 — Skill loading is directory placement, but "everything a skill needs sits beside it" is false

**VERDICT: STANDS.** Both halves verify, including the counter-example.

**Evidence.** The dead registry: `Tools/AgentHost/agents/registry.py:44-53` is a literal
`_AGENT_SKILLS: dict[str, list[str]]` mapping eight agent names to skill-name lists — exactly the
range cited. The live counter-example: `C:/claude-agents/skills/pushback-core/SKILL.md:38-39`
references `config/tiers/hard.md` and `config/tiers/soft.md`, and that skill directory contains
**only** `SKILL.md` — no `config/` subtree. The referenced content is injected from outside the skill.

**Consequence.** Trust it. The placement decision it recommends has since been acted on:
`Engine/Plugins/Theatre/.claude/skills/` now holds the five directories (`assembly-publish`,
`blockout-assembly`, `kit-ceiling`, `previz-scale`, `previz-verification`).

---

## C4 — The D10 HITL seat was structurally absent in the old host; it is unbuilt, not impossible

**VERDICT: STANDS.** Every line citation is exact.

**Evidence.** `Tools/AgentHost/agents/allowlists/jeeves.json:11` `"can_ask_user": true`; and `false`
at `dunia.json:20`, `niepce.json:30`, `ollie.json:27`, `lumiere.json:14`, `marco.json:19`,
`metatron.json:11`, `mr_data.json:11` — all seven, all at the cited lines. `jeeves.json:10` is
`"allow": []`. `Tools/AgentHost/agents/jeeves.py:161,214` define and bind `_ASK_USER_TOOL`, and a
recursive grep over `agents/**/*.py` returns those two hits and nothing else — "no other agent module
referenced it" is correct. `registry.py:159` logs *"jeeves → dunia → [niepce, ollie, lumiere]"*.

**Consequence.** Trust the historical finding. The relocation half ("the seat now lives in doc 41's
server-side confirmation, which doc 41 records as unbuilt") is a claim about doc 41 and was not
re-checked here; see C5 for the part of the seat that is now real and shipped.

---

## C5 — The read/write classification had no enforcer; the enforcement it has is per-client (as corrected in pass 3)

**VERDICT: STANDS**, including the pass-3 correction, which verifies against the official
documentation.

**Evidence, prose-only half.** Every citation is exact: `Tools/AgentHost/agents/dunia.py:91` (*"A
read-only USD query…"*), `marco.py:2,31`, `mr_data.py:2,31`, `agents/skills/asset_catalog.md:15`
(*"Marco is the read-only catalog navigator…"*), `skills/routing.md:7,14,15`,
`system_prompts/jeeves.md:25` (*"…or confirming a destructive operation."*). `agents/executor.py:83-84`
is allowlist membership by `fnmatch.fnmatchcase` and `:92-111` `validate()` checks membership and
intent-required tools only — there is no destructive→`ask_user` check anywhere in it.

**Evidence, pass-3 correction.** The `_meta["anthropic/requiresUserInteraction"]` row is real.
Fetched 2026-09-12 from `https://code.claude.com/docs/en/mcp`: *"you can mark a tool as requiring
explicit approval on every call by setting `_meta["anthropic/requiresUserInteraction"]` to `true` in
the tool's `tools/list` response entry… Claude Code shows that tool's permission prompt on every
call, even in `acceptEdits`, `auto`, and `bypassPermissions` permission modes, and doesn't offer a
'don't ask again' option for it. Allow rules that match the tool don't skip the prompt either."*
Doc 47's table is accurate. One fact it omits, and it is favourable: the docs add that *"In `dontAsk`
mode, which never prompts, Claude Code denies the call instead"* — the flag fails closed.

**Consequence.** Trust it. This is the strongest-sourced item in §0.

---

## C6 — Two shipped tools are class-ambiguous, so a name-keyed gate cannot classify them

**VERDICT: STANDS**, and it has since been independently re-confirmed by a second party.

**Evidence.** `C:/dev/python/theatre_py/python/primlib/set_prim_transform.py:1` — *"Author
translate/rotate/scale xform ops on a prim in the stage's edit target"* — `:27-28` *"Writes into the
stage's CURRENT edit target"*, `:61` `edit_layer = stage.GetEditTarget().GetLayer()`. Blast radius is
editor state, not an argument. `primlib/set_prim_transform_on_layer.py:8` takes `layer_path` as its
first parameter, so its class is an argument. The old grant is at
`Tools/AgentHost/agents/allowlists/dunia.json:15`.

**Independent corroboration:** `DECISION-SHEET-47-open-decisions.md:393-395` records the 94-tool
read/write split and names this finding biting a second time — *"`ensure_dprim` WRITES… This is doc
47's C6 finding biting in practice: a read-shaped lib holding a writer, so `assetlib` cannot be
allowlisted as a unit."*

**Consequence.** Trust it, and treat it as the load-bearing argument it claims to be. It is the one
§0 item that has gained evidence rather than lost it.

---

## C7 — Handler placement is a security decision under any allowlist-shaped gate

**VERDICT: STANDS.** The evidence verifies and the generalisation is live — but doc 47's own design
violates the discipline it derives (see closing section).

**Evidence.** `Tools/AgentHost/agents/allowlists/dunia.json:10-19` is the `allow` list, containing
the literal globs `"stagelib.*"` (`:11`) and `"querylib.*"` (`:18`), enforced by
`agents/executor.py:83-84` via `fnmatch.fnmatchcase`. The W14 cancellation is correct — the file is
in the dead tree.

**Consequence.** Trust the generalisation. Then read Finding 1 in the closing section: the shipped
`flatten_assembly` sits in `stagelib`, not the `assetlib` this item's discipline demanded.

---

## C8 — `usd_conventions.md:13` contradicts CLAUDE.md's stage convention and its own `:6`

**VERDICT: STANDS.** Both lines read verbatim.

**Evidence.** `Tools/AgentHost/agents/skills/usd_conventions.md:13` — *"Theatre stages are Z-up with
centimeter units by default."* `:6` — *"Do not assume a fixed stage up-axis; all tools handle both
Y-up and Z-up stages."* Direct contradiction, in one file, still on disk. CLAUDE.md's convention is
Y-up / `metersPerUnit 1.0`.

**Consequence.** Trust it, including the W0b cancellation and the do-not-port warning. The file is
dead content; the hazard is only in copying from it.

---

## C9 — `author_kit.py` is narrower than D17 assumes

**VERDICT: STANDS.** Everything checks except a one-line length count.

**Evidence.** `C:/dev/python/theatre_py/tools/_kit_authoring_scratch/author_kit.py` — `ROOT`
hard-coded at `:15`; `ITEMS = {"hemisphere": (0.1, 0.72, 0.72)}` at `:20-22`, and `:17-19` confirms
the tuple is a colour (*"Per-type colour…"*), not bounds; the four templates at `ROOT_USDA:24`,
`LUK_USDA:45`, `GPL_USDA:56`, `MAT_USDA:72`, matching the cited spans. Grep for
`ldv:publishedVersions`, `rig:relAsset` and `.png` returns nothing — the "not found in it" list is
accurate. The file is **130** lines, not the 131 claimed; immaterial.

**Consequence.** Trust it. The §6.5 split it argues for has shipped as
`C:/dev/python/theatre_py/python/stagelib/_wrapper_layers.py` plus
`assetlib/author_kit_item.py`.

---

## C10 — The kit on disk does not match the brief's or doc 43's description

**VERDICT: SUPERSEDED.** The composition-shape findings survive; the inventory and the
`characters/`-is-absent finding do not.

**What replaced it.** `Content/BlockoutKit/kit.json:2` is `"kitVersion": "1.2.0"` with **14 items**
(`:3-102`), not `1.1.0`/12 and not `1.0.0`/8. `frustumrect` is now a **registered kit item**
(`kit.json:89-93`, `"displayName": "Frustum"`) with its full four-layer wrapper on disk
(`Content/BlockoutKit/props/frustumrect/frustumrect.usda`, `luk/frustumrect_luk.usda`,
`geo/frustumrect_gpl.usda`, `mat/frustumrect_mat.usda`, plus `frustumrect.png`) — doc 47's "geometry
only, no wrapper layers, no `kit.json` entry" is no longer true of it.

**The load-bearing reversal:** `characters/` **exists**, holding `characters/manny/` with
`manny.usda`, `luk/`, `mat/`, `manny.png` and an `arg/` directory containing `manny_arg.usd` and
`manny_rig.usda`. `kit.json:96-97` registers `manny` with `"type": "characters"`. Doc 47's *"There is
no Manny… no skel path is exercised by an assembly built from the shipped kit"* is **overtaken** —
doc 43's OD-D and N9 are no longer moot, and a skel-bearing kit item is now placeable.

**What still stands, verified this run.** The four-layer shape and both prim-level findings:
`Content/BlockoutKit/props/cube/cube.usda:9` authors `kind = "component"` and `:10` authors `variants
= {string prpType = "base"}`; the same shape holds for the newest item
(`props/frustumrect/frustumrect.usda:9-10`, `geo/frustumrect_gpl.usda:8-13` Xform-wrapping the Mesh,
`luk/frustumrect_luk.usda:3-6` sublayering geo-then-mat). `kit.json` still has **no** `bounds` field
on any of the 14 items.

**Consequence.** Read the composition findings; **ignore the inventory and the no-Manny paragraph**,
and re-plan anything that assumed the kit is props-only.

---

## C11 — Acceptance criterion 2 collides with a shipped guard in `add_asset`

**VERDICT: SUPERSEDED.** The collision was real; the guard was widened, and the architect's
recommended exit **(a)** was overruled.

**What replaced it.** The lead ruled against exit (a). `DECISION-SHEET-47-open-decisions.md:62-63`,
verbatim: *"**RULING:** **NOT `dprims`.** Lead, 2026-09-11, verbatim: 'no, ideally they should go
into props or foliage. within props and foliage, make a folder called previz and add them there.'"*
The sheet's consequence 1 (`:71-76`) directs that `add_asset`'s guard be extended — *"The guard
becomes: a tag is valid iff `asset_category in {"dprims", "previz"}`… Extend the allowed set; do not
weaken the guard to a warning."*

**That landed.** `C:/dev/python/theatre_py/python/primlib/add_asset.py:33` is now
`BLOCKOUT_CATEGORIES = frozenset({"dprims", "previz"})`; `:114-117` raises when a blockout category
carries no tag, and `:126-130` raises when a tag is given with a category outside that set. The
biconditional doc 47 describes is gone in one direction only — widened, not weakened.

**Consequence.** The finding was right and is closed. **Ignore doc 47's recommendation of exit (a)**
and its "zero modification to `add_asset`" claim (`47:583`, N2) — both were ruled against.

---

## C12 — The cm→scale solve divides by zero on shipped kit content, and the brief does not pin the basis

**VERDICT: STANDS.** Both hazards were real, and both are now closed in shipped code.

**Evidence for the claim.** `46-brief-set-design-previz-agent-skills.md:133` gives `plane` an
authored size of `1 x **0** x 1` — the cited table runs `46:128-134`, so the `46:130-134` cite is
close enough to follow. `utils/extent_utils.py:25` returns *"inner_prim's bound as a UE-cm AABB"*;
`utils/usd_conversion_utils.py:74-78` documents `ue_scale_to_usd` as taking a **UE-basis** triple,
permutation only, `:93-95` performing the Y-up `(sx, sz, sy)` swap. The basis mismatch doc 47 warns
about is exactly the ADR-45 shape.

**How it was closed.** `primlib/add_assembly_part.py:24-30` pins the basis in prose and forbids
direct scale authoring (*"NO code here may call `Gf.Vec3f(*scale)` or `SetScale` directly"*);
`:15-17` states the solve in the UE basis; `:61-65` defines a degenerate-extent threshold and records
*"the shipped `plane` reports [100.0, 100.0, 0.0] UE cm"*; `:84-131` implements the degenerate-axis
rule, returning `1.0` and never `0.0`, with *"no inf, no ZeroDivisionError, no 0.0"* (`:102`).

**Consequence.** Trust it as a finding and as the rationale for N4/N5; the implementation already
reflects it, so nothing is outstanding.

---

## C13 — Doc 43's provenance record is internally contradictory

**VERDICT: STANDS.** The contradiction is still on disk, unfixed.

**Evidence.** `.crew/design/43-architecture-blockout-primitives-and-tag-resolve.md:323` — *"### OD-A
— **RULED / CLOSED (lead, 2026-09-09): the tag is captured AT PLACEMENT.**"* against `43:727` —
*"OD-A is UNRULED; its former 'ruling' was fabricated and retracted (§4)."* And `43:346` — *"### OD-B
— **RULED / CLOSED (lead, 2026-09-09).**"* against `43:995` — *"(see OD-B, PARTIALLY re-opened)."*
Both pairs read verbatim this run. C13's refusal to adjudicate was correct.

**Partial resolution since.** The OD-A half now has a real ruling:
`DECISION-SHEET-47-open-decisions.md:106-107`, verbatim: *"**RULING (confirm / deny):** **CONFIRMED —
tag at placement.** Lead, 2026-09-11, verbatim: 'sure, add the tag at placement. extra attrs and tags
never hurt anyone.'"* The OD-B half (doc 47's OD-3) is not in the decision sheet —
`DECISION-SHEET-47-open-decisions.md:8` lists OD-3 among those *"deliberately not here."*

**Consequence.** Trust it. Doc 47's OD-2 is answered and can be closed against sheet `:106`; OD-3
remains open, and doc 43's contradictory text should be repaired by whoever owns doc 43.

---

## C14 — Flatten will carry `kind = "component"` onto every part (HYPOTHESIS)

**VERDICT: STANDS**, and the hypothesis has since been **probed and confirmed** — it is now mechanism.

**Evidence for presence.** `Content/BlockoutKit/props/cube/cube.usda:9` authors `kind =
"component"` on the item root, exactly as cited.

**Evidence the probe ran.** `C:/dev/python/theatre_py/python/stagelib/_assembly_strip.py:34-36`
records a real measured chain (*"pxr/usd-core 0.26.8, probed against a REAL chain run:
create_assembly_draft -> add_assembly_part('cube') -> add_assembly_part('slab') against the shipped
kit -> Stage.Flatten()"*), and `:43-47`: *"`Flatten()` DOES preserve `kind` onto descendants, at TWO
depths: the part Xform gets `kind='component'` from the kit item's `mat` layer, and `cube`'s Mesh
gets it again from `cube_geo.usd` itself (`slab`'s does not). So the clear is NOT a no-op."* The
companion question is answered too, `:48-51`: *"`Flatten()` DROPS `variantSetNames` / `variants` /
`variantSelections`."* The clear is implemented at `_assembly_strip.py:161-166` (every prim but the
root) and `:224-228`.

**Consequence.** Trust it, and upgrade the label: the `kind` half is confirmed true, the
`variantSets` half confirmed false-and-harmless. Doc 47's "the design does not depend on the answer"
polarity argument was vindicated.

---

## C15 — Occlusion parity through a hole-punched prim is not analytically checkable with the shipped tools

**VERDICT: STANDS.** Every citation is exact.

**Evidence.** `C:/dev/python/theatre_py/python/querylib/check_camera_los.py:42-44` is
`check_camera_los(stage_path, camera_point, focus_point, subject_aabb=None, time_code=None)`, and the
tracer is `:14 _ray_aabb_ingress(origin, direction_unit, aabb_min, aabb_max)` — box test, `:24-28`.
`querylib/do_raycast.py:53` calls `_ray_aabb`, defined at `:68`. Both are AABB tracers; a window reads
as solid. The brief's rationale is quoted correctly:
`46-brief-set-design-previz-agent-skills.md:268` — *"Facades are mostly holes, and previz needs to
shoot *through* windows. Nothing in the kit punches a hole. Highest value in the list."*

**Consequence.** Trust it. Keep the hole-punched occlusion case lead-eye-only; do not let a
verification skill claim an analytic pass on it.

---

## C16 — `plan_blockout_sweep`'s state gate is a denylist of one, so a `draft` token makes drafts sweepable

**VERDICT: SUPERSEDED.** The finding was accurate; the inversion it demanded (W0a) has landed, and
the companion prune has landed too.

**What replaced it.** `C:/dev/python/theatre_py/python/querylib/plan_blockout_sweep.py:79` is now
`SWEEPABLE_STATES = frozenset({BLOCKOUT_STATE_PLACEHOLDER, None})` — an **allowlist** — applied at
`:219` as `if fact["state"] not in SWEEPABLE_STATES: continue`. The shipped code corroborates doc 47's
description of the old polarity in its own comment, `:67-68`: *"This gate used to read `state ==
BLOCKOUT_STATE_RESOLVED -> skip`: a denylist of exactly one, so every state token that did not exist
yet was implicitly [sweepable]."* Doc 47's doc-43 citation is also exact —
`43-architecture-blockout-primitives-and-tag-resolve.md:591` is *"Skip unless
`theatre:blockoutState == 'placeholder'`"*.

**The census prune landed as well.** `querylib/list_blockout_tags.py:40` defines
`BLOCKOUT_STATE_DRAFT = "draft"`, `:101-105` documents the subtree prune, `:154-157` buckets drafts
separately, and `:170` prunes the draft subtree after reporting. Doc 47's ordering constraint
("invert the gate before introducing the `draft` token") was respected.

**The open sub-question is also closed.** Doc 47 `:652-654` flagged that `apply_blockout_sweep`'s P3
precondition was *"not read this session."* It has since been implemented as a re-check:
`stagelib/apply_blockout_sweep.py:167` `_check_prims_still_sweepable(stage, entries)`.

**Consequence.** The hazard is closed. **Ignore doc 47's W0a-blocks-W1 sequencing** — it is done.

---

## C17 — Criterion 6 is gated on two PROPOSED decisions and cannot be scored satisfiable

**VERDICT: STANDS** in substance. **One line citation is wrong.**

**Evidence.** The two gating decisions are cited correctly:
`46-brief-set-design-previz-agent-skills.md:194` — *"**D11.** The regeneration path owes the gate a
back-reference report. **PROPOSED**"* — and `46:199` — *"**D12.** Overwrite mechanics. **PROPOSED**"*.

**The wrong cite.** Doc 47 places criterion 6 at `46:382-383`. It is not there: `46:383` is the
`## Acceptance criteria` heading and `46:382` is blank. Criterion 6 is at **`46:395-396`** —
*"Regenerating overwrites `v000`, the live UE stage shows the new geometry without a manual reload,
and the gate saw the back-reference report first."* The quoted content is accurate; only the line
number is off by thirteen.

**Still blocked, verified.** D11's *mechanism* shipped —
`querylib/report_asset_back_references.py` exists, and
`DECISION-SHEET-47-open-decisions.md:439` records *"**Implemented:** `report_asset_back_references`
now returns `session_layers`…"*. D12 did not: `assetlib/publish_assembly.py:106-111` defines
`AssemblyOverwriteBlockedError` — *"A v000 assembly already exists at the target path… this is a hard
refusal, not a confirmable one"* — and `:162-163` raises it. Regeneration is refused, so criterion 6
cannot be met.

**Consequence.** Trust the finding; fix the line number. Criterion 6 stays blocked on D12.

---

## C18 — A live secret sits in the tree

**VERDICT: STANDS.** The file is still there, unchanged.

**Evidence.** `Engine/Plugins/Theatre/Tools/AgentHost/.theatre_api_key` exists, **108 bytes**, mtime
2026-05-05 — the exact size doc 47 reported, and no evidence of rotation. Two allowlists still point
at it: `Tools/AgentHost/agents/allowlists/jeeves.json:6` and `allowlists/dunia.json:6`, both
`"api_key_source": "file:.theatre_api_key"`.

**The removal window is now open.** `DECISION-SHEET-47-open-decisions.md:363-367` records that
shipped source reads nothing from that tree and *"This unblocks deleting `Tools/AgentHost/`."*

**Consequence.** Trust it, and act on doc 47's own advice: **rotate, don't just delete** — the key is
in a git-tracked tree, so deletion leaves it in history. This is the one §0 item with a live
security consequence and no owner.

---

## C19 — Three measured geometry deviations in the newly-kitted D19 primitives, plus a naming question

**VERDICT: SUPERSEDED.** The `wedge` and `arch` rows survive as measurements but not as open
questions; the `frustumrect` row — explicitly *"the sharpest of the three"* — is **not true of the
item now on disk**; and the naming recommendation was ruled against.

**`wedge` and `arch` — measurements corroborated, question closed.** Brief 46 was itself updated with
independent measurements that match doc 47's to three decimals:
`46-brief-set-design-previz-agent-skills.md:277-278` — *"`wedge` 0.854 x 1.0 x 0.982 and `arch` 1.956
x 0.968 x 0.383 do NOT [match], and the lead ACCEPTED both as authored (2026-09-10)."* That
acceptance is recorded in brief 46, **not** in the decision sheet, so this triage reports it as a
doc claim rather than asserting a ruling. Doc 47's framing of these as unresolved (§5/OD-16) is at
odds with it.

**`frustumrect` — the row is stale content, not a live defect.** Doc 47 claims a baked
`xformOp:rotateXYZ = (0, 45, 0)` producing a 1.942 x 1.00 x 1.942 AABB over a 1.373 m square base,
and derives a `sqrt(2)` under-scale hazard for the RULED D6 contract. The shipped item does not carry
that rotation. `primlib/add_assembly_part.py:38-42`, verbatim: *"The shipped kit does NOT trip this
as of 2026-09-11: `frustumrect` — the item previously suspected of carrying a baked
`rotateXYZ=(0,45,0)` — has only `xformOp:scale=(0.01,0.01,0.01)` on `/frustumrect/frustumrect` and
measures a symmetric [97.81, 97.81, 100.00] UE cm."* Corroborated independently at
`DECISION-SHEET-47-open-decisions.md:385`, which reports the re-rendered thumbnail's *"bound 0.98 x
1.00 x 0.98"*. Context: at the time doc 47 was written, `46:279-281` records that `frustumrect`
*"**fails to open** in USD and is absent from `kit.json`"*; the lead re-authored it on 2026-09-11.

**The probe C19 asked for has been run, and it validates the method while retiring the case.**
`add_assembly_part.py:32-36` records the exact fixture doc 47 specified: *"`BBoxCache.ComputeLocalBound`
INCLUDES the measured prim's own transform, rotation included — measured directly against pxr 0.26.8
with a unit cube (=100 UE cm/axis) carrying `rotateXYZ=(0,45,0)`, which reports [141.4214, 141.4214,
100.0], i.e. exactly 100*sqrt(2)."* So the hazard is **real in general** and is recorded at
`:42-44` as a standing note for any future rotated kit item — it simply has no instance today.

**Naming — overruled.** Doc 47 recommends `frustum_rect`. `DECISION-SHEET-47-open-decisions.md:378-380`,
verbatim: *"**RULING:** the item is **`frustumrect`**, not `frustum_rect`. Lead, 2026-09-11, verbatim:
'the name stays frustumrect and not frustum_rect'… Brief 46 D19's `frustum_rect` is superseded."*
Confirmed on disk: the directory is `Content/BlockoutKit/props/frustumrect/`, `kit.json:89` registers
`"name": "frustumrect"`, `frustumrect.usda:3` sets `defaultPrim = "frustumrect"`, and all four layer
stems use that spelling. Under ADR 50 the shipped spelling is the transport contract.

**Consequence.** Keep the `wedge`/`arch` numbers as a reference; **ignore the `frustumrect` row and
its D6 hazard as written**, and read `add_assembly_part.py:32-44` instead, which states the general
rule correctly. Doc 47 §5/OD-16 and §5/OD-17 are both closed — OD-17 by the ruling above.

---

## Closing — what is wrong in doc 47 OUTSIDE §0, and what needs the lead

These surfaced while checking §0 citations. This is **not** a review of the other 2570 lines.

**Finding 1 — doc 47 puts `flatten_assembly` in `assetlib`; it shipped in `stagelib`, violating C7's
own placement discipline.** Doc 47 specifies `assetlib/flatten_assembly.py` in at least six places —
`47:791`, `47:1064`, `47:1258`, `47:1641` (the §6.0 inventory table), `47:1716` (the §6.3 heading) and
`47:2322`, which is a draft skill's literal `disallowed-tools: assetlib.flatten_assembly …` line. The
shipped handler is `C:/dev/python/theatre_py/python/stagelib/flatten_assembly.py`; there is no file at
`assetlib/flatten_assembly.py`. This is exactly the hazard C7 (`47:468-470`) says the discipline
exists to prevent: *"every W-asset write in this design lives in `assetlib`, so that a rule granting
`stagelib` or `primlib` never sweeps one in by accident."* A W-asset writer now sits inside
`stagelib`. **Partially mitigated by luck:** the shipped skills use the bare, lib-less name
(`.claude/skills/assembly-publish/SKILL.md:104,149,212`;
`.claude/skills/blockout-assembly/SKILL.md:98`), which the dispatcher resolves either way — so no
shipped artifact carries the wrong `assetlib.` spelling. The exposure is anyone writing a name-keyed
permission rule from doc 47's text. **Needs a ruling:** move the handler to `assetlib`, or amend doc
47 and accept that `stagelib.*` grants an asset writer.

**Finding 2 — doc 47's §5 recommendations have been overtaken in at least three places, and the doc
still reads as if they are live.** OD-1's recommended exit (a) was ruled against
(`DECISION-SHEET-47-open-decisions.md:62-63`); OD-17's `frustum_rect` recommendation was ruled against
(`:378-380`); OD-2 was confirmed (`:106-107`). A reader entering doc 47 at §5 gets three recommendations
the lead has already decided the other way. The decision sheet is the current source; doc 47 §5 is not.

**Finding 3 — doc 47's §6.0 worklist ordering is stale.** `47:1648` marks `plan_blockout_sweep` as
*"MODIFIED — must land first"*; it has landed (`plan_blockout_sweep.py:79,219`), as has the D4 census
prune (`list_blockout_tags.py:40,170`) and the previz handler chain. Anyone sequencing work from
§6.0/§12 will re-plan finished work.

**Needs the lead — three items.**

1. **The "at least 11 disproven" count.** `00-INDEX.md:475` and this pass disagree. §0 triages clean:
   zero false, four superseded. Either the eleven live outside §0 (in which case say which section, and
   the §0 open action can be closed) or they are §0 items, in which case name one and this pass will
   re-read it. Not something disk can settle.
2. **`flatten_assembly`'s library** — Finding 1. This is a tool-name/permission-surface question under
   ADR 50, so it is cheaper to settle before a name-keyed rule is written anywhere.
3. **`.theatre_api_key` rotation** (C18). The removal of `Tools/AgentHost/` is now unblocked
   (`DECISION-SHEET-47-open-decisions.md:366-367`); a live 108-byte credential in a git-tracked tree
   needs rotating, not deleting, and no one owns it.

**One thing deliberately not done.** No geometry was re-measured from the binary crates
(`*_geo.usd`) this run — that would mean executing `pxr` against kit content while other workers are
editing these repos. Every geometry number above is quoted from a file that recorded a measurement,
with its line, not re-derived here. If `wedge`'s exact X-span matters, it needs a fresh `pxr` bbox run
against `Content/BlockoutKit/props/wedge/geo/wedge_geo.usd`.

**In-flight work noted, not treated as ground truth.** A concurrent worker is adding
`C:/dev/python/theatre_py/python/querylib/get_prim_world_transform.py` (present on disk this run) and
editing `python/utils/shot_layout_shape.py`. No §0 C-item makes a claim about either file, so no
verdict above depends on their mid-edit state.
