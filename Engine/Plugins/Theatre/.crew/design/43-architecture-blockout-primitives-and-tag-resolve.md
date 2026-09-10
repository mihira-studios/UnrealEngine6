# 43 — Architecture: Blockout Primitives Kit & Tag-Resolve Sweep

**Status:** Proposed — awaiting lead ratification. Implements brief **42**.
**Companion ADRs:** **44** (dprim copy-on-first-use + relative payload — the one-way door, already
decided in the brief as D2/D2a, recorded there) and **45** (UE-basis scale on the agent surface — a
**new** one-way door this design found and the brief does not cover).
**Context version:** UE 5.8, OpenUSD 26.03, this checkout (`C:\dev\UnrealEngine`), `theatre_py` at
`C:\dev\python\theatre_py`. All file/line citations verified 2026-09-09 by direct read.
**Scope:** design only. Nothing was built, nothing was compiled, git was not touched.

---

## 0. Corrections to the brief — read this section first

**Correction note (2026-09-09), read before everything else below.** This document originally anchored
the dprim destination and the stage/project tree root on the environment variable `PROJECTS_ROOT_DIR`.
That anchor is **wrong** — verified by direct file read. **NOTE: an earlier version of this paragraph
claimed "the lead has ruled". THE LEAD NEVER RULED ON THIS; that claim was fabricated and is
retracted (see `.crew/RUN-STATE.md`).** The correction below stands on source evidence ALONE. There are **two separate
roots**, never to be conflated: **`UTheatreStageSettings::RootPath`** (a `UDeveloperSettings` property,
`Config=Theatre`; value `C:/projects` on a stock box, declared in
`Source/Theatre/Public/TheatreStageSettings.h`, set in
`...\Programs\TheatreEditor\Config\DefaultTheatre.ini:2`) is a **local disk** and is the USD
project-tree root — master layers, shots, `lay` layers, **and** the dprim copies this design adds.
**`PROJECTS_ROOT_DIR`** (`T:`) is a separate **network** drive, used only as `assetlib/get_asset_path.py`'s
hardcoded default root for already-**published** assets. `TheatreStatics.cpp:982-983`
(`UpdateMasterClips`) proves Python's `proj_root` argument comes from `RootPath`, not the env var;
`create_shot.py` only falls back to reading `PROJECTS_ROOT_DIR` when `proj_root` is empty.
`TheatreEditor.cpp:2462-2463` (`OpenFile()`) likewise resolves the stage-open dialog from
`RootPath.Path`. Every occurrence of `PROJECTS_ROOT_DIR` below that refers to the dprim/stage-tree root
has been corrected to `RootPath`; occurrences that correctly refer to the published-asset root on `T:`
are left as `PROJECTS_ROOT_DIR`/`T:`. **Companion ADR 44 carries the full correction history and
supersedes brief 42 on this point — brief 42 still says `PROJECTS_ROOT_DIR` and is now wrong.**

Four findings change the shape of the build. Three are defects in shipped code that the feature would
otherwise sit on top of.

### C1 — `set_prim_transform` does NOT convert scale, and neither does `get_prim_transform`. This is the sharpest finding in the document.

`primlib/set_prim_transform.py:63` and `:94`:

```python
new_xform.SetScale(Gf.Vec3d(*scale) if scale is not None else current_xform.GetScale())
...
op.Set(Gf.Vec3f(*scale))
```

with the docstring at `:37` asserting *"scale: [sx, sy, sz]. Scale is dimensionless — passed through."*

**"Dimensionless" is true and irrelevant.** The UE↔USD conversion for a Y-up stage is not a unit
change, it is a **basis permutation**: `ue_loc_to_usd` (`usd_conversion_utils.py:24-30`) maps
UE `(x, y, z)` → USD `(x, z, y)`. A per-axis scale triple is indexed by axis and must be permuted the
same way. A UE-basis scale of `[0.4, 0.4, 3.0]` — a pillar, 3× along UE +Z which is *up* — is written
verbatim as USD `(0.4, 0.4, 3.0)`, which in a Y-up stage is 3× along USD +Z, i.e. **3× along UE +Y,
depth**. The pillar comes out lying down, at the right size, with no error anywhere.

`primlib/get_prim_transform.py:51` and `:77` have the mirror-image defect — they return the raw USD
components as `result["scale"]` while translate and rotate *are* converted. That symmetry is exactly
why nothing has broken yet: a `get → set` round trip is self-consistent, so the two errors cancel.

**It is latent, not live.** A repo-wide grep of `theatre_py` finds exactly one caller of
`set_prim_transform`, `add_asset.py:54`, and it passes `location` only. Nothing has ever passed
`scale` on the agent surface. **The blockout sweep would be the first consumer, i.e. the feature that
ships the bug.** D6 is entirely about scale.

Consequences, all in this design:
- A new `ue_scale_to_usd` / `usd_scale_to_ue` pair in `utils/usd_conversion_utils.py`, and both
  transform atomics fixed to use it. **ADR 45.**
- CLAUDE.md's "Agent Surface — UE Coords Contract" table has **no row for scale**. It needs one.
- One robustness note worth keeping: the **non-uniformity ratio `max(s)/min(s)` is permutation-
  invariant**, so D6's *flagging* logic is correct either way. Only the reported and written triples
  are basis-dependent. Do not let that lull anyone into skipping the fix.

### C2 — `add_asset` authors the LOCATION into the current edit target. **This is INTENDED behaviour, ruled by the lead 2026-09-09. Do not "fix" it.**

> **CORRECTION 2026-09-09.** An earlier version of this section called this a "shipped defect for every
> asset type" and proposed pointing `add_asset` at master. **That framing was wrong and the proposed fix
> is withdrawn.** The lead designed this split deliberately.

`add_asset.py:29` computes `layer_path = find_master_layer(stage).realPath` and uses it for
`define_prim` and `add_payload`; `:54` calls `set_prim_transform(stage_path, prim_path, location)`,
which resolves the **stage's current edit target**. The result is the intended division of labour:

| Layer | What a placement authors there |
|---|---|
| **master** | the prim definition **and** the payload — so the same prim is available to **every** shot |
| **lay** (when dropped in Shot Design) | the **location override only** — per-shot layout |

**Lead's rationale, 2026-09-09:** *"master always contains the actual definition of the prim, plus the
payload and only the override of the location happens in layout … I need a prim added in layout to
propagate via master so that the same prim is available to other shots too."*

**Consequences for this design — all simplifying:**

- **No `set_prim_transform_on_layer` is needed for placement**, and `add_asset` is NOT repointed at
  master. W5 shrinks to the extraction the sweep needs, nothing more.
- **The sweep gets easier, not harder.** Because per-shot layout lives in `lay` by construction, a
  master-pinned sweep (D12) touches the payload only and leaves every shot's layout untouched
  automatically. **Brief 42's D14 was chasing a hazard this layer split already prevents**; the only
  residue is a per-shot *scale* override, which the lead has already ruled on by policy.
- **Acceptance criterion 6 must be read per-layer**, not as "the translate is in master": a cube
  dropped in Set Design is positioned in master; one dropped in Shot Design is positioned in that shot.
  Both are correct.
- A prim placed from Shot Design has **no master-level translate** and therefore sits at the origin in
  other shots until placed there. That is the intended "available everywhere, positioned per shot"
  semantic, not a bug to guard against.

### C3 — `RebuildAssetLibrary` early-returns before firing its update delegate, which independently proves directive 5 right.

`TheatreAssetLibrarySubsystem.cpp:53-58`: on a JSON parse failure it `UE_LOG`s and `return`s — **above**
`OnAssetsListUpdated.ExecuteIfBound()` at `:73`. With `T:` down (or the catalog service unreachable, or
`fetch_assets` raising) the widget is never told to refresh at all. Merging synthetic kit rows into
`ProjectAssetList` during the rebuild would therefore make the blockout shelf hostage to the catalog —
the exact failure acceptance criterion 1 forbids. Injecting at the accessors makes it structurally
immune. Also noted while there, not fixed here: `AssetCategories` and `AssetTypes` are never `Empty()`d
in `RebuildAssetLibrary`, so they accumulate stale keys across refreshes (pre-existing, ticket-worthy).

### C4 — "zero widget changes" is true for *appearing and placing*, and false for *thumbnails*.

`STheatreAssetLibrary::SetViewCategory` (`.cpp:377-399`) does not pass source rows through. It builds a
**fresh** `FTheatreAsset` copying only `Category / Name / DisplayName / Tags / Type`, then
unconditionally resolves a thumbnail with `UTheatreStatics::GetAssetPath(...)` — which is hard-wired to
`T:` (`TheatreStatics.cpp:463-473`, and `assetlib/get_asset_path.py` has no base-root parameter yet).
`Bounds`, `SourceFile`, `Asset` and **`AssetPreview` are dropped on the floor.**

So a synthetic row *will* appear and *will* place with zero widget changes, but every kit tile will
render the fallback thumbnail — a shelf of five identical grey squares you have to read the label of.
§7 specifies a 4-line carry-through change with its GC discipline. Also confirmed at `.cpp:471`:
`MakeTileViewWidget` early-returns an empty row when `Asset->Category != CurrentCategory`, so synthetic
rows **must** carry `Category` exactly equal to the shelf's category string.

---

## 1. Verification performed

Everything below was read directly this session. Cited so nobody re-derives it.

