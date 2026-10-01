# 61 — Plan: Theatre Shot Render

**Status:** PROPOSED plan, architect, 2026-09-28. **Nothing is built.** Design: `57-architecture-shot-render.md`;
ADRs `58` (manifest v1), `59` (output path), `60` (Cryptomatte naming).

**2026-09-30 update:** the lead's rulings of 2026-09-30 and the architect's source verification of doc 57 are folded
in below (Q1/Q2/Q3/Q5/Q7/Q8 ACCEPTED, Q4 RULED n+1, Q6 DEFERRED, sub-frame constraint, ~~new Q11~~). ADRs 58/59/60 remain
PROPOSED.

**Later 2026-09-30 update:** **Q11 RULED** (lead: "agreed") to temporal 1 + ShutterTiming **FrameCenter**, reversing the
earlier ratified FrameOpen. **Q9 RULED** (lead: "no, create a separate repo called renders under the project. for eg:
C:\projects\cor\renders\sc_01\....."; confirmed "go with {shot}/v###, repo -> directory"). Renders go to
`{RootPath}/{proj}/renders/{seq}/{shot}/v###/`, a plain directory outside `publish/` (ADR 59 rewritten). "No LevelSequence" is a deliberate design choice: Theatre drives everything through
`AUsdStageActor::SetTime`. Superseded text is struck through or annotated, not deleted.

**Spike update (2026-09-30 evening):** the phase-0 spike was built and run; **the render path works** (see Phase 0 status).
Findings A-D and the scene-assembly correction are folded into doc 57 ("Spike result") and below. Warm-up **RULED**
(lead: "agreed"): first-frame motion-blur emulation stays ON. Whole-frame enforcement is the **main agent's decision, not a
lead ruling**. Source: `CHECKPOINT-2026-09-28-shot-render.md`, "SPIKE RESULT".

**Third 2026-09-30 update (rulings after the spike; source: `CHECKPOINT-2026-09-28-shot-render.md`, "RULINGS AFTER SPIKE"):**
- **Child route RULED (lead, 2026-09-30): "it will *have* to be the editor route."** The render child is the stock
  `UnrealEditor.exe` in **editor mode**, rendering via **PIE** (the configuration the spike proved). It is **NOT `-game`**.
  Every `-game` assumption below is marked SUPERSEDED (struck through, not deleted). F1 (the `-game` skel translator gap),
  S2 and P1.4 are obsolete and kept for history. S3 shrinks to child-editor-vs-lead-editor parity on the same saved state.
  Editor-mode consequences (Theatre modules load in the child, two editors on one `.uproject`, Q6 pulled into Phase 0,
  editor boot cost) are **the main agent's recommendations, NOT lead rulings**; they are the four new risk rows below and
  a short section in doc 57.
- **Shot-wise only RULED (lead, 2026-09-30, verbatim): "i would prefer that, at all times, we are able to render only shot-wise".**
  The main agent's interpretation and recommendation were put to the lead, who **CONFIRMED them all, verbatim: "you got em
  all right"** (lead, 2026-09-30). So, RULED: the render UNIT is always exactly one shot's clip window `[first, last]` from
  scene_clips. No scene-wide, continuous or multi-shot-range render mode exists, and a range that crosses a clip boundary is
  refused. Selecting N shots = N independent MRQ shots, each with its own warm-up (held at that shot's first frame) and its own
  `v###` under `renders/{seq}/{shot}/`. One child process runs the N shots sequentially (the editor boot is paid once, not N
  times); a failure in one shot is reported per shot and does not abort the others. A whole-sequence playblast, if ever
  wanted, is a later post-render concat of per-shot outputs, not a render mode. See P2.4 (validation rule) and the spike
  evidence there.

**Fourth 2026-09-30 update: Q8 REVERSED** (lead: "ok, do this, but see if you can make this configurable; pretty sure this is not a
one way gate"). Resolution is derived per shot from the filmback aspect and configured via a new `UTheatreRenderSettings`
(new row P1.6; touches P3.3, P4.1 incl. V14 tests, P4.3, S5, ADR 58). Struck-through text is kept for history.

**Standing rules for every task below:**
- **Agents never build, run UBT, or launch the editor/game.** The lead builds and does all visual QA.
- `qa-engineer` and `code-reviewer` run **only after the lead has built and tested** a phase. Reviewers report;
  they never apply fixes.
- No agent spawn without an explicit `model`.
- No lead quote may be invented in any artifact. Rulings are recorded only from the lead's own messages.
- Owner = `unreal-engineer` unless stated. `python-engineer` has no task. The path is pure C++ (doc 57 §7).

---

## Phase 0 — ~~Stage-in-`-game` parity spike~~ [SUPERSEDED 2026-09-30 by the child-route ruling: "it will *have* to be the editor route."] Editor-mode child (PIE) parity spike (GATE: nothing in Phases 2–6 starts before GO)

**Status: spike phase DONE (2026-09-30).** A PIE-based spike (custom `UMovieGraphDataSourceBase`, raw `SetTime`, no
LevelSequence; `C:\projects\cor\render_spike\`) was built (705 s) and run. Run 4 = the valid one: 21 frames, stage 350..370,
of cor `sc_01`. **What it proved:**
- `SetTime`-only drive animates the camera AND skel characters (no LevelSequence, no sequence player); `cam_sc_01` resolves;
  UE location matches USD x100 with the Y/Z swap.
- The shot cut at 361 lands exactly on the clip boundary (clips active 0/361/602/843/964). `AUsdStageActor` does NOT clamp
  to the stage's authored `[0,0]` range.
- Q11 verified at defaults: every OUTPUT frame reached `SyncDataSourceTime` as an exact integer (subframe 0).
- Static and clip-assembled stages both render; scene.usda hash and mtime were unchanged after the run (nothing saved).
**Not reported by the checkpoint (treat as still open for the GO decision):** the numeric S3 parity gate (editor-vs-child
inventory, bones, camera diffs); S4 (Cryptomatte), S6 (determinism), S7 (cost); and ~~S1's `-game` exe identity (the spike is
PIE-based, not `-game`)~~ [SUPERSEDED 2026-09-30: the PIE-based spike IS the ruled route; S1 now needs only the exe and
command-line log plus the Theatre-enabled boot (S1d)]. The GO/NO-GO gate below is unchanged in structure and still the lead's call
(items marked SUPERSEDED inside it). Spike Findings A-D:
Finding A (warm-up/emulation) RULED, whole-frame rule = main agent's decision; B and C are risk rows below; D is
harness-only (next line).

**Spike harness notes (Finding D, harness only, not product):** `-ExecutePythonScript` quits the editor as soon as the
script returns unless `unreal.EditorPythonScripting.set_keep_python_script_alive(True)` (`EditorPythonExecuter.cpp:73-75`);
editor calls inside a slate post-tick callback re-enter it (crash in SaveWorld) and need a busy guard. Both are fixed in
`run_spike.py`. The product render path has no Python.

Spike code is throwaway and lives on a spike branch or folder that the lead creates. It proves mechanisms; it is not
the product.

Phase 0 uses whichever map loads. Which map the render loads is **Q6, DEFERRED** (lead: "flag this, but don't worry
about this as of now. we aren't using any actor settings in a meaningful way."); it is revisited before P4.
**Pulled forward by the editor-route ruling (2026-09-30):** an editor-mode child must open *some* map before PIE, so Q6 is now
a Phase 0 INPUT, not only a P4 topic. Status stays DEFERRED unless the lead rules. **Main agent's recommendation (NOT a lead
ruling):** an unsaved new level from `Template_Default`, which is exactly what the spike driver did (see Q6 row).

| ID | Task | Depends | Done when (lead-run, measured) |
|---|---|---|---|
| S1 | ~~**Child exe identity.** (a) Add a minimal early `-game` branch to `TheatreEditorLauncher` (stock PreInit/Init/Tick loop + `/Game` repoint), or (b) `UnrealEditor-Cmd.exe <project> -game`. Log the resolved exe and command line.~~ [SUPERSEDED 2026-09-30 by the editor-route ruling.] **Child = stock `UnrealEditor.exe` in EDITOR mode + PIE. Log the resolved exe and the full command line. It boots with Theatre enabled and the render flag (`-TheatreRenderManifest`).** | — | ~~Child boots to a game world with a `PlayerController`; ... the plugin set matches the parent's.~~ [SUPERSEDED] The log shows exe = `UnrealEditor.exe` and the command line; the child boots to a PIE world with a `PlayerController`; `MovieRenderPipelineCore`, `MoviePipelineMaskRenderPass`, `USDStage` and `TheatreRender`(spike) are loaded; the log lists the plugin set (Theatre enabled) and it matches the lead's editor. **Note:** the stock `UnrealEditor` target had never been built in this tree before the spike (UBT was at 1991/4032 when paused); confirm the lead's build/farm story for it. |
| S1b | `MoveFileW` directory-rename claim on the lead's actual output volume (ADR 59) | — | Two concurrent claims → distinct `v###`. A rename onto an existing dir fails. |
| S1d | **NEW (editor-route risk 1; main agent's recommendation, not a lead ruling).** Theatre-enabled child with the render flag. Add a `-TheatreRenderManifest` check to every Theatre module's `StartupModule`, `TheatreAgentBridge` first. | S1 | Child boots with Theatre enabled while the lead's editor is running: **no bind on the `ToolBridgePort` (7878)**, no chat panel or other UI side effects, no Python dispatch server; the log shows each module skipped its side effects because of the flag. The lead's editor bridge (`GET /healthz` on 7878) stays healthy throughout. |
| S2 | ~~**Skel in `-game`.** Spike module registers `FUsdSkelSkeletonTranslator` for `UsdSkelSkeleton` when `!GIsEditor` (doc 57 F1). Load `{seq}_scene.usda` on the chosen map.~~ [OBSOLETE / CLOSED 2026-09-30 by the editor-route ruling: `GIsEditor=true` in the child, so the stock translator registers natively (`USDSchemasModule.cpp:71-81`). Row kept for history. The spike already showed skel characters animating under `SetTime`.] | ~~S1~~ | ~~Child's generated components for the GenAnim character are `USkeletalMeshComponent` with a non-null anim, not `UStaticMeshComponent`.~~ [Now folded into S3(i): the inventory diff must show the same skeletal classes as the lead's editor.] |
| S3 | **Parity harness (numeric).** [SHRUNK 2026-09-30: was editor-vs-`-game`-child; now **child-editor vs lead-editor parity on the same saved state**.] Same saved state, same 5 stage frames (first, 25%, 50%, 75%, last of one clip-driven shot with one GenAnim character). Both processes log: (i) component inventory `{primPath, class, mesh asset}`, (ii) 10 named bone world transforms, (iii) `cam_<scope>` world transform + FOV + focus distance, (iv) one value-clip-animated prop's transform. Check (ii) also catches a skel pose lagging or leading `SetTime`. Because the child is now the same kind of process, the expected diff is small; a non-empty diff is a real finding (likely the map, Q6, or a Theatre module that did or did not load). | ~~S2~~ S1, S1d | See the gate below. |
| S3b | **Camera SetTime-only motion.** Drive `cam_<scope>` with `AUsdStageActor::SetTime` only. | ~~S2~~ S1 | `cam_<scope>` world transform differs across 3 frames x 2 shots, driven only by `SetTime`, with no sequence player in the world. (The spike already showed this on cor `sc_01`; this row is the gated, logged version.) |
| S3c | **Helper sequence non-evaluation.** The stage actor's helper LevelSequence cannot be prevented from being created (`RegenerateLevelSequence`, `USDStageActor.cpp:3252`), so the child asserts non-evaluation. | ~~S2~~ S1 | The assert holds in the child: no `ALevelSequenceActor` references the helper sequence and nothing is playing. It is logged. |
| S3d | **Sub-frame times.** Log the raw time received by `SyncDataSourceTime` and `ShotInfo.CurrentTimeInRoot` for warm-up and the first 3 frames, under the ruled FrameCenter preset (Q11 RULED). Also log the `MotionBlurAmount` MRQ used. **Spike 2026-09-30: every OUTPUT frame was an exact integer at the defaults; one DISCARDED emulation sample arrived at 350.499 (Finding A).** | S5 | Under temporal 1 + FrameCenter the raw OUTPUT `InTime` equals `CurrentTimeInRoot` with subframe exactly 0 (the two MRQ offsets cancel). ~~Option (a) of Q11 yields exact integer frames.~~ [SUPERSEDED] ~~If a residual appears (float arithmetic, non-default motion-blur amount), that needs a lead ruling: tolerance, or fall back to reading `CurrentTimeInRoot`.~~ [SUPERSEDED 2026-09-30, **main agent's decision, not a lead ruling**: the data source snaps every time to `round(time)`, logging each snap and its residual; hard failure only if `ShotInfo.CurrentTimeInRoot` is non-integer.] Remaining at build: confirm `CurrentTimeInRoot` is reachable from a `UMovieGraphDataSourceBase` subclass. |
| S1c | **Exit-code delivery.** `OnExecutorFinished` makes the MRQ module request exit 0 regardless of outcome (`MovieRenderPipelineCommandLine.cpp:68, 74-83`); which code wins is UNVERIFIED. **Spike Finding C (2026-09-30): a SUCCESSFUL render logged "Exiting." and then died 0xC0000005 after the log closed (exit -1073741819); static-stage runs exited 0. The exit code is NOT a reliable success signal.** | S1, S5 | A forced validation failure and a forced cancel reach the parent as codes 2 and 4, not 0. **Added:** the child writes a completion marker (e.g. `render_manifest.json` `status = complete` plus the written file count) BEFORE quit; the parent trusts the marker and uses the exit code only as secondary. Crash-report directories (`Saved/Crashes/UECC-*`, Finding B) are not failures. |
| S4 | **DEFERRED (lead, 2026-10-01: "S4: we'll do it later; record it as a separate document, given its complications.") — see doc 63 (`63-deferred-S4-cryptomatte.md`), the resume point.** **Cryptomatte in ~~`-game`~~ [SUPERSEDED: the editor-mode PIE child; the "hit proxies absent in `-game`" concern is moot, but confirm hit proxies/IDs are present in a PIE render] + naming fork** (ADR 60, revised 2026-09-30). ~~`UTheatreObjectIdNode::CreateInstance` → forked pass~~ [SUPERSEDED — `UMovieGraphObjectIdNode` is `final`] A Theatre node on `UMovieGraphImagePassBaseNode` plus a forked pass, with the slot-path naming. Scope is larger than originally planned (node + pass). | S1 | Crypto EXR has non-`default` hashes; its manifest contains `/world/{scope}/chr/<char>`; lead picks that matte in Nuke by typed name. |
| S5 | **Code-built graph** (`ConstructRuntimeNode`/`AddLabeledEdge`) plus `DataSourceClass` via the custom executor with a null `Job->Sequence` | S1 | Pipeline reaches `ProducingFrames` and writes one multi-layer EXR (beauty/normal/depth) and one crypto EXR. `rg ULevelSequence` over spike code: zero creations. **Q8' acceptance: cor sc_01 renders at 1920x804 with no black bands (the spike's 1920x1080 had about 138 px bands top and bottom).** |
| S6 | **Determinism.** Render the same shot twice with the v1 preset | S5 | Decoded channels are pixel-identical (`oiiotool --diff`, threshold 0), headers ignored. Record the result either way; it decides Q3. |
| S7 | **Cost.** **Also measure the editor-mode child boot time per render (editor-route risk 4; ~1.5 min observed in the spike, accepted for v1 as the main agent's recommendation, not a lead ruling) and per-shot cost when N shots run sequentially in one child.** `AnimatePrims` time per output frame on the heaviest available shot. Temporal sample count is fixed at 1 (sub-frame constraint), so the old 8-vs-1 comparison is dropped. | S5 | Numbers logged. |

### GO / NO-GO gate (lead decides, from S3/S4/S5 output)

**GO requires all of the following:**
1. S3(i): the component inventory diff between the lead's editor and the child editor is **empty**. No extra or missing prims, no
   static-mesh stand-ins for skinned prims, no collision or draw-mode components that the viewport lacks.
2. S3(ii): bone transforms match within 0.01 cm / 0.01° at all 5 frames.
3. S3(iii)/(iv): camera and prop transforms match within 1e-3 cm / 1e-3°; FOV within 1e-3°.
4. S5 passes, and the lead's visual A/B of 3 frames (child EXR vs editor viewport through `cam_<scope>`) shows
   no geometry, pose or framing difference. Post-process differences are expected and are not a failure.
5. ~~S2 passes.~~ [OBSOLETE 2026-09-30: S2 closed by the editor-route ruling.] **S1 and S1d pass** (child = `UnrealEditor.exe` editor mode + PIE, logged; Theatre-enabled child does not bind 7878).
6. S3b, S3c and S3d pass.

S4 and S6 do **not** gate GO. They gate AC2 and AC3 respectively and feed Q3 and Q10.

**NO-GO triggers (each needs a lead ruling; ~~the out-of-process `-game` ruling would change~~ [SUPERSEDED: the out-of-process editor-mode child is now the RULED primary route, not a fallback]):**
- **F-A ~~(preferred fallback)~~ [PROMOTED 2026-09-30: this is now the ruled route ("it will *have* to be the editor route.")]:** out-of-process **editor-mode** child (~~`-Cmd`, no `-game`~~ [annotation: the spike ran the windowed `UnrealEditor.exe`; whether `-Cmd`/`-nullrhi`-free headless is viable is unproven, S1 logs what is actually used]), which starts a PIE
  world and renders there with the same data source. Keeps crash isolation and AC9. `GIsEditor=true`, so the stock
  translators register natively (`USDSchemasModule.cpp:71-81`).
- **F-B:** in-editor PIE render inside the user's own editor process. Loses AC9 and crash isolation.
- **F-C:** if only S4 fails: ship v1 without prim-path Cryptomatte (stock `Full` mode plus a sidecar map). This
  relaxes AC2 (Q10, OPEN).
- **F-D:** an own `SetTime` + HighResShot/scene-capture loop. **Preview only.** It loses passes, Cryptomatte and AA.
  It must never be selected silently, and needs a lead ruling.

---

## Phase 1 — Modules, plugins, translator availability (after GO)

| ID | Task | Depends | AC | Done when |
|---|---|---|---|---|
| P1.1 | Enable `MovieRenderPipeline` and `MoviePipelineMaskRenderPass` in `Theatre.uplugin` "Plugins", and in `TheatreEditor.Target.cs` `EnablePlugins` with a comment in the file's style (doc 57 §2.2). ProRes plugin optional, not required. | GO | — | Lead build succeeds on both targets; child log shows the plugins mounted. |
| P1.2 | Create `TheatreRender` (**UncookedOnly**, Q5 ACCEPTED), Build.cs per doc 57 §2 table. `bUseRTTI=true`, pxr confined to `Private/` (`TheatreMeshTranslator.Build.cs` pattern). **[Annotation 2026-09-30, editor route:** UncookedOnly and RTTI are still valid, but the Q5 rationale ("editor binary in `-game`, `GIsEditor=false`") is wrong; UncookedOnly modules load in the editor too, and so does every Theatre Editor module. Nothing to redesign; see doc 57 §2.1 annotation and the editor-route section.] | P1.1 | — | Lead build; the module loads in the child (log line). |
| P1.3 | Create `TheatreRenderEditor` (Editor). Register `ITheatreRenderLauncher` as a modular feature. | P1.2 | — | Lead build; the feature is discoverable from `TheatreTimeline` without a link dep. |
| P1.4 | ~~Productionise the S2 translator re-registration in `TheatreRender::StartupModule`, gated on `!GIsEditor && FParse::Param/Value(-TheatreRenderManifest)`. Unregister on shutdown. Decide GeometryCache/Groom re-registration from the S3 inventory.~~ [OBSOLETE / CLOSED 2026-09-30 by the editor-route ruling: `GIsEditor=true`, so the engine registers the UsdSkel/Groom/GeometryCache translators natively; there is nothing to re-register and the `!GIsEditor` gate would be permanently false. Row kept for history. **Replaced by S1d's flag check** (the `-TheatreRenderManifest` gate now guards Theatre module side effects, not translators).] | ~~P1.2~~ | ~~AC1, AC6~~ | ~~Code review (post-build). A child without the flag leaves the registry unchanged.~~ Closed. |
| P1.6 | **NEW (Q8' RULED 2026-09-30; lead: "ok, do this, but see if you can make this configurable; pretty sure this is not a one way gate").** `UTheatreRenderSettings` (`UDeveloperSettings`, `Config=Editor`, Project Settings → Plugins → Theatre Render) in `TheatreRenderEditor`: `ResolutionMode` (`FitWidth` default \| `FitHeight` \| `Explicit`), `ResolutionAnchor` (int, default 1920; `FitHeight` natural value 1080), `ExplicitResolution` (`FIntPoint`, `Explicit` only), `bRoundToEven` (default true). Editor-side only: the child never reads it (ADR 58 `shots[].output`). Resolution helper (`round(H/2)*2` when `bRoundToEven`) is a pure function so P4.1 can unit-test it. | P1.3 | — | Lead build; the settings page appears; changing the mode changes the resolved size in the assembled manifest (P4.3). |
| P1.5 | **CLOSED (Q2 ACCEPTED 2026-09-30).** **TheatreMeshTranslator:** no change, per doc 57 F2; the requirement is dropped. ~~If ruled "include": retype to UncookedOnly and gate the Xformable registration on `GIsEditor`.~~ Row kept for history. | Q2 | AC6 | Closed. S3 inventory diff must still be empty. **[Annotation 2026-09-30, editor route:** TheatreMeshTranslator is an Editor module and now DOES load in the child if Theatre is enabled, so the Q2 "not shipped in the child" premise no longer holds by construction. It is a byte-identical memo, so parity should be unaffected, but S3(i) now compares like with like and must confirm it. Unresolved; reported to the lead.] |

## Phase 2 — Manifest schema, validation, clip-window resolver (can overlap Phase 1 after P1.2)

| ID | Task | Depends | AC | Done when |
|---|---|---|---|---|
| P2.1 | ADR 58 USTRUCTs + strict JSON reader/writer (unknown field → error naming the JSON path) | P1.2, ADR 58 ratified | AC7 | Unit tests: round-trip; unknown field; wrong version; missing field; path escape (qa, after build). |
| P2.2 | `FTheatreClipWindowResolver` (pxr, Private): index-by-assetPath, active/times pairing, slope-1 and integral checks, ordering, next boundary (doc 57 §4) | P1.2 | AC1 | Unit tests on fixture `.usda` layers with 3 shots (incl. a fractional `shot_end` → error, a reordered assetPaths list, a duplicate `times` boundary pair). |
| P2.3 | **Q4 RULED n+1.** `last` = the clip-authored end; the render has **no range rule function** (windows come from scene_clips). The data source converts to MRQ's half-open `TotalOutputRangeRoot = [first, last+1)`. ~~Range rule function, cited in code~~ [SUPERSEDED 2026-09-30] | Q4 | AC1 | Tests: a 5 s shot pins 121 frames (local 1001..1121); a cor `sc_01`-shaped fixture gives sh001 = 361 frames (stage 0..360) and ~~scene = 1085 frames (0..1084)~~ [ANNOTATED 2026-09-30, shot-wise-only ruling: 1085 (stage 0..1084) is the union of the windows, kept ONLY as a resolver sanity value (windows are contiguous and their union equals the scene `endTimeCode`); it is **not a render range** and no test may render it]; `TotalOutputRangeRoot = [first, last+1)`. |
| P2.4 | **NEW (shot-wise only; lead, 2026-09-30: "i would prefer that, at all times, we are able to render only shot-wise").** Validation rule V13 (doc 57 §7): the resolver/preflight **refuses any requested range that is not exactly one clip window** `[first, last]` from scene_clips (a range spanning a cut, a sub-range, a superset, or the whole scene all refuse, naming the shot(s)). The child re-checks the same rule against the manifest. No scene-wide/continuous/multi-shot render mode is built. **Spike evidence:** spike run 4 rendered stage frames 350..370, which spans the shot cut at 361 (clips active at 0/361/602/843/964); frame 361, the first frame after the cut, ghosted heavily from cross-shot TAA history and was clean by 370 (Finding A). A cross-cut range must therefore never be a single render: each shot needs its own warm-up held at its own first frame. (Interpretation confirmed by the lead: "you got em all right".) | P2.2 | AC1, AC4 | Unit tests on the P2.2 fixtures: a range `[350, 370]` across the 361 cut refuses; `[0, 359]` (sub-range) refuses; `[0, 1084]` (scene) refuses; exactly `[361, 601]` passes; error names the shot(s). |

## Phase 3 — Child: data source + executor

| ID | Task | Depends | AC | Done when |
|---|---|---|---|---|
| P3.1 | `UTheatreRenderDataSource` per doc 57 §5: clamp, SetTime-only, `GetTime` assert, camera via `cam_<scope>` (**Q1 ACCEPTED**), `SetViewTarget`. `SetTime` source per **Q11 RULED** ("agreed": temporal 1 + FrameCenter): ~~use `InTime` as given, which must be an exact integer frame (subframe == 0), refuse otherwise.~~ [SUPERSEDED 2026-09-30, **main agent's decision, not a lead ruling**: snap every `InTime` to `round(time)` before `SetTime`, log each snap with its residual; hard failure only if the OUTPUT frame time (`ShotInfo.CurrentTimeInRoot`) is non-integer. The literal assert would fail every job on the discarded first-frame emulation sample (350.499, `MovieGraphCoreTimeStep.cpp:317-340`). Verify at build that `CurrentTimeInRoot` is reachable from the data source.] ~~PROPOSED option (a): un-offset `ShotInfo.CurrentTimeInRoot`~~ [SUPERSEDED; fallback only if S3d shows a residual and the lead rules for it.] Integer clamp to `[stageFirst, stageLast]` (replaces the old `[stageFirst, stageLast+1)`). Add the helper-sequence non-evaluation assert (no `ALevelSequenceActor` references it, nothing playing). Must override `GetTickResolution`/`GetDisplayRate`. | P2.1, P2.2, Q1, Q11 | AC1, AC5 | Lead render: shot frames match S3 numbers; clamp log shows warm-up held at `stageFirst`; the assert is logged. |
| P3.2 | `UTheatreRenderExecutor` per doc 57 §6: manifest parse, map/game mode, stage actor repoint/spawn/refuse-many, settings before `SetRootLayer`, load wait, re-derive and compare, provenance hashes, one job per shot, per-shot output dir, graceful cancel, exit codes. Which map to load is **Q6, DEFERRED** (pulled forward to a Phase 0 input by the editor-route ruling; rec: unsaved new level from `Template_Default`). **[Editor-route annotation 2026-09-30:** the `?game=` URL / `-game`-style boot in doc 57 §6 steps 2-3 is SUPERSEDED for the child; how the editor-mode child triggers the render without Python (the spike used `-ExecutePythonScript` plus a `Theatre.RenderSpike` console command) is UNRESOLVED and must be settled in S5. Also new: the child must never save any package or USD layer (risk row).**]** **One child runs the selected shots sequentially, one MRQ job per shot (RULED, "you got em all right"); a shot failure is reported per shot and does not abort the others.** **Exit-code caveat:** `OnExecutorFinished` forces exit 0 in the MRQ module; delivery of 2/4 is proven by S1c. **Spike Finding C:** success is signalled by a completion marker written before quit (`render_manifest.json` status + file count), not the exit code (a good render exited 0xC0000005 after log close). **Scene assembly (spike correction):** open `{seq}_scene.usda`, insert `manifest.clipsLayer` at sublayer index 0 IN MEMORY, pin it, never save; save the level BEFORE loading USD; `Reload(force=True)` before exit. The real scene.usda sublayers only `master/...` (doc 57:282 was false). The stage has no authored time range and the stage actor does not clamp `SetTime`. | P3.1 (Q4 unblocks) | AC1, AC3, AC5, AC8 | Lead: 2-shot render lands in two per-shot `v###`; a tampered manifest range → exit 3. |
| P3.3 | Code-built preset graph `theatre.shot.v1` (doc 57 §8): **output resolution = the manifest's `shots[].output.resolution` (Q8' RULED; ~~fixed 1920x1080~~ [SUPERSEDED]); CineCamera constrain-aspect stays ON; the child validates width/height positive (and even when `roundToEven` is recorded) and never reads `UTheatreRenderSettings`.** **32-bit depth per layer inside the multi-layer EXR** (Q7 ACCEPTED; bit depth is per layer, `MoviePipelineEXROutput.cpp:207-293`; beauty/normal half PROPOSED). Sampling: temporal 1, shutter ~~FrameOpen~~ **FrameCenter** (Q11 RULED), ~~`bEmulateMotionBlur=false` (PROPOSED)~~ **first-frame emulation ON, `bEmulateFirstFrameMotionBlur=true`, the default graph's value (RULED, lead 2026-09-30: "agreed")**. Object-ID node is a **new node on `UMovieGraphImagePassBaseNode`** (ADR 60 revised; the stock node is `final`). | S5, S4, ADR 60 | AC2, AC6 | Lead opens the EXR in Nuke: 3 layers in one file; crypto file separate; matte by prim path. |
| P3.4 | Status/cancel channel (child side) | P3.2 | AC9 | Status file updates ≤4 Hz; `cancel.request` → exit 4 within 1 frame + flush. |

## Phase 4 — Editor: preflight, save, manifest, launch

| ID | Task | Depends | AC | Done when |
|---|---|---|---|---|
| P4.1 | Preflight V1–V12 (doc 57 §7; ~~V1-V12~~ now V1–V14 incl. V13 and **V14 resolution, Q8'**), aggregated, shot-named errors | P2.x, P1.6 | AC4 | Lead: blanking one shot's `ActiveCamera` refuses the whole render and names it. **P4.1 tests (V14):** (i) `FitWidth` 1920 with hAp 24.89 / vAp 10.41 → 1920x804; (ii) `FitHeight` 1080 → W derived from 2.391 and even; (iii) `Explicit` with a mismatched aspect → warn, size unchanged; (iv) `hAp` or `vAp` time-varying inside the shot window → refuse, shot named; (v) unauthored or non-positive filmback → 16:9 fallback + warning; (vi) `bRoundToEven` false → un-rounded value, odd sizes allowed. |
| P4.2 | Save dirty non-session layers (V4). List them in `stage.savedLayers`. | P4.1 | AC3 | Lead: an unsaved master edit is saved, then rendered. The session-layer visibility toggle warns (V11). |
| P4.3 | Manifest assembly from the live stage actor (all ADR 58 `stageActor` fields; nothing hard-coded twice) and clip resolver. **Also resolves each shot's output resolution (Q8') from `UTheatreRenderSettings` + the render camera's filmback at the shot's first frame and writes `shots[].output.resolution` + `resolutionPolicy`.** **Revisit Q6 (which map) before starting P4.** | P2.x, P4.1 | AC7 | Lead: `SetPurposesToLoad` change in editor → manifest `purposes` changes; hand-editing it in a re-run makes a render-purpose prim appear. |
| P4.4 | `v###` claim (ADR 59) per shot | S1b, P4.3 | AC8 | Lead: second render → `v+1`; two quick clicks → distinct versions. |
| P4.5 | Child launch (exe per S1: stock `UnrealEditor.exe`, editor mode + PIE, NOT `-game`; resolve it explicitly, since `GetExecutableForCommandlets()` returns `Theatre.exe` under the shell), detached, one process for all selected shots run sequentially (RULED); poll 2 Hz; cancel with 60 s kill timeout; notifications; open folder on exit 0 | P4.4, P3.4 | AC9 | Lead: editor remains interactive (orbit/scrub) during a render; cancel works. |

## Phase 5 — Timeline UI
| ID | Task | Depends | AC | Done when |
|---|---|---|---|---|
| P5.1 | `STheatreTimeline` Render button (scene mode only; disabled with tooltip otherwise) + shot-pick popup (default all) + progress/cancel affordance, via `ITheatreRenderLauncher`. **[Shot-wise annotation 2026-09-30:** consistent with the ruling as long as the button only *hosts* the action: "scene mode only" describes where the button lives, and "default all" means N independent per-shot renders, never a scene-range render. The popup must not offer a range or "whole scene" option; progress shows per-shot state (P2.4, V13).**]** | P4.5 | AC4, AC9 | Lead visual QA. |

## Phase 6 — Verification (after the lead has built and tested Phases 1–5)
| ID | Owner (model) | Task | AC |
|---|---|---|---|
| Q-1 | qa-engineer (sonnet) | Test plan + unit tests for P2.x; manual AC checklist AC1–AC9 for the lead | all |
| Q-2 | code-reviewer (opus) | Correctness/security review: path escape, strict parsing, process launch quoting, cancel races, clamp | AC4, AC8 |
| Q-3 | docs-writer (sonnet) | CLAUDE.md "Shot Render" section + ADR status updates **after** lead ratifications | — |

### AC → task map
| AC | Tasks |
|---|---|
| AC1 value-clip motion | S3, ~~P1.4~~ [obsolete], P2.2, P2.3, P2.4, P3.1, P3.2 |
| AC2 layers + crypto by prim path | S4, P3.3, ADR 60 |
| AC3 reproducible (as AC3', Q3) | S6, P3.2 provenance, P4.2 |
| AC4 bad camera refuses + names shot | P2.4, P4.1, P5.1 |
| AC5 no temp ULevelSequence | S5, P3.1, P3.2 (the stage actor's own transient internal sequence is expected; doc 57 §6) |
| AC6 geometry parity, no UI | S3 gate, ~~P1.4~~ [obsolete], P1.5, P3.3 |
| AC7 purposes via manifest | P2.1, P4.3 |
| AC8 `v###` / `v+1` | S1b, P4.4, P3.2 |
| AC9 editor interactive | P3.4, P4.5, P5.1 |

---

## Risks
| Risk | L | I | Mitigation |
|---|---|---|---|
| ~~Skel posing in `-game` fails even with re-registration (hidden editor dependency)~~ [OBSOLETE 2026-09-30: editor route; `GIsEditor=true`, stock translators register natively. Kept for history] | ~~M~~ | ~~H~~ | ~~S2/S3 gate; fallback F-A~~ (F-A is now the ruled route) |
| ~~`Theatre.exe` cannot run `-game`; UnrealEditor-Cmd plugin set differs~~ [SUPERSEDED 2026-09-30: child is stock `UnrealEditor.exe` in editor mode. Residual: the plugin set must still match the lead's editor, and the stock `UnrealEditor` target was never built in this tree before the spike] | M | H | S1; log the exe, command line and plugin set, diff against the lead's editor; never silently fall back |
| Cryptomatte hit proxies absent in ~~`-game`~~ [editor/PIE child: expected present, confirm], or the fork is infeasible | M | M | S4; F-C needs AC2 relaxation |
| **Editor-route risk 1 (main agent's recommendation, NOT a lead ruling): Theatre modules load in the child.** `TheatreAgentBridge` binds `ToolBridgePort` (7878), already held by the lead's editor, so the child's bridge fails or, worse, contends; chat/UI/Python side effects also start | H | H | Rec: check a `-TheatreRenderManifest` flag in EVERY Theatre module's `StartupModule`, `TheatreAgentBridge` first (skip port bind, HTTP server, chat, toolbar, dispatch). Phase 0 row **S1d** proves it: child boots with Theatre enabled, no port bind, no chat/UI side effects |
| **Editor-route risk 2 (main agent's recommendation, NOT a lead ruling): two editor instances on one `.uproject`.** The spike driver SAVED `/Game/Maps/Spike`; production must not. Any package/USD-layer save from the child would race the lead's editor and silently overwrite work; autosave, `Saved/Config` and recent-files writes also collide | M | H (silent) | Rec: the child must NEVER save any package or USD layer (assert/deny in the executor; scene.usda hash and mtime unchanged after every run, as the spike showed). Add an audit step in Phase 0: diff `Saved/`, `Config/` and autosave writes before/after a render; disable autosave and the recent-files/prefs writes in the child |
| **Editor-route risk 3 (main agent's recommendation, NOT a lead ruling): Q6 (which map) is now a Phase 0 input.** An editor-mode child must open a map before PIE | M | M | Rec: an unsaved new level from `Template_Default` (what the spike did). Q6 stays DEFERRED status-wise unless the lead rules; see Q6 row |
| **Editor-route risk 4 (main agent's recommendation, NOT a lead ruling): ~1.5 min editor boot per render.** | H | L | Accept for v1. Measure in **S7**. Mitigated by the RULED sequential-in-one-child shot-wise run (P4.5), which pays the boot once |
| **Cross-cut render range (shot-wise-only ruling).** A range spanning a clip boundary shares TAA/Lumen history across the cut: spike frame 361 ghosted heavily and cleared by 370 | M (if a scene/range mode ever appears) | H (silent) | Lead: "i would prefer that, at all times, we are able to render only shot-wise" (interpretation confirmed: "you got em all right"). P2.4 / V13 refuse any range that is not exactly one clip window; no scene-range mode; per-shot warm-up held at that shot's first frame |
| **Editor-route triggering (UNRESOLVED, found while folding the ruling).** Doc 57 §6 assumes the `-MoviePipelineLocalExecutorClass` command-line path and a `?game=` URL; the spike drove PIE via `-ExecutePythonScript` and a console command instead. The product path is meant to have no Python | M | M | Settle in S5: prove an editor-mode command-line/executor trigger with no Python, or rule that the child may use Python for the trigger only. Not decided here |
| Wrong frame count per shot (Q4) | RULED n+1 (2026-09-30) | H (silent) | Explicit inclusive fields; windows read from scene_clips, no render-side rule; P2.3 tests. Residual: a rollback leaves n+1 renders in `v###` folders; if anim was authored to `1001+n-1`, cuts hold one frame (optional lead check) |
| `ActiveCamera` vs `cam_<scope>` divergence (Q1) | M | H (silent) | V6 checks bake presence; provenance field; Q1 ruling |
| Stale clip vs edits | M | H (silent) | V1 scene-mode only + V7 mtime check |
| Nondeterminism (Lumen/GPU) breaks AC3' | M | M | S6 measures; tolerance fallback needs ruling |
| GPU/RAM contention: two processes, editor unthrottled (`TheatreEditorRun.cpp:598-601`) | H | M | Measure; option to throttle the editor viewport during render (lead call) |
| Transient code-built graph rejected by job duplication | L | M | S5; fallback lead-authored preset `.uasset` |
| Session-only state (visibility/payload toggles) silently not rendered | H | M | V11 warning |
| Default map is an untitled template instance (blank shell). **Q6 DEFERRED (pulled forward to a Phase 0 input by the editor-route ruling, 2026-09-30).** Parity risk against both options: (a) a plugin-shipped render map must mirror the preloaded actors; (b) a level snapshot needs the unsaved `Template_Default` copy saved, and a non-/Game map may fail to load in the child | H | L | `RenderFallbackMap` setting + V10 warning; phase 0 uses whichever loads; revisit before P4 |
| Existing timeline rounding bugs (doc 57 §0) confuse users (the UI shows different frames than the render). Named, **not fixed here**: `TheatreTimeline.cpp` ~:1116-1122 `EndFrame = Σ ceil(dur·fps)` omits the per-shot +1 (timeline shows 1080 vs stage `endTimeCode` 1084 on cor sc_01); `GetShotForMasterFrame` (~:1067-1068) compares scene time against shot-local 1001 | M | M | Render reads clips only and never derives windows from `UTheatreShots` arithmetic; report bugs separately |
| Engine upgrade breaks the forked Object-ID node + pass | M | M | Keep the fork minimal; diff on upgrade. See the larger-fork row below |
| Helper LevelSequence evaluated in the child pins `cam_<scope>` (silent) | M | H | Hard invariant: never evaluated. S3b proves SetTime-only camera motion; S3c asserts non-evaluation |
| MRQ sub-frame centering offset (S-A): under the superseded FrameOpen config every time reaching `SyncDataSourceTime` was offset (0.25 frame at temporal 1, motion-blur 0.5), so plain passthrough would render quarter-frame late (silent). **Q11 RULED to FrameCenter**, where the centering and shutter offsets cancel. Residual: the cancellation is float arithmetic, exact at motion-blur 0.5 / 1000 ticks per frame but not guaranteed otherwise, so a strict "reject non-integer" could refuse a frame (loud). ~~needs a lead ruling~~ **Closed 2026-09-30 by the main agent's whole-frame decision (snap to `round(time)`, log residual)**; the spike also saw exact integers at defaults | L | M | S3d logs raw `InTime`; snap + log replaces the tolerance/option (a) ruling |
| Skel pose lags or leads `SetTime` (source-read suggests not; drift would be ahead) | L | M | S3(ii) bone check. Spike: skel characters animated under SetTime-only; the numeric bone check is not yet run |
| Handled `ensure(ParentNode)` at `USDLevelSequenceHelper.cpp:1586` (`AddSkeletalTracks`) on the clip-assembled skel stage (spike Finding B). Stock UE; the Theatre editor likely hits it too. It writes `Saved/Crashes/UECC-*` even headless | H (seen) | L | The child and parent must NOT treat crash-report directories as failure; the completion marker decides. Do not "fix" engine code |
| Successful render exits 0xC0000005 after log close (spike Finding C); parent misreads a good render as a crash, or a crash as success | M | H | Completion marker written before quit is primary; exit code secondary; S1c |
| Whole-frame rule (main agent's decision, not a lead ruling) hides a genuine sub-frame request by snapping it | L | M | Every snap is logged with its residual; hard failure if `CurrentTimeInRoot` is non-integer; `CurrentTimeInRoot` reachability is a verify-at-build item |
| Scene assembly: real `scene.usda` lacks the clips sublayer; a child that trusts doc 57's old claim renders the static master only (spike run 1) | M | H (silent) | Insert `manifest.clipsLayer` at index 0 in memory, pin, never save; preflight check that clips resolve before rendering |
| Preview fallback F-D (own SetTime + HighResShot loop) selected silently | L | H | Forbidden: never silent, always logged, needs a lead ruling |
| `OnExecutorFinished` forces exit 0 in the MRQ module; failures and cancels look like success | M | H | S1c |
| Larger Object-ID fork: the stock node is `final` and the naming helper is Private, so v1 forks a node plus a pass | M | M | S4 (scope grown); Q10 fallback still OPEN |
| Take types evaluated UE-side (`TheatreTimeline.cpp:274-285`), not in USD, would not render | L (lead says all baked) | H | S3 inventory + visual A/B on a shot with every take type |

## Open questions for the lead (source cannot answer these)
| Q | Status | Question | Architect's recommendation / outcome | Blocks |
|---|---|---|---|---|
| Q1 | ACCEPTED ("fine") | Render through `cam_<scope>` (what scene mode shows; built for the scene stage) instead of each shot's `ActiveCamera` prim directly? (doc 57 F4) | `cam_<scope>`; `ActiveCamera` = validation + provenance | P3.1 |
| Q2 | ACCEPTED ("fine") | Ratified "TheatreMeshTranslator at runtime": source shows it is a byte-identical memo (doc 57 F2). Drop that requirement? | Dropped; don't ship the memo in the child | P1.5 (closed) |
| Q3 | ACCEPTED ("fine"); tolerance fallback still OPEN | Replace AC3 "bit-identical EXRs" with AC3' (pixel-identical decoded channels, headers excluded)? Tolerance fallback if S6 fails? | AC3' accepted; decide the fallback after S6 | P3.2 sign-off |
| Q4 | RULED n+1. Lead: "we can easily roll with the n+1 thing, and if can always roll it back in case its wrong." | Shot frame count: `ShotDuration*24` frames (half-open, `last = shot_end-1`) or `+1` (playback shows `EndFrame`)? | n+1 (architect had recommended half-open; superseded by the ruling). Rollback is a data change | P2.3, P3.x (unblocked) |
| Q5 | ACCEPTED ("fine") | `TheatreRender` as **UncookedOnly** instead of the ratified "Runtime" (doc 57 §2.1)? | UncookedOnly, plus `TheatreRenderEditor` (Editor). [Annotation 2026-09-30: the rationale quoted "editor binary in `-game`, `GIsEditor=false`"; under the ruled editor route that premise is wrong (UncookedOnly and Editor modules both load in the child). The acceptance stands; it is now cosmetic, not load-bearing.] | P1.2 |
| Q6 | DEFERRED. Lead: "flag this, but don't worry about this as of now. we aren't using any actor settings in a meaningful way." | Which map is "the default Theatre map" for the blank shell (untitled `Template_Default` instance) vs show projects? Options: (a) plugin-shipped render map mirroring the preloaded actors; (b) snapshot the current level at Render | Undecided; parity risk recorded against both. Phase 0 uses whichever loads. Revisit before P4. **Pulled forward by the editor-route ruling (2026-09-30):** the editor-mode child must open a map before PIE, so Q6 is now a Phase 0 input. **Main agent's recommendation (NOT a lead ruling):** an unsaved new level from `Template_Default`, as the spike did (option (b)'s "snapshot needs a saved package" kill-shot is avoided because nothing is saved; parity of preloaded actors is the residual risk). Status stays **DEFERRED** unless the lead rules | P3.2, P4.3, **Phase 0 (S1/S3)** |
| Q7 | ACCEPTED ("fine"): 32-bit depth | Depth in the half-float multi-layer EXR (≈8 cm step at 100 m), or 32-bit depth? | 32-bit depth per layer inside the one multi-layer EXR. ~~Keep half in v1 per brief; flag to comp~~ [SUPERSEDED 2026-09-30] | P3.3 |
| Q8 | ~~ACCEPTED ("fine")~~ **RULED / REVERSED (2026-09-30).** Lead: "ok, do this, but see if you can make this configurable; pretty sure this is not a one way gate" | ~~Output resolution fixed 1920×1080 regardless of filmback aspect (warn on mismatch)?~~ | ~~Fixed 1920x1080 in v1~~ Outcome: resolution derived per shot from the render camera's filmback aspect (`vAp/hAp`, at the shot's first frame); policy in `UTheatreRenderSettings` (`FitWidth` default / `FitHeight` / `Explicit`, `ResolutionAnchor` 1920, `bRoundToEven`); resolved size carried in the manifest (ADR 58 `shots[].output`); constrain-aspect stays ON. Evidence: the spike's 1920x1080 through `cam_sc_01` (aspect 2.391) letterboxed with about 138 px bands; sc_01 now 1920x804. Two-way door. Rejected: constrain-aspect OFF at 16:9 (vertical FOV extends past the filmback, showing content outside the composed frame, no error). | P1.6, P3.3, P4.1, P4.3, S5 |
| Q9 | **RULED (2026-09-30).** Lead: "no, create a separate repo called renders under the project. for eg: C:\projects\cor\renders\sc_01\....."; confirmed "go with {shot}/v###, repo -> directory" | ~~Renders under `publish/…/{shot}/render/` (ADR 59), acceptable for whatever syncs `publish/`?~~ [SUPERSEDED] | ~~Yes (brief ratified `{shot}/render`); no lead ruling yet~~ Outcome: `{RootPath}/{proj}/renders/{seq}/{shot}/v###/`, a plain directory (not git), outside `publish/`. ADR 59 rewritten. ~~Not ruled and still open: backup/sync of `renders/`, and the `T:`-identity guard~~ Both RULED 2026-09-30: "renders never gets backed up"; "network-drive check: not necessary" (no `T:` guard on the render claim) | P4.4 (unblocked) |
| Q10 | OPEN | If S4 fails: accept v1 without prim-path mattes (relax AC2)? | Decide after S4 | P3.3 |
| Q11 | **RULED (2026-09-30).** Lead: "agreed" | How does the data source get an integer-frame `SetTime` value, given MRQ adds a centering offset of half the per-temporal-sample shutter time to every time it passes to `SyncDataSourceTime`/`JumpDataSource` (`MovieGraphCoreTimeStep.cpp:775`, also :462, :555; never zero, :727-733; 0.25 frame at temporal 1 and motion-blur 0.5 under FrameOpen)? | **Outcome: temporal sample count 1 + ShutterTiming FrameCenter** (this REVERSES the earlier ratified FrameOpen). Integer times reach `SyncDataSourceTime`; keep the non-integer assert. Source support: MRQ graph's fallback shutter is FrameCenter (`MovieGraphCoreTimeStep.cpp:745`); `MovieGraphDefaultRenderer.h:48` defaults `TemporalSampleCount = 1`; the centering offset (`:775`) and FrameCenter's shutter offset (`:764`) are both `W/2` of the same `W`, so they cancel (`:462`). **Open finding:** exact cancellation is guaranteed only when the tick arithmetic is exact (default motion-blur 0.5, 1000 ticks per frame); float sub-frames could leave a ~1e-7-tick residual otherwise (doc 57 S-A "Q11 verification"). ~~No epsilon chosen; a tolerance or the old option (a) (read `ShotInfo.CurrentTimeInRoot`, `MovieRenderPipelineDataTypes.h:583`) would need a further ruling.~~ **CLOSED 2026-09-30 (main agent's decision, not a lead ruling): snap to `round(time)` and log the residual; hard failure only on a non-integer OUTPUT time (`CurrentTimeInRoot`). Spike: exact integers at defaults.** ~~Option (a) PROPOSED as primary~~ [SUPERSEDED]. Related OPEN: whether engine velocity motion blur stays on, and the AA method | P3.1 (unblocked); S3d |

Sub-frame constraint (lead: "i don't think we're ever recording those, so i think we're good."): a HARD preset constraint, temporal sample count 1, shutter ~~FrameOpen~~ **FrameCenter** (Q11 RULED), no non-integer frame time ever reaches `AUsdStageActor::SetTime`. No temporal-sample motion blur in v1.

## Assumptions / decisions

### Ratified 2026-09-30
1. Render camera = `cam_<scope>` (Q1).
2. Do not ship TheatreMeshTranslator in the child (Q2).
3. AC3' definition (Q3). The tolerance fallback if S6 fails is still OPEN.
4. ~~Half-open shot range (Q4).~~ [SUPERSEDED] **n+1 (Q4 RULED):** `last` = the clip-authored end. Manifest uses inclusive `first/last`; the data source converts to MRQ's half-open `[first, last+1)`.
5. `TheatreRender` UncookedOnly (Q5). New Editor module `TheatreRenderEditor`. The timeline reaches it via `IModularFeatures`.
6a. Depth is 32-bit (Q7).
7a. ~~Output resolution fixed 1920x1080 in v1 (Q8).~~ **REVERSED (lead, 2026-09-30: "ok, do this, but see if you can make this configurable; pretty sure this is not a one way gate"):** resolution derived per shot from the render camera's filmback aspect, policy in `UTheatreRenderSettings`, resolved size in the manifest (ADR 58 `shots[].output`), constrain-aspect ON. sc_01 = 1920x804.
8a. **Q11:** temporal sample count 1 + shutter FrameCenter; integer times reach `SyncDataSourceTime`; ~~non-integer assert kept~~ (lead: "agreed"). Reverses the earlier FrameOpen. ~~Float-residual caveat OPEN (doc 57 S-A).~~ The assert is replaced by snap-to-`round(time)` + log, failing only on a non-integer OUTPUT time: **main agent's decision, not a lead ruling** (2026-09-30, spike Finding A); closes the float-residual caveat.
8b. **Warm-up (RULED, lead 2026-09-30: "agreed"):** keep MRQ first-frame motion-blur emulation ON (`bEmulateFirstFrameMotionBlur=true`, default graph value); warm-up holds at the shot's first frame. Evidence: spike frame 361 ghosted from cross-shot TAA history.
9a. **Q9:** renders at `{RootPath}/{proj}/renders/{seq}/{shot}/v###/`, plain directory, not under `publish/` (lead: "go with {shot}/v###, repo -> directory"). ADR 59 file names / claim protocol remain PROPOSED.
(Items 6a/7a are new; the numbering of the PROPOSED list below is the original numbering, so items 6-20 are unchanged.)

### Still PROPOSED (none of these are lead rulings; original numbering, items 1-5 above were moved to Ratified)
6. Frame ranges derived only from saved clip metadata, index-by-assetPath. Both stage and local bases in the manifest.
7. Non-integral clip time → refuse. TCPS == FPS == 24 → else refuse.
8. ~~Temporal sample count 1; shutter `FrameOpen`;~~ [Sampling core RATIFIED, see 8a: temporal 1, shutter FrameCenter.] Still PROPOSED: integer clamp to `[stageFirst, stageLast]`; integer-only `SetTime` per Q11 (via snap-to-`round(time)`, main agent's decision); ~~`bEmulateMotionBlur=false`~~ [SUPERSEDED, see 8b: emulation ON, RULED]; handles 0; ~~warm-up held at first frame~~ [now RULED, 8b].
9. Strict manifest reader; any field change bumps `manifestVersion`.
10. Purposes as USD tokens; the full translation-affecting stage-actor property set is copied (ADR 58).
11. Paths relative to one absolute `project.rootPath`.
12. Provenance = child-computed SHA-256 of every opened layer.
13. `v###` per shot under `{RootPath}/{proj}/renders/{seq}/{shot}/` (root RATIFIED, see 9a); claim by staging-dir rename; failed versions kept; frame numbers shot-local, 4-pad.
14. Cryptomatte ID = slot prim path via a new Theatre node on `UMovieGraphImagePassBaseNode` plus a forked pass (ADR 60, revised; the stock node is `final`).
15. File-based status/cancel; exit-code contract; 60 s kill timeout.
16. One child per click, one MRQ job per shot, world and stage loaded once.
17. ~~Child exe preference: same binary with `-game` (S1a), else UnrealEditor-Cmd (S1b-alt), always logged.~~ [SUPERSEDED 2026-09-30, RULED (lead): "it will *have* to be the editor route." Child = stock `UnrealEditor.exe`, editor mode + PIE; exe and command line always logged.]
17a. (main agent's recommendations, unruled) `-TheatreRenderManifest` flag gates every Theatre module's `StartupModule` side effects, bridge first; the child never saves a package or USD layer; unsaved `Template_Default` level as the map; ~1.5 min boot accepted for v1 and measured in S7.
17b. **Shot-wise only, RULED (lead verbatim: "i would prefer that, at all times, we are able to render only shot-wise"; interpretation and recommendation confirmed: "you got em all right").** The render unit is exactly one clip window; V13 refuses anything else; no scene-range mode; N shots = N independent MRQ shots (own warm-up, own `v###`) run sequentially in one child; per-shot failures reported per shot and do not abort the others. A whole-sequence playblast, if ever wanted, is a later post-render concat of per-shot outputs, not a render mode.
18. Auto-save dirty non-session USD layers as the "save" in save-then-render. The map is only warned about (ratified).
19. Preset v1 values (doc 57 §8), code-built graph.
20. No Python anywhere on the render path.
