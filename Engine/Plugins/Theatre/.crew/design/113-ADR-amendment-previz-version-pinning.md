# ADR 113 - Amendment to ADRs 48, 49 (and 44): previz assemblies are versioned and pinned; dprims are publish-once and content-addressed

**Status:** BUILT in theatre_py and showsync (slices B4 and C3, 2026-11-18 and 2026-11-19) and **OFF** in Theatre 4.0.0.
Updated 2026-11-20 to match Theatre 4.0.0. Ratification: the dprim change (section 5) was accepted by the lead on
2026-11-19 ("ok on the dprim change", which amends ADR 44). The rest of this ADR is **still PROPOSED** for the lead to
ratify as a whole. ADRs 44, 48, 49 and 50 are NOT edited; this document states which of their clauses change.

**What "OFF" means.** The versioned layout, the versioned pin and the content-addressed dprim path are written only when
`stagelib/_wrapper_layers.previz_versioned_layout_enabled()` is true. That is **two** switches, both required:

1. `PREVIZ_VERSIONED_LAYOUT_ON` (a constant in `_wrapper_layers.py`), currently **False**. The main agent added it
   (2026-11-18) so that the scene-format-3 flip would not also turn this on. C3 did not flip it.
2. `utils.scene_format.SCENE_FORMAT_VERSION >= 3`, currently **true** (3 since 4.0.0).

So in 4.0.0 placement, `publish_assembly` and `ensure_dprim` behave exactly as before this ADR (flat `v000`, flat dprims).
The two read handlers (`list_previz_pins`, `list_assembly_versions`) work at any time. `update_previz_pin` **refuses** while
the switch is off ("this Theatre does not write versioned previz pins yet").

**Not safe to flip yet** (doc 115 section 21). It needs, first:

- **D2**, the editor's update-on-open check: a loud missing-pin alarm, the update prompt, and one undo step for an update.
- **D3**, adoption of existing trees: legacy previz as a version, legacy dprims, and the dprim conflict re-home. D3 must skip
  the 16-hex subfolders that hashed dprims leave inside `dprims/{name}/` (section 6).
- **Store wiring**: committing assembly versions and recording scene dependencies. Nothing calls the store from Theatre or
  from `publish_assembly` yet. Without it another machine gets an empty prim for a pinned version it does not have.

**Source of the decision:** brief doc 110, decision D7 (marked one-way there): *"previz assemblies: a lock per
assembly; new versions are published; scenes pin a version. This reverses 'an overwrite propagates to every placed
instance', so it amends ADRs 48-50 (unratified). dprims: publish-once and content-addressed."* Acceptance criterion 9
of the same brief: *"Placing an assembly pins a version. A new version prompts the user and never changes a placed
instance silently."*

**Provenance.** The two sentences above are the only decisions this document treats as made, plus the 2026-11-19 dprim
acceptance. Every other choice below is **an agent proposal**, labelled where it matters. Quotes from ADR 48 are the ones
already recorded in ADR 48.

**Verified against source on 2026-11-20:** `assetlib/publish_assembly.py`, `assetlib/ensure_dprim.py`,
`stagelib/_wrapper_layers.py`, `stagelib/update_previz_pin.py`, `querylib/list_previz_pins.py`,
`querylib/list_assembly_versions.py`, `querylib/report_asset_back_references.py`, `primlib/add_asset.py`,
`utils/content_digest.py`, `utils/sync_lock.py`, and showsync `worktree/publish.py`, `store/commit.py`.

The original design text was checked against source on 2026-11-11. Where building it showed the text was wrong or silent,
each section below has an **As built** note.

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
   session, the same rule as the scene-format upgrade prompt). Not built yet (D2).
3. **Versions accumulate on every machine** that fetches a scene pinning them. Accepted for v1 (no garbage
   collection; section 9).

**Kill-shot I looked for and did not find:** a case where a pinned placement composes *wrong* geometry silently. The
one I did find - a pinned version not present on the machine opening the scene - is a real silent failure (USD
composes an empty prim and only warns) and is closed by requirement R2 plus the open-time check in section 4. **D7
holds after scrutiny**, with that requirement as its price. As of 4.0.0 neither half of that price is built (no
dependency fetch, no on-open check), which is exactly why the switch stays off.

---

## 1. Clauses that change

### ADR 48 (assembly publish location and tagging)