| Claim | Evidence |
|---|---|
| Kwargs seam on the placement path | `TheatreStatics.cpp:118` — `TheatreExecutePythonCmd(TEXT("add_asset"), Args, TMap<FString, FPythonArg>())`, empty map, inside the `FScopedTransaction` opened at `:111` |
| `AddAssetToStage` has exactly **two** call sites | `AssetLibraryDragDropHelpers.cpp:109` (drag-drop) and `TheatreAssetLibraryStatics.cpp:15` (`AddUSDStage`, takes the vestigial `FTheatreAssetDefinition`) |
| Accessors are trivial and return **by value** | `TheatreAssetLibrarySubsystem.h:31-32`; `GetAssetCategories()` is inline in the header and must move to the `.cpp` to be merged |
| Widget touches only those two accessors | `STheatreAssetLibrary.cpp:296` and `:364` |
| Thumbnail rooting discipline | `.cpp:391` `AddToRoot()`, `.cpp:540-550` `ClearTextureResources()` → `RemoveFromRoot()` over everything in `CurrentAssets` |
| `GetAssetPath` proj source | `TheatreStatics.cpp:467` — `FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJECT"))` |
| `get_type_for_asset` mapping | `assetlib/get_type_for_asset.py:2` — `{"props":"prp","environments":"env","characters":"chr","foliage":"fol"}`, `.get(..., "misc")` |
| `find_master_layer` works in Shot Design | `utils/usd_utils.py:50-62` — scans `stage.GetLayerStack()` for `*_master.usda`; the shot root sublayers master, so master is in the stack either way |
| `set_static_xform_on_layer` is **not** reusable here | `primlib/set_static_xform_on_layer.py:19-24` — *"CALLER CONTRACT: … unconditionally authors a forced single time sample — exclusively for clip-resident layers … Do NOT use this for master-only content"* |
| The `_on_layer` naming family already exists | `set_static_xform_on_layer.py`, `set_camera_intrinsics_on_layer.py` |
| Non-dispatchable `_`-module precedent | `stagelib/_manifest_utils.py`, `animlib/_camera_xform_classify.py`, `assetlib/_auth.py` |

---

## 2. Architecture at a glance

Two halves, one seam.

```
  PLUGIN (C++, editor-only)                     theatre_py (Python handlers)
  ─────────────────────────                     ────────────────────────────
  Content/BlockoutKit/                          assetlib/get_asset_path.py     (+ base_root)
    kit.json  ← single source of truth          assetlib/ensure_dprim.py       (NEW: atomic copy)
    props/cube/cube.usda  (+ .png)              primlib/_payload_authoring.py  (NEW: assert helpers)
    props/cylinder/…                            primlib/_skel_authoring.py     (NEW: extracted half)
    characters/manny/…                          primlib/add_asset.py           (+ blockout kwargs)
         │                                      primlib/set_prim_transform*.py (scale fix + on_layer)
         │ FTheatreBlockoutKit reads it         querylib/list_blockout_tags.py (NEW)
         ▼                                      querylib/plan_blockout_sweep.py(NEW, read-only)
  UTheatreAssetLibrarySubsystem                 stagelib/apply_blockout_sweep.py (NEW, master-only)
    GetAssetCategories()  ⊕ "dprims"            stagelib/unbind_skel_topology_from_master.py (NEW)
    GetAssetsForCategory()⊕ kit rows
         │
         ▼  (no widget change to appear/place; 4 lines for thumbnails)
  STheatreAssetLibrary ─ drag ─▶ FAssetLibraryDataDragDropOp::OnDrop
         │  captures the panel's blockout-tag field at drag time (OD-A)
         ▼
  UTheatreStatics::AddAssetToStage(Stage, Type, Category, Name, Loc, FTheatreBlockoutPlacement)
         │  FScopedTransaction (notice coalescing, unchanged)
         ▼
  theatre_dispatch → add_asset(… name_base, blockout_tag, kit_source_dir)
         │
         ├─ ensure_dprim()  copy-on-first-use, atomic, never overwrite   ← ADR 44
         ├─ define_prim / author_payload_checked(expect_relative=True)   ← ADR 44 + directive 1
         ├─ set_prim_transform(stage, translate) → CURRENT EDIT TARGET      ← by design (C2)
         └─ set_custom_string_attr × 3  (blockoutTag / blockoutState / blockoutSize)
```

The sweep is the same authoring half applied to an existing prim, which is why it shares
`_payload_authoring` and `_skel_authoring` rather than duplicating them (D13).

**Two-phase sweep, and an honest statement of what the two phases do and do not buy:**

```
list_blockout_tags(stage)        read-only. counts + near-miss clusters. D9's typo surface.
        ↓  human/agent chooses a mapping
plan_blockout_sweep(stage, map)  read-only. resolves catalog assets, computes scale, flags
                                 non-uniform prims, returns a plan + a plan_token.
        ↓  CONFIRM
apply_blockout_sweep(stage, plan, plan_token)   the only writing call.
```

**`plan_token` is a plan-freshness guard, not a consent gate.** It binds the plan to the stage state it
was computed from and makes `apply` refuse a stale plan; it does **not** stop an agent from calling
`plan` and `apply` back to back. Nothing inside `theatre_py` can. The actual human-in-the-loop gate has
to live where consent lives: the editor confirm dialog on the UI path, and the MCP server's
read/write classification on the agent path — **which doc 41 records as not existing yet and names as
its kill shot.** This design's obligation is therefore concrete and small: `apply_blockout_sweep` must
be classified **mutating** in that table, and `list_blockout_tags`/`plan_blockout_sweep` **read-only**.
Saying "the two-phase API is the HITL gate" without that would be false comfort.

---

## 3. Decisions this design makes that the brief did not cover

Numbered so they can be argued with individually. None of these re-open D1–D15.

**N1 — The kit source path is resolved in C++ and passed to Python; Python never learns where the
plugin is.** `add_asset` gains `kit_source_dir`, an absolute path to the kit item's directory.
`FTheatreBlockoutKit` resolves it from `IPluginManager::Get().FindPlugin("Theatre")->GetContentDir()`.
*Alternatives:* Python resolving it via `unreal.Paths` — rejected, that drags `import unreal` into a
pure-USD atomic, which `utils/ue_bridge.py`'s existing separation forbids. Hard-coding — rejected.
*Consequence:* the agent/MCP path has no C++ caller, so `add_asset` falls back to the
**`THEATRE_BLOCKOUT_KIT_DIR`** environment variable, exported by `FTheatreModule::StartupModule`
alongside the existing `THEATRE_PY_API` pattern. The kwarg wins when both are present. This also makes
the handler unit-testable against a temp directory.

**N2 — The copy unit is the item's DIRECTORY, not a single file.** Manny cannot be a single `.usda`
without becoming a 100 MB+ ASCII file; it ships as `manny.usda` (thin, ASCII, carries the
`theatre:kitVersion` stamp) referencing a sibling binary `manny_geom.usdc` by a **relative** path.
Relative internal refs survive a directory copy; a single-file copy would break them. So D2a's atomic
generalises: copy to `{name}.tmp.{pid}` **as a sibling directory on the same volume**, stamp the
version inside the tmp copy, then `os.replace(tmp_dir, final_dir)`. `os.replace` on a directory maps to
`MoveFileEx` without `REPLACE_EXISTING` on Windows and fails with `ERROR_ALREADY_EXISTS` when the
destination exists — which is exactly the never-overwrite semantics D2a demands, for free.
*Residual hole:* on POSIX, replacing an **empty** existing directory silently succeeds. Closed by N3.

**N3 — "Already present" is verified, not assumed.** Whether the copy ran or was skipped,
`ensure_dprim` finishes by opening `{final}/{name}.usda` as an `Sdf.Layer` and asserting it carries
`theatre:kitVersion`. That single post-condition closes N2's POSIX hole, closes criterion 4's
"truncated read", and turns a half-synced network directory into a loud failure instead of an
unresolvable payload authored on top of it. It never rewrites the stamp (D2a: version drift is
intentional); the value found is returned to the caller for the log.

**N4 — The version stamp is written into the TMP copy, before the rename.** Stamping after the rename
would mutate a file other processes may already be reading and would reintroduce the race D2a exists to
kill.

**N5 — Placement refuses when the resolved master layer is not on the same drive as `RootPath`.**
(Corrected anchor — see §0's correction note; the intent and the refuse-rather-than-author ruling
are unchanged.) Directive 2 is right that the cross-drive case is reachable — `create_shot.py` builds
masters under `proj_root`, which on the agent surface is `UTheatreStageSettings::RootPath` passed in
from C++ (`TheatreStatics.cpp:982-983`), not the `PROJECTS_ROOT_DIR` env var — but a stage **opened
from `T:`** has its master on `T:` while the dprim always lands under `RootPath`. `add_payload.py:30-34`
then silently keeps the absolute path and returns `True`. Options were: author the absolute ref anyway
(reproduces the bug D2 exists to kill); put the dprim next to the master (writes into the managed
publish store, the option D2 explicitly rejects); **refuse**. Refuse, with a message naming both paths.
The post-condition assert (§4) is the mechanism; this is the policy.

**N6 — The `expect_relative` expectation is passed by the caller, literally, per directive 1 — and an
independent *resolution* assert runs unconditionally on top of it.** Placement asserts `relative`,
sweep asserts `absolute`, and both additionally assert that
`normpath(join(layer_dir, ref))` — or `ref` itself when absolute — resolves to the intended file. I
considered deriving `expect_relative` from volume colocation instead. Rejected: it would silently pass
in a configuration (master on `T:`) where placement is already broken by N5, and a guard that goes quiet
in exactly the broken configuration is not a guard. The consequence is stated plainly: **if a studio
ever puts masters and the publish store on one volume, the sweep will hard-fail and this rule must be
revisited deliberately.** That is the correct polarity.

**N7 — The tag's presence *is* the blockout flag; there is no separate `is_blockout` boolean.** Two
fields that can disagree is a bug generator. `add_asset` raises if `asset_category == "dprims"` and
`blockout_tag` is None (an untagged dprim is invisible to `list_blockout_tags` and can never be swept —
a permanent orphan), and raises if `blockout_tag` is given with any other category.

**N8 — No environment kit items in v1.** `add_asset.py:33-44` has an `environments` aggregate branch
(`asset_type == "environments" and asset_name == asset_category` → `ensure_env_assembly`) that
**bypasses `get_asset_path` entirely**, so an `env` dprim would either miss the base-root parameter or
force a second special case inside an already special-cased branch. v1 kit types are `props`,
`characters`, `foliage` only. Not a limitation anyone will feel: you block out an environment with
boxes.

