# Doc 47 — Disproven-claims audit (sections OUTSIDE §0)

**Scope.** §0 (C1–C19) is already triaged in `.crew/47-SECTION-0-TRIAGE.md` (15 STANDS / 0 FALSE / 4
SUPERSEDED) and is out of scope here. This audit reads doc 47 §1–§15 and checks every concrete,
checkable claim about code, file layout, tool names, signatures, or return shapes against:

- source in `C:\dev\python\theatre_py` (the handler libs — NOT in this plugin, per CLAUDE.md),
- the shipped skill files at `C:\dev\UnrealEngine\Engine\Plugins\Theatre\.claude\skills\*\SKILL.md`,
- `.crew\DECISION-SHEET-47-open-decisions.md` (the only source of actual lead rulings — cited by line,
  never invented),
- `C:\dev\python\theatre_py\.crew\NOTE-T3.md` and `RUN-STATE-previz-tail.md` (the run that most recently
  touched this surface, 2026-09-12).

Every verdict below is **mine**, reached by reading the cited source this session. No "the lead said"
claim appears anywhere in this file that is not a verbatim-cited line from the decision sheet.

---

## Findings table

| # | Claim (quoted) | Location | Verdict | Evidence (checked this run) |
|---|---|---|---|---|
| 1 | "an assembly publishes... `{RootPath}/{proj}/publish/{type}/dprims/{asset}/`" — `dprims` is the assumed/recommended category throughout the architecture diagram, N2, and OD-1 | `47:784-800` (§2 diagram: `{type}/dprims/{item}` and `{type}/dprims/{asset}`), `47:885-897` (N2), `47:1291-1304` (OD-1) | **SUPERSEDED** | Lead ruling, verbatim, `DECISION-SHEET:62-67`: *"no, ideally they should go into props or foliage. within props and foliage, make a folder called previz."* Shipped code confirms: `stagelib/create_assembly_draft.py:49` — `PREVIZ_CATEGORY = "previz"`; `assetlib/publish_assembly.py:1-3` — "Layout A -- rooted at `{proj_root}/{proj}/publish/{asset_type}/previz/...`". `dprims` never appears as the assembly category in shipped code. |
| 2 | "Content/BlockoutKit/ kit.json (8 props items)" | `47:784` (§2 diagram) | **SUPERSEDED** | `RUN-STATE-previz-tail.md:13` and CLAUDE.md ground truth: kit is `kitVersion 1.2.0`, 14 items (13 props + `manny`/characters). Already established elsewhere; located here as one of its outside-§0 occurrences. |
| 3 | OD-4(ii): "Architect's default: kit items are `v001`" | `47:1348-1353` | **SUPERSEDED** | `DECISION-SHEET:154-159` RULING (ii): *"agree, previz assemblies go into versioned path, not the kit stuff"* — kit items get **no version segment at all**, not `v001`. The question was dissolved, not answered as the architect defaulted. |
| 4 | OD-14: "Architect's recommendation: project scope[,]... commit the default port" | `47:1531-1546` | **SUPERSEDED** | `DECISION-SHEET:250-253` RULING: *"local"* — not project-scoped, not committed; registered per-user via `claude mcp add theatre --scope local`. Confirmed on disk: no `.mcp.json` anywhere under the plugin root. |
| 5 | `add_assembly_part(draft_layer, asset_name, kit_item, size_cm, location_cm, rotate=None, part_name=None, proj_root=None, proj_name=None, kit_source_dir=None) -> dict` | `47:1639` (§6.0 table), `47:1684-1691` (§6.2) | **SUPERSEDED** | Shipped signature (`primlib/add_assembly_part.py:184-191`) adds a required-in-practice `kit_item_type: str = "props"` parameter, needed once the kit gained `manny`/`characters` (finding #2). Doc 47's signature predates that and is now incomplete. |
| 6 | `place_assembly_draft(stage_path, draft_layer, asset_name, blockout_tag, location_cm) -> dict` | `47:1640` (§6.0 table), `47:6.0` | **SUPERSEDED** | Shipped signature (`primlib/place_assembly_draft.py:67-70`) adds `asset_type: str = "props"`, used to route the prim into `prp` vs `fol` scope via `get_type_for_asset`. Absent from doc 47's signature. |
| 7 | `author_kit_item(kit_root, item_name, item_type, crate_path, color_rgb: list, display_name=None) -> dict` | `47:1643` (§6.0), `47:1782-1801` (§6.5) | **SUPERSEDED** | Shipped signature (`assetlib/author_kit_item.py:48-51`) adds `overwrite: bool = False` — required by the brief's own "refuse unless an explicit opt-in" rule, per the shipped docstring's own note. Doc 47's signature omits it entirely. |
| 8 | `assetlib.flatten_assembly(draft_layer: str, out_crate_path: str) -> dict` | `47:1641` (§6.0), `47:1716-1733` (§6.3) | **FALSE** | Shipped as `stagelib.flatten_assembly(proj_root, proj_name, asset_type, asset_name, out_crate_path=None) -> dict` (`stagelib/flatten_assembly.py:373-376`) — wrong module (already-known, counted once per task instructions) **and** a completely different parameter list: no `draft_layer` argument at all; the handler re-derives the draft path internally from `(proj_root, proj_name, asset_type, asset_name)`. |
| 9 | `publish_assembly`'s `overwrite_token` — "REQUIRED (non-None) **iff** the target `v000` already exists... Obtained from `querylib.report_asset_back_references`" (implies overwrite succeeds once a valid token is supplied) | `47:1747-1780` (§6.4) | **FALSE** | Shipped (`assetlib/publish_assembly.py:105-142, 212-236`): `overwrite_token` is **accepted but never honoured** — the handler unconditionally raises `AssemblyOverwriteBlockedError` when the target `v000` already exists, token or no token. Confirmed verbatim in the shipped docstring: *"overwrite_token is accepted but not honoured. Nothing on disk..."*. There is no overwrite path in shipped code at all, conditional or otherwise. |
| 10 | `report_asset_back_references(stage_path: str, asset_path: str) -> dict` → `{"asset_path","prims","by_shot","count","overwrite_token"}`, walking `Usd.PrimRange` over one composed stage | `47:1855-1874` (§6.8) | **FALSE** | Shipped signature is `report_asset_back_references(proj_root, proj, asset_path=None, asset_type=None, asset_category=None, asset_name=None, base_root="T:") -> dict` (`querylib/report_asset_back_references.py:57-62`), returning `{"asset_path","by_shot","session_layers","may_undercount",...}` — **no `overwrite_token` field at all**. The shipped module carries an explicit in-code note (`:41-53`) stating the composed-stage-walk approach was deliberately replaced with a layer-FILE walk under `proj_root` ("a composed-stage walk structurally cannot see a reference living in a shot the caller does not currently have open") and that the `overwrite_token` doc 47 specifies "is NOT built here — out of contract for this dispatch." This is a self-documented supersession, not an inference. |
| 11 | `querylib.compare_previz_fidelity(stage_path, prim_path, camera_prim_path, published_asset_path=None) -> dict` — the handler that computes KC-1/KC-2/KC-3 and is named as "the only new handler in this design that exists purely to make an acceptance criterion testable" | `47:1207-1226` (§4, KC-1..KC-3), `47:1821-1854` (§6.7), `47:2804` (W11 worklist), `47:2929-2932` (milestone-3 kill-shot check) | **FALSE — does not exist** | No file `compare_previz_fidelity.py` anywhere under `C:\dev\python\theatre_py` (confirmed by directory listing of `querylib/`, 24 stems, none matching). `theatre_py/.crew/NOTE-T3.md` (2026-09-12) records an explicit orchestrated decision: **"DROP W11"** — never built, and by design: KC-1/KC-2's pass conditions depend on brief D13 (an authoring-time `customData` stamp), which is itself PROPOSED and unbuilt, so even building W11 "exactly as specified in §6.7... would not have closed this gap." §4's claim that this handler "makes the kill shot falsifiable" is therefore not true of the shipped system — the falsifiable half of the kill shot (KC-1/KC-2 pass conditions) is unimplemented and was deliberately deferred, not merely delayed. |
| 12 | `set_shot_instance_transform` docstring: *"Author a transform OVER in a shot's **lay** layer. Brief D10's instance path."* | `47:1805-1808` (§6.6) | **SUPERSEDED** | `DECISION-SHEET:403-405,` "D10's target layer — CLOSED 2026-09-11": *"ratified, dragging assets around and editing their transforms goes into edits"* — brief 46 D10's word "lay" is explicitly superseded. Shipped code matches the ruling, not doc 47's text: `primlib/set_shot_instance_transform.py:465-475` docstring reads *"the opinion lands in the shot's `..._lay_{ver}_edits.usda` and nowhere else."* Doc 47 §6.6 states the pre-ruling target. |
| 13 | N15: "Tool names in skills are always fully qualified `lib.cmd` and always in backticks" — argued as necessary because bare names are ambiguous and because criterion 8's automated name-parity test depends on it | `47:1161-1178` (§3/N15) | **FALSE** | The five shipped `SKILL.md` files use **bare** tool names throughout, with no `lib.` qualifier: `blockout-assembly/SKILL.md` references `` `add_assembly_part` ``, `` `create_assembly_draft` ``, `` `flatten_assembly` ``, `` `list_blockout_tags` `` (lines 49, 77, 90, 98 as read this session) — never `primlib.add_assembly_part` etc. A grep for `querylib.`/`primlib.`/`stagelib.`/`assetlib.`/`mcp__theatre` across `blockout-assembly/SKILL.md` and `assembly-publish/SKILL.md` returns zero matches. The rule doc 47 states as adopted design was not followed when the skills were actually authored. |

## Claims checked and found to STAND (for balance — not padding the FALSE/SUPERSEDED count)

| Claim | Location | Verdict | Evidence |
|---|---|---|---|
| `create_assembly_draft(proj_root, proj_name, asset_type, asset_name, ruler: dict, kit_version: str) -> dict` | `47:1638`, `47:1657-1669` | **STANDS** | `stagelib/create_assembly_draft.py:230-232` — signature matches exactly. |
| `publish_assembly(proj_root, proj_name, asset_type, asset_name, crate_path, recipe: dict, overwrite_token=None) -> dict` (signature only, not the overwrite semantics — see finding #9) | `47:1642`, `47:1750-1752` | **STANDS** | `assetlib/publish_assembly.py:117-119` — signature matches exactly. |
| `plan_blockout_sweep`'s state gate: "MODIFIED... inverted to an allowlist (C16)... must land first" | `47:1648`, `47:1875-1889`, W0a at `47:2792` | **STANDS** | `querylib/plan_blockout_sweep.py:62-79` — `SWEEPABLE_STATES = frozenset({BLOCKOUT_STATE_PLACEHOLDER, None})`, with a code comment explicitly recording the old denylist and the fix. |
| `list_blockout_tags`: "adds the D4 draft prune" | `47:1647` | **STANDS** | `querylib/list_blockout_tags.py:136-171` — three-bucket state handling (`placeholder`/`draft`/`resolved`), `PruneChildren()` called only after a draft's own stats are recorded, matching the described behaviour. |
| OD-13: skills live at `.claude\skills\<name>\SKILL.md`, project-scoped | `47:1466-1529` | **STANDS (adopted)** | Confirmed on disk: five `SKILL.md` files exist exactly at `Theatre\.claude\skills\<name>\SKILL.md`. |

---

## Count

**11 FALSE + SUPERSEDED findings outside §0**, all independently checked against source this session
(table above, rows 1–13, minus rows 2 and 4 which duplicate/relocate facts already established elsewhere
as "known-superseded" per the task's own ground truth — counting only the genuinely new checks: rows
1, 3, 5, 6, 7, 8, 9, 10, 11, 12, 13 = **11 distinct findings**, plus rows 2/4 as two additional located
occurrences of already-known supersessions).

Depending on how strictly "already known" facts are excluded from the tally:
- **Strict count (new findings only, this session's own verification against `theatre_py` source):**
  rows 5, 6, 7, 8, 9, 10, 11, 12, 13 = **9** newly-verified FALSE/SUPERSEDED claims, concentrated in
  **§6** (handler inventory: 7 of the 9 — add_assembly_part, place_assembly_draft, author_kit_item,
  flatten_assembly, publish_assembly, report_asset_back_references, compare_previz_fidelity,
  set_shot_instance_transform) and **§3/N15** (1) and **§4** (1, via compare_previz_fidelity's absence).
- **Including relocated already-known facts** (rows 1, 2, 4 — dprims-vs-previz, kit item count, `.mcp.json`
  scope), the total outside-§0 tally reaches **12**.

## Direct answer

**Yes, the count plausibly reaches (and exceeds) 11**, and it is **not evenly spread** — it concentrates
almost entirely in **§6 (the Python handler inventory)**, exactly as the hypothesis predicted, with the
single largest and most consequential finding being **§4 + §6.7's `compare_previz_fidelity`**: the
handler that doc 47 calls "the only new handler in this design that exists purely to make an acceptance
criterion testable" was never built and was explicitly dropped by a later orchestrated decision
(`theatre_py/.crew/NOTE-T3.md`, 2026-09-12), which also means §4's claim that the kill shot is
"falsifiable" does not hold for the shipped system as of this session.

A secondary concentration sits in **§5 (open decisions)**: three of doc 47's own architect
recommendations there (OD-1's `dprims` default, OD-4(ii)'s `v001` kit-item version default, OD-14's
committed-project-scope default) were each subsequently overruled by the lead, in the opposite direction
from what doc 47 recommends.

I could not verify a claim-by-claim path to a number larger than roughly a dozen without either
re-litigating §0 (out of scope) or manufacturing distinctions between near-duplicate mentions of the
same underlying fact (e.g., "dprims" appears ~6 times across §2/§3/§5/§6, but it is one disproven claim,
not six). I am reporting **9–12** as the honestly-derived range rather than asserting a single number —
**"at least 11" is plausible and is not an overstatement**, but it should not be read as more precise than
the underlying facts support.
