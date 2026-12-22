# 76 - B1 research: what lifts out of `UTheatreGenAnimBaker` into `UTheatreShotSimSession`

Status: READ-ONLY research for B2 (doc 75 row B1). Nothing was built, run or edited. All line numbers were re-read on
2026-10-08 against the CURRENT working tree (post-P0a, uncommitted). "Baker" = `Source/Theatre/Private/Blocking/TheatreGenAnimBaker.cpp`
(2381 lines); "Common" = `TheatreGenAnimBakeCommon.{h,cpp}`; "Hdr" = `Public/Blocking/TheatreGenAnimBaker.h` (131 lines).
Everything below is on the game thread; nothing in the baker is thread-aware (section 4).

Verdict up front: the lift is mostly mechanical, but (a) the 0.001 cm gate as worded in 66/75 ("old baker in-process") cannot
be run once the old code is replaced, (b) the solver fingerprint and the `IsBaking()` / `GetActiveTakePath()` contract are
load-bearing public behaviour that a refactor can break silently, and (c) 66's "ActivateTake + verify move with the session"
should NOT be done in B2. Sections 6 and 7 carry the recommendations.

---

## 0. 66's line citations vs the current file

| 66 / 75 cites | Now | Note |
|---|---|---|
| `Baker.cpp:328` FFixedStepClock member | `:328` | unchanged |
| `:1110` Clock.Engage | `:1110` comment, call `:1111` | |
| `:342` commit guard | `:342` (`bCommitted`) | unchanged |
| `:1504-1510` alignment assert | `:1503-1517` (check `:1507-1511`) | +1..3 |
| `:1480-1486` off-dt abort | `:1481-1487` | +1 |
| `:108-109` settle constants | `:108-109` | unchanged |
| `:2262` ActivateTake | `:2263` | +1 |
| `:2289-2345` verify wiring | `:2286-2377` (AwaitResync + Verifying) | wider than cited |
| `:742` spikes-as-harness text | `:743` | +1 |
| `:456-460` proxy/driver resolution | `:454-463` (fingerprint) and `:944-952` (StartBake) | two copies, see 3 |

---

## 1. Pieces to lift, with file:line and call sites

Legend: LIFT = generic, moves to the session. ADAPT = take-specific, stays in the baker adapter. SPLIT = both inside one function.

