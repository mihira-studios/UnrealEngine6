# RUN-STATE — USD re-composition cost (Enter/Exit Shot Design)

Orchestrator run ledger. Tier: HARD. Brief: `.crew/design/12-brief-usd-recompose-cost.md`.
Last updated: 2026-07-30. Target: C:\dev\UnrealEngine\Engine\Plugins\Theatre | Engine = UE 5.8
Status: **PHASE 1 PARTIALLY COMPLETE — HELD AT DECISION GATE. No direction chosen. No implementation started.**

## What is DONE

### Instrumentation BUILT and COMPILED CLEAN (not yet run — no runtime data exists)
New: `Source/Theatre/Private/TheatreRecomposeMetrics.h` / `.cpp` — cvar `Theatre.Recompose.LogTimings` (default 0), RAII `FTheatreScopedRecomposeTimer`, TRACE_BOOKMARKs.
New: `Source/Theatre/Private/TheatreRecomposeHarness.h` / `.cpp` — console commands.
Edited: `Source/Theatre/Private/TheatreStatics.cpp` — 6 sites instrumented (AddAssetToStage, EnterShotDesign, ExitShotDesign, EnterShot, ExitShot).
Edited: `Source/Theatre/Private/Theatre.cpp` + `Public/Theatre.h` — command registration.
Edited: `Source/TheatreUsdOutlinerViewModels/Private/TheatreUsdStageSync.cpp` — cvar `Theatre.Recompose.LogNotices` (default 0), `LogNoticeBatchShape()`, ROOT_RESYNC=YES/no flag, sublayer ADDED/REMOVED/OFFSET logging.
ZERO engine edits. Build: `Build.bat TheatreEditor Win64 Development -Project="Engine/Source/Programs/TheatreEditor/TheatreEditor.uproject"` -> Succeeded, 0 errors/warnings from new files.

CRITICAL DESIGN POINT (do not regress): the timer MUST span the FScopedTransaction destructor. `TheatreExecutePythonCmd` returns BEFORE the rebuild; the notice drain happens at transaction close (UTransBuffer::End -> AUsdStageActor::HandleTransactionStateChanged, USDStageActor.cpp:3782/3790/3792). Timing only the dispatch call measures Python authoring and misses the entire rebuild. Implemented via explicit inner block, not reverse-declaration-order.

### Capture protocol (human must run; no agent can)
1. Launch Theatre.exe, open bb3 shot, let settle.
2. Console: `Theatre.Recompose.LogTimings 1` ; `Theatre.Recompose.LogNotices 1`
3. `Trace.Start cpu,frame,bookmark` (avoids tracing the cold open)
4. `Theatre.MeasureRecompose "" 3 2.0`
5. `Theatre.MeasureRecompose.SetTransform /world/sc01/prp/<prim> 10 0 0` (fast-case control)
6. `Trace.Stop`. Read `Saved/Logs/Theatre.log` + the .utrace.
`-statnamedevents` NOT needed. Fully unattended `-ExecCmds` NOT possible (cvars/trace are launch-settable; no verified console path opens a Theatre stage).

## VERIFIED FINDINGS (orchestrator re-verified each by direct source read)

1. **DIRECTION 1 (persistent hash-keyed asset cache) IS DEAD.** Do not build it.
   - Engine AUTO-PROVISIONS a cache: `SetupAssetCacheIfNeeded` -> `IUsdClassesModule::GetAssetCacheForProject()` (USDStageActor.cpp:3441-3462; USDClassesModule.cpp:657-786).
   - PROOF ON DISK: `Engine/Source/Programs/TheatreEditor/Saved/Config/WindowsEditor/USDCore.ini:5` = `DefaultAssetCache=/Game/UsdAssetCache.UsdAssetCache`.
   - Cache IS consulted on the resync path (USDStageActor.cpp:1416-1425, 155-160).
   - `UnloadAssets` only calls `RemoveAssetReferencer` — releases a reference, does NOT untrack/delete (USDStageActor.cpp:4939, comment at 4935-4939). Cache SURVIVES the resync.
   - Hash keys are CONTENT-ADDRESSED and STABLE for untouched static geometry: `bShareAssetsForIdenticalPrims` defaults true (USDStageActor.cpp:945) -> `GetAssetHashPrefix` returns "" (USDConversionUtils.cpp:2391-2409). No layer identity, no stage id, no timestamp, no session salt in the key.
   - DECISIVE: the expensive USD->MeshDescription conversion runs BEFORE the hash exists. `LoadMeshDescriptions` is the FIRST task (USDGeomMeshTranslator.cpp:1802-1834); hash computed at 592-648; cache-hit early-out `return bIsNew` at 1770 only skips the BUILD tail. A 100%-hit cache CANNOT elide the conversion.
   - Therefore the cache is already warm within a session and the op is slow ANYWAY. The experiment has already been run unknowingly.

