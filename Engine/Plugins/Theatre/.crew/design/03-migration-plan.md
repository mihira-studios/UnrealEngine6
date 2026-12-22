# Theatre Outliner MVVM — Phase-1 Migration Plan

Companion to `.crew/design/02-architecture.md`. Steps are ordered; each is independently
buildable (UBT: `Build.bat UnrealEditor Win64 Development -Plugin=".../Theatre.uplugin"`) and
names the modules/files it touches. **Step 7 must not start until R3 (second consumer) is
ratified; nothing may start until R1/R2/R8 (contract + identity + reset semantics) are ratified**
— those are the one-way doors every later step bakes in.

> **Gate satisfied — 2026-07-21:** R1–R8 ratified by the lead (see ratification record in
> `02-architecture.md`). **R3 ruled: second consumer = `STimelineOutliner`.** All steps unblocked.

Prerequisite gate from the de-risk doc: satisfied (verdict delivered 2026-07-21; notice→diff
viability confirmed with the FUsdListener surface).

---

## Step 0 — Fact corrections that don't wait (CLAUDE.md, part 1)

**Touches:** `CLAUDE.md` (plugin root).
**Change:** correct the stale Python handler location — libs live in the external repo
`C:\dev\python\theatre_py` (resolved via `THEATRE_PY_API`), not `Content/Python/scripts` as the
"Python Scripts" section claims. This is independent of the redesign and is already misleading
agents today.
**Deferred to step 9:** the MVVM claim and RTTI rationale for `TheatreUsdOutlinerViewModels` —
correcting those *now* would describe a module state that won't exist until migration completes;
correcting them at the end describes reality at every point in between (the current text, while
wrong about "MVVM framework", at least stops readers from assuming pxr-free headers).
**Build/test:** none (docs only).

## Step 1 — Contract headers + the full dependency flip (no behavior change)

**Touches:**
- `Source/TheatreUsdOutlinerViewModels/Public/TheatreVmTypes.h` (new),
  `TheatreUsdStageVm.h` (new, declarations only), `TheatreVmBinding.h` (new).
- **Tag-interface relocation (the cycle killer):** move
  `Source/TheatreUsdOutliner/Public/Widgets/TheatreUsdTreeViewItem.h` →
  `Source/TheatreUsdOutlinerViewModels/Public/Widgets/TheatreUsdTreeViewItem.h` (transitional home
  until step 8). The header is an **empty tag class over `CoreMinimal` only**
  (`TheatreUsdTreeViewItem.h:11-15`), so the module's Core-only public surface is preserved. Swap
  `THEATREUSDOUTLINER_API` → `THEATREUSDOUTLINERVIEWMODELS_API` (fully inline — the macro could
  equally be dropped); delete the trivial `TheatreUsdOutliner/Private/Widgets/TheatreUsdTreeViewItem.cpp`.
  The path-preserving move keeps the legacy VM's `#include "Widgets/TheatreUsdTreeViewItem.h"`
  (`TheatreUsdPrimViewModel.h:6`) textually unchanged.
- `Source/TheatreUsdOutlinerViewModels/TheatreUsdOutlinerViewModels.Build.cs` — add `Theatre` to
  private deps; **remove `TheatreUsdOutliner` (line 36)** — legal now that the interface (that
  edge's only consumer, via the legacy VM's inheritance at `TheatreUsdPrimViewModel.h:56`) lives
  in-module.
- `Source/TheatreUsdOutliner/TheatreUsdOutliner.Build.cs` — add `TheatreUsdOutlinerViewModels` to
  **Public** deps: the public tree-view header consumes the type (fwd-decl
  `TheatreUsdOutlinerTreeView.h:12`, uses at `:20,153`) and `TheatreEditor`'s column widgets reach
  it transitively (`TheatreUsdStageTreeView.cpp:73,142,216,261`).
- `Source/Theatre/Theatre.Build.cs:52` — delete the vestigial `TheatreUsdOutliner` dependency
  (zero source references; verified by grep 2026-07-21). Now load-bearing for acyclicity:
  keeping it would make `Theatre → TheatreUsdOutliner → ViewModels → Theatre` the new cycle.

