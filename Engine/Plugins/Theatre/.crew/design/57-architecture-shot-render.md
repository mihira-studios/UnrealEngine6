# 57 — Architecture: Theatre Shot Render

**Status:** DRAFT, architect, 2026-09-28. **Revised 2026-09-30** (architect): every source citation re-checked against
the tree, and the 2026-09-30 lead rulings and session findings folded in (see "2026-09-30 rulings and findings").
**Folded in 2026-10-01** (docs-writer): the 2026-10-01 spike results, rulings and accepted known issues (see "2026-10-01
rulings and findings", directly after the 2026-09-30 section). ADRs 58/59/60 are RATIFIED (60: naming only) and the Phase 0
gate is RULED GO, both on 2026-10-01.
~~**Planning only. Nothing is built.**~~ [SUPERSEDED: the Phase 0 spike (`C:\projects\cor\render_spike`) is built and runs;
the PRODUCT modules (`TheatreRender`, `TheatreRenderEditor`) are not built yet. Phase 1 is next.]
**Inputs:** brief `56-brief-shot-render.md`. **Outputs:** this doc, ADRs `58` (manifest schema v1), `59` (output path),
`60` (Cryptomatte ID naming), plan `61-plan-shot-render.md`.
**Ground truth:** UE **5.8.2** at `C:\dev\UnrealEngine` [verified 2026-09-30: `Engine/Build/Build.version:2-4` =
5.8.2]. The lead's vanilla Sequencer test (finding 1 below) ran on a **separate 5.8.3** install. Every USDStage /
MRQ line cited here is from the 5.8.2 tree; that the same code is unchanged in 5.8.3 is **[UNVERIFIED]**.
Theatre at `...\Plugins\Theatre\Source`, `theatre_py` at `C:\dev\python\theatre_py\python`. Every engine/source claim
is cited `file:line`. Anything not read in source is labelled **UNVERIFIED / spike**. Tags: `[verified 2026-09-30]` =
re-read and correct; `[verified 2026-09-30: <file>:<line>]` = corrected to that location; `[UNVERIFIED]` = could not
confirm, reason given.

> **Provenance.** Lead rulings come only from brief 56's "Ratified" list and from the 2026-09-30 rulings recorded
> below. The **only** lead quotes in this document are verbatim strings and one word, all in the 2026-09-30
> section: the Q4 string, the Q6 string, the sub-frame string, the Q11 word "agreed", the Q9 string and its
> confirmation string ("go with {shot}/v###, repo -> directory"), and the word "fine" (the lead's reply to the Q1-Q3,
> Q5, Q7 and Q8 recommendation table). **Added 2026-09-30 (child route):** the sentence "it will *have* to be the editor
> route." **Added 2026-09-30 (shot-wise):** "i would prefer that, at all times, we are able to render only shot-wise", and
> the lead's confirmation of the interpretation: "you got em all right". No other lead quote is authorised. The
> editor-route consequences (four risks) are the main agent's recommendations, not lead rulings. **Added 2026-10-01** (verbatim,
> all in the "2026-10-01 rulings and findings" section): "adrs stand ratified", "GO", "1. agree", "3. make that configurable in
> the DefaultTheatre.ini, with the default being set to the Template_Default map", "4. make it scene linear", "5. yes and
> yes", "6. yes", "the rest of them, i'll live with the issues for now", "except the docs, update them", plus the quotes already
> recorded in the 2026-10-01 checkpoint sections (cited where used). Everything tagged **PROPOSED** is the architect's call and still needs lead
> ratification (the ADR-level decisions were ratified 2026-10-01). Where source contradicts a ruling, this doc says so and names the evidence. The lead still owns the
> call.

---

## 2026-09-30 rulings and findings

### Lead rulings

| Q | Ruling | Status |
|---|---|---|
| Q1 | Render through `cam_<scope>`. `ActiveCamera` is for validation and provenance only. | **ACCEPTED** ("fine") |
| Q2 | Drop the requirement that TheatreMeshTranslator be available at render time. | **ACCEPTED** ("fine") |
| Q3 | Pixel-identical, not bit-identical (AC3'). ~~A tolerance fallback, if S6 shows GPU nondeterminism, **still needs a ruling**.~~ | **ACCEPTED** ("fine"); ~~fallback OPEN~~ **RULED 2026-10-01 ("1. agree"): AC3'', non-lighting AOVs and timing bit-identical, beauty within a tolerance; §9** |
| Q5 | `TheatreRender` is UncookedOnly. `TheatreRenderEditor` is an Editor module. | **ACCEPTED** ("fine") |
| Q7 | Depth is 32-bit. See §8 for how this fits the multi-layer EXR (it fits without making the whole file 32-bit). | **ACCEPTED** ("fine") |
| Q8 | ~~Fixed 1920×1080 in v1.~~ | ~~**ACCEPTED** ("fine")~~ **REVERSED 2026-09-30**, see the next row |
| Q8' | Lead, 2026-09-30, verbatim: "ok, do this, but see if you can make this configurable; pretty sure this is not a one way gate". Resolution is derived per shot from the render camera's filmback aspect; policy in `UTheatreRenderSettings`. See §8 (Resolution row) and V14. | **RULED** (two-way door) |
| Q4 | Frame count is **n+1**. Lead, verbatim: "we can easily roll with the n+1 thing, and if can always roll it back in case its wrong." See §4. | **RULED** |
| Q6 | ~~Render map **DEFERRED**. Lead, verbatim: "flag this, but don't worry about this as of now. we aren't using any actor settings in a meaningful way." See §7.~~ | ~~**DEFERRED**, revisit before P4~~ **RULED 2026-10-01**: "3. make that configurable in the DefaultTheatre.ini, with the default being set to the Template_Default map". `RenderLevel` setting, unsaved level via `NewMapFromTemplate(path, false)`; §7 |
| sub-frame | Lead, verbatim: "i don't think we're ever recording those, so i think we're good." This is encoded as a hard preset constraint (§4, §8). ~~**The mechanism conflicts with MRQ source. See finding S-A.**~~ [Mechanism settled by Q11 below; residual float caveat in S-A.] | **RULED** |
| Q11 | Lead, 2026-09-30: "agreed". Temporal sample count 1 + ShutterTiming **FrameCenter**. **REVERSES** the earlier ratified FrameOpen. Integer times reach `SyncDataSourceTime`; the non-integer assert is kept. See finding S-A and §4. | **RULED** (mechanism); float-residual caveat **OPEN** (S-A) |
| Q9 | ~~Renders under `publish/`.~~ [SUPERSEDED] Lead, verbatim: "no, create a separate repo called renders under the project. for eg: C:\projects\cor\renders\sc_01\....." Confirmed, verbatim: "go with {shot}/v###, repo -> directory". Layout `{RootPath}/{proj}/renders/{seq}/{shot}/v###/`, plain directory (not git). ADR 59 rewritten. | **RULED** |
| Q10 | Ship without prim-path mattes if S4 fails. | **OPEN** (S4 itself is DEFERRED to doc 63, 2026-10-01; Q10 now decides what v1 ships WITHOUT S4) |
| child route | Lead, 2026-09-30, verbatim: "it will *have* to be the editor route." The render child is the stock `UnrealEditor.exe` in **EDITOR mode**, rendering via **PIE** (the configuration the 2026-09-30 spike proved). **NOT `-game`.** Every `-game` assumption below is marked SUPERSEDED: F1 (the `-game` translator gap), spike S2 and plan P1.4 are obsolete. Spike S3 shrinks to child-editor vs lead-editor parity. See "Editor-route consequences" below. | **RULED** |
| shot-wise | Lead, 2026-09-30, verbatim: "i would prefer that, at all times, we are able to render only shot-wise". The main agent's interpretation and recommendation were put to the lead, who confirmed them all, verbatim: "you got em all right". So, RULED: the render unit is always exactly one shot's clip window `[first, last]` from scene_clips; no scene-wide/continuous/multi-shot-range mode exists; a range crossing a clip boundary is refused; N selected shots = N independent MRQ shots, each with its own warm-up and its own `v###`; one child runs them sequentially (boot once); a per-shot failure is reported per shot and does not abort the others. A whole-sequence playblast, if ever wanted, is a later post-render concat of per-shot outputs, not a render mode. See §4 "Shot-wise only" and V13. | **RULED** |
| standing | Using no LevelSequence is a **deliberate design choice** (paraphrase, not a quote). Theatre drives everything through `AUsdStageActor::SetTime`. It is not incidental. | Standing |

### Spike result (2026-09-30 evening): the render path works (source: `CHECKPOINT-2026-09-28-shot-render.md`, "SPIKE RESULT")

The phase-0 spike was built and run (PIE-based, custom `UMovieGraphDataSourceBase`, raw `SetTime`, no LevelSequence). Run 4
rendered 21 frames (stage 350..370) of cor `sc_01`. Proven: `SetTime`-only drive animates the camera AND skel characters;
`cam_sc_01` resolves; UE location matches USD x100 with the Y/Z swap; the shot cut at 361 lands on the clip boundary;
`AUsdStageActor` does not clamp to the stage's authored `[0,0]` range; every OUTPUT frame reached `SyncDataSourceTime` as an
exact integer at the defaults (Q11 verified at runtime for the default motion-blur amount). The findings below are folded
into the sections named. Evidence is the spike run, not a code review.

- **Finding A (warm-up vs first-frame emulation): RULED (lead, 2026-09-30: "agreed").** Keep MRQ first-frame motion-blur
  emulation ON (`bEmulateFirstFrameMotionBlur = true`, the default graph's value), so warm-up is held at the shot's first
  frame. The earlier PROPOSED `bEmulateMotionBlur = false` is struck in §4 and §8: with emulation off, warm-up walks BACK
  N frames (`MovieGraphCoreTimeStep.cpp:178-183`), i.e. into the previous shot on the scene stage, so "warm-up held at first
  frame" and `bEmulateMotionBlur=false` were mutually exclusive. Evidence: spike frame 361 (the first frame after a cut)
  ghosted heavily from cross-shot TAA history; it was clean by 370. The emulation evaluates one DISCARDED sample at
  `TemporalRanges[0].Upper - 1 tick` (350.499 in the spike, `:317-340`), a non-integer time, which is why the assert changes
  (next bullet).
- **Whole-frame enforcement: MAIN AGENT'S DECISION, not a lead ruling.** The data source snaps every incoming time to
  `round(time)` before `AUsdStageActor::SetTime` and logs each snap with its residual. The hard failure applies only if the
  OUTPUT frame time (`ShotInfo.CurrentTimeInRoot`) is non-integer. This replaces the literal "assert on any non-integer time
  reaching `SetTime`", which would fail every job on the discarded emulation sample. Rounding makes that sample a no-op (zero
  velocity), consistent with "no sub-frame / no temporal motion blur". It also closes the float-residual caveat in S-A and
  spike S3d (a ~1e-7-tick residual is snapped and logged, not refused). **Open item (verify at build):** confirm
  `ShotInfo.CurrentTimeInRoot` is reachable from a `UMovieGraphDataSourceBase` subclass (the access path in the superseded
  option (a) was `GetOwningGraph()->GetActiveShotList()[GetCurrentShotIndex()]`).
  **[CLOSED 2026-10-01: the implemented check uses `bDiscardOutput` with `TemporalSampleCount == 1`, not `CurrentTimeInRoot`
  (research Q5: it is the shot cursor, not the sample's eval time). Proven in S5/S7: one snap per shot, no output-frame
  failure.]**
- **Scene assembly CORRECTION.** The §3 claim that `{seq}_scene.usda` has subLayers `[scene_clips, master]` is FALSE for the
  real files. Real `sc_01_scene.usda` sublayers only `master/sc_01_master.usda` and has no start/endTimeCode
  (`update_master_clips.py:150-155` writes the clips sublayer only on first creation). Lead, 2026-09-30, on how the
  scene is assembled: "open sc_01_scene.usda, and then sublayer sc_01_scene_clips.usda into it, on top of the already
  loaded _master.usda file". Consequence for the child: open `{seq}_scene.usda`, then insert `manifest.clipsLayer` at index 0
  in memory, pin it, and NEVER save. Save the level BEFORE loading USD; `Reload(force=True)` before exit. The spike
  verified scene.usda's hash and mtime unchanged after the run. The stage has no authored time range, and the stage actor does
  not clamp `SetTime`, so the data source's own clamp (§4) is the only bound. (CLAUDE.md "Sequence Layer Layout" carries the
  same false claim; out of write scope here.)
- **Finding B.** The clip-assembled stage hits a handled `ensure(ParentNode)` at `USDLevelSequenceHelper.cpp:1586`
  (`AddSkeletalTracks`, skel animation reached via value clips). No visible effect; stock UE (the Theatre editor probably
  hits it too). An `ensure` in a headless child writes a crash-report directory (`Saved/Crashes/UECC-*`): the child and
  parent must not treat those directories as failure.
- **Finding C (exit code).** Run 4 rendered successfully, logged "Exiting.", then died 0xC0000005 AFTER the log closed (exit
  -1073741819); runs 1 and 3 (static stage) exited 0. The exit code is NOT a reliable success signal. See §6 step 9.
- **Finding D (harness only, not product).** `-ExecutePythonScript` quits the editor as soon as the script returns unless
  `unreal.EditorPythonScripting.set_keep_python_script_alive(True)` (`EditorPythonExecuter.cpp:73-75`); editor calls inside a
  slate post-tick callback re-enter it (crash in SaveWorld) and need a busy guard. Both are fixed in the spike driver. The
  product path has no Python (§7), so this does not apply to it.

### Editor-route consequences (child route RULED 2026-09-30; every item below is the MAIN AGENT'S RECOMMENDATION, NOT a lead ruling)

The lead ruled the route ("it will *have* to be the editor route."); the consequences below are mine and unruled.

1. **Theatre modules load in the child; `TheatreAgentBridge` contends for port 7878.** The child is a full editor with the
   project's plugins, so the eight editor-typed Theatre modules (`PostEngineInit`) load, and the bridge tries to bind
   `UTheatreAgentSettings::ToolBridgePort` (7878), already held by the lead's editor. Chat panel, toolbars and Python
   dispatch also start. **Rec:** a `-TheatreRenderManifest` flag checked in every Theatre module's `StartupModule`, the
   bridge first, skipping port bind and UI side effects. **Phase 0 row S1d** proves it: child boots with Theatre enabled, no
   port bind, no chat/UI side effects, and the lead's bridge `/healthz` stays healthy.
2. **Two editor instances on one `.uproject`.** The child must **never save any package or USD layer**. The spike driver saved
   `/Game/Maps/Spike`; production must not. Plus an **audit of `Saved/`, `Config` and autosave writes** during a render
   (before/after diff; autosave and prefs writes disabled in the child). The scene.usda hash/mtime staying unchanged (spike
   result) covers USD only, not packages or config.
   **[2026-10-01: the audit was NOT done, and the child also restores and writes back `EditorLayout.ini`. Both are ACCEPTED
   KNOWN ISSUES (lead: "the rest of them, i'll live with the issues for now"), not resolved. The USD Save-Layers dialog
   hazard found on the first S5 runs IS handled (NeverSave in memory). See the 2026-10-01 section.]**
3. **Q6 (which map) is now a Phase 0 input.** An editor-mode child must open a map before PIE. **Rec:** an unsaved new level
   from `Template_Default`. ~~Q6 stays **DEFERRED** status-wise unless the lead rules (§7).~~ **[RULED 2026-10-01, lead:
   "3. make that configurable in the DefaultTheatre.ini, with the default being set to the Template_Default map". See §7.]**
4. **~1.5 min editor boot per render.** Accept for v1; measure in S7. Running the selected shots sequentially in one child (rec)
   pays it once (the sequential one-child run is part of the RULED shot-wise decision, §4).
   **[S7 MEASURED 2026-10-01: about 42 s fixed per child process, not 1.5 min; one child for N shots confirmed. See the
   2026-10-01 section.]**

**Statements elsewhere in this doc that the ruling breaks** are struck or annotated in place: the diagram (§1), F1/F2 (§0),
the module table and §2.1 (`GIsEditor=false`, "Editor modules do not load in the child"), §6 steps 2-3, §7 V12 / Which map,
§11 (child exe), §12 Performance, §13 row 10. **Unresolved, not decided here:** (i) how the editor-mode child triggers the
render without Python (the spike used `-ExecutePythonScript` plus a `Theatre.RenderSpike` console command, while §6 assumes
`-MoviePipelineLocalExecutorClass` and a `?game=` URL; §1/§7 say no Python on the render path); (ii) TheatreMeshTranslator
(Editor module) now loads in the child if Theatre is enabled, so the Q2 "not shipped in the child" premise no longer holds by
construction (byte-identical memo, so parity should hold; S3(i) confirms); (iii) the stock `UnrealEditor` target was never
built in this tree before the spike (UBT was at 1991/4032 when paused), so the build/farm story for the child binary is
open.
**[2026-10-01: (i) is RESOLVED for the spike: a C++ driver triggers the editor-mode child with no Python (see the 2026-10-01
section). (ii) has parity evidence: Theatre on vs off gives bit-identical depth/normal and beauty inside the S6 noise on
sc_01 frame 450; the S3 inventory diff itself was not run. (iii) is not addressed.]**

### Session findings (lead-verified or from this session; not re-proven here)

1. **The helper's LevelSequence is harmful when evaluated.** In vanilla UE 5.8.3, scrubbing or playing the stage
   actor's auto-generated LevelSequence in Sequencer does **not** move the clip-driven `cam_<scope>`: it has no
   transform keys. Setting the stage actor's `Time` property **does** move it (lead-verified). Cars, bipeds and
   intrinsics did move under Sequencer. Why the cars escape is **not verified**. The data itself is fine: Maya and
   Houdini resolve the camera motion.
   - **Mechanism, partly verified from 5.8.2 source this pass:**
     - The helper builds the camera's transform track in `AddCommonTracks`. It takes the time samples of the
       transform attrs (`USDLevelSequenceHelper.cpp:2280-2300`) and files the track into the sequence of the layer
       that holds the **strongest spec** at `EarliestTime` (`:2302-2305` → `FindOrAddSequenceForAttribute`
       `:1448-1469` → `UsdUtils::FindLayerForAttribute`, `USDCore/.../USDLayerUtils.cpp:668-686`, first spec of
       `GetPropertyStack(EarliestTime)`).
     - For a clip-only attr, that spec comes from a clip or manifest layer, not from a layer-stack member.
     - **[UNVERIFIED]:** whether pxr's `GetTimeSamples` and `GetPropertyStack` include clip samples/specs (pxr
       source not read), and whether the resulting track ends up keyless, or filed in a sequence that is evaluated
       after the Time track and pins the camera. Runtime-only.
   - **Consequence, a hard render invariant:** *the helper's LevelSequence must never be **evaluated** in the render
     process.* This supersedes the §3 "Internal LevelSequence ... holds after scrutiny" row.
   - **Can the child prevent creation or binding?** No, not from source. See §3 and item S-C.
   - **New dedicated phase-0 check** (a requirement recorded here; plan 61 owns the row). Drive `cam_<scope>` only by
     `SetTime`, with no sequence player in the world. Its world transform must differ across 3 frames × 2 shots. This
     is a separate gated check, not part of S3.
