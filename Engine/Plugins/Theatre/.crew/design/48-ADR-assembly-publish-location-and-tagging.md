# ADR 48 — An agent-emitted previz assembly publishes under a `previz` CATEGORY in the local project tree, and `add_asset` was widened to admit its tag

**Status:** **RULED and IMPLEMENTED** on its central question. The category/root decision was ruled by
the lead on **2026-09-11** (OD-1 in `.crew\DECISION-SHEET-47-open-decisions.md`) and the code that
implements it is **shipped** in `theatre_py` — verified by direct read on **2026-09-12**, cited
`path:LINE` throughout. This is therefore no longer a PROPOSED one-way door awaiting ratification on
*where* an assembly publishes.

**It is not fully ratified.** Several sub-decisions below were made by the implementing engineer or by
this ADR and were **never individually ruled**; each is labelled **UNRATIFIED** at its own D-number.
Do not read "the ADR is ruled" as "every D in it is ruled" — the ruling covers D1, D2, D3, D4, D5, D6a
and D8, and nothing else. Residual open items are listed in the Ratification checklist.

**Context version:** UE 5.8, OpenUSD 26.03, this checkout (`C:\dev\UnrealEngine`), `theatre_py` at
`C:\dev\python\theatre_py`. Companion to `47-architecture-set-design-previz-agent-skills.md`.

**rev 3, 2026-09-12 — this document was REWRITTEN, not amended.** Revisions 1–2 argued for publishing
assemblies under the **`dprims`** category, whose decisive selling point was *"zero modification to
`add_asset`"*. **The lead ruled against that option.** A stale ADR recommending a rejected design is
worse than no ADR, so the live decision is stated first and the rejected proposal is preserved intact,
unedited in substance, in **§SUPERSEDED** at the end. The argument for `dprims` was sound; the record of
*why it lost* is the part worth keeping.

---

## The ruling

OD-1, verbatim from `.crew\DECISION-SHEET-47-open-decisions.md`:

> **RULING:** **NOT `dprims`.** Lead, 2026-09-11, verbatim: *"no, ideally they should go into props or
> foliage. within props and foliage, make a folder called previz and add them there."*

Adjacent rulings that bear on this ADR, same sheet, same date:

- **OD-2 — CONFIRMED, tag at placement.** Lead, verbatim: *"sure, add the tag at placement. extra attrs
  and tags never hurt anyone."*
- **OD-4 (i) — YES.** Lead, verbatim: *"(i) yes"*. The crate is `{asset}_base_geo_v000.usd` under
  `{dept}/{variant}/{ver}/`.
- **OD-4 (ii) — DISSOLVED, not answered.** Lead, verbatim: *"agree, previz assemblies go into versioned
  path, not the kit stuff"*.

**These four quotes are the complete set of lead attributions in this document.** Everything else is
this ADR's own reasoning or the implementing engineer's, and is labelled as such. (The shipped modules
additionally cite internal ruling tags — "lead ruling R-A" at `create_assembly_draft.py:9`, R-B at
`publish_assembly.py:21`, R-C at `_wrapper_layers.py:14-15`, R-D at `_wrapper_layers.py:74`. Their
verbatim text is not in this document's hand; R-A and R-C are consistent with OD-1 and OD-4(ii)
respectively, and R-B/R-D are treated here as **unverified** provenance.)

---

## Context

### The collision that forced the question

Brief 46 criterion 2 (`46:375-376`): *"With an assembly placed on a stage, `list_blockout_tags` reports
**zero** rogue `untagged_dprims`, and the placed instance carries **exactly one** tag that
`plan_blockout_sweep` plans as one entry."*

Before the ruling, `add_asset` carried a **biconditional** pair of guards: `asset_category == "dprims"`
required a tag, and a tag required `asset_category == "dprims"`. A tagged placement under any other
category raised. So the placed-assembly criterion could be met only by publishing assemblies under
`dprims` **or** by changing `add_asset`. Revisions 1–2 chose the former. The lead chose the latter.

**The guard's stated rationale never covered an assembly.** It protects against tagging a *finished
catalog asset*, which a sweep would then try to replace with another finished asset. A previz assembly
is neither: it is a **placeholder that is also an asset**, and being swept later is its entire purpose.
The guard was correct and simply silent on this case — which is why the fix is to **extend the allowed
set, not weaken the guard to a warning**.

### The two roots, never to be conflated

Inherited unchanged from doc 43 §0 and ADR 44:

- **`UTheatreStageSettings::RootPath`** — a `UDeveloperSettings` property, a **local** disk, the USD
  project-tree root. Threaded explicitly from C++ through the dispatch kwargs; precedent
  `TheatreStatics.cpp:982-983`.