| Clause | Current text (quoted) | Replacement |
|---|---|---|
| **D8** (interior layout) | *"`VARIANT_VALUE = "base"` and `ASSEMBLY_VERSION = "v000"` are pinned at `:78-79` and are deliberately not parameters."* | `VARIANT_VALUE = "base"` stays pinned. **The version is not a constant: each publish allocates the next number** (section 3), and the whole Layout A tree is written inside a per-version directory `{asset}/v{NNN}/` (section 2). The "versioned vs flat" split itself is unchanged: previz versioned, kit and dprims flat inside their own directory. As built: the constant is now `LEGACY_ASSEMBLY_VERSION = "v000"`, used only by the legacy layout. |
| **OD-4(i), as recorded in D8** | *"The crate is `{asset}_base_geo_v000.usd` under `{dept}/{variant}/{ver}/`."* (a lead ruling, verbatim *"(i) yes"*) | The crate becomes `{asset}_base_geo_v{NNN}.usd` under `{dept}/base/v{NNN}/`. **This changes the number inside a lead-ruled filename. It needs the lead's explicit ruling, not ratification by association** (open question Q1). Built as proposed, behind the switch. |
| **D13** (regenerate blocked) | *"Regenerating a published `previz` assembly is currently BLOCKED, not overwrite-in-place. UNRATIFIED"* | **Resolved by D7, permanently: a published version is never overwritten, by anyone.** "Regenerate" means "publish the next version". `AssemblyOverwriteBlockedError` keeps firing for an existing version directory. |
| **Consequence 2** | *"`previz` carries brief 46 D8's *opposite* policy."* (overwrite-in-place propagates) | `previz` and `dprims` now **share** the never-changes-under-you property; they differ in that an assembly has many versions and a scene moves between them only on a user's accepted update, while a dprim has exactly one version ever. Brief 46 D8 (overwrite-in-place) is withdrawn. |
| **Divergence 6** | *"Brief 46 D8's overwrite-in-place policy is DECLARED but NOT IMPLEMENTED."* | Closed: the declared policy is withdrawn, so there is no divergence. |
| **Ratification checklist item 8** | *"what does republishing a `v000` previz assembly do?"* | Answered by D7: publishes v{N+1}; nothing already placed changes. |
| **D1-D6, D9-D12** | - | **Unchanged.** `get_asset_path` stays unchanged (D2): it still addresses `{asset}/{asset}.usda`, and the versioned path is derived from its directory by `_wrapper_layers`. The draft stays at `{asset}/draft/`, outside every version directory (D9). The draft crate keeps its `_v000` name. |
| **D7** (`theatre:kitVersion` stamp is advisory) | - | Unchanged and still open. |

CLAUDE.md's "previz = overwrite-in-place, and that overwrite propagates to every placed instance" paragraph is superseded
by its own "Superseded by doc 113 / slice B4" note, which is accurate for 4.0.0: the overwrite was never built
(`publish_assembly` refuses an existing `v000`), and the versioned layout is built but off.

### ADR 49 (four-way write classification)

The four classes and every handler's class are **unchanged**: `publish_assembly` is still `write-asset`. Three sentences of
rationale change because their premise was "publish overwrites live geometry":

| Clause | Current text (quoted) | Replacement |
|---|---|---|
| D2 row, `assetlib.publish_assembly` | *"the single gated write in the whole feature"* | Unchanged label; note added: *it appends a new immutable version and overwrites nothing; its blast radius is "every scene that pins this asset will be offered an update", not "every placement changes".* |
| D4 ground B | *"`assetlib.publish_assembly` overwrites `v000` with **no undo**"* | **This premise is gone.** A publish no longer destroys anything, so ground B no longer applies to `publish_assembly` (it still applies to `author_kit_item`). Whether to now serve `publish_assembly` to an agent is a separate decision (Q6). |
| Consequences, *"The gate for this feature is one tool ... the single W-asset call that overwrites live geometry"* | | *"... the single W-asset call that publishes geometry other scenes can adopt."* The new consent point for changing a placed instance is the update action (section 4), which is `write-stage` and user-only. |

### ADR 50 (tool-name spelling)

**Untouched.** No tool is renamed or removed. The dead `overwrite_token` parameter of `publish_assembly` is **kept,
accepted and ignored**, because a public identifier change breaks skills and rules silently.

### ADR 44 (dprim copy-on-first-use, relative payload)

| Clause | Current text (quoted) | Replacement |
|---|---|---|
| D2 path | *"`{RootPath}/{proj}/publish/{asset_type}/dprims/{name}/{name}.usda`"* | **New copies** (when the switch is on): `{RootPath}/{proj}/publish/{asset_type}/dprims/{name}/{hash16}/{name}.usda`, where `hash16` is the first 16 hex characters of the **content digest** of the copied directory's final bytes (section 5). **Existing copies stay at the old path and stay readable forever** (section 6). |
| D2a never-overwrite | | **Unchanged and strengthened.** Same tmp-then-`os.replace` mechanism; the destination is content-named, so "already present" also means "identical bytes". An existing `{hash16}/` that no longer holds the bytes it is named for raises instead of being reused. |
| "Never-overwrite means version drift is intentional" | | Changed in effect (**accepted by the lead 2026-11-19**): new placements always write the hashed path, so the "frozen copy" is **per placement, not per project**. After a kit update, new placements get the new kit and old ones keep theirs. |
| Consequence 7 (no catalog DB row) | | Unchanged. A store unit is not a catalog row. |
| Relative payload, post-condition assert, root-collision guard | | Unchanged. |

---

## 2. The pin: how a placement records its version

**Decision (agent proposal; one-way): the version is in the payload asset path, and nowhere else.**