**Why the whole R6 flip lands here, not at steps 5/8 (B2 fix):** the previous ordering left
`ViewModels → TheatreUsdOutliner` (`TheatreUsdOutlinerViewModels.Build.cs:36`) alive until step 8
while step 5 added `TheatreUsdOutliner → ViewModels` — an **undeclared circular module dependency
UBT rejects**, so steps 5–7 would not have built. Doing the flip in one additive step keeps the
module graph acyclic at **every** step (re-verified per step: steps 2–4 touch only ViewModels
internals; step 5 adds no module edge; steps 6–7 add panel→ViewModels edges, both leaf-ward;
step 8 only deletes). *Rejected fallback:* a declared `CircularlyReferencedDependentModules`
window — it legalizes exactly the dependency shape the redesign exists to remove, weakens IWYU/
header hygiene for the whole window, and nothing distinguishes the "transitional" edge from a
regression.

**Definition of done:** plugin builds with the flipped graph; a `static_assert`-style compile test
(or a trivial automation test) includes every public header of the module — the three new ones
*and* the relocated tag interface — in a TU with **only** `Core` available, proving the
pxr-free-headers acceptance criterion from day one rather than discovering a leak at step 6.
**Risk:** low. Additive except the header move, which is mechanical (all consumers grep-verified
2026-07-21: legacy VM include unchanged, tree-view header fwd-decl only, one trivial `.cpp`
deleted).

## Step 2 — Sync skeleton: listener, collector, drain, state machine

**Touches:** `TheatreUsdOutlinerViewModels/Private/TheatreUsdStageSync.{h,cpp}` (new),
`TheatreUsdOutlinerViewModels.cpp` (module: store singleton, `OnActorLoaded` wiring, pre-tick
registration).

**Content:** own `FUsdListener` instance; any-thread collector building `FPendingChanges`
(rename-hint strip/dedupe included); game-thread pre-tick drain with the three gates
(`bInDrain` latch → `GIsSlowTask` → broadcast guard); `Detached/Attaching/Live` state machine;
`StoreReset` path only (every change set degrades to a full rebuild at this step — reconciler
comes in step 3). Store holds the tree and answers reads; **no consumers yet**, verification via
log-category output (`LogTheatreVm`) and the console:
`Theatre.TheatreExecutePythonCmd add_camera ...` while watching batch logs.

Per the R8/B1 ruling, this step's `StoreReset` is deliberately degenerate — no reconciler exists
yet, so every reset mints fresh IDs. Acceptable only because nothing consumes the store; step 3
restores ID survival before the first consumer arrives (step 6).

**Definition of done:** with the editor open on a Theatre stage, scripted edits (mock agent /
Python console) produce exactly one `StoreReset` batch per drain, none while a slow-task dialog
is up, and stage open/switch/close transitions the state machine without touching any panel.
**This step is the checkpoint for the re-entrancy fix:** stress = open/switch stages repeatedly
with payloads heavy enough to trigger the `MakeDialogDelayed(0.25f)` dialog
(`USDStageActor.cpp:3224-3256`), confirm zero drains occur inside `GIsSlowTask` windows (add a
`check(!GIsSlowTask)` at the top of the reconcile path permanently — it is the regression tripwire
for the old `TheatreOutliner.cpp:561-570` bug class).

**Risk:** medium — this is where threading assumptions meet reality. Rollback: none needed;
nothing consumes the store yet.

## Step 3 — Reconciler + identity index (+ unit tests)

**Touches:** `Private/TheatreVmReconciler.{h,cpp}` (new), `Private/TheatreVmPrimSource.h`
(interface), `Private/TheatreUsdPrimSource.cpp` (pxr-backed source: filtered children with the
hoisted-and-cached ancestral-payload query, visibility memoization),
`Private/Tests/TheatreVmReconcilerTests.cpp` (new — UE Automation, editor context, synthetic
`ITheatreVmPrimSource`, **no live stage**).

