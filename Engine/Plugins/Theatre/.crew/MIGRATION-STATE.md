# Outliner MVVM Migration — State Ledger

Rewritten after every completed step. Sufficient to resume without any transcript.
Reconciled forensically 2026-07-22 (~10:00 IST) after three session-limit kills of prior
orchestrators (transcripts lost, no prior ledger). Authoritative plan/design:
`.crew/design/03-migration-plan.md`, `02-architecture.md` (R1–R8 ratified; R3 = `STimelineOutliner`),
`01-usd-notice-diff-derisk.md`.

**Build state:** GREEN — verified 2026-07-22 ~10:15 IST: UBT `UnrealEditor Win64 Development
-Plugin=<ABSOLUTE path to Theatre.uplugin>` → "Target is up to date, 0 actions, Result: Succeeded",
i.e. all current sources (incl. steps 2–4 code) were compiled by the killed runs' last successful
build and nothing changed since. NOTE: the `-Plugin` path MUST be absolute — the migration plan's
relative form fails instantly (UBT resolves it against `Engine\Source`, DirectoryNotFoundException);
run from `C:\dev\UnrealEngine`. Automation tests: **35/35 PASS** (2026-07-22 ~10:30 IST)
via `UnrealEditor-Cmd.exe <TheatreEditor.uproject> -ExecCmds="Automation RunTests Theatre.Vm; Quit"
-unattended -nullrhi`. First-ever execution of the suite. Count correction: source has 35 test
macros, not 36 as previously recorded (off-by-one in the forensic read; verified by grep of
IMPLEMENT_SIMPLE_AUTOMATION_TEST + log Result={} count). Suites: Reconciler, SessionOps, Store,
StructuralOps — zero failures, incl. rename-hint remap, copy+delete-reparent, same-stage reset
identity preservation, epoch semantics, reentrancy FIFO, cascade-bound spill.
**Step-4 checkpoint review: PASS-WITH-NITS** (2026-07-22, full-tier code-reviewer over all steps
2–4 + Actions move + !GEditor guard). Step 5 unblocked. Findings & disposition (fixes applied
directly by main session, 2026-07-22):
- F1 MAJOR CONFIRMED — case-insensitive `AddUnique` path dedupe in `ResolveLivePaths`
  (StructuralOps) could silently drop `/world/Foo` vs `/world/foo` from batch delete/duplicate.
  **FIXED**: case-sensitive `ContainsByPredicate` dedupe. Was merge-blocking.
- F2 MAJOR CONFIRMED (latent) — pointer into `PathToId` dereferenced after `RemapSubtreePaths`
  mutates the map (Reconciler cross-parent move path). **FIXED**: value copied to local before
  the mutation; all later uses go through the local. Was merge-blocking.
- F3 MINOR — session/structural ops during the stage-swap window author old-tree paths against
  the new stage. **FIXED**: all five op internals now refuse when `bTornDown || AttachState !=
  Live` (test-safe: test attach path stores Live via ApplyResolved).
- F4 MINOR CONFIRMED — `TeardownInternal` left store half-alive. **FIXED**: clears
  StageActorPtr/AttachedStage/bHasAttachedStage/Tree/Selection; op gates make post-teardown
  authoring impossible.
- F5 — listener-destruction UAF is byte-for-byte Epic's own accepted pattern; RECORDED, no action.
- F6 — slow-task gate confirmed STRUCTURAL (not a timing hack); residual (modal pumping Slate
  outside a slow-task dialog) **documented in a comment** at the gate.
- F7 nits — **FIXED**: ASCII-explicit `IsValidPrimName`; Mihira copyright on 3 public headers.
  Deferred by reviewer's own note: FTheatreVmBinding private ctor (step 5), PayloadJson
  aggregation doc, friend-gating (harmless).
- Reviewer's reconciler coverage-gap list (6 items, none blocking) recorded for the step-5/7 QA
  matrix — notably: pass-2 identity-theft outcome unpinned, ordinal pairing at 20+ siblings,
  unbounded recursion depth, cross-parent hint to unmaterialized parent (goes live at step 5).