2. **MRQ owns the frame loop.** The only time driver is `UTheatreRenderDataSource::SyncDataSourceTime` →
   `AUsdStageActor::SetTime`.
3. **Risk: the skeletal pose may lag one tick** behind `SetTime`, so a frame shows the previous pose. The S3 bone
   check catches it. The source read (S-D below) says the pose is applied synchronously inside `SetTime`. That is
   source-read, not runtime-proven.
4. **Named fallback.** Theatre's own `SetTime` + HighResShot / scene-capture loop is **preview only**. It loses passes,
   Cryptomatte and MRQ AA, and **must never be selected silently**.
5. **Pre-existing bugs, flagged only, not fixed:** the `EndFrame` sum omits the per-shot +1, and
   `GetShotForMasterFrame` compares against the wrong base. Both are merged into §0.
6. **Rollback path for Q4.** Going back to `1001+n-1` is a data change (regenerate clips), not a render-code change.
   Renders made under n+1 stay in never-overwritten `v###` folders.

### New source findings from this pass (2026-09-30)

- **S-A. ~~CONTRADICTION: MRQ always hands the data source a sub-frame time. HALT-worthy; needs a lead ruling on the
  mechanism.~~ RESOLVED by Q11 (lead, 2026-09-30: "agreed"): temporal 1 + FrameCenter. Residual float caveat is OPEN
  (see "Q11 verification" at the end of this finding).** The original analysis below is kept as history; it holds for
  the ~~FrameOpen~~ configuration the doc used to assume.
  - `FinalEvalTime = CurrentTimeInRoot + MotionBlurCenteringOffsetTime + ShutterOffsetFrameTime`
    (`MovieGraphCoreTimeStep.cpp:462`), and that value is what `SyncDataSourceTime` receives (`:555`).
  - `ShutterOffsetFrameTime` is 0 under `FrameOpen` (`:767-768`). ~~[the assumed config]~~ It is
    `-FrameTimeWhileShutterOpen / 2` under **FrameCenter** (`:763-764`), the ruled config.
  - `MotionBlurCenteringOffsetTime = FrameTimePerTemporalSample / 2` is applied **unconditionally** (`:775`).
  - With temporal = 1, `FrameTimePerTemporalSample = FrameTimePerOutputFrame × MotionBlurAmount`, and
    `MotionBlurAmount` is floored at 1/360 (`:727-737`).
  - So every `SyncDataSourceTime` value sits between 1/720 and 0.5 frame past an integer. At the engine default
    `MotionBlurAmount` of 0.5 (`:783`) it is 0.25 frame past.
  - **What this means:**
    - Taken literally, "reject any non-integer time" refuses **every** frame. That fails loudly, not silently.
    - The original 2026-09-28 design (forward `InTime` as a float) would have sampled every frame a quarter-frame
      late. Worse, the last frame of every non-final shot would land in the clip-switch interpolation zone (§4
      example: stage 360.25 → sh001 local ~1271).
  - The lead's instinct caught a real bug. ~~**PROPOSED (a)**, not ratified:~~ [SUPERSEDED 2026-09-30 — the lead
    ruled Q11 "agreed" on FrameCenter instead; option (a) is now only a fallback, see below.]
    - ~~The data source ignores `InTime`'s centering offset. It reads the un-offset sample start from the current
      shot's public `ShotInfo.CurrentTimeInRoot` (`MovieRenderPipelineDataTypes.h:583`; shot via
      `GetOwningGraph()->GetActiveShotList()[GetCurrentShotIndex()]`, the same public access as
      `MovieGraphDefaultRenderer.cpp:603`).~~
    - ~~It rejects that value unless it is an exact integer display frame (subframe == 0).~~
    - ~~It drives `SetTime` from it.~~
  - **Rejected alternatives:**
    - (b) Subtract a recomputed offset. This depends on the blended `MotionBlurAmount` (`:780-800`) and is fragile.
    - (c) `FloorToFrame(InTime)`. This silently accepts a genuine sub-frame request.
  - **Q11 verification (docs-writer, 2026-09-30, read from source; not runtime-proven).** Ruling: temporal 1 +
    FrameCenter; `InTime` is used as given; the non-integer assert stays.
    - Supported: MRQ graph's own fallback shutter is FrameCenter (`MovieGraphCoreTimeStep.cpp:745`, comment "We
      default to Centered"), and `MovieGraphDefaultRenderer.h:48` defaults `TemporalSampleCount = 1`.
    - Supported: with temporal 1, `FrameTimePerTemporalSample = W / 1` (`:737`) where `W = FrameTimeWhileShutterOpen`.
      `MotionBlurCenteringOffsetTime = W / 2` (`:775`) and FrameCenter's `ShutterOffsetFrameTime = -W / 2`
      (`:764`) are derived from the **same** `W` in the same `UpdateFrameMetrics` call, so
      `FinalEvalTime = CurrentTimeInRoot + W/2 - W/2 = CurrentTimeInRoot` (`:462`). `CurrentTimeInRoot` is
      `NextRange.GetLowerBoundValue()` (`:460`); at temporal 1 that is an integer frame in ticks.
    - **Exactly zero only when the arithmetic is exact.** `operator/` is `FromDecimal(AsDecimal() / Scalar)` and the
      negation `operator-` is `FFrameTime(-Frame - 1, 1 - SubFrame)` (`Core/Public/Misc/FrameTime.h:224-245`); the
      sub-frame is a 32-bit **float**. At the default `MotionBlurAmount` 0.5 (`:783`) and tick res 24000 / 24 fps
      (1000 ticks per frame), `W` = 500 ticks and `W/2` = 250 ticks are whole ticks, so the two terms cancel exactly.
      For a `MotionBlurAmount` that does not give a whole-tick or dyadic `W/2` (e.g. a float such as 0.3f, or a
      camera / post-process value), the float negation can leave a residual of order 1e-7 tick, and a strict
      `subframe == 0` assert on `InTime` would then **refuse a frame that is, for every practical purpose, an
      integer**. **OPEN FINDING**, not papered over: the claim "integer times reach `SyncDataSourceTime`" is
      **source-supported at the defaults, not guaranteed for every motion-blur amount**. Spike S3d logs the raw
      `InTime` to settle it. The choices if the residual shows up (a tolerance; or fall back to the old option (a),
      reading `ShotInfo.CurrentTimeInRoot`) need a lead ruling; **no epsilon is invented here**.
    - **CLOSED 2026-09-30 by the main agent's whole-frame decision (see "Spike result"; not a lead ruling).** The data
      source snaps every incoming time to `round(time)` and logs the residual, and fails hard only if the OUTPUT frame time
      (`ShotInfo.CurrentTimeInRoot`) is non-integer. A float residual is therefore snapped and logged, never refused. The
      spike also observed exact integers at the defaults. Remaining open: `CurrentTimeInRoot` reachability from the data
      source (verify at build).
    - The two `:555` / `:558` consumers (`SyncDataSourceTime` and `JumpDataSource`) get the same `FinalEvalTime`, so
      the same reasoning covers both. `InitializeShot` never carried the offset (`:134`).
- **S-B.** The multi-layer EXR has **per-layer** bit depth, not one setting per file. Answer to item 6; see §8.
- **S-C.** `AUsdStageActor` gives no API, property or CVar to stop the helper creating or binding its
  LevelSequence. The child can only guarantee **non-evaluation**. Answer to item 8; see §3.
- **S-D.** The skel pose is applied synchronously inside `SetTime`. Answer to item 4; see §3.
- **S-E.** Exit-code race. The MRQ module requests exit code **0** whenever an executor broadcasts `OnExecutorFinished`
  (`MovieRenderPipelineCommandLine.cpp:68, 74-83`), whatever the outcome. See §6.
- **S-F.** `UMovieGraphObjectIdNode` is declared `final` (`MovieGraphObjectIdNode.h:16`), and its naming helper
  `MoviePipelineObjectIdUtils.h` is in `Private/`. The Theatre Object-ID node (ADR 60) can be neither a subclass nor
  an includer of that helper.
- **S-G.** MRQ ranges are half-open. `TotalOutputRangeRoot`'s upper bound is exclusive (the end test is
  `CurrentOutputFrameRange.Upper > TotalOutputRangeRoot.Upper`, `MovieGraphCoreTimeStep.cpp:369`). So an inclusive
  n+1 window must be handed to MRQ as `[first, last + 1)`. Otherwise the last frame is dropped silently. See §5.
- **S-H.** `stagelib/add_shot_clip.py` has changed since 2026-09-28, and every cited line had shifted. They are
  corrected inline.
- ADR 58's `interpolationType` rationale ("changes every sub-frame motion-blur sample") no longer applies to v1
  sampling, because v1 never samples a sub-frame. The field stays. (Recorded here for docs-writer. ADR 58 itself is
  not edited in this pass.)

---

## 2026-10-01 rulings and findings

Source: `CHECKPOINT-2026-09-28-shot-render.md` (2026-10-01 sections), `RESEARCH-S5-mrg-graph-api.md`,
`63-deferred-S4-cryptomatte.md`. The per-task status is in plan 61 (Phase 0 table); this section holds the design-level
consequences.

### Lead rulings

| Topic | Ruling (lead, verbatim) | Status |
|---|---|---|
| ADRs 58 / 59 / 60 | "adrs stand ratified" | **RATIFIED** (60 for the naming scheme only; its mechanism stays DEFERRED with S4) |
| Phase 0 gate | "GO" | **RULED GO.** Phase 1 is next (plan 61). See the caveat on unmet gate criteria in plan 61 |
| S4 Cryptomatte | "S4: we'll do it later; record it as a separate document, given its complications." | **DEFERRED**, doc 63. Does not gate GO |
| EXR part layout | "you didn't have to do that, leave the setting at what it was previously please" | **Multi-part EXR kept** (a single-part switch was reverted) |
| Q3 determinism | "1. agree" | **RULED**: AC3'' (§9) |
| Q6 render level | "3. make that configurable in the DefaultTheatre.ini, with the default being set to the Template_Default map" | **RULED** (§7) |
| Beauty colour | "4. make it scene linear" | **RULED** (§8) |
| EXR conventions | "5. yes and yes" | **RULED**: beauty part is `beauty`; depth is ONE channel (Z). Mechanism = the main agent's decision (§8) |
| Headless | "6. yes" | **RULED** acceptable for v1: a sub-second flash at startup plus a ~5 s slow-task progress dialog |
| Motion blur | "configurable please" | **RULED**: configurable, default off (§8) |
| Priming frames | "go ahead and prime the frames" | **RULED / implemented in the spike** (§8) |
| Project settings | "C:\deployments\packages\TheatreProjects\cor <- check project settings here; these will be the same across everything" | The cor project's renderer settings are the production config |
| Known issues | "the rest of them, i'll live with the issues for now" | **ACCEPTED KNOWN ISSUES (lead), not resolved**, listed below |
| Docs | "except the docs, update them" | This fold-in |

### Accepted known issues (lead, 2026-10-01: "the rest of them, i'll live with the issues for now")
These are accepted, NOT fixed. Each is a standing risk for the product phases.
1. **The child restores the project's saved editor LAYOUT and writes `EditorLayout.ini` back on exit.** On the lead's real
   project it would open the lead's tabs and write to a lead-owned file (found in the headless probe). The S1d guard does not
   cover it yet (candidate fixes: `-NoLoadLayout` if it exists, or a layout override; unverified).
2. **The `Saved/`, `Config` and autosave writes are un-audited.** Editor-route consequence 2 asked for a before/after audit
   of what a child run writes; it was not done. Only the scene.usda hash/mtime is proven unchanged (6 renders).