**Content:** ADR-04 in full — path→ID index, rename-hint remap with descendant prefix rewrite,
two-pass child matching, `bIdentityCertain`, batch assembly honoring ADR-03 ordering rules 1–6.
Replace step 2's always-`StoreReset` with scoped reconcile; `StoreReset` remains the path for
stage-level events only — where **same-stage resets now run the full-tree reconcile so matched IDs
survive, and only stage-identity changes bump `StageEpoch`** (ADR-04 B1 ruling / R8).

**Test matrix (minimum):** add/remove/rename single child; rename with duplicate sibling names;
same-parent rename without hints (ordinal matching); cross-parent rename hint ⇒ `NodeMoved`, not
remove+add (ADR-04 M2 ruling); ancestor + descendant rename in one batch ⇒ positional
`OldPath`/`NewPath` per ADR-03's rename/move semantics; subtree resync with mixed
add+remove+match; copy+delete reparent (asserts the *honest* remove+add outcome and fresh ID);
same-stage `StoreReset` (simulated reload) — identity preserved iff (parent,name,type) survives,
selection auto-pruned to survivors with exactly one `StorePrune` notification **after** the batch
broadcast, `StageEpoch` unchanged; stage-identity change — epoch bumps, no prior ID resolves;
property-path resync ⇒ visibility field cascade with **no structural reconcile** (the ADR-07
downgrade); ordering-rule assertions per batch; reentrancy — subscriber mutation during broadcast
fires `ensureMsgf` (declared via `AddExpectedError`) and applies FIFO after the broadcast as one
follow-up batch; a cascade past the bound (4 follow-up batches per drain) spills to the next
drain with nothing dropped.

**Definition of done:** all automation tests green via
`UnrealEditor-Cmd ... -ExecCmds="Automation RunTests Theatre.Vm"`; live smoke: agent-driven
`add_asset`/`duplicate`/`delete` produce granular batches (no `StoreReset`), verified by log.

**Risk: HIGHEST STEP.** See "Risk register" below for the diff-reconciliation checkpoint and the
rollback that does not change the contract.

## Step 4 — Mutation routing

**Touches:** `Private/TheatreVmSessionOps.cpp` (new — visibility/payload via pxr, one
`SdfChangeBlock`, snapshot update + synchronous `FieldsChanged` batch),
`Private/TheatreVmStructuralOps.cpp` (new — `Request*` → `UTheatreStatics::TheatreExecutePythonCmd`,
`TheatreStatics.h:213`, targeting existing `theatre_py` primlib atomics), collector: the
property-path-resync → visibility-cascade downgrade (ADR-07).

**Definition of done:** visibility toggle from Python console echoes back with **zero** emitted
`FieldsChanged` (delta-compare suppression proven); `RequestDelete`/`RequestDuplicate` round-trip
through dispatch and confirm via a reconciled batch; a deliberately failing dispatch invokes
`FOnVmOpCompleted` with `bOk=false` and mutates nothing. Confirm the required atomics exist in
`C:\dev\python\theatre_py` (define/delete/duplicate; rename if phase 1 includes it) — if any is
missing, raise a scoped `python-engineer` ticket rather than improvising C++ authoring.
**Risk:** low-medium. The visibility-upgrade downgrade is the subtle part; it has a dedicated
test in step 3's matrix (property-path resync classified as field cascade).

## Step 5 — Tree binder in `TheatreUsdOutliner` (dependency flip already landed at step 1)

**Touches:** `Source/TheatreUsdOutliner/Public/Widgets/TheatreVmTreeBinder.h` /
`Private/TheatreVmTreeBinder.cpp` (new). **No Build.cs change** — the
`TheatreUsdOutliner → TheatreUsdOutlinerViewModels` dependency has existed since step 1's flip,
so this step adds no module edge and the graph stays acyclic (B2 fix).

**Content:** `FTheatreVmTreeBinder` per ADR-06 §B — ID→item map, batch application, single
`RequestTreeRefresh` per batch, expansion applied from the binding at apply time, selection
application from the shared channel. Generic over the existing `STheatreUsdOutlinerTreeView<T>`
template (`TheatreUsdOutlinerTreeView.h:35-96`) so both panels reuse it.

