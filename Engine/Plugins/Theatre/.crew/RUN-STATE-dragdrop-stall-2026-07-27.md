# RUN-STATE — Heavy-asset drag-drop stall

Orchestrator run ledger. Tier: HARD. Rewritten after each completed step.
Last updated: 2026-07-27 (memo wrong-seam FIX built 15/15 clean; code-reviewer VERDICT = REQUEST-CHANGES with 1 BLOCKER; loop to unreal-engineer for `!bParsedLODs` gate)
Target repo: C:\dev\UnrealEngine\Engine\Plugins\Theatre | Engine = UE 5.8
Core thesis: UE produces ZERO catalog artifacts; USD composition is single source of truth. Catalog root = T:.

## *** COALESCING FIX = LIVE PASS, BANKED as permanent floor: ~72s -> ~14.5s. REPORTED PAIN FIXED. *** (FScopedTransaction, TheatreStatics.cpp; precond USD.HandleNoticesImmediately==0.)

## MEMO WRONG-SEAM FIX (unreal-engineer) — BUILT, 15/15 tests pass, clean
Cause was: record was a .Then() continuation dropped when terminal task returns bIsNew=false (warm cache = every prior-session import). Fix: TWO record paths in TheatreGeomMeshTranslator.cpp, KEY UNCHANGED.
- bIsNew=TRUE: existing .Then() continuation.
- bIsNew=FALSE (warm): standalone ExclusiveSync backstop task in Context->TranslatorTasks (CurrentTask is private -> can't wrap inline; ExclusiveSync drains AFTER non-exclusive engine link tasks -> cached mesh linked -> read hash/objId/PrimvarToUVIndex/slot-sources). Shared helper RecordLinkedMeshIntoMemo.
- FILTER (was ABORT): keep only slot sources at-or-under RecordedPrimPath (IsUnderOrEqual, /-boundary); silently drop foreign. New tests: WarmCacheRecordHit (store 0->1 on warm, 2nd prim HIT), WarmCacheFilter (foreign instC not recorded, cross-prim HIT correct). cold/non-Theatre/fail-safe/zero-geo/epoch/within-drop-collapse all green.
LIMITATIONS (accepted, safe): warm-LOD assets NOT memoized (LOD ExclusiveSync interleaves -> backstop safe-fails -> re-parse, never wrong; bantrc non-LOD = covered). Warm backstop adds a sub-ms no-op task to cold drops (negligible).

## CODE-REVIEWER GATE (REQUEST-CHANGES) — BLOCKER + all other audited paths PASS
VERDICT: code-reviewer = REQUEST-CHANGES. One BLOCKER, six audited paths PASS.

BLOCKER (cold-path LOD sibling-slot drop → silently-wrong cross-prim material linking): For USD-interpreted-LOD meshes (bAllowInterpretingLODs on + authored `LOD` variantset), the shared mesh's UserData `MaterialSlotToPrimPaths` legitimately contains SIBLING LOD paths (/Parent/LOD0, /Parent/LOD1, /Parent/LOD2). The translated prim is the ACTIVE LOD child (/Parent/LOD0 == RecordedPrimPath), so the subtree filter `IsUnderOrEqual` DROPS the sibling LOD1/LOD2 paths. A later cross-prim LOD HIT then has an incomplete slot map → material-override write-back to non-active LODs silently no-ops. Reachable under normal config: metadata OFF (the serve/record LOD gate at TheatreGeomMeshTranslator.cpp:450-453 only fires with metadata ON and returns before key computation; metadata OFF ⇒ valid key ⇒ record proceeds), bShareAssetsForIdenticalPrims on, instanced LOD source. The COLD path records via the `.Then()` continuation and is NOT safe-failed anywhere (the accepted warm-LOD safe-fail only covers the warm ExclusiveSync backstop via HasRenderableGeometry decline).

FIX DIRECTION (reviewer-recommended, owner = unreal-engineer): gate the whole record block on `!bParsedLODs` in CreateAssets — skip scheduling BOTH the cold continuation and the warm backstop for LOD-interpreted meshes. Matches the already-ratified "LODs are not memoized" stance and closes the cold gap. Preferred over filter-to-LOD-parent-and-rebase (more complex, error-prone).

TEST GAP (route to qa-engineer or fold into unreal-engineer): existing `WarmCacheFilter` uses `CrossPrimTripleBody` = plain reference instances, no LOD variantset, so never exercises sibling-LOD aggregation. Need an authored `LOD` variantset fixture (LOD0/LOD1 meshes), metadata off, cross-prim instanced, asserting either HIT slot map == stock parse OR LODs excluded from store.

PASS (after scrutiny):
  - no foreign leak (filter keeps only at-or-under paths);
  - `/`-boundary logic in IsUnderOrEqual/RebaseSlotPath correct;
  - task ordering (CompleteTasks non-exclusive drain before ExclusiveSync);
  - no double-record/race (bSkipIfAlreadyRecorded);
  - non-Theatre/ineligible inertness (bMemoKeyValid==false gate);
  - cold extra-task cost negligible (one ExclusiveSync no-op per cold Theatre mesh, minor note that ExclusiveSync tasks are isolation barriers — profile first if coalescing win erodes).

STATUS: memo fix NOT yet cleared; blocked pending the `!bParsedLODs` exclusion fix. Live warm-cache drop must WAIT for the corrected build (dropping on the blocked build wastes the drop). Banked coalescing FScopedTransaction floor (~72s→~14.5s) remains the permanent floor and is untouched by this. Instrumentation ([THEATRE-SPIKE] + [THEATRE-DIAG]) still in place; revert only after final live PASS.

## Phase status
| Phase | Description | Owner | Status |
|---|---|---|---|
| BUILD-COALESCE | wrap drop in FScopedTransaction | unreal-engineer | **DONE** + LIVE PASS -> BANKED (floor ~72s→~14.5s, reported pain FIXED) |
| MEMO-FIX | record on warm bIsNew=false + subtree filter | unreal-engineer | BUILT, 15/15 tests pass (BURY per user ruling) |
| REVIEW-FIX | code-reviewer: subtree filter (both directions) + ordering/race/non-Theatre/cost | code-reviewer | REQUEST-CHANGES (1 BLOCKER); memo BURY → fix not needed |
| RE-MEASURE (LIVE) | WARM cache drop bantrc 3x same source + COLD control | user | OPTIONAL sanity-check (user owns execution) |
| CLEANUP | reverts/deletes to baseline + keep coalescing/QW1/mtlx | unreal | **DONE** (mechanism B, working tree, HEAD at 9457e5182c13) |
| PART C | first-build pre-warm (DDC cook) | user->architect | DEFERRED/BANKED |

## Outcomes (FINAL)
**PHASE OUTCOME:** memo/instant-repeat BURIED per user ruling (blocked by unresolved code-reviewer BLOCKER on cold LOD sibling-drop). Coalescing floor (~72s→~14.5s) locked in, verified clean, keeper ONLY. Cleanup executed (mechanism B, no history rewrite). DONE at ~14.5s.

## Parked (preserved for future runs)
- **agent /exec drops** — need mutation-vs-query allowlist to inherit coalescing win (still ~72s on that path); analysis in design/09
- **instant-repeat memo** — fully diagnosed (wrong-seam warm-cache record + !bParsedLODs LOD-exclusion blocker); revivable if re-opened; analysis in design/06, 09, ledger
- **Part C DDC pre-warm** — banked, untouched
- **Design 06/07/08** — shelved; 09. OPS: .bat-wrapper, -Plugin=. PROCESS: no SendMessage.

## Cleanup Phase — EXECUTED (Mechanism B)
**STATE:** CLOSED (DONE) 2026-07-27

**EXECUTED (working tree only; HEAD remains 9457e5182c13; user owns final commit/push):**

*DELETIONS:*
- `Source/TheatreMeshTranslator/` — entire module deleted (10 files)
- `Theatre.uplugin` — removed TheatreMeshTranslator module entry + fixed preceding comma

*REVERTS TO BASELINE 4a08e6e770e4:*
- `TheatreAgentBridge.cpp` — reverted 2 dead batch-scope hunks
- `../Importers/USDImporter/Source/USDSchemas/Private/USDGeomMeshTranslator.cpp` — reverted (pure [THEATRE-SPIKE]/[THEATRE-DIAG] instrumentation)
- `../Importers/USDImporter/Source/USDSchemas/Private/USDGeomPointInstancerTranslator.cpp` — reverted (pure instrumentation)
- `../Importers/USDImporter/Source/USDStage/Private/USDStageActor.cpp` — reverted (pure instrumentation)

*KEPT UNCHANGED (surviving fix + user ruling):*
- `Source/Theatre/Private/TheatreStatics.cpp` — ScopedTransaction include + FScopedTransaction wraps in AddAssetToStage/DuplicateSelected/DeleteSelected (coalescing ~72s→~14.5s floor)
- `Source/TheatreAssetLibrary/Private/AssetLibraryDragDropHelpers.cpp` — QW1 LoadAll/OpenStage removal
- `Source/TheatreAssetLibrary/Private/AssetLibraryDragDropHelpers.h` — QW1 member removal
- `Source/Theatre/Private/Actions/TheatreOpenUsdStage.cpp` — 3 MaterialX config lines (SetRenderContext/SetMaterialPurpose/SetPurposesToLoad) kept per user ruling
- `Source/Theatre/Theatre.Build.cs` — net diff vs baseline empty
- `Source/TheatreAgentBridge/TheatreAgentBridge.Build.cs` — net diff vs baseline empty

**VERIFICATION COMPLETE:**
- Net code diff vs baseline 4a08e6e770e4 = ONLY the 3 keepers (TheatreStatics.cpp, AssetLibraryDragDropHelpers.cpp/.h, TheatreOpenUsdStage.cpp)
- Each reverted file byte-identical to baseline
- Tripwire greps `[THEATRE-SPIKE]`/`[THEATRE-DIAG]` = 0 matches in all code (5 residual under .crew/ are intentional)
- **Build PASSED CLEAN:** 82.27s, Result: Succeeded
- Pre-existing baseline warnings (C5038 TheatreAgentSettings.cpp:7, C4305 TheatreActor.cpp:127) — untouched, not regressions

**OPEN/RECOMMENDED:**
- Optional sanity live-drop to confirm coalescing still yields 1 drain, ~14.5s, full geometry post-cleanup (mesh-translator de-registration changes drop path even though coalescing is independent). User owns execution.

## Next action
**PHASE DONE.** All cleanup executed (mechanism B — working tree only, no history rewritten). Coalescing floor (~72s→~14.5s) locked in and verified clean. User owns final commit/push. Parked items (agent /exec mutation-vs-query allowlist, Part C DDC pre-warm, instant-repeat memo revival) preserved in design/09 for future runs.
