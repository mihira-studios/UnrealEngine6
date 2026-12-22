# USD Notice Granularity — De-risk Verdict for the MVVM Outliner Sync Layer

**Scope of evidence.** Everything below was read from source on disk on 2026-07-21. Engine is a
**UE 5.8 source build** (`Engine/Source/Runtime/Launch/Resources/Version.h:58-59`) bundling
**USD 26.03** (`PXR_MINOR_VERSION 26`, `PXR_PATCH_VERSION 3`, `PXR_VERSION 2603` —
`Engine/Plugins/Runtime/USDCore/Source/ThirdParty/USD/include/pxr/pxr.h:13-16`). In this build the
USD plumbing (UnrealUSDWrapper, USDUtilities, USDClasses, bundled USD) lives in
`Engine/Plugins/Runtime/USDCore`, not in the USDImporter plugin; `AUsdStageActor` and the stage
editor remain in `Engine/Plugins/Importers/USDImporter`. The bundled ThirdParty USD ships
**headers + prebuilt libs only** — no `changeList.cpp` — so claims about USD *implementation*
behavior (as opposed to header contracts and Epic's consuming code) are flagged where they rest on
baseline USD knowledge rather than on-disk source.

---

## TL;DR — Verdict

**The assumption survives, with one carve-out. Diff-based updates are viable, but only if the new
sync layer (a) listens on `FUsdListener` or a raw pxr listener instead of the
`AUsdStageActor::OnPrimChanged` delegate Theatre uses today, and (b) treats every resync as
"re-read this subtree and reconcile", using notice data as *hints* for identity, not as a complete
event stream.**

| Diff kind | Derivable from notices? | Surface required | Notes |
|---|---|---|---|
| Property/info change (value, metadata) | **Yes, fully** — path + field name + old/new values | `FUsdListener` | Values are spec-level, not composed; re-read composed value |
| Add prim | **Yes** — resync at prim + `bDidAddNonInertPrim`/`bDidAddInertPrim` | `FUsdListener` | New subtree still needs enumeration (that's inherent, not a loss) |
| Remove prim | **Yes** — resync at prim + `bDidRemoveNonInertPrim`/`bDidRemoveInertPrim`, prim gone from stage | `FUsdListener` | |
| Rename (same parent) | **Yes, for in-process edits** — `bDidRename` + `OldPath` per resynced path | `FUsdListener` | Proven by Epic's own transactor replaying renames from this exact payload |
| Reparent | **No via `FUsdListener`.** Only classifiable when authored through `UsdNamespaceEditor` *and* listening raw (`GetPrimResyncType()` → `ReparentSource/Destination` + associated path) | raw pxr listener | Copy-spec+delete reparents are indistinguishable from remove+add |
| Variant switch, payload load/unload, reference/payload arc edit | Resync at the owning prim (scoped, not root) | any | Correctly means "subtree arbitrarily changed" — re-read is the *right* response, not a degradation |
| Sublayer insert/remove, layer reload (root layer stack) | Collapses to a **root (`/`) resync** | any | Full re-read + reconcile; rename identity unrecoverable across this |
| `AUsdStageActor::OnPrimChanged` (Theatre today) | **Path + bool only. Everything else is destroyed.** | — | Current surface cannot support diffing at all |

**Fallback is mandatory anyway** — resync semantics guarantee only "this subtree may have
arbitrarily changed" — so the architecture is: *scoped subtree re-read + reconciliation against the
previous VM tree*, with rename/old-path hints used to preserve identity across the reconcile.
That fallback is cheap at 5k prims (see §6).

**Identity scheme:** notice data **does** deliver rename old→new pairs for the edits Theatre's own
UI and in-process Python will make, but **not** for disk reloads, external-process edits, or
copy+delete reparents. Therefore: **synthetic stable IDs owned by the VM store**, with a
path→ID index remapped from rename hints and from reconcile-matching. Path-only identity with a
rename-remap is insufficient as the primary key. This is the one-way door; evidence in §5.

---

## 1. What UE's plumbing actually delivers

### 1.1 `FUsdListener` — the rich surface (UnrealUSDWrapper)

`Engine/Plugins/Runtime/USDCore/Source/UnrealUSDWrapper/Public/USDListener.h` /
`Private/USDListener.cpp`. This is far richer than older UE releases (comments in the header note
renames in 5.3 and 5.6 of the payload types — this surface has been evolving toward fidelity).

What it broadcasts (`USDListener.h:133-138`):

```cpp
DECLARE_TS_MULTICAST_DELEGATE_TwoParams(FOnObjectsChanged,
    const UsdUtils::FObjectChangesByPath& /* InfoChanges */,
    const UsdUtils::FObjectChangesByPath& /* ResyncChanges */);
```

`FObjectChangesByPath` maps object path (prim *or property* path) → array of
`FSdfChangeListEntry` (`USDListener.h:79-96`), each carrying:

- **`Flags`** — a 1:1 mirror of `pxr::SdfChangeList::Entry::_Flags` (`USDListener.h:25-56`,
  conversion at `USDListener.cpp:384-408`): `bDidRename`, `bDidAddInertPrim/NonInertPrim`,
  `bDidRemoveInertPrim/NonInertPrim`, `bDidChangePrimReferences/VariantSets/InheritPaths/
  Specializes`, `bDidChangeAttributeTimeSamples`, `bDidReorderChildren`, `bDidReloadContent`,
  property add/remove, relationship-target changes.
- **`OldPath`** — "Empty if Flags.bDidRename is not set" (`USDListener.h:83`), copied straight
  from `pxr::SdfChangeList::Entry::oldPath` (`USDListener.cpp:432`). **Rename old→new mapping is
  NOT lost at this surface.**
- **`FieldChanges`** — per changed field: token name + old `VtValue` + new `VtValue`
  (`USDListener.h:62-67`, `USDListener.cpp:362-369`). Synthetic `default`/`timeSamples` entries
  are fabricated for property add/remove/timeSample changes that carry no infoChanged
  (`USDListener.cpp:371-381`).
- **`SubLayerChanges`** — `(sublayerPath, Added|Removed|Offset)` pairs (`USDListener.cpp:424-430`).

### 1.2 What Epic's condensation LOSES (raw notice → `FUsdListener`)

`ConvertObjectsChangedNotice` (`USDListener.cpp:471-574`) reads **only**
`GetChangedInfoOnlyPaths()` and `GetResyncedPaths()` (`USDListener.cpp:477,500`). Lost:

1. **`GetPrimResyncType()` / namespace-edit classification** (see §2.2) — the *only* reliable
   reparent old→new association. Never queried outside debug logging.
2. **`GetResolvedAssetPathsResyncedPaths()`** — only touched under `ENABLE_NOTICE_LOGGING`
   (`USDListener.cpp:279-280`).
3. **`GetRenamedProperties()`** — never queried.
4. **Prototype paths** — changes inside instancing prototypes are filtered out
   (`USDListener.cpp:446-449`).

And it applies **policy** you inherit whether you like it or not:

- **Root reload collapse:** a `bDidReloadContent` on `/` throws away *all* info changes and
  replaces everything with a single root resync (`USDListener.cpp:479-498`); any targeted reload
  also dumps all info changes (`USDListener.cpp:552-571`) because edit-target attribution would be
  wrong.
- **Visibility upgrade:** an info change on an attribute named `visibility` is upgraded to a
  *resync* of that property path (`USDListener.cpp:524-537`) — Epic needs this for mesh-collapse
  asset regeneration; an outliner does not. (Side note: the inner loop at 529-536 tests
  `ObjectName == "visibility"` without using the loop variable — the upgrade fires once per entry
  that has any field change, based on path name only.)
- **Blocked notices are silently dropped** while `FScopedBlockNotices` is active
  (`USDListener.cpp:739-742`) — Epic uses blocking during its own write-back; a sync layer sharing
  the stage actor's listener instance inherits its blackout windows. (The stage actor's listener is
  reachable via `AUsdStageActor::GetUsdListener()`, `USDStageActor.h:373-374`.)

- **"Empty root resync" convention:** a resync entry with an empty change vector at `/` is how USD
  signals a layer was added/removed/resynced — Epic deliberately passes it through
  (`USDListener.cpp:455-456`). This is also how the previously verified (2026-04-24) finding
  manifests: `subLayerPaths` edits in the **root layer stack** arrive as a `/` resync with
  `SubLayerChanges` populated, while edits to layers composed *under a prim* arrive as resyncs at
  the minimal dependent prim path(s) (minimality contract: `notice.h:356-370`) — i.e. the
  "scoped resync" seen on `AUsdStageActor`.

### 1.3 `AUsdStageActor` — the poor surface (what Theatre uses)

`Engine/Plugins/Importers/USDImporter/Source/USDStage/Public/USDStageActor.h:187-188`:

```cpp
DECLARE_EVENT_TwoParams(AUsdStageActor, FOnPrimChanged, const FString&, bool);
FOnPrimChanged OnPrimChanged;   // path + bResync. Nothing else.
```

The actor subscribes its own `FUsdListener` (`USDStageActor.cpp:1062`), accumulates changes
(`USDStageActor.cpp:1348-1355`), defers processing to transaction end unless there is no open
transaction (`USDStageActor.cpp:1374-1377`), applies **more** info→resync upgrades (control-rig/
display-color/draw-mode/physics/audio attributes and any relationship-target change,
`USDStageActor.cpp:1461-1533`), then **amplifies** the change set with dependent prims — resynced
prims' children, "main prims", material users (`USDStageActor.cpp:1703-1761`) — and finally
broadcasts one `(path, bResync)` pair per affected prim (`USDStageActor.cpp:1938-1946`; the
lightweight `Opened`-state path broadcasts directly at `USDStageActor.cpp:1320-1340`, stripping
variant selections at 1326/1332).

**Everything diffable — flags, `OldPath`, field lists, values — is destroyed at this delegate.**
It also reorders (`TMap` iteration after sort) and coalesces, so it is not even a faithful event
*stream*; it is a dirty-set.

- `OnStageChanged` / `OnStageEditTargetChanged`: bare events (`USDStageActor.h:180-182`;
  edit-target broadcast wired at `USDStageActor.cpp:1069-1080` region).

### 1.4 Threading

- Raw pxr notices are **synchronous, delivered on the authoring thread** — documented in the
  bundled header for stage notices (`pxr/usd/usd/notice.h:44-50`: "sent … in the thread performing
  the authoring") and `StageEditTargetChanged` likewise (`notice.h:467-471`).
- `FUsdListener` does **no marshalling**: `HandleObjectsChangedNotice` converts and broadcasts on
  the calling thread (`USDListener.cpp:728-756`); the delegates are merely thread-safe multicast
  (`DECLARE_TS_MULTICAST_DELEGATE`, `USDListener.h:124-138`).
- `AUsdStageActor::OnUsdObjectsChanged` also runs on the notice thread. Payload/composition work
  runs on TBB workers, so notices can arrive off the game thread — Epic's own tree-view header says
  so verbatim: "can receive a USD notice at any point, from any thread"
  (`SUSDStageTreeView.h:112`).
- **Epic's single marshalling point is the widget queue:** the `OnPrimChanged` lambda appends
  `(path, bResync)` to `SUsdStageTreeView::PrimsToRefresh` under an `FRWLock RefreshStateLock`
  (`SUSDStage.cpp:511-521`; lock at `SUSDStageTreeView.h:122-126`), and a Slate **pre-tick**
  callback drains it on the game thread (`SUSDStage.cpp:383`, drain at `SUSDStage.cpp:3029-3148`:
  swap under lock, dedupe, `RefreshPrim` per entry, full `Refresh` if flagged).

### 1.5 How Epic's own editor consumes it — they don't diff either

`SUsdStageTreeView::RefreshPrim` (`SUSDStageTreeView.cpp:485-522`): find the view model by path,
`RefreshData(true)`; **any `bResync == true` sets `bNeedsFullUpdate = true`** (517-521) → full
tree rebuild (`Refresh`, 458-483: `RootItems.Empty()`, new pseudo-root VM) followed by
expansion-state restore *by path* on tick. `FUsdPrimViewModel::UpdateChildren`
(`USDStageEditorViewModels/Private/USDPrimViewModel.cpp:44-107`) reconciles children by
count-then-path scan and on any mismatch does `Children.Reset()` + rebuild — brand-new shared
pointers, no identity preservation. Epic's editor never uses the rename/flag data for its tree;
only `USDTransactor` (undo/multi-user) consumes it (§2.3).

Conclusion: Epic ships the data needed for diffing but their own UI doesn't exercise it. That is
consistent with the plan being *possible* but means there is **no engine-side reference
implementation of notice-driven tree diffing to crib from**.

---

## 2. What raw `pxr::UsdNotice::ObjectsChanged` carries (USD 26.03, bundled headers)

`Engine/Plugins/Runtime/USDCore/Source/ThirdParty/USD/include/pxr/usd/usd/notice.h`.

### 2.1 Resync vs info semantics

- **Resync** = "potentially structural changes that invalidate entire subtrees … if `/foo` is
  resynced, all subpaths may be arbitrarily changed. When a prim is resynced it might have been
  created or destroyed. We do *not* consider the parent resynced" (`notice.h:69-84`).
  `GetResyncedPaths()` is **minimal** w.r.t. ancestors/descendants and **subsumes all other
  paths** (`notice.h:356-370`). So: one resync path = re-read that subtree, siblings untouched.
- **Changed-info** = non-structural (attribute value, non-composition metadata); *not* minimal —
  `/foo` and `/foo/bar` can both appear (`notice.h:372-386`).
- **`GetChangedFields(path)`** — per-path changed field tokens (`notice.h:405-419`), with the
  explicit caveat that a changed field in a weaker layer does not imply the *composed* value
  changed (`notice.h:410-415`). The iterator also exposes per-path `GetChangedFields`
  (`notice.h:266-276`).
- Each `PathRange` iterator dereferences to `path → vector<const SdfChangeList::Entry*>`
  (`notice.h:161-162`), i.e. the raw Sdf change entries (flags, `oldPath`, infoChanged old/new
  pairs) are attached to every resynced/info path. This is what Epic converts 1:1 in
  `ConvertPathRange` (`USDListener.cpp:436-469`).

### 2.2 Rename / reparent enrichment — **this USD version HAS it**

`notice.h:113-158` defines `enum class PrimResyncType`: `RenameSource`, `RenameDestination`,
`ReparentSource`, `ReparentDestination`, `RenameAndReparentSource/Destination`, `Delete`,
`UnchangedPrimStack`, `Other`, `Invalid`; and `notice.h:428-450`:

```cpp
USD_API PrimResyncType GetPrimResyncType(const SdfPath &primPath,
                                         SdfPath *associatedPrimPath = nullptr) const;
```

Source paths report their destination and vice versa via `associatedPrimPath`. Plus
`GetRenamedProperties()` (`notice.h:452-458`). **Hard caveat, stated in the header itself:** this
classification exists "when prims are edited through the **UsdNamespaceEditor**"
(`notice.h:431-433`); the `Other` type explicitly means "we cannot determine the type and need to
treat it as a full resync" (`notice.h:145-150`). `pxr/usd/usd/namespaceEditor.h` is present in the
bundled build. Epic's wrapper never calls any of this (§1.2) — it is reachable **only from a raw
listener**.

### 2.3 Sdf-level rename: `didRename` + `oldPath` — proven end-to-end in-engine

`pxr/usd/sdf/changeList.h`: `Entry.oldPath` — "Empty if didRename is not set" (131-132), flag
`didRename` (154), mutators `DidChangePrimName(old,new)` (62) and `DidMovePrim(old,new)` (60).
Note the header's own philosophy comment: USD deliberately treats changes coarsely — "It is
simpler to treat all changes identically, and focus on making the common base case fast, rather
than have complicated differential update logic" (`changeList.h:89-98`). USD itself is telling you
diffing is a consumer-side reconstruction, not a producer-side guarantee.

**Proof renames survive to the UE surface:** Epic's `USDTransactor` records
`Flags.bDidRename` + `OldPath` from the exact same `FObjectChangesByPath` payload
(`USDTransactor.cpp:179-215`, log: "Recorded the rename of prim '%s' into '%s'" with
`OldPath → ObjectPath` — the entry is keyed at the **new** path with `OldPath` pointing at the old
one) and replays it both directions (`USDTransactor.cpp:303-378`), including the note that one
rename can produce **multiple rename entries in the same notice** when a prim has multiple specs
on one layer (`USDTransactor.cpp:367-372`). It also demonstrates old paths can arrive **with
variant selections embedded**, which must be stripped (`USDTransactor.cpp:350-353`).

**What produces `didRename` in practice:** Theatre/Epic UI renames go through
`UsdUtils::RenamePrim` (`USDCore/Source/USDUtilities/Private/USDConversionUtils.cpp:2789-2950`):
`SdfBatchNamespaceEdit` + `SdfNamespaceEdit::Rename` applied per **local-layer-stack** spec inside
one `SdfChangeBlock`, with an all-specs-or-refuse policy ("we will only rename if we can change
all specs, or else we'd split the prim", 2824-2892). So for in-process renames the notice stream
is coherent: resync entries at the new (and old) paths carrying `didRename` + `oldPath`.

**Where rename info does NOT exist:** (a) layer reloaded from disk after an external process
renamed a prim — arrives as `didReloadContent` → root resync, info changes dumped
(`USDListener.cpp:479-498, 552-571`); (b) a rename performed by editing only *some* of a
multi-layer prim's specs (the composed prim splits — old path may survive); (c) reparent done as
copy-spec + delete (no `didRename`; looks like `didAddNonInertPrim` at destination +
`didRemoveNonInertPrim` at source — **indistinguishable from remove+add** at the Sdf level).
`DidMovePrim` exists (`changeList.h:60`) but with headers-only on disk I cannot verify from source
which operations emit it; the reliable reparent classification is the `UsdNamespaceEditor` path
(§2.2). Treat non-namespace-editor reparents as remove+add unless a snapshot-based matcher says
otherwise.

### 2.4 Granularity of common operations

From the header contracts (`notice.h`, `changeList.h`) plus Epic's handling code; items marked *
are baseline USD knowledge consistent with, but not directly provable from, the on-disk headers:

| Operation | Notice shape |
|---|---|
| `DefinePrim` / `RemovePrim` | Resync at the prim path, entry flags `didAdd*/didRemove*Prim` (`changeList.h:58-59,169-173`) |
| Attribute value change | Info change at the **property path**, field `default` (fabricated entry when needed, `USDListener.cpp:371-381`) |
| Time samples | Info change, `didChangeAttributeTimeSamples`; USD does not say which samples — Epic re-reads the whole track (`USDTransactor.cpp:270-285` comment) |
| Non-composition metadata (kind, displayName, …) | Info change at the prim path with the field token in `infoChanged`* |
| Composition metadata (`active`, references, payload arcs, inherits, variant sets) | **Resync at the owning prim** with the matching `didChangePrim*` flag (`changeList.h:156-160`)* |
| Variant **selection** change | Resync at the prim; paths can carry `{set=sel}` selections — Epic strips them everywhere (`USDStageActor.cpp:1326,1332,1453`; `USDTransactor.cpp:350-353`) |
| Payload load/unload | Resync at the prim* (subtree appears/disappears — correct resync semantics) |
| Sublayer insert/remove on root layer stack | Root `/` resync, `SubLayerChanges` populated; possibly empty change vector (`USDListener.cpp:455-456`) |
| Sublayer insert/remove on a layer composed under a prim | Resync at the minimal dependent prim subtree(s) (`notice.h:356-370`) — matches the verified scoped-resync behavior on `AUsdStageActor` (2026-04-24 finding) |
| Layer reload / `Reload()` | `didReloadContent`; root reload → everything collapsed to `/` resync, info changes discarded (`USDListener.cpp:479-498,552-571`) |
| Rename via `UsdUtils::RenamePrim` / namespace edit | Resync entries with `didRename` + `oldPath` (§2.3) |
| Reparent via `UsdNamespaceEditor` | Resyncs at source and destination; classification only via `GetPrimResyncType` on the raw notice (§2.2) |
| Muting | Separate `LayerMutingChanged` notice (`notice.h:479-525`), followed by ObjectsChanged |

The feared "everything collapses to a resync at `/world`" scenario does **not** hold for normal
authoring: resyncs land at the minimal changed prim. The collapse-to-root cases are layer-level
events (reload, root-layer-stack sublayer edits, `muteness`*), where a full re-read is genuinely
required.

---

## 3. How Theatre consumes notices today

- **Surface: `AUsdStageActor` delegates only.** `STheatreOutliner::SetupStageActorDelegates`
  subscribes `OnPrimChanged` (TheatreOutliner.cpp:269-278), `OnStageChanged` (281-295),
  `OnActorDestroyed` (297-309). A repo-wide grep for `FUsdListener|TfNotice|GetUsdListener|
  ObjectsChanged` under `Theatre/Source` returns **zero hits** — no rich surface anywhere.
- **Marshalling:** identical to Epic's pattern but with `FCriticalSection` instead of `FRWLock`
  (deliberate — every access mutates; `TheatreUsdStageTreeView.h:119-122`). Delegate lambdas pin a
  weak tree-view pointer and append `(path, bResync)` to `PrimsToRefresh` under `RefreshStateLock`
  (TheatreOutliner.cpp:259-278 — the comment block documents the TBB-thread race this guards);
  `STheatreOutliner::OnSlateTick` (Slate pre-tick, registered TheatreOutliner.cpp:209) swaps the
  queue out under the lock (339-356), dedupes, calls `RefreshPrim` per prim (391), full
  `Refresh(GetCurrentStage())` when flagged (414-418).
- **Tree/VM behavior mirrors Epic:** `STheatreUsdStageTreeView::RefreshPrim` — any resync ⇒
  `bNeedsFullUpdate = true` ⇒ pseudo-root VM rebuilt from scratch
  (TheatreUsdStageTreeView.cpp:400-436, Refresh at 373-398); expansion state is re-applied by
  **path replay on tick** (`bNeedExpansionStateRefresh` + recursive `SetItemExpansion` over
  `ExpandedPrimPaths`, TheatreUsdStageTreeView.cpp:793-855).
- **View models** (`TheatreUsdOutlinerViewModels`, the RTTI module —
  `TheatreUsdOutlinerViewModels.Build.cs:9`): `FTheatreUsdPrimViewModel::UpdateChildren` does the
  same child-count + per-index path comparison and on any mismatch **destroys and rebuilds the
  whole child array** (`TheatreUsdPrimViewModel.cpp:75-98` — `Children.Empty()` / `Children.Reset()`
  then `FillChildren()`), so item identity never survives a structural change; `RowData`
  (name/type/payload/visibility snapshot) is not observable — no change events, the view re-reads
  it (`TheatreUsdPrimViewModel.h:18-51, 88`). Theatre's `FillChildren` additionally filters out
  ancestral-payload-only children via a per-child `UsdPrimCompositionQuery`
  (`TheatreUsdPrimViewModel.cpp:159-182`) — note this runs per child on every rebuild.
- **The documented re-entrancy** (TheatreOutliner.cpp:561-570): during
  `AUsdStageActor::LoadUsdStage`, its internal `FSlowTask.EnterProgressFrame` **pumps a full Slate
  tick** mid-load. That tick runs `STheatreOutliner::OnSlateTick` → tree refresh →
  `SetSelectedPrimPaths` → `OnPrimSelectionChanged` → `SelectGeneratedComponentsAndActors` →
  back **into the half-initialized stage actor** (`GetGeneratedComponent` with an incomplete
  InfoCache) → ensure. So: the stage actor's own slow-task UI re-enters the outliner, which calls
  back into the stage actor. Any new sync layer that drains on tick must be guarded against
  ticks pumped from inside engine loading code (drain-guard flag, or defer while the stage actor
  is mid-load).

---

## 4. Verdict detail — which surface, which diffs

### Recommended listening surface: **`FUsdListener` as primary, with a thin raw-pxr side-channel in the RTTI module only if/when reparent classification is needed.**

Reasoning:

1. `AUsdStageActor::OnPrimChanged` is disqualified: path+bool destroys all diff information
   (§1.3), plus it injects Epic's dependency amplification (main prims/material users) and
   transaction-deferred timing that an outliner doesn't want.
2. `FUsdListener` (own instance `Register()`ed on the same stage — `USDListener.h:105-116` — or
   the actor's via `GetUsdListener()`, `USDStageActor.h:373`) delivers everything needed for
   add/remove/rename/property diffs in UE types, with no pxr in the consuming module. Prefer **your
   own instance**: the actor's instance is `Block()`ed during its write-backs
   (`FScopedBlockNotices`) and you'd inherit those blackouts. Cost of an own instance: you receive
   notices the actor suppressed for itself — acceptable for a read-model.
   Caveats inherited from Epic's conversion, all tolerable: visibility info→resync upgrade,
   prototype filtering, root-reload collapse (§1.2).
3. A **raw `pxr::TfNotice` listener** is the only way to reach `GetPrimResyncType`/
   `GetRenamedProperties`/asset-path resyncs (§2.2). Theatre already has exactly one RTTI,
   pxr-including module (`TheatreUsdOutlinerViewModels`) where such a listener can live. But it
   drags allocator discipline (`FScopedUsdAllocs`), registration lifecycle, and version-fragile
   pxr API into Theatre-owned code. Since Theatre currently has **no reparent operation at all**
   (no `OnRenamePrim`/reparent in the tree view — rename is commented out "For later",
   `TheatreUsdStageTreeView.h:70-72`), defer the raw listener; design the event schema so a
   `Moved{old,new}` event can be added later without breaking consumers.

### Diff kinds — honest classification

**Directly derivable (FUsdListener):**
- *Property/metadata change*: per-property path + field + spec-level old/new values. Re-read the
  composed value on the prim rather than trusting `NewValue` (weaker-layer caveat,
  `notice.h:410-415`).
- *Add*: resync path + `bDidAddNonInertPrim`/`bDidAddInertPrim`.
- *Remove*: resync path + `bDidRemove*Prim`, confirmed by `GetPrimAtPath` returning invalid.
- *Rename (in-process)*: resync entries with `bDidRename` + `OldPath` (strip variant selections;
  dedupe multiple entries per prim, `USDTransactor.cpp:367-372`).
- *Child reorder*: `bDidReorderChildren` on the parent.

**Degrading to "resync at ancestor X" — re-read + reconcile required:**
- Variant selection switch, payload load/unload, reference/arc edits: resync at the owning prim.
  This is semantically honest — the subtree genuinely may be arbitrarily different. Not a diffing
  failure; scoped re-read is the correct algorithm.
- Layer reload / root-layer-stack sublayer edits / stage open: root resync. Full re-read.
- **Rename/reparent distinguishability inside a coarse resync:** *not recoverable from the notice*
  once the change arrives as a bare subtree/root resync. Recoverable only by reconciling against
  the previous VM tree (§6) — match by (parent, name, typeName) first, then by (typeName, order)
  for same-parent renames; a snapshot of the pre-change tree is exactly what the VM store already
  is. `UsdNamespaceEditor`-driven edits are the exception (classified precisely, raw surface only).

**Flat-out unavailable on any surface:**
- Old→new mapping across a disk reload or external-process edit. Reconciliation or acceptance of
  identity loss are the only options.

---

## 5. Implications for the stable-identity scheme (the one-way door)

**Evidence:** rename old→new pairs ARE delivered (`USDListener.h:83` contract;
`USDListener.cpp:432` population; `USDTransactor.cpp:208-215,333-375` real-world consumption) for
in-process spec-level renames, and `UsdUtils::RenamePrim`'s all-local-specs-or-refuse policy
(`USDConversionUtils.cpp:2824-2892`) keeps them coherent. They are NOT delivered for reloads
(`USDListener.cpp:479-498`), external edits, or copy+delete reparents (§2.3), and reparent
classification requires the raw surface + `UsdNamespaceEditor` authoring (§2.2).

**Decision this forces: synthetic IDs in the VM store, not path-as-identity.**

- Each VM node gets a synthetic stable ID (monotonic `uint64` is enough; no serialization need)
  minted at node creation and **never derived from the path**.
- The store maintains a `path → ID` index. Rename hints (`bDidRename` + `OldPath`) and — later —
  namespace-editor classifications remap index entries (and all descendant paths by prefix)
  *without touching IDs*: identity survives rename/reparent by construction.
- Where no hint exists (coarse resync), the reconciler (§6) matches old VM children to re-read
  prims and *reuses* IDs on match; unmatched = genuine add/remove. Worst case (external rename
  inside a reload) identity is lost for the affected subtree — which is also the honest answer,
  since not even USD knows it was the same prim.
- Selection/expansion state keyed by ID then survives everything the notice stream can express,
  and degrades exactly where the data genuinely doesn't exist — no worse than today's path-replay,
  strictly better everywhere else.

Path+rename-remap *without* synthetic IDs fails on: coarse resyncs (no rename record), duplicate
names after reconcile mis-match, and any future multi-select/undo interaction that outlives a
rebuild. Don't take that door.

---

## 6. Fallback design sketch — scoped re-read + reconcile

The resync contract (`notice.h:69-84`) makes this the *primary* structural-update path, not a
fallback of shame:

1. **Collect (any thread).** `FOnObjectsChanged` handler converts the two maps into a compact
   pending change-set: `{resyncRoots: minimal path set, infoChanges: path → field set,
   renameHints: old → new}`, appended under a lock. No USD reads here. (Threading facts: §1.4.)
2. **Drain (game thread, Slate pre-tick, one guard flag against re-entrant ticks —
   §3 re-entrancy).** Coalesce: drop resync roots covered by an ancestor root; drop info changes
   under any resync root (mirrors `notice.h:363-369` subsumption).
3. **Apply rename hints first** — pure index remap in the VM store, emits `Renamed`/`Moved`
   events, no stage reads.
4. **Per resync root: subtree re-read + keyed reconcile.**
   - Read current children (`GetFilteredChildren` with the same predicate + Theatre's ancestral
     payload filter — hoist the `UsdPrimCompositionQuery` filter so it isn't run per child per
     rebuild as today, `TheatreUsdPrimViewModel.cpp:159-182`).
   - Match old VM children to prims: pass 1 by name (rename-remapped), pass 2 by (typeName,
     ordinal) among unmatched, to catch same-parent renames without hints.
   - Emit `Added` / `Removed` / `Moved(order)` / recurse into matched children **only if the child
     was materialized** (keep the current lazy-children invariant,
     `TheatreUsdPrimViewModel.cpp:137-141`).
   - Refresh row data on matched nodes; emit `Changed(fields)` only on actual value deltas
     (compare against the `RowData` snapshot — it already exists for exactly this).
5. **Info changes:** map property path → owning prim VM, re-read the composed value(s) named in
   the field set, emit `Changed` on delta. Visibility inheritance: on a visibility change, refresh
   the subtree's *row data* only (Epic's listener already upgrades it to a resync path anyway;
   handle it as a row-data cascade, not a structural rebuild — cheaper than today's ancestor-walk
   in `TheatreUsdPrimViewModel.cpp:220-228`).

**Cost profile at ~5k prims** (Theatre stages: ~130 placed assets today, 5k prims is the padded
target):

- Typical agent op (`add_asset`, transform edit, camera add): resync/info at one slot prim →
  re-read of tens of prims, reconcile O(children) hash matching. Sub-millisecond order; bounded by
  USD reads, not the diff.
- Worst case (root resync — stage open, layer reload, root sublayer edit): full traversal. With
  lazy children only *expanded* rows materialize; a fully-expanded 5k-prim tree costs 5k
  `GetName/GetTypeName/HasAuthoredPayloads` reads + 5k hash matches — low single-digit ms in C++;
  the dominant costs to watch are `ComputeVisibility` (inherited walk — compute lazily per visible
  row or memoize per parent) and Theatre's per-child composition query (hoist, cache on the VM,
  invalidate on subtree resync). Either way it is strictly cheaper than today's behavior, which
  rebuilds the entire VM tree **and** re-runs those same queries on *every* resync.
- Notice-collection overhead is bounded by Epic's converter, which already walks every entry; the
  incremental cost of our collector is a map insert per path.

**What views get:** fine-grained observable events (`Added/Removed/Moved/Renamed/Changed`) in all
cases — the VM layer manufactures them from reconciliation when USD only said "resynced". The
event vocabulary is honest about provenance: a `Renamed` from a hint is certain; a `Renamed` from
ordinal matching should be distinguishable (flag) if any consumer cares (e.g. undo bookkeeping).

---

## Appendix — file:line index of load-bearing claims

| Claim | Citation |
|---|---|
| UE 5.8, USD 26.03 | `Launch/Resources/Version.h:58-59`; `USDCore/Source/ThirdParty/USD/include/pxr/pxr.h:13-16` |
| FUsdListener payload types (flags, OldPath, field old/new, sublayer) | `UnrealUSDWrapper/Public/USDListener.h:25-96` |
| Conversion preserves flags/oldPath/values | `UnrealUSDWrapper/Private/USDListener.cpp:352-434` |
| Only info+resync ranges converted; PrimResyncType / asset-path resyncs / renamed-properties dropped | `USDListener.cpp:471-501` (asset paths logged only: 279-280) |
| Root-reload collapse; info-change dump on reload | `USDListener.cpp:479-498, 552-571` |
| Visibility info→resync upgrade | `USDListener.cpp:524-537` |
| Prototype path filtering | `USDListener.cpp:446-449` |
| Empty root resync = layer add/remove signal | `USDListener.cpp:455-456` |
| Notices blocked ⇒ dropped | `USDListener.cpp:739-742` |
| No marshalling in listener; broadcast on notice thread | `USDListener.cpp:728-756` |
| Raw notices delivered on authoring thread | `pxr/usd/usd/notice.h:44-50` |
| "From any thread" + FRWLock queue + pre-tick drain (Epic) | `SUSDStageTreeView.h:112-126`; `SUSDStage.cpp:383, 511-521, 3029-3148` |
| OnPrimChanged = path + bResync only | `USDStageActor.h:187-188` |
| Actor accumulation, transaction deferral | `USDStageActor.cpp:1304-1379` |
| Actor info→resync upgrades; dependency amplification; final broadcast | `USDStageActor.cpp:1461-1533; 1703-1761; 1938-1946` |
| Epic tree: any resync ⇒ full rebuild | `SUSDStageTreeView.cpp:485-522 (517-521), 458-483` |
| Epic VM child reconcile destroys identity | `USDStageEditorViewModels/Private/USDPrimViewModel.cpp:44-107` |
| Resync/info semantics, minimality, subsumption | `pxr/usd/usd/notice.h:69-109, 356-386` |
| PrimResyncType, GetPrimResyncType, namespace-editor caveat, RenamedProperties | `pxr/usd/usd/notice.h:113-158, 428-458` |
| SdfChangeList flags, oldPath contract, coarse-change philosophy | `pxr/usd/sdf/changeList.h:58-80, 89-98, 131-183` |
| Rename entries consumed end-to-end (old→new proven) | `USDStage/Private/USDTransactor.cpp:179-215, 303-378` (multi-entry: 367-372; variant strip: 350-353) |
| RenamePrim = batch namespace edit, local layers, all-or-nothing | `USDCore/Source/USDUtilities/Private/USDConversionUtils.cpp:2789-2950` |
| Theatre listens on actor delegates only; lock+tick marshalling | `TheatreOutliner.cpp:254-311, 339-438`; `TheatreUsdStageTreeView.h:108-122` (grep: no FUsdListener/TfNotice in Theatre) |
| Theatre resync ⇒ full rebuild; expansion path-replay | `TheatreUsdStageTreeView.cpp:400-436, 793-855` |
| Theatre VM child-array destruction; payload filter cost | `TheatreUsdPrimViewModel.cpp:75-98, 159-182` |
| LoadUsdStage re-entrancy via SlowTask-pumped Slate tick | `TheatreOutliner.cpp:561-570` |
| RTTI module | `TheatreUsdOutlinerViewModels.Build.cs:9` |
