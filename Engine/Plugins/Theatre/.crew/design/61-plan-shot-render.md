# 61 — Plan: Theatre Shot Render

**Status:** PROPOSED plan, architect, 2026-09-28. **Nothing is built.** Design: `57-architecture-shot-render.md`;
ADRs `58` (manifest v1), `59` (output path), `60` (Cryptomatte naming).

**Standing rules for every task below:**
- **Agents never build, run UBT, or launch the editor/game.** The lead builds and does all visual QA.
- `qa-engineer` and `code-reviewer` run **only after the lead has built and tested** a phase. Reviewers report;
  they never apply fixes.
- No agent spawn without an explicit `model`.
- No lead quote may be invented in any artifact. Rulings are recorded only from the lead's own messages.
- Owner = `unreal-engineer` unless stated. `python-engineer` has no task. The path is pure C++ (doc 57 §7).

---

## Phase 0 — Stage-in-`-game` parity spike (GATE: nothing in Phases 2–6 starts before GO)

Spike code is throwaway and lives on a spike branch or folder that the lead creates. It proves mechanisms; it is not
the product.

| ID | Task | Depends | Done when (lead-run, measured) |
|---|---|---|---|
| S1 | **Child exe identity.** (a) Add a minimal early `-game` branch to `TheatreEditorLauncher` (stock PreInit/Init/Tick loop + `/Game` repoint), or (b) `UnrealEditor-Cmd.exe <project> -game`. Log the resolved exe and command line. | — | Child boots to a game world with a `PlayerController`; `MovieRenderPipelineCore`, `MoviePipelineMaskRenderPass`, `USDStage` and `TheatreRender`(spike) are loaded; the log lists the plugin set and it matches the parent's. |
| S1b | `MoveFileW` directory-rename claim on the lead's actual output volume (ADR 59) | — | Two concurrent claims → distinct `v###`. A rename onto an existing dir fails. |
| S2 | **Skel in `-game`.** Spike module registers `FUsdSkelSkeletonTranslator` for `UsdSkelSkeleton` when `!GIsEditor` (doc 57 F1). Load `{seq}_scene.usda` on the chosen map. | S1 | Child's generated components for the GenAnim character are `USkeletalMeshComponent` with a non-null anim, not `UStaticMeshComponent`. |
| S3 | **Parity harness (numeric).** Same saved state, same 5 stage frames (first, 25%, 50%, 75%, last of one clip-driven shot with one GenAnim character). Both processes log: (i) component inventory `{primPath, class, mesh asset}`, (ii) 10 named bone world transforms, (iii) `cam_<scope>` world transform + FOV + focus distance, (iv) one value-clip-animated prop's transform. | S2 | See the gate below. |
| S4 | **Cryptomatte in `-game` + naming fork** (ADR 60). `UTheatreObjectIdNode::CreateInstance` → forked pass with the slot-path naming. | S1 | Crypto EXR has non-`default` hashes; its manifest contains `/world/{scope}/chr/<char>`; lead picks that matte in Nuke by typed name. |
| S5 | **Code-built graph** (`ConstructRuntimeNode`/`AddLabeledEdge`) plus `DataSourceClass` via the custom executor with a null `Job->Sequence` | S1 | Pipeline reaches `ProducingFrames` and writes one multi-layer EXR (beauty/normal/depth) and one crypto EXR. `rg ULevelSequence` over spike code: zero creations. |
| S6 | **Determinism.** Render the same shot twice with the v1 preset | S5 | Decoded channels are pixel-identical (`oiiotool --diff`, threshold 0), headers ignored. Record the result either way; it decides Q3. |
| S7 | **Cost.** `AnimatePrims` time per temporal sample on the heaviest available shot. 8 vs 1 temporal samples. | S5 | Numbers logged; the lead picks the preset sampling. |

### GO / NO-GO gate (lead decides, from S3/S4/S5 output)

**GO requires all of the following:**
1. S3(i): the component inventory diff between editor and child is **empty**. No extra or missing prims, no
   static-mesh stand-ins for skinned prims, no collision or draw-mode components that the viewport lacks.
2. S3(ii): bone transforms match within 0.01 cm / 0.01° at all 5 frames.
3. S3(iii)/(iv): camera and prop transforms match within 1e-3 cm / 1e-3°; FOV within 1e-3°.
4. S5 passes, and the lead's visual A/B of 3 frames (child EXR vs editor viewport through `cam_<scope>`) shows
   no geometry, pose or framing difference. Post-process differences are expected and are not a failure.
5. S2 passes.

S4 and S6 do **not** gate GO. They gate AC2 and AC3 respectively and feed Q3 and Q10.

