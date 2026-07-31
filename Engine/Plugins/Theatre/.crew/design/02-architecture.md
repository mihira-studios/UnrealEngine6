# Theatre Outliner MVVM — Architecture & ADRs

**Status:** Design for ratification. Phase-1 scope per the approved brief
(`C:\Users\mukundd.MVLLPT04\.claude\plans\take-a-look-at-happy-kite.md`).
**Inputs:** the brief; the de-risk verdict (`.crew/design/01-usd-notice-diff-derisk.md`, verified
against UE 5.8 / USD 26.03 source on disk); the current Theatre code (citations below are from
files read on 2026-07-21).
**Ratified, not re-litigated here:** STreeView as phase-1 view; custom plain-C++ observable VMs
(no UObject, no UMG MVVM plugin); mutation split-by-weight; two v1 adopters.

All paths in citations are relative to `C:\dev\UnrealEngine\Engine\Plugins\Theatre\Source\` unless
otherwise noted. Engine citations are relative to `C:\dev\UnrealEngine\Engine\`.

---

## Decisions requiring ratification

These are the calls the lead must sign off before implementation starts. R1–R3 and R8 are one-way
doors (every adopting panel bakes them in); R4–R7 are correctable later but expensive to churn.

| # | Decision | Door | Section |
|---|---|---|---|
| **R1** | **Observable contract shape**: one store-level, transaction-scoped **batch delegate** carrying ordered granular change records — not per-node/per-field delegates. Views bind once to the store; per-row data is pulled by ID. Includes the reentrancy semantics (`ensureMsgf` + defer, identical in all builds — ADR-03). **Ratify with eyes open: R1 *amends* ratified brief decision 2**, which promised "custom observable view models (typed change delegates)" *on the VMs* — the store-level batch delegate **replaces** per-VM typed delegates rather than merely detailing them (rationale in ADR-03's rejected alternatives). | One-way | ADR-03 |
| **R2** | **Identity**: synthetic monotonic `uint64` node IDs owned by the VM store, path→ID index, rename-hint remap + reconciler matching. Adopts the de-risk verdict (§5 there) unchanged. | One-way | ADR-04 |
| **R3** | **Second v1 consumer conflict.** The ratified adopter `STimelineSceneOutliner` renders **shots, not prims** — it has zero stage/prim reads (`TheatreTimeline/Private/Widgets/STimelineSceneOutliner.cpp:10-23` is a scroll box around one `SOutlinerShotsRow`; that row's data source is `UTheatreScene`, `STakeRow.h:107-134`). The brief's acceptance criterion "a prim change updates both" is **unsatisfiable** against it as it exists. Its sibling `STimelineOutliner` is the panel that actually hand-rolls stage sync (per-row `GetPrimAtPath` at `STimelineOutliner.cpp:273,137`, prim-liveness validation at `:340-359`, camera classification via `UTheatreStatics::IsCameraPrim` at `:348-356`, no notice subscription at all — stale rows until a manual rebuild). **Recommendation: second v1 adopter = `STimelineOutliner`.** The design below serves either answer (the timeline binding is flat-list-shaped in both cases), but the migration plan names the panel and QA targets it — pick one. | Ratify before step 7 | ADR-06 §C |
| **R4** | **Scale target**: smooth at **5,000 materialized rows**, with the specific budgets in ADR-08. The brief left this open; these numbers gate the reconciler design and phase-2 widget virtualization. | Ratify | ADR-08 |
| **R5** | **Structural ops are notice-confirmed, not optimistic** — `Request*` returns immediately, the tree updates only via the notice→reconcile path. Trades ~a frame of perceived latency for a single truth path. | One-way-ish (contract semantics) | ADR-07 |
| **R6** | **Module graph changes**: drop the vestigial `Theatre → TheatreUsdOutliner` dependency (`Theatre/Theatre.Build.cs:52`; zero source references in the module — repo grep), and **flip** `TheatreUsdOutlinerViewModels → TheatreUsdOutliner` to `TheatreUsdOutliner → TheatreUsdOutlinerViewModels` (view depends on VM, the correct MVVM direction). | Structural, cheap now, expensive later | ADR-01 |
| **R7** | **Shared prim-selection channel lives in the store** (provenance-tagged), replacing the `bUpdatingViewportSelection`/`bUpdatingPrimSelection` guard pair (`TheatreEditor/Private/TheatreOutliner.cpp:147-148,444,552`). Includes store-side selection auto-prune with `StorePrune` provenance — ADR-06 §D. | Behavioral | ADR-06 §D |
| **R8** | **StoreReset / identity semantics**: same-stage whole-tree resets (layer reload, root resync, root-layer-stack sublayer edit) run the reconciler against the old tree — **matched IDs, and the ID-keyed expansion/selection on them, survive**. `StageEpoch` means **stage identity**, not ID namespace: it bumps only on attach/detach/stage-swap, where the old tree is discarded without matching and prior IDs permanently stop resolving. | One-way | ADR-04 |

> **Ratification record — 2026-07-21, lead (mukundd):** R1–R8 all ratified as recommended.
> **R3 ruled: the second v1 adopter is `STimelineOutliner`**, substituting the brief's
> `STimelineSceneOutliner` for cause (zero stage/prim reads — the acceptance criterion was
> unsatisfiable against it). Migration step 7 and its QA targets bind to `STimelineOutliner`.
> Implementation is unblocked; these decisions are settled and not to be re-litigated by
> implementing agents.

---

## ADR-01 — Module layout

### Decision

`TheatreUsdOutlinerViewModels` **keeps its name and becomes the real VM module** — the single
owner of USD notice subscription, sync/reconcile logic, and the observable store. It is the only
module that keeps `bUseRTTI = true`.

```
Theatre (core; dispatch via UTheatreStatics)
   ▲
   │
TheatreUsdOutlinerViewModels        ← VM store + sync layer. bUseRTTI = true. pxr in Private/ only.
   ▲            Public deps: Core.  Private deps: Theatre, UnrealUSDWrapper, USDStage,
   │                                USDUtilities, USDClasses, Engine, CoreUObject.
TheatreUsdOutliner                  ← view-support: STreeView binder + row/column helpers. NO RTTI.
   ▲    ▲
   │    │
