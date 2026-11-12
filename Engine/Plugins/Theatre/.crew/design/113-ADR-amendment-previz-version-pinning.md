# ADR 113 - Amendment to ADRs 48, 49 (and 44): previz assemblies are versioned and pinned; dprims are publish-once and content-addressed

**Status:** **PROPOSED - for the lead to ratify.** Nothing here is implemented. ADRs 44, 48, 49 and 50 are NOT
edited; this document states which of their clauses would change if it is ratified.

**Source of the decision:** brief doc 110, decision D7 (marked one-way there): *"previz assemblies: a lock per
assembly; new versions are published; scenes pin a version. This reverses 'an overwrite propagates to every placed
instance', so it amends ADRs 48-50 (unratified). dprims: publish-once and content-addressed."* Acceptance criterion 9
of the same brief: *"Placing an assembly pins a version. A new version prompts the user and never changes a placed
instance silently."*

**Provenance.** The two sentences above are the only decisions this document treats as made. Every other choice
below is **an agent proposal** (this architect's), labelled as such where it matters. No lead quote is introduced
here. Quotes from ADR 48 are the ones already recorded in ADR 48.

**Depends on:** doc 111 (store, lock and record format - parallel, not yet written). This document refers to the
store abstractly: units `scene` / `assembly` / `dprim`, numbered immutable versions (a manifest of relative path ->
sha256), a head pointer moved only by compare-and-swap, one lock per scene and per assembly, a local materialised
tree at the normal `{RootPath}` paths. Section 9 lists what this design needs from doc 111.

**Verified against source (2026-11-11, direct read):** `assetlib/publish_assembly.py`, `stagelib/_wrapper_layers.py`
(`ASSEMBLY_VERSION = "v000"` at :79, `previz_assembly_paths` at :139), `primlib/add_asset.py` (previz branch
:287-337, relative payload check :366-367), `primlib/place_assembly_draft.py`, `querylib/report_asset_back_references.py`,
`assetlib/ensure_dprim.py`, `skills/assembly-publish/SKILL.md`, ADRs 44/48/49/50, doc 105 sections 1-2.

---

## 0. Pushback on D7 itself, and why it holds

**Strongest form of the decision.** A placed assembly must compose the same geometry tomorrow as today unless a
person with the scene's lock says otherwise. In a multi-user store where scenes are fetched, checked in and rolled
back, "the asset changed under you" is indistinguishable from data corruption, and rollback of a scene is meaningless
if the geometry it references has moved on.

**The assumption it overturns.** ADR 48 consequence 2 and brief 46 D8 assumed that a republish is always wanted by
every placement ("the whole reason to overwrite one is that a human asked to change the assembly"). That is true for
one artist on one machine. It is false the moment the asker and the owners of the other scenes are different people:
the asker consents for their scene only.

**Costs D7 accepts (stated, not hidden):**
1. **Fixes do not propagate.** A broken assembly fixed in v5 stays broken in every scene nobody re-opens. Scenes held
   by someone else cannot be updated until that lock is released.
2. **Prompt fatigue.** Every scene open after a publish asks. Mitigation in section 4 (asked once per version per
   session, the same rule as the scene-format upgrade prompt).
3. **Versions accumulate on every machine** that fetches a scene pinning them. Accepted for v1 (no garbage
   collection; section 9).

**Kill-shot I looked for and did not find:** a case where a pinned placement composes *wrong* geometry silently. The
one I did find - a pinned version not present on the machine opening the scene - is a real silent failure (USD
composes an empty prim and only warns) and is closed by requirement R2 plus the open-time check in section 4. **D7
holds after scrutiny**, with that requirement as its price.

---

## 1. Clauses that change

### ADR 48 (assembly publish location and tagging)

| Clause | Current text (quoted) | Replacement |
|---|---|---|
| **D8** (interior layout) | *"`VARIANT_VALUE = "base"` and `ASSEMBLY_VERSION = "v000"` are pinned at `:78-79` and are deliberately not parameters."* | `VARIANT_VALUE = "base"` stays pinned. **The version is not a constant: each publish allocates the next number under the assembly lock** (section 3), and the whole Layout A tree is written inside a per-version directory `{asset}/v{NNN}/` (section 2). The "versioned vs flat" split itself is unchanged: previz versioned, kit and dprims flat inside their own directory. |
| **OD-4(i), as recorded in D8** | *"The crate is `{asset}_base_geo_v000.usd` under `{dept}/{variant}/{ver}/`."* (a lead ruling, verbatim *"(i) yes"*) | The crate becomes `{asset}_base_geo_v{NNN}.usd` under `{dept}/base/v{NNN}/`. **This changes the number inside a lead-ruled filename. It needs the lead's explicit ruling, not ratification by association** (open question Q1). |
| **D13** (regenerate blocked) | *"Regenerating a published `previz` assembly is currently BLOCKED, not overwrite-in-place. UNRATIFIED"* | **Resolved by D7, permanently: a published version is never overwritten, by anyone.** "Regenerate" means "publish the next version". `AssemblyOverwriteBlockedError` keeps firing for an existing version directory, and that refusal stops being "pending a ruling" and becomes the rule. |
| **Consequence 2** | *"`previz` carries brief 46 D8's *opposite* policy."* (overwrite-in-place propagates) | `previz` and `dprims` now **share** the never-changes-under-you property; they differ in that an assembly has many versions and a scene moves between them only on a user's accepted update, while a dprim has exactly one version ever. Brief 46 D8 (overwrite-in-place) is withdrawn. |
| **Divergence 6** | *"Brief 46 D8's overwrite-in-place policy is DECLARED but NOT IMPLEMENTED."* | Closed: the declared policy is withdrawn, so there is no divergence. |
| **Ratification checklist item 8** | *"what does republishing a `v000` previz assembly do?"* | Answered by D7: publishes v{N+1}; nothing already placed changes. |
| **D1, D2, D3, D4, D5, D6, D9, D10, D11, D12** | - | **Unchanged.** In particular `get_asset_path` stays unchanged (D2): it still addresses `{asset}/{asset}.usda`, and the versioned path is derived from its directory by `_wrapper_layers` (section 2). The draft stays at `{asset}/draft/`, outside every version directory (D9). |
| **D7** (`theatre:kitVersion` stamp is advisory) | - | Unchanged and still open. Not this document's question. |

CLAUDE.md's "previz = overwrite-in-place, and that overwrite propagates to every placed instance" paragraph becomes
false on ratification and must be rewritten in the same change as slice S1 (not edited here).

### ADR 49 (four-way write classification)

The four classes and every handler's class are **unchanged**: `publish_assembly` is still `write-asset` (it writes
under `publish/`). Three sentences of rationale change because their premise was "publish overwrites live geometry":