**NO-GO triggers (each needs a lead ruling; the out-of-process `-game` ruling would change):**
- **F-A (preferred fallback):** out-of-process **editor-mode** child (`-Cmd`, no `-game`), which starts a PIE
  world and renders there with the same data source. Keeps crash isolation and AC9. `GIsEditor=true`, so the stock
  translators register natively (`USDSchemasModule.cpp:71-81`).
- **F-B:** in-editor PIE render inside the user's own editor process. Loses AC9 and crash isolation.
- **F-C:** if only S4 fails: ship v1 without prim-path Cryptomatte (stock `Full` mode plus a sidecar map). This
  relaxes AC2.

---

## Phase 1 — Modules, plugins, translator availability (after GO)

| ID | Task | Depends | AC | Done when |
|---|---|---|---|---|
| P1.1 | Enable `MovieRenderPipeline` and `MoviePipelineMaskRenderPass` in `Theatre.uplugin` "Plugins", and in `TheatreEditor.Target.cs` `EnablePlugins` with a comment in the file's style (doc 57 §2.2). ProRes plugin optional, not required. | GO | — | Lead build succeeds on both targets; child log shows the plugins mounted. |
| P1.2 | Create `TheatreRender` (**UncookedOnly**, pending Q5), Build.cs per doc 57 §2 table. `bUseRTTI=true`, pxr confined to `Private/` (`TheatreMeshTranslator.Build.cs` pattern). | P1.1 | — | Lead build; the module loads in the child (log line). |
| P1.3 | Create `TheatreRenderEditor` (Editor). Register `ITheatreRenderLauncher` as a modular feature. | P1.2 | — | Lead build; the feature is discoverable from `TheatreTimeline` without a link dep. |
| P1.4 | Productionise the S2 translator re-registration in `TheatreRender::StartupModule`, gated on `!GIsEditor && FParse::Param/Value(-TheatreRenderManifest)`. Unregister on shutdown. Decide GeometryCache/Groom re-registration from the S3 inventory. | P1.2 | AC1, AC6 | Code review (post-build). A child without the flag leaves the registry unchanged. |
| P1.5 | **TheatreMeshTranslator:** no change, per doc 57 F2, **unless the lead rules otherwise on Q2**. If ruled "include": retype to UncookedOnly and gate the Xformable registration on `GIsEditor`, so the child does not gain a groom translator the engine withholds. | Q2 | AC6 | Ruling recorded; S3 inventory diff still empty. |

## Phase 2 — Manifest schema, validation, clip-window resolver (can overlap Phase 1 after P1.2)

| ID | Task | Depends | AC | Done when |
|---|---|---|---|---|
| P2.1 | ADR 58 USTRUCTs + strict JSON reader/writer (unknown field → error naming the JSON path) | P1.2, ADR 58 ratified | AC7 | Unit tests: round-trip; unknown field; wrong version; missing field; path escape (qa, after build). |
| P2.2 | `FTheatreClipWindowResolver` (pxr, Private): index-by-assetPath, active/times pairing, slope-1 and integral checks, ordering, next boundary (doc 57 §4) | P1.2 | AC1 | Unit tests on fixture `.usda` layers with 3 shots (incl. a fractional `shot_end` → error, a reordered assetPaths list, a duplicate `times` boundary pair). |
| P2.3 | Range rule for `last` per the **Q4 ruling**, one function, cited in code | Q4 | AC1 | Test pins the frame count for a 5 s shot. |

## Phase 3 — Child: data source + executor

| ID | Task | Depends | AC | Done when |
|---|---|---|---|---|
| P3.1 | `UTheatreRenderDataSource` per doc 57 §5: clamp, SetTime-only, `GetTime` assert, camera via `cam_<scope>` (pending **Q1**), `SetViewTarget` | P2.1, P2.2, Q1 | AC1, AC5 | Lead render: shot frames match S3 numbers; clamp log shows warm-up held at `stageFirst`. |
| P3.2 | `UTheatreRenderExecutor` per doc 57 §6: manifest parse, map/game mode, stage actor repoint/spawn/refuse-many, settings before `SetRootLayer`, load wait, re-derive and compare, provenance hashes, one job per shot, per-shot output dir, graceful cancel, exit codes | P3.1 | AC1, AC3, AC5, AC8 | Lead: 2-shot render lands in two per-shot `v###`; a tampered manifest range → exit 3. |
| P3.3 | Code-built preset graph `theatre.shot.v1` (doc 57 §8), including the Theatre Object-ID node (ADR 60) | S5, S4, ADR 60 | AC2, AC6 | Lead opens the EXR in Nuke: 3 layers in one file; crypto file separate; matte by prim path. |
| P3.4 | Status/cancel channel (child side) | P3.2 | AC9 | Status file updates ≤4 Hz; `cancel.request` → exit 4 within 1 frame + flush. |