TheatreEditor   TheatreTimeline     ← panels. Zero locks, zero notice handlers, zero pxr.
```

- **Public/** (pxr-free, compiles with `Core` alone): `TheatreVmTypes.h` (IDs, change records,
  batch, field flags), `TheatreUsdStageVm.h` (store), `TheatreVmBinding.h` (consumer handle).
  No `UsdWrappers/` types on the public surface either — paths are `FString`, so consumers don't
  even need `UnrealUSDWrapper`.
- **Private/**: `TheatreUsdStageSync.{h,cpp}` (FUsdListener wiring, any-thread collector,
  game-thread drain, attach state machine), `TheatreVmReconciler.{h,cpp}` (pure logic against an
  injected `ITheatreVmPrimSource`), `TheatreUsdPrimSource.cpp` (the real pxr-backed source:
  filtered-children enumeration, the ancestral-payload composition-query filter hoisted from
  `TheatreUsdOutlinerViewModels/Private/TheatreUsdPrimViewModel.cpp:159-182`, `ComputeVisibility`),
  `TheatreVmStructuralOps.cpp` (dispatch routing), `Tests/` (automation tests over the reconciler
  with a synthetic prim source).
- `FTheatreUsdPrimViewModel` / `FTheatreUsdPrimModel` (`TheatreUsdPrimViewModel.h:18-89`) are
  **deleted** at the end of migration. Their `ITheatreUsdTreeViewItem` inheritance
  (`TheatreUsdPrimViewModel.h:56`) is the only reason for today's `ViewModels → TheatreUsdOutliner`
  edge (`TheatreUsdOutlinerViewModels.Build.cs:36`). To flip that edge without an **undeclared UBT
  cycle mid-migration**, the tag interface — an empty, Core-only class
  (`TheatreUsdOutliner/Public/Widgets/TheatreUsdTreeViewItem.h:11-15`) — relocates into this
  module's `Public/` at migration **step 1** (transitional home; returns to `TheatreUsdOutliner`
  or dies at step 8). The whole R6 dependency flip therefore lands at step 1, keeping the module
  graph acyclic at every migration step (plan, step 1 — including the rejected
  `CircularlyReferencedDependentModules` fallback).
- `TheatreUsdOutliner` gains the phase-1 **tree binder** (ADR-06 §B) and drops to a pure
  view-support role; it loses nothing it currently uses (`STheatreUsdOutlinerTreeView` /
  `STheatreUsdTreeRow` templates stay, `TheatreUsdOutlinerTreeView.h:35-183`).

### Where RTTI lives, and why

`bUseRTTI` stays **only** on `TheatreUsdOutlinerViewModels` (`TheatreUsdOutlinerViewModels.Build.cs:9`).
The honest rationale (to be written into CLAUDE.md, replacing the wrong "required for the MVVM
framework" claim): **raw `pxr::` types require RTTI**, and this module's private sync `.cpp`s use
them for reads that have no UE-wrapper equivalent — notably the per-child
`pxr::UsdPrimCompositionQuery` ancestral-payload filter (`TheatreUsdPrimViewModel.cpp:168-181`) and
`pxr::UsdGeomImageable::ComputeVisibility` (`TheatreUsdPrimViewModel.cpp:212-214`). Note that
consuming `FUsdListener` itself needs **neither pxr nor RTTI** — its header is pimpl'd and built
entirely from UE types (`Engine/Plugins/Runtime/USDCore/Source/UnrealUSDWrapper/Public/USDListener.h:5-14,140-141`,
verified this design cycle). RTTI is confined by the stage-*read* code, not the notice code.

### Rejected alternatives

- **Separate `TheatreUsdVmSync` module for the notice/RTTI layer.** Buys nothing: RTTI is
  per-module and public headers are already pxr-free, so the containment boundary already exists
  at the Public/Private line. A second module adds Build.cs surface, an interface layer between
  reconciler and store, and another `.uplugin` entry, for zero additional testability (the
  reconciler is already injectable).
- **Sync layer in `TheatreEditor`** (where today's marshalling lives, `TheatreOutliner.cpp:254-311,339-438`).
  Would force `TheatreTimeline` to depend on `TheatreEditor` (currently the reverse,
  `TheatreEditor.Build.cs:56`) — inverted and cyclic. Disqualified.
- **Renaming the module** (`TheatreUsdViewModels`) now that it serves non-outliner panels.
  Rejected for phase 1: module renames touch `.uplugin`, every Build.cs, every include, and the
  `THEATREUSDOUTLINERVIEWMODELS_API` macro mid-migration, for cosmetic gain. Recorded as optional
  post-phase-1 cleanup.
- **VM module with zero `Theatre` dependency, dispatch injected by panels.** Considered because
  `Theatre → TheatreUsdOutliner` (`Theatre.Build.cs:52`) would have made `ViewModels → Theatre`
  cyclic once the view dep flips. But that edge is **vestigial** — no file in `Theatre/` references
  any `TheatreUsdOutliner` symbol (grep, 2026-07-21) — so we remove it (R6) and take the direct,
  simpler dependency. If an undocumented reason for that edge surfaces, the fallback is an injected
  `ITheatreVmStructuralExecutor` set by `TheatreEditor` at module startup; the store API is
  written so this swap wouldn't change the public contract.

---

## ADR-02 — Listening surface and sync-layer placement

### Decision

Adopt the de-risk verdict (§4 there) without modification:

1. **Primary surface: our own `FUsdListener` instance**, `Register()`ed against the stage actor's
   current stage (`USDListener.h:116`), living in `TheatreUsdStageSync.cpp`. Not the actor's
   instance (`AUsdStageActor::GetUsdListener()`) — the actor `Block()`s its own listener during
   write-backs and we'd inherit its blackout windows (`USDListener.cpp:739-742` finding). A side
   effect we *want*: viewport-driven component→USD write-backs that the actor suppresses for
   itself still reach the outliner.
2. **`AUsdStageActor` delegates are kept only for lifecycle**: `OnActorLoaded` (static),
   `OnStageChanged`, `OnActorDestroyed` — the events Theatre already uses for attach/detach
   (`TheatreOutliner.cpp:139,281-309`). `OnPrimChanged` is dropped entirely; it destroys all diff
   information (path + bool, `USDStageActor.h:187-188`) and injects Epic's dependency
   amplification and transaction-deferred timing.
3. **No raw `pxr::TfNotice` listener in phase 1.** The only thing it buys is
   `GetPrimResyncType()` reparent classification, which requires `UsdNamespaceEditor`-authored
   edits anyway (de-risk §2.2) and Theatre has no reparent operation yet
   (`TheatreUsdStageTreeView.h:70-72` — rename/reparent are commented out). The event vocabulary
   reserves `NodeMoved` (ADR-03) so the raw side-channel can be added later inside this same
   module without touching the contract.

### Sanity check performed on the claim this design leans on hardest

The de-risk doc's viability verdict rests on `FUsdListener` delivering flags + `OldPath` +
field-level changes. Re-verified from `USDListener.h` this cycle: `FPrimChangeFlags` (`:24-56`),
`FSdfChangeListEntry::OldPath` "Empty if Flags.bDidRename is not set" (`:79-86`), per-field
old/new `UE::FVtValue` (`:62-67`), and the `FOnObjectsChanged(InfoChanges, ResyncChanges)`
delegate (`:133-138`). Holds. Also re-verified the header is consumable without pxr/RTTI (see
ADR-01).

### Rejected alternative

- **Raw pxr listener as primary** (richest data). Drags `FScopedUsdAllocs` discipline,
  registration lifecycle, and version-fragile pxr API into the hot path for data phase 1 doesn't
  use. Deferred, not refused — the contract is future-proofed for it.

---

## ADR-03 — Observable contract (the one-way door)

### Decision: store-level transaction batches with granular records

One multicast delegate on the store, broadcast on the **game thread only**, carrying an ordered
batch of typed change records. No per-node delegates, no per-field delegates.

**Why batch-scoped (rationale for R1).** Coarse resyncs are the *normal* structural path — the
resync contract is "this subtree may have arbitrarily changed" (`pxr/usd/usd/notice.h:69-84`), and
the reconciler manufactures N granular records from one re-read. If each record were its own
delegate broadcast, a 200-child reconcile would drive 200 view relayouts and 200 virtual
dispatches per subscriber; STreeView needs exactly one `RequestTreeRefresh` per settled state.
Per-node subscription is also a lifetime trap: 5k nodes × M views of delegate handles that must be
torn down when the reconciler deletes a subtree. The batch boundary *is* the transaction boundary
the brief's threading goal implies: one drain → one consistent store state → one broadcast.

### Types (headers-level; all in `TheatreVmTypes.h`, pxr-free)

```cpp
namespace TheatreVm
{
	/** Never derived from the path; never reused within a store's lifetime. 0 = invalid. */
	using FNodeId = uint64;
	inline constexpr FNodeId InvalidNodeId = 0;

	enum class ENodeField : uint16
	{
		None            = 0,
		Name            = 1 << 0,
		TypeName        = 1 << 1,
		HasPayload      = 1 << 2,
		PayloadLoaded   = 1 << 3,
		ComputedVisible = 1 << 4,   // resolved (inherited) visibility — what the eye icon shows
		IsCamera        = 1 << 5,
		IsXformable     = 1 << 6,   // prim.IsA("Xformable") — abstract base schema, so TypeName
		                            // cannot answer it; drives the category-folder count badge
		All             = 0xFFFF
	};
	ENUM_CLASS_FLAGS(ENodeField)

	/** Immutable per-broadcast row snapshot. Views read this; they never touch USD. */
	struct FNodeSnapshot
	{
		FNodeId  Id = InvalidNodeId;
		FNodeId  Parent = InvalidNodeId;      // InvalidNodeId on the pseudo-root
		FString  Path;                        // current full prim path
		FName    Name;
		FName    TypeName;
		bool     bHasAuthoredPayloads = false;
		bool     bPayloadLoaded = false;
		bool     bComputedVisible = true;
		bool     bHasVisibilityAttr = false;  // UsdGeomImageable-derived
		bool     bIsCamera = false;           // prim.IsA("Camera") — timeline consumer need
		bool     bIsXformable = false;        // prim.IsA("Xformable") — outliner count-badge need
		bool     bIsPseudoRoot = false;
	};