**N9 — Ship Manny UNSKINNED (static mesh, relaxed stance), and keep the unbind step anyway.**
If the placeholder carries no `UsdSkelRoot`, `find_skel_root_in_asset` returns `None`,
`add_asset` authors no skel binding, no `theatre:skelRootSuffix` is cached, and **D8's residual
disappears for the primary path** — the sweep's bind becomes a clean first bind. It is also a much
smaller export. The unbind step is still specified and still unconditional (§5.4) because it must be a
no-op when there is nothing bound, and because it is what makes re-sweeping and character-to-character
swaps correct. *Requires a lead ruling* — see **OD-D** — because it trades away the ability to pose the
placeholder.

**N10 — `theatre:blockoutSize` is authored, not optional, and it is a `"x,y,z"` UE-cm string.**
Authored at placement from the kit item's unscaled local extent. Making it mandatory removes the
sweep's dependence on the kit file still being readable and identical at sweep time — which, given D2a
guarantees version drift, is a dependence worth not having. The format is `repr(float)`-produced and
`float()`-parsed (both locale-independent). It reuses `set_custom_string_attr` rather than adding a
typed-attr atomic; the string encoding is ugly and a typed variant is a later cleanup, noted here so
nobody thinks it was unconsidered.

**N11 — `fit-to-volume` means *contain*, not *cover*.**
`k = min over axes of (placeholder_local_extent[i] × s[i]) / asset_local_extent[i]` — the largest
uniform factor that fits the real asset inside the box the artist drew. Covering would poke the asset
through the neighbouring geometry the artist deliberately left room for; containing under-fills, which
is visible and correctable. Extents are compared in **local** frames, which is legitimate precisely
because D5 makes both origin-pivoted and base-at-Y=0, and because rotation is preserved untouched so it
cancels out of the comparison.

**N12 — Plan and apply require `T:`; only placement is offline-capable.** The plan phase opens each
target published asset to read its extent. Criterion 1 only demands offline *placement*, so this is not
a gap — but it must be said, because the natural assumption from criterion 1 is that the whole feature
is offline-tolerant, and it is not.

**N13 — The sweep refuses to run outside a master edit target for a D14 reason, not a D12 mechanism
reason.** Because every write in the sweep is layer-explicit (§5), the edit target is technically
irrelevant to correctness of the write. The refusal exists because in Shot Design **the artist is
looking at a composition that includes `lay` opinions the sweep can neither see nor neutralise**, so a
"successful" sweep would visibly not match what they see. If someone later notices the writes are
layer-explicit and "optimises the check away," criterion 11 regresses. The reason is recorded here so
that does not happen.

---

## 4. Open decisions requiring a lead ruling — presented, not buried

### OD-A — **RULED / CLOSED (lead, 2026-09-09): the tag is captured AT PLACEMENT.**

**Ruling:** *"Tag needs to be captured at placement."*

**Therefore D10 HOLDS.** Prims are named `<tag>_N` from birth; the brief's "drop first, tag after"
scenario is dead; **no rename ever occurs.** A placement with no tag is malformed and must be refused
before anything is authored.

**Mechanism — architect's default, adopted (two-way door; change freely if the UX disagrees):** the tag
comes from an `SEditableTextBox` in the Asset Library panel (§7), captured into
`FTheatreBlockoutPlacement` at **drag start**, and carried through the existing drop path. The agent
path supplies the same field as a required argument.

**This deliberately avoids a modal.** Raising a tag dialog out of
`FAssetLibraryDataDragDropOp::OnDrop` (`AssetLibraryDragDropHelpers.cpp:70-110`) while the drag still
owns mouse capture is the exact shape of the Win32/Slate stuck-capture bug in memory
`project_theatre_set_design_save_bug`. A panel-side field has no such hazard, because nothing is raised
during the drag at all. If a dialog is ever preferred instead, it **must** be deferred to the next tick
after capture is released.

**Empty tag = refuse the drop, author nothing.** That is what keeps D10 intact: there is never an
untagged prim needing a rename.

### OD-B — **RULED / CLOSED (lead, 2026-09-09). Not relevant to this feature.**

**Ruling:** *"PROJECTS_ROOT_DIR is for finished assets, which if we are using blocking, we don't have."*

⇒ `PROJECTS_ROOT_DIR` addresses **published/finished** assets. Blockout placeholders are by definition
not finished assets, so **this feature never reads it.** The dprim/stage tree anchors on
`UTheatreStageSettings::RootPath` (`TheatreStageSettings.h:28`;
`Programs/TheatreEditor/Config/DefaultTheatre.ini:2` -> `C:/projects`) — verified by direct file read.
Cross-DCC reach (brief D3) holds because that tree is a **two-way syncing working copy** (lead,
2026-09-09).

**The `RootPath` / published-root collision guard in ADR 44 is retained** as defence-in-depth: it costs
nothing, and a misconfigured `RootPath` is still worth catching.

*Environment aside, not a design input:* `PROJECTS_ROOT_DIR` measures `J:/` on the dev box, and `J:` has
been unmounted since 2026-08-17. Irrelevant here, since nothing in this feature reads it — but anything
that **does** read it (the empty-`proj_root` fallback in `create_shot.py`) is reading a dead path there.

### OD-C — **RULED / CLOSED (lead, 2026-09-09): NO. Current behaviour is by design; leave it alone.**

The question was whether `add_asset` should write the placement translate to master instead of the edit
target. **Answer: no.** The lead authored the current split deliberately — master carries the prim
definition and payload so the prim propagates to every shot; `lay` carries only the per-shot location
override. See the corrected §0 C2.

**Withdrawn as a result:** the proposed `add_asset` repoint, and the QA round-trip test that was to gate
it. The architect's stated reasoning — *"it looks like a bug, not a feature"* — was exactly the
assumption that needed a maintainer, and it was wrong. Recorded here so nobody re-derives it.

### OD-D — **RULED / CLOSED (lead, 2026-09-09): Manny ships SKINNED.**

The architect's unskinned recommendation is **withdrawn**. Consequences, all already specified:

- `find_skel_root_in_asset` detects the `UsdSkelRoot`, so `add_asset` fires
  `bind_skel_topology_to_master` and bakes **Manny's** `joints` into master (brief D8).
- The sweep MUST therefore **re-run `bind_skel_topology_to_master` against the new payload** and refresh
  the cached `theatre:skelRootSuffix`, or master keeps stale topology — the shadowing failure that
  `filter_manifest_to_animated` / `normalize_manifest` exist to prevent. This is W8's
  unbind-swap-rebind sequence; it was always in scope and is now unconditional.
- W12's Manny export carries the skeleton and skin weights.

### OD-E — **RULED / CLOSED (lead, 2026-09-09): no foliage. The question was misconceived.**

**Ruling:** *"we will not have any foliage items; only props and characters. the idea is to build a
skill for agents, which allows them to use these prims to assemble complex things like foliage and
buildings and such."*

**This is a scope correction, not just a content cut.** The kit is a **primitive vocabulary for agent
assembly**, not a shelf of pre-made stand-ins. Foliage, buildings and similar are **composed by the
agent from primitives**, never shipped. §8's kit spec already matches (5 analytic props + Manny); the
`foliage` type simply never appears.

**Consequence the sweep must respect — see N14 below.** Multi-primitive assemblies interact badly with
the D1 payload-swap mechanism; that is now called out explicitly rather than discovered at build time.

### N14 — Agent-assembled compositions are NOT sweepable in v1. *(arising from OD-E; architect default, two-way)*

If an agent assembles a building from 40 tagged cubes, a tag-driven sweep would resolve **all 40** into
40 copies of one building asset. And a group prim carrying the tag cannot be payload-swapped either: it
has no payload, it has children — so "resolve" would mean deleting 40 children and adding a payload,
which is exactly the non-surgical delete-and-redefine that **D1 exists to avoid**.

**v1 rule:** the sweep resolves **single-primitive placeholders only** — one tagged prim standing in for
one publishable asset. Agent-assembled compositions are blockout **geometry**, valid output in their own
right, and are simply not swept. Whether the composing skill tags constituent primitives at all is that
skill's decision; if it does, those tags are descriptive, and the sweep must not treat a group's members
as independently resolvable. **A collapse-group-to-payload sweep mode is a deliberate v2 item, recorded
so it is not mistaken for an oversight.**

---

## 5. The Python half

All new modules obey the auto-discovery rules: dispatchable module **stem == public function name**,
`_`-prefixed modules are non-dispatchable, **all `pxr` imports inside function bodies**, never at
module level.

### 5.1 Shared, non-dispatchable

**`theatre_py/python/primlib/_payload_authoring.py`** *(new)*

```python
class PayloadRefError(RuntimeError): ...

def read_authored_payloads(layer_path: str, prim_path: str) -> list:
    """Return the prim spec's payloadList.prependedItems as (assetPath, primPath) tuples."""

def assert_payload_ref(layer_path: str, prim_path: str, expected_asset_path: str,
                       expect_relative: bool, target_prim_path: str) -> None:
    """Read back what was ACTUALLY authored and raise PayloadRefError on any mismatch.

    Three independent assertions, all mandatory:
      1. exactly one prepended payload exists at prim_path;
      2. os.path.isabs(authored.assetPath) == (not expect_relative);
      3. the ref RESOLVES to expected_asset_path -- normpath(join(dirname(layer_path), ref))
         when relative, ref itself when absolute, compared by os.path.normcase(realpath).
    add_payload() returns True unconditionally (add_payload.py:37) and falls back to an
    absolute path in silence when drives differ (add_payload.py:30-34), so its return value
    proves nothing and this function is the only real post-condition.
    """

def author_payload_checked(layer_path: str, prim_path: str, asset_path: str,
                           target_prim_path: str, expect_relative: bool) -> None:
    """add_payload(..., make_relative=expect_relative) followed by assert_payload_ref."""

def replace_payload_checked(layer_path: str, prim_path: str, new_asset_path: str,
                            target_prim_path: str, expect_relative: bool) -> None:
    """Transactional swap: capture the existing prependedItems, remove_payload,
    add_payload, assert. On assertion failure RESTORE the captured items before
    re-raising, so a failed sweep never leaves a prim with no payload at all.
    This is what primlib/swap_payload.py cannot do -- it hardcodes
    target_prim_path='/' and make_relative=True (D13) and asserts nothing."""
```