**Definition of done:** builds; binder unit-testable parts (batch→item-map application) covered by
automation tests with synthetic batches. No panel wired yet.
**Risk:** low.

## Step 6 — Stage outliner adoption (first consumer)

**Touches:** `Source/TheatreEditor/Private/TheatreOutliner.{h,cpp}`,
`TheatreUsdStageTreeView.{h,cpp}`; viewport-selection sync stays here but rewires to the shared
selection channel.

**Deletes (the point of the exercise):**
- Widget-side notice marshalling: `RefreshStateLock`, `PrimsToRefresh`, `bNeedsFullUpdate`,
  `PrimPathToSelect` (`TheatreUsdStageTreeView.h:108-122`), the `OnSlateTick` drain
  (`TheatreOutliner.cpp:339-438`), the stage-actor delegate lambdas and their TBB-race comment
  block (`TheatreOutliner.cpp:254-311`).
- Expansion side-table + tick replay (`TheatreUsdStageTreeView.h:129-131`,
  `TheatreUsdStageTreeView.cpp:793-855`) and the `PostUndoRedo` hook (`:333-338`).
- `GetItemFromPrimPath` path-walking (`TheatreUsdStageTreeView.cpp:438-502`) → `ResolveByPath`.
- The selection guard pair (`bUpdatingViewportSelection`/`bUpdatingPrimSelection`) → provenance.
- Column widgets re-point from `RowData` getters to `FNodeSnapshot` reads by ID; the payload
  checkbox's direct `UsdPrim.Load()/Unload()` (`TheatreUsdStageTreeView.cpp:124-140`) →
  `SetPayloadLoaded`; visibility button (`:168-176`) → `SetVisibility`.

**Definition of done (behavior parity + criteria):** browse/select/expand a real Theatre stage;
viewport bidirectional selection works; visibility & payload toggles feel identical; single-prim
agent edits update the row without tree rebuild; expansion+selection survive add/remove/rename of
unrelated prims; stage switch under slow-task dialog does not ensure/crash (the step-2 tripwire
stays armed); reload the root layer from disk — expansion/selection survive for rows whose
(parent,name,type) survived, and vanished rows leave the selection via one `StorePrune`
notification (R8/ADR-04, ADR-06 §D). `FTheatreUsdPrimViewModel` is now unreferenced by
`TheatreEditor` but **not yet deleted** (kept one step as a diff-friendly fallback).
**Risk:** medium — behavior parity across the many small interactions (scroll-into-view, root
default expansion, `OnAddChildPrim`'s placeholder-row flow at `TheatreUsdStageTreeView.cpp:634-658`
which must become `RequestDefinePrim` + notice-confirmed row). Checkpoint below.

## Step 7 — Timeline adoption (second consumer — R3 ratified: `STimelineOutliner`)

**Touches (per R3 ruling, `STimelineOutliner`):**
`Source/TheatreTimeline/Private/Widgets/STimelineOutliner.cpp`, `Public/Widgets/STimelineOutliner.h`,
`TheatreTimeline.Build.cs` (+`TheatreUsdOutlinerViewModels`).

**Content:** replace the per-rebuild direct stage reads — prim-liveness `GetPrimAtPath`
(`STimelineOutliner.cpp:332-346`), `IsCameraPrim` filter calls (`:348-356`) and per-row camera
checks (`:271-290`) — with `ResolveByPath` + `FNodeSnapshot` reads; subscribe `OnBatch` and
refresh rows whose paths are in `Shot->ShotPrims` when affected by `NodeRemoved`/`NodeRenamed`/
`NodeMoved`/`StoreReset`. The take-list machinery (`UTheatreShots` delegates) is untouched — only the
prim-facing reads move.

*(R3 was ruled in favor of `STimelineOutliner` on 2026-07-21; the alternative
`STimelineSceneOutliner` branch of this step is obsolete.)*