## Phase 4 — Editor: preflight, save, manifest, launch

| ID | Task | Depends | AC | Done when |
|---|---|---|---|---|
| P4.1 | Preflight V1–V12 (doc 57 §7), aggregated, shot-named errors | P2.x | AC4 | Lead: blanking one shot's `ActiveCamera` refuses the whole render and names it. |
| P4.2 | Save dirty non-session layers (V4). List them in `stage.savedLayers`. | P4.1 | AC3 | Lead: an unsaved master edit is saved, then rendered. The session-layer visibility toggle warns (V11). |
| P4.3 | Manifest assembly from the live stage actor (all ADR 58 `stageActor` fields; nothing hard-coded twice) and clip resolver | P2.x, P4.1 | AC7 | Lead: `SetPurposesToLoad` change in editor → manifest `purposes` changes; hand-editing it in a re-run makes a render-purpose prim appear. |
| P4.4 | `v###` claim (ADR 59) per shot | S1b, P4.3 | AC8 | Lead: second render → `v+1`; two quick clicks → distinct versions. |
| P4.5 | Child launch (exe per S1), detached; poll 2 Hz; cancel with 60 s kill timeout; notifications; open folder on exit 0 | P4.4, P3.4 | AC9 | Lead: editor remains interactive (orbit/scrub) during a render; cancel works. |

## Phase 5 — Timeline UI
| ID | Task | Depends | AC | Done when |
|---|---|---|---|---|
| P5.1 | `STheatreTimeline` Render button (scene mode only; disabled with tooltip otherwise) + shot-pick popup (default all) + progress/cancel affordance, via `ITheatreRenderLauncher` | P4.5 | AC4, AC9 | Lead visual QA. |

## Phase 6 — Verification (after the lead has built and tested Phases 1–5)
| ID | Owner (model) | Task | AC |
|---|---|---|---|
| Q-1 | qa-engineer (sonnet) | Test plan + unit tests for P2.x; manual AC checklist AC1–AC9 for the lead | all |
| Q-2 | code-reviewer (opus) | Correctness/security review: path escape, strict parsing, process launch quoting, cancel races, clamp | AC4, AC8 |
| Q-3 | docs-writer (sonnet) | CLAUDE.md "Shot Render" section + ADR status updates **after** lead ratifications | — |