	enum class EChangeType : uint8
	{
		NodeAdded,          // Node, NewParent, IndexInParent
		NodeRemoved,        // Node (= subtree root; descendants implied, no records for them)
		NodeMoved,          // Node, OldParent, NewParent, IndexInParent, OldPath, NewPath —
		                    //   cross-parent move. Emitted today for hint-driven cases (a
		                    //   bDidRename/DidMovePrim entry whose OldPath parent != new parent);
		                    //   raw-listener reparent classification lands here later. Root-only.
		NodeRenamed,        // Node, OldPath, NewPath — parent unchanged, strictly. Root-only;
		                    //   descendant paths implied (rename/move semantics below).
		FieldsChanged,      // Node, Fields
		ChildrenReordered,  // Node = parent whose child order changed
		StoreReset          // whole tree re-read and RECONCILED (stage open/close/swap, layer
		                    //   reload, root resync) — matched IDs survive; ADR-04
	};

	struct FChange
	{
		EChangeType Type = EChangeType::StoreReset;
		FNodeId     Node = InvalidNodeId;
		FNodeId     OldParent = InvalidNodeId;
		FNodeId     NewParent = InvalidNodeId;
		int32       IndexInParent = INDEX_NONE;
		FString     OldPath;               // NodeRenamed / NodeMoved only — positional (see below)
		FString     NewPath;               // NodeRenamed / NodeMoved only — positional (see below)
		ENodeField  Fields = ENodeField::None;
		/** true when identity came from a bDidRename hint; false when the reconciler matched
		    by (name)/(type,ordinal). Consumers that care about certainty (undo bookkeeping,
		    phase-2 row animation) may treat uncertain moves as remove+add. */
		bool        bIdentityCertain = true;
	};