**Definition of done — the view-agnosticism validation:** both panels live against the *same*
`GetStageVm()` instance; renaming/deleting a prim on the stage updates the stage-outliner row and
the timeline row in the same frame batch, with neither panel owning a notice handler, a lock, or
a stage read (acceptance criterion 1). Grep-level assertion: `FScopeLock|FCriticalSection|FRWLock`
and `OnPrimChanged|FUsdListener|TfNotice` return zero hits under `TheatreEditor/Private/TheatreOutliner*`,
`TheatreUsdStageTreeView*`, and `TheatreTimeline/`.

**Risk:** low-medium; the panel is simpler than the stage outliner.

## Step 8 — Legacy deletion + hardening

**Touches:** delete `TheatreUsdOutlinerViewModels/Public/TheatreUsdPrimViewModel.h` +
`Private/TheatreUsdPrimViewModel.cpp` (the module's `TheatreUsdOutliner` dependency is already
gone — removed at step 1's flip); prune now-unused USD editor deps (`USDStageImporter`,
`LevelEditor`, `WorkspaceMenuStructure`, ... — prune to what the sync layer actually uses). The
relocated `ITheatreUsdTreeViewItem` leaves its transitional home: with the legacy VM dead, nothing
in `TheatreUsdOutlinerViewModels` references it — move it back to `TheatreUsdOutliner` (its
permanent view-support home; no cycle risk, the `Outliner → ViewModels` edge remains either way)
if the row templates still key on it, else delete it.

**QA pass (qa-engineer):** full regression on the two panels; scale test against a synthetic 5k-prim
stage (script it via `theatre_dispatch` or a generated USDA) with the ADR-08 budgets measured via
`TRACE_CPUPROFILER_EVENT_SCOPE` counters added in steps 2–3; soak: agent mock server driving
scripted add/delete/rename loops for identity-preservation metrics.

**Definition of done:** budgets met or a ratified revision of R4; zero references to the legacy VM.

## Step 9 — CLAUDE.md corrections, part 2 + docs

**Touches:** `CLAUDE.md`.
- Module table row for `TheatreUsdOutlinerViewModels`: describe the real MVVM store/sync module.
- "Key Patterns" RTTI bullet: replace "required for the MVVM framework" with the true rationale —
  RTTI is required by raw `pxr::` usage, which is confined to the module's private sync/`PrimSource`
  `.cpp`s; public VM headers are pxr-free (this is the acceptance-criterion wording).
- Add a short "Outliner VM layer" section: store ownership, batch contract pointer to
  `.crew/design/02-architecture.md`, the split-by-weight mutation rule as a documented invariant.
- `docs-writer` optionally lifts ADRs into a permanent `Docs/` location.

**Definition of done:** CLAUDE.md accurate against shipped code; acceptance criterion 6 closed.

---

## Acceptance criteria → step mapping (brief lines 64–71)

| Acceptance criterion (brief) | Satisfied by | Verified in |
|---|---|---|
| AC1 — both panels render from the same VM instance; a prim change updates both, neither does its own stage sync (line 66) | Steps 2, 6, 7 | Step 7 DoD |
| AC2 — no full-tree rebuild on single-prim changes; expansion/selection survive unrelated add/remove/rename without the tick-replay side-table (line 67) | Steps 3 (reconciler+IDs), 5 (binder), 6 (side-table deletion) | Step 3 tests + step 6 DoD |
| AC3 — all notice marshalling in the VM module; panels: zero locks, zero notice handlers (line 68) | Steps 2, 6, 7 | Step 7 grep assertion |
| AC4 — visibility toggle latency unchanged (direct C++); duplicate/delete still via `theatre_dispatch` (line 69) | Step 4 | Step 4 DoD |
| AC5 — VM public headers compile without pxr; core VM logic unit-testable without a live stage (line 70) | Steps 1 (header compile test), 3 (`ITheatreVmPrimSource` + tests) | Step 1 & 3 DoD |
| AC6 — CLAUDE.md corrected: RTTI rationale, MVVM claim, stale Python scripts location (line 71) | Steps 0 (Python location) and 9 (RTTI + MVVM) | Step 9 DoD |