2. **VERIFIED HARD FLOOR — engine-side, unfixable without engine edits (which are forbidden).**
   `FUsdInfoCache::RebuildCacheForSubtrees` (USDInfoCache.cpp:2452) runs a WHOLE-STAGE tail UNCONDITIONALLY, from PseudoRootIndex=0, even for a SCOPED resync. Verified by direct read of USDInfoCache.cpp:2508-2541: after the `bIsFullRebuild` if/else, execution always reaches `RecursivePropagateVertexAndMaterialSlotCounts`, `UpdateInfoForPointInstancers`, `CheckForGeometryCache`, `RecursiveQueryCollapsesChildren`, `RecursiveCollectMaterialSlotCounts` over the entire stage. Reads per-Gprim vertex counts and resolves material bindings stage-wide. Asset-cache-immune AND resync-scope-immune.
   `RegenerateLevelSequence()` also fires unconditionally on a sublayer change (bNeedsAnimationReload set at USDStageActor.cpp:1543-1548; called at 1856). Also cache-immune.
   => This CAPS any Theatre-side fix. Size it before committing to anything.

3. **Brief has two factual errors.**
   - `RebuildCacheForSubtrees` is NOT in USDStageActor.cpp. It is `FUsdInfoCache::RebuildCacheForSubtrees`, USDInfoCache.cpp:2452. The call site at USDStageActor.cpp:1781 has no scope of its own.
   - "Theatre configures no asset cache at all" is true-but-inverted: the ENGINE configures one, it is live, and it has not solved the problem.

4. **The existing fast-vs-slow A/B is CONFOUNDED.** `set_prim_transform` has NO C++ call site in the plugin (32 `TheatreExecutePythonCmd` sites; not one of them). So the "fast" case could not have used the same FScopedTransaction path as Enter/ExitShotDesign. It went via the agent bridge / Python console (no transaction => IMMEDIATE-DRAIN branch, USDStageActor.cpp:1374) or via details-panel spinners (UE actor move -> USD write-back, entirely different path). Same DATA, different CODE PATH. Run the 4-cell matrix (SetTransform / MeasureRecompose x with/without `-notransaction`) before trusting it.

5. **RULED OUT:** `UTheatreStatics::RefreshStage` (calls `SetRootLayer` = full cold open) is NOT on the Shot Design path. Verified single call site: a manual "Refresh Stage" toolbar button, TheatreEditor.cpp:1160-1177.

6. **Whole-stage collapse is by construction:** `SortAndCleanPrimsToUpdate` breaks out of its loop on a pseudoroot resync — "Resyncing the root prim automatically means we have to resync the entire stage" (USDStageActor.cpp:1641-1649). PrimsToUpdate collapses to {"/" -> Resync}.

## STILL UNKNOWN — requires a running session, blocks the decision

- KILL SHOT (a): the actual phase split. Structural inference says (D) — cost is in pre-hash USD->UE conversion + whole-stage info-cache walk + component/prim-twin respawn, NOT the elidable build tail. NOT MEASURED. No numbers exist.
- Size of the info-cache bucket as a fraction of total. If it dominates, ALL THREE brief directions are capped and the problem needs re-scoping.
- DIRECTION 3 BLOCKER, unresolved: does AUsdStageActor expose a PUBLIC targeted-update API for Theatre to drive after `FScopedBlockNoticeListening`? If `UpdatePrim`/`ExpandPrim` are private/protected, direction 3 is UNBUILDABLE without engine edits. MUST be answered before direction 3 is costed.
- Whether the notice log shows a scoped resync or `/` for a content-only edit into a pre-declared empty sublayer (the direction-2 premise).

## RECOMMENDED DIRECTION (escalated to user, HELD — not ratified)
Direction 2 (stop mutating the root layer stack; pre-declare the sublayer at open, toggle CONTENT not PRESENCE) is the only survivor of the three. Its ceiling is set by finding 2. Gate: run the capture, size the info-cache + LevelSequence buckets, THEN ratify.

## Constraints (unchanged, non-negotiable)
- No engine edits. Nothing outside `Engine/Plugins/Theatre/`. Engine edits are reverted by resyncs (gamepad workstream lost 2026-07-28/29).
- Do not change the sequence layer layout contract or the skel-binding split.
- Do not implement "gate geometry re-translation" (breaks `load_skel_anim_to_layer`'s payload arc silently).

## Note for whoever resumes
`.crew/RUN-STATE.md` (drag-drop stall workstream) references `TheatreGeomMeshTranslator.cpp` with a hash/memo store as BUILT. That file does NOT exist in the current tree on branch Theatre-3.1.0-Polish. Unverified whether it was reverted, never landed, or lives on another branch. It is NOT in the measurement baseline. Confirm before assuming any Theatre-side translator memo is in play.
