# 92 — Play / Record on the timeline bar: Route bakes without the console (PLAN, not built)

Status: plan only. Nothing here is built or compiled. Written 2026-10-14 against the working tree on `TTR-561-Advanced-Animation`.
Every "today" claim cites file:line. Paths are relative to `Source/` unless they start with `theatre_py/` (= `C:\dev\python\theatre_py\python\`).

## 0. What was ruled, and what is only a default

Lead, 2026-10-14 (verbatim): *"the timeline already has a play button, and a record button. when the take is dirty and the user hits
play, we play the current setup's simulation only. when the user hits record, we sim and then record the take. no consoling things now."*
Then: Play simulates EVERY dirty take in the shot; Record writes EVERY dirty take (CLAUDE.md, choreoGRAPH section, the "Ruled 2026-10-14" bullet).

Main-agent defaults (NOT lead rulings; this plan challenges two of them in §8):
skip the determinism re-run; Record reuses Play's result when nothing changed; Play's result never reaches the sequence tree and is
dropped on the next edit / leaving the shot; "dirty" = never recorded OR out of date by `TheatreGenAnim::CompareSolverFingerprints`;
an INVALID dirty take is skipped with its reason and the rest proceed; Play = simulate first (progress, Esc cancels), then play.

## 1. What exists today (verified)

**The bar.** `STheatreBlockingDock` mounts `SCameraConsoleTimelineBar` under the tray with one placeholder row labelled "Cast" and
Record routed to `FTheatreBlockingMode::OnRecordRequested`; unbound, it toasts "wired up with the Route tray (C5)"
(`TheatreEditor/Private/Blocking/STheatreBlockingDock.cpp:33-57`, `TheatreEditor/Public/Blocking/TheatreBlockingMode.h:202-203`).
Nothing binds `OnRecordRequested` anywhere (grep: only the dock reads it).
- **Play today** is the plain transport: `OnPlayPauseClicked` toggles `UTheatreTimeline::Play()` / `Pause()`
  (`TheatreCameraConsole/Private/Widgets/SCameraConsoleTimelineBar.cpp:866-880`). The bar has no hook to intercept it.
- Transport enable = `CanInteractWithTransport()`: the injected `bTransportLocked` wins when set, else the Camera Console's rule
  (`SCameraConsoleTimelineBar.cpp:986-998`). The dock does not set it. Record is always live (`.h:57-58`, `.cpp:811-833`).
- **Rows already paint one row per entry** (multi-row stack, scroll cap 4, per-row decorations, `bSelected` tint:
  `SCameraConsoleTimelineBar.cpp:652-757`; types `TheatreCameraConsole/Public/Widgets/TheatreTimelineBarTypes.h:20-56`). The header
  comment saying Rows is "STORED ONLY in U1a" (`SCameraConsoleTimelineBar.h:50-51`) is stale.
- **The clip lane cannot see a Route take.** It draws `UTheatreShots::GetActiveTakeForPrim(row prim)` (`SCameraConsoleTimelineBar.cpp:780-788`,
  `:738`), which searches only `ActorTakesMap` / `CameraTakesMap` (`Theatre/Private/TimelineObjects/TheatreShots.cpp:541-566`); Route takes
  live in `UTheatreShots::RouteTakes` (`TheatreRouteTake.cpp:612`). So a cast row today would always draw an empty lane.

**The baker.** One `UTheatreGenAnimBaker`, one `Run` at a time (`Theatre/Public/Blocking/TheatreGenAnimBaker.h:124-227`).
`StartRouteBake` (`.h:148`, `.cpp:1955`) does every refusal up front; then the shot-sim session simulates; then `OnCoreTick` hands the
Route run to `FinalizeRoute` (`TheatreGenAnimBaker.cpp:4454-4456`). Progress accessors for "the timeline bar" already exist
(`GetActiveFraction` / `GetActivePhase` / elapsed / sim seconds, `.h:155-175`). `CancelBake` stops before the cache write; after
`MarkCommitted` the write sequence runs to the end (`.h:177-182`, `.cpp:2734-2776`).
- StartRouteBake refuses: a running bake or agent turn (`.cpp:1964`, `:1976`), a playing timeline ("the bake owns the clock", `:2005`),
  states other than NEVER_BAKED / MISSING_ARTIFACT / STALE / FRESH or a non-bakeable take (`:2104-2120`), a multi-member island (`:2134`),
  a route file with unsaved edits, i.e. an open agent proposal (`:2195-2197`).
- The determinism re-run comes only from CVar `Theatre.GenAnim.Bake.VerifyRootDeterminism` (default 0, `.cpp:133-138`, read at `:2040`),
  and that CVar is excluded from the fingerprint (`Theatre/Private/Blocking/TheatreShotSimCommon.cpp:127-130`). The stage-actor read-back
  verify is `FTheatreGenAnimBakeOptions::bVerifyAfterActivate`, default false (`.h:110-114`).

**The bake locks** all key on `Baker->IsBaking()`: tray / route edits through `TheatreGenAnim::Edit::IsLocked`
(`Theatre/Private/Blocking/TheatreGenAnimEdit.cpp:533-552`, used by `TheatreRouteEdit.cpp:240`, `:281`, `:1851`), leaving the shot
(`Theatre/Private/Systems/TheatreTimeline.cpp:1023-1036`), agent `/exec` (`Theatre/Private/TheatreAgentActivity.cpp:105-125`), and the
ActivateTake carve-out that lets only the baker activate its own take (`TheatreRouteTake.cpp:757-767`). The sim session also pushes an
undo barrier for the length of a sim (`TheatreShotSimSession.cpp:207`, popped `:309-311`).

**How a Route take plays back today (Q1).** Not through proxies. Activation authors
`over "Animation" (prepend payload = @artifact@</Animation>)` on the character's skel-animation leaf in the shot's **lay** layer
(`theatre_py/animlib/load_skel_anim_to_layer.py:102-130`), called via `UTheatreStatics::AddAnimationToLayer`
(`Theatre/Private/Blocking/TheatreCharacterActivation.cpp:52`) and saved (baker header comment `TheatreGenAnimBaker.cpp:59-61`). Playback is
then just the stage actor's time: `UTheatreRouteTake::Evaluate` does nothing and `OnTakeFrameUpdated` calls `StageActor->SetTime`
(`TheatreRouteTake.cpp:92-95`, `:106-115`). Whatever plays is whatever USD composes on that `Animation` prim.

**Where the bake splits (Q2).** `FinalizeRoute` (`TheatreGenAnimBaker.cpp:4979-5453`) is two halves in one function:
- **Capture / measure (writes nothing):** determinism compare `4987-4993`; pre-write checks incl. "W_c moved" `4995-5024`; mark measure +
  arrival rule `5026-5145`; record timings rows `5147-5234`; traversal rows `5236-5306`.
- **Commit (writes):** "still the loaded shot" check `5308-5316`; `MarkCommitted` `5317-5320`; frames assembled `5321-5323`;
  `animlib.new_route_artifact_path` reserve `5325-5347`; `WriteCache` + joint assert `5348-5372`; `animlib.record_route_bake` `5374-5419`;
  `TheatreRoute::ActivateTake` `5421-5441`; optional verify `5443-5452`.
The split line is exactly `5308`. Everything the commit half reads is already on the run (`FTheatreGenAnimBakeRun`, `.cpp:441-582`).

**Dirty, per take (Q3).** Already computed, per shot, by `TheatreRoute::RefreshProjection` (`TheatreRouteTake.cpp:404-618`): Python's
state (`theatre_py/animlib/_route_shot.py:563-618`) plus the C++ out-of-date overlay `ApplySolverDrift` (`TheatreRouteTake.cpp:573-600`,
`:307-318`). Reading `UTheatreRouteTake::GetRouteState()` / `IsBakeable()` / `GetReason()` per take costs nothing; the projection is
refreshed on every relevant USD notice (`:620-659`).

## 2. Kill shots found while checking the defaults

1. **The default "dirty" leaves out the most common case.** After any tray edit (move a mark, add a beat) Python reads the take **STALE**
   (`INPUT_CHANGED`, `_route_shot.py:591-618`), not NEVER_BAKED and not SOLVER_DRIFT. "Never recorded OR fingerprint" would make Play
   skip exactly the take the director just changed and play its old recording. Dirty must be
   **NEVER_BAKED, MISSING_ARTIFACT, STALE, SOLVER_DRIFT**. (Lead decision D1.)
2. **The locks open between queued takes.** `Finish` resets `Run` before broadcasting (`TheatreGenAnimBaker.cpp:2820`, `:2852`), so
   `IsBaking()` is false between take 1 and take 2; a tray edit, an agent `/exec` or a shot change can land mid-batch. The batch must
   keep `IsBaking()` true for its whole length (§4).
3. **Record would silently flip which take plays.** A character can own several Route takes (`UTheatreShots::GetRouteTakesForPrim`,
   `TheatreShots.cpp:62-80`; the tray's take picker, `TheatreRouteEdit.h:270-273`). Recording activates (`.cpp:5425`), one active take per
   character (`load_skel_anim_to_layer.py:126-129`). "Write every dirty take" taken literally activates each in turn and the last one
   recorded wins, with no error. (Lead decision D2.)
4. **"Reuse because the bake is deterministic" is the wrong reason.** Determinism is only ever checked on the ROOT path, bones are not
   compared ("Chooser randomness is accepted", `TheatreGenAnimBaker.cpp:135-137`). A re-sim can differ from what Play showed. Reuse is
   right for a better reason: what the director watched is what gets written. So reuse is the rule, and a re-sim on Record only
   happens when the kept result is invalid (§3).
5. **Exiting the mode does not stop a sim.** `OnExiting` is documented as "C5 cancels a running bake/island sim here"
   (`TheatreBlockingMode.h:206-207`) but only the chat window binds it (`STheatreBlockingChatLine.cpp:304`).
6. **A Play of a SOLVER_DRIFT take costs minutes for nothing visible.** Those takes still play (`TheatreRouteTake.cpp:787-791`). A bumped
   `GRouteCodeVersion` (`TheatreShotSimCommon.h`) drifts every take in every shot at once; with the sim slower than real time (main-agent
   estimate ~2x; range = shot + 5 s before + at least 5 s after + 0.5 s warm-up, CLAUDE.md "Stored pre-shot frames"), a 4-character 10 s
   shot waits roughly 3 minutes before Play plays. (Lead decision D3.)

## 3. Q1 answer — how Play plays an unrecorded sim

**Recommended: (b) — write the sim with the real cache writer to a scratch file under `Saved/`, and point the character at it from the
stage's SESSION layer.** Record then **re-writes from the kept in-memory result** through the existing commit half.

- **Scratch file:** `FPaths::ProjectSavedDir()/Theatre/RoutePreview/<shot key>/<takeId>_<serial>.usdc`, written by the same
  `TheatreGenAnim::WriteCache` call with the same params as `TheatreGenAnimBaker.cpp:5349-5361`, then `AssertCacheJoints` (`:5364`).
  Nothing is reserved (`new_route_artifact_path` creates a version folder, `theatre_py/animlib/new_route_artifact_path.py:41-50`), nothing
  is recorded, nothing is activated.
- **Session-layer override:** on the live stage's session layer (`UE::FUsdStage::GetSessionLayer()`, already used at
  `TheatreRenderEditor/Private/TheatreRenderLauncher.cpp:329`) author `over` specs down to the same leaf `load_skel_anim_to_layer` uses,
  with an **explicit** payload `@scratch@</Animation>`. The session layer is the strongest layer in the root stack, and an explicit list
  op in a stronger layer replaces the weaker layers' `prepend payload` from lay, so the character shows the sim and nothing else; delete
  the spec and the lay's recorded take is back. Authored from C++ outside any transaction (`TheatreGenAnim::Edit::RunOutsideTransaction`,
  `TheatreGenAnimEdit.cpp:560`; `RunOrDefer` `:189`) so it never enters the undo stack.
- **Leaf path:** one new read-only Python query wrapping `_resolve_skel_anim_leaf` (`load_skel_anim_to_layer.py:81-99`) so C++ never
  re-implements the `theatre:skelRootSuffix` / digit-stripping rule. Module marked `THEATRE_AGENT_REFUSED` (UI-only) so the tool spec
  does not grow.

Why (b) and not the others:
- **(a) drive playback from memory** means posing the stage actor's generated skeletal mesh every frame against the stage actor, which
  re-applies USD on every `SetTime`, and a second retarget path (proxy → stage skeleton) that is not the one `WriteCache` uses. What Play
  showed could differ from what Record writes. Rejected.
- **Write to the real artifact folder and activate in lay** writes and saves the sequence tree on every Play. Violates the default.
- **(b)** plays through the exact path a recorded take plays through (payload on `Animation`, stage time), with the exact bytes
  `WriteCache` produces. The session layer is never saved by Save Scene and the render launcher already refuses to render it
  (`TheatreRenderLauncher.cpp:333`, warning V11 `:365-367`), so "never reaches the sequence tree" holds by construction.

**What Record does with it:** re-run the commit half (`5308-5441`) on the kept result: reserve the real path, `WriteCache` from the kept
frames, `record_route_bake`, `ActivateTake`, then delete that character's session spec and scratch file. Not "copy the scratch file":
`record_route_bake` only accepts paths `new_route_artifact_path` handed out (`record_route_bake.py`, docstring "Refuses"), and a copy
would rest on an unproven claim that the crate has no path-dependent content. Self-check: log the md5 of the scratch file and of the
real artifact; they should match (same writer, same frames). A mismatch is a warning, not a failure.

**Unproven, proven in slice 2 before anything else depends on it:** that `AUsdStageActor` resyncs and plays a payload arc authored in
the session layer the same way it does for lay edits. Fallback if it does not: an anonymous in-memory sublayer inserted at index 0 of
the root layer (never saved), same explicit payload.

**When a kept result is reused by Record** (else that take is re-simulated): (1) not discarded (§5 rules); (2) a fresh
`querylib.get_route_take` returns the same `input_hash` and island hash as the kept snapshot; (3) the current Route fingerprint, recomputed
with the kept traversal decisions exactly as the projection does (`TheatreRouteTake.cpp:594-598`), equals the kept one; (4) same shot,
same shot end frame; (5) the character's skeletal mesh component is still where calibration saw it (the existing `W_c` check,
`TheatreGenAnimBaker.cpp:5020-5024`).

## 4. Q2 answer — the smallest baker refactor

All inside `UTheatreGenAnimBaker`; no second baker; the GenAnim path (`OnCoreTick` from `:4458`) is untouched.

1. **Split `FinalizeRoute` at line 5308** into `CaptureRouteResult(Run) -> TSharedPtr<FRouteKeptResult>` (lines 4984-5306 unchanged, plus
   `5321-5323`) and `CommitRouteResult(const FRouteKeptResult&, FString& OutError, bool& bOutActivated) -> bool` (lines 5308-5441, with
   `Finish(false, ...)` calls turned into returned errors). `FinalizeRoute` becomes capture → commit → Finish, byte-for-byte the same
   behaviour for the console.
   `FRouteKeptResult` = TakePath, StagePath, ShotId, weak Shot / StageActor, Binding, Cal, RouteCacheFrames, CacheStartFrame,
   ShotStart/EndFrame, Fps, InputHash, IslandId, IslandHash, Fingerprint, RouteMarkDecisions, Timings, TraversalRows, Outcome,
   cut-off seconds, Warnings, ScratchPath. Roughly a few MB per take (frames × joints).
2. **`FTheatreGenAnimBakeOptions` gains two fields:** `bSimulateOnly` (after capture: write the scratch file, author the session spec,
   keep the result, `Finish(true)`, no record) and `bAllowDeterminismRerun` (default true = today; the buttons pass false, overriding the
   CVar at `:2040`). Neither changes the fingerprint.
3. **The batch lives on the baker:** `StartRouteBatch(TakePaths, EBatchMode {Play, Record}, FString& OutError)`, `CancelBatch()`,
   `GetBatchProgress()` (index, count, current take, per-take outcomes), `OnBatchFinished`. Sequential: next take starts on the next core
   tick after `OnBakeFinished`. **`IsBaking()` returns true while a batch is open** (fixes kill shot 2 in all four lock sites at once),
   and `GetActiveTakePath()` returns the take being simulated OR committed, so the ActivateTake carve-out (`TheatreRouteTake.cpp:761-762`)
   still lets a kept-result commit activate.
4. **Kept results** live on the baker: `TMap<FString TakePath, TSharedPtr<FRouteKeptResult>>`, plus `CommitKept(TakePath, ...)` (runs
   `CommitRouteResult` synchronously; no session, no clock) and `DiscardKept(TakePath | all)` (removes the session spec and the scratch
   file). Record commits one kept take per core tick so the bar can repaint between them.

## 5. Q3/Q4 — dirty, queue, progress, Esc, playhead, locks

**Which takes (pending D2):** one per cast member — the take the tray has selected for that prim (`UTheatreRouteEditService`
`SelectedTakeByPrim`, `TheatreRouteEdit.h:411`; same fallback rule as `ChooseTakeForObservedPrim`, `TheatreRouteEdit.cpp:1018-1058`:
active, else first readable). Order: the selected tab's character first (`FTheatreBlockingShellState::SelectedTab`,
`TheatreBlockingMode.h:40-41`), then cast order.

**Classification (pure function, automation-tested):**

| Take state (projection) | Play | Record |
|---|---|---|
| FRESH | plays its recording | nothing to do |
| NEVER_BAKED, MISSING_ARTIFACT, STALE | simulate | write (reuse kept result if valid) |
| SOLVER_DRIFT | pending D3 (recommend: plays its recording) | write |
| INVALID (readable rule) | skipped, reason = `GetReason()` | skipped, same |
| UNVERIFIED (seat not measured), not bakeable kind, hard state | skipped, plain reason | skipped |
| route file has unsaved edits (open agent proposal) | skipped: "accept or reject the agent's proposal first" | same |

StartRouteBake stays the one authority: anything it refuses becomes that take's skip reason in its own words.

**Play click:** timeline playing → Pause (unchanged). Otherwise compute the list; empty → plain Play (unchanged). Takes with a valid kept
result are not re-simulated. Else `StartRouteBatch(Play)`; on finish, if not cancelled, `UTheatreTimeline::Play()` from the current
playhead. One summary toast if anything was skipped or failed.

**Record click:** compute the list (dirty + kept-but-unrecorded). Kept-and-valid → commit; else simulate-and-commit (each take is
committed as soon as its own sim ends, exactly as `StartRouteBake` does today). Record during a running batch: refused with a toast.

**Progress on the bar:** new optional bar attributes `StatusText` and `Progress` (unset = today's bar, so the Camera Console is
unchanged). Text: "Simulating manny1 (2 of 3) — 41% · Esc to cancel"; overall = (i + `GetActiveFraction()`) / N. Rows show per-take
outcome (below).

**Esc:** the controller pushes an Esc scope while a batch runs (`FTheatreBlockingMode::PushEscapeScope`, `TheatreBlockingMode.h:116`;
Esc is routed there in Blocking mode, `TheatreEditor/Private/TheatreEditor.cpp:915-925`, `TheatreBlockingMode.cpp:354-370`).
Cancel stops the current sim (nothing written for it) and the rest of the queue. Play: no playback; finished sims stay kept. Record:
takes already committed stay committed (the bake never rolls back, `TheatreGenAnimBaker.cpp:59-61`); a take inside its write sequence
finishes (cancel refused after `MarkCommitted`, `:5317-5320`). Bind `OnExiting` to `CancelBatch` (kill shot 5).

**Playhead / timeline during the sim:** the timeline must not play (StartRouteBake refusal `:2005`); the dock passes
`bTransportLocked = Baker->IsBaking()` so Rewind / Play / Stop / ruler are disabled; the playhead stays where it was. The whole editor
runs on fake time while a sim runs (`TheatreGenAnimBaker.h:17-18`). The bottom dock with the full Shot Timeline is hidden in the mode
(`TheatreBlockingMode.h:52-54`), so the bar is the only transport. Whether the sim proxy is visible in the viewport while it runs is not
verified here.

**Edits while simulating:** refused by the existing `IsLocked` gates once `IsBaking()` spans the batch; the tray already shows the
refusal text. The undo barrier exists only inside each sim (`TheatreShotSimSession.cpp:207`), which is fine because edits are refused
for the whole batch anyway.

**When a kept result is dropped:** any successful route edit or its undo / redo (`UTheatreRouteEditService` edit completion and
`HandleRestored`, `TheatreRouteEdit.h:356-367`), any `AUsdStageActor::OnPrimChanged` outside the paths the preview itself authored
(obstacles move the navmesh and are not in the input hash: `_route_shot.py:6-30`), shot unload (`TheatreRoute::OnShotUnloaded`,
`TheatreRouteTake.cpp:705-727`), mode exit, editor shutdown. On drop: remove the session spec, delete the scratch file. Stale scratch
folders are swept at module start.

## 6. Q5 — one bar row per cast member (needed: the per-take outcome has nowhere else to show)

- `FTheatreTimelineBarRow` gains `TWeakObjectPtr<UTheatreTakeBase> Take` (unset = today's `GetActiveTakeForPrim` lookup), because the
  lookup cannot see Route takes (§1). `SCameraConsoleTakeClipLane` already takes a take attribute (`SCameraConsoleTimelineBar.cpp:738`).
- The dock's `Rows_Lambda` builds one row per `GetCast()` entry (`TheatreBlockingMode.h:129`): `PrimPath` = slot prim, `Take` = that
  character's chosen Route take, `bSelected` = the selected tab, `Label` = "manny1 · <badge>" where the badge is the take's
  `GetBadgeText()` (`TheatreRouteTake.cpp:320-327`) or this plan's own states: "Simulating…", "Simulated, not recorded",
  "Skipped: <reason>", "Failed: <reason>".
- A simulated-not-recorded take gets one `bStale` `Beat` decoration over the simulated range labelled "not recorded"
  (`TheatreTimelineBarTypes.h:31-44`); the recorded clip (if any) still draws underneath from the take's bake range.
- Empty cast → keep today's single "Cast" row. Props/cameras in the cast get a row with no take ("not a character take").

## 7. Q6 — failures, partial success, undo (honest version)

- **One take fails mid-queue:** its row says "Failed: <the baker's error>" (the `OnBakeFinished` error string), the queue continues,
  the summary toast names it. Play still plays when at least one sim succeeded or nothing failed.
- **Record partial success** is the normal outcome when something fails: every take committed before or after the failure stays
  written and active. There is no all-or-nothing; the bake has never rolled back (`TheatreGenAnimBaker.cpp:59-61`).
- **"Baked but not activated"** (activation refused after a good record, `:5434-5440`) is reported on the row as such, as today.
- **Undo, plainly:** Play changes nothing undoable (session layer + `Saved/`, outside every transaction). **Record cannot be undone.**
  It writes an immutable artifact, saves the take record (`record_route_bake`) and saves lay (activation). None of that is in the undo
  stack. Ctrl+Z after Record undoes the last tray edit: the route file goes back, the take then reads STALE against the new recording,
  and the character keeps playing the new recording. The previous artifact versions stay on disk (versions are never reused,
  `new_route_artifact_path.py:20-22`) but there is no button to re-activate an older version; `Theatre.Route.Take.Activate` only
  activates the take's current record (`TheatreRouteTake.cpp:793-813`). (Lead decision D5.)

## 8. Pushback on the defaults, settled

- Skip determinism re-run: **holds.** The CVar is outside the fingerprint (`TheatreShotSimCommon.cpp:127-130`), so a button bake records
  the same fingerprint a console bake would. Doubling the wait for a check that only compares roots is not worth it on a button.
- Play's result never reaches the sequence tree: **holds, structurally** (session layer + `Saved/`, §3).
- Reuse on Record: **holds, for the reason in kill shot 4**, guarded by the five checks in §3.
- "Dirty" definition: **does not hold** (kill shot 1). Recommend D1.
- INVALID skipped, rest proceed: **holds**; extended to every refusal and every failure (§5, §7).
- Simulate then play, never live: **holds**; the sim runs on a fixed step the whole editor shares (`TheatreGenAnimBaker.h:8`, `:17-18`).

## 9. Q7 — slices, in build order

Every slice ends with the GenAnim gate (cor `sc_02` sh001, root CSV md5 `a0384c7a`, `.crew/RUNSHEET-2026-10-12.md` block 1 + `ru_gate_diff.py`)
whenever `TheatreGenAnimBaker.cpp` changed, because the baker file is shared. Test shot for everything else: cor `sc_02` sh002
(`.crew/scripts/test_target.py`). Lead verification below uses only the bar, the tray and the viewport.

**P1 — Rows per cast member (UI only, no bake change).**
Files: `TheatreTimelineBarTypes.h` (`Take` on the row), `SCameraConsoleTimelineBar.cpp/.h` (use it; fix stale comment),
`STheatreBlockingDock.cpp` (cast rows, badges). Tests: none new (Slate). Verify: enter choreoGRAPH with 2 cast members, one with a
recorded take → two rows, the recorded one shows its clip (pre-shot frames visible before the shot start), the selected tab's row is
tinted, badges match the tray's take picker.

**P2 — Baker split + simulate-only + session-layer playback, ONE take, on Play.**
Files: `TheatreGenAnimBaker.h/.cpp` (split at 5308, `FRouteKeptResult`, `bSimulateOnly`, `bAllowDeterminismRerun`, kept map, `CommitKept`,
`DiscardKept`); new `Theatre/Private/Blocking/TheatreRoutePreviewLayer.h/.cpp` (session spec author / remove, scratch path, sweep);
new `theatre_py/querylib/get_skel_anim_leaf.py` (read-only, agent-refused); `STheatreBlockingDock.cpp` + bar `OnPlayClicked` override
event (unset = today). Play here handles only the selected character's take.
Tests: `Theatre.Route.Preview.ScratchPath` (path is under `Saved/`, never under the project `RootPath` tree; stable per take);
`Theatre.Route.Preview.KeptReuseKey` (each of the five §3 checks flips reuse off on its own). Plus the GenAnim gate.
Verify: edit a mark on a recorded take (badge goes STALE) → Play → progress, then the character walks the NEW route; the tray still says
STALE, no new version folder under `{shot}/takes/<slot>/route_*`; Esc during the sim → nothing plays, no file. Then edit the mark again →
the character snaps back to the old recording. **This slice is the go / no-go for the session-layer approach**; if the stage actor
does not resync, switch to the anonymous sublayer fallback (§3) before P3.

**P3 — Batch on the baker: every dirty cast take, progress, Esc, locks.**
Files: `TheatreGenAnimBaker.h/.cpp` (`StartRouteBatch`, `IsBaking` covers the batch, `GetActiveTakePath`), new
`TheatreEditor/Private/Blocking/TheatreBlockingBakeController.h/.cpp` (take list, classification, Esc scope, `OnExiting` cancel, toasts),
bar `StatusText` / `Progress` attributes, `bTransportLocked` from the dock.
Tests: `Theatre.Route.Buttons.Classify` (the §5 table, every row); `Theatre.Route.Buttons.Order` (selected first, then cast order, one
take per character).
Verify: 3 cast members — one STALE, one NEVER_BAKED, one INVALID (sit without stand) → Play → "Simulating … (1 of 2)" then "(2 of 2)", the
INVALID row reads "Skipped: <rule sentence>", then both play. During the sim: a mark drag is refused with the bake message; the shot
cannot be left; Esc stops it and the bar returns to idle. Close the mode mid-sim → the sim stops.

**P4 — Record: commit kept results, simulate-and-commit the rest.**
Files: controller + baker (`CommitKept`, Record mode of the batch), `TheatreBlockingMode` (bind `OnRecordRequested`), drop the "not
wired" toast. Tests: reuse key from P2 covers the decision; the md5 self-check is logged.
Verify: Play (2 dirty), then Record without editing → finishes in seconds (no sim), both rows go FRESH, the log shows matching md5 for
scratch vs artifact, a new `_v` folder per take, scratch files gone. Then edit one take and Record without Play → only that take
simulates, then records. Force a failure (open an agent proposal on one take) → that row "Skipped: accept or reject the agent's
proposal first", the other records.

**P5 — Discard rules and cleanup.**
Files: controller (route-edit and undo hooks, `OnPrimChanged` filter), `TheatreRoutePreviewLayer` (start-up sweep).
Tests: `Theatre.Route.Preview.DiscardFilter` (own-authored leaf paths ignored; any other prim path discards).
Verify: Play, then move an obstacle prop → the preview is gone, the next Play re-simulates. Play, leave the shot and come back → old
recordings play, `Saved/Theatre/RoutePreview` is empty after an editor restart.

Console commands stay as they are (lead: no new console surface; existing ones are not removed by this plan).

## 10. Lead decisions (each with a recommendation)

- **D1 — Does "dirty" include a take you edited since it was recorded?** Recommend **yes**: NEVER_BAKED, MISSING_ARTIFACT, STALE (edited),
  SOLVER_DRIFT. Without STALE, Play after moving a mark plays the old walk.
- **D2 — "Every dirty take" = one take per cast member, or literally every Route take in the shot?** Recommend **one per cast member: the
  take the tray has selected for that character.** Recording a character's alternate takes would switch which one plays, silently.
- **D3 — Should Play re-simulate takes that are only "out of date" (bake code or settings changed, the take still plays)?**
  Recommend **no: Play plays their recording; Record re-records them.** A code update otherwise makes the first Play of every shot wait
  minutes.
- **D4 — After Esc, keep the takes already simulated (Play) / already recorded (Record)?** Recommend **keep both**; recorded ones cannot be
  taken back anyway, and kept sims make the next Play shorter.
- **D5 — Record cannot be undone, and there is no "go back to the previous recording" button. Ship Record on the button like that?**
  Recommend **yes, with the summary toast naming every take written**, and a follow-up to list a take's older recordings and re-activate
  one (the files are kept already).

## Resolved after this plan was written (main agent, 2026-10-14)
- D1 yes (STALE is dirty - the main agent's earlier definition was wrong). D2: one take per cast member, the tray's (main-agent
  reading of the lead's "every dirty take"). D3 LEAD: "Treat it as dirty" - code/settings-only out-of-date takes are re-simulated by
  Play and rewritten by Record. D4 keep both (main-agent default). D5 ship with the summary toast (lead accepted no-undo when told).