---

## Risk register — checkpoints and rollbacks

**RISK-1 (highest): diff-reconciliation quality in practice (step 3).**
The de-risk verdict says notices support diffing, but reconciler *matching quality* (duplicate
names, ordinal drift, big mixed batches) is only provable against real editing patterns.
- *Checkpoint (end of step 3):* run the scripted soak (agent atomics: `add_asset`, `duplicate`,
  `delete`, rename via dispatch, payload toggles, take loads) and measure (a) % of structural
  batches that degrade to `StoreReset`, (b) ID-preservation rate across renames, (c) reconcile
  time at the ADR-08 budgets. Gate: <5% unexpected `StoreReset` on the scripted suite; hint-based
  renames preserve IDs 100%.
- *Rollback that does NOT breach the contract:* the contract already contains the degraded mode —
  a reconciler that gives up on a subtree emits `NodeRemoved(root)` + `NodeAdded(subtree)` or, at
  worst, `StoreReset` — and per the R8 ruling even a `StoreReset` runs the two-pass match, so the
  degrade costs record granularity, not ID survival. Views must handle those anyway (stage open
  does). So if matching proves
  worse than expected we ship phase 1 with coarser batches (today's UX, minus the bugs, plus the
  threading/identity/two-panel wins) and improve matching behind the same delegate — **no panel
  changes, no contract rev**. This is the designed-in escape hatch and the reason R1 fixes the
  vocabulary, not the granularity.

**RISK-2: LoadUsdStage re-entrancy fix insufficiency (step 2).**
`GIsSlowTask` gates the dialog-pumped tick (the verified mechanism), but some other engine path
could pump Slate without a slow task.
- *Checkpoint:* step-2 stress + the permanent `check(!GIsSlowTask)`/`bInDrain` tripwires.
- *Fallback:* the `bInDrain` latch already makes any nested pump a no-op, and the store→actor
  call cycle no longer exists structurally (ADR-05 layer 3); worst case is a one-frame-late
  update, not a crash. If a novel pump path is found, add its condition to the gate — one
  function, no architecture change.

**RISK-3: behavior-parity regressions in the stage outliner (step 6).**
Many micro-interactions (root default expansion `TheatreUsdStageTreeView.cpp:810-827`,
scroll-into-view expansion walk `:593-603`, add-child placeholder flow `:634-658`).
- *Checkpoint:* side-by-side manual QA script against a pre-migration build; the legacy VM is
  deliberately kept until step 8 so a per-widget revert is a small diff, not a branch rollback.

**RISK-4: missing `theatre_py` atomic for a routed op (step 4).**
- *Checkpoint:* atomic inventory at step-4 start (define/delete/duplicate/rename against the
  external repo). Missing ⇒ scoped `python-engineer` ticket; `Request*` for that op ships
  disabled (`CanExecute` false) rather than blocking the step.

**RISK-5: R3 ratification changes the second consumer late.**
- *Mitigation:* step 7 is the only consumer-specific step and both candidate panels use the same
  flat-list binding; the contract and steps 1–6 are identical either way. Decision needed before
  step 7 starts, not before the project starts.

---

## Sequencing summary for the orchestrator

```
ratify R1,R2,R8 (contract, identity, reset semantics) ─┐
step 0 (docs)                                          ├─→ step 1 → step 2 → step 3 → step 4 → step 5 → step 6 ─→ step 8 → step 9
ratify R3 (second consumer) ───────────────────────────┼──────────────────────────────────────→ step 7 ──↗
ratify R4 (scale) ─────────────────────────────────────┘ (needed by step 3's perf gate and step 8's QA pass)
```

Disciplines: `unreal-engineer` (steps 1–8), `python-engineer` (only if RISK-4 fires),
`qa-engineer` (steps 3, 6, 7, 8 gates), `code-reviewer` (every step; special attention to steps
2–3 threading and identity), `docs-writer` (steps 0, 9).