| Clause | Current text (quoted) | Replacement |
|---|---|---|
| D2 row, `assetlib.publish_assembly` | *"the single gated write in the whole feature"* | Unchanged label; note added: *it appends a new immutable version and overwrites nothing; its blast radius is "every scene that pins this asset will be offered an update", not "every placement changes".* |
| D4 ground B | *"`assetlib.publish_assembly` overwrites `v000` with **no undo**"* | **This premise is gone.** A publish no longer destroys anything, so ground B no longer applies to `publish_assembly` (it still applies to `author_kit_item`). Ground A is also weaker than written: `THEATRE_MUTATION_SCOPE = "write-asset"` is now declared in `publish_assembly.py:47` and CLAUDE.md says the generator copies it into `theatre_tools.json`. **Whether to now serve `publish_assembly` to an agent is a separate decision this amendment does not take** (Q6); it only records that D4's stated reasons have moved. |
| Consequences, *"The gate for this feature is one tool ... the single W-asset call that overwrites live geometry"* | | *"... the single W-asset call that publishes geometry other scenes can adopt."* The new consent point for changing a placed instance is the update action (section 4), which is `write-stage` and user-only. |

### ADR 50 (tool-name spelling)

**Untouched.** No tool is renamed or removed. New tools are additions (always cheap under ADR 50). The dead
`overwrite_token` parameter of `publish_assembly` is **kept, accepted and ignored** rather than removed, because ADR
50 D5's reasoning (a public identifier change breaks skills and rules silently) applies to parameters a skill names
just as much as to tool names. Its docstring changes from "pending" to "obsolete; versions are never overwritten".

### ADR 44 (dprim copy-on-first-use, relative payload)