| # | Piece | Where (Baker unless noted) | Callers / call sites | Verdict | Notes for B2 |
|---|---|---|---|---|---|
| 1 | Fixed-step clock: `FFixedStepClock Clock` member | member `:328`; `Engage(R->Dt)` `:1111`; `Restore()` only via `StopSimulation` `:1297-1301`; class in Common `.h:115-139`, `.cpp:344-379` (`GEngagedClock` `:319`, unload guard `:323-337`) | `StartBake :741` (refuses if `IsAnyEngaged`) and `:1111`; `StopSimulation :1289` (called from `Abort :1312`, `Finish :1323`, Finalize `:2043`) | LIFT (class stays in Common) | Restore happens on EVERY exit path only because all paths funnel through `StopSimulation`: Abort, Finish, Finalize's first line `:2043`. Note it is restored BEFORE the file work (`:2042` comment), so the cache write runs on real time. Destructor also restores (`.cpp:339`). Session must keep that ordering: clock released before write sequence. |
| 2 | Clock engage ordering relative to other setup | `:1110-1138` | `StartBake` | LIFT | Order is: engage clock -> init OffDt counters `:1116-1119` -> `Phase=AwaitSpawn` -> `Run=R` -> bind post-tick `:1123` -> add core ticker `:1124` -> `BindCancelEvents :1125` -> undo barrier `:1130-1134` -> log -> progress 0.02. `Run = R` precedes hook binding so a cancel delegate firing immediately sees a live Run. |
| 3 | Spawn gate: first frame already on the fixed step | `:1916-1930`; predicate `IsCurrentFrameOnFixedStep` Common `.cpp:381-386`; `GSpawnGateMaxFrames=30` `:118` | `OnCoreTick` AwaitSpawn | LIFT | Spawn is from the core ticker (after the world tick), so the proxy's first tick is the NEXT frame with the same fixed delta. Hooking this anywhere else changes which world tick is tick 0 (see 4.2). |
| 4 | Pre-roll | steps `:1024` (`max(1, round(0.5/dt))` = 36 at 72 Hz); hold-in-place = no move request until `Step==0` `:1491-1493, :1520-1565`; `GPreRollSeconds` `:107` | `OnWorldPostActorTick` | LIFT the counting (`Step = Tick-(PreRoll-1)` `:1489-1490`); ADAPT what happens at step 0 (RequestPolylineMove etc.) | `t=0` is the state after the LAST pre-roll tick and that same post-tick records frame 0 AND issues the move request (`:1499-1547`: record first, move second). Do not reorder. Pre-roll length is part of the fingerprint (`:447`). B3 changes the range; the gate needs a "legacy range" switch (pre = 0.5 s, post = settle) in the session API from day one. |
| 5 | Settle | `:1648-1662`; `GSettleSpeedCmS/GSettleSeconds` `:108-109`; `SettleSteps` `:1025`; `EndStep` rounds UP to the next stage frame `:1655` | `OnWorldPostActorTick` | SPLIT: end-of-range condition + frame rounding LIFT; "goal action done + speed < 0.5 for 0.5 s" is a Character-driver predicate (ADAPT, becomes the driver's `IsSettled`) | `StillSteps` counter and `bGoalDone` live in `FSimRun :271-273,:268`. 66 6.2 wants "every member below speed AND no montage/ragdoll/get-up": generalising this is B3, not B2. B2 must keep the N=1 predicate bit-identical. |
| 6 | Step-alignment assert | `:1503-1517` (`if (S.Frames.Num() != Step / GSubsteps) PendingAbort`) ; end-of-run recheck `:2055-2061` (`LastStep == (NumFrames-1)*GSubsteps`) | `OnWorldPostActorTick`, Finalize | LIFT (recorder cadence check: k = substeps) | Capture cadence is `Step % GSubsteps == 0` `:1503`. Both checks must stay (one aborts live, one is the pre-write guard). |
| 7 | Off-dt abort | `:1481-1487`; `FOffDtCounter` Common `.h:96-107`, `.cpp:304-314` (1e-6 s tolerance, counts never discards) | `OnWorldPostActorTick`; counters armed `:1116-1119`; spikes also use it | LIFT | Pre-roll ticks included. Abort is DEFERRED: it sets `R.PendingAbort`, never calls Abort from inside the world tick (see 8). `GetDeltaTime` isn't consulted; the hook argument `DeltaSeconds` is. |
| 8 | Ticker-deferred abort | `PendingAbort` member `:341`; set at `:1476, :1484, :1509, :1543, :1428, :1668`; consumed `:1897-1906` in `OnCoreTick` (`R.RunIndex>0` -> `AbandonRerun`, else `Abort`) | world post-tick -> core ticker | LIFT | Reason: destroying the proxy / restoring the clock from inside the world tick is unsafe. Also the post-tick early-outs when `PendingAbort` is non-empty `:1460`. `AbandonRerun :1887-1895` is determinism-re-run specific (diagnostic never aborts the real bake). |
| 9 | Cancel bindings | `BindCancelEvents :1146-1195`, `UnbindCancelEvents :1197-1217`, `OnCancelEvent :1219-1247`; handles `:358-367` | bound at `:1125`, unbound in `Finish :1324`; `CancelBake :1249`; `Deinitialize :546-549`; `Hdr :110-113` | LIFT | Seven sources: `FEditorDelegates::MapChange`, `PreBeginPIE`, `FWorldDelegates::OnWorldCleanup` (filtered to Run->World), `FCoreDelegates::OnEnginePreExit`, `UTheatreTimeline::OnShotLoaded`, `OnShotUnloaded`, and on the stage actor `OnStageChanged` / `OnActorDestroyed`. The last two + the shot ones are GenAnim/shot-specific: they bind to `Run->StageActor` and the Timeline, so the session needs them as "the session's world/stage/shot" not "the take's". All lambdas capture `TWeakObjectPtr<Self>`. `OnCancelEvent` branches on phase: AwaitResync/Verifying = only the verify stops (`:1225-1240`); `bCommitted` = ignored with a warning (`:1241-1245`); else Abort. |
| 10 | Commit guard | `bCommitted` `:342`; set `:2161`; read `:1241`; `check(!Run->bCommitted)` in `Abort :1311` | Finalize; `OnCancelEvent` | LIFT the flag + the refusal; ADAPT where it is set | Set AFTER the last refusal ("the take's shot is still the loaded shot" `:2153-2160`) and BEFORE `new_gen_anim_cache_path` (the reservation creates the version dir `:2165`). From there failures go through `Finish(false,...)`, never `Abort` (the `check` would fire). |
| 11 | Solver fingerprint (public) | `TheatreGenAnim::ComputeSolverFingerprint` `:376-477`; inert-CVar rule `:402-444`; constants it reads `:104-118`; decl Hdr `:43` | `TheatreGenAnimTake.cpp:935` (SOLVER_DRIFT badge), `StartBake :1028`, `record_gen_anim_bake` kwarg `:2222` | LIFT (to the session / its own file) but KEEP the signature and output BYTE-IDENTICAL | See section 3.3: it is not "baker state", it is the semantic version of everything a take bake depends on. |
| 12 | Proxy spawn | `SpawnConfiguredProxy` Common `.cpp:112-179`; baker call `:1951-1961`; surrounding: `FMath::RandInit(0x7EA7)` + `SRandInit` `:1949-1950`, `GAllowActorScriptExecutionInEditor` window `:1957-1961`, live-proxy count==1 `:1972-1991`, `SetForcedLOD(1)` `:1992-1995`, forced gait `:1997` | OnCoreTick AwaitSpawn; spikes use `SpawnConfiguredProxy` too | SPLIT: gate/seed/script-window/LOD/leftover check LIFT; spawn params (feet, yaw, speed, ground-ignore) ADAPT | `LiveProxies != 1` `:1978` is hard-wired for N=1 and will fail for islands (flag for later, fine for B2). Stray-proxy refusal at StartBake `:775-792` is the same assumption. |
| 13 | Proxy teardown | `DestroySimProxy :1265-1286`; `StopSimulation :1289-1303` | Abort, Finish, `AbandonRerun`, run-done `:2028`, Finalize `:2043` | LIFT | Unbind `OnRequestFinished` BEFORE destroy (aborting a move fires it); `SetForcedGaitIndex(-1)` before destroy. `OnPathFinished` is bound per proxy but takes only `(FAIRequestID, Result)` `:1410`, so with >1 proxy it cannot tell which member finished: islands will need per-member bindings. Not B2. |
| 14 | Sample capture | `CaptureSourceFrame` Common `.cpp:295-302`; call `:1512`; `RecordedMesh` `:1513-1516` | OnWorldPostActorTick; read-back spike | LIFT (generic recorder; stays in Common) | Captures component transform + component-space + bone-space per frame, every 3rd step. `RecordedMesh` is compared to `Cal.SourceMesh` at Finalize `:2062` (ADAPT). Also records `Root/SpeedCmS/Gait/Leg` EVERY step `:1499-1502` (these drive the gate CSV). |
| 15 | Cache write | `:2164-2211`: reserve (`animlib.new_gen_anim_cache_path` `:2172`), `TheatreGenAnim::WriteCache` `:2195`, `AssertCacheJoints` `:1824-1864` (pxr, `FScopedUsdAllocs`) `:2203` | Finalize | ADAPT (stays) | GenAnim cache format + Python handler. Route C2 re-homes it later. |
| 16 | Record + activation | record `:2213-2249` (`animlib.record_gen_anim_bake`, `activate:true`); `RefreshProjection :2261`; `ActivateTake :2263` | Finalize | ADAPT (stays) - **contradicts 66 section 10 table row for Baker** | See 6.2. Failed activation after a good record = "baked but NOT activated", `Finish(true,...)` `:2264-2270`, never rolled back. |
| 17 | Verify / determinism | determinism re-run: `NumRuns=2` `:810`, Run 1 in the same `OnCoreTick` machine (`RunIndex` `:2029-2033`), `CompareRoots :1796-1820` (gate `GDeterminismGateCm=0.001` `:115`), result into `Warnings` `:2050`; post-bake verify: `AwaitResync :2286-2317` -> `StartReadbackVerify :2346` (Common) -> `Finish` | Finalize, OnCoreTick | determinism: LIFT (it is the D12/D14 diagnostic every Route island needs: "root only, <= 0.001 cm"); readback verify: ADAPT | The re-run re-SOLVES from the same snapshot `:1931-1942` and re-seeds RNG `:1949` before its own spawn. |
| 18 | Undo barrier | `:1130-1134`, popped once in `Finish :1325-1329` | StartBake/Finish | LIFT | `GEditor->Trans->SetUndoBarrier()`; `FTheatreGenAnimSnapshotChange::HasExpired` (`TheatreGenAnimEdit.cpp:265-275`) depends on `IsLocked` while a bake runs. |
| 19 | Hard cap | `HardCapSeconds = 2*Predicted + 10` `:1027`; check `:1664-1671` (an ABORT); wall stall guard `GStallWallSeconds=15` `:117`, `:2009-2019` | | LIFT, but B3 CHANGES it (66: `last + 15 s`, keep samples, warn, NOT abort) | B2 must keep the OLD cap/abort so the gate compares like with like; make it a parameter, flip in B3. |
| 20 | Progress | `BroadcastProgress :612-617`; fractions `0.02/0.05/0.88/0.93/0.96/0.97/1.0` at `:1137,:2004,:2163,:2214,:2252,:2281,:1346`, sim fraction `:1672-1682`; accessors `:567-610` | card, timeline section, subsystem | SPLIT: phase/fraction plumbing LIFT, numbers ADAPT | Accessors read `Run->Sims[0]`, `Run->PredictedSeconds`, `Run->Dt`. |
| 21 | Finish | `:1316-1348` | all terminal paths | LIFT | Order matters: `StopSimulation` -> `UnbindCancelEvents` -> pop undo barrier -> remove ticker -> **`Run.Reset()`** -> log END -> progress 1.0 -> `OnBakeFinished`. Consequence: inside `OnBakeFinished` handlers `IsBaking()` is already FALSE and `GetActive*` return idle values. `TheatreGenAnimEditorSubsystem::HandleBakeFinished` (auto-play) relies on that. |

---

## 2. Every caller of the baker's public API

Public surface (Hdr): `StartBake` `:73`, `IsBaking` `:75`, `GetActiveTakePath` `:76`, `GetActiveFraction/Phase/ElapsedWallSeconds/SimSeconds/PredictedSeconds/DrivenPolyline` `:83-97`, `CancelBake` `:104`, delegates `OnBakeProgress :106` / `OnBakeFinished :107`, free `TheatreGenAnim::ComputeSolverFingerprint :43`, `FTheatreGenAnimBakeOptions :46`. The two delegates are `UE` multicast (non-dynamic): binders use `AddUObject`.

| Caller | File:line | API used | Why it matters to the lift |
|---|---|---|---|
| Console `Theatre.GenAnim.Bake <take> [verify]`, `.Cancel` | Baker `:489-533` (static `GetBaker :484`) | `StartBake`, `CancelBake` | Registered in the baker file; keep them there (adapter). |
| CVar `Theatre.GenAnim.Bake.VerifyRootDeterminism` | Baker `:92-97`, read `:809` | - | Also named in the fingerprint inert list `:435`. If the CVar moves/renames the inert line must follow. |
| Timeline shot-leave guard | `TheatreTimeline.cpp:1027-1036` (`CanLeaveCurrentShot`) | `IsBaking`, `GetActiveTakePath` | Also the "shot unloaded" backstop `:1176-1182` assumes this guard exists. |
| Edit lock | `TheatreGenAnimEdit.cpp:539-548` (`Edit::IsLocked`) | `IsBaking`, `GetActiveTakePath` | Used by `:139, :167, :275, :328` (deferral queue, undo `HasExpired`, snapshot-change lock) and by the card (`STheatreGenAnimCard.cpp:769,1460,1520`). |
| ActivateTake carve-out | `TheatreGenAnimTake.cpp:994-1003` | `IsBaking` (via `IsLocked`), `GetActiveTakePath() == TakePrimPath` | HIDDEN COUPLING: the baker's own activation passes the lock only because `GetActiveTakePath()` still equals the take at that moment (Run is alive until `Finish`). If the session reports a different "active" key (island id, GUID) or clears it before activating, ActivateTake refuses with "refused: ... fake time" and every bake ends "baked but not activated". |
| Fingerprint drift | `TheatreGenAnimTake.cpp:935` | `ComputeSolverFingerprint` | Compared as a plain string against `bake:solverFingerprint` `:938`. |
| Prune guard | `TheatreGenAnimConsole.cpp:120-125` | `IsBaking`, `GetActiveTakePath` | |
| Editor subsystem | `TheatreGenAnimEditorSubsystem.cpp:189` (`InitializeDependency<UTheatreGenAnimBaker>`), `:201-207, :235-238` (delegates), `:265`, `:654-670` (`StartBakeAndPlayWhenDone` -> `StartBake`, sets `PendingAutoPlayTakePath` AFTER a successful start), `:1007-1011` (`IsBaking`, `GetActiveTakePath`, `GetActiveDrivenPolyline` for the live path preview), `:443-460` (waits for first `OnBakeFinished(true,true)` of THAT take) | all | Module `TheatreGenAnimEditor`. Subsystem init order is enforced only by `InitializeDependency`; a new session subsystem that the baker depends on must be declared the same way (baker `Initialize :539` is currently empty). |
| Card | `STheatreGenAnimCard.cpp:9, :344-359, :1420-1440, :1578-1587` | `IsBaking`, `GetActiveTakePath`, `GetActiveFraction`, `GetActiveSimSeconds`, `GetActivePredictedSeconds`, `GetActiveElapsedWallSeconds`, `CancelBake`; start via the editor subsystem `:1563, :1599` | Pull-every-paint accessors; must stay cheap. |
| Timeline section widget | `STimelineGenAnimSection.cpp:6, :159-178` | `IsBaking`, `GetActiveTakePath`, `GetActiveFraction` | Module `TheatreTimeline` (a different module: the header must stay `THEATRE_API`-exported and include-stable). |
| Spikes (DEPRECATED, must compile) | `TheatreGenAnimBakeSpike.cpp`, `TheatreGenAnimReadbackSpike.cpp`, `TheatreGenAnimSolveSpike.cpp` | NONE of `TheatreGenAnimBaker.h`. They depend ONLY on `TheatreGenAnimBakeCommon.h` (`GatherCharacterComponents`, `SpawnConfiguredProxy`, `RequestPolylineMove`, `FFixedStepClock` incl. `GRecordClock` `:609`, `IsAnyEngaged :907,:985,:1100`, `FOffDtCounter`, `DescribeAbpVars`, `ReadPropertyForLog`, `ReadCVarFloat`, `CaptureSourceFrame`, readback verify) | **Good news: B2 cannot break the spikes unless it changes BakeCommon.** Rule: BakeCommon's public namespace stays source-compatible; moving generic code is done by ADDING to the session, leaving BakeCommon's declarations in place (or re-export). |
| Take header comments | `TheatreGenAnimTake.cpp:98-102` (stub `BakeTake()` log text), `:511`, `TheatreGenAnimTake.h:183` | comments only | Refer to baker line numbers/names; update or leave. |

No Blueprint, Python or config reference to the baker class was found in `Source/` (grep over `*.cpp *.h`). I did not grep `Content/` Python for `Theatre.GenAnim.Bake` console strings; the agent bridge `/exec` path is not a caller in C++.

---

## 3. GenAnim-take-specific (stays in the adapter) vs generic (moves)

### 3.1 Generic (session) vs specific (adapter)

| Generic - session | Specific - adapter (`UTheatreGenAnimBaker`) |
|---|---|
| clock ownership + restore on all exits | `get_gen_anim_take` snapshot, `ReadMarks :625`, `input_hash`, state gate `:866-876` |
| fixed-step world post-tick hook, tick/step counter, pre-roll skip | `TouchesSq01` guard `:135,:757,:820,:886,:2179` (documented TEMPORARY, remove at lead's word) |
| off-dt accounting + deferred abort + stall guard | stage-actor / stage-path / tcps validation `:908-927`, `ValidateBinding`, `Calibrate`, W_c-unmoved check `:2074` |
| spawn gate (first fixed frame), RNG seed, script-allow window, LOD 0 | START placement/yaw from calibration `:975-979`, solve (`SolveOnWorldNavmesh :995`), `IndexDrivenMarks :674` |
| proxy teardown | `BeginMarkAction :1357` (D16(5) hold mapping), `PredictDriverTurnSeconds :211`, `TravelDirectionInto :1388`, per-leg gait/cruise `:1582-1602`, approach shaping + via actions `:1604-1646`, `OnPathFinished :1410` (all of this is the `CharacterLocomotion` driver) |
| cancel bindings (map/PIE/world cleanup/exit/shot/stage) + phase-aware cancel | `MeasureMarks :1699` (OD5), mark-result JSON `:2091-2128`, GOALTIMING line `:2131` |
| commit guard, undo barrier, Finish ordering | cache path/write/joint assert, `record_gen_anim_bake`, `RefreshProjection`, `ActivateTake`, readback verify wiring |
| progress/phase plumbing, delegates | solver-warning triage `:1039-1067` (`IsCornerInfoLine`), BEGIN log, console commands |
| determinism re-run + `CompareRoots` | `SolverFingerprint` CONTENT: see 3.3 |
| per-step root/speed/gait CSV (`:2134-2148`) | |

### 3.2 Functions that mix both (the hard cuts)

* `StartBake :730-1140` - ~60% specific (snapshot, stage, calibrate, solve), ~40% generic (preconditions `:746-804`, clock/hook/cancel setup `:1110-1138`). The generic half is the SECOND half and depends on specific outputs (`R->Dt`, `PreRollSteps`, `GroundIgnored`, `World`, `StageActor`). The session API therefore needs a "begin(params)" taking already-validated values; the take-specific preparation runs in the adapter first. Preconditions `:746-804` are split: PIE/world/leftover-proxy/clock/timeline-playing refusals are session; `sq01`, `Theatre.Nav.DriverSpeedCmS`-style overrides are arguably session too (they defeat any solver model), the rest is take.
* `OnWorldPostActorTick :1458-1683` - skeleton (`:1460-1493`, `:1499-1517`, `:1658-1682`) generic; `:1520-1646` is the character driver. Session owns the hook and calls a driver step with `(Step, DeltaSeconds)`; `FSimRun` must be split into session counters (`WorldTicks, OffDt, LastTickWall, Root/Speed/Gait/Leg?`) and driver state (`Mark*Step, ActiveActionMark, bPathFinished, bGoalDone, NextActionIndex, LastLeg, StillSteps, SettleStartStep, EndStep`). `Root/Speed/Gait/Leg` arrays feed the CSV and the gate, so they are session-level.
* `OnCoreTick :1868-2381` - three phases in one function; `AwaitSpawn/Simulating :1880-2037` are session, `Finalize :2040-2283` and `AwaitResync/Verifying :2286-2377` are adapter.

### 3.3 The fingerprint is a published contract

`ComputeSolverFingerprint :376-477` is a `THEATRE_API` free function that reads file-local constants (`GCodeVersion :104`, `GSubsteps, GPreRollSeconds, GSettleSpeedCmS/Seconds, GViaArrivalCm, GViaStallSpeedCmS, GViaStallDistCm, GGoalCrawlCmS :106-114`) and the proxy CDO. Persisted per take in `bake:solverFingerprint`; any difference is shown as SOLVER_DRIFT (`TheatreGenAnimTake.cpp:935-938`).

* **Byte identity is a hidden regression criterion.** Moving the constants or reordering/reformatting any `Parts.Add` flips EVERY existing take to drifted. The B gate has no check for it. Cheap check: a take baked before B2 and still FRESH afterwards must NOT show the drift badge; or log the string once before/after.
* **New CVars auto-enter the fingerprint.** The visitor enumerates every CVAR VARIABLE under `Theatre.Nav.` and `Theatre.GenAnim.` (`:441-442`; commands are excluded because `AsVariable()` is null). Inert only if the leaf contains `Trace|Draw|Debug|Dump|Log|Diag` (`:423-429`), or the name starts `Theatre.Nav.Group.` except `...MarkApproachDecelCmS2` (`:430-434`), or is exactly `Theatre.GenAnim.Bake.VerifyRootDeterminism` (`:435`). B2/B3 will add range/cap/settle/pre-roll knobs; if they are named `Theatre.GenAnim.*` or `Theatre.Nav.*` they stale every bake by default. Either name them outside those prefixes (e.g. `Theatre.ShotSim.*`) and add them deliberately when they DO change output, or extend the inert list. This is a two-way door only until takes are re-baked.
* The gait profile it prints is the COMPILED table (`GetMeasuredGaitRow`, rationale `:383-389`), not `Saved/TheatreGaitProfile.json`.
* Parallel copies of the proxy/mesh/ABP/driver resolution exist: fingerprint `:453-471`, StartBake `:944-964`, and `TheatreGenAnimTake.cpp:511` (comment says "exactly as Baker.cpp:456-460"). Three places to keep in sync; B2 should make one helper, but only if the string output stays identical.

---

## 4. Global/static state and threading assumptions (what makes the lift risky)

### 4.1 Process-global state touched

| State | Where | Risk |
|---|---|---|
| `FApp::UseFixedTimeStep / FixedDeltaTime` | Common `.cpp:350-368` (clock) | The whole editor (Slate, camera console, timeline playback) runs on fake time while engaged. `FFixedStepClock` allows one owner (`GEngagedClock :319`, a raw pointer; not thread safe by design). `TheatreRenderShotRunner.cpp:165-168, :454-455` sets/restores FApp's fixed step WITHOUT going through `FFixedStepClock` (it lives in the render child process by name, "Child/"); I did not verify it can never run in the editor process. If it can, the two would silently clobber each other's saved "previous" values. |
| Clock last-resort restore | Common `.cpp:323-337` static `FClockUnloadGuard` | Runs at module unload; do not move it into a subsystem (subsystem is already gone by then). |
| Global RNG | Baker `:1949-1950` `FMath::RandInit(0x7EA7); SRandInit(0x7EA7)`, per spawn, run 1 too | Reseeds the process RNG at spawn. Position is fixed: AFTER the re-solve (`:1934`) and BEFORE `SpawnConfiguredProxy` (`:1960`). The ABP's Chooser draws on worker RNG this cannot reach (D14: bones deliberately not compared). |
| `GAllowActorScriptExecutionInEditor` | `:1957-1961` | Raised around the spawn only, then restored; if an early return were inserted between, the flag would leak. |
| `GEditor->Trans` undo barrier | `:1130-1134`, `:1325-1329` | One barrier per run; popped in `Finish` only (Abort funnels to Finish). Do not pop in `Abort`. |
| `FTSTicker::GetCoreTicker()` + `FWorldDelegates::OnWorldPostActorTick` | `:1123-1124` | Two registrations whose RELATIVE ORDER within a frame is the clock model: world tick (post-actor hook) -> ... -> core ticker (Common `.h:141-147`, `LaunchEngineLoop.cpp` 5701/5859/5921/6103 as cited there; I did not re-verify those engine lines against the source tree). |
| Static `TAutoConsoleVariable` / `FAutoConsoleCommand` / `DEFINE_LOG_CATEGORY_STATIC(LogTheatreGenAnimBake)` | `:90-97, :524-533` | The log category is file-static: lines the session emits from a new file will not be in `LogTheatreGenAnimBake` and the lead's grep lines (`=== GenAnim.Bake BEGIN`, `END OK`, `END FAILED`, `GOALTIMING take=`, `root determinism PASS/FAIL`, `[run N] t=`, `per-step trajectory csv ->`, `=== READBACK PASS` from Common) would silently go missing. Use Common's `FLogSink` pattern (`.h:47`) so the adapter's category receives them. |
| `FTheatreGenAnimBakeRun` lifetime | `TSharedPtr` `Hdr :126`; plain struct, every UObject ref is `TWeakObjectPtr` (`:302,317,318,249,280`) | GC-safe as is; keep weak pointers in any new run state. |
| `Deinitialize` while committed | `:544-551`, `:1241` | `OnCancelEvent` is IGNORED when `bCommitted`, so `Run` survives `Deinitialize`; the clock was already restored (Finalize `:2043`) and the core-ticker delegate is `CreateUObject` on the dying subsystem (becomes unbound). Existing behaviour; do not "fix" it in the lift without a reason. |

### 4.2 Determinism-sensitive ordering (the 0.001 cm gate depends on all of these)

1. Observation hook = `OnWorldPostActorTick` (after actors tick; the proxy ticks inside the world tick). Do not move it to a ticker.
2. Spawn on the first core-ticker callback where `IsCurrentFrameOnFixedStep` holds (`:1916`); the first proxy tick is the next world tick on the fixed delta.
3. RNG seeds immediately before the spawn (`:1949`).
4. Spawn parameters: feet + half agent height, yaw from calibration, `SpeedCmS = DrivenLegSpeedCmS[1]`, agent radius/height from `Theatre.Nav.AgentRadiusCm/AgentHeightCm` (`Common .cpp:117-118`), ground ignore list from the VALIDATED stage actor (`:1033`, comment `:1030-1032`), `bResolveGround`/probe = P0a's `TheatreGround::IsStageGround` (`TheatreNavDriverComponent.cpp:689,:725`).
5. `SetForcedLOD(1)` `:1994`, `SetForcedGaitIndex(leg 1 gait)` `:1997`, all BEFORE the first tick.
6. Pre-roll = `max(1, round(0.5/dt))` ticks, `Step = Tick - (PreRoll-1)`.
7. At step 0: capture frame 0 BEFORE the move request, then `RequestPolylineMove`, `MaxSpeedCmS`, `SetForcedGaitIndex`, START action (`:1499-1565`).
8. Per-step order inside the hook: record (`:1499`) -> capture -> step-0 block -> action completion -> leg speed/gait -> approach/via actions -> settle -> cap. `OnPathFinished` runs INSIDE the world tick (PathFollowing ticks before the driver `:1423-1425`), so `PathFinishedStep = WorldTicks - (PreRoll-1)` is deliberately the step the coming post-tick will record.
9. `dt = 1/(fps*3)` as a double, `Dt` cast to float for `FOffDtCounter` `:1118`.

### 4.3 Threading

All of the above is game-thread only (`FTSTicker` core ticker and `OnWorldPostActorTick` fire on it; `Common .cpp:318` says so explicitly; `IsBaking()`/accessors are read from Slate paint on the same thread). `check(IsInGameThread())` appears in `TheatreGenAnimEdit.cpp`, not in the baker. The only off-thread factor is the ABP's thread-safe update and worker-thread RNG (D14: the reason bones are excluded from the gate and only the ROOT is compared). The root is driven by `UTheatreNavDriverComponent` on the game thread, which is why a 0.001 cm root gate is achievable at all.

---

## 5. Regression baseline for the 0.001 cm gate

### 5.1 What exists today

| Asset | What it covers | Gap |
|---|---|---|
| `Theatre.GenAnim.Bake.VerifyRootDeterminism 1` (Baker `:92-97`, `CompareRoots :1796`, run 1 `:2029-2033`) | Same code, two runs, one process: root <= 0.001 cm, plus same driven-point count/positions. Prints `root determinism PASS/FAIL: max ...` and adds it to bake warnings. | Compares NEW vs NEW. After B2 replaces the baker there is no OLD to compare to. It proves the session is deterministic, not that it equals the old baker. |
| Per-step CSV `Saved/TheatreGenAnim/bake/bake-<yyyymmdd-hhmmss>.csv` (Baker `:2134-2148`) | Every record step: `step,t,feet_x,feet_y,feet_z,speed_cms,gait,leg,b_feet_x..z` (`%.4f` = 0.0001 cm resolution, so a 0.001 cm gate is resolvable; the `b_` columns are run 1 when the CVar is ON). | Root only; no bones. File is written even for a failed run's Finalize only if Finalize is reached (it is written before the commit guard `:2134-2148`, so an aborted-at-write bake still has it). |
| Post-bake verify `Theatre.GenAnim.Bake <take> verify` | Stage-actor read-back of the written cache vs the recording (`=== READBACK PASS/FAIL`, gate 0.1 cm `Common .cpp:` `GGateCm`), CSV per frame in the same folder. | Proves capture + write + stage composition, i.e. sample capture (piece 14) and cache write (15). It is the only check on the BONE side of the lift. |
| `GOALTIMING take=... measured= predicted= delta= rest=` line `:2131` | Per-bake goal time + rest distance. | A secondary timing check; both bakes so far arrived ~1 frame early (comment `:2129`). |
| Automation: `Theatre.GenAnim.Solver` (`Tests/TheatreGenAnimSolverTest.cpp`, 12 tests) and `Nav*` tests | Pure solver arithmetic (no world, no proxy, no clock). | Does NOT cover the baker at all. There is NO automation test for the baker, the clock, the session, or the cache. |
| Spikes `Theatre.GenAnim.RecordPathSpike / RecordSpike / BakeSpike / ReadbackSpike.*` | Only depend on BakeCommon; "regression harnesses of the BakeCommon extraction" (`Common.h:7-9`). | They exercise Common, not the baker. Useful as a sanity that Common is untouched; not part of the gate. |

### 5.2 The problem with the gate as written

75's gate: "a GenAnim take through the session gives root trajectory <= 0.001 cm vs the old baker **in-process**". Once the baker is rewritten, the old code is gone from the binary, so that comparison is impossible unless a second copy of the old machinery is kept alive (duplicate static console commands, duplicate cancel bindings, a second `GEngagedClock` user: not recommended). Therefore the baseline must be a RECORDING made before B2 starts:

1. The old baker's per-step CSV, taken on the exact post-P0a tree (P0a is uncommitted: the baseline is valid only for that tree; any further edit to `TheatreNavDriverComponent.cpp` / `TheatreGround.cpp` / solver before the gate invalidates it, so sequence P0b and OQ13's SP work around it).
2. UNKNOWN that must be measured first: cross-editor-session repeatability. D12 only proves two runs INSIDE one process. Whether run N in a fresh editor launch reproduces run 1 to 0.001 cm is not shown anywhere I found. If it does not, "session vs baseline CSV" would fail for reasons unrelated to the lift. So the baseline procedure must also be: two OLD-code bakes in two separate editor launches, compare, record the noise floor. If noise floor > 0.001 cm, the lead must re-rule the gate (e.g. in-process B-side column only).

Pushback on the plan (for the lead, not blocking): the gate wording needs amending to "session root trajectory <= 0.001 cm vs the recorded pre-B2 CSV, valid only if the pre-B2 cross-launch noise floor is <= 0.001 cm; otherwise vs same-launch determinism". This is a two-way door (a test definition), but it is the only thing that makes B2 verifiable.

### 5.3 Lead-run baseline block (complete, copy-paste; take path is yours to fill)

Run on the CURRENT tree, BEFORE B2 lands. Needs a take with START, one PASS corner (rounded), one STOP with hold + turn, a GOAL, ideally one explicit gait leg. `<take_prim_path>` = `/world/{scope}/takes/{slot}/genAnim_<8hex>` in the loaded shot (not sq01).

```
Theatre.GenAnim.Settings.Reapply
Theatre.Nav.DriverSpeedCmS -1
Theatre.Nav.DriverAccelCmS2 -1
Theatre.Nav.Group.MarkApproachDecelCmS2 -1
Theatre.Nav.GroundProbeDiag 0
Theatre.GenAnim.Bake.VerifyRootDeterminism 1
Theatre.GenAnim.Settings.Dump
Theatre.GenAnim.Take.List
Theatre.GenAnim.Bake <take_prim_path> verify
```

Keep: the whole `LogTheatreGenAnimBake` output (the `=== GenAnim.Bake BEGIN` line includes input_hash; `solver fingerprint` is in the bake record, copy it from the take), the `bake-*.csv` path printed as `per-step trajectory csv ->`, the `=== READBACK PASS/FAIL` line, the `root determinism PASS/FAIL: max ...` line and the `GOALTIMING` line. Repeat the whole block once more in a NEW editor launch (same take, take not edited between, so `input_hash` is equal) for the noise floor. `Theatre.Nav.Group.MarkApproachDecelCmS2`, `Theatre.Nav.DriverSpeedCmS`, `Theatre.Nav.DriverAccelCmS2` are the three overrides the baker refuses when > 0 (`:796-804`); `-1` is what it accepts. I did not confirm every other `Theatre.Nav.*` default; `Settings.Reapply` returns the migrated ones to the setting values.

After B2, the identical block must be repeated and the CSV diffed column-wise (`feet_x/y/z`, `speed_cms`; `gait` and `leg` must be identical integers; same row count). The diff itself is a few lines of Python run by whoever has the files; I did not write it (no file writes in this slice).

Also compare after B2: the stored fingerprint of the old take vs `Theatre.GenAnim.Take.List` (drift badge / `SOLVER_DRIFT` must NOT appear for the pre-B2 take); mark-result `arrive/leave` numbers in the `GOALTIMING` and per-mark log lines (same to the printed precision).

---

## 6. Recommendations for what B2 should and should not move

### 6.1 Session API shape implied by the map (N=1)

* Session owns: clock, post-tick hook, core ticker, cancel bindings, undo barrier, step/pre-roll/off-dt/alignment/stall accounting, deferred abort, commit guard, progress plumbing, terminal `Finish` ordering, determinism re-run orchestration, per-step root CSV.
* Client (adapter now, `FRouteCharacterSim` later) supplies: `Dt`, pre-roll steps, spawn callback (returns the proxy), per-step callback `(Step, DeltaSeconds)` returning done/abort, `Finalize` callback run after the clock is restored, display `TakeKey`.
* `Range` as parameters from day one: pre-roll seconds (0.5 legacy), post/settle rule (legacy = N=1 character predicate), hard cap (legacy = `2*predicted+10` ABORT). B3 flips the defaults.
* Public header of `UTheatreGenAnimBaker` unchanged (every signature in section 2) and it forwards session progress/finish into its own delegates. That keeps all ten external callers untouched.
* Key identity: keep `GetActiveTakePath()` returning the take prim path for the whole run (see the ActivateTake carve-out, section 2). With islands the session key becomes the island; the adapter keeps mapping.

### 6.2 Pushback: do NOT move write/record/activate/verify in B2

66's table (section 10, Baker row) says the `ActivateTake` call (`.cpp:2263`) and the verify wiring "move with" the baker into the session. I recommend against it for B2:

* They are take-specific (`animlib.new_gen_anim_cache_path`, `record_gen_anim_bake`, `TheatreGenAnim::WriteCache`, GenAnim read-back with `R.Cal`), and Route C2 explicitly re-homes them ("code moves, behaviour regression-identical", 75 C2 under OPUS). Moving them twice doubles the exposure under a gate that cannot even see them (the gate is root-only).
* They run after `StopSimulation`, outside the fixed-step window, and carry the sharpest invariants (write order, never-interrupt, "baked but not activated"). Keeping them in the adapter's `Finalize` callback preserves all of it by construction.
* Cost of deferring: none for B3. Two-way door; the lead can overrule.

### 6.3 Other pushback

* **Don't generalise the settle predicate in B2** (66 6.2 "every member + no montage/ragdoll/get-up"). That is B3 and needs members; B2 keeps the N=1 character predicate verbatim.
* **Island assumptions that will bite later, do not fix in B2**: single `Run`/`Sims[2]` indexing by `RunIndex` (the "second run" is a determinism re-run, not a second member), `LiveProxies != 1 :1978`, stray-proxy refusal `:775-792`, `OnPathFinished` unable to identify its proxy `:1410`, `GetActiveDrivenPolyline` reading `Sims[0]` `:603`. Record them as session TODOs so island work does not rediscover them.
* **OQ13 sequencing:** SP1/SP3 harnesses must not edit `TheatreGenAnimBaker.cpp` concurrently with B2. They can use `TheatreGenAnimBakeCommon.h` freely (it is stable by rule above).

---

## 7. Proposed B2 slice order (small, reviewable, each independently build-verifiable)

Each step is behaviour-preserving; the lead builds (memory: agents never build). A step is "done" when it compiles and, where stated, the lead's block gives the expected result.

| Step | Change | Verify | Risk |
|---|---|---|---|
| S0 (lead, no code) | Capture the baseline of 5.3 twice in two launches; note noise floor and the pre-B2 fingerprint | CSVs saved; floor measured | If floor > 0.001 cm the gate must be re-ruled BEFORE code. Biggest unknown of B. |
| S1 | Pure move: constants (`:104-118`), `Say`, log-sink glue, and `ComputeSolverFingerprint` body into a new `TheatreShotSim*.{h,cpp}`/`TheatreGenAnimFingerprint.cpp` in the Theatre module; keep `TheatreGenAnim::ComputeSolverFingerprint` signature. Baker includes it. | Compile; log the fingerprint string before/after (must be byte-equal); an old FRESH take shows no drift badge | Reformatting a string or reordering `Parts.Add`; new constants with a different literal; ODR/duplicate statics. Quick check, highest blast radius per line changed. |
| S2 | Add `UTheatreShotSimSession : UEditorSubsystem` (empty shell: Initialize/Deinitialize, `FShotSimRun` state skeleton, `InitializeDependency` wiring from baker). No behaviour; baker still runs its own code. | Compile; editor starts; subsystem init order | Subsystem order: baker must declare the dependency. |
| S3 | Move lifecycle plumbing only: clock engage/restore, cancel bindings, undo barrier, core ticker + post-tick registration, `Finish` ordering, commit flag, deferred-abort slot. Baker's `StartBake` calls `Session.Begin(...)`; sim logic still called back from baker code. | Bake PASS; log lines identical (BEGIN/END, "fixed time step restored"); cancel via `Theatre.GenAnim.Bake.Cancel` at each phase; map change mid-bake restores the clock | Hook registration order and `Run = R` before binding; `Finish` ordering (IsBaking false inside `OnBakeFinished`); ActivateTake carve-out; `check(!bCommitted)` in Abort. |
| S4 | Move the world post-tick skeleton: off-dt, tick/step counter, pre-roll skip, alignment assert, root/speed/gait/leg arrays, per-step CSV; per-step body stays a driver callback (`Step >= 0` part of `:1520-1646`) | **THE GATE**: CSV vs baseline <= 0.001 cm, same row count; determinism CVar PASS | Any change in what runs inside the post-tick or its order (4.2 items 1, 6, 7, 8). |
| S5 | Move spawn gate + seed + script window + LOD/gait set + live-proxy check + teardown; spawn parameters from adapter. Determinism re-run orchestration (`AbandonRerun`, re-solve callback). | Gate again; verify block; determinism PASS | RNG seed position; flag leak; `AbandonRerun` semantics (diagnostic never aborts the bake). |
| S6 | Adapter hygiene: `UTheatreGenAnimBaker` keeps public API + console + Finalize (cache/record/activate/verify) as the session's finalize callback; `GetActive*` forward to the session. Delete the dead copies. Confirm spikes still compile (they only include BakeCommon) and `TheatreGenAnimEditor`/`TheatreTimeline` modules recompile unchanged. | Full block of 5.3; card shows progress/cancel; timeline section lock; "Bake & Play" auto-play; Prune refusal while baking; take edit refused while baking | Cross-module header stability (`TheatreTimeline` includes `TheatreGenAnimBaker.h`); delegate forwarding order; `Deinitialize` path. |
| S7 | Gate run + fingerprint check + a one-line note in the file header that GenAnim write/activate/verify are intentionally adapter-side until C2. Then CR2. | B gate (75): CSV <= 0.001 cm; value-clip-window invisibility check is B3's range work, NOT testable until the range is extended | The value-clip invisibility item cannot be evaluated at B2 (range is unchanged); do not claim it. |

### Risk register (ranked)

1. **Gate not reproducible / baseline unknown** (S0, 5.2): old-vs-new in-process is impossible; cross-launch noise floor unmeasured. If skipped the gate becomes unfalsifiable or falsely failing.
2. **Fingerprint drift** (3.3): silent for the gate, visible to every user as a SOLVER_DRIFT badge on every existing take; new CVars under `Theatre.Nav.*`/`Theatre.GenAnim.*` do the same.
3. **`IsBaking`/`GetActiveTakePath` contract** (section 2): a changed key or a Finish reorder breaks activation (carve-out), editing locks, shot-leave guard, Prune and Bake & Play without a compile error.
4. **Hook/order changes inside the post-tick** (4.2): can move results by more than 0.001 cm with no error; the gate only sees root, not bones.
5. **Log category loss** (4.1): lead's greps silently find nothing.
6. **GenAnim-only paths with no coverage**: no automation test touches the baker; verify covers capture/write only when run with `verify`.
7. **TheatreRender runner and FApp** (4.1): unverified whether it can coexist in one process with `FFixedStepClock`.

Not verified in this slice: engine line numbers cited in `Common.h:141-147` (`LaunchEngineLoop.cpp`), cross-launch determinism, the defaults of CVars other than the three override ones, whether `OnStageChanged` fires on the post-activation resync (it would cancel the verify via `OnCancelEvent` `:1186-1189`; behaviour is pre-existing and must simply be preserved), and that `Content/` Python has no caller of the console commands.

## Addendum 2026-10-12 — S6 as built vs this doc (CR2 finding 4; recorded as deliberate deviations)

| Doc claim | As built after S6 | Why / when it changes |
|---|---|---|
| §7 S6 row: "GetActive* forward to the session" | Not forwarded. Every GetActive* reads the baker's own run (GetActiveSimSeconds reads the baker-held Recording). | Main agent's call: all read valid baker state; forwarding only pays off with a second client (Route C2). |
| §6.1: "Finalize callback run after the clock is restored" | `IShotSimClient::TickAfterSimulation` runs with the clock STILL engaged; the client's finalize calls StopSimulation itself first. | B3 (CR2 finding 5): the session restores the clock in CompleteSimulation, so no client can forget. |
| §6.1 / §3.1: session owns "progress plumbing" and "Finish ordering" | Progress is entirely the client's (BroadcastProgress); Finish order is the client's, the session supplies StopSimulation / End. | Deferred ("progress plumbing", RUN-STATE S5). |
| §6.1: "Range as parameters from day one" | `FShotSimRange` exists only inside FShotSimRun; FShotSimConfig carries none, so nothing can set it. | B3 adds it to the config. |
| §6.3: "OnPathFinished cannot identify its proxy" | Partly resolved: bound with a RunIndex payload, checked against the session's active run (CR2 N1). | — |

## Addendum 2026-10-12 (B3) - see 76b-B3-range.md

B3 built: the range is `FShotSimConfig::Range` (types in `TheatreShotSimCommon.h`), CVar `Theatre.GenAnim.Bake.LegacyRange` (default 1), the session restores the clock in `CompleteSimulation`, the dead progress placeholders are deleted. Open: stored frames before `first` (write-side, needs a ruling).