3. **The teardown crash after a successful render** (`EXCEPTION_ACCESS_VIOLATION 0x0` after "Object subsystem successfully
   closed", exit 3). Not the driver (the Python harness hit it too). The `render_result.json` marker is written first and is the
   success signal (ADR 59).
4. **S3 bone-level parity is not done** (component inventory, bone transforms, prop transforms; only camera parity is).
5. **S4 Cryptomatte is deferred** (doc 63).

### Findings from the S5 / S6 / S7 / S1b / S1d / S3 runs (all 2026-10-01)
- **The S5 path is proven.** A C++ driver (triggered by a command-line flag, no Python), a code-built graph, FitWidth
  resolution (1920x804 from a 24.89 x 10.41 mm filmback), the snap rule, the `bDiscardOutput` output-frame check and the
  `render_result.json` completion marker all worked end to end. This **resolves** "Unresolved (i)" in "Editor-route
  consequences" above for the spike: the editor-mode child is triggered by a C++ driver, not `-ExecutePythonScript`. The
  `-MoviePipelineLocalExecutorClass` / `?game=` route in §6 steps 1-2 stays superseded. The production trigger flag is still
  `-TheatreRenderManifest`; the spike's is `-TheatreRenderSpikeStage=`.
- **Output-frame check is `bDiscardOutput`, not `CurrentTimeInRoot`.** The data source reads
  `GetOwningGraph()->GetTimeStepInstance()->GetCalculatedTimeData().bDiscardOutput` (already correct when
  `SyncDataSourceTime` is called) and fails hard only on a non-integer OUTPUT time with `TemporalSampleCount == 1`
  (research Q5). `bDiscardOutput` is true for both engine warm-up and the motion-blur-emulation sample, which is what
  the check wants. This **closes** the "verify `CurrentTimeInRoot` is reachable" item (§4, plan P3.1 and S3d): it is not
  used, because it is the shot cursor and not the sample's eval time. Every render so far logged exactly one snap (the
  emulation sample, e.g. 361.499 for shot 361) and no output-frame failure.
- **`AddLabeledEdge`'s return value lies.** The header says it returns false on failure (`MovieGraphConfig.h:663`); the
  implementation returns `bConnectionBrokeOtherEdges` (`.cpp:742`), so a successful first connection returns FALSE. Verify
  every edge with `FromPin->GetAllConnectedPins().Contains(ToPin)` (as MRG's own test does, `MovieGraphTests.cpp:131-133`).
  The production graph builder must do this.
- **Research correction:** the resolution helper is `UMovieGraphBlueprintLibrary::NamedResolutionFromSize`, not
  `UMovieGraphLibrary`.
- **The USD "Save USD Layers" dialog.** Destroying the stage actor while the root layer is dirty (our in-memory clips insert)
  shows a dialog that preselects Save and persists the choice; one click would write the clips sublayer into published
  `sc_01_scene.usda` (`USDStageEditorModule.cpp:157-167`). The child forces
  `UUsdProjectSettings::ShowSaveLayersDialogWhenClosing` and `...WhenSaving` to `NeverSave` in memory for the whole run (no
  `SaveConfig`) and restores them afterwards. **The production child MUST do this.** The lead's editor has the same exposure
  from any in-memory clips insert Theatre does (not addressed here).
- **The no-pawn game mode is MANDATORY.** PIE's default game mode spawns `ADefaultPawn` (a 35 cm sphere,
  `DefaultPawn.cpp:36-64`) at `PlayerStart`: the stray sphere in the lead's scene ("what's that frikkin sphere doing in my
  scene"). MRQ's `AMoviePipelineGameMode` only hides it. cor's `GlobalDefaultGameMode` is `BP_ThirdPersonGameMode`, so the
  real project would spawn a third-person character. The child passes a game mode with null `DefaultPawnClass` /
  `SpectatorClass` / `HUDClass` as `FRequestPlaySessionParams::GameModeOverride` (log: `Game class is
  'TheatreRenderSpikeGameMode'`). Other Template_Default actors (`Floor`, `PlayerStart`, sky/fog/lighting) remain and match the
  lead's blank-shell default map.
- **`NewLevelFromTemplate` always saves** (`LevelEditorSubsystem.cpp:528-533`); use
  `UEditorLoadingAndSavingUtils::NewMapFromTemplate(path, false)` for an UNSAVED level (research Q7). In-process PIE needs no
  saved package (code read; the spike confirmed it by running).
- **`SetRootLayer` is synchronous** (`OnStageLoaded` fires inside it) but silently does nothing if the path is already the
  stage actor's root (research Q6); verify `GetUsdStage()` afterwards.
- **The transient code-built `UMovieGraphConfig` survives job duplication** (it rendered). This closes the plan 61 risk
  "Transient code-built graph rejected by job duplication" and the §8 Graph row's fallback to a lead-authored asset.
- **Single-shot render and warm-up.** Shot 361..601 rendered complete (241 files = n+1), frame 361 clean: warm-up held at the
  shot's own first frame removes the cross-cut ghosting. **`bIsCameraCut` is NOT needed.** This confirms Finding A plus
  shot-wise.