	struct FBatch
	{
		uint64          StageEpoch = 0;   // stage identity — bumps only on attach/detach/stage
		                                  // swap, NOT on same-stage StoreReset (ADR-04). Sole
		                                  // legal consumer use: assert it equals GetStageEpoch().
		TArray<FChange> Changes;
	};

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnVmBatch, const FBatch&);
}
```

> **Supersedes the de-risk sketch:** this vocabulary replaces 01 §6's event sketch — its
> `Moved(order)` is split into `ChildrenReordered` (sibling order) and `NodeMoved` (cross-parent).
> 01 is evidence for viability, not contract; where the two differ, this ADR governs.

### Contract rules (normative — every adopting panel bakes these in)

**Delegate & subscription lifetime.**
- Subscription is via the standard UE multicast API: `FDelegateHandle Add(TDelegate...)`, plus
  `AddSP` for widget subscribers (weak-bound, auto-safe on widget death — same idiom the codebase
  already uses, `TheatreOutliner.cpp:139-140`). Explicit `Remove(Handle)` supported. A destroyed
  SP subscriber is skipped by the delegate machinery; no store-side bookkeeping needed.
- Bindings created through `FTheatreVmBinding` (ADR-06) unsubscribe in their destructor — RAII is
  the recommended path; raw handles are the escape hatch.
- **VM item death:** nodes are not subscription targets (deliberately — see rationale above), so
  there is nothing to unsubscribe when a node dies. A `FNodeId` held by a view simply stops
  resolving: `FindNode(Id)` returns `nullptr` after the batch that removed it completes.

**State visibility during broadcast.**
- The store is fully updated **before** the batch is broadcast: `FindNode`/`GetChildren`/
  `ResolveByPath` observe post-batch state from inside a callback.
- Exception for teardown ergonomics: snapshots of nodes removed *by this batch* remain queryable
  via `FindRemovedNode(Id)` for the duration of the broadcast only (views need name/parent to
  animate/cleanup), then are freed.
- **`StoreReset` is excluded from that exception:** a reset batch carries no per-node removal
  records and the old tree is discarded wholesale — during a `StoreReset` broadcast,
  `FindRemovedNode` returns `nullptr` for every ID. Consumers rebuild from `GetRoot()`; IDs that
  survived the reset reconcile (ADR-04) still resolve via `FindNode`.
- **Stale/invalid IDs read as empty, never assert:** `FindNode`/`FindRemovedNode` → `nullptr`,
  `GetChildren` → empty array, `ResolveByPath` → `InvalidNodeId`. A stale ID is a normal transient
  for a batch consumer; a `check()` here would turn every remove race into a crash.
- **Epoch assert semantics:** the only legal consumer use of the epoch is asserting
  `Batch.StageEpoch == Store->GetStageEpoch()` while applying a batch. Since broadcasts are
  synchronous and game-thread-only, a mismatch can only mean a *stored/replayed* batch from before
  a stage swap — a consumer bug; `ensure` and drop the batch. The epoch does **not** invalidate
  IDs (B1 ruling, ADR-04): IDs die by failing to resolve, not by epoch arithmetic.

**Ordering guarantees within a batch.**
1. `StoreReset`, if present, is the **only** record in its batch.
2. Otherwise: `NodeRenamed`/`NodeMoved` first (pure identity remaps), then `NodeRemoved`, then
   `NodeAdded`, then `ChildrenReordered`, then `FieldsChanged`.
3. `NodeAdded` records are **parent-before-child** (top-down). A collapsed/unmaterialized added
   subtree yields one record for its root only; deeper records appear later, in the batch that
   materializes them (lazy-children invariant preserved from
   `TheatreUsdPrimViewModel.cpp:137-141`).
4. `NodeRemoved` is **minimal**: one record per removed subtree root, no records for descendants
   (mirrors USD's resync-path minimality, `notice.h:356-370`). Consumers own walking their local
   copy.
5. At most one `FieldsChanged` per node per batch (fields OR-ed).
6. A node never appears as both `NodeRemoved` and `NodeAdded` in the same batch (that pair is,
   by definition, a failed identity match and gets two distinct IDs).

**Rename/move record semantics (M3 ruling: root-only records).**
- `NodeRenamed`/`NodeMoved` are **minimal**: one record per renamed/moved subtree root; no records
  are emitted for descendants (mirrors rule 4 and USD's resync minimality, `notice.h:356-370`).
- **Prefix implication (the rule consumers apply):** a `NodeRenamed`/`NodeMoved` on node R implies
  every descendant's `Path` changed by the `OldPath → NewPath` prefix substitution — and nothing
  else about the descendants changed. No `FieldsChanged` accompanies a pure rename: the record
  itself implies the root's `Name` (and the subtree's `Path`s) changed.
- Consumers holding IDs never need the prefix math: the store rewrites `FNodeSnapshot::Path` for
  the **entire affected subtree before broadcasting**, so re-reading a held ID's snapshot always
  yields the current path/name.
- **Ambiguity-free per-record paths when ancestor + descendant renames share a batch:** records
  are ordered (rule 2), and each record's `OldPath`/`NewPath` are correct *at its position* —
  `OldPath` assumes all earlier records in the batch have been applied; `NewPath` is the path
  immediately after this record. A later record may move the node again; final truth is always the
  snapshot, positional paths exist for consumers that mirror paths (e.g. external `ShotPrims`
  lists, ADR-06 §C).
- **Cross-parent (M2 ruling):** a `bDidRename` + `OldPath` hint whose old parent differs from the
  new path's parent is emitted as `NodeMoved` — un-reserving it for hint-driven cases.
  `DidMovePrim`-authored entries (`changeList.h:60`; emitters unverifiable from the headers-only
  build, de-risk §2.3) surface through the same `OldPath` field and drain through the same branch.
  `NodeRenamed` is strictly parent-unchanged.

**Reentrancy rules (M1 ruling: one semantics, every build).**
- The module is editor-only, so a dev/shipping split is incoherent (the shipping path would exist
  in no real build). One rule everywhere: callbacks **must not mutate the VM** (session ops,
  structural requests, selection, expansion/materialization). The store sets `bBroadcasting`
  during dispatch; a mutating entry point hit during a broadcast fires **`ensureMsgf` and defers**
  — in all builds. Mutation-during-broadcast remains a contract violation (the ensure makes it
  visible); the defer makes it survivable.
- **Deferred mutations apply in FIFO order** when the current broadcast returns; their effects
  coalesce into **one follow-up batch** (plus at most one follow-up `OnSelectionChanged`, ADR-06
  §D). Deferred structural `Request*` calls simply fire their dispatch at that point — their
  confirmation arrives via the normal notice path (ADR-07), never in the follow-up batch. Batches
  never nest.
- A follow-up batch's subscribers may themselves defer further mutations. **Cascade bound: 4
  follow-up batches per drain.** Hitting the bound fires `ensureMsgf` (detectably fatal in dev)
  and spills the remaining queue to the **next pre-tick drain** — no mutation is ever dropped. A
  genuine subscriber-reaction loop therefore cannot recurse unboundedly: it degrades to one
  ensure + one batch per frame, which is unmissable, not silent. Echo suppression (ADR-07
  delta-compare) quenches the common write-what's-already-there loops before they cascade at all.
- Reading is unrestricted during callbacks.
- Binding destruction during a broadcast is the one sanctioned teardown path — see ADR-06 §B.

**Thread confinement.**
- Every public store API is game-thread-only (`check(IsInGameThread())`). There is no
  thread-safe surface for panels *by design* — panels never see the notice threads (brief goal 3).

### Rejected alternatives

- **Per-node observable objects with typed delegates** (`FVmNode::OnNameChanged` etc.) — the
  classic MVVM shape. Rejected: N-relayout problem under reconciled batches, subscription-lifetime
  churn on subtree rebuilds, and 5k × delegate storage. The batch contract still delivers typed,
  per-item granularity — just aggregated.
- **Dirty-flag + poll on tick** (what today's `TAttribute`-style reads amount to,
  `TheatreUsdStageTreeView.cpp:88` binding `RowData` getters). Rejected: it is precisely the
  non-notifying model the brief calls out; makes phase-2 row animation (moved ≠ removed+added)
  impossible.
- **Immutable tree snapshots + structural diff handed to views** (React-style). Elegant, but the
  view then re-derives what the reconciler already knew (it *had* the add/remove/rename facts and
  threw them away). More allocation, less information. Rejected.

### Amendment — `bIsXformable` (2026-07-28, PR #89 merge)

**What was added.** One bool on `FNodeSnapshot` (`bIsXformable`, immediately after `bIsCamera`),
the mirroring field on the sync layer's `ITheatreVmPrimSource::FPrimRead`, and one enumerator
`ENodeField::IsXformable = 1 << 6`. `All` stays `0xFFFF` and the underlying type stays `uint16`
(the `static_assert` in `Private/Tests/TheatreVmPublicHeadersCompileTest.cpp` guards both).

**Why.** The outliner renders a child-count badge on the six category folders of the standard
stage hierarchy (`/world/{scope}/{chr,prp,fol,env,cameras,lightrig}/`), counting immediate
children where `prim.IsA("Xformable")` — one per placed asset. `UsdGeomXformable` is an
**abstract base schema**, so the concrete `FNodeSnapshot::TypeName` token cannot answer it: a
`Mesh`, an `Xform`, a `SkelRoot` and a `DistantLight` are all Xformable, while a `Scope` — which
is what the category folders themselves are — is not. Only a schema-ancestry query
(`UsdPrim::IsA<pxr::UsdGeomXformable>()`, in the pxr sync layer) can answer it, hence a dedicated
bool. The alternative the migration shipped in the interim — an unfiltered immediate-child count
with a hand-maintained allow-list of Xformable-derived type names as the rejected option —
is recorded in `STheatreOutliner::ComputePrimCount` as a KNOWN BEHAVIOR GAP; this amendment
closes it. **The snapshot stores the bool, not the count:** the count is derived state and rots
on every add/remove.

**The `ENodeField` bit decision.** The bit **WAS** added, for exact symmetry with the
already-ratified `bIsCamera` treatment. Both are type-derived bools on the snapshot, and
`bIsCamera` already carries a defensive bit whose comment reads "type-stable identity makes a
camera flip near-impossible". Creating a second, contradictory precedent inside the same struct
— a type-derived bool with no bit — was judged worse than one bit that never fires in practice:
`uint16` has 10 spare bits, so the cost is zero, and the alternative pattern (`bHasVisibilityAttr`,
which `DeltaCompareFields` refreshes on the snapshot with the comment "no `ENodeField` maps to
imageable-ness") is already a latent gap in this codebase — a field that is refreshed but never
signalled, so a consumer caching it has no event to invalidate on. That is not a model to copy.

**Rejected alternatives.**

- **Declare it immutable-per-node-id, with no bit and no delta-compare.** Defensible under
  today's ADR-04 matching rule, but it would go *silently* stale the day that rule is relaxed —
  the same failure mode as `bHasVisibilityAttr`, and undetectable from the consumer side.
  Rejected.
- **Reuse the existing `ENodeField::TypeName` bit.** Semantically defensible, since
  `bIsXformable` is a pure function of `TypeName`. Rejected as surprising to consumers (a
  `TypeName` bit that fires while `TypeName` itself is unchanged) and inconsistent with
  `bIsCamera`, which does not reuse it either.

**Normative consequence for consumers.** `bIsXformable` is **immutable for the lifetime of a
node ID** under the current ADR-04 matching rule: pass 1 and pass 2 both match on
`(parent, name, type)`, so a type change fails identity matching and produces `NodeRemoved` +
`NodeAdded` with a fresh ID rather than a `FieldsChanged`. `ENodeField::IsXformable` is therefore
**defensive** — consumers should read the field off the snapshot and must not expect the bit to
fire in practice. (Exception, unchanged from `bIsCamera`: the pseudo-root is exempt from
`ReconcileSubtree`'s retype-in-place remove/add, so it is the one node where a type change would
reach `DeltaCompareFields`. Theatre never retypes `/`.)

---

## ADR-04 — Stable identity

### Decision: adopt the de-risk verdict (synthetic IDs); no overturn

The de-risk doc's §5 evidence chain was re-checked at its two load-bearing points
(`USDListener.h:83` OldPath contract; `USDTransactor.cpp` consuming rename entries end-to-end per
its citations) and the conclusion **holds after scrutiny**: rename hints exist for in-process
edits, do not exist across reloads/external edits/copy+delete reparents, therefore path-keyed
identity with a rename remap cannot be the primary key. Synthetic IDs it is.

**Specification:**

- **Type:** `uint64`, monotonic counter per store, starting at 1. Never recycled, never persisted
  (no serialization requirement; expansion/selection state lives in memory keyed by ID and is
  intentionally lost on editor restart — same as today).
- **Allocation:** minted by the reconciler at node creation — the *only* place IDs are born.
- **Index:** `TMap<FString, FNodeId> PathToId` (case-sensitive, matching USD path semantics —
  note today's code compares selected paths case-insensitively, `TheatreOutliner.cpp:403`, which
  is wrong for USD and dies with path-keying).
- **Rename hints:** on `bDidRename` + `OldPath` entries (variant selections stripped, multiple
  entries per prim deduped — `USDTransactor.cpp:350-353,367-372` findings), the drain remaps
  `PathToId` for the renamed path **and all descendant paths by prefix** before any re-read. IDs
  untouched; `bIdentityCertain = true`. The record type branches on the parent (M2 ruling): old
  parent == new parent ⇒ `NodeRenamed`; old parent != new parent ⇒ `NodeMoved` with
  `OldParent`/`NewParent` filled. A hint can legally carry a changed parent, and
  `DidMovePrim`-authored entries (`changeList.h:60`, emitters unverifiable from the headers-only
  build) surface through the same `OldPath` field and drain through the same branch — the remap
  procedure is identical either way; only the emitted record type differs.
- **Reconciliation (coarse resync, no hints):** per resync root, re-read children and match old
  VM children to prims: pass 1 by name (post-remap), pass 2 by (TypeName, ordinal) among the
  unmatched — catches same-parent renames without hints, emits `NodeRenamed` with
  `bIdentityCertain = false`. Matched ⇒ ID preserved, recurse if materialized. Unmatched old ⇒
  `NodeRemoved`; unmatched new ⇒ `NodeAdded` with a fresh ID.
- **Honest failure cases (accepted, documented):**
  - *Copy-spec + delete reparent:* indistinguishable from remove+add at the Sdf level (de-risk
    §2.3). ID is lost; consumer sees `NodeRemoved` + `NodeAdded`. Expansion/selection for that
    subtree is lost — matching today's behavior, so no regression.
  - *External file reload / disk edit:* arrives as root `didReloadContent` collapse
    (`USDListener.cpp:479-498`); pass-2 matching still preserves IDs for nodes whose
    (parent, name, type) survived, loses the rest. Not even USD knows those were "the same" prims.
  - *Multi-layer partial rename* (prim splits): treated as whatever the notice stream says —
    typically add at the new path with the old surviving; two IDs, correct by construction.

### StoreReset and ID survival (B1 ruling — one semantics, every section)

`StoreReset` does **not** mint a fresh ID namespace on same-stage events. The two concepts are
separated:

- **Same-stage reset** (layer reload, root resync, root-layer-stack sublayer edit — the
  `bStageLevelReset` paths in ADR-05): the drain rebuilds **top-down from the pseudo-root through
  the same two-pass reconciler above, matched against the previously materialized tree**. Matched
  nodes keep their IDs; the batch still contains exactly one `StoreReset` record (the vocabulary
  deliberately does not enumerate the churn — consumers rebuild structure wholesale), but
  ID-keyed expansion/selection survive on every matched node. This is what makes ADR-04's
  external-reload bullet above true, preserves the de-risk §5 "strictly better everywhere else"
  claim, and avoids regressing today's `ExpandedPrimPaths` path-replay on every layer reload.
- **Stage-identity change** (store attaches a different stage, or detaches — `OnStageChanged` to
  a new stage object, actor destroyed): `StageEpoch++`, the old tree is discarded **without**
  matching (reconciling prims across two distinct stages is semantically meaningless), and all
  prior IDs permanently stop resolving. IDs are never reused regardless (store-lifetime monotonic
  counter). **`StageEpoch` therefore means stage identity, not ID namespace**; consumer assert
  semantics are in ADR-03.
- *Accepted divergence (recorded):* view state does not survive closing and re-opening a stage
  (epoch bump), whereas today's path-replay could coincidentally restore it for a same-file
  reopen. Carrying view state across distinct stage objects by path coincidence is a non-goal.
- **Cost bound at the R4 target:** the reset reconcile *is* ADR-08's "root resync, fully-expanded
  5k tree" row — ≤ 50 ms total. Matching adds O(N) name/(TypeName, ordinal) `TMap` probes over
  ≤ 5k materialized nodes, already inside that row's re-read + reconcile budget (de-risk §6: "5k
  reads + 5k hash matches — low single-digit ms"). No new budget row.

### Rejected alternatives

- **Path-as-identity + rename remap** (no synthetic layer). Fails on coarse resyncs (no rename
  record to remap from), on duplicate-name reconcile mismatch, and on any state that must outlive
  a rebuild. This is the door the de-risk doc says not to take; concurred.
- **Fresh IDs on every `StoreReset`** ("epoch = ID namespace"). Simpler drain (no reset-path
  reconcile), but every layer reload / root-sublayer edit would dump expansion and selection — a
  regression vs today's path-replay and against the brief's AC2 spirit. Rejected; this was the
  ADR-05 wording the B1 review caught contradicting ADR-04.

---

## ADR-05 — Threading model and the LoadUsdStage re-entrancy fix

### Decision: one collector (any thread) → one drain (game thread), with a slow-task gate

**Single marshalling point.** The sync layer's `FOnObjectsChanged` handler is the *only* code in
the plugin that runs on notice threads (raw notices are delivered synchronously on the authoring
thread, which for payload/composition work is a TBB worker — `notice.h:44-50`, `SUSDStageTreeView.h:112`).
It does **no USD reads** — it converts the two change maps into a compact pending set and appends
under a `FCriticalSection`:

```cpp
// Private/TheatreUsdStageSync.h — never visible to panels
struct FPendingChanges
{
	TArray<FString>                 ResyncRoots;      // minimality preserved from the notice
	TMap<FString, TheatreVm::ENodeField> InfoChanges; // property path → mapped field(s)
	TArray<TPair<FString,FString>>  RenameHints;      // old → new (variant sels stripped, deduped)
	bool                            bStageLevelReset = false;  // root resync / reload / root-sublayer:
	                                                           // whole-tree re-read + reconcile.
	                                                           // Epoch decision at drain (ADR-04).
};
```

Lifecycle delegates (`OnStageChanged`, `OnActorDestroyed`) also only set flags under the same
lock — the pattern proven by today's code (`TheatreOutliner.cpp:259-295` weak-capture discipline
is kept), minus the part where those members live in a *widget*.

**Drain.** The store registers exactly one `FSlateApplication::OnPreTick` callback (same hook
Epic and Theatre use today — `SUSDStage.cpp:383`, `TheatreOutliner.cpp:209`). Drain algorithm:

1. **Gates, in order:** `if (bInDrain) return;` (re-entrancy latch) → `if (GIsSlowTask) return;`
   (slow-task gate, below) → `if (bBroadcasting) return;` (paranoia; broadcast happens inside the
   drain, so this is unreachable unless someone pumps Slate from a callback).
2. Swap pending set out under the lock (never hold the lock across USD reads or broadcasts).
3. If a stage-level reset is pending: re-resolve the stage from the actor. **Stage identity
   changed** (different stage object, or none) ⇒ `StageEpoch++`, discard the old tree, rebuild
   fresh — no cross-stage matching. **Same stage** ⇒ rebuild through the full-tree reconcile
   (ADR-04's B1 ruling: matched IDs survive; epoch unchanged). Either way, prune selection first
   (ADR-06 §D) and emit a single `StoreReset` batch. Done.
4. Otherwise coalesce (drop resync roots covered by an ancestor; drop info changes under any
   resync root — mirrors `notice.h:363-369` subsumption), apply rename hints (index remap, no
   reads), reconcile each resync root (ADR-04), apply info changes (re-read composed values,
   delta-compare against snapshots, emit only real deltas), broadcast one batch.

Accepted exposure (unchanged from Epic, recorded not mitigated): the drain performs USD reads on
the game thread while Epic's TBB composition/payload work may still be in flight — exactly the
exposure Epic's own pre-tick `RefreshPrim` drain accepts (`SUSDStage.cpp:383,3029-3148`). No
regression relative to today; no additional synchronization is designed in.

**The proper re-entrancy fix (not a boolean temp-fix).** Root cause, per the de-risk §3 finding:
`AUsdStageActor::LoadUsdStage` runs a `FScopedSlowTask` with `MakeDialogDelayed(0.25f)` and
`EnterProgressFrame` (`Engine/Plugins/Importers/USDImporter/Source/USDStage/Private/USDStageActor.cpp:3224-3256`);
once the dialog exists, progress frames pump a **full Slate tick** mid-load, which runs today's
outliner drain against a half-initialized stage actor and re-enters it via selection sync
(`TheatreOutliner.cpp:561-570`). The fix has three independent layers, each sound alone:

- **Slow-task gate.** The slow-task dialog machinery sets `GIsSlowTask`
  (`Engine/Source/Runtime/Core/Public/Misc/FeedbackContext.h:83,96` in `StartSlowTask`/
  `FinalizeSlowTask`; `extern CORE_API bool GIsSlowTask`, `CoreGlobals.h:366`) — and the pumped
  tick *only happens when that dialog exists*. `if (GIsSlowTask) return;` therefore defers the
  drain during exactly the dangerous window, for any engine loading code, not just
  `LoadUsdStage`. Cost: the outliner updates one real frame after a slow task ends — during which
  a progress modal was covering the UI anyway. This is a state condition, not a hand-set boolean:
  nobody has to remember to set it around new load paths.
- **Epoch/state machine.** Store attach state: `Detached → Attaching → Live`. `OnStageChanged`
  moves the store to `Attaching` (pending reset); only a gated drain performs the rebuild and
  moves to `Live`. Batches carry `StageEpoch`; any code path that somehow held a stale callback
  cannot corrupt the new tree — records for a dead epoch are self-identifying.
- **No store→actor calls.** The half of the old cycle where the drain called back *into* the
  stage actor (`SetSelectedPrimPaths → OnPrimSelectionChanged → SelectGeneratedComponentsAndActors
  → GetGeneratedComponent`) is removed structurally: the store never touches
  `GetGeneratedComponent`/viewport selection. Viewport sync stays in the panel and runs only on
  **user-provenance** selection changes (ADR-06 §D), never on rebuild echoes. The re-entrant call
  chain no longer exists even if a tick does get pumped.

**Panels see zero locks and zero notice handlers** — the acceptance criterion falls out of the
layout: the lock and the queue live in `TheatreUsdStageSync.cpp`; `STheatreOutliner`'s
`RefreshStateLock`/`PrimsToRefresh`/`bNeedsFullUpdate` members and both widget-side pre-tick
drains (`TheatreUsdStageTreeView.h:108-122`, `TheatreOutliner.cpp:339-438`) are deleted.

### Rejected alternatives

- **`AsyncTask(GameThread)` per notice instead of queue+drain.** Loses coalescing (every notice
  becomes a task), preserves ordering only accidentally, and *still* needs the slow-task gate
  (game-thread tasks run during pumped ticks too). Rejected.
- **Boolean "in OnStageChanged" guard** (today's temp-fix shape). Fixes one call path, not the
  class; the pumped tick can arrive via any engine slow task. Rejected per brief line 60.
- **Deferring by one frame unconditionally** (process pending set N+1). Adds a frame of latency
  to *every* update to fix a condition that is detectable directly. Rejected.

---

## ADR-06 — Store ownership, consumer binding, and the second consumer

### A. Ownership & lifetime

The module object owns the store:

```cpp
class FTheatreUsdOutlinerViewModelsModule : public IModuleInterface
{
public:
	static FTheatreUsdOutlinerViewModelsModule& Get();
	/** Lazily created; tracks the current-world stage actor internally. Never null after load. */
	TSharedRef<FTheatreUsdStageVm> GetStageVm();
};
```

- One store instance for the one Theatre stage actor (Theatre's operating model is a single
  `AUsdStageActor` resolved via `IUsdStageModule::FindUsdStageActor(GetCurrentWorld())` — the same
  resolution today's panel does at construct, `TheatreOutliner.cpp:142-145`). **Recorded
  assumption:** multi-stage-actor support is out of scope; the accessor signature deliberately
  leaves room for a keyed overload (`GetStageVm(AUsdStageActor*)`) if that changes.
- The **store**, not any panel, subscribes `AUsdStageActor::OnActorLoaded` (static),
  `OnStageChanged`, `OnActorDestroyed`, and owns the `FUsdListener`. Actor tracking moves out of
  `STheatreOutliner::AttachToStageActor` (`TheatreOutliner.cpp:216-231`) entirely. Stage switches
  are a `StoreReset` batch; actor destruction is a `StoreReset` to an empty tree; both are
  stage-identity changes (epoch bumps — ADR-04's B1 ruling); panels just render what the store
  says.
- Store dies in `ShutdownModule`. Panels hold `TWeakPtr` through their bindings; the editor-close
  teardown dance in `TheatreOutliner.cpp:121-135,154-166` reduces to normal RAII.

### B. Consumer binding

```cpp
/** RAII consumer handle. Created via Store->CreateBinding(TEXT("StageOutliner")). */
class THEATREUSDOUTLINERVIEWMODELS_API FTheatreVmBinding
{
public:
	~FTheatreVmBinding();                       // unsubscribes, releases materialization holds