- **`PROJECTS_ROOT_DIR`** (`T:`) — a **network** drive, `get_asset_path`'s hardcoded default
  `base_root` (`get_asset_path.py:5`), for already-**published** assets.

`config.py`'s `get_context()` populates `Context.proj_root` from `PROJECTS_ROOT_DIR`, so **it is the
wrong value here and is never read by any handler in this feature.** Not a style preference: reading it
would silently send agent-emitted assemblies to the managed network publish store. Doc 43's OD-B (whose
record is self-contradictory between doc 43 §4 and `43:995`, and which doc 47's OD-3 re-opens) is the
decision this rests on; it is still open and is carried to the checklist.

---

## Decision

### D1 — An agent-emitted previz assembly publishes under a `previz` CATEGORY in the local project tree. **RULED.**

```
{UTheatreStageSettings::RootPath}/{proj}/publish/{props|foliage}/previz/{asset_name}/
```

**Never under `T:`.** Shipped: `_wrapper_layers.previz_assembly_paths()` at
`_wrapper_layers.py:139-157` is the single shared path builder; `publish_assembly.py:199` is its only
publish-side caller; `create_assembly_draft.draft_layer_path()` at `create_assembly_draft.py:175-195`
derives the draft path from the same function's output rather than re-concatenating it.

### D2 — `previz` occupies the CATEGORY slot exactly as `dprims` does, so `get_asset_path` is UNCHANGED. **RULED (entailed), SHIPPED.**

`get_asset_path.py:4-5,36` still builds
`{base_root}/{proj}/publish/{asset_type}/{asset_category}/{asset_name}/{asset_name}.usda` with
`base_root="T:"` defaulted, so **every pre-existing caller is byte-identical**. A previz path is
obtained by calling it with `asset_type="props"|"foliage"`, `asset_category="previz"`,
`base_root=<local RootPath>` — three call sites, all keyword-only (see D11).

This is the one property the rejected `dprims` option and the ruled `previz` option share, and it is
why the new token costs nothing inside `theatre_py`'s path layer.

### D3 — `add_asset` WAS modified: the guard set was widened to `{"dprims", "previz"}`, and deliberately NOT weakened to a warning. **RULED, SHIPPED.**

`add_asset.py:33` — `BLOCKOUT_CATEGORIES = frozenset({"dprims", "previz"})`, with `DPRIM_CATEGORY` and
`PREVIZ_CATEGORY` spelled individually at `:37-38` because the placement code branches on *which*
placeholder it is. The two guards now read:

- `add_asset.py:114` — `if asset_category in BLOCKOUT_CATEGORIES and not is_blockout:` → tag REQUIRED.
- `add_asset.py:126` — `if is_blockout and asset_category not in BLOCKOUT_CATEGORIES:` → tag FORBIDDEN
  outside the set, **still a raise**. The in-source comment at `:120-125` records why: the original
  worry — tagging a real published asset into a sweep that then tries to replace it — holds for every
  category *outside* the set, so `previz` was added **to** the set rather than exempted from the guard.