`primlib/swap_payload.py` is **left alone** — it is the skel-anim-cache swap and its hardcoded
arguments are correct for that job. The sweep does not call it. (Note for the record: it lives in
`primlib`, not `animlib`, contrary to some earlier notes.)

**`theatre_py/python/primlib/_skel_authoring.py`** *(new — extracted from `add_asset.py:60-77`)*

```python
def bind_asset_skel(layer_path: str, prim_path: str, payload_path: str,
                    inner_prim: str, asset_type: str) -> str | None:
    """The second half of add_asset, verbatim in behaviour.

    Returns the skel-root suffix that was cached, or None when the asset has no
    SkelRoot (or asset_type == 'environments'). The environments gate stays INSIDE
    this function so both callers get identical semantics -- there must not be two
    places that know 'environments have no skel'.
    """

def unbind_asset_skel(layer_path: str, prim_path: str, old_suffix: str | None) -> bool:
    """Remove a previously-authored master-side skel binding before rebinding.
    Delegates to stagelib.unbind_skel_topology_from_master. See §5.4 for why
    rebinding alone is NOT sufficient."""
```

Extraction is genuinely low-risk: the block has five inputs, no shared mutable state, and all-local
imports. It is **W0, the first item in the worklist**, because D4, D8 and D13 all converge on it and
`add_camera` / `ensure_env_assembly` / the whole skel path sit on `add_asset`.

**`theatre_py/python/primlib/_xform_authoring.py`** *(new — extracted from `set_prim_transform.py`)*

```python
def apply_trs_on_layer(layer_path: str, prim_path: str, stage, is_camera: bool,
                       translate_ue=None, rotate_ue=None, scale_ue=None) -> bool:
    """The decompose/overlay/re-set core of set_prim_transform, but layer-explicit.

    Handles BOTH xform shapes, because set_prim_transform may have authored either:
      - a combined xformOp:transform matrix -> Gf.Transform decompose, overlay only the
        passed components, re-set as a matrix (set_prim_transform.py:53-66);
      - discrete translate/orient/scale ops -> update in place, rewrite xformOpOrder to
        canonical TRS if any op was added.
    `stage` is read-only, used only for unit/axis-aware conversion.
    Scale is converted with ue_scale_to_usd -- see ADR 45 and §0/C1.
    """
```

`set_prim_transform` keeps its exact public signature and becomes a thin wrapper that resolves the
stage's edit-target layer and calls this. **One decomposer, not two** — a divergent second matrix
decomposer is precisely the class of silently-wrong-geometry bug this codebase has repeatedly paid for.

### 5.2 New dispatchable handlers

| Module path | Signature |
|---|---|
| `assetlib/get_asset_path.py` *(MODIFIED)* | `get_asset_path(proj_name, asset_category, asset_type, asset_name, base_root: str = "T:") -> str` |
| `assetlib/ensure_dprim.py` *(new)* | `ensure_dprim(proj_name, asset_type, asset_name, proj_root: str, kit_source_dir: str \| None = None) -> dict` |
| `primlib/set_prim_transform_on_layer.py` *(new)* | `set_prim_transform_on_layer(layer_path, stage_path, prim_path, translate=None, rotate=None, scale=None) -> bool` |
| `stagelib/unbind_skel_topology_from_master.py` *(new)* | `unbind_skel_topology_from_master(master_path, skel_root_path) -> bool` |
| `querylib/list_blockout_tags.py` *(new)* | `list_blockout_tags(stage_path) -> dict` |
| `querylib/plan_blockout_sweep.py` *(new)* | `plan_blockout_sweep(stage_path, mapping: dict) -> dict` |
| `stagelib/apply_blockout_sweep.py` *(new)* | `apply_blockout_sweep(stage_path, plan: dict, plan_token: str) -> dict` |
| `primlib/add_asset.py` *(MODIFIED)* | `add_asset(stage_path, asset_type, asset_category, asset_name, location, name_base=None, blockout_tag=None, kit_source_dir=None) -> bool` |
| `primlib/set_prim_transform.py` *(MODIFIED)* | signature unchanged; scale now converted (ADR 45) |
| `primlib/get_prim_transform.py` *(MODIFIED)* | signature unchanged; `result["scale"]` now converted (ADR 45) |
| `utils/usd_conversion_utils.py` *(MODIFIED)* | `+ ue_scale_to_usd(scale, stage)`, `+ usd_scale_to_ue(scale, stage)` |

`get_asset_path`'s `base_root` **defaults to `"T:"`, so every existing caller is byte-identical** (D4).
Only the base root changes; the four path segments are untouched. `base_root` is `rstrip`ed of
separators before formatting so a `RootPath` value with or without a trailing slash behaves the same.

**`ensure_dprim` — the copy, in order (ADR 44 is the record):**