	TheatreVm::FOnVmBatch& OnBatch();           // this binding's delegate (fired after store-level state is consistent)

	// Per-view session state, keyed by FNodeId — survives everything identity survives.
	void SetExpanded(TheatreVm::FNodeId, bool bExpanded);   // also drives lazy materialization (union across bindings)
	bool IsExpanded(TheatreVm::FNodeId) const;

	void MaterializeSubtree(TheatreVm::FNodeId);            // for future search/filter
private:
	TWeakPtr<FTheatreUsdStageVm> Store;
	// expansion set, materialization holds, delegate handle
};
```

- **Expansion is per-binding view state**, not store state — two tree panels must not fight over
  it. It lives in the binding (inside the VM module, satisfying the ratified "session-state edits
  in the VM sync layer" placement) so that it is keyed by ID and survives reconciles centrally —
  this deletes the `ExpandedPrimPaths` side-table and its tick-replay
  (`TheatreUsdStageTreeView.cpp:793-855`, `TheatreUsdStageTreeView.h:129-131`) and the
  `PostUndoRedo` restore hack (`TheatreUsdStageTreeView.cpp:333-338`).
- **Lazy materialization** is the union of all bindings' expansion/materialization holds; the
  store materializes children when any binding needs them (keeps the current invariant that
  collapsed grandchildren aren't read, `TheatreUsdPrimViewModel.cpp:118-133`).
- **Binding destruction vs broadcast (M5 ruling, aligned with ADR-03):** destroying a
  `FTheatreVmBinding` during a broadcast is **legal** — it is the sanctioned RAII teardown path,
  not a contract violation, so no `ensureMsgf` fires. The delegate unbind is immediate (UE
  multicast supports removal mid-broadcast). Releasing its materialization holds *is* a store
  mutation and rides the same FIFO defer queue as ADR-03 mutations, applied after the broadcast
  returns. Deferred holds-release emits no records in phase 1: the store never proactively frees
  de-materialized subtrees (memory is trivial at the R4 target, ADR-08); trimming happens on the
  next reconcile that touches the subtree.
- **Phase-1 tree binder** (`TheatreUsdOutliner` module): `FTheatreVmTreeBinder` owns
  `TMap<FNodeId, TSharedRef<FTheatreVmTreeItem>>` where `FTheatreVmTreeItem` is a dumb
  `{ FNodeId, CachedChildren }` wrapper giving STreeView the stable shared-ptr item identity it
  keys its own expansion/selection sparse maps on. Batch application: adds/removes/moves mutate
  the item maps, then **one** `RequestTreeRefresh`; added nodes get expansion applied from the
  binding at apply time (no tick replay — IDs make it deterministic). The phase-2 custom widget
  replaces the binder, not the store, not the binding: that is the swappability seam.

### C. The two v1 consumers — and what the second one proves

**Stage outliner (`STheatreOutliner` + `STheatreUsdStageTreeView`, `TheatreEditor`).** Tree
consumer. Uses: hierarchy, expansion, all snapshot fields, session ops, structural ops, shared
selection. After migration the widget files contain Slate composition and column widgets only.

**Timeline (recommendation: `STimelineOutliner` — see R3).** A **flat-list** consumer whose row
set comes from an external source (`Shot->ShotPrims`, `STimelineOutliner.cpp:340`), not from the
tree. What it needs from the shared model, all of which today it hand-rolls with direct stage
reads:

| Timeline need | Today | Via the contract |
|---|---|---|
| Prim liveness ("drop rows for dead prims", `STimelineOutliner.cpp:336-346`) | `GetPrimAtPath` per prim per rebuild | `ResolveByPath` + `NodeRemoved`/`StoreReset` events |
| Camera classification for filters/take menus (`:348-356,143,280`) | `UTheatreStatics::IsCameraPrim` → stage read per row per rebuild | `FNodeSnapshot::bIsCamera` |
| Display name | path string | `FNodeSnapshot::Name` |
| Reacting to stage changes | **nothing** (stale until `BuildPrimList` happens to rerun) | `OnBatch` — the panel resolves `ShotPrims` to IDs once and re-reads held-ID snapshots on `NodeRenamed`/`NodeMoved`/`NodeRemoved`/`StoreReset` batches. An **ancestor** rename updates the ShotPrim row live because rename records are root-only and the store rewrites descendant snapshots (`Path`/`Name`) before broadcasting (ADR-03 rename/move semantics); a panel that mirrors paths externally applies the record's positional `OldPath → NewPath` prefix substitution |

This is a *stronger* view-agnosticism validation than a second tree would be: it consumes the
contract with **no hierarchy, no expansion, no materialization, no columns** — proving those
concepts live in the binding/binder (view side), not in the store core. If the contract were
secretly tree-view-shaped, this consumer would expose it immediately. Conversely, if the lead
holds to `STimelineSceneOutliner` literally, the same flat-list binding applies but validates
almost nothing until that panel grows prim rows — which is the substance of R3.

### D. Shared selection channel (R7)

```cpp
enum class ESelectionSource : uint8 { User, ViewportSync, Programmatic, StorePrune };
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnVmSelectionChanged,
	const TArray<TheatreVm::FNodeId>&, ESelectionSource);