| Clause | Current text (quoted) | Replacement |
|---|---|---|
| D2 path | *"`{RootPath}/{proj}/publish/{asset_type}/dprims/{name}/{name}.usda`"* | **New copies:** `{RootPath}/{proj}/publish/{asset_type}/dprims/{name}/{hash16}/{name}.usda`, where `hash16` is the first 16 hex characters of the store's canonical manifest hash of the copied directory (section 5). **Existing copies stay at the old path and stay readable forever** (section 6). |
| D2a never-overwrite | | **Unchanged and strengthened.** Same tmp-then-`os.replace` mechanism; the destination is now content-named, so "already present" also means "identical bytes". |
| "Never-overwrite means version drift is intentional" | | Unchanged. A scene keeps the dprim it was blocked out against, even when another machine on a different kit places the same item: they get different hashes and both coexist. |
| Consequence 7 (no catalog DB row) | | Unchanged. A store unit is not a catalog row. |
| Relative payload, post-condition assert, root-collision guard | | Unchanged. |

---

## 2. The pin: how a placement records its version

**Decision (agent proposal; one-way): the version is in the payload asset path, and nowhere else.**

```
{RootPath}/{proj}/publish/{props|foliage}/previz/{asset}/
    v{NNN}/                                   one immutable directory per published version
        {asset}.usda                          interface (variant stub -> {asset}_base.usda)
        {asset}_base.usda                     ldv:publishedVersions = ["v{NNN}"]; theatre:kitVersion
        geo/base/v{NNN}/{asset}_base_gpl_v{NNN}.usda
        geo/base/v{NNN}/{asset}_base_geo_v{NNN}.usd       the crate
        luk/base/v{NNN}/{asset}_base_luk_v{NNN}.usda
        mat/base/v{NNN}/{asset}_base_mat_v{NNN}.usda
    draft/{asset}_draft.usda                  unchanged; never inside a version directory
    {asset}.usda + geo/ luk/ mat/ ...          LEGACY ONLY: an assembly published before this change ("version 0")
```

A placement in master authors (relative, as today):

```
over/def Xform "brownstone_1" ( prepend payload = @../../../props/previz/brownstone/v004/brownstone.usda@</brownstone> )
```

**Why the path, not a stable path plus a `theatre:previz:version` attribute.** The stable path is what the local
materialised tree would refresh when a new head is fetched. A scene pointing at `{asset}/{asset}.usda` would then
compose v5 while its attribute still says v4: the attribute is a label, the path is what composes, and the only
mechanism D7 forbids (silent change) is exactly the one that keeps working. With the version in the path, what the
file says is what USD composes, every DCC sees the same thing with no Theatre resolver, and a stale or missing pin is
a missing file (detectable), not a different file (silent). No floating "latest" interface is written at the asset
root for new publishes: anything that referenced it would float.

**Why a version directory around the whole tree, rather than versioning only the top two files.** A publish must be
atomic: the ADR 44 D2a mechanism (write a sibling tmp directory, then one `os.replace`, which on Windows fails if the
destination exists) is a put-if-absent **per directory**. One directory per version also makes the store manifest
per version, the mirror's materialisation, the partial-publish check and "which version is this file" each a
directory test instead of a filename filter. The rejected alternative (root-level `{asset}_v004.usda` next to
`{asset}_v003.usda`, department folders shared) needs none of that to be impossible, and it puts files from different
versions in one directory.

**The interior keeps the studio spelling with the number changed** (`geo/base/v004/..._v004.usd`), so a consumer of
the per-department layout sees an ordinary versioned asset. The redundancy (`v004/geo/base/v004/`) is accepted to
avoid inventing a second layout for the ingest app. Whether the ingest app accepts the outer directory, and what it
makes of `ldv:publishedVersions` listing only one version, is Q1.

**Numbering (agent proposal; one-way once on disk).** The path number is the store's assembly version number, one
number not two. Legacy flat trees are version 0. New publishes start at v001. This ends the skill's rule that "v000 is
the provenance flag ... finished assets start at v001": the provenance flag becomes the `previz` category segment,
which ADR 48 already made unambiguous. That is a semantic change for the ingest app and is part of Q1.