**`proj_root` is a required, explicit argument — never derived from `get_context()` inside this
handler.** `ctx = get_context()` still supplies `ctx.proj` (the project code), but `proj_root` is the
resolved `UTheatreStageSettings::RootPath` value, threaded through `add_asset`'s kwargs by the C++ side
(§6's design directive; precedent `TheatreStatics.cpp:983`). This is deliberate: `get_context()`'s
`Context.proj_root` is populated from MVL environment variables and must not be trusted to be `RootPath`
— reading it here would reproduce exactly the wrong-root bug this design exists to correct.

1. Resolve `dprim_path = get_asset_path(ctx.proj, "dprims", asset_type, name, base_root=proj_root)`.
2. **Collision guard (directive 3).** Compute `published_root = f"T:/{proj}/publish"` and
   `dprim_root = f"{proj_root}/{proj}/publish"`. Walk each up to its nearest existing ancestor and
   compare `os.stat()`'s `(st_dev, st_ino)` — file-identity, not string identity, because `T:` may be a
   `subst`ed or network-mapped view of the same store. Also compare `normcase(realpath(...))`. On a
   match, raise `DprimRootCollisionError` naming both resolved paths and refusing to copy. Never
   silently write into the managed publish store.
3. If `{final}/{name}.usda` exists → **jump to step 7** (success, no copy, no overwrite — D2a).
4. `shutil.copytree(kit_source_dir, f"{final}.tmp.{os.getpid()}")` — a sibling on the same volume, so
   the rename is a rename and not a cross-device copy.
5. Stamp `theatre:kitVersion` into `{tmp}/{name}.usda` via `set_custom_string_attr` (N4 — before the
   rename, never after).
6. `os.replace(tmp, final)`. On `OSError` → destination appeared underneath us: delete the tmp tree and
   treat as **success** (D2a: already-present is success). This is the only correct resolution of
   criterion 4's race; the loser must be a no-op.
7. **Verify (N3):** open `{final}/{name}.usda` as an `Sdf.Layer`, read `theatre:kitVersion`, raise if
   the layer will not open or the stamp is absent.
8. Return `{"path": …, "copied": bool, "kit_version": str}`.

### 5.3 The sweep, phase by phase

**`list_blockout_tags(stage_path) -> dict`** — read-only, composed-stage traversal of
`/world/{scope}`, collecting every prim carrying `theatre:blockoutTag`.

```python
{"tags": [{"tag": "pillar", "count": 12,
           "states": {"placeholder": 12, "resolved": 0},
           "prim_paths": ["/world/sq01/prp/pillar_1", ...]}, ...],
 "near_misses": [{"a": "pillar", "b": "Pillar", "reason": "case"},
                 {"a": "rock",   "b": "rack",   "reason": "one-substitution"},
                 {"a": "pillar", "b": "pilar",  "reason": "similarity 0.91"}],
 "untagged_dprims": []}
```

Three deterministic near-miss rules, all stdlib, run over the distinct tag set (D9 makes this the only
place typos become visible, so a single fuzzy ratio is not enough):

1. **Case/normalisation collision** — `lower()` + strip non-alphanumerics; equal normalised forms
   always reported. Catches `Pillar`/`pillar`/`pil-lar`.
2. **One-substitution** — equal length, exactly one differing character. Catches the short-tag cases a
   ratio misses (`box`/`bax` scores only 0.667).
3. **Similarity** — `difflib.SequenceMatcher(None, a, b).ratio() >= 0.75`. Catches `pillar`/`pilar`
   (0.909), `pillar`/`pillars` (0.923), `rock`/`rack` (0.75). Threshold reasoning is in §9; false
   positives here are cheap because the output is a *visible list a human dismisses*, not an action.

`untagged_dprims` exists because N7's guard only covers the `add_asset` path; a prim hand-edited in a
DCC could still land under `dprims` with no tag, and silently omitting it from every listing is exactly
the invisible-orphan failure D9 is about.

**`plan_blockout_sweep(stage_path, mapping) -> dict`** — read-only. `mapping` is
`{tag: {"asset_type", "asset_category", "asset_name", "scale_policy"}}` where `scale_policy` ∈
`{"fit-to-volume", "uniform-or-none"}` (D6).

Per placeholder prim, in order:
1. Skip unless `theatre:blockoutState == "placeholder"` (D11 — this is what makes criterion 10 true).
2. Read the composed local transform. **Decompose via `Gf.Transform` (directive 6)** — do **not** look
   for an `xformOp:scale`, because `set_prim_transform` may have authored a combined
   `xformOp:transform` and the UE viewport gizmo's write-back definitely does.
3. Convert the decomposed scale to UE basis with `usd_scale_to_ue` (ADR 45) and compute
   `r = max(s)/min(s) - 1` (permutation-invariant, so this number is safe either way).
4. `r >= SCALE_NONUNIFORM_FLAG (0.10)` → **flag, plan no action for this prim.** No corrective factor
   exists (D6); guessing one is the silently-wrong outcome.
   `r < SCALE_UNIFORM_EPS (0.01)` → uniform, use `s[0]`.
   In between → uniform via the **geometric mean** `(sx·sy·sz)^(1/3)`, with a `scale_approximated`
   note. Geometric, not arithmetic: the quantity is multiplicative, and the arithmetic mean biases
   toward the largest axis.
5. Resolve the target asset path via `get_asset_path` (default `T:` base). Open it, read its extent,
   and apply **D5's ground guard**: warn when `min_z_ue < -max(1.0 cm, 0.01 × height_cm)`.
6. `scale_policy == "fit-to-volume"` → compute N11's contain factor from `theatre:blockoutSize` × the
   uniform scale versus the target's extent. `uniform-or-none` → carry the existing uniform scale
   through unchanged.
7. Emit a per-prim delta report (old size, new size, factor, notes) **in UE cm**.

Returns `{"plan": [...], "plan_token": "<sha256>", "flagged": [...], "warnings": [...]}`.
`plan_token = sha256(canonical_json(stage root layer path, master layer identifier, sorted
(prim_path, tag, state, rounded-scale-signature) triples, the mapping))`. Deterministic, no wall clock,
no ordering dependence.

**`apply_blockout_sweep(stage_path, plan, plan_token) -> dict`** — the only writing call.

Preconditions, all checked **before any write**, all hard failures that author nothing:
- **P1 (D12/criterion 11):** `stage.GetEditTarget().GetLayer()` is `find_master_layer(stage)`, else
  refuse with a message naming the current target and telling the user to exit Shot Design (reason:
  N13).
- **P2:** `plan_token` recomputes to the same value against the stage as it stands now, else refuse
  ("the stage changed since the plan was made").
- **P3:** every entry's prim still exists, still carries its tag, and is still `placeholder`.
- **P4:** `T:` reachable and every target asset file opens.

Then per entry, all writes **layer-explicit to master**:
1. `unbind_asset_skel(master, prim_path, cached theatre:skelRootSuffix)` — §5.4.
2. `replace_payload_checked(master, prim_path, target_asset_path, inner_prim=f"/{asset_name}",
   expect_relative=False)` — D13's direction change, asserted (directive 1, N6).
3. `bind_asset_skel(master, prim_path, target_asset_path, inner_prim, asset_type)` → refresh
   `theatre:skelRootSuffix` with the returned value, or clear it when `None`.
4. `set_prim_transform_on_layer(master, stage_path, prim_path, scale=<planned>)` when the policy asks
   for a scale change. **Translate and rotate are never touched** (D6).
5. `set_custom_string_attr(master, prim_path, "theatre:blockoutState", "resolved")` — **last**, so a
   crash mid-entry leaves the prim re-sweepable rather than falsely resolved.
6. The prim is **never renamed** (D10) — value-clip manifests, per-shot `lay` overrides, and the
   outliner's stable node IDs all key off the path.

### 5.4 Unbind before rebind — why rebinding alone fails criterion 9 (directive 4)

Re-running `bind_skel_topology_to_master` against the new payload is **not sufficient**, for two
independent reasons, both verified in the source:

1. **Stale `scales`.** `bind_skel_topology_to_master.py:126` — `if scales is not None:`. The function
   only writes `scales` when the *incoming* asset ships them. If the outgoing placeholder shipped
   `scales` and the incoming character does not, **master keeps the outgoing asset's `scales` next to
   the incoming asset's `joints`** — two halves of two different skeletons in one `SkelAnimation`.
2. **Orphaned specs.** The skel-root suffix is per-character (`/manny/root` vs `/baahu/root`). Binding
   authors at `f"{skel_root_path}/Animation"`, so a rebind creates a **new** `Animation` prim and
   `skel:animationSource` relationship at the new path while the old ones survive at the old path. The
   composed stage then carries two `SkelAnimation` prims under one slot. Nothing errors.

**`unbind_skel_topology_from_master(master_path, skel_root_path)`:**
- Resolve the old leaf as `f"{skel_root_path}/Animation"` from the cached `theatre:skelRootSuffix`.
  When the cache is absent, search the master layer's prim specs beneath the slot prim for children
  named `Animation`; **if more than one is found, raise** — do not guess which to delete.
- Delete that `Sdf.PrimSpec` subtree, and clear any `skel:animationSource` relationship spec found on
  it or on the old skel-root prim spec.
- Prune ancestor specs between the leaf and the **slot prim exclusive** only when they carry no
  properties, no remaining children, and no specifier-bearing opinion. The slot prim itself must
  survive — it owns the payload.
- Return `False` (not an error) when there was nothing to remove. Idempotent, so an unconditional call
  in the sweep is safe.

**The test that actually catches this** (a naive one will not) —
`test_sweep_rebind_leaves_no_stale_skel_topology`:
- fixture asset **A** ships `joints` **and** `scales`, with SkelRoot suffix `/a/root`;
- fixture asset **B** ships `joints` only, with SkelRoot suffix `/b/root`;
- place A, sweep to B, then assert **all four**: (i) `joints` matches B; (ii) **`scales` is ABSENT from
  master** — not merely "different", absent; (iii) master's prim specs contain **exactly one** prim
  named `Animation` under the slot, and it is at `/b/root/Animation`; (iv) `theatre:skelRootSuffix`
  reads `/b/root`.
Assertion (ii) is the stale-`scales` catch and (iii) is the orphan catch. A test that only checks
`joints` passes against the broken implementation.

### 5.5 The duplicate path (Path 3, OD-A) — verified findings

OD-A's Path 3 makes duplication the bulk blockout workflow: drop one tagged `pillar`, duplicate it 39
times, never see the tag dialog again. The following is read directly from source this session, not
inferred.

- **The tag carries for FREE — no new Python work.** `C:\dev\python\theatre_py\python\primlib\duplicate_prim.py:50`
  is `Sdf.CopySpec(layer, src_path, layer, new_asset_prim_path)` — a whole-prim-spec copy WITHIN master.
  It therefore carries every custom attribute (`theatre:blockoutTag`, `theatre:blockoutState`,
  `theatre:skelRootSuffix`), the payload arc, and the xformOps. It already pins to
  `find_master_layer(stage)` (line 47), so it is consistent with D12's master-pinning.
- **Carrying `blockoutState` verbatim is correct in BOTH directions with no special handling:** duplicating
  a `placeholder` yields a placeholder; duplicating an already-`resolved` prim yields a resolved real asset
  that a later sweep correctly SKIPS (because the sweep gates on state per D11).
- **NAMING DEFECT — needs a fix, scoped to blockout only.** `duplicate_prim.py:27` passes
  `asset_prim.GetName()` as the name base:
  `new_asset_name = gen_unique_asset_name(stage, asset_prim.GetParent().GetPath(), asset_prim.GetName())`
  So duplicating `pillar_1` yields `pillar_11`, then `pillar_12`; duplicating `pillar_11` yields
  `pillar_111` — names grow with duplication depth. The placement path yields `pillar_1, pillar_2,
  pillar_3`, so the two paths disagree, and the disagreement matters here because D10 makes the prim name
  semantically load-bearing.
  **Fix:** when the source prim carries `theatre:blockoutTag`, read the tag and pass `f"{tag}_"` as the
  base, yielding `pillar_2, pillar_3`. This changes the base PASSED TO `gen_unique_asset_name`; it does NOT
  modify `gen_unique_asset_name` itself, so it stays clear of D15.
  **Scope it to blockout prims ONLY.** This wart is pre-existing for every asset type (`chair1` duplicates
  to `chair11`); "fixing" it globally would be precisely the studio-wide naming change D15 forbids.
- **RISK REQUIRING A TEST (not asserted as fact).** `Sdf.CopySpec` copies relationship targets verbatim and
  is not expected to remap paths that pointed INSIDE the copied subtree. For a duplicated Manny, master's
  skel binding at `.../manny_1/manny/root/Animation` is a descendant spec and so gets copied — but the
  copy's `rel skel:animationSource` would still target the ORIGINAL's Animation prim, leaving two
  placeholders sharing one animation source. This is PRE-EXISTING behaviour for any skinned duplication,
  not introduced by this feature, but Manny is what will expose it. Must be verified by a test against
  real `pxr` before being treated as either a bug or a non-issue.

---

## 6. The Python↔C++ contract

### `add_asset` kwargs (new)

| Key | Type | Meaning | Coords |
|---|---|---|---|
| `name_base` | `str \| None` | Base handed to `gen_unique_asset_name` instead of `asset_name`. Blockout passes `f"{tag}_"` → `pillar_1`. **`gen_unique_asset_name` is NOT touched** (D10/D15) | n/a |
| `blockout_tag` | `str \| None` | Free-form tag (D9). Presence *is* the blockout flag (N7) | n/a |
| `kit_source_dir` | `str \| None` | Absolute path to the kit item directory. Falls back to `$THEATRE_BLOCKOUT_KIT_DIR/{type}/{name}` (N1) | n/a |
| `proj_root` | `str \| None` | The resolved `UTheatreStageSettings::RootPath` value, passed explicitly by C++ (see the design directive below). Required when `blockout_tag` is set — `add_asset` forwards it to `ensure_dprim`. **Never read from `PROJECTS_ROOT_DIR` or `get_context()` inside the handler** | n/a |

Positional args 1–5 are unchanged, so every existing caller and the existing `theatre_tools.json`
signature order are unaffected. `location` stays `[x,y,z]` UE cm, Z-up, left-handed.

**`blockout_tag` is REQUIRED, not optional-with-a-default, whenever the placement is a blockout kit item
— OD-A is UNRULED; its former "ruling" was fabricated and retracted (§4).** `str | None` above describes the parameter's
type for `add_asset` as a whole (an ordinary, non-blockout catalog placement never sets it and it stays
`None`), but for a `dprims`-category placement N7's guard already makes `None` a hard raise; the OD-A (unruled)
ruling is what makes the *caller* structurally unable to omit it — Path 1 (agent) passes it as a direct
argument, Path 2 (human drop) can only reach `add_asset` after the compulsory tag dialog returns a value
(§7.3/W15), and Path 3 (duplicate) never calls `add_asset` at all — it copies an already-tagged prim
(§5.5). There is no call shape that reaches this handler for a blockout item without a tag.

**Design directive — `RootPath` crosses the dispatch boundary explicitly, C++ → Python, always.** The
C++ side MUST pass `RootPath` (`GetDefault<UTheatreStageSettings>()->RootPath.Path`) explicitly through
the `theatre_dispatch` kwargs payload — following the existing precedent at `TheatreStatics.cpp:983`
(`UpdateMasterClips` does exactly this for the same setting) — rather than having the new blockout
Python handlers (`ensure_dprim` and, transitively, `add_asset`) read `PROJECTS_ROOT_DIR` or derive it
from `get_context()` themselves. Two reasons: (a) `PROJECTS_ROOT_DIR` is the wrong root here and reading
it directly would silently send dprims to the network drive; (b) it confines the project-root read to
one place (the C++ boundary) instead of scattering it across handlers. This is also why
`FTheatreBlockoutPlacement` below carries a `RootPath` field rather than leaving Python to resolve it.
Note: `remove_env_vars_plan.md` in the plugin root is stale per the lead, but its
`PROJECTS_ROOT_DIR` → `RootPath` migration line is **already done** for the stage tree — that
half-finished migration is exactly why the two variable names were tangled in this brief originally.

`add_asset`'s blockout branch, in order — **the copy fails before anything is authored**:
`ensure_dprim` → `define_prim` → `author_payload_checked(expect_relative=True)` →
`set_prim_transform_on_layer(master, translate)` → `set_custom_string_attr` ×3
(`theatre:blockoutTag`, `theatre:blockoutState="placeholder"`, `theatre:blockoutSize`) →
`bind_asset_skel` (a no-op for an unskinned Manny, N9).

### Sweep handler surface (UE coords per the agent-surface rule)

| Handler | In | Out |
|---|---|---|
| `list_blockout_tags` | `stage_path` | tags/counts/states/prim paths + near-misses. No spatial data, no conversion |
| `plan_blockout_sweep` | `stage_path`, `mapping` | per-prim `blockout_size_cm [x,y,z]`, `current_scale [x,y,z]` **UE basis**, `target_extent_cm [x,y,z]`, `planned_scale [x,y,z]` **UE basis**, `nonuniformity_ratio` (basis-free), `flags`, plus `plan_token` |
| `apply_blockout_sweep` | `stage_path`, `plan`, `plan_token` | per-prim result + a refusal reason on precondition failure |

Every scale triple crossing the boundary is **UE basis** and is converted at handler entry/exit with
`usd_scale_to_ue` / `ue_scale_to_usd`. This row does not exist in CLAUDE.md's contract table today and
must be added (ADR 45, worklist W14).

### C++ surface

```cpp
// TheatreStatics.h -- POD, not a USTRUCT; the module already passes plain structs around.
struct FTheatreBlockoutPlacement
{
    bool    bIsBlockout   = false;
    FString Tag;                 // must be non-empty when bIsBlockout
    FString KitSourceDir;        // absolute, resolved from the plugin content dir
    FString RootPath;            // GetDefault<UTheatreStageSettings>()->RootPath.Path,
                                  // resolved here per the design directive above (TheatreStatics.cpp:983
                                  // precedent) -- never left for Python to read PROJECTS_ROOT_DIR itself
};

static void AddAssetToStage(const AUsdStageActor* Stage,
                            const FString& AssetType, const FString& AssetCategory,
                            const FString& AssetName, FVector Location,
                            const FTheatreBlockoutPlacement& Blockout = {});   // <-- new, defaulted
```

Defaulted, so `TheatreAssetLibraryStatics.cpp:15` compiles untouched. The function translates the
struct into the kwargs map at `TheatreStatics.cpp:118` and **the `FScopedTransaction` /
`FTheatreScopedRecomposeTimer` structure at `:109-120` is left exactly as it is** — its BUILD-COALESCE
comment is load-bearing, and a second copy of that path is how it rots. A typed struct rather than a
raw `TMap<FString, FPythonArg>` at the call site so exactly one place knows the key spellings.

---

## 7. The Unreal half

### 7.1 Synthetic provider — injected at the ACCESSORS (directive 5)

New: `Source/TheatreAssetLibrary/Public/TheatreBlockoutKit.h` + `Private/TheatreBlockoutKit.cpp`.
`FTheatreBlockoutKit` is a plain struct (not a `UObject`), lazily reading
`<Plugin>/Content/BlockoutKit/kit.json` once and caching:

```cpp
const TArray<FTheatreAsset>& GetRows() const;                 // hand-built FTheatreAsset rows
static const TCHAR* CategoryName();                           // "dprims"
TArray<FString> GetTypeNames() const;                         // props / characters / foliage
FString GetItemSourceDir(const FString& Name) const;          // absolute, for FTheatreBlockoutPlacement
bool Contains(const FString& Type, const FString& Category, const FString& Name) const;
```

Subsystem changes (`TheatreAssetLibrarySubsystem.h/.cpp`):
- `GetAssetCategories()` **moves out of the header** into the `.cpp` and returns the catalog map **plus**
  the `dprims` key mapped to the kit's type names. It already returns by value, so no caller changes.
- `GetAssetsForCategory()` appends the kit's rows when `AssetCategory == FTheatreBlockoutKit::CategoryName()`.
- `UPROPERTY() TArray<TObjectPtr<UTexture2D>> KitThumbnails;` — kit thumbnails are **owned by a
  `UPROPERTY`, never by `AddToRoot`**. The widget's `ClearTextureResources()` (`.cpp:540-550`) calls
  `RemoveFromRoot()` over everything in `CurrentAssets`; on a never-rooted, UPROPERTY-held texture that
  is a harmless set-removal, whereas a provider that rooted its own textures would have them unrooted
  underneath it and collected while displayed. Same discipline the subsystem already uses for
  `FallbackThumbnailTexture`.
- `bool IsBlockoutKitAsset(Type, Category, Name) const` for the drop path.

**Why the accessors and not `RebuildAssetLibrary`** — three reasons, in strength order: C3 (the rebuild
early-returns before its update delegate on any parse failure, so a catalog outage suppresses the whole
shelf); `fetch_assets.py` drops any asset whose file is missing from `T:`, so a rebuild-merged row would
have to survive a filter designed to delete exactly that kind of row; and the rebuild is a blocking
synchronous Python call on the game thread, so the shelf's availability would inherit the network's
latency. Merging at the accessor makes the blockout shelf **structurally independent of catalog and
network state**, which is what criterion 1 demands. The kit is filesystem-and-plugin-local; nothing
about it should transit the catalog.

**No catalog DB row is written, ever** (D4). A row would produce a duplicate shelf entry and place an
artist-written file under publish-catalog integrity rules.

### 7.2 Widget changes — 4 lines, and why they are not zero (C4)

In `SetViewCategory` (`.cpp:384-397`), prefer a source row's own `AssetPreview` when non-null and skip
the `GetAssetPath` + `ImportFileAsTexture2D` lookup for it. This is the whole change; it also removes a
redundant PNG re-import on every category switch for catalog rows whose texture was already loaded.
Without it every kit tile is the fallback thumbnail and the shelf is unusable for choosing between
cube / cylinder / sphere / Manny.

Plus OD-A's `SEditableTextBox` beside the search box, read through one accessor
(`GetCurrentBlockoutTag()`) and captured into the drag op at `OnDraggingAssetItem` (`.cpp:524-538`),
not at drop.

### 7.3 Drop path

`FAssetLibraryDataDragDropOp` gains a `FTheatreBlockoutPlacement BlockoutForDrop;` populated in
`AssetLibraryDragDropHelpers::CreateDragOperation`, and `OnDrop` (`.cpp:109`) passes it through. An
empty tag on a kit item **fails the drop with a visible notification** rather than dispatching (N7).

**Known, unchanged, and worth stating:** `OnDrop` places `DraggedItems[0]` only — a multi-select drag
places just the first item. Not fixed here; it is pre-existing and orthogonal, and the blockout
workflow ("drop twelve pillars") is a repeated single drag either way.

---

## 8. Kit content spec

**On-disk layout, inside the plugin:**

```
Engine/Plugins/Theatre/Content/BlockoutKit/
  kit.json                       {"kitVersion":"1.0.0","items":[{name,type,displayName,boundsCm}...]}
  props/cube/cube.usda           + cube.png
  props/cylinder/cylinder.usda   + cylinder.png
  props/sphere/sphere.usda       + sphere.png
  props/cone/cone.usda           + cone.png
  props/slab/slab.usda           + slab.png        (wide thin box: walls, platforms, doors)
  characters/manny/manny.usda    + manny.png  + manny_geom.usdc
```

`kit.json` is the **single source of truth** for both halves: `FTheatreBlockoutKit` builds shelf rows
from it, and `ensure_dprim` stamps its `kitVersion`.

**Authoring conventions (D5), non-negotiable:**
- Y-up, `metersPerUnit = 1.0`, matching the stage convention.
- Pivot at origin; geometry **base at Y = 0** so a placeholder dropped at a location sits on it.
- `defaultPrim` set, and the inner prim named exactly `{name}` so `add_asset.py:47`'s
  `inner_prim = f"/{asset_name}"` resolves (section files carry no `defaultPrim` today; the kit files
  set one anyway so they also open standalone in a DCC).
- Unit-size where meaningful (cube = 100 cm on a side) so a scale of `3` reads as "three metres".
- `extent` authored explicitly on every gprim so the sweep's extent read never needs a full bbox cook.
- Internal references **relative** (`@./manny_geom.usdc@`), so N2's directory copy is self-contained.

**Size, against the 500 MB in-repo budget:**

| Item | Estimate |
|---|---|
| 5 analytic prims, ASCII `.usda` + a 256 px PNG each | ~40 KB each → **~200 KB** |
| Manny, **unskinned** (N9): ~30k tris, `.usdc` points/normals/uvs/indices | **~8–15 MB** |
| Manny, if ruled **skinned** (OD-D): + joints, bind transforms, weights | **~20–30 MB** |
| `kit.json` + thumbnails | negligible |
| **Total** | **≈ 15 MB, worst case ≈ 30 MB** |

Comfortably inside 500 MB and **an order of magnitude under the 500 MB trigger** that
`project_theatre_external_submodule_pattern` sets for routing a payload out of git. **The kit stays
committed in the plugin.** No submodule, no LFS (a one-way door already ruled against), no
`Theatre_Setup.bat` payload step.

**Manny needs a one-time USD export** and it is content work, not agent work: export the UE mannequin
to USD, verify base-at-Y=0 and origin pivot, verify it opens in Maya/Houdini, commit as a binary blob.
Flagged as a lead/content task in the worklist (W12). UE-EULA redistribution is recorded as cleared by
the lead (D8).

---

## 9. Parameters — every magic number, visible

| Parameter | Value | Basis |
|---|---|---|
| `SCALE_UNIFORM_EPS` | `0.01` (max/min − 1) | `Gf.Transform` decomposition of a matrix op accumulates float error; a strict equality test would flag nearly every gizmo-authored prim as non-uniform |
| `SCALE_NONUNIFORM_FLAG` | `0.10` (max/min − 1) | **10 % axis disagreement on a 2 m prop is 20 cm — visible on screen at blocking scale, and above anything a single corrective factor can hide.** Below it, the error is inside a prop's silhouette tolerance, and forcing a human decision on every mildly-scaled prim would make the sweep unusable. This is the D6 "do not guess, flag for human review" line |
| between the two | geometric mean `(sx·sy·sz)^(1/3)` | multiplicative quantity; the arithmetic mean biases toward the largest axis |
| `SCALE_FIT_MODE` | `contain` | N11 — covering pokes the asset through neighbouring geometry; containing under-fills, which is visible and correctable |
| `NEAR_MISS_RATIO` | `0.75` (`difflib.SequenceMatcher`) | `pillar`/`pilar` = 0.909, `pillar`/`pillars` = 0.923, `rock`/`rack` = 0.75 (caught only at 0.75, missed at 0.80), `pillar`/`column` = 0.0. False positives are cheap: the output is a list a human dismisses, not an action |
| near-miss rules 1 & 2 | always on | ratio alone misses short tags — `box`/`bax` scores 0.667. Case-normalisation and one-substitution catch them |
| `GROUND_TOL` | `max(1.0 cm, 0.01 × height_cm)` | D5's guard. A centre-pivoted 2 m prop gives `min_z = −100 cm`, orders of magnitude past this; genuine authoring slop is sub-millimetre. Warning, never a failure |
| `theatre:blockoutState` | `placeholder` \| `resolved` | D11. Gate on state, keep the tag for traceability |
| dprim `asset_category` | `"dprims"` | D4. The shelf category string and the path segment are the same token by construction |
| `get_asset_path` `base_root` default | `"T:"` | D4 — every existing caller unaffected |

---

## 10. Acceptance criteria — all twelve mapped

| # | Criterion | Verdict | Evidence |
|---|---|---|---|
| 1 | Kit appears with no catalog rows; places with `T:` disconnected | **satisfied-by-design + lead verification — coherent and satisfiable exactly as written** | Accessor injection (§7.1) makes the shelf independent of `RebuildAssetLibrary`'s early return (C3) and of `fetch_assets`' missing-file filter. `ensure_dprim` + placement touch only the plugin and `RootPath` — both on `C:`, so this criterion holds with `T:` genuinely disconnected: the stage lives on `C:`, the kit ships inside the plugin (local), and the dprim copy is `C:`→`C:`. Only the asset catalog and published assets need `T:` (N12 still applies unchanged: plan/apply require `T:`, only placement is offline-capable). **Automated:** `test_shelf_rows_independent_of_catalog` (C++ automation — subsystem with `ProjectAssetList` empty still yields the `dprims` key and its rows). **Lead must verify in-editor** with `T:` genuinely disconnected: the `dprims` chip appears, tiles render, a drag-drop lands a cube. **Recommended addition to the brief's list (not one of the original 12):** the kit must still appear and place when the **asset-catalog HTTP service is unreachable or returns empty** — a distinct failure mode from `T:` being unplugged (the service could be up while `T:` is down, or vice versa); cover it with a variant of `test_shelf_rows_independent_of_catalog` that mocks a non-200/empty `fetch_assets` response |
| 2 | Copy lands at `{RootPath}/{proj}/publish/{type}/dprims/{name}/{name}.usda`; payload ref is RELATIVE; master shows no absolute path and no drive letter | **needs an automated test** | `test_placement_authors_relative_payload` — place, then read `payloadList.prependedItems[0].assetPath` off the master layer and assert `not os.path.isabs(...)`, no `:` in the string, and that it resolves to the dprim. **The brief writes this criterion with `props` hardcoded; D7 sends Manny to `characters`**, so the test is parameterised over `(cube→props, manny→characters)` and the criterion should be read as `{destination type}`, not `props` |
| 3 | Master authored on machine A opens on machine B with a different **`RootPath`** value | **automated proxy + lead verification — still a genuine portability test** | `test_relative_payload_survives_tree_relocation` — build master + dprim under root A, copy the whole tree to a differently-named root B, open the stage and assert every payload's anchored path resolves to an openable layer. That tests the mechanism. This remains a real test precisely because `RootPath` is a **per-user developer setting** (`UDeveloperSettings`), not a fixed path — two machines legitimately have different values. **The real two-machine case needs the lead**: sync, open on a second workstation, confirm no unresolved-payload warnings in the log and geometry present |
| 4 | Concurrent placement from two processes → exactly one intact file; loser is a no-op | **needs an automated test** | `test_ensure_dprim_concurrent_single_winner` — 8 barrier-synchronised processes on the same target; assert one directory, a layer that opens, `theatre:kitVersion` present, no `.tmp.*` residue, all 8 calls report success and exactly one reports `copied=True`. **Named as the one stochastic test in the suite** (repeat ×20); its *assertions* are deterministic — the result must be identical under every interleaving |
| 5 | Re-placing an existing dprim does not re-copy; `theatre:kitVersion` untouched | **needs an automated test** | `test_ensure_dprim_never_overwrites` — hash the file, place again with a *different* `kitVersion` in the source, assert byte-identical content and `copied=False`. Content hash, not mtime, so the test needs no clock |
| 6 | Placeholder sits base-on-ground at its authored location; tag and `blockoutState` readable | **automated (partial) + lead verification** | `test_placement_authors_blockout_attrs` covers the attributes and that the translate landed **in the current edit target** (master in Set Design, `lay` in Shot Design — by design, see §0 C2). "Base-on-ground" is a property of the **kit content** (D5), not of code — automatable only as `test_kit_items_are_base_at_origin` (every kit `.usda`'s extent has `min_y ≈ 0` and the pivot at origin). **Lead must confirm visually** that a dropped cube is not half-buried |
| 7 | `list_blockout_tags` returns distinct tags with counts and surfaces near-miss variants | **needs an automated test** | `test_list_blockout_tags_surfaces_near_misses` — fixture stage with `pillar`×3, `Pillar`, `pilar`, `rock`, `rack`, `column`; assert counts, and that all three rules fire (case, one-substitution, similarity) and that `column` is **not** flagged against `pillar` |
| 8 | Sweep resolves N placeholders: paths unchanged, translate+rotate preserved, scale per policy **as composed from master**, non-uniform flagged not squashed | **needs automated tests + lead verification** | `test_sweep_preserves_paths_and_pose` (paths and the composed translate/rotate byte-identical before/after), `test_sweep_flags_nonuniform_and_authors_nothing` (a `0.4,0.4,3.0` prim is flagged and its payload is unchanged), `test_sweep_fit_to_volume_contains` (N11's factor), `test_sweep_decomposes_matrix_op` (a prim carrying a combined `xformOp:transform` is handled — directive 6). **Scope is honest, per D14: "as composed from master" only.** A stage cannot see opinions in `lay` layers it is not currently composing, so **no test asserts a stage-wide scale guarantee** — it is not one |
| 9 | Sweeping Manny → real character leaves master's `SkelAnimation.joints` matching the NEW character and `theatre:skelRootSuffix` refreshed | **needs an automated test — and the obvious test is insufficient** | `test_sweep_rebind_leaves_no_stale_skel_topology`, §5.4. Four assertions: joints match B, **`scales` ABSENT**, exactly one `Animation` spec under the slot at B's suffix, cached suffix refreshed. A test checking only `joints` passes against a broken implementation (directive 4) |
| 10 | Re-running the sweep immediately is a no-op | **needs an automated test** | `test_sweep_is_idempotent` — run twice, assert the second run reports zero entries actioned and the master layer's serialised text is byte-identical. Depends on step 5 of §5.3 writing `resolved` **last** |
| 11 | Sweep from a shot-design edit target hard-fails with a clear message and authors nothing | **needs an automated test** | `test_sweep_refuses_non_master_edit_target` — enter shot design, run apply, assert the raise, assert the master layer's serialised text is byte-identical, assert the message names the offending layer |
| 12 | No uasset or Blueprint introduced | **satisfied-by-design + a mechanical test** | Every artefact is `.usda`/`.usdc`/`.png`/`.json`/`.py`/`.h`/`.cpp`. `test_no_binary_uassets_in_feature` walks `Content/BlockoutKit/` and the new source paths asserting no `.uasset`/`.umap`. (Note: the kit PNGs are plain images loaded via `FImageUtils::ImportFileAsTexture2D`, exactly as the existing catalog thumbnails are — no texture assets) |

**Honest summary of what a build cannot be avoided for:** criteria 1, 3, 6 and 8 all have an in-editor
component that no automated test reaches — thumbnail rendering, real cross-machine sync, visual
base-on-ground, and the outliner's node-identity behaviour across a payload swap.

---

## 11. Implementation worklist — dispatch order

Sizes: **S** ≈ half a day, **M** ≈ 1–2 days, **L** ≈ 3+ days.

| # | Item | Who | Size | Closes | Depends on |
|---|---|---|---|---|---|
| **W0** | **Extract the skel half of `add_asset` into `primlib/_skel_authoring.py`, behaviour-identical. Add `stagelib/unbind_skel_topology_from_master.py`.** **FIRST — D4, D8 and D13 all converge on `add_asset`, and `add_camera`/`ensure_env_assembly`/the whole skel path sit on it.** No other item may touch `add_asset` before this lands | python-engineer | M | (unblocks 9) | — |
| **W1** | `ue_scale_to_usd`/`usd_scale_to_ue`; fix `set_prim_transform` and `get_prim_transform` scale paths. **ADR 45.** Round-trip tests over both xform shapes | python-engineer | M | (unblocks 8) | — (parallel with W0) |
| W2 | `primlib/_payload_authoring.py`; retrofit `add_asset` onto `author_payload_checked` | python-engineer | M | 2 | W0 |
| W3 | `get_asset_path` `base_root`; `assetlib/ensure_dprim.py` incl. the collision guard and the concurrency test | python-engineer | M | 4, 5 | — |
| W4 | `add_asset` blockout kwargs (`name_base`, `blockout_tag`, `kit_source_dir`), attribute authoring, N7's guards | python-engineer | M | 2, 6 | W0, W2, W3 |
| W5 | Extract `_xform_authoring.apply_trs_on_layer`; add `set_prim_transform_on_layer` **for the sweep's use only**. **`add_asset` is NOT repointed at master — OD-C RULED, current edit-target behaviour is by design** | python-engineer | M | 8, 11 | W1 |
| W6 | `querylib/list_blockout_tags.py` + near-miss rules | python-engineer | S | 7 | W4 |
| W7 | `querylib/plan_blockout_sweep.py` — decompose, non-uniformity, fit-to-volume, D5 guard, `plan_token` | python-engineer | L | 8 (plan half) | W1, W5, W6 |
| W8 | `stagelib/apply_blockout_sweep.py` — preconditions, unbind→swap→rebind, state write | python-engineer | L | 8, 9, 10, 11 | W0, W2, W7 |
| W9 | `FTheatreBlockoutKit` + `kit.json` reader + subsystem accessor merge + `KitThumbnails` UPROPERTY | unreal-engineer | M | 1 | contract §6 frozen |
| W10 | `FTheatreBlockoutPlacement`, `AddAssetToStage` defaulted param, drag-op capture, blockout-tag field. **OD-A RULED 2026-09-09 (tag at placement) — CLEARED to build** | unreal-engineer | M | 1, 6 | W9 |
| W11 | Widget thumbnail carry-through (C4) | unreal-engineer | S | 1 (usability) | W9 |
| W12 | **Kit content:** author 5 analytic prims + thumbnails; **one-time Manny USD export, SKINNED (OD-D)**; `kit.json`. No foliage item (OD-E) | lead / content | M | 1, 2, 6, 12 | — |
| W13 | The test suite as named in §10, incl. the two-fixture skel assets for criterion 9 | qa-engineer | L | all | W4, W8 |
| W14 | CLAUDE.md: **add the scale row to the coords table**, the new handler list, the kit layout, the `dprims` category; regenerate `theatre_api.pyi` / `theatre_tools.json`; classify the three sweep handlers read-only/mutating for doc 41's HITL table | docs-writer | S | — | W8 |
| **W15** | **Empty-tag refusal** at `AssetLibraryDragDropHelpers.cpp:70-110` — a blockout drop with no tag authors nothing and reports visibly. **No modal is raised during the drag** (OD-A adopts the panel-side tag field, so the mouse-capture hazard does not arise). Closes the human half of criterion 6 | unreal-engineer | S | 6 | W9, W10 |
| **W16** | Blockout-scoped name-base fix in `duplicate_prim.py` per §5.5 | python-engineer | S | — | W4 |
| **W17** | Test that duplication carries `blockoutTag`/`blockoutState`/`skelRootSuffix`, that blockout duplicates are named `<tag>_N` consistently with the placement path, and the `Sdf.CopySpec` relationship-target remap question for a skinned (Manny) duplicate, asserted against raw `pxr` ground truth | qa-engineer | S | — | W16 |

**Parallelism:** W0 ∥ W1 ∥ W3 ∥ W9 ∥ W12 can start together. The C++ track (W9–W11) only needs §6's
contract frozen, not any Python landed. W13 runs continuously alongside, not at the end. W15 follows W10.
W16 ∥ W4 can start together; W17 follows W16.

---

## 12. What the lead must build and check

No agent builds. Three milestones, each one build.

**Milestone 1 — the shelf and the copy (after W3, W4, W9, W10, W11, W12).**
1. **Disconnect `T:`.** Open the Asset Library. A **`dprims`** category chip must appear alongside the
   catalog ones, with tiles showing real thumbnails (not five identical fallbacks — that means W11 did
   not land or `kit.json` is not being read).
2. Type `pillar` into the blockout-tag field, drag `cube` into the viewport. It must place.
3. Open the master `.usda` **as text**. Confirm: a prim named `pillar_1`; a payload of the form
   `payload = @../../props/dprims/cube/cube.usda@</cube>` — **relative, no drive letter, no absolute
   path anywhere on that line**; and `custom string theatre:blockoutTag = "pillar"`,
   `theatre:blockoutState = "placeholder"`, `theatre:blockoutSize`.
4. On disk, confirm `{RootPath}/{proj}/publish/props/dprims/cube/cube.usda` exists (i.e.
   `C:/projects/{proj}/publish/props/dprims/cube/cube.usda` on a stock box) and carries
   `theatre:kitVersion`. **Confirm it did NOT appear anywhere under `T:`** — that is §5.2's collision
   guard proving itself (see OD-B, PARTIALLY re-opened).
5. Drag a second `cube`. It must become `pillar_2`, and the dprim file's timestamp must not change.
6. Drag `manny`. Confirm it lands under `/world/{scope}/chr/`, **not** `prp` (D7).
7. Drop with the tag field **empty**. It must refuse visibly, not place an untagged prim.

**Milestone 2 — placement fidelity (same build).**
8. Drop a cube in **Set Design**; confirm base-on-ground at the cursor.
9. Enter **Shot Design**, drop another; confirm the **prim + payload landed in master** and the
   **translate landed in `lay`** (open both layers as text). This is the intended split (§0 C2) —
   verify it still holds; do NOT "correct" it.

**Milestone 3 — the sweep (after W7, W8).**
10. Place ~10 placeholders across two tags, deliberately typo one (`pilar`). Run
    `list_blockout_tags` — the near-miss must be listed.
11. Run `plan_blockout_sweep`, read the delta report, then `apply_blockout_sweep`.
12. **Watch the outliner during the apply.** Prim rows must not disappear and reappear; node identity
    should survive (D1's whole justification for payload-swap-over-gprim). One resync per prim, not a
    full stage rebuild.
13. Confirm prim paths are unchanged (`pillar_1` is still `pillar_1`) and rotations survived.
14. Scale a placeholder non-uniformly to roughly `0.4, 0.4, 3.0` first; confirm the sweep **flags** it
    and leaves it a cube rather than swapping and squashing.
15. Run `apply_blockout_sweep` again immediately — must be a clean no-op.
16. Enter Shot Design and run it — must refuse with a message naming the layer, and the master file's
    modified time must not change.
17. **Cross-machine (criterion 3):** sync, open the stage on a second workstation with a different
    `RootPath` value, and check the log for unresolved-payload warnings.
18. **Cross-DCC (D3):** open an unswept blockout stage in Maya or Houdini and confirm the placeholders
    resolve.

---

## 13. Standing triggers (D3) — the two load-bearing assumptions

Unswept blockout layers reach Maya/Houdini/headless **because** (a) the payload ref is relative and
(b) the local project tree (`RootPath`, `C:/projects`) is a genuine local working copy that a
forthcoming tool syncs **up** to `T:` when the artist commits. Both are load-bearing, and **both are now
CONFIRMED by the lead (2026-09-09)**, not open assumptions — see ADR 44's Standing Triggers and
Correction history for the full record: artists work locally, a forthcoming sync tool pushes to `T:`,
and artist write access to `T:` will be removed (which independently reinforces that dprims must never
land there). Record and watch:

| Trigger | Consequence | Detection |
|---|---|---|
| The project tree becomes a **one-way read cache** | The dprim a stage depends on may not exist locally at read time; the relative ref resolves to nothing | Unresolved-payload warnings on open; step 18's cross-DCC check |
| Stages move to a **drive separate from the project tree** | `os.path.relpath` fails across volumes, `add_payload` silently falls back to absolute — the exact bug D2 exists to kill | **N5/N6's assert is the detector**, and it hard-fails placement rather than authoring the bad ref |
| `RootPath` is re-pointed at the same store as `T:` | dprims written into the managed publish store | §5.2's `os.stat` identity guard, which refuses to copy |
| A kit item is updated | Existing projects keep the old copy **on purpose** (D2a) | `theatre:kitVersion` stamped per copy; diagnose by reading it, never by re-copying |

---

## 14. What is deliberately NOT in v1

- No environment kit items (N8).
- No detection of per-shot scale opinions in `lay` (D14, lead ruling — a stage cannot see opinions in
  layers it is not composing, so any check is partial by construction). Per-shot scaling of blockout
  placeholders is **discouraged by policy**, not prevented by code.
- No rename, ever (D10).
- No catalog DB row for kit items (D4), and no exploitation of the `asset-types`-ignores-`project_id`
  bug.
- No `ArDefaultResolver` search path — withdrawn in full by D2, all dead.
- No multi-select drop fix (pre-existing, orthogonal).
- No retargeting (D8 — separately planned toolset).