// On FTheatreUsdStageVm:
void SetSelection(TConstArrayView<TheatreVm::FNodeId>, ESelectionSource);
const TArray<TheatreVm::FNodeId>& GetSelection() const;
FOnVmSelectionChanged& OnSelectionChanged();
```

One owner for "the selected prims." The stage outliner writes `User` on row clicks and reacts to
`ViewportSync`; the viewport-sync code (stays in `TheatreEditor`, it needs `GEditor`/components)
writes `ViewportSync` on `USelection` changes and reacts to `User`. Each side ignores its own
provenance — the `bUpdatingViewportSelection`/`bUpdatingPrimSelection` guard pair and its
fragility (`TheatreOutliner.cpp:147-148,444-454,552-556`) are replaced by construction. The
`UTheatreTimeline::PrimSelectionChanged` broadcast (`TheatreOutliner.cpp:583-585`) is fed from
this channel. Selection survives rename/reconcile because it is ID-keyed (acceptance criterion 2).

**Selection auto-prune (M4 ruling).** When batch application removes a selected node — a
`NodeRemoved` covering it, or a `StoreReset` whose reconcile failed to match it — the store prunes
it from the selection **during batch application, before any delegate fires**. If (and only if)
the selection actually changed, `OnSelectionChanged` fires with `ESelectionSource::StorePrune`
**after** the `OnBatch` broadcast returns, in the same drain — a second delegate is **never**
broadcast nested inside a batch broadcast. Two rules keep this from re-creating the guard-pair
feedback loops R7 exists to kill: (1) the standing ignore-own-provenance rule, and (2) a new
normative rule — **no consumer may call `SetSelection` in direct response to `StorePrune`**
(viewport sync reacts only to `User`; panels only re-render). Mutations attempted from inside the
`StorePrune` broadcast defer per ADR-03.

### Rejected alternatives

- **Panel-owned store (stage outliner creates it, timeline borrows).** Recreates today's
  implicit hierarchy where a widget owns stage sync; timeline panel lifetime ≠ stage lifetime;
  ordering bugs on panel open/close. Rejected.
- **UEditorSubsystem owner.** Would work (GC-rooted, editor lifetime) but drags UObject into a
  deliberately plain-C++ layer and adds a `TheatreEditor`-or-new-module home for it; module
  singleton is strictly simpler and already the plugin's idiom for cross-module services. Rejected.
- **Expansion as store-global state.** Two tree views sharing one expansion set — visibly wrong
  the moment the second tree panel exists. Rejected.

---

## ADR-07 — Mutation routing in the contract

### Decision

The ratified split-by-weight policy surfaces as **two visibly different API shapes** on the store,
so the weight class of an operation is un-mistakable at the call site:

```cpp
// ---- Session-state ops: synchronous VM methods, direct C++ inside the sync layer ----
// Return false if the node is gone or the edit is impossible. Snapshot is updated and a
// FieldsChanged batch is emitted before returning (perceived latency identical to today's
// direct pxr calls from the widget/VM — acceptance criterion 4).
bool SetVisibility(TheatreVm::FNodeId, bool bVisible);
bool SetPayloadLoaded(TheatreVm::FNodeId, bool bLoaded);
// (expansion is on FTheatreVmBinding — session state that never touches USD)