**Post-fix verification: GREEN** (2026-07-22): rebuild compiled all touched files clean; full rerun
35/35 pass, 0 failures. Steps 2–4 are now DONE + REVIEWED + VERIFIED. Step 5 dispatched
(sonnet-tier unreal-engineer worker per ratified tiering — binder wiring named mechanical in the
lead's ruling; subtle ADR-06 §B/M5 semantics inlined verbatim in the worker prompt to compensate;
step-7 checkpoint review covers the result).

**Review gates:** steps 0–1 reviewed (approve-with-nits). **Nothing written since has been
code-reviewed.** The step-4 checkpoint must cover ALL of steps 2–4 (~4,900 lines: sync 1,001 +
reconciler 966 + tests 2,568 + session/structural ops + prim source) plus the off-plan Actions move.

| Step | Status | Evidence |
|---|---|---|
| 0 — CLAUDE.md Python-location fix | **DONE + reviewed** | `CLAUDE.md` "Python Scripts" section correctly names external `theatre_py` repo / `THEATRE_PY_API` |
| 1 — contract headers + R6 flip | **DONE + reviewed** | `TheatreVmTypes.h`, `TheatreUsdStageVm.h`, `TheatreVmBinding.h` exist, Core-only includes; tag interface at `...ViewModels\Public\Widgets\TheatreUsdTreeViewItem.h`; ViewModels.Build.cs: `TheatreUsdOutliner` removed, `Theatre` added; Outliner.Build.cs: public dep on ViewModels; Theatre.Build.cs: no `TheatreUsdOutliner`; `Tests\TheatreVmPublicHeadersCompileTest.cpp` exists |
| 2 — sync skeleton | **CODE-DONE, UNVERIFIED, UNREVIEWED** | `TheatreUsdStageSync.{h,cpp}` — all 20 declared methods defined; listener/collector/drain/state machine/`GIsSlowTask` gates present; module cpp wires store singleton + `Teardown`. Live DoD (slow-task stress, drain-per-batch) never executed |
| 3 — reconciler + identity | **CODE-DONE, UNVERIFIED, UNREVIEWED** | `TheatreVmReconciler.{h,cpp}` complete (hint remap, two-pass matching, B1 full-tree reset path); `TheatreVmPrimSource.h` interface; `TheatreUsdPrimSource.cpp` implements it (`final : public ITheatreVmPrimSource`, line 38); **36 automation tests** covering the full plan matrix incl. reentrancy, cascade-bound spill, epoch semantics. Tests never run; RISK-1 soak checkpoint never run |
| 4 — mutation routing | **CODE-DONE, UNVERIFIED, UNREVIEWED** | `TheatreVmSessionOps.cpp` (echo suppression), `TheatreVmStructuralOps.cpp` (`delete_prim`/`define_prim`/`duplicate` dispatch); `RequestRename` ships disabled per RISK-4 — consistent with the missing `rename_prim` atomic |
| 5 — tree binder | **DONE + tested** (2026-07-22, sonnet worker) | `TheatreVmTreeBinder.{h,cpp}` + 7 binder tests in `TheatreUsdOutliner`; `FTheatreVmBinding`/`CreateBinding` fully implemented (private ctor + friend, RAII, M5 FIFO-deferred hold release, refcounted hold union); +1 reconciler edge test (hint-into-unmaterialized-parent). 43/43 green, 0 failures. **Recorded deviations (accepted by lead-proxy, step-7 review must check):** (a) production stays EAGER — hold union has no consumer yet; AddSubtree untouched because all 35 frozen tests depend on eagerness; laziness is a later phase (two-way door, within R4 budgets; caveat documented in TheatreVmBinding.h). (b) Binder core logic takes injected callbacks so it's headless-testable (InstallForTest is Private to ViewModels). (c) Worker used test host `C:\dev\_theatre_vm_testhost\TheatreVmTests.uproject` claiming TheatreEditor.uproject loads no plugins — contradicted by main session's own 35/35 runs via TheatreEditor.uproject; both hosts green, unresolved but immaterial. |
| 6 — stage outliner adoption | **DONE + verified headless** (2026-07-22, sonnet worker) | 4 TheatreEditor files, net −468 LOC. All planned deletes executed (locks, tick drain, delegate lambdas, expansion side-table+replay, PostUndoRedo hook, path-walking lookup). Build green; 43/43 green (testhost project); grep assertions all zero (locks/pxr/FScopedUnrealAllocs/notice bindings). **Deviations for step-7 review:** (a) new `FTheatreVmStageTreeRow` replaces the ITheatreUsdTreeViewItem cast-dispatch (off-limits module unchanged); (b) ONE renamed narrow guard `bIsPushingSelectionToViewport` kept — USelection carries no provenance and a literal provenance-only design re-enters the store's mid-broadcast ensure trap on every tree click; default-expand path kept presentation-only for the same reason; (c) prim-count subtitle now unfiltered category-child count — legacy Xformable schema-inheritance filter inexpressible on FNodeSnapshot → TICKET: consider `bIsXformable` snapshot bit; (d) zero-caller dead scaffolding dropped (OnSetCollapsingPreference, PrimType column, etc.); (e) worker ran read-only `git diff --stat` twice despite no-git constraint — recorded. IN-EDITOR PARITY CHECKLIST pending (lead): bidirectional viewport selection, toggle feel, visual expansion survival on rename, default-expand-once, slow-task stage switch, OnAddChildPrim dispatch flow. |
| 7 — timeline adoption (R3: `STimelineOutliner`) | **DONE + verified headless** (2026-07-22, sonnet worker) | STimelineOutliner.{h,cpp} + TheatreTimeline.Build.cs (+ViewModels dep). Direct flat binding (`CreateBinding("TimelineOutliner")`, no tree binder — validates view-agnosticism); resolve-once path→ID map, liveness via FindNode, camera via FNodeSnapshot::bIsCamera (existed as designed — zero API gaps), live updates via OnBatch (Renamed/Moved/Removed/StoreReset → rebuild). Take-list machinery untouched. Build green, 43/43 green, greps clean (no GetPrimAtPath/IsCameraPrim/pxr). **Recorded decision (two-way):** StoreReset clears the path→ID cache before rebuild — prevents permanently-dangling rows after stage swap at the cost of a few redundant ResolveByPath calls on same-stage resets; reasoning documented inline. In-editor checklist items 1–5 recorded by worker (cross-panel rename liveness, delete/reappear, camera filters, StoreReset flicker, take-button end-to-end). |
| 8 — legacy deletion + prune | **DONE** (2026-07-22, sonnet worker + main session) | Deleted (verify-then-delete, all zero functional refs): `TheatreUsdPrimViewModel.{h,cpp}`, `TheatreUsdTreeViewItem.h` (tag interface — died rather than moved; FTheatreVmTreeItem never derived it), `STheatreUsdTreeRow` template, `TheatreTraverseStage.{h,cpp}` (+ its dangling include in TheatreEditor.cpp — flagged constraint exception, correct). KEPT with reasons: `FTheatreUsdTreeViewColumn` (declared in kept base template) + `FTheatreSharedUsdTreeData` (instantiated by base Construct). `Theatre.Build.cs` duplicate `UnrealEd` removed. Main session finished the plan's dep-prune clause: 6 zero-reference fossils removed from ViewModels.Build.cs (DesktopPlatform, EditorFramework, InputCore, LevelEditor, USDStageImporter, WorkspaceMenuStructure) — rebuild+test verification in flight. Grep assertions: legacy symbols zero, bUseRTTI exactly one hit. Build green, 43/43 ×2 pre-prune. |
| 9 — CLAUDE.md part 2 | **DONE** (2026-07-22, main session) | Module table rewritten (VM store description + view-support role, pointer to .crew/design); RTTI rationale corrected (pxr, not "MVVM framework") with the pxr-containment rule; new Key Patterns rule: panels never touch USD directly — batch/binding reads, split-by-weight mutations, notice-confirmed structural ops. |