- **First-frame depth/normal bug and its fix.** Output frames 1 and 2 of every shot carried the beauty plus a vignette in the
  `depth`/`normal` parts (lead: "the first frame feels like its still calculating the post process and then correct version
  renders in the next frame"). Cause: MRQ renders its extra passes through UE buffer visualization, set up only on output
  frames (`MovieGraphDeferredPass.cpp:663-713`), and the default post-process material was still compiling asynchronously
  (`Missing cached shadermap for DefaultPostProcessMaterial`). Priming frames alone did not fix it (time-based, not a frame
  count). **Fix:** 2 priming frames per shot (range `[first-2, last]`, every stage time clamped to >= first, priming files
  deleted), and on each priming OUTPUT frame `FlushRenderingCommands()` then `GShaderCompilingManager->FinishAllCompilation()`.
  Frames 0/1 (shot 0) and 361 (shot 2) now have correct normals. The earlier `FinishCompilation` pre-compile in the graph
  builder is harmless and redundant. Priming is a child constant (ADR 58), not a manifest field.
- **Project settings parity.** The spike's own config was essentially empty (engine defaults, ray tracing off), which made hands
  and forearms darker than in the lead's viewport. Copying the cor project's renderer settings into the spike (Substrate,
  RayTracing, SkinCache, Lumen GI+reflections, VSM, MeshDF, LocalExposure, VT, DX12/SM6, Desktop/Maximum hardware class,
  `NaniteTriangleThreshold=0`, `DefaultTheatre.ini`) fixed the hands. Maps, game modes and redirects were NOT copied. The
  production child must run with the project's real settings, not defaults.
- **Motion blur.** With the cor settings, characters rendered soft; cause = engine velocity motion blur (lead: "imo that's the
  motion blur"; `r.MotionBlurQuality=0` gave a sharp frame 450). Ruled configurable ("configurable please"), default off.
  The spike flag is `-TheatreRenderSpikeMotionBlur=on|off`. Production: `UTheatreRenderSettings::bMotionBlur`, resolved into
  the manifest as `preset.motionBlur` (ADR 58).
- **Headless.** `-RenderOffscreen` does nothing for the editor route (the main window stayed visible). The opt-in
  `-TheatreRenderSpikeHidden` hides every Slate window recursively each tick, turns notifications off and the CPU throttle off
  (in memory). Drop `-log` (it opens a console window; the log file is written anyway). Residual (probe,
  `render_spike/Tools/visible_windows_probe.ps1`): a <= 1 s flash of the main window and the USD Stage Editor at startup, and a
  654x141 slow-task progress dialog for about 5 s when the render starts. **Lead: "6. yes"** (acceptable for v1).
- **Parity evidence.**
  - Theatre ENABLED in the child (S1d): no listener on 7878/8080/8090, the three guard log lines present, 241 frames
    rendered; Theatre on vs off at frame 450 gives bit-identical depth/normal and beauty inside the S6 noise (max 0.02), so
    the Theatre modules (including `TheatreMeshTranslator`, F2) do not change the translation of sc_01.
  - S1d coexistence against the lead's LIVE Theatre.exe (pid 52692): during a child render of 843..963 the lead's `/healthz`
    was ok 8/8, port 7878 stayed with the lead's process and the child listened on no agent port.
  - S3 camera: `cam_sc_01` world position from the live session matches the child's logged camera location within 0.0005 cm
    at frames 361/400/450/500/550/601 (the child log's 3-decimal precision). This covers USD to UE camera translation only.
  - Visual A/B at frame 450: framing, poses and timing match; no Theatre viewport helpers in the render (AC6, this frame).
    (An earlier "15-20% larger" read was wrong: a 2000 px screenshot compared with a 1920 px render.)
- **S7 cost.** All five sc_01 shots rendered shot-wise: about 47-70 ms/frame at 1920x804 (beauty, depth, normal; blockout
  scene), about 42 s fixed per-process overhead (boot, stage load, teardown). The full sequence (1085 frames) as 5 processes is
  about 4.5 min against about 1.7 min as one child running all shots. **This confirms the ruled "one child runs N shots
  sequentially"**, and replaces the earlier ~1.5 min boot estimate (§12). Not measured: heavier production assets, Lumen
  quality settings, a cold DDC / shader cache (the first run on a new machine will be much slower).
- **EXR facts (S5).** Multi-part, ZIP, display = data window. Part `FinalImage` RGBA half; `depth` RGBA float32; `normal` RGBA
  float32; about 24 MB per frame total. Decoders for agent-side checks: `render_spike/Tools/exr_header.py`, `exr_to_png.py`.
- **Verified later 2026-10-01 (spike shot 843..963, cor settings):**
  - **Render level (Q6):** the child logs `render level '/Engine/Maps/Templates/Template_Default' (from DefaultTheatre.ini)`, read
    from section `[/Script/TheatreRender.TheatreRenderSettings]` `RenderLevel` in the Theatre config branch.
  - **Scene-linear beauty (ruling "4. make it scene linear"):** beauty max 2.6, 13-31% of pixels per channel above 1.0 (the
    display-referred output peaked at 0.77). "Video (colorimetric)" is now WRONG for beauty; use a tone-mapping view
    (e.g. ACES 2.0 SDR 100 nits Rec.709 in the built-in cg-config; the main agent's guidance, not recorded as visually confirmed
    by the lead). Depth/normal: Raw.
  - **EXR conventions (ruling "5. yes and yes"):** header = part `beauty` (`beauty.R/G/B/A`, half), part `depth` (single float32
    channel `depth.Z`), part `normal` (float32 RGBA), ZIP, multi-part, 1920x804. The post-render rewrite runs in parallel across
    frames: 121 frames in 4.5 s (about 37 ms/frame vs 540 ms/frame single-threaded). Any rewrite failure fails the run via
    `render_result.json`. Compatibility consequence stands: no unnamed primary RGBA layer, so a Nuke Read defaults to the first
    layer or the artist picks `beauty`.

### Design changes caused by the above (each is detailed where it lands)
- **Render level (Q6, RULED):** §7. **Beauty colour, EXR conventions, motion blur, priming:** §8. **AC3'' (Q3):** §9.
- **`UTheatreRenderSettings` moves to the `TheatreRender` module** as `UCLASS(Config=Theatre, DefaultConfig)`, so
  `DefaultTheatre.ini`, section `[/Script/TheatreRender.TheatreRenderSettings]`. It holds `RenderLevel`
  (default `/Engine/Maps/Templates/Template_Default`), the resolution policy (`ResolutionMode` / `ResolutionAnchor` /
  `ExplicitResolution` / `bRoundToEven`) and `bMotionBlur` (default false). ~~`Config=Editor`, module `TheatreRenderEditor`~~
  [SUPERSEDED 2026-10-01: §8 Resolution row and plan 61 P1.6 as written]. The child still never reads it (ADR 58).
- **New child obligations:** no-pawn game mode, NeverSave guard, shader-compile flush on priming output frames, the
  post-render EXR rewrite (§8), and the `render_result.json` marker.

---

## 0. Read this first: four findings that change the brief

| # | Finding | Evidence | Consequence |
|---|---|---|---|
| F1 | ~~**In `-game`, UE deliberately does not register the UsdSkel, Groom, GeometryCache or SpatialAudio translators.** Skinned characters are parsed as **static meshes**.~~ **[OBSOLETE / CLOSED 2026-09-30 by the child-route ruling ("it will *have* to be the editor route."): the child is an editor, `GIsEditor=true`, so the stock translators register natively. Row kept for history; the evidence and mitigation below no longer apply. The spike also showed skel characters animating under `SetTime`.]** | `USDImporter/Source/USDSchemas/Private/USDSchemasModule.cpp:68-81` (`if (GIsEditor)` around `FUsdSkelSkeletonTranslator` registration, nested inside `#if WITH_EDITOR` `:64-82`; Epic comment: "technically works in Standalone mode, but ... we artificially block it") [verified 2026-09-30] | The kill-shot assumption is **false as-is**: a GenAnim character renders in bind pose, with no error. Mitigation: the render child re-registers `FUsdSkelSkeletonTranslator` itself (class and methods exported, `USDSchemas/Public/USDSkelSkeletonTranslator.h:7-25` [verified 2026-09-30]). Spike S2 must prove it poses. |
| F2 | **`TheatreMeshTranslator` is a pure performance memo.** Its stated invariant is byte-identical output to the engine translator. On any gate miss it falls through to the engine parse. | `TheatreMeshTranslator/Private/TheatreGeomMeshTranslator.h:11-37` ("a non-Theatre stage is byte-identical to today", `:37`) [verified 2026-09-30] | Contradicted the ratified "TheatreMeshTranslator must be available at runtime, else proxies render". Its Xformable probe derives from `FUsdGroomTranslator`, which the engine registers only under `GIsEditor` (`USDSchemasModule.cpp:75`; `TheatreGeomXformableTranslator.h:23-30` [verified 2026-09-30]). **ACCEPTED 2026-09-30 (Q2): the memo is not shipped in the render child.** **[Annotation 2026-09-30, editor route: `GIsEditor=true`, so the Xformable probe's `FUsdGroomTranslator` base IS registered, and TheatreMeshTranslator (Editor module) loads in the child whenever Theatre is enabled. "Not shipped in the child" no longer holds by construction; the memo is byte-identical, so parity should be unaffected. Unresolved; S3(i) confirms.]** |
| F3 | **AC3 "bit-identical EXRs" cannot hold as written.** MRQ writes wall-clock and machine-state metadata into every EXR header. | `Graph/MovieGraphPipeline.cpp:1603-1605` (`frameRenderStartTimeUTC/EndTimeUTC/Duration`); `MoviePipelineUtils.cpp:1099-1100` (`jobDate/jobTime`), `:1162-1166` (device temperature/thermal), `:1168-1174` (disk free), `:1180-1186` (memory) [verified 2026-09-30] | The bytes differ on every run. **ACCEPTED 2026-09-30 (Q3): AC3'** = pixel-identical decoded channel data, headers excluded (§9). ~~The tolerance fallback is still OPEN.~~ **[RULED 2026-10-01 ("1. agree"): AC3'', beauty within a tolerance; §9.]** |
| F4 | **The per-shot `ActiveCamera` prim is not what the scene stage is built to show.** Theatre bakes each shot's approved camera onto a fixed prim `cam_<scope>` inside that shot's clip. The scene-mode viewport possesses `cam_<scope>`, not `ActiveCamera`. | `animlib/_bake_active_camera_to_clip.py:1-29, 51-198`; `stagelib/add_shot_clip.py:66-76` [verified 2026-09-30: `add_shot_clip.py:66-76`, was `:65-75`]; `Systems/TheatreTimeline.cpp:1125-1136, 1202-1205` [verified 2026-09-30] | Rendering `ActiveCamera` directly on the scene stage can go **silently wrong**. Its static opinions are authored in the shot's edits layer (`primlib/add_camera.py:57-76` [verified 2026-09-30]). The clip manifest strips any attr with no time samples and no override marker (`stagelib/_manifest_utils.py:219-230` [verified 2026-09-30: `_manifest_utils.py:221-230`, `_survives`]). **ACCEPTED 2026-09-30 (Q1): render through `cam_<scope>`; `ActiveCamera` is for validation and provenance only.** |

**Pre-existing bugs, all flagged only, none fixed here (plan only).**

Three different frame-rounding rules feed the same timeline:

- `(int32)` truncation: `TimelineObjects/TheatreShots.cpp:556-558`, `TheatreStatics.cpp:1228`
  [verified 2026-09-30: `TheatreStatics.cpp:1228`, was `:1213`, which is a log line].
- `CeilToInt`: `Systems/TheatreTimeline.cpp:1053, 783, 791` [verified 2026-09-30].
- Raw float `ShotStart + ShotDuration*Fps`: `TheatreTimeline/Private/Widgets/STheatreTimeline.cpp:118`
  [verified 2026-09-30: `:118`, was `:116`, which is `MasterStart`].

Further pre-existing bugs:

- **The scene `EndFrame` omits the per-shot +1.** `EnterSceneMode` sets `EndFrame = Σ ceil(dur·fps)`
  (`Systems/TheatreTimeline.cpp:1116-1122`), and `AddShot` does the same (`:780-786`).
  - The clip windows are closed (n+1 frames each, §4), and `update_master_clips` authors `endTimeCode` =
    last `eff_end` (`update_master_clips.py:144-148, 158, 167`).
  - On cor `sc_01`, the timeline therefore ends at **1080**, while the stage `endTimeCode` is **1084**. Scene
    playback pauses at `EndFrame` (`:132-136`), so the last 4 stage frames are unreachable from the timeline.
- **`GetShotForMasterFrame` compares against the wrong base.** It compares scene time against the shot-local
  `ShotStartFrame` (1001), not `StartFrame` (`Systems/TheatreTimeline.cpp:1067-1068` [verified 2026-09-30]).
- **`RecomputeShotStartFrame` never applies the per-index shift that the clip writer applies.**
  `add_shot_clip.py:115-126`, `update_master_clips.py:76-80` vs `TheatreTimeline.cpp:1041-1055`
  [verified 2026-09-30: `add_shot_clip.py:115-126`, was `:105-116`].
  - *Superseded wording (2026-09-28): "the clip windows carry a `+index` gap."* That shift does **not** leave an
    empty frame between shots. It turns abutting windows (which would share a stage frame) into contiguous
    ones: each next shot's `active` = previous `eff_end + 1`. Evidence: cor `sc_01` `active` =
    `[(0,0),(361,1),(602,2),(843,3),(964,4)]`.
  - UTheatreShots arithmetic lags the stage by `index` frames per shot.
- **Noted this pass, not a render input.** Scene-mode take dispatch evaluates takes at
  `CurrentFrame + ShotStartFrame - StartFrame` (`Systems/TheatreTimeline.cpp:274-285`). That uses the same unshifted
  `StartFrame`.

**This is why the render must never derive frame ranges from `UTheatreShots` arithmetic** (§4). The render reads its
windows from `scene_clips` only.

---

## 1. Scope and shape

```
[SUPERSEDED 2026-09-30: child = stock UnrealEditor.exe, EDITOR mode + PIE, NOT -game; the box below still shows the old -game shape]
EDITOR PROCESS (Theatre.exe / UnrealEditor)            RENDER CHILD PROCESS (same binary, -game)
┌─────────────────────────────────────────┐            ┌──────────────────────────────────────────────┐
│ STheatreTimeline  [Render ▾] button      │            │ FMovieRenderPipelineCoreModule cmdline path   │
│   │ (IModularFeatures lookup, no link)   │            │   -MoviePipelineLocalExecutorClass=           │
│   ▼                                      │   argv +   │      /Script/TheatreRender.TheatreRenderExecutor
│ TheatreRenderEditor (Editor)             │  manifest  │   ▼                                           │
│   Preflight → Save dirty USD layers →    │ ─────────► │ UTheatreRenderExecutor (TheatreRender)        │
│   Resolve clip windows (TheatreRender) → │   file     │   load map ?game=MoviePipelineGameMode        │
│   Claim v### → write render_manifest.json│            │   repoint/spawn AUsdStageActor, apply settings│
│   → CreateProc(child)                    │ ◄───────── │   re-validate manifest vs disk                │
│   Poll render_status.json; cancel file;  │  status +  │   UMovieGraphPipeline::Initialize(job,        │
│   open folder on success                 │  exit code │     InitConfig{DataSourceClass=               │
└─────────────────────────────────────────┘            │       UTheatreRenderDataSource})              │
                                                       │ UTheatreRenderDataSource: SetTime-only driver │
                                                       │ writes v###/exr, crypto, movie, provenance    │
                                                       └──────────────────────────────────────────────┘
```

- **One child process per Render click.** The stage and world are loaded once. Shots render sequentially, one MRQ job
  per shot (§6).
- **The manifest is the only editor→child bridge** (ratified). The child never reads `UTheatreShots`/`UTheatreScene`
  `.uasset`s, has no Python, and loads no Theatre Editor-type module. **[Annotation 2026-09-30, editor route: WRONG for the
  ruled child. It is an editor, so Theatre Editor-type modules DO load unless gated by `-TheatreRenderManifest` (S1d; main
  agent's recommendation). "No Python" is also unresolved, see "Editor-route consequences".]**
- **MRQ owns the frame loop.** The only time driver is `UTheatreRenderDataSource::SyncDataSourceTime` →
  `AUsdStageActor::SetTime` (2026-09-30 finding 2). No LevelSequence is created by Theatre, handed to MRQ, or
  evaluated. That is a deliberate design choice (standing ruling).

---

## 2. Module boundaries

| Module | Type | Owns | Depends on | Must NOT depend on |
|---|---|---|---|---|
| **`TheatreRender`** (new) | **UncookedOnly**. **ACCEPTED 2026-09-30 (Q5).** Brief 56 said "Runtime"; see §2.1. **[2026-10-01: also owns `UTheatreRenderSettings` (`Config=Theatre, DefaultConfig`), moved here from `TheatreRenderEditor`; the child still never reads it.]** | Manifest USTRUCTs + strict JSON (de)serialiser + validator. Clip-window resolver (pxr, `Private/`). `UTheatreRenderDataSource`, `UTheatreRenderExecutor`. Code-built graph preset. Status/cancel channel. ~~`-game` translator re-registration.~~ [OBSOLETE 2026-09-30, editor route: the stock translators register natively under `GIsEditor`.] Per-module `-TheatreRenderManifest` flag gating is a separate recommendation (S1d). Theatre Object-ID node (ADR 60; see S-F: a sibling of the stock node, not a subclass). | Core, CoreUObject, Engine, Json, MovieScene (`FMovieSceneSequenceTransform`), MovieRenderPipelineCore, MovieRenderPipelineRenderPasses, MoviePipelineMaskRenderPass, USDStage, USDSchemas, USDClasses, USDUtilities, UnrealUSDWrapper | Theatre, TheatreEditor, TheatreTimeline, PythonScriptPlugin, UnrealEd |
| **`TheatreRenderEditor`** (new) | Editor. **ACCEPTED 2026-09-30 (Q5).** | Preflight + validation aggregation. Dirty-layer save. Manifest assembly from `UTheatreScene`. `v###` claim. Child launch, poll, cancel. Notifications. Open folder. Registers `ITheatreRenderLauncher` as a modular feature. | TheatreRender, Theatre, UnrealEd, Slate, USDStage, UnrealUSDWrapper | TheatreTimeline (avoids a link cycle; see below) |
| `TheatreTimeline` (existing) | Editor | Render button + shot-pick popup only. Calls `ITheatreRenderLauncher` via `IModularFeatures`. | (no new link dep) | TheatreRenderEditor (link) |
| `TheatreMeshTranslator` (existing) | Editor, **unchanged** | — | — | **ACCEPTED 2026-09-30 (Q2):** not loaded or required in the render child |
| `TheatreEditorLauncher` (program, existing) | — | ~~**Possibly** an early `-game` branch (spike S1)~~ [OBSOLETE 2026-09-30: the child is stock `UnrealEditor.exe`, so the launcher program needs no `-game` branch] | — | — |

Why the modular feature: `Theatre` already includes a `TheatreTimeline` header (`TimelineObjects/TheatreShots.h:7`
[verified 2026-09-30]). `TheatreRenderEditor → Theatre → TheatreTimeline → TheatreRenderEditor` would close a link
cycle. **Two-way door.**

### 2.1 Why `TheatreRender` is UncookedOnly, not Runtime (**ACCEPTED 2026-09-30, Q5**)

> **[SUPERSEDED 2026-09-30 by the child-route ruling ("it will *have* to be the editor route.").** The bullets below assume
> `-game` with `GIsEditor=false`. Under the ruled editor-mode child `GIsEditor=true`: UncookedOnly modules load, and so do
> ALL Editor modules ("Editor modules ... do not load in the child" is now WRONG). The Q5 choice (UncookedOnly + a separate
> Editor module) still stands and needs no redesign; the "Runtime buys nothing" and MaskRenderPass-UncookedOnly points still
> hold. `bUseRTTI` on `TheatreRender` is unaffected. Text kept for history.**]**

- The child is the **editor binary** in `-game`, so `WITH_EDITOR=1` and `GIsEditor=false`.
  - UncookedOnly modules load there. The exact condition is `!FPlatformProperties::RequiresCookedData()`, so they
    load in **any uncooked** build, editor or `-game` (`Projects/Private/ModuleDescriptor.cpp:707-708`
    [verified 2026-09-30]).
  - Editor modules load only if `GIsEditor` (`:724-731` [verified 2026-09-30]), so they do not load in the child.
- Skeleton posing only exists under `WITH_EDITOR`: `USDSkelSkeletonTranslator.cpp:2091-2184` [verified 2026-09-30].
  The `SetPosition`/`TickAnimation` pose path is at `:2147-2176` [verified 2026-09-30]. A cooked Runtime build can
  therefore never pose a character, so "Runtime" buys nothing.
- The Cryptomatte pass lives in `MoviePipelineMaskRenderPass`, which is itself **UncookedOnly**
  (`MoviePipelineMaskRenderPass.uplugin:30-31` [verified 2026-09-30]). A Runtime module linking it is at best
  mis-typed. UBT's exact enforcement is **[UNVERIFIED]**; the lead's build will show it.
- Farm consequence: render workers run the uncooked editor binary. That is true for stock MRQ `-game` renders too.

### 2.2 Plugin enablement

Neither MRQ plugin is enabled today:

- `MovieRenderPipeline.uplugin:16` and `MoviePipelineMaskRenderPass.uplugin:17` are both `EnabledByDefault:false`
  [verified 2026-09-30].
- `TheatreEditor.uproject:9` sets `DisableEnginePluginsByDefault`
  [verified 2026-09-30: the file is `Engine/Source/Programs/TheatreEditor/TheatreEditor.uproject:9`].
- `TheatreEditor.Target.cs` lists neither plugin. It now has three `EnablePlugins` lists (`:46-81`, `:123-141`,
  `:159-172`), and the MRQ plugins are in none of them [verified 2026-09-30: file at
  `Engine/Source/Programs/TheatreEditor/Source/TheatreEditor.Target.cs`].

Plan task P1.1 adds them to `Theatre.uplugin` "Plugins", and to `Target.cs` `EnablePlugins` for explicitness. That
matches the target's own stated policy (`Target.cs:83-122` [verified 2026-09-30: policy comment is `:83-122`, was
cited `:84-104`]).

---

## 3. Stage and camera contract

| Aspect | Decision | Status |
|---|---|---|
| Stage opened by the child | `{seq}_scene.usda`, then `manifest.clipsLayer` inserted at sublayer index 0 IN MEMORY, pinned, never saved. ~~(subLayers `[scene_clips, master]`, `update_master_clips.py:155`)~~ [SUPERSEDED 2026-09-30, spike: FALSE for the real files. Real `sc_01_scene.usda` sublayers only `master/...` and has no start/endTimeCode; `update_master_clips.py:150-155` writes the clips sublayer only on first creation. Lead: "open sc_01_scene.usda, and then sublayer sc_01_scene_clips.usda into it, on top of the already loaded _master.usda file". See "Spike result".] Save the level before loading USD; reload before exit. | Ratified (brief), corrected by spike |
| Time driver | `AUsdStageActor::SetTime(float InTime)` only (`USDStageActor.cpp:2829-2846`; declared `USDStageActor.h:281`) [verified 2026-09-30]. It **returns early if `InTime == Time`** (`:2831-2834`), so the executor must not pre-set `Time` to the first frame and expect a refresh. Chain: `Refresh()` broadcasts `OnTimeChanged` (`:3497-3500`) → `AnimatePrims` bound at `:1060` → `UpdateComponents` per animated prim (`:5093-5108`) [verified 2026-09-30] | Ratified; standing: deliberate |
| Skeleton pose under SetTime | The translator samples its baked `UAnimSequence` at `Context->Time / ImportFileFramerate` (`USDSkelSkeletonTranslator.cpp:2166-2167`). It then **synchronously** calls `TickAnimation(0.f)`, `RefreshBoneTransforms()`, `UpdateComponentToWorld()`, `FinalizeBoneTransform()` and marks render data dirty (`:2169-2175`). `RefreshBoneTransforms` with a null tick function takes the non-parallel path (`SkeletalMeshComponent.cpp:2920-2921`), and MRQ calls `SyncDataSourceTime` from `OnBeginFrame` (`MovieGraphPipeline.cpp:102, 631-644, 723` → `MovieGraphCoreTimeStep.cpp:555`), before the world tick and render. So the pose is set **in the same frame**, not on a later anim tick. **Source-read, not runtime-proven** (S-D). Residual risk: a later component tick advancing the single-node instance. `bSavedPlaying=false` (`:2079-2080`) suggests it does not advance, which would shift the pose *forward*, not back. Requires F1 re-registration. | Source-verified; **spike S2** + S3 bone check |
| Internal LevelSequence | ~~No autoplay path in USDStage. Players are only created on bake/edit paths (`USDLevelSequenceHelper.cpp:311-326, 4849-4852`). The data source still asserts `GetTime()` == last set value after every set. Ratified guard; "holds after scrutiny".~~ **SUPERSEDED 2026-09-30 (finding 1):** the helper sequence is demonstrably harmful when evaluated. The player-creation facts still hold: both sites are inside `#if WITH_EDITOR` (Control Rig bake `:266-758`, Control Rig section edit `:4741-4927`) [verified 2026-09-30]. | Superseded |
| **Render invariant (new)** | **The helper's LevelSequence must never be EVALUATED in the render process.** Creation and binding cannot be prevented from outside (see next row). The data source therefore asserts, in `CacheDataPreJob` and once per shot, that no `ALevelSequenceActor` in the world references `StageActor->GetLevelSequence()` and that none has a playing player. It also keeps the per-set `GetTime()` assert. | **HARD** (PROPOSED mechanism) |
| Can creation/binding be prevented? | **No, from 5.8.2 source.** `RegenerateLevelSequence()` runs unconditionally on every stage load and reload (`USDStageActor.cpp:3252, 1856, 3700, 3928`). It calls `LevelSequenceHelper.Init(Stage)` and `BindToUsdStageActor(this)` (`:3554-3555`). `BindToUsdStageActor` adds a possessable for the stage actor plus a Time track (`USDLevelSequenceHelper.cpp:1257-1268`). Every animated prim gets tracks via `AddPrim` (`USDStageActor.cpp:2297-2302` → helper `:3553-3604`). No property, public setter or CVar gates this. The only CVar in that path is `USD.DisableGeoCacheTracks` (`USDLevelSequenceHelper.cpp:3567`). So the child can only guarantee **non-evaluation**. Muting or eval-disabling the transient sequence's tracks after creation is possible in principle (the helper does it itself via `SetEvalDisabled`, `:263`), but it is **not proposed**: it edits engine-owned transient state for no gain once non-evaluation is asserted. | Answered from source; runtime confirmation = phase-0 item |
| **`cam_<scope>` motion check (new, phase-0)** | Drive `cam_<scope>` only by `SetTime`, with no sequence player in the world. Its world transform must differ across 3 frames × 2 shots. This is a dedicated gated check, separate from S3. Plan 61 owns the row. | Requirement |
| Render camera | `/world/{scope}/cameras/cam_{scope}` (`TheatreTimeline.cpp:1202-1205` [verified 2026-09-30]), re-resolved every frame via `GetGeneratedComponent` (`USDStageActor.cpp:2853`), because value-clip switches may regenerate it (`TheatreTimeline.h:422-428` [verified 2026-09-30]) | **ACCEPTED 2026-09-30 (Q1)** |
| `ActiveCamera` | `FString` prim path (`TheatreShots.h:92-94` [verified 2026-09-30]). Validated to exist as `UsdGeomCamera` on the **shot root stage** `{seq}_{shot}.usda`, which composes lay + master and is where it lives (`_bake_active_camera_to_clip.py:70-73` [verified 2026-09-30: `:70-73`, was `:69-71`]). Recorded in the manifest as provenance. | **ACCEPTED 2026-09-30 (Q1)** |
| Camera → MRQ | `GetCameraInformation` returns the `UCineCameraComponent::GetCameraView` of `cam_<scope>`. The data source also calls `PlayerController->SetViewTarget(camActor)`, because MRQ reads `PlayerCameraManager` for motion-blur and post-process blends (`MovieGraphCoreTimeStep.cpp:785`, `MovieGraphImagePassBase.cpp:195-221`, default source `MovieGraphSequenceDataSource.cpp:382-390`) [verified 2026-09-30] | PROPOSED |

Staleness of the bake: `cam_<scope>` values are re-baked on every shot exit (`exit_shot.py:75-78` → `add_shot_clip.py:76`
[verified 2026-09-30: `add_shot_clip.py:76`, was `:75`]). A static camera is baked as **one** time sample at `shot_start`
(`_bake_active_camera_to_clip.py:181-189`), so V6's "has time samples" test holds for locked-off cameras too. Render is
only offered in scene mode, so every shot has been exited since its last edit. Preflight also checks clip freshness
(§7, V7).

---

## 4. Time base: the silent-wrong risk, pinned

**Source of truth = the saved `{seq}_scene_clips.usda` `clips["set1"]` metadata.** It is never `UTheatreShots`
arithmetic (see §0).

For each shot:

1. **Clip index `k`** = the index of `assetPaths` whose resolved path is `{shotDir}/clip/{seq}_{shot}_clip.usda`. Match
   by path, not by list position. `add_shot_clip` upserts by path (`add_shot_clip.py:101-113`
   [verified 2026-09-30: `:101-113`, was `:91-103`]).
2. **`stageStart`** = the `active` entry `(t, k)` (`add_shot_clip.py:128-131` [verified 2026-09-30: was `:118-121`];
   `update_master_clips.py:78`).
3. **Local mapping** = the two `times` pairs `(eff_start, shot_start)` and `(eff_end, shot_end)`
   (`add_shot_clip.py:138-142` [verified 2026-09-30: was `:128-132`]; `update_master_clips.py:79-80`).
   **Validate:** slope exactly 1; both local values are integers; `eff_start == stageStart`.
4. **Next boundary** = the next `active` time. It must equal `eff_end + 1` (contiguous windows, see below). v1
   refuses anything else, because an overlap or hole means the clip data is not what this contract describes.

The manifest stores **both** bases, as integer **inclusive** ranges with explicit names:

```
stageRange = {first, last}   # scene-stage time codes; what SetTime() receives
localRange = {first, last}   # shot-local frames (1001-based); used for output frame numbers
invariant: localRange.first - stageRange.first == localRange.last - stageRange.last
```

The child re-derives both from the clip metadata it opens itself. **Any mismatch refuses the render.**

### Q4: frame count. RULED 2026-09-30: n+1

> *Superseded 2026-09-28 text:* "Open, HALT-worthy (Q4): is the shot's last frame `shot_end` or `shot_end - 1`?" —
> table of inclusive vs half-open readings — "Architect's recommendation: half-open. 5 s at 24 fps = 120 frames,
> `last = shot_end - 1`." — "This blocks P3.2." **Replaced by the ruling below; P3.2 is unblocked.**

- **Ruling (lead, verbatim):** "we can easily roll with the n+1 thing, and if can always roll it back in case its
  wrong."
- **The clip windows are closed.** `shot_end = 1001 + n` (`add_shot_clip.py:34`; C++ `TheatreTimeline.cpp:791-794`).
  The closing `times` pair is `(eff_end, shot_end)` with `eff_end = eff_start + n` (`add_shot_clip.py:115-141`,
  `update_master_clips.py:76-80`).
- **Consequence:** `last` = the clip's authored end (`eff_end` on the stage, `shot_end` locally). **The render code has
  no range rule of its own.** It copies the authored window.
- **Worked evidence (cor `sc_01_scene_clips.usda`):**
  - `active = [(0,0),(361,1),(602,2),(843,3),(964,4)]`
  - `times = [(0,1001),(360,1361),(361,1001),(601,1241),(602,1001),(842,1241),(843,1001),(963,1121),(964,1001),(1084,1121)]`
  - sh001 = stage 0..360 = **361 frames** (local 1001..1361).
  - A 5 s shot = **121 frames** (local 1001..1121; sh004 = stage 843..963).
  - The scene = stage 0..1084 = **1085 frames**. [Annotation 2026-09-30, shot-wise ruling: resolver sanity value only, NOT a render range.]
- **Windows are contiguous** under n+1: each next shot's `active` = `eff_end + 1` (361 = 360+1, 602 = 601+1, ...).
  There is no empty frame between shots. (The +index shift in the writers exists to stop abutting windows sharing a
  stage frame, §0.)
- **Rollback:** going back to `1001+n-1` is a **data change** (regenerate clips), not a render-code change. Renders
  made under n+1 stay in never-overwritten `v###` folders if the convention changes.
- **Hand-off to MRQ (S-G):** MRQ ranges are half-open, so `UpdateShotList` sets `TotalOutputRangeRoot =
  [localFirst, localLast + 1)` in ticks. Omitting the `+1` silently drops the last frame.

### Shot-wise only: RULED 2026-09-30

- **Ruling (lead, verbatim):** "i would prefer that, at all times, we are able to render only shot-wise". Interpretation and
  recommendation confirmed by the lead, verbatim: "you got em all right".
- **The render unit is exactly one clip window** `[first, last]` from scene_clips (the `stageRange`/`localRange` above). There is
  no scene-wide, continuous or multi-shot-range render mode, and **any requested range that is not exactly one clip window is
  refused** (V13, §7; plan P2.4). The child re-checks against the manifest.
- **N selected shots = N independent MRQ shots**, each with its own warm-up (held at that shot's first frame, above) and its own
  `v###` under `renders/{seq}/{shot}/`. **One child process runs them sequentially**, so the editor boot (~1.5 min) is paid once.
  A failure in one shot is reported per shot and does not abort the others.
- **Why (spike evidence):** run 4 rendered stage frames 350..370, spanning the cut at 361; frame 361 (first after the cut)
  ghosted heavily from cross-shot TAA history and was clean by 370 (Finding A). A cross-cut range must never be one render.
- The scene-wide figure (stage 0..1084, 1085 frames) is only the union of the contiguous windows: a resolver sanity value, **not
  a render range**. A whole-sequence playblast, if ever wanted, is a later post-render concat of per-shot outputs, not a render
  mode.

**Non-integral `shot_end`:** `ExitShot` passes the raw float (`STheatreTimeline.cpp:118` [verified 2026-09-30: was
`:116`]), so a 5.1 s shot writes local `1123.4`. v1 **refuses** such a shot with a named error. A loud refusal beats
a silent round. Two-way door.

**Frame rate:** read `timeCodesPerSecond` and `framesPerSecond` from the saved scene root layer. The writer authors only
TCPS=24 (`update_master_clips.py:159, 168` [verified 2026-09-30: `:159, :168`, was `:158, :167`, which are
`endTimeCode`]). FPS falls back to 24. v1 requires TCPS == FPS == 24, otherwise it refuses. `DisplayRate = 24/1`,
`TickResolution = 24000/1`. SetTime receives `stageTime = stageFirst + (localFrame - localFirst)` as an **integer-valued**
float. Float32 is exact for integers below 2^24.

### Sub-frame times: RULED 2026-09-30 (sub-frame) and Q11 RULED 2026-09-30 (mechanism); float caveat OPEN (S-A)

- **Ruling (lead, verbatim):** "i don't think we're ever recording those, so i think we're good."
- **Q11 ruling (lead, 2026-09-30): "agreed".** Temporal sample count 1 + ShutterTiming **FrameCenter**. This REVERSES
  the earlier ratified FrameOpen.
- **Hard preset constraint:** temporal sample count = 1, shutter ~~`FrameOpen`~~ **`FrameCenter`**, and no time other
  than an exact integer frame is ever passed to `SetTime`. ~~PROPOSED detail: "exact" means subframe == 0. If the spike
  shows float noise, a tolerance needs a lead ruling. **No epsilon is invented here.**~~ [SUPERSEDED 2026-09-30, **main
  agent's decision, not a lead ruling**: the data source snaps every incoming time to `round(time)` before `SetTime` and
  logs each snap with its residual, so what reaches `SetTime` is always an integer. The hard failure applies only if the
  OUTPUT frame time (`ShotInfo.CurrentTimeInRoot`) is non-integer. The literal "assert on any non-integer time reaching
  `SetTime`" would fail every job on the discarded first-frame emulation sample (350.499 in the spike,
  `MovieGraphCoreTimeStep.cpp:317-340`). No epsilon is invented. Open: verify `CurrentTimeInRoot` is reachable from the
  data source.]
- ~~**Conflict with source (S-A):** MRQ adds a sub-frame centering offset (≥ 1/720 frame; 0.25 frame at the default
  motion-blur amount) to every `SyncDataSourceTime` value (`MovieGraphCoreTimeStep.cpp:462, 555, 775`). A literal
  "reject non-integer `InTime`" refuses every frame. **PROPOSED (a)**, pending a lead ruling: apply the integer
  test to the shot's un-offset `ShotInfo.CurrentTimeInRoot` (integer at temporal 1, no time dilation, non-emulated
  warm-up) and drive `SetTime` from that.~~ [SUPERSEDED 2026-09-30 by Q11.] Under FrameCenter with temporal 1 the
  centering offset (`+W/2`, `:775`) and the shutter offset (`-W/2`, `:764`) cancel, so `InTime == CurrentTimeInRoot`
  (`:462`), an integer. The non-integer assert on `InTime` is kept. **Caveat (OPEN, S-A "Q11 verification"):** the
  cancellation is exact at the default motion-blur amount 0.5 and 1000 ticks per frame, but is float arithmetic and is
  not guaranteed for every amount; spike S3d logs the raw `InTime`. The rejected alternatives are listed under S-A.
- **Why it matters (inference from USD value-clip `times` linear-interpolation semantics; not verified in pxr
  source):**
  - With the pairs `(360,1361),(361,1001)`, a stage time of 360.5 is still in clip 0 (`active` switches at 361) and
    interpolates linearly to clip time ~1181. That silently renders the middle of sh001.
  - Under MRQ's default offset, stage 360 would be sampled at 360.25 → clip time ~1271. That is the same failure on
    the last frame of every non-final shot. [Applies to the superseded FrameOpen config; FrameCenter cancels the
  offset, see S-A "Q11 verification".]

### Out-of-window evaluation is clamped (PROPOSED)

- **Integer requests outside the window are clamped to `[stageFirst, stageLast]`.** *Superseded 2026-09-28 text:
  clamp to `[stageFirst, stageLast + 1)`.*
- **Warm-up: RULED (lead, 2026-09-30: "agreed"): first-frame motion-blur emulation stays ON, warm-up is held at the
  first frame.** ~~**Warm-up requests are integer frames before the first frame.** With `bEmulateMotionBlur = false`,
  MRQ backs the first evaluation up by `NumWarmUpFrames × FrameTimePerOutputFrame` (`MovieGraphCoreTimeStep.cpp:125-130`) and
  walks forward (`:174-183`, `:288-315`).~~ [SUPERSEDED 2026-09-30, spike Finding A: with emulation off the warm-up walks
  BACK N frames (`:178-183`), into the previous shot on the scene stage. With `bEmulateFirstFrameMotionBlur = true` (the
  default graph's value) the warm-up holds at the first frame (`:178-183`). Evidence: spike frame 361, the first frame
  after a cut, ghosted from cross-shot TAA history.] `InitializeShot` receives an integer tick time with **no** centering
  offset (`:134`). Later warm-up ticks carry the S-A offset terms, which cancel under FrameCenter (Q11); any residual is
  snapped by the whole-frame rule above.
- **On the scene stage, "before `stageFirst`" is the previous shot's clip.** Integer warm-up and out-of-window
  requests are therefore held at `stageFirst`. Each clamp is logged once per shot. Non-integers are rejected, per the
  ruling and S-A.
- **The pipeline does not widen `TotalOutputRangeRoot` for warm-up.** It dilates the range only by handle frames
  (`MovieGraphPipeline.cpp:1174-1182`; handles are 0 in v1), plus +1 left frame for temporal > 1 (`:1144-1148`,
  which does not apply at temporal = 1). Warm-up is a back-track of the evaluation time, and that back-track is what
  the clamp neutralises. *Superseded 2026-09-28 text: "The pipeline's own expansion still widens the range; the
  clamp neutralises it."*
- ~~`bEmulateMotionBlur = true` would evaluate at `TemporalRanges[0].Upper - 1 tick` (`:321-339`), which is a
  non-integer time. The preset therefore sets it false (PROPOSED, §8).~~ [SUPERSEDED 2026-09-30: the preset keeps
  emulation ON (warm-up ruling above). The emulation's one discarded sample at `Upper - 1 tick` (350.499 in the spike) is
  non-integer, so the data source snaps it to `round(time)` (zero velocity, no-op) and logs the residual.]
- **Cool-down frames** (render-pass driven, `MovieGraphPipeline.cpp:589-603`; 0 for the deferred renderer
  **[UNVERIFIED]**) repeat the last frame, which stays inside the window.

---

## 5. Data source contract — `UTheatreRenderDataSource : UMovieGraphDataSourceBase`

Base class: `MovieGraphDataTypes.h:273-321` [verified 2026-09-30].

- The class is `UCLASS(MinimalAPI, BlueprintType, Abstract)`, but **it has no pure virtuals**: every virtual has an
  empty or default body. None is compile-required. `GetTickResolution`/`GetDisplayRate` return a default-constructed
  `FFrameRate()`, so they **must** be overridden in practice.
- The pipeline creates the instance with `NewObject<UMovieGraphDataSourceBase>(this, InitConfig.DataSourceClass)`
  (`MovieGraphPipeline.cpp:119`), then calls `CacheDataPreJob(InitConfig)` (`:125`) and `UpdateShotList()` (`:513`).
  `FMovieGraphInitConfig::DataSourceClass` is `MovieGraphDataTypes.h:107`, defaulting to
  `UMovieGraphSequenceDataSource` (`MovieGraphDataTypes.cpp:14`) [verified 2026-09-30].
- **Time units:** every `FFrameTime` parameter is in **tick-resolution** units (the header says so for Sync and Jump,
  `:284, :296`; the stock Jump converts tick→display explicitly, `MovieGraphSequenceDataSource.cpp:355-362`). At
  24000/1, one display frame = 1000 ticks.

| Override | Exact signature (`MovieGraphDataTypes.h`) | Behaviour |
|---|---|---|
| `CacheDataPreJob` | `virtual void CacheDataPreJob(const FMovieGraphInitConfig& InInitConfig)` `:303` | Disables screen messages and game-viewport world rendering, mirroring `MovieGraphSequenceDataSource.cpp:27-37` [verified 2026-09-30]. Locates the prepared `AUsdStageActor` (set up by the executor, §6). Asserts the §3 render invariant (no `ALevelSequenceActor` references the helper sequence; nothing is playing). |
| `RestoreCachedDataPostJob` | `virtual void RestoreCachedDataPostJob()` `:304` | **Omitted from the 2026-09-28 table.** Restores `GAreScreenMessagesEnabled` and `bDisableWorldRendering`, as the stock source does (`MovieGraphSequenceDataSource.cpp:46-52`). |
| `UpdateShotList` | `virtual void UpdateShotList()` `:305` | Builds one `UMoviePipelineExecutorShot` for the job's shot. `ShotInfo` fields are public (`MovieRenderPipelineDataTypes.h:522-597` [verified 2026-09-30]). `TotalOutputRangeRoot` (`:594`, `TRange<FFrameNumber>`, ticks, **half-open**) = `[localFirst·1000, (localLast+1)·1000)` (S-G), so MRQ's `{frame_number}` = shot-local 1001-based. `OuterToInnerTransform` = identity. `SubSectionHierarchy` = null (tolerated, `MovieGraphPipeline.cpp:583` [verified 2026-09-30]). |
| `GetTickResolution` | `virtual FFrameRate GetTickResolution() const` `:279` | `24000/1` (v1 validation guarantees it). |
| `GetDisplayRate` | `virtual FFrameRate GetDisplayRate() const` `:282` | `24/1`. |
| `SyncDataSourceTime` | `virtual void SyncDataSourceTime(const FFrameTime& InTime)` `:285`. **Tick units** (header comment). | **Per Q11 (RULED 2026-09-30, "agreed"):** use `InTime` as given; under temporal 1 + FrameCenter the MRQ offsets cancel so it is an integer tick time. Convert ticks → display frames. **Reject unless subframe == 0.** Clamp the integer to `[stageFirst, stageLast]` (§4). Map local → stage, then `SetTime`, then assert `GetTime()`. Float-residual caveat OPEN (S-A "Q11 verification"; spike S3d). ~~PROPOSED per S-A: take the un-offset `CurrentTimeInRoot` of the current shot.~~ [SUPERSEDED 2026-09-30; kept only as the fallback if S3d shows a residual and the lead rules for it.] |
| `JumpDataSource` | `virtual void JumpDataSource(const FFrameTime& InTimeToJumpTo)` `:297`. **Tick units.** Called with the same `FinalEvalTime` as Sync, when MRQ moves backwards (`MovieGraphCoreTimeStep.cpp:556-559`). | Same path as Sync. |
| `InitializeShot` | `virtual void InitializeShot(const TObjectPtr<UMoviePipelineExecutorShot>& InShot, const FFrameTime& InEvalTime)` `:306`. **Tick units, no centering offset**; = shot start minus warm-up (`MovieGraphCoreTimeStep.cpp:115-134`). | Same path as Sync, like the stock source (`MovieGraphSequenceDataSource.cpp:368-374` [verified 2026-09-30]). |
| `PlayDataSource` / `PauseDataSource` / `StopDataSource` | `virtual void PlayDataSource()` `:288` / `PauseDataSource()` `:291` / `StopDataSource()` `:294` | No-ops. No player exists. |
| `ExpandShot` | `virtual void ExpandShot(const TObjectPtr<UMoviePipelineExecutorShot>& InShot, const int32 InLeftDeltaFrames, const int32 InLeftDeltaFramesUserPoV, const int32 InRightDeltaFrames, const bool bInPrepass)` `:311-312`. **Display-frame counts** (the stock source converts them to ticks, `MovieGraphSequenceDataSource.cpp:238-240`). | No-op. The clamp handles the warm-up back-track (§4). |
| `CacheHierarchyForShot` / `RestoreHierarchyForShot` / `MuteShot` / `UnmuteShot` | `:307-310`, each `(const TObjectPtr<UMoviePipelineExecutorShot>&)` | Base defaults (no-op). They are only meaningful for a sequence hierarchy. Listed so the omission is deliberate. |
| `GetCameraInformation` | `virtual TArray<UE::MovieGraph::FMinimalCameraInfo> GetCameraInformation(UMoviePipelineExecutorShot* InShot, bool bIncludeSidecar) const` `:318` | §3 camera row. With `bIncludeSidecar`: one entry per `InShot->SidecarCameras`, defaulted if unresolved (header contract `:314-317`); v1 has none, so an empty array. |

**Named fallback (finding 4):** a Theatre-owned `SetTime` + HighResShot / scene-capture loop is **preview only**. It
loses passes, Cryptomatte and MRQ AA. It is never selected silently. If MRQ cannot be driven, the render refuses with a
named error.

---

## 6. Child executor contract — `UTheatreRenderExecutor`

- **Selected by** `-MoviePipelineLocalExecutorClass=/Script/TheatreRender.TheatreRenderExecutor`.
  - That is option 2 at `MovieRenderPipelineCommandLine.cpp:212-216`; the flag is parsed at `:159` and the class is
    loaded at `:91-116` [verified 2026-09-30].
  - A class that fails to load is `Fatal` (`:104`).
  - The command-line render starts after the first map load plus two ticks (`MovieRenderPipelineCoreModule.cpp:72,
    92-95`).
  - A queue is optional for custom executors (`:330-335` [verified 2026-09-30]), so none is passed.
    `-TheatreRenderManifest="<abs path>"` points to the manifest.
- **Why stock executors cannot be used:**
  - The in-process executor hard-fails on a null `Job->Sequence` (`MoviePipelineInProcessExecutor.cpp:46-56`, and
    `CastChecked` at `:289`) [verified 2026-09-30].
  - It passes a default `FMovieGraphInitConfig()` (`:162` [verified 2026-09-30]).
  - Its delayed-init graph path is commented out (`:186` [verified 2026-09-30]).
- **This is the only place `DataSourceClass` is set, and it runs inside the child** (answers orchestrator point 4).
- **Sequence:**
  1. Parse and validate the manifest. Strict per ADR 58; any failure exits with a validation code.
  2. The world comes from the command-line URL `"<map>?game=/Script/MovieRenderPipelineCore.MoviePipelineGameMode"`,
     the same trick as `MoviePipelineNewProcessExecutor.cpp:88` (`?game=`) and `:209` (boot map) [verified
     2026-09-30]. Which map is DEFERRED (Q6, §7).
  3. ~~Register the `-game` translators (F1), gated on `-TheatreRenderManifest` so ordinary games are unaffected.
     This must happen before any stage load.~~ [OBSOLETE 2026-09-30, editor route: F1 closed. Replaced by the S1d
     recommendation that `-TheatreRenderManifest` gates Theatre module side effects at `StartupModule`, before any stage load.]
     **[Annotation on steps 1-2: the `-MoviePipelineLocalExecutorClass` command-line path and the `?game=` URL are the
     `-game`-style trigger. The spike instead reached PIE in editor mode via `-ExecutePythonScript` and a console command.
     The editor-mode trigger is UNRESOLVED (see "Editor-route consequences"); the map (Q6) is a Phase 0 input.]**
     **[2026-10-01: the trigger is RESOLVED for the spike (a C++ driver, no Python) and the map is RULED (Q6, §7). The
     product child, per the 2026-10-01 section, also: creates the unsaved level via `NewMapFromTemplate(world.map, false)`;
     passes the no-pawn game mode as `GameModeOverride`; forces the USD Save-Layers dialog settings to `NeverSave` in memory;
     writes `render_result.json` before quit.]**
  4. Stage actor: **exactly one** → repoint; **zero** → spawn; **two or more** → refuse, because a double render is
     ambiguous. **Before** `SetRootLayer`: `Sdf.Layer.FindOrOpen({seq}_scene.usda)`, insert `manifest.clipsLayer` at
     sublayer index 0 in memory, and hold (pin) that layer object so the stage actor's open returns the same edited
     layer; never save it (spike scene-assembly correction, §3; this is the order the spike ran and proved —
     inserting AFTER load would rely on the stage actor's live sublayer-insert resync, which is unproven here). Apply all manifest `stageActor` fields **before** `SetRootLayer`, because each setter otherwise
     triggers `LoadUsdStage` (`USDStageActor.cpp:2529-2821` [verified 2026-09-30: every setter from
     `SetInitialLoadSet` `:2529` to `SetInvertFilters` `:2810-2821` calls `LoadUsdStage`; was cited `:2652-2710`]).
  5. Wait until the stage is `OpenedAndLoaded` and asset tasks are done. Re-derive the clip windows and compare them
     with the manifest. Resolve `cam_<scope>`. Assert the §3 render invariant.
  6. Write `render_provenance.json`: every used layer with SHA-256, engine build, plugin version.
  7. For each shot, create a job whose graph is the code-built preset (§8), with a per-shot output directory:
     `NewObject<UMovieGraphPipeline>(World)` → `Initialize(Job, InitConfig{DataSourceClass=UTheatreRenderDataSource})`.
     `Job->Sequence` stays null. Tokens that read it (`MovieGraphConfig.cpp:412` [verified 2026-09-30]) are not
     used.
  8. Each frame: update `render_status.json` and poll `cancel.request`. On cancel, call `RequestShutdown()` then
     `Shutdown()`, the documented graceful path (`MoviePipelineInProcessExecutor.cpp:213-214` [verified
     2026-09-30]).
  9. Exit via `RequestExitWithStatus` with an explicit code (§10). **Caveat (S-E):**
     - If the executor broadcasts `OnExecutorFinished`, `FMovieRenderPipelineCoreModule` requests exit **0**
       regardless of outcome (`MovieRenderPipelineCommandLine.cpp:68, 74-83`).
     - On Windows a non-forced `RequestExitWithStatus` is `PostQuitMessage(ReturnCode)`
       (`WindowsPlatformMisc.cpp:1517-1521`). Which of two posted codes becomes the process exit code is
       **[UNVERIFIED]**.
     - **PROPOSED:** set the explicit code last, or with `Force=true` after flushing. Phase-0 must prove that
       non-zero codes reach the parent.
     - **Spike Finding C (2026-09-30): the exit code is not a reliable success signal at all.** Run 4 rendered
       successfully, logged "Exiting.", then died 0xC0000005 after the log closed (exit -1073741819); static-stage runs
       exited 0. **PROPOSED:** the child writes a completion marker BEFORE quitting (e.g. `render_manifest.json`
       `status = complete` plus the written file count); the parent trusts the marker and uses the exit code only as a
       secondary signal. `Saved/Crashes/UECC-*` directories (Finding B, a handled `ensure`) are not failures.
- **AC5:** Theatre code creates no `ULevelSequence`, and none is handed to MRQ. `AUsdStageActor` still owns its own
  transient internal one (`USDStageActor.h:487-488` [verified 2026-09-30]). That object is not an asset and is never
  saved. It is never passed to MRQ and is **never evaluated** (§3 invariant). The AC5 test must state all of this.

---

## 7. Editor-side preflight (TheatreRenderEditor). All-or-nothing; failures aggregated and named per shot (AC4)

| ID | Check | Result |
|---|---|---|
| V1 | Timeline is in scene mode (no `CurrentShot`) | refuse |
| V2 | No GenAnim bake running (same guard family as `CanLeaveCurrentShot`, `TheatreTimeline.h:294-301` [verified 2026-09-30]) | refuse |
| V3 | Exactly one `AUsdStageActor`, loaded, `RootLayer` = `{seq}_scene.usda` | refuse |
| V4 | Save every **dirty, non-anonymous, non-session** layer in the stage's used-layer set (C++ `UE::FSdfLayer`; Python-authored edits share the same Sdf registry in-process). Any save failure refuses. Saved layers are listed in the manifest. | refuse on fail |
| V5 | Clip metadata resolves per §4 (index by path, slope 1, integral, contiguous: next `active` == `eff_end + 1`) | refuse |
| V6 | `ActiveCamera` is non-empty and a `UsdGeomCamera` on the shot root stage. `cam_<scope>` is a `UsdGeomCamera` on the scene stage. The shot's clip layer authors time samples on `cam_<scope>.xformOp:translate`. This proves the bake happened, because the bake can no-op (`_bake_active_camera_to_clip.py:103-108` [verified 2026-09-30: was `:102-107`]). | refuse |
| V7 | Clip freshness: the shot's `lay`/`edits` layers are not newer (mtime) than its `_clip.usda` | refuse ("enter and exit the shot") |
| V8 | TCPS == FPS == 24 | refuse |
| V9 | Render dir `{RootPath}/{proj}/renders/{seq}/{shot}/` creatable and writable; `v###` claimed (ADR 59; ~~"Shot dir writable"~~ [SUPERSEDED 2026-09-30, Q9]) | refuse |
| V10 | Editor world package dirty, or an untitled template instance with added actors | **warn** (ratified) |
| V11 | Session layer has opinions (e.g. outliner visibility / payload toggles). These are not rendered. | warn |
| V12 | Child executable resolves (spike S1). [Annotation 2026-09-30: the child is stock `UnrealEditor.exe`, editor mode + PIE; resolve it explicitly, because `GetExecutableForCommandlets()` returns `Theatre.exe` under the shell (§11).] | refuse |
| V13 | **NEW (shot-wise only, RULED 2026-09-30).** The requested range is exactly one clip window `[first, last]` of a shot in `scene_clips`. A range spanning a clip boundary, a sub-range, a superset, or the whole scene is refused with the shot(s) named. (Plan P2.4.) | refuse |
| V14 | **NEW (resolution, Q8' RULED 2026-09-30; the rule set is the main agent's design, approved by the lead's ruling).** Resolve the shot's output resolution from `UTheatreRenderSettings` and the render camera's filmback. (a) `horizontalAperture` or `verticalAperture` of `cam_<scope>` is time-varying within `[stageFirst, stageLast]` (more than one distinct value across the authored samples in the window): **refuse**, shot named, because one image sequence has one size. (b) Filmback unauthored (no `horizontalAperture`/`verticalAperture` opinion, or a non-positive value): fall back to 16:9 and **warn**. (c) `Explicit` mode whose aspect differs from the filmback aspect by more than the rounding tolerance: **warn** (the frame will be letterboxed by CineCamera constrain-aspect, which stays ON). (d) Resolved width or height not a positive integer: **refuse**. The resolved size and its provenance are written to the manifest (ADR 58 `output`). | refuse (a, d) / warn (b, c) |
| V15 | **NEW (2026-10-13, ADR 65).** Census of `theatre:tagColor` on the live stage's chr/prp/env slots (`TheatreRender::CountColourTags`). Untagged slots render grey in the `tagColour` part; the warning names up to five and counts the rest. Never a refusal: beauty and the Cryptomatte mattes are unaffected. | warn |

**No Python/`theatre_dispatch` on this path** (point 12). Every read above goes through `UE::FUsdStage`/`FSdfLayer`
wrappers or `pxr` in `TheatreRender/Private`, which is RTTI-confined like `TheatreMeshTranslator.Build.cs:12-17`
[verified 2026-09-30].

### Which map: ~~DEFERRED 2026-09-30~~ **RULED 2026-10-01 (Q6)**

> **RULED (lead, 2026-10-01): "3. make that configurable in the DefaultTheatre.ini, with the default being set to the
> Template_Default map".**
> - Setting: `UTheatreRenderSettings::RenderLevel` in the `TheatreRender` module (`UCLASS(Config=Theatre, DefaultConfig)`), file
>   `DefaultTheatre.ini`, section `[/Script/TheatreRender.TheatreRenderSettings]`, default
>   `/Engine/Maps/Templates/Template_Default` (also the code default when the key is absent).
> - The editor resolves it into the manifest as `world.map` (ADR 58). The child never reads the setting.
> - The child creates an UNSAVED level from that template with `UEditorLoadingAndSavingUtils::NewMapFromTemplate(path, false)`
>   (NOT `ULevelEditorSubsystem::NewLevelFromTemplate`, which always saves). This is a third option beyond (a) and (b) below
>   and avoids (b)'s save kill-shot.
> - Residual parity risk: for the default value, none beyond what is recorded under "Facts" (the child's Floor / PlayerStart /
>   sky / lighting match the lead's blank-shell map). A non-default `RenderLevel` is the setter's parity risk.
> - Everything under this heading below is history. The "revisit before P4" line is closed.

> *Superseded 2026-09-28 PROPOSED text:* "`world.map` = the editor world's package if it exists on disk; otherwise a
> Theatre setting `RenderFallbackMap`, default `Template_Default`, plus a V10 warning ... Lead to confirm (Q6)."

- **Ruling (lead, verbatim):** "flag this, but don't worry about this as of now. we aren't using any actor settings in
  a meaningful way."
- **Facts:**
  - In the blank shell, the editor world is an **untitled template instance** of
    `/Engine/Maps/Templates/Template_Default` (`TheatreEditorRun.cpp:604-633` [verified 2026-09-30]). It has no
    package on disk.
  - With an external show project, the editor world is that project's own startup map.
  - The Theatre stage actor is spawned at runtime (`TheatreOpenUsdStage.cpp:41-53` [verified 2026-09-30]), so the
    blank-shell child spawns its own.
- **Options recorded:**
  - **(a) Plugin-shipped render map** that mirrors the preloaded actors (floor/sky/lights of `Template_Default`).
    Deterministic and farm-friendly. **Parity risk:** anything the artist added to the editor world is missing from
    the render, silently, apart from the V10 warning.
  - **(b) Snapshot the current level at Render.** Parity by construction. Kill-shots: saving the unsaved
    `Template_Default` copy (writes a package the user never asked for), and a non-`/Game` map failing to load in the
    child.
- **Pulled forward 2026-09-30 by the editor-route ruling:** an editor-mode child must open a map before PIE, so Q6 is now a
  Phase 0 input. **Main agent's recommendation (NOT a lead ruling):** an unsaved new level from `Template_Default` (what the
  spike driver did; nothing is saved, avoiding option (b)'s save kill-shot). Q6 stays **DEFERRED** status-wise unless the
  lead rules.
- ~~**Phase 0 uses whichever loads.** The decision is revisited **before P4**. The parity risk is recorded, not
  mitigated, in v1.~~ [CLOSED 2026-10-01 by the Q6 ruling above.]

---

## 8. Fixed render preset v1 (PROPOSED unless marked; two-way door, versioned as `preset.id` in the manifest)

| Item | v1 value | Note |
|---|---|---|
| Graph | Built in C++ via `ConstructRuntimeNode` (`MovieGraphConfig.h:1037`), `AddNode` (`:722`) and `AddLabeledEdge` (`:666`) [verified 2026-09-30] | Reviewable, no binary asset. **Spike S5:** a transient config survives `DuplicateJobAndConfiguration` (`MovieGraphPipeline.cpp:195-274` [verified 2026-09-30]). Fallback: a lead-authored `.uasset` in plugin Content. **[2026-10-01, PROVEN by S5: the code-built transient graph rendered; the fallback is not needed. Trap: `AddLabeledEdge`'s return value is `bConnectionBrokeOtherEdges` (`.cpp:742`), so success reads as FALSE; verify edges with `GetAllConnectedPins().Contains`.]** |
| Beauty + normal + depth | One multi-layer EXR (`UMovieGraphImageSequenceOutputNode_MultiLayerEXR`, `MovieGraphImageSequenceOutputNode.h:252` [verified 2026-09-30]). Normal/depth come from the deferred node's additional post-process materials `MovieRenderQueue_WorldNormal` / `MovieRenderQueue_WorldDepth` (`MovieRenderPipeline/Content/Materials/` [verified 2026-09-30]). **Depth 32-bit: ACCEPTED 2026-09-30 (Q7).** Beauty half, normal half: PROPOSED. | **Q7 reconciled (S-B).** The multi-layer EXR node has **no** bit-depth property (only `Compression`, `LosslessCompression`, `CompressionLevel`, `bMultiPart`; `MovieGraphImageSequenceOutputNode.h:155-197, 366`). Bit depth is **per layer**: the writer loops the layers and writes each as `Imf::HALF` or `Imf::FLOAT` from that layer's own pixel data (`MoviePipelineEXROutput.cpp:207-293`). A post-process material with `bHighPrecisionOutput` delivers 32-bit pixel data (`MoviePipelineDeferredPasses.h:43-45`; `Graph/Renderers/MovieGraphDeferredPass.cpp:672-676`). The stock `depth` entry already defaults to 32-bit (`MovieGraphDeferredPassNode.cpp:194-199`). **So Q7 forces neither a whole-file 32-bit EXR nor a separate depth file.** *Superseded 2026-09-28 note: "Half-float depth loses precision (about 8 cm step near 100 m). The brief asked for half for the whole file."* That premise was wrong: there is no whole-file setting. **[2026-10-01, S5 PROVEN: multi-part ZIP EXR; `FinalImage` RGBA half, `depth` RGBA float32, `normal` RGBA float32; display = data window. Multi-part KEPT (lead: "you didn't have to do that, leave the setting at what it was previously please"). RULED "5. yes and yes": the beauty part is `beauty`, not `FinalImage`; depth is ONE float32 channel `Z`, not RGBA; normal stays RGB float32 + A. Mechanism (the main agent's decision, not a lead ruling; BUILT and VERIFIED in the spike 2026-10-01, see the 2026-10-01 section): a per-frame post-render EXR rewrite with UE's bundled OpenEXR, because MRQ cannot rename the part or drop depth channels (`MovieGraphWidgetRendererBaseNode.cpp:266`, `MoviePipelineEXROutput.cpp:507-517`). Consequence: no unnamed primary RGBA layer (`MovieGraphImageSequenceOutputNode.cpp:910-912`), so a Nuke Read defaults to the first layer or the artist picks `beauty`. Detail: ADR 59.]** **Colour (RULED, "4. make it scene linear"): `bDisableToneCurve` on the deferred node, so beauty is scene-linear (ADR 58 `preset.toneCurve`). CONFIRMED by data 2026-10-01: beauty max 2.6, 13-31% of pixels per channel above 1.0 (old output peaked at 0.77). Viewing guidance CHANGES: the DJV view "Video (colorimetric)" fit the old display-referred output and is now WRONG for beauty; use a tone-mapping view, e.g. ACES 2.0 SDR 100 nits Rec.709 in the built-in cg-config (main agent's guidance). Depth/normal: Raw.** |
| Cryptomatte | Separate EXR. Theatre Object-ID node (ADR 60), 32-bit (`FLinearColor` output, `MovieGraphObjectIdPass.cpp:131-176`), lossless (forced by `GetForceLosslessCompression`, `MovieGraphObjectIdNode.h:28` [verified 2026-09-30]). The stock node is `final` (`:16`), and its naming helper is `Private/` (`MoviePipelineObjectIdUtils.h:113-205` [verified 2026-09-30]). The Theatre node must therefore be a sibling `UMovieGraphImagePassBaseNode` with its own naming (S-F). | spike S4 **[DEFERRED 2026-10-01, doc 63; not part of v1 until S4 resumes]** |
| Resolution | ~~1920×1080. **ACCEPTED 2026-09-30 (Q8).**~~ [REVERSED 2026-09-30, Q8', lead: "ok, do this, but see if you can make this configurable; pretty sure this is not a one way gate"] **Derived per shot from the render camera's filmback aspect `vAp/hAp`, read at the shot's first frame.** Policy in `UTheatreRenderSettings` (`UDeveloperSettings`, ~~`Config=Editor`~~ **`Config=Theatre, DefaultConfig` in the `TheatreRender` module, `DefaultTheatre.ini` section `[/Script/TheatreRender.TheatreRenderSettings]`, 2026-10-01**, Project Settings → Plugins → Theatre Render): `ResolutionMode` = `FitWidth` (default) \| `FitHeight` \| `Explicit`; `ResolutionAnchor` (int, default 1920; natural value for `FitHeight` is 1080); `ExplicitResolution` (`FIntPoint`, `Explicit` only); `bRoundToEven` (default true). **FitWidth:** W = anchor, H = anchor × vAp/hAp rounded to even. **FitHeight:** H = anchor, W from the aspect. **Explicit:** fixed W×H. The **resolved** size is written into the manifest per shot (ADR 58 `output.resolution`, provenance `output.resolutionPolicy`); the child never reads `UTheatreRenderSettings`. | ~~Warn when the camera filmback aspect differs from 16:9 by more than 1%.~~ Evidence: the spike rendered 1920×1080 through `cam_sc_01` (hAp 24.89 mm, vAp 10.41 mm, aspect 2.391, the same on all 5 sc_01 cameras); CineCamera constrain-aspect letterboxed it with about 138 px black bands top and bottom (spike frame `.Layer1.0350.jpeg`). sc_01 now resolves to 1920×804 **[PROVEN by S5, 2026-10-01: `FitWidth`, anchor 1920, no bands]**. **Constrain-aspect stays ON in every mode:** it is a no-op when the aspects match and a visible failure, not silent reframing, when they do not. **Rejected alternative (recorded):** turn constrain-aspect off and render 16:9. UE would fill the frame by extending the vertical FOV beyond the filmback, showing content outside the composed frame with no error. Rounding: "rounded to even" is taken as `round(H/2)*2`, so 1920 × 10.41/24.89 = 803.06 → 804; the residual aspect error (1920/804 = 2.388 vs 2.391, about 0.13%) is under 1 px of letterbox, which V14(c) treats as within tolerance. Preflight: V14. |
| Sampling | **Spatial 1, temporal 1 (ruled), shutter `FrameCenter` (Q11 RULED 2026-09-30, "agreed"; ~~`FrameOpen`~~ [SUPERSEDED]).** No temporal-sample motion blur in v1. AA method: **PROPOSED, open**; S6/S7 inform it. Engine post-process (velocity) motion blur on or off: ~~**OPEN**~~ **RULED 2026-10-01 (lead: "configurable please"): configurable via `UTheatreRenderSettings::bMotionBlur`, DEFAULT OFF; off sets `r.MotionBlurQuality 0` at `SetByCode` priority and restores it after the run; the resolved value is `preset.motionBlur` in the manifest (ADR 58).** It does not change the sample times under FrameCenter (the two offsets cancel, S-A), but MRQ still derives both offsets from `MotionBlurAmount` (`MovieGraphCoreTimeStep.cpp:723-737`), so the float-residual caveat in S-A applies if that amount is not the default. | *Superseded 2026-09-28 row: "Spatial 1, temporal 8, AA override none, shutter FrameOpen — Determinism + motion blur. Cost is 8 × AnimatePrims per frame; spike S7 measures. Fallback: temporal 1 + TSR."* The sub-frame ruling wins. |
| Warm-up | 32 engine warm-up frames, ~~`bEmulateMotionBlur = false` (`MovieGraphWarmUpSettingNode.h:41, 58`; the true branch evaluates a non-integer time, §4)~~ **first-frame emulation ON (`bEmulateFirstFrameMotionBlur = true`, the default graph's value), RULED (lead, 2026-09-30: "agreed")**, held at the first frame (§4) | Lumen/TSR history comes from the shot's own content only. ~~Emulation off was mutually exclusive with holding at the first frame~~ (with it off, warm-up walks back into the previous shot, `MovieGraphCoreTimeStep.cpp:178-183`; spike frame 361 ghosted from cross-shot TAA). The emulation's discarded non-integer sample is snapped by the data source (§4). **[2026-10-01, RULED "go ahead and prime the frames": 2 PRIMING frames per shot. The MRQ range is `[first-2, last]`, every stage time is clamped to >= `first`, the priming files (numbered below `first`) are deleted, and on each priming OUTPUT frame the data source runs `FlushRenderingCommands()` then `GShaderCompilingManager->FinishAllCompilation()`. Priming alone did NOT fix the corrupt first-frame depth/normal; the flush did (time-based async shader compilation). Child constants, not manifest fields (ADR 58). Open: the deletion conflicts with ADR 59 "never delete files" (ADR 59, "Implementation conflicts").]** |
| Handles | 0 | Handles would read neighbouring shots on the scene stage. |
| Burn-ins, audio | Off | Non-goals |
| Preview movie | `MovieRenderPipelineMP4Encoder` (Runtime, `MovieRenderPipeline.uplugin:80-85` [verified 2026-09-30]) H.264. ProRes only if the ProRes plugin is enabled. | optional |

---

## 9. Reproducibility and AC3' (**AC3' ACCEPTED 2026-09-30, Q3**; the rest PROPOSED)

- `v###/render_manifest.json` = the exact manifest the child executed, copied in before launch.
- `v###/render_provenance.json`, written by the child. It lists every layer USD actually opened (root, sublayers, clip
  assets, clip manifest, payload and reference targets) with SHA-256, plus engine build, GPU and driver. These are the
  same fields MRQ puts in the header (`MoviePipelineUtils.cpp:1124-1140` [verified 2026-09-30: `GetCachedGPUDriverInfo`
  is `:1124-1140`, was cited `:1120-1140`]).
- **"Same files in"** = equal manifest (ignoring `writer.*` and `renderId`) **and** equal provenance hash set.
- **AC3' definition (Q3, accepted):** take two renders with same-files-in on the same machine and driver. **Every
  decoded channel of every EXR is pixel-identical** (e.g. `oiiotool --diff` failthresh 0). EXR headers are excluded.
  The Cryptomatte manifest attribute is compared separately for equality.
- ~~If spike S6 shows Lumen/GPU nondeterminism, the fallback would be a tolerance on beauty only (exact on depth,
  normal and crypto). **That fallback still needs a lead ruling (OPEN).**~~
- **Q3 RULED 2026-10-01 (lead: "1. agree" to the recommendation after S6): AC3''.**
  - **S6 evidence** (shot 361..601 rendered twice, `render_spike/Tools/exr_diff.py` / `exr_diff_stats.py`): depth and normal
    BIT-IDENTICAL from frame 363 on; snaps identical (one, at 361.499). Beauty is NOT bit-identical: frame 450 has about 12%
    of pixels differing, mean |d| about 0.001-0.003 linear (about 0.3% of value), p99 < 0.01, max 0.07, as fine per-pixel noise
    on lit surfaces plus one sky blob (probably the template's VolumetricCloud): stochastic temporal lighting
    (Lumen / VSM / TSR), not exposure. Theatre on vs off differs by at most 0.02 (same envelope). So timing, animation and
    geometry are deterministic; shading is not, without changing the look.
  - **AC3'':** non-lighting AOVs (depth, normal, any other non-lighting pass) and timing are bit-identical (decoded channels,
    headers excluded, as AC3'); **beauty is within a tolerance**. Proposed tolerance (the numbers are the main agent's, recorded as
    proposed, not independently chosen by the lead): per-pixel |d| <= 0.1 and mean |d| <= 0.005, linear.
  - **Rejected alternative:** force determinism (Lumen off, fixed exposure, fixed cloud seed). It breaks parity with the lead's
    editor look.
  - **Caveats (not resolved):**
    - The tolerance was measured on the OLD display-referred beauty (max value 0.77). Beauty is now scene-linear (values can
      exceed 1.0), so an absolute |d| <= 0.1 means something different; **re-measure on the scene-linear output**.
    - The frame-361/362 depth/normal differences came from the first-frame bug that priming plus the shader flush fixed
      (§2026-10-01 findings). S6 was not re-run after the fix, so "bit-identical from the first frame" is unproven.
- Paths: all paths are relative to `project.rootPath`, the only machine-specific value. A farm worker remaps that one
  field. Absolute `T:` paths inside USD layers are out of scope (CLAUDE.md: sweep refs are absolute).

---

## 10. Progress, cancel, exit (PROPOSED; two-way door)

The stock new-process executor offers nothing here: only a return code, and cancel is `TerminateProc`
(`MoviePipelineNewProcessExecutor.cpp:258-302` [verified 2026-09-30]). Its `-messaging` flag (`:71` [verified
2026-09-30]) is not a progress API we can rely on.

**File channel, inside the claimed `v###`:**

- `render_status.json`: `{state, shotIndex, shotCount, frame, framesTotal, updatedUtc, message}`. The child rewrites
  it at most 4 Hz. The editor polls it at 2 Hz on a core ticker and treats an unreadable file as "no update".
- `cancel.request`: the editor creates it. The child sees it within one frame and shuts down gracefully. After a 60 s
  timeout the editor calls `TerminateProc` and records `state=killed`.
- **Exit codes:** 0 ok, 2 manifest invalid, 3 validation mismatch, 4 cancelled, 5 pipeline error. Anything else is a
  crash. **Delivery of non-zero codes is at risk (S-E, §6 step 9). Phase-0 must prove it.** [Spike Finding C, 2026-09-30:
  a successful render can exit 0xC0000005 after the log closes. The parent decides success from the child's completion
  marker (written before quit), and treats the exit code as secondary. "Anything else is a crash" is therefore unsafe on
  its own.]
  **[2026-10-01: the completion marker is `render_result.json` (ADR 59), proven in S5/S7. The post-success teardown crash
  persists (`EXCEPTION_ACCESS_VIOLATION 0x0`, observed exit 3) and is an ACCEPTED KNOWN ISSUE. Contradiction: exit 3 on a
  SUCCESSFUL run collides with the contract above, where 3 = validation mismatch, so the parent must read the marker first.
  Delivery of the real codes 2 and 4 (forced validation failure / forced cancel) is still unproven (S1c).]**
- The final state is written to `render_status.json`. The editor opens the folder only on 0, **and** only when
  `render_status.json` says `state=done`, as a belt-and-braces guard against the S-E race (PROPOSED).
- **AC9:** the editor never blocks. Launch is `bLaunchDetached`; all polling is on a ticker. **Risk:** GPU contention,
  because the editor disables CPU throttling so its viewport keeps rendering (`TheatreEditorRun.cpp:598-601`
  [verified 2026-09-30]).

---

## 11. Child executable (orchestrator point "which exe"). **Spike S1**

- The stock new-process executor gets its binary from `FUnrealEdMisc::GetExecutableForCommandlets()`
  (`MoviePipelineNewProcessExecutor.cpp:222`), which forwards to LauncherServices (`UnrealEdMisc.cpp:2252-2256`).
  That returns **the running executable**, swapped for a `-Cmd` sibling only if one exists on disk
  (`LauncherServices/Private/LauncherServicesModule.cpp:72-99` [verified 2026-09-30]). Under the shell that is
  **`Theatre.exe`**. `bBuildAdditionalConsoleApp=false` (`TheatreEditor.Target.cs:35` [verified 2026-09-30]), so
  there is no `-Cmd` variant.
- `Theatre.exe` uses a custom launch module that never calls `EditorInit()` and builds its own window
  (`TheatreEditorRun.cpp:409-419, 649-656` [verified 2026-09-30: doc comment `:409-419`, window `:649-656`; was cited
  `:411-416, 649+`]). Whether it survives `-game` is **[UNVERIFIED]** (spike S1).
- **[SUPERSEDED 2026-09-30 by the child-route ruling ("it will *have* to be the editor route.")** The child is stock
  `UnrealEditor.exe` in editor mode + PIE. Options (a) and (b) below (`-game`) are struck. Resolve the exe explicitly (not via
  `GetExecutableForCommandlets()`, which returns `Theatre.exe` under the shell), log the exe and full command line (spike S1),
  and confirm the stock `UnrealEditor` target is built (it was not in this tree before the spike).**]**
- ~~**PROPOSED order of preference:**~~
  - **(a)** The same binary as the parent with `-game`, plus an early branch in `TheatreEditorLauncher` that runs a
    stock `-game` loop with the same `/Game` repoint (`TheatreEditorRun.cpp:643-647` [verified 2026-09-30]). Plugin
    and module parity is then automatic.
  - **(b)** `UnrealEditor-Cmd.exe <project> -game`. Plugin parity then relies on `.uproject` + `.uplugin` alone,
    **not** `Target.cs EnablePlugins`, and parity must be proven.
- **Never hard-code (b) silently.** The launcher logs the resolved exe and full command line, as MRQ does
  (`MoviePipelineNewProcessExecutor.cpp:230-231` [verified 2026-09-30]).

---

## 12. Cross-cutting

| Concern | Decision |
|---|---|
| Security | Manifest paths are resolved under `project.rootPath`. The child refuses any output dir outside `{RootPath}/{proj}/renders/{seq}/{shot}/` (~~`{shotDir}/render/`~~ [SUPERSEDED 2026-09-30, Q9]). No shell interpolation: `CreateProc` with a quoted argument string. |
| Observability | The child writes an absolute log into `v###/render.log` (`-abslog`). The editor surfaces the last status message and the log path on failure. The data source logs every clamp once per shot, and every snapped sub-frame time with its residual (S-A, whole-frame rule). |
| Performance | Two processes each hold the stage (2× RAM/VRAM). ~~F1 skel bake at load.~~ [F1 obsolete, editor route.] ~~Roughly 1.5 min editor boot per render (accept for v1, measure in S7; paid once per Render click because shots run sequentially in one child).~~ **[S7 MEASURED 2026-10-01: about 42 s fixed per child process; about 47-70 ms/frame at 1920x804 on the blockout scene; paid once per Render click (one child for N shots). Heavier assets, Lumen quality and a cold DDC / shader cache are NOT measured.]** Headless is acceptable with a startup flash (<= 1 s) and a ~5 s slow-task dialog (lead: "6. yes"). Temporal cost is now 1× `AnimatePrims` per frame (temporal = 1). |
| Farm room | Manifest + provenance + relative paths + an exit-code contract are farm-ready. Submission itself is not built. |
| Agent surface | None (non-goal). No `theatre_dispatch` handler. |

---

## 13. Orchestrator's 12 points: disposition

| # | Point | Resolution |
|---|---|---|
| 1 | Time base | **Resolved from source + ruled** (§4). Both bases carried, derived from clip metadata. Inclusive end **RULED n+1 (Q4, 2026-09-30)**. Sub-frame **RULED**; mechanism **RULED via Q11** (FrameCenter, "agreed"); float-residual caveat OPEN (S-A). |
| 2 | ActiveCamera type | **Resolved:** `FString` prim path (`TheatreShots.h:92-94`). Render camera = `cam_<scope>`, **ACCEPTED (Q1)**. |
| 3 | AC3 | **Resolved:** bit-identical is impossible (F3). **AC3' ACCEPTED (Q3).** GPU determinism → spike S6; ~~the tolerance fallback is OPEN~~ **AC3'' RULED 2026-10-01 ("1. agree")**. |
| 4 | Child executor / DataSourceClass | **Resolved:** custom executor via `-MoviePipelineLocalExecutorClass`, no queue, no Sequence required (§6). Exit-code delivery → phase-0 (S-E). |
| 5 | Reproducibility | **Resolved (design):** manifest + provenance hashes + single root (§9). |
| 6 | `v###` race | **Resolved:** `CreateDirectory` is not exclusive (`WindowsPlatformFile.cpp:1798`, `|| ERROR_ALREADY_EXISTS`), so claim by rename (`MoveFileW`, `:1218`) (ADR 59) [verified 2026-09-30]. |
| 7 | fps | **Resolved:** TCPS == FPS == 24 enforced; tick res 24000 (§4). |
| 8 | Cryptomatte by prim path | **Partially.** Default naming is actor label / component name (`MoviePipelineObjectIdUtils.h:113-205`, `Private/` [verified 2026-09-30]). Component names are prim *names* made unique (`USDGeomXformableTranslator.cpp:538-543` [verified 2026-09-30]). Prim path is recoverable via `AUsdStageActor::GetSourcePrimPath` (`USDStageActor.h:313` [verified 2026-09-30]). The stock node is `final` (S-F). Mechanism = spike S4; naming = ADR 60; ship-without-mattes fallback = **Q10 OPEN**. **[2026-10-01: S4 DEFERRED to doc 63; ADR 60 naming RATIFIED, mechanism deferred.]** |
| 9 | TheatreMeshTranslator | **Resolved, ACCEPTED (Q2)** (F2). No editor-only API use was found (grep: none). The real issue is that it is unnecessary for correctness. |
| 10 | Existing stage actor / helper actors | **Resolved:** one → repoint, many → refuse (§6). ~~Theatre helper classes are in Editor modules, so they are missing in `-game` (load warnings only, no rendering).~~ [WRONG under the editor route, 2026-09-30: Theatre Editor modules load in the child if Theatre is enabled, so the helper classes exist. Whether their cards/marks/path helpers can appear in a PIE render (AC6 "no viewport UI") needs the S3 visual A/B to confirm.] The render map is **DEFERRED (Q6)**, §7. The helper LevelSequence cannot be suppressed, only kept unevaluated (§3). |
| 11 | Progress / cancel | **Resolved (default):** file channel (§10). |
| 12 | Python needed? | **Resolved: no** (§7). |

---

## 14. Open questions

`Q1`–`Q10` are defined, with recommendations and what each blocks, in `61-plan-shot-render.md` → "Open questions for the
lead". The full PROPOSED-decision list is in that doc's "Assumptions / PROPOSED decisions" section.

State after 2026-09-30:

- **Closed:** Q1, Q2, Q3 (base), Q5, Q7 accepted; ~~Q8 accepted~~ **Q8 REVERSED 2026-09-30 (Q8': derived resolution, configurable; see §8 and V14)**; Q4 ruled n+1; **Q11 ruled** (FrameCenter, "agreed");
  **Q9 ruled** (`renders/` outside `publish/`, `{shot}/v###`, plain directory).
- ~~**Deferred:** Q6, to be revisited before P4 (**pulled forward to a Phase 0 input by the editor-route ruling**; still DEFERRED status-wise).~~ [Q6 RULED 2026-10-01.]
- **State after 2026-10-01 (supersedes the "Still OPEN" list below where they differ):**
  - **Ruled/closed:** ADRs 58/59/60 ratified (60 naming only); the Phase 0 gate is **GO**; Q3 (AC3''), Q6, beauty colour,
    EXR conventions, motion blur, headless. S4 DEFERRED (doc 63).
  - **Still OPEN:** Q10 (what v1 ships without S4). The 2026-10-01 implementation conflicts with ADR 59 "never delete / never
    overwrite" (priming-file deletion, spike `bOverwriteExistingOutput = true`, the EXR rewrite's in-place replacement). Re-measure
    the beauty tolerance (S6) on scene-linear output. (Scene-linear and the EXR conventions are now verified, above.)
  - **ACCEPTED KNOWN ISSUES (lead):** `EditorLayout.ini` restore/write-back; un-audited `Saved/` writes; post-success teardown
    crash; S3 bone-level parity not done; S4 deferred.
- **Ruled 2026-09-30 (after the above):** child route = editor mode + PIE ("it will *have* to be the editor route."); shot-wise only ("i would prefer that, at all times, we are able to render only shot-wise"; interpretation confirmed "you got em all right"). Editor-route risks are the main agent's recommendations (see "Editor-route consequences").
- **Still OPEN:**
  - ~~Q9 (renders under `publish/`).~~ [RULED 2026-09-30]
  - Q10 (ship without prim-path mattes if S4 fails). [Still OPEN; S4 DEFERRED, doc 63.]
  - ~~The Q3 tolerance fallback after S6.~~ [RULED 2026-10-01, AC3''.]
  - ~~**New:** the S-A mechanism. It needs a ruling on PROPOSED (a) vs a literal reject of `InTime`, which refuses
    every frame.~~ [RULED via Q11.] **Remaining:** the S-A float-residual caveat (offsets cancel exactly only when
    the tick arithmetic is exact); spike S3d decides whether a tolerance or the old option (a) needs a ruling.
  - ~~**New (not ruled):** whether `renders/` needs a backup/sync policy and the `T:`-identity guard (ADR 59).~~
    **RULED 2026-09-30:** "renders never gets backed up"; "network-drive check: not necessary" (ADR 59 Consequences).
  - ~~**New:** engine velocity motion blur on or off in v1 (§8).~~ [RULED 2026-10-01: configurable, default off.]
- **New phase-0 items** (plan 61 to own the rows):
  - The `cam_<scope>` SetTime-only motion check (§3).
  - Runtime confirmation that no player evaluates the helper sequence (§3).
  - Proof that non-zero exit codes reach the parent (S-E). [Reframed 2026-09-30, spike Finding C: the exit code cannot be
    trusted for success; the completion marker is primary, §6 step 9.]
- **After the 2026-09-30 spike:** the S-A float-residual caveat is closed by the main agent's whole-frame decision (not a
  lead ruling); warm-up is RULED (emulation ON); open at build: `CurrentTimeInRoot` reachability from the data source.
  - Confirmation that the skel pose is not one tick stale (S3 bone check; S-D).