**Paths and helpers.** `get_asset_path` is unchanged; `_wrapper_layers.previz_assembly_paths(proj_root, proj_name,
asset_type, asset_name, version)` gains a required `version` argument and derives `root_dir/v{NNN}/...` from
`get_asset_path`'s directory. `ASSEMBLY_VERSION` stops being a module constant. One formatter for `v{NNN}` lives there
(three digits; > 999 refuses loudly rather than reflowing paths).

**Relative refs and the materialised tree.** Master lives at `{RootPath}/{proj}/publish/sequences/{seq}/master/`, so
the ref is `../../../props/previz/{asset}/v{NNN}/{asset}.usda`. That only resolves if the store materialises scenes
and assemblies under the **same** `{RootPath}/{proj}/publish/` tree, and every pinned version at its own directory
(R1, R2). The ADR 44 post-condition (`author_payload_checked(..., expect_relative=True)`) is reused unchanged.

---

## 3. Publishing under the assembly lock

**Decided by D7:** one lock per assembly; publish = new version.

**Agent proposal for the mechanics:**

1. `publish_assembly` refuses unless the current user holds the assembly's lock, read from the local lock record
   (R5). In trusted-network mode this is a UI-grade check (doc 110 D6), stated as such.
2. It allocates `N = head + 1` from the locally known head (R4) and writes the whole Layout A into
   `{asset}/.tmp.v{NNN}.{pid}/`, runs today's composition post-condition (`verify_wrapped_asset`) on the tmp tree,
   then `os.replace`s it to `{asset}/v{NNN}/`. A failure leaves only a tmp directory, never a partial version.
3. Advancing the store head (compare-and-swap N-1 -> N) is the **check-in of the assembly unit**. If the CAS fails
   (someone else published v{NNN} - only possible if the lock was force-broken), the local `v{NNN}` is moved to
   `.orphaned/` and the publish reports the conflict. Who runs the check-in (in-editor Python vs the launcher) is Q3.
4. The partial-publish detector (`_existing_publish_files`) is re-scoped to one version directory. Existing
   `AssemblyOverwriteBlockedError` stays for "that version directory already exists".
5. Return value gains `version` (int) and `interface_path` points inside `v{NNN}/`.

**Drafts.** The draft (`{asset}/draft/`) is the lock holder's working state and is **not** part of any version.
`place_assembly_draft` puts a payload to that draft into a scene's master. **On another machine that payload resolves
to nothing - an empty prim, a USD warning, no error.** Proposal: scene check-in lists any `blockoutState = "draft"`
placements and warns that other users will see an empty prim; it does not refuse (a refused check-in on close would
keep the scene lock). Q4 asks whether to refuse instead.

**Tag sweep.** `plan_blockout_sweep` keys on the tag, not the version, and still never plans `draft`. A sweep
replaces the previz payload (any version) with a published `T:` asset (absolute ref); after that the prim has no pin
and is ignored by update detection. No change to the sweep.

**Blast radius shown at publish.** `report_asset_back_references` is extended to match every version of an asset
(prefix match on `previz/{asset}/`) and report per version. It only sees the local tree, so it under-counts scenes
not fetched here; the store's dependency index (R3) gives the cross-scene number. The publish prompt says "scenes that
will be offered this update", never "scenes that will change".

---

## 4. "Update available" and the update action