// ---- Structural/authored ops: async, dispatch-routed, notice-confirmed ----
struct FVmOpResult { bool bOk; FString Error; FString PayloadJson; };
DECLARE_DELEGATE_OneParam(FOnVmOpCompleted, const FVmOpResult&);

void RequestDefinePrim (TheatreVm::FNodeId Parent, const FString& Name,
                        const FString& TypeName, FOnVmOpCompleted = {});
void RequestDelete     (TConstArrayView<TheatreVm::FNodeId>, FOnVmOpCompleted = {});
void RequestDuplicate  (TConstArrayView<TheatreVm::FNodeId>, FOnVmOpCompleted = {});
void RequestRename     (TheatreVm::FNodeId, const FString& NewName, FOnVmOpCompleted = {}); // unblocked, phase-1 optional
void RequestReparent   (TheatreVm::FNodeId, TheatreVm::FNodeId NewParent, FOnVmOpCompleted = {}); // future
```

- Structural ops route through `UTheatreStatics::TheatreExecutePythonCmd`
  (`Theatre/Public/TheatreStatics.h:213`) to the existing atomics in the external
  `C:\dev\python\theatre_py` repo (primlib define/delete/duplicate — the plugin CLAUDE.md's
  `Content/Python/scripts` location is stale and gets corrected in the migration). The VM module
  adds **no new Python**; if an atomic is missing for rename/reparent, that is a scoped
  `python-engineer` ticket, not a design change.
- **Notice-confirmed, not optimistic (R5).** `Request*` fires the dispatch and returns; the tree
  changes only when the resulting USD notice flows through the normal collector→reconcile path.
  Rationale: optimistic structural inserts need speculative nodes with provisional IDs that must
  then be unified with the reconciler's view — a second identity mechanism, purely to save one
  frame of latency on operations (add/delete/duplicate) that already round-trip through Python
  today with no complaints. One truth path for structure; the reconcile *is* the confirmation.
  `FOnVmOpCompleted` reports dispatch success/failure for toasts/undo bookkeeping; it makes **no
  ordering promise** relative to the confirming batch.
- The completion callback is invoked on the game thread. A failed dispatch (`bOk == false`)
  changes nothing in the store — there is nothing to roll back, which is the point of
  notice-confirmation.

### Echo handling (own edits arriving back as notices)

- **Universal mechanism: delta-compare at the snapshot.** Session ops update the node snapshot
  synchronously; when the echo notice arrives, the drain re-reads the composed value, compares
  against the snapshot, finds no delta, and emits nothing. No echo ledger, no suppression windows,
  no `FScopedBlockNotices` (which would also blind us to third-party edits —
  `USDListener.cpp:739-742` finding).
- **The visibility upgrade, specifically.** Epic's converter upgrades any info-change on an
  attribute named `visibility` to a **resync at the property path** (`USDListener.cpp:524-537`,
  de-risk §1.2). The collector therefore classifies resync entries whose path is a *property*
  path (contains a `.`): map to the owning prim and downgrade to an
  `ENodeField::ComputedVisible` cascade — recompute resolved visibility for the materialized
  subtree, delta-compare, emit `FieldsChanged` only where it actually flipped. Never a structural
  reconcile. This also replaces today's ancestor-walk refresh (`TheatreUsdPrimViewModel.cpp:220-228`)
  with a cheaper directional cascade.
- **Structural echo:** there is no "echo problem" by construction — the notice *is* the update.
- **Behavior flag (not silently changed):** today's `ToggleVisibility` force-authors
  visibility on **every descendant imageable** (`TheatreUsdPrimViewModel.cpp:275-288`), stomping
  descendant opinions — questionable, but it is the shipped behavior. `SetVisibility` keeps
  parity in phase 1 (inside one `SdfChangeBlock`, as today at `:263`); revisiting the semantics is
  a separately-ratified behavior change, recorded here so it isn't lost.

### Rejected alternatives

- **Optimistic structural updates with rollback.** See R5 rationale — a second identity mechanism
  and a rollback path, bought for one frame on cold operations. Rejected.
- **Everything through dispatch** (uniform routing). Puts a Python round-trip on the visibility
  hot toggle; violates ratified decision 3 and acceptance criterion 4. Rejected.
- **Everything direct C++** (drop dispatch). Duplicates primlib/stagelib logic in C++ and forks
  the agent surface from the UI surface. Violates ratified decision 3. Rejected.

---

## ADR-08 — Scale target (proposed, R4)

### Decision (pending ratification)

**Smooth at 5,000 materialized VM nodes**, defined by these budgets on the target workstation
class (Win64, editor build):

| Scenario | Budget |
|---|---|
| Info change on one prim (visibility, name-adjacent metadata) | ≤ 0.5 ms VM work; batch of O(1) records; no full relayout |
| Structural change under one parent (add/delete/duplicate at a slot) | ≤ 1 ms reconcile at ≤ 500 siblings; one batch |
| Root resync, fully-expanded 5k tree (stage open, layer reload, root sublayer edit) | ≤ 50 ms total re-read + reconcile + batch apply (stretch: 16 ms at 1k) |
| Store memory | ≤ ~250 B/node steady state ⇒ ~1.25 MB at 5k, excluding view items |
| Batch size, typical authoring op | ≤ a few hundred records (phase-2 animation feasibility) |

**Rationale.** Theatre stages today place ~130 assets (`ComputePrimCount` scoping comment,
`TheatreOutliner.cpp:602-609`); the outliner *displays* far fewer prims than exist because the
ancestral-payload filter hides rig internals (`TheatreUsdPrimViewModel.cpp:159-182`); the bb3
recomposition pipeline is 191 assets. 5k materialized rows is >10× realistic headroom while
staying inside the de-risk cost profile ("low single-digit ms in C++" for 5k reads + hash matches,
de-risk §6), so the budgets are demanding but not speculative. The two dominant costs the de-risk
doc flags — `ComputeVisibility` inheritance walks and the per-child composition query — get the
prescribed mitigations: visibility memoized per parent and recomputed as a cascade (ADR-07), the
composition-query filter hoisted to once-per-reconcile-per-child with the result cached on the
node and invalidated by subtree resync.

**Why not 10k+:** the phase-2 custom widget must re-own virtualization at whatever number we
promise; 5k is defensible to virtualize with room to spare, 50k would start dictating store data
structures (chunked arrays, id-free rows) that phase 1 doesn't need. Two-way door: raising the
target later costs profiling and maybe data-structure work, not contract changes.

---

## Adjacent de-risk findings — disposition ledger

Every "adjacent finding" from the de-risk doc, and what this design does about it:

| Finding | Disposition |
|---|---|
| Visibility info→resync upgrade at property path (`USDListener.cpp:524-537`) | Downgraded to field cascade in the collector — ADR-07 |
| Own-listener vs actor-listener blackout windows (`USDListener.cpp:739-742`) | Own instance — ADR-02 |
| Prototype/instancing paths filtered by Epic's converter (`USDListener.cpp:446-449`) | **Accepted limitation, documented:** Theatre traverses instance proxies (`TheatreUsdPrimViewModel.cpp:58,166`), so instance-proxy rows exist but edits *inside prototypes* won't produce targeted events; they surface only via ancestor resyncs. No Theatre workflow authors into prototypes today. Revisit only if one appears. |
| Multiple rename entries per prim; old paths with embedded variant selections (`USDTransactor.cpp:350-375`) | Collector strips selections and dedupes hints before queueing — ADR-04/05 |
| Empty root resync = layer add/remove signal (`USDListener.cpp:455-456`) | Treated as stage-level reset → `StoreReset` — ADR-05 |
| Root-reload collapse discards info changes (`USDListener.cpp:479-498,552-571`) | `StoreReset`; identity preserved only via reconciler matching — ADR-04 honest failures |
| `AUsdStageActor` transaction deferral & dependency amplification (`USDStageActor.cpp:1374-1377,1703-1761`) | Bypassed entirely (we don't consume `OnPrimChanged`); undo/redo reaches us as replayed notices via `USDTransactor`, handled by the normal path; the `PostUndoRedo` expansion hack dies — ADR-06 §B |
| Per-child composition query cost (`TheatreUsdPrimViewModel.cpp:159-182`) | Hoisted + cached per node, invalidated on subtree resync — ADR-08 |
| `FScopedUsdAllocs` discipline | Confined to `TheatreUsdPrimSource.cpp` / sync `.cpp`s; the collector does no USD work so needs none — ADR-05 |
| Timesample changes don't say which samples (`USDTransactor.cpp:270-285`) | Irrelevant to the outliner row model (no per-sample fields); `bDidChangeAttributeTimeSamples` maps to no `ENodeField` and is dropped by the collector's field mapping |
| `GetResolvedAssetPathsResyncedPaths` dropped by Epic's converter (`USDListener.cpp:279-280`, de-risk §1.2) | Irrelevant to the row model — no `FNodeSnapshot` field derives from resolved asset paths; no action. Revisit only if a future column displays resolved asset paths (would require the raw-listener side-channel, ADR-02) |

---

## Appendix A — Store public surface (headers-level, consolidated)

```cpp
// TheatreUsdStageVm.h — public, pxr-free, game-thread-only
class THEATREUSDOUTLINERVIEWMODELS_API FTheatreUsdStageVm
	: public TSharedFromThis<FTheatreUsdStageVm>
{
public:
	// --- observation ---
	TheatreVm::FOnVmBatch& OnBatch();
	FOnVmSelectionChanged& OnSelectionChanged();
	uint64 GetStageEpoch() const;
	bool   IsLive() const;                       // Detached/Attaching/Live state machine

	// --- reads (post-batch-consistent during broadcasts) ---
	TheatreVm::FNodeId            GetRoot() const;
	const TheatreVm::FNodeSnapshot* FindNode(TheatreVm::FNodeId) const;
	const TheatreVm::FNodeSnapshot* FindRemovedNode(TheatreVm::FNodeId) const; // valid during the removing broadcast only; always nullptr during StoreReset (ADR-03)
	TheatreVm::FNodeId            ResolveByPath(FStringView PrimPath) const;
	void GetChildren(TheatreVm::FNodeId, TArray<TheatreVm::FNodeId>& Out) const;

	// --- consumers ---
	TSharedRef<FTheatreVmBinding> CreateBinding(FName DebugName);

	// --- selection (shared channel) ---
	void SetSelection(TConstArrayView<TheatreVm::FNodeId>, ESelectionSource);
	const TArray<TheatreVm::FNodeId>& GetSelection() const;

	// --- session ops (direct C++, synchronous, echo-safe) ---
	bool SetVisibility(TheatreVm::FNodeId, bool bVisible);
	bool SetPayloadLoaded(TheatreVm::FNodeId, bool bLoaded);

	// --- structural ops (dispatch-routed, notice-confirmed) ---
	void RequestDefinePrim(TheatreVm::FNodeId Parent, const FString& Name,
	                       const FString& TypeName, FOnVmOpCompleted = {});
	void RequestDelete(TConstArrayView<TheatreVm::FNodeId>, FOnVmOpCompleted = {});
	void RequestDuplicate(TConstArrayView<TheatreVm::FNodeId>, FOnVmOpCompleted = {});
	void RequestRename(TheatreVm::FNodeId, const FString& NewName, FOnVmOpCompleted = {});
};
```

Unit-testability seam (private, but the reason the core is testable without a stage):

```cpp
// Private/TheatreVmPrimSource.h
class ITheatreVmPrimSource
{
public:
	struct FPrimRead
	{
		FString Path; FName Name; FName TypeName;
		bool bHasAuthoredPayloads, bPayloadLoaded, bComputedVisible, bHasVisibilityAttr, bIsCamera, bIsXformable;
	};
	virtual ~ITheatreVmPrimSource() = default;
	virtual bool ReadPrim(FStringView Path, FPrimRead& Out) const = 0;
	virtual void ReadChildren(FStringView Path, TArray<FPrimRead>& Out) const = 0; // filtered: instance proxies in, ancestral-payload-only out
};
// Reconciler and identity index operate exclusively on ITheatreVmPrimSource + FPendingChanges.
// Tests inject a synthetic tree; the pxr-backed source is the only USD-coupled implementation.
```