**This is exactly the cost that revisions 1–2 rejected the "`add_asset` grows a third case" alternative
for** (see §SUPERSEDED, alternatives row 3: *"Rejected on blast radius … D1+D3 achieve the same result
with **zero** modification, which is the decisive argument"*). The trade was still right, and the reason
is D4: the blast radius argument weighed a *guard edit* against a *path-vocabulary token*, and did not
price the defect that the `dprims` route silently carried. One frozenset plus one `elif` is a smaller,
louder, more reviewable change than an overloaded category token whose two meanings are indistinguishable
from the path alone.

### D4 — `previz` routes PAST `ensure_dprim` entirely, and the routing decision lives in `add_asset`, not inside `ensure_dprim`. **RULED, SHIPPED.**

`add_asset.py:266` (`if asset_category == DPRIM_CATEGORY:` → `ensure_dprim(...)`) and `add_asset.py:276`
(`elif asset_category == PREVIZ_CATEGORY:` → `get_asset_path(..., base_root=proj_root)`). `ensure_dprim`
itself has **no** previz awareness and needs none — it is simply never called on that branch.

**This removes a defect rather than accepting one.** `ensure_dprim._resolve_kit_source_dir()` is called
unconditionally at `ensure_dprim.py:127`, *before* the already-on-disk skip check at `:137`. For an
assembly it would compute `{THEATRE_BLOCKOUT_KIT_DIR}/{type}/{assembly}` (`ensure_dprim.py:148-160`) —
a path that does not and will never exist — so a placement would demand an env var irrelevant to the
asset, and a half-written assembly directory would be reported by `_verify_dprim` (`:457-492`) as *"the
kit item could not be read"*. Under the rejected `dprims` route that "diagnosability tax" was something
this ADR asked the lead to accept. Under the ruling it is **not incurred at all**.

The previz branch replaces it with two cheaper, more specific defences, both before any byte is
authored: an explicit `base_root` (`add_asset.py:303-307`) and an on-disk interface-layer probe
(`add_asset.py:314-321`). The comment at `add_asset.py:290-296` names the trap that probe exists for —
letting previz fall through to the catalog branch would resolve the path with `get_asset_path`'s `T:`
default, and because `add_payload` falls back to an absolute ref **in silence** with an unconditional
`return True`, the placement would author a payload aimed at a non-existent `T:` path with nothing
raising anywhere.

### D5 — A previz assembly's `asset_type` is restricted to `{props, foliage}`. **RULED, SHIPPED.**

Directly from the ruling's *"props or foliage"*. One vocabulary object:
`path_safety.py:51` — `PREVIZ_ASSET_TYPES = frozenset({"props", "foliage"})`, with
`assert_previz_asset_type` at `:85-98`. It lives in `utils/` (stdlib-only) so `publish_assembly`,
`create_assembly_draft` and `flatten_assembly` share it without importing a handler; the docstring at
`:37-50` records the drift it fixed — a draft could previously be created under an `asset_type` the
publish at the far end of the same pipeline would refuse, *after* all the work.

Note the asymmetry with `dprims`, which is **not** type-restricted (`ensure_dprim` accepts any
`asset_type` segment). That is correct: the kit ships `props` and `characters`, while an emitter-built
assembly is ruled to `props`/`foliage`.

### D6 — Tagging.

**D6a — The tag is authored at placement, by `add_asset`, in the same call that adds the payload.
RULED** (OD-2). Shipped at `add_asset.py:367-379`: tag, then size, then **state last**, so a crash
part-way through never leaves a `blockoutState` without the tag and size the sweep needs. Tag legality
is checked in-memory first (`:144-150`) — refuse, never sanitise, because the tag becomes part of the
authored prim name `<tag>_<N>`.

**D6b — An UNTAGGED `previz` placement is also refused. UNRATIFIED — implementer's call, explicitly
so.** `add_asset.py:114` makes the *tag-required* direction symmetric over `BLOCKOUT_CATEGORIES`, which
means previz inherits it. The in-source comment at `add_asset.py:105-113` says this in as many words:
*"Making this direction symmetric over the set is MY call (python-engineer), not a lead ruling."* Its
reasoning transfers verbatim from `dprims` — an untagged placeholder is invisible to
`list_blockout_tags` and unreachable by the sweep, so it is a permanent orphan whether it is one cube or
a forty-part assembly — and it is a **two-way door** whose failure mode is a loud raise, never silent
corruption. Recorded here so it is not upgraded by association with D6a.

### D7 — Provenance stamp: a previz assembly **does** carry `theatre:kitVersion`, but **nothing enforces it**. UNRATIFIED, and this is a correction of the previous revision.

Revision 2's D3 made the stamp a **placement precondition**, enforced by `ensure_dprim`'s post-condition
check. **That enforcement does not exist and cannot exist under this ruling**, because D4 routes previz
past `ensure_dprim`. What actually shipped:

- `publish_assembly.py:270-275` stamps `theatre:kitVersion` on the **`_base` layer's root prim**, via
  `write_interface_layer(paths["base"], ..., custom_string_attrs={_KIT_VERSION_ATTR: kit_version})`.
- `ensure_dprim._read_stamp` (`ensure_dprim.py:446-454`) looks for the attribute on the layer's **own
  `defaultPrim`**, i.e. on the *interface* layer. **The two do not meet.** The comment block at
  `publish_assembly.py:59-77` states this explicitly and, correctly, declines to double-stamp "just in
  case" — that would be an unasked layout change to a one-way door.
- The value is `kit_version = str((recipe or {}).get("kit_version", ""))` at `publish_assembly.py:242`.
  **A recipe without that key authors an EMPTY stamp and nothing refuses.** Note `_read_stamp`
  (`ensure_dprim.py:454`) treats `""` as absent, so an empty stamp is indistinguishable from none even
  to the reader that is bypassed.
- The `"kit_version"` key itself is **inferred, not contracted**: `publish_assembly.py:87-92` records
  that it was chosen to match `create_assembly_draft`'s return dict from the same multi-agent run —
  *"inferred alignment, NOT a ratified cross-module contract."* `create_assembly_draft.py:232,328` does
  return and record `kit_version` in the draft's `customLayerData`, and validates it no further than
  `str()`.

So the honest statement is: **the stamp is advisory today.** It is authored on a layer no shipped reader
inspects, it can legitimately be the empty string, and the mechanism revision 2 relied on to make it
load-bearing is structurally absent.

**Recommended, not ruled (this ADR's recommendation, needs a decision):** make `publish_assembly` refuse
an empty/absent `kit_version` at `publish_assembly.py:242`, alongside the other pre-write refusals at
`:186-197`. It is one raise before the first byte is written, its failure mode is loud, and it is a
two-way door. The alternative — accept the stamp as decorative — is defensible but must then be stated,
because *"the assembly records which kit vocabulary it was built from"* is otherwise a claim the code
does not keep. Do **not** resolve this by routing previz through `ensure_dprim`; that re-imports the
defect D4 removed.

### D8 — Interior layout: previz assemblies are VERSIONED, kit items and copied dprims stay FLAT. **RULED (OD-4 i + ii), SHIPPED. This AMENDS brief 46 D15.**

OD-4(ii) is *dissolved*, not answered: the studio layout exists so ingest and lookdev can consume an
asset, and nothing downstream consumes a kit item or a dprim. Brief 46 D15's requirement that the **kit**
gain `{variant}/{ver}` segments is therefore **withdrawn**.

Shipped as two path builders in one module, `_wrapper_layers.py:122-136` (Layout B, kit, flat) and
`:139-176` (Layout A, previz, versioned), sharing every `write_*` content function. `VARIANT_VALUE =
"base"` and `ASSEMBLY_VERSION = "v000"` are pinned at `:78-79` and are deliberately not parameters. The
crate filename is `_PREVIZ_CRATE_FMT = "{asset}_{variant}_geo_{version}.usd"` at `:88` → `{asset}_base_
geo_v000.usd`, which is OD-4(i) exactly; the kit's own `_KIT_CRATE_FMT = "{asset}_geo.usd"` at `:99`
keeps no variant and no version segment. `_wrapper_layers.py:85-87` marks that block as *"the ONE place
the ingest-app spelling lives."*

### D9 — The draft lives inside the eventual asset directory, and is excluded from the partial-publish gate. Two-way.

```
{RootPath}/{proj}/publish/{asset_type}/previz/{asset_name}/draft/{asset_name}_draft.usda
```

`create_assembly_draft.py:187-195`. `get_asset_path` does not address the `draft/` leaf, so the draft is
invisible to every existing caller. The publish side must know about it exactly once:
`publish_assembly.py:102` — `_PRE_EXISTING_SUBDIRS = ("draft",)` — because the partial-publish detector
walks the whole directory (`_existing_publish_files`, `:308-328`) and the draft is *always* already
there in the real flow, so without the exclusion **every first publish would refuse**. A rejected
draft's stage prim is removed; the draft layer stays on disk as the record of what was built.

### D10 — `proj_root` is a required, explicit argument on every handler in this chain, never derived. Carried unchanged.

`publish_assembly.py:170-173` (required, absolute, "never PROJECTS_ROOT_DIR, never 'T:', never
get_context()"), `add_asset.py:152-160` (required for any blockout placement; the error text names
`previz` specifically as the case where it is *"the ONLY thing that keeps the assembly's path off T:"*),
`create_assembly_draft.py:19-21`. `get_context()` still supplies `ctx.proj` only.

### D11 — Every previz call to `get_asset_path` uses keyword arguments. Carried unchanged, and it held.

`get_asset_path.py:22-24` documents the `(category, type)` parameter order against a `(type, category)`
path order as long-standing and load-bearing — **do not fix it**. A swapped positional call builds a
plausible wrong path (`.../previz/props/...`) and *cannot raise*, because both segments are free-form
strings. All three shipped previz call sites are keyword-only: `add_asset.py:303-307`,
`create_assembly_draft.py:187-191`, `_wrapper_layers.py:147-149`. The review check is a grep for a
positional call.

### D12 — `publish_assembly` reuses `ensure_dprim`'s root-collision guard rather than reimplementing it, and adds two defences of its own.

`publish_assembly.py:45` imports `_assert_no_publish_root_collision` and calls it at `:196` before the
first byte; the guard compares **file identity** `(st_dev, st_ino)` plus normalised realpaths
(`ensure_dprim.py:219-276`), not strings, because a `subst`'d or network-mapped drive can alias the two
roots. On top of that: `assert_safe_name` on both `proj_name` and `asset_name` (`:186-193`) — the
docstring at `:174-185` records that a traversing `proj_name` walked straight past the collision guard,
because that guard compares tails which matched identically on both sides — and `assert_contained` on
the resolved root dir (`:205-206`), realpaths both sides, which a joined-string check cannot do.

### D13 — Regenerating a published `previz` assembly is currently BLOCKED, not overwrite-in-place. **UNRATIFIED and DIVERGENT from brief 46 D8 — see Divergences.**

`publish_assembly.AssemblyOverwriteBlockedError` (`:105-115`) is raised when the interface layer already
exists (`:212-218`) and, separately, when the directory holds a **partial** publish — sibling layers
present, interface absent (`:228-240`). `overwrite_token` is accepted so the signature can be frozen for
downstream skills, and **never honoured** (`:141-144`, `:298`).

---

## Consequences

1. **Criterion 2 closes, and the test that proves it must now assert the widened guard, not its
   absence.** Place a published previz assembly through the shipped `add_asset` with
   `asset_category="previz"`; assert exactly one `theatre:blockoutTag`, one `list_blockout_tags` entry
   and one `plan_blockout_sweep` entry. Add the two guard cases the widening creates: a tagged `previz`
   placement **passes**, a tagged `furniture` placement still **raises**.
2. **ADR 44's freeze semantics stay clean, and the reconciling sentence revision 2 was asked to add is
   unnecessary.** `dprims` keeps exactly one meaning — a copied kit primitive that intentionally drifts
   from a newer kit (`ensure_dprim.py:1-8`, "Version drift … is INTENTIONAL, not a bug to reconcile").
   `previz` carries brief 46 D8's *opposite* policy. They no longer share a token, so nothing has to
   explain how one token means both. Under the rejected option that reconciliation was mandatory, and
   the two policies would have been indistinguishable from the path alone.
3. **`list_blockout_tags` needed a one-line widening, and the split is exactly what exposed the gap it
   closes.** `list_blockout_tags.py:57` — `_PLACEHOLDER_SEGMENTS = ("/dprims/", "/previz/")`, renamed
   from the old single-segment `_has_dprims_payload`. The comment at `:50-56` is the honest version:
   matching only `/dprims/` *"made an untagged previz assembly INVISIBLE to `untagged_dprims` — the
   detector lost coverage exactly where the category split had just put it."* This is the shape of the
   new-token cost: small, local, and loud when missed.
4. **New-token cost, as the original option table predicted — and it is NOT fully paid.** See
   Divergences, item 3. The asset-browser chip layer knows only `dprims`
   (`TheatreBlockoutKit.h:40` — `CategoryName() { return TEXT("dprims"); }`). The ingest app is external
   and unverifiable from here. `get_type_for_asset` turns out **not** to be affected at all — see
   Divergences, item 2.
5. **Doc 43's N14 does not bite, and flattening is why.** N14 ruled agent-assembled compositions
   non-sweepable in v1, because a tagged group prim has children and no payload. A **published** previz
   assembly is one prim with one payload and one tag, so `replace_payload_checked` applies unchanged.
   N14 governs *unflattened* groups on a stage, which brief 46's D2 never leaves behind.
6. **A pre-flatten draft on a stage still exposes its internal dprims**, because the placeholder
   detector walks `prim.GetPrimStack()` across the full composition. Doc 47 §8.1's prune is the fix, and
   the ordering constraint from doc 47's C16 is unchanged: `plan_blockout_sweep.py`'s state gate is a
   denylist of one, so the `draft` token must not be introduced before that gate is inverted, or a draft
   under review becomes sweepable.
7. **Nothing in this feature reads `PROJECTS_ROOT_DIR`** (D10), so the dev box's dead `J:` mapping and
   the `create_shot.py` empty-`proj_root` fallback are both irrelevant here.
8. **Draft directories accumulate** under `{...}/previz/{asset}/draft/`. Accepted: the alternative is a
   file-deleting asset-scoped tool to solve housekeeping.

---

## Divergences from the ruling's prescription, and from the previous revision

Recorded rather than papered over. **No code was changed to make this document true.**

1. **The guard is a frozenset, not a literal pair — and the *tag-required* direction was widened too.**
   The ruling prescribed *"a tag is valid iff `asset_category in {"dprims", "previz"}`"*, which is
   `add_asset.py:126` exactly. The shipped code additionally made `add_asset.py:114` symmetric over the
   same set, so **previz also requires a tag**. That second half was not ruled; it is D6b, labelled
   UNRATIFIED, and its author says so in the source.
2. **"`get_type_for_asset` must learn `previz`" is FALSE as shipped.** `get_type_for_asset.py:1-3` maps
   `asset_type` → prim-directory abbreviation (`props→prp`, `foliage→fol`, …). It never sees a
   *category*. A previz assembly's `asset_type` is `props` or `foliage` (D5), both already in the map, so
   `add_asset.py:259` resolves it correctly today with no change. The cost item was inherited verbatim
   from revision 2's `dassemblies` row, where it was wrong for the same reason. **Delete it from the
   cost list.**
3. **The asset-browser chip cost is real and OUTSTANDING.** `TheatreBlockoutKit.h:40` hardcodes `dprims`
   as the one non-catalog category; `STheatreAssetLibrary.h:123` and
   `TheatreAssetLibrarySubsystem.cpp:99` merge exactly that key into the catalog's categories. There is
   no `previz` chip. Consequence: **an emitter-published previz assembly is not placeable by drag-drop
   today — only via the agent/dispatch path calling `add_asset` directly.** That may be the right answer
   (the kit chip is backed by a shipped, static kit; a previz tree is per-project and would need a
   filesystem scan or a catalog extension), but it is a decision nobody has taken. **Recommended, not
   ruled:** treat the previz chip as a separate ticket with its own mechanism question, and do not
   reflexively clone the kit-chip code path for it.
4. **Revision 2's D3 enforcement claim is dead by mechanism, not merely reworded.** See D7. It is the
   single most important correction in this rewrite: the previous text asserted that an unstamped
   assembly *"is rejected by `ensure_dprim` and cannot be placed at all."* Under the ruling, previz never
   reaches `ensure_dprim`, so **no such rejection happens**, and the stamp is additionally written to a
   layer that reader would not read even if it did.
5. **`publish_assembly`'s overwrite docstring is now stale in one half.**
   `AssemblyOverwriteBlockedError` (`:108-112`) says the block is pending *"(a) a back-reference report
   … and (b) the reload/tmp-rename mechanics of a safe in-place replace. Neither exists yet."* Half (a)
   **now exists**: `querylib/report_asset_back_references.py` is shipped and dispatchable, grouping
   referencing prims by shot (`:1-11`). Its own header (`:51-53`) records that the `overwrite_token`
   specified by doc 47 §6.8 was **not** built, and that it deviates from §6.8 by walking layer files
   under `proj_root` rather than composing one stage — on the lead's dispatch instruction, recorded there
   as such. So the remaining blockers on D13 are the safe-replace mechanics and the token, not the
   report.
6. **Brief 46 D8's overwrite-in-place policy is DECLARED but NOT IMPLEMENTED.** The ruling's consequence
   3 says `previz` *"carries brief 46 D8's opposite policy (overwrite-in-place propagates to every
   instance, and that is correct)."* As shipped, a republish of an existing `v000` assembly is a **hard
   refusal** (D13). The category semantics the ruling relies on are therefore currently a statement of
   intent, not a behaviour. Nothing here is wrong — a refusal is the safe direction — but the ADR must
   not claim the policy is live.
7. **`get_asset_path`'s docstring is stale.** `get_asset_path.py:10-11` still names only *"'dprims' for
   blockout placeholders"*. Cosmetic; flagged so it is not later read as evidence that `previz` was
   meant to route elsewhere.

---

## Why one-way

Reduced from revision 2, because the ruling closed one of its three legs.

1. **The path shape is consumed by an external application this project does not own.** Brief D14
   (RULED) makes the ingest app the consumer of the composition layout, D16 (RULED) makes it the arbiter
   of the convention, and `_wrapper_layers.py:85-87` is the single place the ingest-app spelling lives.
   Once assemblies have been ingested from `{...}/publish/{type}/previz/{asset}/`, moving them means
   moving published files *and* whatever the ingest app has recorded about them.
2. **`previz` enters the studio's asset-path vocabulary as a new token.** That is the cost the ruling
   knowingly accepted in exchange for `dprims` keeping one meaning. It is paid in
   `theatre_py` (done, D2/consequence 3) and owed in the UE asset browser (divergence 3) and the ingest
   app (external).

**What is NOT one-way, stated so the door is not overstated:** `get_asset_path`'s public signature is
untouched, so **every existing caller stays byte-identical** (D2); the `add_asset` guard widening is a
frozenset membership test and is trivially reversible (D3); the draft location is two-way, since no
external consumer addresses it (D9); D6b, D7 and D13 are all two-way and all currently unratified.
Revision 2's third one-way leg — *"`theatre:kitVersion` on a published asset becomes a contract"* — is
**withdrawn**: under D7 it is not a contract, it is a note.

---

## Ratification checklist

Items 1–5 are **already ruled and shipped**; they are listed so the record is complete, not because they
are open. Items 6–10 are genuinely open.

1. ~~Where an assembly publishes, and under which category token.~~ **RULED 2026-09-11 (OD-1), shipped.**
2. ~~Whether `add_asset` changes.~~ **RULED — it does; widened, not weakened (D3), shipped.**
3. ~~Whether the tag is authored at placement.~~ **RULED 2026-09-11 (OD-2), shipped.**
4. ~~Whether previz assemblies are versioned and whether the kit follows.~~ **RULED 2026-09-11 (OD-4 i
   and ii); previz versioned, kit flat; brief 46 D15 amended (D8), shipped.**
5. ~~Whether previz routes through `ensure_dprim`.~~ **RULED by consequence — it does not (D4), shipped.**
6. **D6b — is an untagged `previz` placement refused?** Shipped as *yes*, on the implementer's own
   labelled judgement. Confirm or reverse; one-line change either way.
7. **D7 — does a previz assembly's `theatre:kitVersion` stamp mean anything?** Pick one: (a) enforce it
   — refuse an empty/absent `kit_version` in `publish_assembly` (this ADR's recommendation), or (b)
   accept it as advisory and stop describing it as provenance. Also ratify or replace the inferred
   `"kit_version"` recipe key (`publish_assembly.py:87-92`).
8. **D13 / brief 46 D8 — what does republishing a `v000` previz assembly do?** Today: hard refusal.
   Brief 46 D8 says overwrite-in-place. The back-reference report now exists; the safe-replace mechanics
   and the `overwrite_token` do not.
9. **Divergence 3 — how does a previz assembly reach the asset browser?** It currently does not. Decide
   the mechanism before anyone clones the kit-chip path.
10. **Doc 43's OD-B** (`PROJECTS_ROOT_DIR` addresses finished assets only), whose record is
    self-contradictory between doc 43 §4 and `43:995`, and which doc 47's OD-3 re-opens. D1 and D10 both
    depend on it.

---
---

# SUPERSEDED — the rejected `dprims` proposal (revisions 1–2, 2026-09-10)

**Everything below this line is the proposal the lead REJECTED on 2026-09-11.** It is preserved because
the reasoning was sound and the record of *why it lost* is the useful part. **Do not implement any of
it.** Where a claim below is now known to be false, it is marked inline — the text is otherwise as
written.

Its one-line summary was: *brief 46's criterion 2 requires a placed assembly to carry exactly one
`theatre:blockoutTag`, but the shipped `add_asset` raises on a tag given with any `asset_category` other
than `"dprims"`. Either the assembly publishes under `dprims` or `add_asset` changes. This ADR proposes
the former, and records the one non-obvious mechanism that makes it work with zero code change.*

## The rejected decisions

- **Old D1** — an agent-emitted assembly publishes at
  `{RootPath}/{proj}/publish/{asset_type}/dprims/{asset_name}/`, the same two outer segments as a copied
  kit primitive. **REJECTED by OD-1.**
- **Old D2** — *"`add_asset` is not modified."* **NOW FALSE AS A STATEMENT OF FACT**, not merely
  rejected as a proposal: `add_asset` *was* modified (D3 above, `add_asset.py:33,114,126,266,276,
  303-326`). This was the proposal's single decisive argument.
- **Old D3** — `publish_assembly` stamps `theatre:kitVersion`, made **load-bearing** by `ensure_dprim`'s
  post-condition, so *"an assembly with no stamp is therefore rejected by `ensure_dprim` and cannot be
  placed at all."* **DEAD BY MECHANISM.** Under the ruling previz never reaches `ensure_dprim`, so that
  enforcement does not exist; the shipped stamp also lands on the `_base` layer, which
  `ensure_dprim._read_stamp` would not inspect. Replaced by D7.
- **Old D4** — draft inside the asset directory. **SURVIVES as D9**, with the category segment changed.
- **Old D5/D6/D7** — explicit `proj_root`, keyword-only `get_asset_path` calls, reuse of the collision
  guard. **ALL SURVIVE**, as D10/D11/D12. They were never about the category token.

## The rejected proposal's alternatives table, as written

| Option | Verdict (as written in rev 2) |
|---|---|
| **A new `dassemblies` category** | **Rejected, and it is the tempting one.** It reads better — an assembly genuinely is not a copied primitive — but it costs a new token in the studio's path vocabulary that the ingest app, the asset browser's category chips, `get_type_for_asset`'s mapping and every future path consumer would have to learn, in exchange for readability. It also **reopens the `add_asset` guard**: `dassemblies` is not `dprims`, so `:89-95` raises again and the guard needs the third case D2 exists to avoid. Worse, doc 43's D4 established that the shelf category string and the path segment are the same token *by construction*; a second blockout-ish category means a second shelf chip with no shelf content |
| **The tag is authored by a separate `set_custom_string_attr` call, outside `add_asset`** | **Rejected.** It works — `set_custom_string_attr.py:17-18` is a shipped layer-explicit atomic — but it makes the tag a *second* step that can be forgotten, and doc 43's N7 exists specifically so there is no window in which an untagged dprim is on a stage. An untagged prim under a `dprims` payload path is a permanent orphan: invisible to `list_blockout_tags`' `tags` list, reported only as a rogue `untagged_dprims` entry, and never sweepable |
| **`add_asset` grows a third case** | **Rejected on blast radius.** Doc 43's W0 is emphatic that `add_asset` is load-bearing — `add_camera`, `ensure_env_assembly` and the whole skel path sit on it — and it was already modified once for the blockout feature. Every change to it risks `test_add_asset_blockout.py` and every placement path in the plugin. D1+D3 achieve the same result with **zero** modification, which is the decisive argument |
| **Publish assemblies to `T:` alongside real assets** | **Rejected.** They are `v000` — pre-publish previz-grade by D8's own provenance semantics — and doc 43's OD-B holds that `PROJECTS_ROOT_DIR` addresses finished assets. Artist write access to `T:` is also being removed (ADR 44's standing triggers). This is the option ADR 44's collision guard exists to refuse |
| **Publish under a non-`publish` sibling tree, e.g. `{RootPath}/{proj}/blockout/`** | **Rejected.** It sidesteps the category question entirely, and pays for it by putting the assembly outside every path `get_asset_path` can build — so `get_asset_path`, `ensure_dprim` and `add_asset` all stop applying and the feature needs its own parallel path resolution. That is a larger one-way door than the one it avoids |

**How that table reads after the ruling — both verdicts in row 1 are stale, in opposite directions.**

- *"It reopens the `add_asset` guard"* was scored as a **cost** of a new token. That is precisely what
  happened, deliberately, with `previz` (D3) — and it turned out to be **one frozenset and one `elif`**,
  not the blast radius the third row feared. The row-3 fear was calibrated on an era when the guard was
  a pair of literals; the widening is a set-membership test with a deterministic error string
  (`add_asset.py:43-44`) and no new placement path, no new drag-drop route.
- The cost list itself was partly wrong: **`get_type_for_asset` never needed to learn any new category**
  (divergence 2). Two of the three named consumers were real (ingest app, browser chips); the third was
  not, and it was repeated forward into the ruling's own consequence 4.
- Rows 2, 4 and 5 stand entirely, and rows 4 and 5 are the reason `previz` still lives under
  `{RootPath}/{proj}/publish/`, addressed by the same `get_asset_path`, rather than on `T:` or in a
  parallel tree.

## The rejected proposal's "Why one-way", as written

1. **The path shape is consumed by an external application this project does not own.** Brief D14
   (RULED) makes the ingest app the consumer of the composition layout, and D16 (RULED) makes it — not
   `T:`'s existing `bb3` assets — the arbiter of the convention. Once assemblies have been ingested from
   `{...}/publish/{type}/dprims/{asset}/`, moving them means moving published files *and* whatever the
   ingest app has recorded about them. *(Still true, with `previz` substituted — carried forward as
   leg 1 above.)*
2. **The category token enters the studio's asset-path vocabulary.** `dprims` is already a path segment,
   a shelf category string and a `get_asset_path` argument, and doc 43's D4 ties those three together by
   construction. **Widening its meaning to cover assemblies is cheap now and an audit later.** *(This
   sentence is the proposal's own strongest argument against itself, and the ruling acted on it.)*
3. **`theatre:kitVersion` on a published asset becomes a contract, not a note.** *(WITHDRAWN — see D7.
   It is a note.)*

## The rejected proposal's accepted costs, for the record

- *"`dprims` acquires a second meaning … That is a real semantic smear and the honest cost of this
  decision. Mitigation: the two are distinguishable at a glance … **It is not distinguishable from the
  *path* alone.**"* — the smear the ruling removed (consequence 2 above).
- The **diagnosability tax**: under old D1 every assembly placement ran
  `ensure_dprim._resolve_kit_source_dir()` and so required `THEATRE_BLOCKOUT_KIT_DIR` to be set for an
  asset with no kit source, and would report a half-written assembly directory as *"the kit item could
  not be read."* Revision 2 asked the lead to accept that. **Not incurred** — see D4.
- *"Assemblies inherit `ensure_dprim`'s never-overwrite semantics for their directory, which is the
  wrong polarity for a regenerate."* Revision 2's answer was that `publish_assembly` writes the
  published layers itself rather than routing through `ensure_dprim`. Under the ruling the whole
  question dissolves on the placement side too; what survives is D13's independent, still-open refusal.