**Who checks (agent proposal; two-way).** Theatre, on every stage open, through the same hook that offers the
scene-format upgrade (`TheatreSceneFormat::Startup` binding each stage actor's `OnStageChanged`). It needs the
composed stage and the layer list, which only Theatre has. The launcher shows a passive badge on the scene list from
the dependency index (R3); it does not prompt.

**What is checked.**
- A new read handler `querylib.list_previz_pins(stage_path)` scans every layer of the sequence (master, every shot
  `lay` / `edits`, clips) for payload/reference arcs into `/previz/{asset}/`, and returns per asset: pinned version(s),
  prims, the layer holding each arc, whether a pinned file is present on disk, and the newest version known locally.
  A pin found in any layer other than master is reported as an anomaly (placements author payloads into master only).
- **Missing pinned version** (the one silent failure in this design): a loud persistent notification naming the
  asset, version and prims, before any prompt about updates. Never an auto-fetch from inside Theatre.

**Prompt** (once per asset version per session; "Not now" is not re-asked on shot enter):

> brownstone v4 is available. This scene uses v2 for 3 placements (brownstone_1, brownstone_2, brownstone_3).
> Size changes from 1200 x 900 x 2400 cm to 1200 x 900 x 2700 cm. [Update all] [Choose...] [Not now]

The size line comes from re-measuring both versions the way `add_asset` measures `theatre:blockoutSize`, because the
most likely surprise after an update is a placement whose per-shot instance edits now sit on a different-sized
building.

**What an update rewrites (agent proposal).**
- Granularity: **per placement prim**, with "all placements of this asset in this scene" as the default action. Never
  across scenes (each scene's lock holder consents for their scene only).
- Layer: **master**, by a layer-explicit write. The payload arc was authored there by `add_asset`; only the asset path
  string changes (prim path target `/{asset}` and every opinion on the prim stay), plus `theatre:blockoutSize` is
  re-measured. **Not shot `edits`:** the drag-goes-to-edits rule is about transforms. A per-shot version is rejected:
  payload list-ops prepended in a stronger layer ADD a second payload (double geometry), and the scene view (master +
  clips) never sees shot-layer composition arcs, so shot view and scene view would show different buildings.
- Instance edits in `edits` (per-shot transforms) are untouched and say so in the prompt.
- One undoable step and a backup of master before the write (doc 105 style). Whether the existing Python-write undo
  path covers a layer-explicit master write is unverified (slice S4 proves it).
- **Requires the scene lock.** A scene opened read-only (doc 110 D3) shows "available", with Update disabled and the
  reason ("check out this scene to update").

New handler: `stagelib.update_previz_pin(stage_path, asset_type, asset_name, to_version, prim_paths=None)` -
`write-stage`, refuses a version directory that is absent or fails `verify_wrapped_asset`, refuses a downgrade only if
`allow_older` is not set (rollback to an older version is legitimate and explicit).

---

## 5. dprims: publish-once, content-addressed

**What changes versus ADR 44.** The copy still happens on first use, still atomic, still never overwritten, still a
relative payload. What changes is the destination name and the store side:

1. `ensure_dprim` copies the kit item into a tmp directory, stamps `theatre:kitVersion` (as today), computes the
   store's canonical manifest hash over the tmp directory's final bytes (R6), then `os.replace`s it to
   `dprims/{name}/{hash16}/`. If that directory exists, it is identical by construction; success.
2. The dprim unit's identity in the store **is** that hash; its one and only version is that manifest. Check-in is
   put-if-absent.
3. **Two users converge** because the same kit bytes produce the same hash and therefore the same path: the second
   check-in is a no-op. Two users on **different** kits (a client studio on an older build, the doc 110 downgrade
   scenario) get two different directories; each scene keeps the shape it was blocked out against. The failure mode
   of hash drift (e.g. a USD version that pretty-prints the stamp differently) is a duplicate copy, never a wrong
   shape.

**Rejected: keep `dprims/{name}/` and key the unit by kit item + `kitVersion`.** Two machines whose kits differ in
bytes but not in `kitVersion` would publish different content to one path; the second check-in must then either
refuse (blocking a close) or replace the first (silently re-shaping the first user's scenes). That is the ADR 44
"must not change shape underneath it" promise broken by the sync layer instead of the kit.

**Hash length (agent proposal; one-way once on disk).** 16 hex characters (64 bits) in the path; the full sha256 is
stamped as `custom string theatre:dprim:contentHash` on the interface root, beside `theatre:kitVersion`, so the short
form is only ever a directory name.

---

## 6. Backward compatibility (doc 105)

**Version bump.** New placements author a different payload path shape (versioned previz, hashed dprims) into master:
a sequence-wide authoring convention, so `SCENE_FORMAT_VERSION`. Doc 110 D8 also moves the scene format to 3.
**Proposal: if both land in one release, one bump to 3 covering both; otherwise this takes the next integer.** Each
published version directory also stamps `customLayerData["theatre:previz:layoutVersion"] = 2` on its interface
(absent = 1 = legacy flat), so a reader can refuse an assembly layout newer than it understands.

**Existing previz placements need no rewrite.** Today's `v000` can never be overwritten (`publish_assembly` refuses),
so every existing placement is already, in effect, pinned to an immutable tree. The reader treats a payload into
`previz/{asset}/{asset}.usda` (no version directory) as **version 0, legacy**. Upgrade work:

| Item | Upgrade step | Rewrites a scene? |
|---|---|---|
| Legacy previz tree | Adopted into the store as assembly version 0 **at its legacy paths** (R7). Explicit, run by a user. | No |
| Legacy previz placement | None. Reported as "v0 (legacy)"; offered an update like any other pin once v001 exists. | No |
| Legacy dprim `dprims/{name}/` | Adopted as a dprim unit keyed by its hash, at its legacy path. | No |
| Legacy dprim **conflict** (two machines' `dprims/cube/` differ) | The second adopter's copy is re-homed to `dprims/cube/{hash16}/` and that user's scenes' payloads are rewritten. Backed up, idempotent, reported prim by prim, refused to agents. | Yes, only in this case |

**Fixtures (in the change that bumps the format):** (a) a format-2 sequence with one legacy flat previz placement:
composes byte-identically after the upgrade, `list_previz_pins` reports v0, `update_previz_pin` to v001 changes only
the payload path and `blockoutSize` in master and leaves every `edits` layer byte-identical (`ExportToString`
compare, not mtime); (b) a legacy dprim placement: adoption is idempotent on a second run; (c) the conflict re-home.

---

## 7. Agent surface

| Handler / artifact | Change | Scope | Agents |
|---|---|---|---|
| `assetlib.publish_assembly` | publishes v{N+1} under lock; returns `version`; `overwrite_token` obsolete, kept | `write-asset` (unchanged) | Unchanged by this amendment (Q6) |
| `primlib.add_asset` | previz branch payloads `v{NNN}/{asset}.usda`; new optional `previz_version` (default: newest local version, resolved to a number before authoring - the path never floats); dprim branch uses hashed path | (undeclared today) | Allowed as today |
| `assetlib.ensure_dprim` | hashed destination, full-hash stamp | - | as today |
| `querylib.report_asset_back_references` | matches every version of an asset; reports per version | `read` | Allowed |
| **new** `querylib.list_previz_pins` | section 4 | `read` | Allowed - an agent may tell the user an update exists |
| **new** `querylib.list_assembly_versions` | versions + head + lock holder, from the local store index | `read` | Allowed |
| **new** `stagelib.update_previz_pin` | section 4 | `write-stage` | **`THEATRE_AGENT_REFUSED`** - accepting an update is the user's consent for their scene, the same family as accepting a proposal or running an upgrade |
| upgrade / adoption steps | section 6 | `write-stage` | `THEATRE_AGENT_REFUSED` (doc 105 rule 4) |
| `skills/assembly-publish` | the "v000 only" section and "overwriting v000 would update every placement everywhere. That is the intended behaviour" become false; rewrite: regeneration publishes a new version, nothing placed changes, the user updates each scene | - | - |
| `skills/blockout-assembly` | pointer text only | - | - |
| `theatre_tools.json` | regenerate deliberately (CLAUDE.md: the mtime check has missed changes before) | - | - |

---

## 8. Consequences, risks, one-way doors

**One-way doors (each needs ratification on its own, not as a bundle):**
1. **The pin is the version in the payload path**, authored into every scene's master (section 2).
2. **The per-version directory layout** of a previz assembly, consumed by the external ingest app, including the
   change to the lead-ruled crate filename number (Q1).
3. **Version numbering**: path number = store version number; legacy = 0; new publishes start at v001.
4. **The dprim path gains a content-hash directory**, and the 16-character length.
5. **The scene-format bump** and the `theatre:previz:layoutVersion` stamp.

**Two-way (defaults chosen, cheap to change):** who checks for updates; prompt wording and frequency; update
granularity; the draft-placement warning vs refusal; agent refusal of the update action.

**Risks:**
- **Missing pinned version on a machine** = empty prim with a USD warning only. Closed only if R2 (fetch the
  dependency closure) and the open-time check both exist. Without R2 this design is worse than today.
- **Draft placements in a checked-in scene** resolve to nothing elsewhere (section 3, Q4).
- **Instance edits on a resized version** may look wrong after an update; the prompt shows the size change.
- **Disk growth** from immutable versions; no collection in v1.
- **Stale local head**: Theatre may offer v4 when v5 exists on the server. Harmless (pins are explicit); the next fetch
  corrects it.
- `utils/layer_registry` pinning: a layer of a version directory is immutable, so pinning cannot go stale for it.
  Master after an update is the same live object; no reload is needed.

---

## 9. Requirements this places on doc 111 (store)

- **R1** Scenes, assemblies and dprims materialise under the same `{RootPath}/{proj}/publish/` tree, so relative refs
  between them resolve.
- **R2** Assemblies are materialised **by version at distinct paths** (`v{NNN}/`), never "head at a stable path"; a
  materialised version is never rewritten. **Fetching a scene fetches its dependency closure** (every pinned assembly
  version and dprim).
- **R3** Each scene version records its dependencies (assembly@version, dprim@hash), computed at check-in; the store
  can answer "which scene heads pin assembly X, by version" without fetching those scenes.
- **R4** Per-unit version list and head readable locally, offline, from the last fetch.
- **R5** Lock holder for an assembly readable locally (user, machine, since).
- **R6** One canonical manifest-hash definition, reused as the dprim identity.
- **R7** A unit can be adopted at legacy paths (its materialised path is recorded, not derived from its id).
- **R8** No garbage collection of any version referenced by any scene version still in history (rollback needs it).

---

## 10. Open questions for the lead (each with a proposed default)

| # | Question | Proposed default | Why |
|---|---|---|---|
| Q1 | Accept the per-version directory and `_v{NNN}` interior names, replacing the ruled `_v000` crate name, and `previz` (not `v000`) as the provenance flag? Needs the ingest-app owner too. | Yes | The only layout where a publish is one atomic directory rename and a pin is one path; the interior spelling stays the studio's. |
| Q2 | Scene-format bump: share 3 with doc 110 D8, or take its own number? | Share 3 if same release | One upgrade prompt for one release. |
| Q3 | Who checks in an assembly version (moves the head): in-editor Python calling the store, or the launcher? | Launcher, triggered from Theatre | Keeps the store/transport package out of the editor's Python (doc 110 D11: it targets the launcher's Python 3.13). |
| Q4 | A scene with draft placements: warn at check-in, or refuse? | Warn | Refusing keeps the scene lock on close, which doc 110 D5 treats as a failure state. |
| Q5 | Default update action: all placements of the asset in the scene, or ask per placement? | All, with "Choose..." | One asset is normally one look; per-placement is the exception. |
| Q6 | With "publish overwrites" gone, should `publish_assembly` now be served to agents (ADR 49 D4)? | Not in this change | Separate decision; this amendment only records that D4's stated grounds moved. |
| Q7 | Pin a placement to the newest local version when the user did not choose one? | Yes, resolved to a number before authoring | The path must never float; asking every placement is fatigue. |

---

## 11. Proposed slices

| Slice | What | Discipline | Size | Depends on | Criterion 9 |
|---|---|---|---|---|---|
| S1 | Versioned Layout A, `publish_assembly` publishes v{N+1} atomically under lock, partial-publish check per version, docstrings | python | M | Q1, R4, R5 | "new versions are published" |
| S2 | `add_asset` pins (versioned path, `previz_version`), `list_previz_pins`, `list_assembly_versions`, `report_asset_back_references` per version | python | M | S1 | "placing an assembly pins a version" |
| S3 | `update_previz_pin` (master-only rewrite, re-measure size, backup, agent-refused) | python | S | S2 | update on accept only |
| S4 | On-open check, missing-version alarm, prompt, read-only gating, one undo step | unreal | M | S2, S3, R4 | "prompts the user" |
| S5 | Content-addressed dprims in `ensure_dprim` | python | S | R6 | (dprim half of D7) |
| S6 | Format bump, legacy adoption, dprim conflict re-home, the three fixtures | python + unreal | M | S1-S5, Q2, R7 | "never changes a placed instance silently" (old scenes) |
| S7 | "Never silent" tests: fetching / materialising v{N+1} leaves a placed instance's composed bound and every layer byte-identical; update changes only master's payload path + size | qa | M | S1-S3 | "never changes a placed instance silently" |
| S8 | Skills rewrite (`assembly-publish`, `blockout-assembly`), CLAUDE.md previz paragraph, regenerate `theatre_tools.json` | python / docs | S | S1-S3 | agent surface matches behaviour |