```
{RootPath}/{proj}/publish/{props|foliage}/previz/{asset}/
    v{NNN}/                                   one immutable directory per published version
        {asset}.usda                          interface (variant stub -> {asset}_base.usda)
                                              customLayerData theatre:previz:layoutVersion = 2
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

**A pin is the version in the payload path only.** The earlier idea of also authoring `theatre:previz:manifestSha256` was
**not built** (decision: main agent, 2026-11-19, doc 115 section 21). It can be added later without breaking anything, and
theatre_py has no store manifest hash to put there. Reconciliation 2 in doc 115 section 5 is amended accordingly.

**Why the path, not a stable path plus a `theatre:previz:version` attribute.** The stable path is what the local
materialised tree would refresh when a new head is fetched. A scene pointing at `{asset}/{asset}.usda` would then
compose v5 while its attribute still says v4: the attribute is a label, the path is what composes. With the version in
the path, what the file says is what USD composes, every DCC sees the same thing with no Theatre resolver, and a stale
or missing pin is a missing file (detectable), not a different file (silent). No floating "latest" interface is written
at the asset root for new publishes.

**Why a version directory around the whole tree.** A publish must be atomic. The ADR 44 D2a mechanism (write a sibling
tmp directory, then one `os.replace`, which on Windows fails if the destination exists) is a put-if-absent **per
directory**. One directory per version also makes the store manifest per version, the partial-publish check and "which
version is this file" each a directory test instead of a filename filter. The interior keeps the studio spelling with the
number changed, so a consumer sees an ordinary versioned asset. The redundancy (`v004/geo/base/v004/`) is accepted to
avoid inventing a second layout for the ingest app. Whether the ingest app accepts it is Q1 (still open).

**Numbering (agent proposal; one-way once on disk).** The path number is the store's assembly version number, one number
not two. New publishes start at v001. `v000` is never a directory: `parse_assembly_version_dir("v000")` returns None. This
ends the skill's old rule that "v000 is the provenance flag": the provenance flag becomes the `previz` category segment.
That is a semantic change for the ingest app (Q1).

**Unresolved against the store.** The legacy flat tree was to be "version 0". The store's version numbers start at 1:
`head/000001` is the first record and `commit(require_version=)` refuses a number below 1 (`showsync/store/commit.py`).
So the legacy tree cannot be committed as store version 0. D3 must either adopt it as store version 1 at its legacy path
(breaking "path number = store number" for that one version) or keep legacy outside the store's numbering. See section 6.

**Paths and helpers (as built).** `get_asset_path` is unchanged. In `_wrapper_layers`: `previz_assembly_root`,
`previz_assembly_versions(root_dir)` (0 for a legacy flat tree, then every `v{NNN}`), `previz_version_paths`,
`previz_interface_path`, `format_assembly_version` (three digits; above 999 refuses loudly, `MAX_ASSEMBLY_VERSION`),
`read_previz_layout_version` (absent = 1), and `resolve_previz_pin(root_dir, asset, requested=None)`.
`resolve_previz_pin` never falls back: an absent version, a newest version whose interface is missing (a half-materialised
tree), or a layout newer than `PREVIZ_LAYOUT_VERSION` (2) raises `PrevizPinError` before anything is authored.

**Relative refs and the materialised tree.** The ref `../../../props/previz/{asset}/v{NNN}/{asset}.usda` only resolves if
the store materialises scenes and assemblies under the **same** `{RootPath}/{proj}/publish/` tree, with each pinned
version at its own directory (R1, R2). The ADR 44 post-condition (`author_payload_checked(..., expect_relative=True)`) is
reused unchanged.

---

## 3. Publishing

**Decided by D7:** one lock per assembly; publish = new version.

**As built (`assetlib/publish_assembly.py`, `_publish_versioned`):**

1. **Lock.** `utils/sync_lock.unit_lock_state` reads the lock from `{asset}/.theatre_sync/checkout.json`. The module is a
   copy of showsync's `decide` rule, because the editor's Python 3.11 cannot import showsync (3.13).
   - An assembly with **no** `.theatre_sync/` directory is unmanaged and publishes.
   - A managed assembly needs the lock, else `AssemblyLockError` ("check the assembly out in the launcher").
   - **Until Theatre has a user identity (slice D1) a managed assembly always refuses.** In trusted-network mode this is a
     UI-grade check (doc 110 D6).
2. **Number.** `next_assembly_version`: one above every version this machine knows (local `v{NNN}` directories, a legacy
   flat tree counting as 0, and the `base_version` of the held checkout). A number is never reused, so a version published
   here and never committed still moves N on.
3. **Atomic write.** The whole Layout A tree goes into `{asset}/.tmp.v{NNN}.{pid}.{id}/`, `verify_wrapped_asset` runs on
   the staged tree, then one rename to `{asset}/v{NNN}/`. A failure deletes the staging directory; a version never
   half-exists. The tree is re-verified at its final path.
4. **Overwrite.** An existing `v{NNN}` directory raises `AssemblyOverwriteBlockedError`. With the switch off the legacy
   behaviour holds: a v000 tree already there is refused, `overwrite_token` is ignored, `overwrote` is always False.
5. **Return value** gains `version`, `version_dir`, `layout_version`, `lock` (`{access, reason, managed, base_version, unit}`)
   and `store_commit`.
6. **The store commit is not done by `publish_assembly`.** For a managed assembly it returns
   `store_commit = {unit, version, parent, version_dir}` for the launcher to commit (Q3 default: launcher, triggered from
   Theatre). `showsync.worktree.publish.publish_assembly_version` is the commit: it claims **exactly** version N or raises
   `VersionUnavailable` (the caller then publishes again at the next free number). The original proposal said a failed
   commit moves the local version directory to `.orphaned/`; that handling is **not** in `publish_assembly_version`
   (it is the launcher's, not built). Nothing in Theatre calls it yet.
7. The unit name is `{proj}/assembly/{asset_type}/{asset}`.

**Drafts.** The draft (`{asset}/draft/`) is the lock holder's working state and is not part of any version.
`place_assembly_draft` puts a payload to that draft into a scene's master. **On another machine that payload resolves to
nothing - an empty prim, a USD warning, no error.** Proposal: scene check-in lists any `blockoutState = "draft"`
placements and warns; it does not refuse (Q4). Not built (check-in is not wired).

**Tag sweep.** `plan_blockout_sweep` keys on the tag, not the version, and still never plans `draft`. No change.

**Blast radius.** `report_asset_back_references` returns `by_version`: `{label: {by_shot, prims, count}}` per version,
where each placement is attributed to the **version interface its payload targets** (`v000` for the legacy flat tree). The
top-level `prims` / `count` are the union over versions. It scans the local tree only and reports `session_layers` and
`may_undercount` as before, so it under-counts scenes not fetched here. The store's dependency index (R3) will give the
cross-scene number when the store is wired. The prompt must say "scenes that will be offered this update", never "scenes
that will change".

---

## 4. "Update available" and the update action

**Who checks (agent proposal; two-way).** Theatre, on every stage open, through the same hook that offers the
scene-format upgrade (`TheatreSceneFormat::Startup`). The launcher shows a passive badge from the dependency index (R3).
**The on-open check, the prompt and the missing-pin alarm are D2 and are not built.**

**What is checked (built as read handlers).**

- `querylib.list_previz_pins(stage_path)` (read) scans every layer of the sequence for payload / reference arcs into
  `/previz/{asset}/` and returns per asset `pinned_versions`, `newest_local`, `update_available`, and `missing_pins` (a
  placement whose pinned version is not on this machine: it composes as an empty prim). A pin in a layer other than master
  is reported as an anomaly. Scan helper: `querylib/_previz_pin_scan.py`.
- `querylib.list_assembly_versions(proj_root, proj_name, asset_type, asset_name)` (read) returns the versions, the newest,
  `versioned_layout_enabled`, `store_head` and `pending_commit` (versions above the head), and the lock holder.
- **No local store index exists.** The head and the lock come from `checkout.json` (`base_version`, holder); a version
  published here and not yet committed is "pending". (The original text assumed a local store index, R4 / R5.)

**Prompt (D2, not built; once per asset version per session, "Not now" is not re-asked on shot enter):**

> brownstone v4 is available. This scene uses v2 for 3 placements (brownstone_1, brownstone_2, brownstone_3).
> Size changes from 1200 x 900 x 2400 cm to 1200 x 900 x 2700 cm. [Update all] [Choose...] [Not now]

**What an update rewrites (built as `stagelib.update_previz_pin`).**

```
update_previz_pin(stage_path, asset_type, asset_name, to_version, prim_paths=None, allow_older=False)
```

- `write-stage` and `THEATRE_AGENT_REFUSED`: accepting an update is the user's consent for their scene. It raises
  `ValueError` while the versioned layout is off (the 4.0.0 default).
- Granularity: per placement prim, all placements of the asset by default. Never across scenes.
- Layer: **master**, by a layer-explicit write. Only the asset path string changes (the prim path target and every opinion
  on the prim stay), plus `theatre:blockoutSize` is re-measured. Not shot `edits`: payload list-ops prepended in a stronger
  layer ADD a second payload (double geometry), and the scene view (master + clips) never sees shot-layer arcs.
- **`allow_older`.** Moving a placement to an older version than it pins is refused unless `allow_older=True`. Rollback to
  an older version is legitimate and explicit.
- Refuses an absent version directory or one that fails `verify_wrapped_asset`.
- **Backup, no save.** Master is backed up first to `{seq}/.theatre_backup/<UTC>/master/` with an
  `update_previz_pin.json` note, then edited **in memory**; the handler does not save. The result has `saved: False`.
- **Lock.** It checks the scene lock only when the sequence has `.theatre_sync/` (an unmanaged scene is writable). D1
  should take that over.
- **Undo is not built.** The original text said "one undoable step". The editor wrapping the call in one undo step is D2.
  Whether the existing Python-write undo path covers a layer-explicit master write is unverified.
- Instance edits in `edits` (per-shot transforms) are untouched.
- A scene opened read-only shows "available" with Update disabled (D2, not built).

---

## 5. dprims: publish-once, content-addressed

**What changes versus ADR 44.** The copy still happens on first use, still atomic, still never overwritten, still a
relative payload. What changes is the destination name and the store side. **Accepted by the lead 2026-11-19.**

**As built (`assetlib/ensure_dprim.py`, `_ensure_content_addressed`, when the switch is on):**

1. Copy the kit item into `dprims/{name}/.tmp.{pid}.{id}/` (a sibling inside `{name}`, so the rename is on one volume),
   stamp `theatre:kitVersion` (as today), verify.
2. Compute the **content digest of the staged directory's final bytes**: sha256 of the canonical JSON
   `{"format": 1, "files": [{"path", "sha256", "size"}, ...]}` over every kept file, sorted by path
   (`utils/content_digest.py`; a copy of showsync's `content_digest`, with the same golden vector). `.theatre_sync`,
   `.orphaned` and `.theatre_backup` are excluded.
3. Rename it to `dprims/{name}/{hash16}/` (`hash16` = the first 16 hex digits; `DPRIM_HASH_LEN = 16`). If that directory
   exists it is **verified** to hold the same full digest, else the call raises. The returned dict gains `content_hash`
   (full sha256) and `unit` (`{proj}/dprim/{asset_type}/{name}/{hash16}`).
4. The dprim's store unit has **three** name segments, `{proj}/dprim/{asset_type}/{name}/{hash16}`, and one valid
   version, `head/000001`, committed put-if-absent **without a lock** (`publish_dprim`). Doc 111 section 10.4 is updated.
5. **Two users converge** because the same kit bytes give the same hash and path; the second publish is a no-op. Two users
   on **different** kits get different directories and different units; each scene keeps the shape it was blocked out
   against. The failure mode of hash drift is a duplicate copy, never a wrong shape.

**Two things this section used to say that are not as built:**

- **Stamp vs hash.** The original text hashed the final bytes **and** stamped the full sha256 as
  `custom string theatre:dprim:contentHash` on the interface root. That is circular: stamping changes the bytes being
  hashed. **No `theatre:dprim:contentHash` is authored.** The directory name carries the short hash; the full digest is
  recomputed from the directory when needed.
- **R6, "the store's canonical manifest hash".** The dprim identity is **not** the manifest hash. The unit name holds the
  hash, so the manifest (which contains the unit name) cannot be what is hashed. The identity is the content digest above.
  A dprim's manifest hash is a different number and is only a blob address.

**Rejected: keep `dprims/{name}/` and key the unit by kit item + `kitVersion`.** Two machines whose kits differ in bytes
but not in `kitVersion` would publish different content to one path; the second check-in must then either refuse or
replace the first. That breaks the ADR 44 promise ("must not change shape underneath it") through the sync layer.

**Hash length (one-way once on disk).** 16 hex characters (64 bits) in the path.

**Cost.** With the switch on, `ensure_dprim` copies and hashes the kit item on **every** placement, so a big batch is
slower. Unmeasured.

---

## 6. Backward compatibility (doc 105)

**Version bump.** New placements author a different payload path shape (versioned previz, hashed dprims) into master: a
sequence-wide authoring convention. Doc 105 ties that to a scene-format bump, and doc 110 D8 moved the scene format to 3.
The decision (doc 115 section 21, main agent): **previz does not share the scene-format bump.** It has its own switch and
its own stamp, `customLayerData["theatre:previz:layoutVersion"] = 2` on each published version's interface (absent = 1 =
legacy), written from B4 on, one-way per version because a published version is immutable. A reader refuses a layout
newer than it understands (`resolve_previz_pin`). Published versions are staged in `.tmp.v{NNN}.*`, verified, then renamed.

**Existing previz placements need no rewrite.** Today's `v000` can never be overwritten (`publish_assembly` refuses), so
every existing placement is already, in effect, pinned to an immutable tree. A payload into `previz/{asset}/{asset}.usda`
(no version directory) is **legacy, "version 0"** as far as `add_asset`, `list_previz_pins`, `list_assembly_versions` and
`report_asset_back_references` are concerned (they report it as `v000`). `add_asset` **refuses to place an assembly that
has versioned publishes** unless `previz_version` is given (with the switch off, only `previz_version=0` is accepted); it
will not silently pin the oldest geometry.

**Upgrade work: NOT BUILT (D3).**

| Item | Upgrade step | Rewrites a scene? | State |
|---|---|---|---|
| Legacy previz tree | Adopted into the store as an assembly version **at its legacy paths** (R7). Explicit, run by a user | No | Not built. And the store's versions start at 1, so "adopted as version 0" cannot be committed as written (section 2) |
| Legacy previz placement | None. Reported as v0 (legacy); offered an update once v001 exists | No | Reporting built (C3) |
| Legacy dprim `dprims/{name}/` | Adopted as a dprim unit keyed by its hash, at its legacy path | No | Not built. **The legacy directory now also contains the hashed sub-units** (`dprims/{name}/{hash16}/`) that B4 writes when the switch is on, and `content_digest` does not exclude them. **D3 adoption must skip 16-hex subdirectories**, or it would hash and upload every newer dprim inside the legacy one |
| Legacy dprim **conflict** (two machines' `dprims/cube/` differ) | The second adopter's copy is re-homed to `dprims/cube/{hash16}/` and that user's scenes' payloads are rewritten. Backed up, idempotent, reported prim by prim, refused to agents | Yes, only here | Not built |

**Fixtures.** (a) A format-2 sequence with one legacy flat previz placement: composes byte-identically after the upgrade,
`list_previz_pins` reports v0, `update_previz_pin` to v001 changes only the payload path and `blockoutSize` in master and
leaves every `edits` layer byte-identical (`ExportToString` compare, not mtime). **This fixture assumes D3** (an upgrade
step that does not exist yet). C3 tests the pin and update parts against a hand-built tree. (b) A legacy dprim placement:
adoption is idempotent on a second run (D3). (c) The conflict re-home (D3). Old layouts (flat `v000`, `dprims/{name}/`)
still read; fixture tests for both exist in theatre_py.

---

## 7. Agent surface (as built)

| Handler / artifact | Change | Scope | Agents |
|---|---|---|---|
| `assetlib.publish_assembly` | with the switch on: publishes v{N+1}, returns `version` and `store_commit`; `overwrite_token` ignored | `write-asset` (unchanged) | Unchanged by this amendment (Q6) |
| `primlib.add_asset` | previz branch payloads `v{NNN}/{asset}.usda`; new optional `previz_version` (default: newest local version, resolved to a number before authoring - the path never floats); dprim branch uses the hashed path. The `blockoutTag` guard was widened, not weakened (`dprims` and `previz`) | (undeclared) | Allowed as today |
| `assetlib.ensure_dprim` | hashed destination (switch on); returns `content_hash` and `unit` | - | as today |
| `querylib.report_asset_back_references` | `by_version`, per version interface | `read` | Allowed |
| **new** `querylib.list_previz_pins` | section 4 | `read` | Allowed - an agent may tell the user an update exists |
| **new** `querylib.list_assembly_versions` | versions, head, pending, lock holder, `versioned_layout_enabled` | `read` | Allowed |
| **new** `stagelib.update_previz_pin` | section 4 | `write-stage` | **`THEATRE_AGENT_REFUSED`** |
| adoption steps | section 6 | `write-stage` | **Not built** |
| `skills/assembly-publish` (theatre_py) | branches on `versioned_layout_enabled` | - | Rewritten in C3 |
| `skills/blockout-assembly` | pointer text only | - | - |
| `theatre_tools.json` | 270 -> 272 tools (`list_previz_pins`, `list_assembly_versions`; `add_asset` gains `previz_version`) | - | Regenerated by the main agent |

The plugin's own copy `.claude/skills/assembly-publish/SKILL.md` is the older text (no `versioned_layout_enabled`, no
`previz_version`). It is correct for 4.0.0 behaviour (switch off) but out of step with the theatre_py copy.

---

## 8. Consequences, risks, one-way doors

**One-way doors (each needs ratification on its own, not as a bundle):**
1. **The pin is the version in the payload path**, authored into every scene's master (section 2).
2. **The per-version directory layout**, consumed by the external ingest app, including the change to the lead-ruled crate
   filename number (Q1).
3. **Version numbering**: path number = store version number; new publishes start at v001. (Legacy-as-version-0 is
   unresolved, section 2.)
4. **The dprim path gains a content-hash directory**, 16 characters long. **Accepted 2026-11-19.**
5. **`theatre:previz:layoutVersion = 2`** on published interfaces.

**Two-way:** who checks for updates; prompt wording and frequency; update granularity; the draft-placement warning vs
refusal; agent refusal of the update action; the second switch itself.

**Risks:**
- **Missing pinned version on a machine** = empty prim with a USD warning only. Closed only if R2 (fetch the dependency
  closure) and the open-time check both exist. **Neither is built**, so with the switch on this design would be worse than
  today.
- **Draft placements in a checked-in scene** resolve to nothing elsewhere (section 3, Q4).
- **Instance edits on a resized version** may look wrong after an update; the prompt shows the size change.
- **Disk growth** from immutable versions; no collection in v1.
- **Stale local head**: Theatre may offer v4 when v5 exists on the server. Harmless (pins are explicit).
- **Ingest-app acceptance** of `v{NNN}` directories (Q1) is untested. Renaming a `v{NNN}` directory in the editor while USD
  holds its layers is untested.
- `utils/layer_registry` pinning: a layer of a version directory is immutable, so pinning cannot go stale for it. Master
  after an update is the same live object; no reload is needed.

---

## 9. Requirements this places on doc 111 (store)

- **R1** Scenes, assemblies and dprims materialise under the same `{RootPath}/{proj}/publish/` tree.
- **R2** Assemblies are materialised **by version at distinct paths** (`v{NNN}/`), never "head at a stable path"; a
  materialised version is never rewritten. **Fetching a scene fetches its dependency closure.** *Not built.*
- **R3** Each scene version records its dependencies (assembly@version, dprim@hash), computed at check-in. *Not built.*
- **R4** Per-unit version list and head readable locally, offline. *As built: the head comes from `checkout.json` only
  (`base_version`); there is no other local store index.*
- **R5** Lock holder readable locally. *Built as `utils/sync_lock.unit_lock_state` reading `checkout.json`.*
- **R6** One canonical content-digest definition. *Built (`content_digest`, one golden vector in both repos). It is the
  dprim identity; it is not the manifest hash (section 5).*
- **R7** A unit can be adopted at legacy paths (its materialised path is recorded, not derived from its id). *Not built.*
- **R8** No garbage collection of any version referenced by any scene version still in history.

---

## 10. Open questions for the lead

| # | Question | Proposed default | State |
|---|---|---|---|
| Q1 | Accept the per-version directory and `_v{NNN}` interior names, replacing the ruled `_v000` crate name, and `previz` (not `v000`) as the provenance flag? Needs the ingest-app owner too | Yes | **Open.** Built behind the switch |
| Q2 | Scene-format bump: share 3 with doc 110 D8, or its own number? | Share 3 if same release | **Answered by the main agent 2026-11-19:** previz does not share it; own switch and own stamp (section 6) |
| Q3 | Who checks in an assembly version: in-editor Python or the launcher? | Launcher, triggered from Theatre | **Open.** `publish_assembly` returns `store_commit` and does not commit |
| Q4 | A scene with draft placements: warn at check-in, or refuse? | Warn | Open (check-in not wired) |
| Q5 | Default update action: all placements, or ask per placement? | All, with "Choose..." | Open (D2) |
| Q6 | Serve `publish_assembly` to agents now? | Not in this change | Open |
| Q7 | Pin a placement to the newest local version when the user did not choose one? | Yes, resolved to a number before authoring | **Built** (`previz_version=None`) |

---

## 11. Slices

| Slice | What | State |
|---|---|---|
| S1 (B4) | Versioned Layout A, `publish_assembly` publishes v{N+1} atomically, partial-publish check per version | **Built 2026-11-18, OFF** |
| S2 (C3) | `add_asset` pins, `list_previz_pins`, `list_assembly_versions`, `report_asset_back_references` per version | **Built 2026-11-19, OFF** |
| S3 (C3) | `update_previz_pin` (master-only rewrite, re-measure size, backup, agent-refused) | **Built 2026-11-19, OFF** (no undo, section 4) |
| S4 (D2) | On-open check, missing-version alarm, prompt, read-only gating, one undo step | **Not built** (in progress elsewhere) |
| S5 (B4) | Content-addressed dprims in `ensure_dprim` | **Built 2026-11-18, OFF**; accepted 2026-11-19 |
| S6 (D3) | Format step, legacy adoption, dprim conflict re-home, the three fixtures | **Not built** (in progress elsewhere) |
| S7 | "Never silent" tests | Partly: C3's pin and update tests; the cross-version byte-identity test needs D3 |
| S8 | Skills rewrite, CLAUDE.md previz paragraph, regenerate `theatre_tools.json` | Skill and `theatre_tools.json` done in C3; CLAUDE.md carries its own "Superseded" note |

Test counts when built: showsync 401 passed, 126 skipped (store, worktree, `publish_dprim`, `publish_assembly_version`);
theatre_py B4, publish and dprim suites 101 passed; previz and placement suites 111 passed (doc 115 sections 20-21).

---

## 12. As built: slices D2 and D3 (reserved)

*Reserved for the agent building D2 (the editor's update-on-open check, missing-pin alarm, prompt, undo) and D3 (adoption
of legacy trees, the dprim conflict re-home). They may append their "As built" notes here. This section was left empty on
2026-11-20 by the docs pass; nothing below this line was written by it.*

**As built 2026-11-20 (python-engineer: D2 + D3 + store wiring + F3). Everything OFF: `PREVIZ_VERSIONED_LAYOUT_ON` is
still `False`. C++ unbuilt (the lead builds; run sheet `.crew/RUNSHEET-2026-11-20-previz.md`).**

**D2, update-on-open (section 4).**
- Python `querylib.check_previz_pins(stage_path, force=False)` (`read`, agent-allowed) makes every decision and every
  sentence: `alarms` (error: `missing_version`, `incomplete_version` = a pinned version directory whose internal
  dependencies do not all open, `unsupported_layout`; warning: `pin_outside_master`, `update_target_unusable`,
  `not_a_pin`, `unreadable_layer`; info: `draft_placement`), then `offers` (newest local version vs every MASTER
  placement pinning an older one; key `{type}/{asset}@v{NNN}`; message with the size line, "Same size" when equal),
  `can_update` + `update_blocked_reason`, and `legacy` (what D3 would act on). Layout off = `{"enabled": false}` without
  opening a layer.
- C++ `Source/Theatre/Private/Usd/TheatrePrevizPins.{h,cpp}` (own files; `Theatre.cpp` gains 3 lines). Same hook pattern
  as `TheatreSceneFormat::Startup` (OnActorLoaded + each actor's OnStageChanged, one tick deferred), own state. Once per
  master per session; offers once per key per session ("Not now" is not re-asked). Errors are persistent notices, shown
  before offers. **Update all** = `stagelib.update_previz_pin`, called outside any transaction, recorded as ONE undo step
  (an `FCommandChange` holding master's text before / after; restores run on the next tick and refuse, loudly, if master
  changed since). Read-only (D1 lock, or `TheatreSceneFormat::IsStageReadOnly`) = the offer without the button, with the
  reason. Console: `Theatre.Previz.Check [path]`, `Theatre.Previz.Update <type> <asset> <version> [prim ...]` (the
  "Choose..." path; no dialog was built), `Theatre.Previz.Upgrade [path]`. Automation test `Theatre.PrevizPins.Rules`.
- Lock reading: `stagelib/_previz_scene.scene_lock_state` asks D1's `utils.sync_access.sequence_access` (sticky per
  session, the same decision D1's dispatch write guard enforces), falling back to `sync_lock` without D1.
  `update_previz_pin` uses it too (behaviour unchanged).

**D3, the previz layout step (section 6).** `stagelib.upgrade_previz_layout(stage_path)` (`write-stage`,
`THEATRE_AGENT_REFUSED`; offered by the D2 notice). Own stamp: master `customLayerData["theatre:previz:layoutVersion"] =
2` (absent = 1), not the scene format. Explicit, backed up (`{seq}/.theatre_backup/<UTC>/` + a JSON note before any
write), idempotent (`already` writes nothing), master-only, every refused item listed with its reason and left as it
was; a master with unsaved work gets the rewrite in memory (still unsaved) and in its file via a disk copy.
- **Legacy-as-version-0, resolved (the docs pass's flag):** a flat `previz/{asset}/{asset}.usda` tree is NOT a store
  version (the store starts at 1, `require_version >= 1`). It is **re-published as `v001/`** through the one atomic
  publish path (same crate bytes, same kitVersion and recipe; the staged composition must equal the legacy one except
  `ldv:publishedVersions`, else nothing is published), stamped `theatre:previz:adoptedFrom = "v000"`. Only while the
  assembly has NO numbered version: afterwards a re-publish would make the old geometry the newest and offer it to
  every scene as an "update". Placements are **not re-pinned**: v000 still composes byte-identically, and the on-open
  check offers v001 "Same size" as an ordinary user update. A scene still pinning v000 cannot check in (a
  `legacy_assembly` problem) until the user accepts it. R7 ("adopt at legacy paths") is therefore not needed for
  assemblies.
- **Legacy dprims:** the legacy `dprims/{name}/` files are COPIED (never moved) into `dprims/{name}/{hash16}/` named by
  their bytes, excluding 16-hex sub-units, `.tmp*` directories and the store's exclusions; master's payload path is
  rewritten (the only scene rewrite; same bytes, composition byte-identical). Refused: a copy that reaches outside its
  directory, is unresolved, unstamped or measures differently. This deviates from section 6's "adopt at its legacy
  path, rewrite only on conflict": with the B4 unit key `{proj}/dprim/{type}/{name}/{hash16}` (doc 115 section 19) a
  flat legacy directory cannot be a unit, and it contains other units. The "conflict re-home" falls out of it:
  different bytes, different directory.
- Fixtures (`tests/test_upgrade_previz_layout.py`): (a) legacy previz adopted, not re-pinned, composed scene
  byte-identical, then the offered update changes only master's path; (b) legacy dprim re-homed, composed scene
  byte-identical, second run a no-op; (c) conflict: a different hashed copy in the same directory is skipped and left
  untouched.

**Store wiring (Q3 answered: the launcher, from disk).** Nothing crosses the 3.11 / 3.13 boundary as a call. Theatre
writes immutable, self-describing directories (the path number IS the store number) and a dependency report; the
launcher reconciles. Rejected: a subprocess from the editor (it would need the store config, writer id, identity and the
lock grant, which live in the launcher's state, and would block the game thread on network I/O); an outbox file (a new
local format that the version directory already makes redundant).
- theatre_py `utils/previz_deps.scene_unit_deps(stage_path)`: one row per unit version the sequence's layers reach
  (`class` assembly / dprim, `unit`, `version`, `path` relative to `{RootPath}/{proj}/publish/`, `content_digest`), plus
  `problems` (`legacy_assembly`, `legacy_dprim`, `draft`, `missing`, `digest_mismatch`, `not_a_unit`). D1's `deps.json`
  writer (`utils/sync_deps.py`) already embeds these rows. Shared contract fixture `previz_deps_v1.json` (a byte copy in
  both repos; a test fails on drift).
- showsync `worktree/previz.py`: `commit_local_assembly_versions` (every local `v{NNN}` above the store head committed in
  order, claiming its number; those at or below the head verified byte-equal; conflicts and gaps returned, never
  renamed); `scene_requirements` (the report or the whole `deps.json` -> manifest `requires`, publishing missing dprims
  lock-free; anything else is a problem = refuse the check-in); `fetch_requirements` (materialise each required version
  / dprim at its own directory, put-if-absent, never overwriting a directory holding other bytes). No store configured =
  none of this runs = today's behaviour.

**Still blocks flipping `PREVIZ_VERSIONED_LAYOUT_ON`:** the lead's build + this run sheet (C++ unbuilt; the undo step
untested in the editor); E1 (the launcher) actually calling `commit_local_assembly_versions` / `scene_requirements` at
check-in and `fetch_requirements` at checkout (R2 / R3 are a library today, not a running path); Q1 (the ingest app
accepts `v{NNN}`); the plugin's copy of the `assembly-publish` skill and `theatre_tools.json` regenerated for
`check_previz_pins`; the per-placement dprim copy cost (unmeasured).

**2026-11-20 (python-engineer, follow-up): the layout step now RE-PINS adopted placements.** Supersedes "Placements are
**not re-pinned**" above. After a legacy tree is adopted as v001 (or found already adopted), `upgrade_previz_layout`
re-proves at that run that v001 composes like the legacy tree (`_previz_adopt.composed_signature`: the flattened asset
minus `ldv:publishedVersions`, the one attribute that names the version; read by nothing) and that master reaches it
by a relative path; only then it rewrites each master v000 pin of that assembly to `v001/` (asset path only, the same
`rewrite_arcs` as an update; live master and, when master holds unsaved work, the on-disk copy). Every re-pin is
listed in the report's new `repinned` (`prim`, `asset_type`, `asset_name`, `from`, `to`, `from_label`, `to_label`); a
failed proof leaves the placements at v000 with the reason in the assembly row's new `not_repinned`, and the on-open
check offers v001 as before. Backed up first (the existing backup), idempotent (a second run is `already`), master only.
The composed scene changes only in that attribute's value on the re-pinned placement (`["v000"]` -> `["v001"]`), which
the F3 tests now pin byte for byte. So a converted scene's first check-in no longer meets a `legacy_assembly` problem.