### AC → task map
| AC | Tasks |
|---|---|
| AC1 value-clip motion | S3, P1.4, P2.2, P2.3, P3.1, P3.2 |
| AC2 layers + crypto by prim path | S4, P3.3, ADR 60 |
| AC3 reproducible (as AC3', Q3) | S6, P3.2 provenance, P4.2 |
| AC4 bad camera refuses + names shot | P4.1, P5.1 |
| AC5 no temp ULevelSequence | S5, P3.1, P3.2 (the stage actor's own transient internal sequence is expected; doc 57 §6) |
| AC6 geometry parity, no UI | S3 gate, P1.4, P1.5, P3.3 |
| AC7 purposes via manifest | P2.1, P4.3 |
| AC8 `v###` / `v+1` | S1b, P4.4, P3.2 |
| AC9 editor interactive | P3.4, P4.5, P5.1 |

---

## Risks
| Risk | L | I | Mitigation |
|---|---|---|---|
| Skel posing in `-game` fails even with re-registration (hidden editor dependency) | M | H | S2/S3 gate; fallback F-A |
| `Theatre.exe` cannot run `-game`; UnrealEditor-Cmd plugin set differs | M | H | S1; log and diff the plugin set; never silently fall back |
| Cryptomatte hit proxies absent in `-game`, or the fork is infeasible | M | M | S4; F-C needs AC2 relaxation |
| Wrong frame count per shot (Q4) | H if unruled | H (silent) | Explicit inclusive fields; one rule function; P2.3 test |
| `ActiveCamera` vs `cam_<scope>` divergence (Q1) | M | H (silent) | V6 checks bake presence; provenance field; Q1 ruling |
| Stale clip vs edits | M | H (silent) | V1 scene-mode only + V7 mtime check |
| Nondeterminism (Lumen/GPU) breaks AC3' | M | M | S6 measures; tolerance fallback needs ruling |
| GPU/RAM contention: two processes, editor unthrottled (`TheatreEditorRun.cpp:598-601`) | H | M | Measure; option to throttle the editor viewport during render (lead call) |
| Transient code-built graph rejected by job duplication | L | M | S5; fallback lead-authored preset `.uasset` |
| Session-only state (visibility/payload toggles) silently not rendered | H | M | V11 warning |
| Default map is an untitled template instance (blank shell) | H | L | `RenderFallbackMap` setting + V10 warning; Q6 |
| Existing timeline rounding bugs (doc 57 §0) confuse users (the UI shows different frames than the render) | M | M | Render reads clips only; report bugs separately (not fixed here) |
| Engine upgrade breaks the forked Object-ID pass | M | M | Keep the fork minimal; diff on upgrade |
| Take types evaluated UE-side (`TheatreTimeline.cpp:274-285`), not in USD, would not render | L (lead says all baked) | H | S3 inventory + visual A/B on a shot with every take type |

## Open questions for the lead (source cannot answer these)
| Q | Question | Architect's recommendation | Blocks |
|---|---|---|---|
| Q1 | Render through `cam_<scope>` (what scene mode shows; built for the scene stage) instead of each shot's `ActiveCamera` prim directly? (doc 57 F4) | `cam_<scope>`; `ActiveCamera` = validation + provenance | P3.1 |
| Q2 | Ratified "TheatreMeshTranslator at runtime": source shows it is a byte-identical memo (doc 57 F2). Drop that requirement? | Drop; don't ship the memo in the child | P1.5 |
| Q3 | Replace AC3 "bit-identical EXRs" with AC3' (pixel-identical decoded channels, headers excluded)? Tolerance fallback if S6 fails? | Yes to AC3'; decide the fallback after S6 | P3.2 sign-off |
| Q4 | Shot frame count: `ShotDuration*24` frames (half-open, `last = shot_end-1`) or `+1` (playback shows `EndFrame`)? | Half-open | P2.3, P3.x |
| Q5 | `TheatreRender` as **UncookedOnly** instead of the ratified "Runtime" (doc 57 §2.1)? | UncookedOnly | P1.2 |
| Q6 | Which map is "the default Theatre map" for the blank shell (untitled `Template_Default` instance) vs show projects? | Saved editor map, else `RenderFallbackMap` = `Template_Default` | P3.2, P4.3 |
| Q7 | Depth in the half-float multi-layer EXR (≈8 cm step at 100 m), or 32-bit depth? | Keep half in v1 per brief; flag to comp | P3.3 |
| Q8 | Output resolution fixed 1920×1080 regardless of filmback aspect (warn on mismatch)? | Yes | P3.3 |
| Q9 | Renders under `publish/…/{shot}/render/` (ADR 59), acceptable for whatever syncs `publish/`? | Yes (brief ratified `{shot}/render`) | P4.4 |
| Q10 | If S4 fails: accept v1 without prim-path mattes (relax AC2)? | Decide after S4 | P3.3 |

## Assumptions / PROPOSED decisions (none of these are lead rulings)
1. Render camera = `cam_<scope>` (Q1).
2. Do not ship TheatreMeshTranslator in the child (Q2).
3. AC3' definition (Q3).
4. Half-open shot range (Q4). Manifest uses inclusive `first/last`.
5. `TheatreRender` UncookedOnly (Q5). New Editor module `TheatreRenderEditor`. The timeline reaches it via `IModularFeatures`.
6. Frame ranges derived only from saved clip metadata, index-by-assetPath. Both stage and local bases in the manifest.
7. Non-integral clip time → refuse. TCPS == FPS == 24 → else refuse.
8. Out-of-window evaluation clamped; shutter `FrameOpen`; handles 0; warm-up held at first frame.
9. Strict manifest reader; any field change bumps `manifestVersion`.
10. Purposes as USD tokens; the full translation-affecting stage-actor property set is copied (ADR 58).
11. Paths relative to one absolute `project.rootPath`.
12. Provenance = child-computed SHA-256 of every opened layer.
13. `v###` per shot; claim by staging-dir rename; failed versions kept; frame numbers shot-local, 4-pad.
14. Cryptomatte ID = slot prim path via a forked Object-ID pass (ADR 60).
15. File-based status/cancel; exit-code contract; 60 s kill timeout.
16. One child per click, one MRQ job per shot, world and stage loaded once.
17. Child exe preference: same binary with `-game` (S1a), else UnrealEditor-Cmd (S1b-alt), always logged.
18. Auto-save dirty non-session USD layers as the "save" in save-then-render. The map is only warned about (ratified).
19. Preset v1 values (doc 57 §8), code-built graph.
20. No Python anywhere on the render path.