**Off-plan finding (needs the step-4 checkpoint review, then ratification-by-record):** the
`Actions/` trio (`TheatreUsdAction`, `TheatreOpenUsdStage`, `TheatreTraverseStage`) was moved
`TheatreUsdOutliner` → `Theatre` (`Source\Theatre\{Public,Private}\Actions\`), API macro swapped
(zero `THEATREUSDOUTLINER_API` hits under Theatre). No plan step or ADR sanctions this — but it is
coherent: `Theatre\Private\Theatre.cpp:19` and `TheatreStatics.cpp:26` include these headers, so
the plan's "zero source references" claim for the Theatre→Outliner edge was factually wrong, and
step 1's dep deletion would not have compiled without the move. Almost certainly one of the two
step-1 errata. **Decision: keep, pending build + checkpoint-review confirmation.** Includes resolve
for all consumers (`TheatreEditor` deps `Theatre`, Build.cs line 47).

**Per-file decisions:** keep everything in `TheatreUsdOutlinerViewModels` as-is pending review —
nothing reads half-written; no rewrites indicated.

## Resume sequence (next actions, in order)

1. UBT build (`Engine/Build/BatchFiles/Build.bat UnrealEditor Win64 Development -Plugin="Engine/Plugins/Theatre/Theatre.uplugin"` from `C:\dev\UnrealEngine`). Fix-forward breaks (sonnet-tier worker).
2. qa: run `Automation RunTests Theatre.Vm` — verify the 36 tests pass, don't assume.
3. code-reviewer checkpoint over ALL of steps 2–4 + the Actions move (full tier) — overdue; must clear before step 5.
4. Steps 5 → 6 → 7 → checkpoint review → 8 → 9 → final review. Rewrite this ledger after every step.

**Step-7 checkpoint review: REQUEST-CHANGES** (2026-07-22, full tier). Core contract conformance,
batch-ordering, lifetime, and both binder ctors all held; blockers are consumer-glue reentrancy +
cache semantics, unreachable by the headless tests. **Blocking step 8 (fixes in progress, main
session, per reviewer's fix directions):**
- F1 CONFIRMED: default-expand echoes into `Binding->SetExpanded` mid-broadcast via STreeView's
  synchronous `OnExpansionChanged` → ensureAlways on every stage attach. Fix: suppress binding
  write-back during binder batch-application (TGuardValue flag checked in HandleExpansionChanged).
- F2 CONFIRMED: `ScrollItemIntoView` expands collapsed ancestors from inside the selection
  broadcast (viewport click → reveal) → same trap. Fix: defer the reveal (one-shot active timer)
  outside the broadcast; genuine view-state, must still reach the binding.
- F3 CONFIRMED (overturns step-7 recorded decision): `ResolvedPrimIds.Empty()` on StoreReset kills
  rename-survival — renamed ShotPrim rows vanish permanently after any same-stage reset (ShotPrims
  holds old path forever; re-resolve misses). Fix: validate entries via FindNode, drop only dead
  IDs (strictly dominates Empty() under R8). SECOND HALF ticketed: ShotPrims/takes key off literal
  old-path strings after rename → takes authored against dead paths; needs Shot-side re-key API
  (`UTheatreShots::HandlePrimRenamed`) — legacy masked this by killing renamed rows instantly.
- F4 HIGH-CONFIDENCE: `NodeAdded` filtered out of timeline relevance → notice-confirmed new prim
  can miss its row until an unrelated event. Fix: include NodeAdded in bRelevant.
Non-blocking, taking now (cheap+correct): M3/F5 false comments in TheatreOutliner.h (prim-count doc,
"safe against lazy subtrees" claim); timeline `MaterializeSubtree` holds per resolved ShotPrim
(free today, mandatory under future laziness).
Laziness-phase prerequisites recorded (F5): ComputePrimCount needs store-side count or holds;
M4 binding ExpandedNodes/holds never pruned for dead IDs.
Owner-confirmation-before-step-8 items: M2 (SelectedActor pinned stale on viewport clicks —
possible parity gap; still needs owner check vs legacy), M6 (/NewPrim under pseudo-root outside
convention), M7 (S-prefix, unchecked GEditor, AddRaw-vs-AddSP).
**Step-7 gate RE-CERTIFIED: PASS-WITH-NITS (2026-07-22).** All four blocker fixes verified on disk
against original failure traces (F1 also removed a latent release-accounting asymmetry; F2's
deliberate guard asymmetry confirmed correct; F3 identity-tracking edge adjudicated correct; F4
verified). Reviewer CONCEDED the MaterializeSubtree "free today" recommendation — acquire-inside-
broadcast trips the ensure (only release has the M5 exemption); deferred to laziness phase, which
must ALSO decide the acquire-ensure store policy (normal consumer pattern once holds matter).
**M5 RESOLVED by main session (2026-07-22):** legacy TheatreUsdPrimViewModel has zero rename/
scroll machinery (grep: no ScrolledIntoView/RenameRequested/OnPrimNameCommitted hits); the inline-
rename-on-scroll pattern lives in Epic's SUSDStageTreeView (engine USDImporter — permanent
reference, not deleted). Step-8 deletion loses nothing. New nit recorded: stacked reveal timers on
rapid selection broadcasts (cosmetic; bRevealPending latch if ever annoying). Reviewer recommends a
2-minute manual ensure-break smoke (stage attach + viewport-click into collapsed subtree) before
the deletion is committed — folded into the lead's in-editor checklist. STEP 8 CLEARED.

## FINAL GATE (2026-07-22): **ACCEPT-WITH-CONDITIONS** — phase 1 code-complete

All six acceptance criteria MET (two with caveats): AC3 caveat = `STheatreUsdLayerStackView` (outside
migration scope, pre-existing) still consumes raw stage-actor notices incl. TBB-thread fire — a
migration candidate, not a regression. AC4 caveat = toolbar duplicate/delete still rides the legacy
module dispatch (adjudicated coherent-interim: R5 means no conflict, but it bypasses the store's
Live-state gate and error surfacing; `RequestDelete`/`RequestDuplicate` have zero production
callers until convergence). Step-8 verify-then-delete verdicts and the dep prune HELD under final
scrutiny; the step-8 "keeps" adjudicated as dead-but-correctly-kept (slim ticketed).
Conditions: (1) CLAUDE.md:193 overstatement — **FIXED** (legacy-bridge exception qualifier added);
(2) lead's in-editor parity pass — OUTSTANDING, see checklist below.

## Ticket list (consolidated, final)

1. `theatre_py`: add `rename_prim` atomic (unblocks `RequestRename`, currently shipped disabled — RISK-4).
2. `theatre_py`: two `gen_theatre_api.py` defects (from step-1 era review).
3. `UTheatreShots::HandlePrimRenamed(Old, New)` re-key API — ShotPrims/takes key off literal path
   strings; after a rename the UI now (correctly) keeps the row alive, so takes can be authored
   against a dead path. Drive from STimelineOutliner's NodeRenamed handling. (Step-7 review F3
   second half.)
4. Converge toolbar duplicate/delete onto store `Request*` ops (needs asset-aware semantics —
   today store uses raw `delete_prim`/`duplicate`, toolbar uses `delete_asset`/`duplicate_asset`)
   OR at minimum add the Live-state gate to the toolbar path. (Final review F2.)
5. Slim `STheatreUsdOutlinerTreeView` base: delete uninstantiable `FTheatreUsdTreeViewColumn`,
   `FTheatreSharedUsdTreeData`, `AddColumn`, `SharedData`, dead fwd-decl; dedupe SHeaderRow
   include. (Final review F3.)
6. Build.cs residuals: `UnrealUSDWrapper`/`Mover`/`AIModule` public+private dup in Theatre.Build.cs;
   `USDStageImporter` fossil in TheatreUsdOutliner.Build.cs. (Final review F4.)
7. `bIsXformable` snapshot bit for prim-count parity (step-6 deviation c).
8. Migrate `STheatreUsdLayerStackView` off raw stage-actor notices onto the VM store (AC3 caveat).
9. Nits: duplicate USDStageActor.h include in TheatreEditor.cpp; empty `ViewModels/Public/Widgets/`
   dir; stacked reveal-timer cosmetic wobble (bRevealPending latch); M2 stale-CurrentlySelectedActors
   broadcast on ViewportSync (needs owner check vs legacy); M6 `/NewPrim` under pseudo-root; M7
   naming/AddRaw nits; M1 static bHasVisibilityAttr read at row construction.

## Post-acceptance defect found & fixed (2026-07-22, during lead's in-editor pass)

**Unity-build FChange ambiguity (latent, masked by adaptive non-unity).** Building the standalone
shell target (`TheatreEditor` → Theatre.exe) failed compiling `TheatreVmReconciler.cpp`:
`'FChange': ambiguous symbol` — TheatreVm::FChange vs the engine's global ::FChange
(transaction system) pulled into the unity TU by neighboring includes. Every migration build ran
the UnrealEditor target, where the adaptive build compiled all working-set files NON-unity — so
"build green" was configuration-dependent and a clean/CI unity build would have failed. Fix:
`using TheatreVm::FChange;` using-declarations (which win unqualified lookup) added alongside the
using-directives in TheatreVmReconciler.cpp, TheatreVmReconcilerTests.cpp,
TheatreVmTreeBinderTests.cpp. TICKET (add to list): CI should build the plugin with unity ON
(no adaptive working-set exclusion) to catch this class.

## Gizmo investigation — RESOLVED (2026-07-22, in-editor pass; user confirmed all working)

Symptom: T/R/S gizmos missing on all selections. **Migration exonerated** — root causes were two
latent SHELL gaps (Programs/TheatreEditor, user authorized edits), exposed/diagnosed via a temp
[gizmo-diag] probe in FTheatreViewportClient::Tick:
1. The client's FAssetEditorModeManager owns PRIVATE standalone USelection sets that nothing fed
   (real asset editors feed them); EM_AssetDefault's FLegacyEdModeWidgetHelper::ShouldDrawWidget
   reads exactly those → GetShowWidget() permanently false. FIX: per-tick signature-compared
   mirror of GEditor's actor/component selection into the mode manager's sets, batched with
   notifications SUPPRESSED (no phantom USelection events reach plugin/bridge listeners).
2. The widget helper's actor-only branch reads the CACHED FEditorModeTools::
   SelectionHasSceneComponent flag, normally refreshed by the very events the mirror suppresses →
   native actors (sky/fog/StaticMeshActors) and filtered-out USD components never drew. FIX:
   compute + SetSelectionHasSceneComponent() directly from the editor selection in the mirror.
Collateral finds fixed along the way: unity-build FChange ambiguity in the plugin (see
post-acceptance defect above — shell target build exposed it); shell comment corrected
("ShouldDrawWidget unconditionally" was false). Note: UE::Widget::WM_None = -1; a diag value of
widgetMode=0 is WM_Translate.
**PENDING CLEANUP (deliberately left at pause):** the TEMP [gizmo-diag] block and the no-op
WM_None re-assert in FTheatreViewportClient::Tick — strip both + rebuild TheatreEditor target
when work resumes. Harmless meanwhile (one log line per selection change).
Shell files modified (user-authorized): TheatreViewportClient.cpp only.

## Laziness-phase prerequisites (before wiring AddSubtree to the hold union)

- Store policy decision: hold ACQUIRE inside a broadcast currently trips the ensure (only release
  has the M5 exemption) — but resolve-then-hold from a batch handler will be the normal consumer
  pattern; either exempt acquire like release, or give panels standard deferral plumbing.
- `STheatreOutliner::ComputePrimCount` must switch to a store-side count or acquire category holds
  (header now carries the warning).
- Timeline should acquire `MaterializeSubtree` holds per resolved ShotPrim (deferred — naive
  in-broadcast acquisition trips the ensure).
- Binding `ExpandedNodes`/hold maps never prune dead IDs (M4) — fine eager, revisit lazy.

## Lead's in-editor checklist (the one outstanding acceptance condition)

Ensure-break smoke first (the two scenarios that used to fire): (a) attach/open a stage with the
outliner panel open; (b) viewport-click a prim inside a collapsed subtree. Then: bidirectional
viewport↔outliner selection (multi-select, root); visibility/payload toggle feel; expansion+
selection survival across rename/resync and root-layer reload; default-expand-once on first open;
slow-task stage switch (tripwires stay armed — a check() fires if the gate regressed); add-child-
prim dispatch flow (`/NewPrim` lands notice-confirmed); timeline: cross-panel rename updates row
label live, delete removes row, camera filters, StoreReset flicker, take-buttons end-to-end.

## Standing constraints

NO git operations. Do not touch `Content/Python/scripts/theatre_tools.json` or
`Source/Programs/TheatreEditor/.../STheatreChipDock.cpp`. R1–R8 frozen. Checkpoint reviews only
(post-4, post-7, final). Model tiering: sonnet for mechanical steps, full tier for core + reviews.
Worker prompts self-contained (inline ADR excerpts + file lists). python-engineer flags theatre_py
changes, never edits that repo.
