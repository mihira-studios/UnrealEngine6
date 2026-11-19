# 123 — ADR: C++ module graph, take-type registry, and redirect strategy

- **Status:** PROPOSED (2026-11-19). Nothing here is ruled. Every "decision" below is the architect's recommendation.
- **Answers:** doc 121, decision 7 (amended 2026-11-19) and its risk line on CoreRedirects (121:134-135).
- **One-way doors in this ADR:** (1) which module keeps the name `Theatre`; (2) the CoreRedirects set and the
  moment moved classes are first re-saved into shot `.uasset`s; (3) the UCLASS/UFUNCTION names Python and Blueprints call.
  Everything else (module count, where a small file lands, the script) is a two-way door.
- **Method:** every number below was re-measured on 2026-11-19 against the working tree (uncommitted format-3 work included)
  by counting lines (`^` matches, blank lines included) and grepping includes. Citations are `file:line`. Paths are relative to
  `Engine/Plugins/Theatre/Source/` unless they start with another root.

---

## 1. Context (measured)

### 1.1 Today's graph

`Theatre.uplugin:18-93` lists 15 modules (CLAUDE.md's "ten" is false). All are `PostEngineInit` except `TheatreSlateStyle`
(`Default`, :62) and `TheatreRender` (`UncookedOnly`, :81). Theatre-family Build.cs edges:

```
TheatreEditor -> Theatre, UsdOutliner, UsdOutlinerViewModels, AssetLibrary, Timeline, CameraConsole, SlateStyle, AgentBridge
TheatreTimeline -> Theatre, SlateStyle, UsdOutliner, UsdOutlinerViewModels, CameraConsole      (TheatreTimeline.Build.cs:12-35)
TheatreGenAnimEditor -> Theatre, SlateStyle, TheatreTimeline                                   (Build.cs:15-32)
TheatreMocapEditor -> Theatre, SlateStyle, UsdOutlinerViewModels, TheatreTimeline              (Build.cs:29-35)
TheatreCameraConsole -> Theatre, UsdOutlinerViewModels, SlateStyle                             (Build.cs:15-37)
TheatreWaypointEditor / AssetLibrary / AgentBridge / UsdOutlinerViewModels -> Theatre (+SlateStyle)
TheatreRenderEditor -> Theatre, TheatreRender                                                  (Build.cs:29-30)
Theatre -> TheatreSlateStyle                                                                   (Theatre.Build.cs:54)
TheatreRender, TheatreMeshTranslator, TheatreSlateStyle -> no Theatre-family module
```

The only include-level cycle: `Public/TimelineObjects/TheatreShots.h:7` includes `TheatreTimeline/Public/Widgets/STakeRow.h`
while `TheatreTimeline` depends on `Theatre`. Nothing in `TheatreShots.h` uses `STakeRow` (it is dead; `STakeRow.h:14-20`
only forward-declares Theatre types), but it drags five Slate headers (`STakeRow.h:7-12`) into every consumer of
`TheatreShots.h`, so removing it will surface missing includes elsewhere.

### 1.2 Sizes

| Measure | Brief said | Measured |
|---|---|---|
| `Theatre` module total | ~133k | **147,196** lines, 298 files (incl. Build.cs 120) |
| `Blocking/` in it | ~95k | **102,496** = `Private/Blocking` 97,558 (of which `Private/Blocking/Tests` 16,600) + `Public/Blocking` 4,938 |
| Everything else in `Theatre` | (~38k implied) | **44,700** |
| Six `*Spike.cpp` + `TheatreFightProbe.cpp` | ~14.6k | **14,600** .cpp (Jump 1,836, GenAnimBake 1,252, GenAnimReadback 1,426, GenAnimSolve 246, Montage 5,641, Ragdoll 3,014, FightProbe 1,185) + 123 header lines |
| `TheatreNavGroup` | 4.9k | 4,882 .cpp + 116 .h; only `Private/Theatre.cpp:9` includes it (console registration) |
| `UTheatreStatics` | ~2.25k | 2,254 (`TheatreStatics.h` 637 + `.cpp` 1,617) |
| "`ATheatreTimeline`" | 3.8k, 8 modules | It is **`UTheatreTimeline`**, a `UEditorSubsystem` (`Systems/TheatreTimeline.h:53-54`). 3,849 lines (733 + 3,116). Referenced by 8 modules: Theatre, TheatreTimeline, TheatreEditor, TheatreCameraConsole, TheatreMocapEditor, TheatreWaypointEditor, TheatreRenderEditor, TheatreGenAnimEditor. Confirmed. |
| `TheatreAgentBridge` | 743 | 868 (834 source + 34 Build.cs) |
| `TheatreRenderEditor` | 867 | 982 (945 source + 37 Build.cs) |
| Files in `Theatre` including Slate | 26 | **30** with a direct Slate / `FTheatreAppStyle` include (25 Private + 5 Public); 7 more public headers carry Slate types by forward declaration (list in 3.5) |
| Biggest Sim files after spike deletion | – | `TheatreGenAnimBaker.cpp` 11,434; `TheatreNavGroup.cpp` 4,882; `TheatreRouteEdit.cpp` 4,011; `TheatreRouteGroup.cpp` 3,626 |
| `TheatreEditor/…/Blocking` (future BlockingEditor) | – | 21,046 (36 + 2 files); `STheatreBlockingActorTab.cpp` alone 5,860 |

### 1.3 The coupling counts the brief quotes, and what they really mean

- **Blocking -> TimelineObjects/Timeline: 40 include lines** (confirmed). But 17 of them are `TheatreGenAnimTake.h` /
  `TheatreRouteTake.h`, which move *with* Blocking into TheatreSim. The other 23 (`TheatreShots.h` x11, `TheatreTimeline.h`
  x11, `TheatreTakeBase.h` x1) become Sim -> Sequence edges, which point down. Not a problem.
- **TimelineObjects -> Blocking: 14 include lines** (confirmed). 13 are in `TheatreGenAnimTake.cpp:6-11` and
  `TheatreRouteTake.cpp:15-21`, which move into Sim. The 14th, `TheatreAnimTake.cpp:15`, includes
  `Blocking/TheatreGenAnimDispatch.h` only for `TheatreGenAnim::CallPython` (`TheatreGenAnimDispatch.h:10`), a generic
  "call a handler, decode JSON" bridge helper misfiled under Blocking. It is also why `Usd/TheatreSceneFormat.cpp:5`,
  `Usd/TheatreSceneDataLoad.cpp:8`, `Usd/TheatreSceneDataSave.cpp:8` and `Systems/TheatreTimeline.cpp:30` "include Blocking".
  59 call sites in 18 files use it, including `TheatreGenAnimEditor/Private/TheatreGenAnimTrajectoryCache.cpp`.
- **The real Sequence -> Sim edges are elsewhere, and the brief does not list them:**
  1. `TheatreShots.h:74` and `:87` — `UPROPERTY(Transient, NonTransactional) TMap<FGuid, TObjectPtr<UTheatreGenAnimTake>>`
     and `...<UTheatreRouteTake>>` on the shot itself, plus `GetRouteTakesForPrim` (:158) and two change delegates (:78, :90).
     91 uses in 22 files across 6 modules read these maps.
  2. `TheatreShots.cpp:181-190` — `TheatreGenAnim::OnShotLoaded/Unloaded`, `TheatreRoute::OnShotLoaded/Unloaded`.
  3. `Systems/TheatreTimeline.cpp:29, 2683-2693` — the baker's `IsBaking()` as a leave-shot guard.
  4. **`ATheatreActor`** — `TheatreShots.h:265,317` and `TheatreTimeline.cpp:557-629` spawn and track it; it owns
     `UTheatreNavDriverComponent` and `UPathFollowingComponent` (`Actors/TheatreActor.h:56,121,124`). The nav driver is Sim.
  5. `TheatreAgentActivity.cpp:105` — the agent bridge's bake lock asks the baker directly.
  6. `Usd/TheatrePlaybackBounds.cpp:5` includes `Blocking/TheatreNavAreas.h` (its only user is `TheatreGenAnimBakeCommon.cpp:27`, so it belongs to Sim).
  7. `TheatreStageSettings.h:85` — `TSubclassOf<ATheatreCharacterProxy> SimulationProxyClass` names a Sim class inside a settings class.
- **Sequence -> Camera edges:** `TheatreTimeline.cpp:194` (recording camera shielded from re-evaluation), `:2674-2675`
  (recording guards), `:3090-3093` (VCam pilot deferral), `TheatreTimeline.cpp:5,34` (`TheatreVCamTake.h` included twice).
- **Camera <-> Sim: no C++ edge in either direction.** Grepped: no Blocking file includes a camera/VCam take or
  `TheatreCameraTakeLibrary`, and no camera file includes Blocking. Route-built camera takes are registered through Python
  (`theatre_py/python/utils/ue_bridge.py:117-137` -> `unreal.TheatreCameraTakeLibrary`). So TheatreCamera and TheatreSim need
  no interface between them at all.
- **Stage -> Sequence edges (the brief has these as peers, they are not):** `TheatreStatics.cpp:1296,1311` (shot-design scene
  view asks the timeline whether a shot is loaded), `:1494-1516` (`UpdateMasterClips(const UTheatreScene*)`), `TheatreStatics.h:441-460`
  (`FTransformInfo`, `FTheatreTimedPose` camera recording types), `Actions/TheatreOpenUsdStage.cpp` (uses `UTheatreTimeline`),
  `Usd/TheatreSceneFormat.cpp:7` (includes `TheatreUassetExport.h`, which casts to every take class, `TheatreUassetExport.cpp:115-134`).

### 1.4 Names that are compiled or saved somewhere outside this module

| Where | Name | Redirectable? |
|---|---|---|
| Shot `.uasset` (`cor/sc_02/sc_02_sh002.uasset`, `sc_05_sh001.uasset` name tables) | `/Script/Theatre`, `TheatreShots`, `TheatreCameraTake`, `TheatreCameraSection` | Yes (CoreRedirects) |
| Scene `.uasset` (`cor/sc_02/sc_02_master.uasset`) | `/Script/Theatre`, `TheatreScene`, `TheatreShots` | Yes |
| `Content/Modifiers/MvlTakeRecorderModifier/MvlTakeRecorderModifier.uasset` (Blueprint) | `/Script/Theatre`, `VCamTheatreBridgeFunctionLibrary`, `TheatrePlaybackState`, `TheatreShots`, `TheatreTimeline` | Yes |
| `BP_TheatreCharacter` in the external TheatreLocomotion content plugin | parent class `/Script/Theatre.TheatreCharacterProxy` (`.crew/design/77a-bp-theatrecharacter-p1-pins.md:14`) | Yes, and it cannot be re-saved from this repo |
| `Programs/TheatreEditor/Config/DefaultTheatre.ini:1` and every project's `DefaultTheatre.ini` | section `[/Script/Theatre.TheatreStageSettings]` | **No.** `UObject` config load has no redirect step (the only CoreRedirects uses in `CoreUObject/Private/UObject/Obj.cpp` are rename (:326-487) and init (:5865-5869)). |
| `TheatreAgentBridge/Public/TheatreAgentSettings.h:20` (`Config = Editor, DefaultConfig`) | section `[/Script/TheatreAgentBridge.TheatreAgentSettings]` (ChatBackendUrl, ToolBridgePort) | **No** |
| `Programs/TheatreEditor/Source/TheatreEditorLauncher/Private/TheatreEditorRun.cpp:211` | string `"/Script/Theatre.TheatreStageSettings"` read from the ini | **No** |
| `TheatreEditorRun.cpp:328` | `FindObject<UClass>(nullptr, TEXT("/Script/Theatre.TheatreTimeline"))` | **No** — `FindObject` ignores redirects. On a miss it logs at Display and returns (:331-334): leaving the shot before exit silently stops running. |
| `TheatreEditorLauncher.Build.cs:108` | `PrivateIncludePathModuleNames.Add("Theatre")` for `ITheatreViewportService.h`, `ITheatreChipFactory.h`, `ITheatreAppCloseGuard.h`, `Input/ITheatreCameraHandlerFactory.h` (`STheatreChipDock.h:6`, `.cpp:5,9`; `TheatreMainWindow.cpp:5`) | No (build edit) |
| Python, by class name only (`getattr(unreal, "<Name>")`) | `TheatreStageRefreshLibrary`, `TheatreCameraTakeLibrary`, `TheatreRouteSolvePreviewLibrary`, `TheatreBlockingProposalLibrary`, `TheatreSceneDataLibrary` (not built yet) (`ue_bridge.py:21,54,68,190,220`); `TheatreStatics.show_user_notice` (`theatre_py/python/stagelib/_shot_root_guard.py:121-124`); `.crew/scripts`: `TheatreTimeline`, `TheatreStageSettings`, `TheatreCameraTakeLibrary` | Class moves: unaffected (no module in the name). Function moves between classes: **break silently** — `_shot_root_guard.py:122` does `getattr(..., None)` and just stops toasting. |
| Engine-side THEATRE edits (`USDStageActor.h:197`, `USDStageActor.cpp:152,4536`, `USDGeomMeshTranslator.cpp:105-113`) | comments only; the hook is a delegate | Unaffected |

`UTheatreStatics` has exactly **one** reflected function, `ShowUserNotice` (`TheatreStatics.h:606-607`); every other member is a
plain C++ static. Thinning the statics is therefore invisible to Python and Blueprints except for that one function.

### 1.5 Shot data is not leaving `.uasset` in time to make redirects optional

Format 3 (scene data in USD, doc 112) is built but off: `TheatreSceneFormat.h:29-38` (`CurrentVersion = 3`, `ActiveVersion()`
returns 2 unless theatre_py is switched). Doc 112 :277 keeps format <= 2 loading the `.uasset` "as today", and the 2 -> 3
upgrade *reads* every shot `.uasset` through `TheatreUassetExport` (`TheatreSceneFormat.h:18-23`, doc 112 :346-352). Doc 105's
rule is that Theatre reads every older format. So shot `.uasset`s must load for as long as any format-2 sequence exists:
redirects are mandatory and permanent, not a transition aid.

---

## 2. Decision

### 2.1 Layers — ordered, not peers

```
L3  TheatreEditor                      shell: startup, tab wiring, mode registration, hook-completeness check
L2  UI      TheatreTimeline  TheatreCameraConsole  TheatreBlockingEditor(new)  TheatreGenAnimEditor  TheatreMocapEditor
            TheatreWaypointEditor  TheatreRenderEditor  TheatreAssetLibrary  TheatreUsdOutliner  TheatreUsdOutlinerViewModels
            TheatreAgentBridge (inbound /exec + shared chat client/widgets)
L2-base     TheatreSlateStyle  (style + STheatreToast + SViewportStatusMessage + input subsystem + the Slate notifier)
L1  Domain  TheatreCamera        TheatreSim          <- independent of each other (no C++ edge today)
                  \                  /
                   TheatreSequence                   <- shots, scene, takes base, timeline model, scene data
                         |
                   TheatreStage                      <- USD stage, sky/env/light rig, read-only lock, stage refresh
L0  Theatre (keeps its name)  bridge (TheatreExecutePythonCmd, TheatrePython::CallPython, TheatreJson), settings,
            pure scene-format rules, notifier/service interfaces, generated contract header
Independent: TheatreRender (UncookedOnly, render child), TheatreMeshTranslator, TheatreDev (new, dev-only harnesses)
```

Rules (enforced by the script in 2.8):
- Dependencies point down. Inside L1 the order is fixed: Stage < Sequence < {Camera, Sim}. Camera and Sim may not depend on each other.
- Inside L2, any **acyclic** edge is allowed (TheatreTimeline -> TheatreCameraConsole and GenAnim/Mocap -> TheatreTimeline exist and are fine).
  The brief's "same-level peers talk via interfaces" is dropped for L2: forcing interfaces between UI modules that already form
  a DAG is churn with no payoff. Interfaces are required only where an edge would point *up* (L1 -> L1-above, L0 -> L1).
- L0 and L1 contain no Slate (definition and the one waiver in 3.5).

**Why ordered and not four peers (pushback 3).** The brief's four peer domains do not match the code. Sequence genuinely sits on
Stage (`TheatreShots` holds the `AUsdStageActor` and calls `TheatreSceneFormat::IsStageReadOnly`, `TheatreShots.cpp:453`), and
Camera and Sim genuinely sit on Sequence (every take derives `UTheatreTakeBase`). Making them peers would force interfaces for
downward calls that need none. The four-module cut itself holds after scrutiny: Camera <-> Sim have zero edges; Sequence -> Sim
and Sequence -> Camera are each about six call sites (1.3) that invert cleanly through the hooks in 2.4. A three-module cut
(Camera folded into Sequence) was considered: it saves one module but drags `DecoupledOutputProvider`, `EnhancedInput`, `UMG`,
`LiveLinkInterface`, `Sockets` and the Pixel Streaming include paths (`Theatre.Build.cs:91-110`, all there only for the VCam
take) into the model every UI module links. Rejected.

### 2.2 Which module keeps the name `Theatre` (one-way door)

**Recommendation: L0 keeps the name `Theatre`; the new modules get new names.** CoreRedirects can rename classes, structs,
enums, functions and packages in serialized data. Nothing renames an ini section, a hard-coded `/Script/...` string, or a
Build.cs include-path module name (1.4). So put every non-redirectable name in the module that does not change name — L0 —
and pay for the redirectable ones with CoreRedirects, which are mechanical and Epic-proven for exactly this move
(`Engine/Plugins/VirtualProduction/VirtualCameraCore/Config/DefaultVirtualCameraCore.ini:10,13` moves classes across modules).

Consequences, by name:
- `UTheatreStageSettings` and `UTheatreGenAnimSettings` **stay in `Theatre`**: their `[/Script/Theatre.*]` sections and the
  launcher's string (`TheatreEditorRun.cpp:211`) keep working. `TheatreGenAnimSettings.h` includes only `CoreMinimal` and
  `DeveloperSettings` (:25-28), so it costs L0 nothing. `SimulationProxyClass` (`TheatreStageSettings.h:85`) changes type to
  `TSubclassOf<APawn>` (the ini stores a path string either way); TheatreSim checks `IsChildOf<ATheatreCharacterProxy>()` at use.
- The pure-abstract service interfaces the launcher includes stay in `Theatre`, so `TheatreEditorLauncher.Build.cs:108` needs
  no change. `Input/ITheatreCameraHandlerFactory.h:8` swaps `#include "Framework/Application/IInputProcessor.h"` for a forward
  declaration, keeping L0 Slate-include-free.
- `UTheatreAgentSettings` does **not** move (see 2.3).

The alternative (Sequence keeps the name `Theatre`, so shot assets need fewer redirects) is in section 6.

### 2.3 Module table

| Module | Layer | Owns | Lines (measured, before splits) | Slate |
|---|---|---|---|---|
| `Theatre` | L0 | bridge (`UTheatreStatics` bridge half incl. `ShowUserNotice`), `TheatrePython::CallPython` (from `Blocking/TheatreGenAnimDispatch.*`), settings, `ITheatre*` service interfaces, `TheatreNotify` + `ITheatreNotifier`, `TheatreAgentActivity` (bake probe inverted), pure `TheatreSceneFormat` rules, contract header | ~5.0k | none |
| `TheatreStage` | L1 | `Actions/`, Sky, LevelEnvironment, DefaultLightRig, TagPalette, StageRefreshLibrary, StageCollision, TakeOffsetWriteBack, RecomposeMetrics, UsdHelperFunctions, `TheatreSceneCamera` (naming rule), `ATheatreGhostActor`, scene-format read-only lock + upgrade offer | ~5.8k + 1.2k tests | none |
| `TheatreSequence` | L1 | `UTheatreTimeline`, Shots, Scene, TakeBase, AnimTake, WaypointTake (+curve, golden capture), sections, TimelineUSDHelpers, `Usd/TheatreSceneData*`, `TheatreUassetExport`, scene-format upgrade run, shot-design mode, clip/playlist statics, the take registry and sequence hooks | ~13.4k + 1.2k tests | none |
| `TheatreCamera` | L1 | Camera take, VCam take, `UTheatreCameraTakeLibrary`, `VCamTheatreBridgeFunctionLibrary`, intrinsics/timed-pose statics | ~4.1k + statics | waiver (3.5) |
| `TheatreSim` | L1 | `Blocking/` minus spikes, harness and UI input; GenAnim/Route takes; `Actors/` (TheatreActor, CharacterProxy, NavMark); `Components/`; trajectory predictor, jump arc; physics stepper; TheatreGround; PlaybackBounds; RouteSolvePreviewLibrary | ~93.7k incl. 16.6k tests (98.7k if NavGroup stays) | none |
| `TheatreDev` | dev | NavHarness, RecomposeHarness, (NavGroup if kept for measurement) | ~0.9k | n/a |
| `TheatreSlateStyle` | L2-base | today's style + `STheatreToast`, `SViewportStatusMessage`, `UTheatreInputSubsystem`, `TheatreViewportClick`, transport icon helpers, `FTheatreSlateNotifier` | 4.7k + ~1.1k | yes |
| `TheatreBlockingEditor` | L2 | `TheatreEditor/{Public,Private}/Blocking/`, Route placement input processors (out of `TheatreRouteEdit`/`RouteGroup`) | ~21k | yes |
| `TheatreAgentBridge` | L2 | today's bridge + the shared chat client/widgets (`TheatreAgentChatShared.h`, `Widgets/TheatreAgentChatLook.*`, `Widgets/TheatreAgentClarification.h`, `TheatreAgentChatHistory.*`) so BlockingEditor and the shell share them without depending on L3 | ~1.5k | yes |
| others | as today | unchanged | – | – |

Module count: 15 today -> 21 (adds Stage, Sequence, Camera, Sim, BlockingEditor, Dev). The brief's two merges are rejected:
- **AgentBridge -> Core**: moves `[/Script/TheatreAgentBridge.TheatreAgentSettings]` to `/Script/Theatre...`, orphaning every
  saved ChatBackendUrl/ToolBridgePort (1.4, no redirect exists); and the module becomes the home of Slate chat code, which L0 may not hold.
- **RenderEditor -> Render**: `TheatreRender` is `UncookedOnly`, loads in the render child, and deliberately has no
  Theatre-family dependency (`TheatreRender.Build.cs:35-73`). `TheatreRenderEditor` needs `Theatre` + `TheatreRender`
  (`TheatreRenderEditor.Build.cs:29-30`). Merging puts the editor model, Python and USD stage deps into the render child.
- If the lead still wants ~15, drop `TheatreDev` (delete the harnesses) — that is the only cheap cut. Module count is a two-way door; these two merges are not.

**"Core < ~40k" is met by construction** (L0 ~5k). If the brief meant "what is left of today's `Theatre` once Blocking leaves",
that is 44.7k and is met only by the domain split. **"No file > ~3k in TheatreSim" is not met** until the baker
(`TheatreGenAnimBaker.cpp` 11,434), `TheatreRouteEdit.cpp` (4,011) and `TheatreRouteGroup.cpp` (3,626) are split (step 5 of
121's order) and NavGroup (4,882) is deleted or moved to TheatreDev. Make that rule warn-only until step 5.

### 2.4 File -> module mapping (`Source/Theatre/...` today)

Line counts are measured; "x" = delete.

| Path | -> | Lines | Exceptions inside the directory |
|---|---|---|---|
| `Public/Theatre.h`, `Private/Theatre.cpp` | Theatre | 635 | spike/harness console registrations (`Theatre.cpp:6-9,140,160`) move to TheatreDev or go with the spikes |
| `TheatreStatics.*` | split | 2,254 | bridge + `ShowUserNotice` stay; stage ops -> Stage; shot-design, `UpdateMasterClips`, `UpdateShotClip`, `EnterShot/ExitShot`, `RebuildSceneClips`, anim-take layer ops -> Sequence; `CaptureCineIntrinsics`, `BuildCameraIntrinsicTracks`, `CaptureTimedPose`, `ResampleTimedPoses`, `FTheatreTimedPose` -> Camera |
| `TheatreStageSettings.h`, `TheatreGenAnimSettings.*`, `TheatreRenderChild.h`, `ITheatre*.h`, `Input/ITheatreCameraHandlerFactory.h`, `TheatreAgentActivity.*` | Theatre | 1,595 | – |
| `Private/Blocking/TheatreGenAnimDispatch.*` | Theatre (rename `TheatrePython`) | 239 | keep `TheatreGenAnim::CallPython` as an inline forwarder for one release |
| `Usd/TheatreSceneFormat.*` | split | 1,200 | pure (`CurrentVersion`, `ResolveActiveVersion`, `ActiveVersion`, `FindSequenceMasterIndex`, `ClassifyFormat`, `IsPathInSequenceOfMaster`, `ExtractUsdOnlyMessage`) -> Theatre; `ReadSceneFormat`, read-only lock, `OfferUpgradeIfOlder`, `Startup` -> Stage; `RunUpgrade` (+ console `Theatre.Scene.Upgrade`) -> Sequence behind `ITheatreSceneUpgrader` |
| `Actions/`, `TheatreSky.*`, `TheatreLevelEnvironment.*`, `TheatreDefaultLightRig.*`, `TheatreTagPalette.*`, `Statics/TheatreStageRefreshLibrary.*`, `Physics/TheatreStageCollision.*`, `Usd/TheatreTakeOffsetWriteBack.*`, `TheatreRecomposeMetrics.*`, `Systems/TheatreUsdHelperFunctions.*`, `TheatreSceneCamera.*`, `Actors/TheatreGhostActor.*` | Stage | 5,788 | `TheatreSceneCamera` moves here (not Camera) so `TheatreUsdOutlinerViewModels` (`TheatreUsdStageSync.cpp:6`, `TheatreVmStructuralOps.cpp:59`) needs only L0 + Stage |
| `TimelineObjects/` | Sequence | 11,956 | `TheatreGenAnimTake.*`, `TheatreRouteTake.*` (3,392) -> Sim; `TheatreCameraTake.*`, `TheatreVCamTake.*` (3,248) -> Camera |
| `Systems/TheatreTimeline.*` | Sequence | 3,849 | `AddActor/GetActorForPrim/UpdateShotActors` (`TheatreTimeline.cpp:557-629`) -> Sim behind the shot-loaded hook |
| `Systems/TheatreTimelineTransportHelpers.*` | TheatreSlateStyle | 69 | returns `FSlateBrush` (`TheatreTimelineTransportHelpers.h:26`) |
| `Systems/VCamTheatreBridgeFunctionLibrary.*` | Camera | 162 | – |
| `Usd/TheatreSceneData*`, `Usd/TheatreUassetExport.*` | Sequence | 3,295 | – |
| `Usd/TheatrePlaybackBounds.*` (+ its test) | Sim | 679 | – |
| `Statics/TheatreCameraTakeLibrary.*` | Camera | 589 | – |
| `Statics/TheatreRouteSolvePreviewLibrary.*` | Sim | 41 | – |
| `Animation/TheatreWaypointCurve.*`, `TheatreWaypointLog.h`, `TimelineObjects/TheatreWaypointGoldenCapture.cpp` | Sequence | 1,062 | the "MakeCharacter on an ATheatreActor" note (`TheatreCharacterProxy.h:24`) is stale: `TheatreWaypointTake.cpp` no longer touches ATheatreActor (its includes, :4-36) |
| `Animation/TheatreTrajectoryPredictor.*`, `TheatreJumpArc.h`, `Actors/{TheatreActor,TheatreCharacterProxy,TheatreNavMark}.*`, `Components/*`, `Physics/TheatreEditorPhysicsStepper.*`, `TheatreGround.*` | Sim | 7,524 | – |
| `Public/Blocking/`, `Private/Blocking/` | Sim | 102,496 | x six `*Spike.*` + `TheatreFightProbe.cpp` (14,723); `TheatreNavHarness.*` (530) -> TheatreDev; `TheatreNavGroup.*` (4,998) x or TheatreDev pending the lead; placement `IInputProcessor`s (`TheatreRouteEdit.h:842`, `TheatreRouteGroup.h:342`) -> BlockingEditor |
| `Widgets/STheatreToast.*`, `Widgets/SViewportStatusMessage.*`, `Input/TheatreInputSubsystem.*`, `Input/TheatreViewportClick.*` | TheatreSlateStyle | 1,056 | – |
| `TheatreRecomposeHarness.*` | TheatreDev | 380 | – |
| `Data/FoleyDataBank.*`, `Statics/TheatreAudioStatics.*` | x (unused foley path) | 119 | `UFoleyDataBank` is a `UPrimaryDataAsset`: confirm no data asset of that class exists before deleting the class |
| `Private/Tests/*` | with their subject | 2,480 | SceneData/Save/UassetExport/AnimTakeLength -> Sequence; TimeOfDay/LightRig/LevelEnvironment -> Stage; SceneFormat -> split like its subject |

`TheatreEditor/{Public,Private}/Blocking/` -> TheatreBlockingEditor (21,046). The shared chat files -> TheatreAgentBridge (2.3).

### 2.5 Take-type registry and sequence hooks (pushback 2)

**Every concrete-type use that must leave Sequence code** (beyond the 1.3 list, the in-flight format-3 code added four more
type maps):

| # | Site | What it does | Replacement |
|---|---|---|---|
| 1 | `TheatreShots.h:18-20,74,78,87,90,158`; `TheatreShots.cpp:76-92,97-98,104-105` | per-type projection maps on the shot | one projection holder (below) |
| 2 | `TheatreShots.cpp:181-190` | GenAnim then Route projection on shot load/unload | `FTheatreSequenceHooks::OnShotLoaded/OnShotUnloaded`; Sim binds ONE handler that calls GenAnim then Route, preserving today's order |
| 3 | `TheatreShots.cpp:461-467`; `TheatreSceneDataLoad.cpp:143-146` | scene-data type -> UClass | `TheatreTakeTypes::FindClassForSceneDataType()` over CDOs |
| 4 | `TheatreSceneDataSave.cpp:589-604`; `TheatreUassetExport.cpp:115-134` | UClass -> scene-data type (IsA chains) | `virtual TOptional<ETheatreSceneDataTakeType> GetSceneDataTakeType() const` |
| 5 | `TheatreSceneDataSave.cpp:554-558` | waypoint's authored files | `virtual void AppendSceneDataExtras(FTheatreSceneDataEditorTake&) const` |
| 6 | `TheatreUassetExport.cpp:261,288` | anim/waypoint extra fields | `virtual void ExportUassetExtras(FTheatreUassetExportWriter&) const` |
| 7 | `TheatreSceneDataLoad.cpp:152-159,393-398,426-445` | carry a waypoint/anim take over from the old shot | `virtual UTheatreTakeBase* CarryInto(UTheatreShots& NewShot, const FTheatreSceneDataTake&) const` (default null) |
| 8 | `TheatreShots.cpp:136,200` | `UTheatreAnimTake` | stays (same module) |
| 9 | `TheatreTimeline.cpp:2674-2693` | recording + baking leave-shot guards | `FTheatreSequenceHooks::RegisterLeaveShotGuard` (Camera registers 2, Sim registers 1) |
| 10 | `TheatreTimeline.cpp:194` | shield the recording camera from re-evaluation | `RegisterEvaluationShield` (Camera) |
| 11 | `TheatreTimeline.cpp:3090-3093` | VCam session defers the viewport pilot | `RegisterPilotArbiter` (Camera) |
| 12 | `TheatreTimeline.cpp:557-629`, `TheatreShots.h:265,317`, `TheatreTimeline.h:220,227` | ATheatreActor spawn/track | `ShotActors` becomes `TArray<TObjectPtr<AActor>>` (it is `Transient`); spawning moves into Sim's shot-loaded handler. Verify the ordering against the `UpdateShotActors` call at `TheatreTimeline.cpp:2402` in that PR |
| 13 | `TheatreAgentActivity.cpp:105` | bake lock asks the baker | `TheatreAgentActivity::RegisterBakeProbe(TFunction<bool()>)` in L0, Sim registers |
| 14 | `TheatreTakeBase.h:15-16,214-215` + six take `GetIcon/GetIconColor` (`FTheatreAppStyle` in six take .cpp) | Slate on the model | `virtual FTheatreTakeStyleKeys GetStyleKeys() const` returning two `FName`s (brush, colour); `STakeRow.cpp:283,363,518`, `SCameraConsoleTimelineBar.cpp:449`, `SCameraConsoleTakeClipLane.cpp:110` resolve them through `FTheatreAppStyle` |

Code shape (markdown sketch only):

```cpp
// TheatreSequence — Public/TimelineObjects/TheatreTakeBase.h (additions; none is a UFUNCTION)
virtual TOptional<ETheatreSceneDataTakeType> GetSceneDataTakeType() const { return {}; }
virtual bool IsProjectedTake() const { return false; }          // GenAnim/Route: rebuilt from USD, never in Actor/CameraTakes
virtual void AppendSceneDataExtras(FTheatreSceneDataEditorTake& Out) const {}
virtual void ExportUassetExtras(FTheatreUassetExportWriter& W) const {}
virtual UTheatreTakeBase* CarryInto(UTheatreShots& NewShot, const FTheatreSceneDataTake& Record) const { return nullptr; }
virtual FTheatreTakeStyleKeys GetStyleKeys() const PURE_VIRTUAL(UTheatreTakeBase::GetStyleKeys, return {};);
// existing pattern kept: OnShotSplit (:275), ShiftFrames (:261), RetargetFilePaths (:253), RestoreSceneDataSections (:266)

// TheatreSequence — Public/TheatreTakeTypes.h
namespace TheatreTakeTypes
{
    // Walks GetDerivedClasses(UTheatreTakeBase) on every call (a handful of classes, called on load/save only), skips
    // Abstract/Deprecated/NewerVersion, asks each CDO. No cache, no registration, so no load-order hazard: a class
    // whose module is loaded is found; two classes claiming one type -> ensure + Error log + nullptr.
    THEATRESEQUENCE_API UClass* FindClassForSceneDataType(ETheatreSceneDataTakeType Type);
}

// TheatreSequence — Public/TheatreSequenceHooks.h
struct THEATRESEQUENCE_API FTheatreSequenceHooks
{
    static TMulticastDelegate<void(UTheatreShots&)> OnShotLoaded;    // fired where TheatreShots.cpp:181-184 is today
    static TMulticastDelegate<void(UTheatreShots&)> OnShotUnloaded;  // :189-190
    static FDelegateHandle RegisterLeaveShotGuard(TFunction<bool(FText& OutReason)> CanLeave);
    static FDelegateHandle RegisterEvaluationShield(TFunction<void(TArray<AActor*>& OutShielded)>);
    static FDelegateHandle RegisterPilotArbiter(TFunction<bool(ACameraActor* Camera)> TryDefer);  // true = deferred
    static void Unregister(FDelegateHandle);
};

// UTheatreShots — projection holder replacing the two typed maps (Transient, NonTransactional kept)
USTRUCT() struct FTheatreProjectedTakeSet { GENERATED_BODY()
    UPROPERTY(Transient) TMap<FGuid, TObjectPtr<UTheatreTakeBase>> Takes;
    FSimpleMulticastDelegate OnChanged; };
UPROPERTY(Transient, NonTransactional) TMap<FName /*kind, e.g. "GenAnim", "Route"*/, FTheatreProjectedTakeSet> ProjectedTakes;
// Sim owns typed accessors: TheatreRoute::GetRouteTakes(const UTheatreShots&), TheatreRoute::GetRouteTakesForPrim(...)
```

Why CDO virtuals and not a `UClass`-keyed registry filled in `StartupModule`: every Theatre module loads at `PostEngineInit`
(`Theatre.uplugin`); instanced take subobjects in a shot package resolve their class through the class's module being loaded,
not through any registry. A reflection walk has no ordering. The hooks (#2, #9-#13) *are* registered in `StartupModule`, and
are only fired on shot load / leave / playback, which happen after a scene is opened. To make a missing hook loud instead of
silent (no Route rows, no bake guard), `TheatreEditor` (L3, which links every domain module) checks at its `StartupModule` that
the Sim and Camera hooks are registered and logs an Error naming any that are not; an automation test asserts the same.

**The bake hook.** There is no "bake call" from Sequence into Sim today beyond #9 and #13; `UTheatreTakeBase::BakeTake`
(`TheatreTakeBase.h:114`) is already virtual. Bakes are started by UI (`TheatreEditor/.../TheatreBlockingBakeController.cpp`)
and console twins, which become BlockingEditor/TheatreSim. Nothing more is needed.

`ETheatreTakeType` (`TheatreTakeBase.h:20-36`) stays in Sequence unchanged: it is serialized, append-only, and its values are
numbers, not types; Sequence may keep `GenAnimTake`/`RouteTake` entries without linking Sim.

### 2.6 Notification interface (pushback 5)

Shape (L0, `Theatre/Public/TheatreNotify.h`, no Slate include):

```cpp
enum class ETheatreNoticeSeverity : uint8 { Info, Success, Warning, Failure, Pending };
enum class ETheatreNoticeStyle : uint8 { Notification, Toast, StatusLine };   // Slate notification / STheatreToast / SViewportStatusMessage
struct FTheatreNoticeButton { FText Label; FText Tooltip; TFunction<void()> OnClicked; bool bDismisses = true; };
struct FTheatreNotice {
    FText Message; ETheatreNoticeSeverity Severity = ETheatreNoticeSeverity::Info;
    ETheatreNoticeStyle Style = ETheatreNoticeStyle::Notification;
    float ExpireSeconds = 6.f;            // 0 = persistent until a button or Dismiss
    int32 ToastFontSize = 12;             // STheatreToast::Show's third argument
    TArray<FTheatreNoticeButton> Buttons; };
using FTheatreNoticeHandle = uint32;      // 0 = none

class ITheatreNotifier : public IModularFeature {            // registered like ITheatreViewportService
public:
    static FName GetFeatureName();
    virtual bool IsInteractive() const = 0;                   // Slate initialized, not render child, not exiting
    virtual FTheatreNoticeHandle Post(const FTheatreNotice&) = 0;
    virtual void Update(FTheatreNoticeHandle, const FText& Message, TOptional<ETheatreNoticeSeverity> = {}) = 0;
    virtual void Dismiss(FTheatreNoticeHandle) = 0; };

namespace TheatreNotify {                                     // THEATRE_API free functions, game thread
    bool IsInteractive();                                     // notifier registered && notifier->IsInteractive()
    FTheatreNoticeHandle Post(const FTheatreNotice&);
    void Update(FTheatreNoticeHandle, const FText&, TOptional<ETheatreNoticeSeverity> = {});
    void Dismiss(FTheatreNoticeHandle); }
```

- **Implementation:** `FTheatreSlateNotifier` in TheatreSlateStyle (owner of `STheatreToast` / `SViewportStatusMessage`),
  registered through `IModularFeatures` in its `StartupModule`. Because registration goes through Core, it does not matter that
  TheatreSlateStyle loads at `Default` and `Theatre` at `PostEngineInit`.
- **Headless default (no notifier, or `IsInteractive()` false):** `Post` returns 0, does nothing else, and logs at **Verbose**
  only. It must not add Warning/Error lines: call sites already log their own message, and new warnings could change automation
  results or the gates' log greps. Buttons never fire headless, which is today's behaviour (no Slate, no notification, no button).
- **Equivalence with today:** the existing guards (`TheatreStatics.cpp:1435`, `TheatreSceneDataSave.cpp:255`,
  `TheatreSceneFormat.cpp:207,772,781,848`, `TheatreSceneDataLoad.cpp:100`, `TheatreDefaultLightRig.cpp:232`,
  `TheatreLevelEnvironment.cpp:336,352`) become `TheatreNotify::IsInteractive()`, whose Slate implementation is exactly
  `FSlateApplication::IsInitialized() && !TheatreRenderChild::IsRenderChild() && !IsEngineExitRequested()`. Where a site
  checked only a subset, it keeps checking only that subset (do not "tidy" a guard in the same PR).
- **Bakes:** no bake path posts a notification today (`TheatreGenAnimBaker.cpp` has no Slate or notification include); bake
  toasts come from the UI-side bake controller. So no bake output can change. The GenAnim gate and Route golden prove it per PR.
- **Not notifications, also removed from L0/L1:** the "is a mouse button held" debounce (`TheatreBlockingProposal.cpp:61`,
  `TheatreRouteEdit.cpp:91`, `TheatreRouteGroup.cpp:2563`) becomes `TheatreNotify`'s sibling `ITheatreInputState::IsPointerHeld()`
  (headless false, same as today's `IsInitialized() &&` short-circuit); the file dialog parented to the active window in
  `TheatreAnimTake.cpp:103-107` splits into a model `AddSectionFromFile(Path)` and a picker in TheatreTimeline;
  `FMessageDialog` (`TheatreSceneFormat.cpp:476`, `TheatreSceneDataSave.cpp:803`) stays — it is a Core API with its own
  unattended default.

### 2.7 Slate in L0/L1 today — full list and the fix per category (pushback 6)

| Category | Files (direct includes unless noted) | Fix |
|---|---|---|
| Toast / notification | `TheatreStatics.cpp`, `Systems/TheatreTimeline.cpp`, `TheatreSceneCamera.cpp`, `Systems/VCamTheatreBridgeFunctionLibrary.cpp`, `TimelineObjects/TheatreCameraTake.cpp`, `TimelineObjects/TheatreVCamTake.cpp`, `TheatreDefaultLightRig.cpp`, `TheatreLevelEnvironment.cpp`, `Usd/TheatreSceneFormat.cpp`, `Usd/TheatreSceneDataLoad.cpp`, `Usd/TheatreSceneDataSave.cpp`, `Usd/TheatreTakeOffsetWriteBack.cpp`, `Blocking/TheatreBlockingProposal.cpp`, `Blocking/TheatreGenAnimEdit.cpp`, `Blocking/TheatreRouteEdit.cpp`, `Blocking/TheatreRouteGroup.cpp` | `TheatreNotify` |
| Status line widget | `TimelineObjects/TheatreWaypointTake.cpp:34`, `TimelineObjects/TheatreCameraTake.cpp:20` | `TheatreNotify` with `Style = StatusLine` |
| Style on the model | `TimelineObjects/TheatreTakeBase.h:15-16` + `TheatreAnimTake.cpp:12`, `TheatreCameraTake.cpp:11`, `TheatreVCamTake.cpp:10`, `TheatreWaypointTake.cpp:17`, `TheatreGenAnimTake.cpp:17`, `TheatreRouteTake.cpp:26`; `Systems/TheatreTimelineTransportHelpers.cpp:5` | style keys (2.5 #14); helper moves to TheatreSlateStyle |
| Widgets defined in core | `Widgets/STheatreToast.*`, `Widgets/SViewportStatusMessage.*` | move to TheatreSlateStyle |
| Input processors | `Input/TheatreInputSubsystem.*`, `Input/TheatreViewportClick.cpp`, `Input/ITheatreCameraHandlerFactory.h:8`; placement inputs in `TheatreRouteEdit.cpp:42-43`, `TheatreRouteGroup.cpp:29-30` | subsystem + click -> TheatreSlateStyle; factory keeps a forward declaration; placement -> BlockingEditor |
| App state queries | `TheatreBlockingProposal.cpp:22`, `TheatreRouteEdit.cpp:43`, `TheatreRouteGroup.cpp:30`, `Systems/TheatreTimeline.cpp:22`, `TheatreAnimTake.cpp:21-22` | `ITheatreInputState`; picker split (2.6) |
| Forward-declared Slate types in public headers (no include) | `ITheatreChipFactory.h:12-13`, `ITheatreViewportService.h:13-15`, `Systems/TheatreTimelineTransportHelpers.h:20`, `Blocking/TheatreRouteEdit.h:36`, `Blocking/TheatreRouteGroup.h:38`, `TimelineObjects/TheatreVCamTake.h:9,151`, plus every take header's `GetIcon` override | interfaces stay in L0 (pure abstract, implemented above); the rest go with the fixes above |
| Transitive | `TimelineObjects/TheatreShots.h:7` -> `STakeRow.h:7-12` | delete the include |

**"Slate-free" is defined at source level**: no Slate/SlateCore/UMG/TheatreSlateStyle in the module's Build.cs, and no
`#include` resolving into them. It cannot mean "no Slate in the link closure": `UnrealEd`, which the model needs, depends on
Slate publicly. The script (2.8) checks the source-level definition.

**One waiver: TheatreCamera.** `TheatreVCamTake.cpp` drives VCam viewport plumbing that is Slate by nature: tap-focus
exclusion widgets (`:670-683`, `:1604`), `FSceneViewport` projection (`:1006-1029`), live UMG HUD fix-ups (`:1299-1380`), and a
countdown toast that is updated in place (`:2071`, `:2149` — `TheatreNotify::Update` covers that one). Moving the first three
into CameraConsole behind an interface is possible but is a behaviour-risky rewrite of the recording path with no gate covering
it. Recommendation: TheatreCamera may depend on `Slate`/`SlateCore`/`UMG` for `TheatreVCamTake.cpp` only, listed in the script's
waiver table; revisit when the VCam take gets a test.

### 2.8 Redirect strategy (pushback 1)

**What changes when a reflected type moves module.** Its path changes from `/Script/Theatre.X` to `/Script/<NewModule>.X`.
That breaks: imports in packages (shot/scene `.uasset`s, Blueprints, external content: 1.4); struct and enum names in tagged
property data inside those packages; config sections `[/Script/Theatre.X]` (not redirectable); string lookups such as
`FindObject` / `StaticLoadClass` with a full path (not redirectable); `TSoftClassPtr`/`FSoftObjectPath` strings in ini or data
(redirected on load, rewritten on save). It does **not** change the Python name (`unreal.X` has no module part,
`ue_bridge.py:21` etc.) or C++ source (headers keep their file names; only `#include` paths and `*_API` macros change).
Moving a UFUNCTION to another class changes `unreal.OldClass.fn` and Blueprint member references; FunctionRedirects fix
Blueprints, nothing fixes Python. **Rule: phase 2 renames no UCLASS and moves no UFUNCTION between classes.** The only UFUNCTION
on `UTheatreStatics`, `ShowUserNotice`, stays on `UTheatreStatics` in L0 and calls `TheatreNotify`.

**File:** `Engine/Plugins/Theatre/Config/DefaultTheatre.ini`, section `[CoreRedirects]` (new; the plugin has no `Config/`
directory today). This is the convention Epic plugins use (`DefaultVirtualCameraCore.ini:1-13`) and it loads early enough:
`FEngineLoop::AppInit` configures enabled plugins (`LaunchEngineLoop.cpp:6564` -> `PluginManager.cpp:2842-2848`, which registers
each plugin's ini, `:1934-1943`) before `FCoreDelegates::OnInit` (`LaunchEngineLoop.cpp:6915`) runs `InitUObject`
(`CoreNative.cpp:58`), which reads `[CoreRedirects]` from every loaded config file (`Obj.cpp:5866-5868`). Same path for
Theatre.exe (an Editor-type program that enables the plugin) and for UnrealEditor with a project. Do not put them in a project's
`DefaultEngine.ini`: there are several projects (`C:\deployments\packages\TheatreProjects\{bb3,cor,gen63}`) and the program
target's own config dir; the plugin file travels with the code that needs it.

**Content: redirect every reflected type that leaves `/Script/Theatre`, not just the ones known to be saved.** Unknown
references (other projects' Blueprints, TheatreLocomotion) are exactly the ones we cannot enumerate, and a redirect for an
unreferenced type costs nothing. Shape:

```ini
[CoreRedirects]
; --- doc 123: Theatre -> TheatreSequence ---
+ClassRedirects=(OldName="/Script/Theatre.TheatreShots",NewName="/Script/TheatreSequence.TheatreShots")
+ClassRedirects=(OldName="/Script/Theatre.TheatreScene",NewName="/Script/TheatreSequence.TheatreScene")
+ClassRedirects=(OldName="/Script/Theatre.TheatreTakeBase",NewName="/Script/TheatreSequence.TheatreTakeBase")
+ClassRedirects=(OldName="/Script/Theatre.TheatreAnimTake",NewName="/Script/TheatreSequence.TheatreAnimTake")
+ClassRedirects=(OldName="/Script/Theatre.TheatreWaypointTake",NewName="/Script/TheatreSequence.TheatreWaypointTake")
+ClassRedirects=(OldName="/Script/Theatre.TheatreTimeline",NewName="/Script/TheatreSequence.TheatreTimeline")
+StructRedirects=(OldName="/Script/Theatre.TheatreCameraSection",NewName="/Script/TheatreSequence.TheatreCameraSection")
+EnumRedirects=(OldName="/Script/Theatre.ETheatreTakeType",NewName="/Script/TheatreSequence.ETheatreTakeType")
+EnumRedirects=(OldName="/Script/Theatre.ETheatrePlaybackState",NewName="/Script/TheatreSequence.ETheatrePlaybackState")
; ... every USTRUCT in TheatreSection.h (8), FUsdSkelAnimDefinition, TimelineUSDHelpers
; --- Theatre -> TheatreCamera: TheatreCameraTake, TheatreVCamTake, TheatreCameraTakeLibrary, VCamTheatreBridgeFunctionLibrary
; --- Theatre -> TheatreStage: TheatreStageRefreshLibrary, TheatreUsdHelperFunctions, TheatreGhostActor (+FTheatreGhostStyle)
; --- Theatre -> TheatreSim: TheatreCharacterProxy (+its 5 structs, 4 enums), TheatreActor, TheatreNavMark, components (5),
;     TheatreTrajectoryPredictor, GenAnim/Route takes (+structs/enums), baker, edit/group/clearance/proposal services and
;     their view structs, RouteSolvePreviewLibrary, BlockingProposalLibrary, FTheatreNavAction/ETheatreNavFacing
; --- Theatre -> TheatreSlateStyle: TheatreInputSubsystem
```

The full list is **generated, not hand-typed**: the script in 2.9 scans `UCLASS/USTRUCT/UENUM` in every file that left
`Source/Theatre` (the whole module holds 66 line-start reflection macros in 42 files today, measured) and fails the build if any lacks a redirect line.
Enum and struct redirects use full paths: whether a given engine version keys property tags by short or full type name should
not matter to us.

**Non-redirectable names, handled in code (one PR before the moves):**
1. `TheatreEditorRun.cpp:328` (engine program target): replace the hard-coded path with a lookup that survives a move, e.g.
   resolve `"/Script/Theatre.TheatreTimeline"` through `FCoreRedirects::GetRedirectedName` before `FindObject`, and log at
   Warning (not Display) when it is not found.
2. Settings and the launcher's ini string: unchanged by 2.2 (settings stay in `Theatre`).
3. `TheatreAgentSettings`: unchanged (module not merged).

**Rollback is lossy (one-way door).** The first time a moved build saves a shot or scene `.uasset`, the package records
`/Script/TheatreSequence...`; a pre-move build cannot load those takes (unknown class -> subobject dropped, and saving again
loses it). Mitigations, in order: (a) the moves ship in one release, not drip-fed; (b) any hotfix build cut from the pre-move
branch must carry the *reverse* redirects (generated from the same table); (c) the format-2 -> 3 upgrade's backup directory
already copies what it rewrites (doc 105), but plain shot saves have no backup — see open question 4.

**The test that proves it (gate for every move PR):**
- *Fixture, captured once on the pre-move build (this must happen before the first move PR; it cannot be recreated later):*
  copies of `cor/sc_02/sc_02_master.uasset` + `sc_02_sh001..sh008`, `cor/sc_05/sc_05_sh001`, `bb3/sq02/sq02_sh001`
  (bb3 sq01 is off-limits), `MvlTakeRecorderModifier.uasset`; for each, the `theatre_uasset_export/1` JSON produced by the
  existing exporter (`TheatreUassetExport`, doc 112 :346-352) and a reflection dump (every export's class path, every instanced
  take's class and property count).
- *Automation test `Theatre.Migration.LegacyAssetsLoad` (post-move):* loads each fixture with an output device capturing the log;
  fails on any "Failed import", "Unable to load", "Missing class" line; re-runs the exporter and byte-compares to the golden;
  asserts class paths now resolve to the new modules; compiles `MvlTakeRecorderModifier` with zero errors; if TheatreLocomotion
  is mounted, asserts `BP_TheatreCharacter`'s parent `IsChildOf<ATheatreCharacterProxy>()`; asserts
  `GetDefault<UTheatreStageSettings>()->PackagesRoot` is non-empty on the verify box.
- *Python smoke (`py` in the editor):* `getattr(unreal, n)` is not None for every name in 1.4's Python row, and
  `unreal.TheatreStatics.show_user_notice` exists.

### 2.9 Program target and engine changes

| File | Change | When |
|---|---|---|
| `Programs/TheatreEditor/Source/TheatreEditorLauncher/Private/TheatreEditorRun.cpp:328` | redirect-aware class lookup, Warning on miss | before the Sequence move |
| `Programs/TheatreEditor/Source/TheatreEditorLauncher/TheatreEditorLauncher.Build.cs:108` | none if the interfaces stay in `Theatre` (2.2) | – |
| `Programs/TheatreEditor/Source/TheatreEditor.Target.cs:51` | none (plugin-level enable) | – |
| `Programs/TheatreEditor/Config/DefaultTheatre.ini` | none | – |
| Engine USD edits (`USDStageActor.*`, `USDGeomMeshTranslator.cpp`) | none (comments only name Theatre; the write-back hook is a delegate bound from `Usd/TheatreTakeOffsetWriteBack.cpp`, which moves to Stage) | – |

### 2.10 Module-graph check script (spec)

`Tools/check_module_graph.py` in the plugin repo, Python 3 stdlib only, run by the verify lane; exit 0 = pass.

- **Inputs:** every `Source/*/*.Build.cs` (string literals inside `PublicDependencyModuleNames`, `PrivateDependencyModuleNames`,
  `PrivateIncludePathModuleNames`, `DynamicallyLoadedModuleNames` `Add`/`AddRange`, comments stripped); `Theatre.uplugin`;
  `TheatreEditorLauncher.Build.cs`; a checked-in `Source/module_layers.json`
  (`{module: {layer, slate: "forbidden"|"allowed"|{"waiver": [files]}, max_file_lines: n|null}}`, plus `allowed_same_layer_edges`
  for L1, which is empty, and `l1_order: ["TheatreStage","TheatreSequence",["TheatreCamera","TheatreSim"]]`).
- **Include resolution:** for each `#include "..."` in `.h/.cpp/.inl` under a Theatre module, look for the path under the own
  module's `Public/`, `Classes/`, `Private/`, then each Theatre module's `Public/`/`Classes/`, then `Source/`-relative
  (`Module/Public/X.h`). The first Theatre module that owns the file is the edge target. Report ambiguity (e.g.
  `Widgets/STheatreMediaPanel.h` exists in both `TheatreTimeline/Public` and `TheatreEditor/Private`).
- **Fail on:** (1) any strongly-connected component of size > 1 in Build.cs edges ∪ include edges among Theatre modules;
  (2) an include edge to a module not declared in Build.cs; (3) an include into another module's `Private/`; (4) an edge to a
  higher layer, an L1 edge against `l1_order`, or Camera <-> Sim; (5) for `slate: forbidden` modules, `Slate`, `SlateCore`, `UMG`
  or `TheatreSlateStyle` in Build.cs, or an include matching `Widgets/`, `Framework/`, `Styling/`, `Slate/`, `Layout/`,
  `Brushes/`, `Fonts/`, `SlateOptMacros.h`, `Blueprint/UserWidget.h`, `FTheatreAppStyle.h` (outside the waiver list);
  (6) a reflected type (`UCLASS/USTRUCT/UENUM` scan) declared in a module other than `Theatre` whose name was declared in
  `/Script/Theatre` at the recorded baseline (`Tools/reflected_baseline_theatre.json`, captured before the first move) and has
  no matching line in `Config/DefaultTheatre.ini [CoreRedirects]`; (7) a string literal `"/Script/<Module>.<Name>"` in plugin or
  program-target C++ whose `<Name>` is not declared in `<Module>`; (8) `max_file_lines` exceeded (TheatreSim 3,000, warn-only
  until the baker split lands).
- **Output:** a JSON report (edges, violations with file:line) and a one-line summary per violation on stderr.

---

## 3. Sequencing — separate PRs, each proven by full build + GenAnim gate (md5 `5bc2920f`) + Route golden

Every PR below is "one change" for the verify lane. Steps 1a-1k move **no file between modules**.

| PR | Content | Extra proof |
|---|---|---|
| 0 | Capture the redirect fixture + reflected baseline on the current build (2.8) | fixture committed |
| 1a | `TheatreGenAnim::CallPython` -> L0 `TheatrePython::CallPython` (forwarder kept) | – |
| 1b | `TheatreNotify` + `ITheatreNotifier` + `ITheatreInputState`; replace the 16 notification sites and 3 pointer queries | headless automation run shows no new Warning/Error lines |
| 1c | Delete `TheatreShots.h:7`; fix the includes it was supplying | – |
| 1d | Take style keys replace `GetIcon/GetIconColor`; transport helpers and the two widgets move to TheatreSlateStyle; drop `Theatre -> TheatreSlateStyle` | – |
| 1e | Take virtuals + `TheatreTakeTypes` (2.5 #3-#7); **after the format-3 C2 save half has merged** (section 5) | `TheatreSceneData*` and `TheatreUassetExport` tests unchanged |
| 1f | Sequence hooks + projection holder + ATheatreActor ownership (2.5 #1, #2, #9-#13) | 91 projection call sites updated; hook-completeness test |
| 1g | `SimulationProxyClass` -> `TSubclassOf<APawn>` + Sim-side check | config test |
| 1h | Placement input processors and the AnimTake picker leave model code | – |
| 1i | Split `UTheatreStatics` into per-domain C++ static classes inside `Theatre` (no reflected change) — **must precede the moves**: `TheatreStatics.cpp:30,39,45-46` include Timeline/Section/Scene/Shots, so a statics class left in L0 would be an L0 -> Sequence cycle. The brief's order (statics thinning as step 3, after the extraction) does not work for these members. | – |
| 1j | Split `TheatreSceneFormat` into its three parts inside `Theatre` | SceneFormat tests |
| 1k | Launcher lookup fix (2.9) | shutdown-leaves-shot manual check on Theatre.exe |
| 2a | Delete spikes + FightProbe; NavHarness/RecomposeHarness -> TheatreDev; NavGroup per the lead; then re-check whether `Chaos` (`Theatre.Build.cs:70-73`, added for the ragdoll spike) is still needed | – |
| 2b | Create empty `TheatreStage/Sequence/Camera/Sim/BlockingEditor/Dev` modules, uplugin entries (order: Theatre, Stage, Sequence, Camera, Sim, then UI), `Config/DefaultTheatre.ini` with an empty `[CoreRedirects]`, the script in warn mode | – |
| 2c | Move Stage files + redirects | fixture test |
| 2d | Move Sequence files + redirects | fixture test (this is the one that touches shot assets) |
| 2e | Move Camera files + redirects | fixture test |
| 2f | Move Sim files + redirects; BlockingEditor extraction; chat shared -> AgentBridge | fixture test; script switched to fail mode |

2c-2f must be serial (all edit the uplugin and the ini). A move PR without its redirects must never merge: a build that loads a
shot with an unknown take class and then saves it destroys the take. Never combine any of these with the Python package renames
(121 decision 7 already says so).

---

## 4. Consequences

- Shot and scene `.uasset`s carry new class paths after their first save in a moved build; old builds cannot read them (2.8).
- Every module that includes a moved header gets a Build.cs edit (expected: Timeline, CameraConsole, GenAnimEditor, Mocap,
  Waypoint, RenderEditor, AgentBridge, UsdOutlinerViewModels, TheatreEditor). `THEATRE_API` becomes `THEATRESTAGE_API` etc. on
  moved classes — any out-of-repo C++ linking `Theatre` breaks (none found in the program target beyond include-path use).
- Six more DLLs to load at startup; link times per module go down, the first full build after 2b goes up.
- The take registry reflection walk replaces four in-flight type maps with one; adding a take type no longer touches Sequence.
- `TheatreSim` remains ~94k lines and the 3k-line rule stays warn-only until the baker split.
- Python and Blueprint callers see no change, provided the "no UCLASS rename, no UFUNCTION move" rule holds.

## 5. Conflicts with the in-flight format-3 work

The uncommitted tree touches `TheatreShots.*`, `TheatreTakeBase.*`, `TheatreScene.h`, `TheatreAnimTake.h`,
`TheatreWaypointTake.h`, `Systems/TheatreTimeline.cpp`, `Usd/TheatreSceneData*`, `Usd/TheatreSceneFormat.*`, plus new
`Tests/TheatreSceneDataSaveTests.cpp` and `Tests/TheatreUassetExportTests.cpp`. Collisions:

1. **The four new type maps** (`TheatreShots.cpp:461-467`, `TheatreSceneDataLoad.cpp:143-146`,
   `TheatreSceneDataSave.cpp:589-604`, `TheatreUassetExport.cpp:115-134`) are exactly what PR 1e replaces. Land the format-3 C2
   save half first, then 1e; or have C2 adopt `GetSceneDataTakeType()` now. Not both in flight at once.
2. **`TheatreSceneFormat` is being edited** (C1/C2) and PR 1j splits it three ways. 1j waits for C2.
3. **`TheatreUassetExport` is both the format-3 upgrade's reader and this ADR's redirect proof.** Its golden must be captured on
   the pre-move build *with* the C2 version of the exporter, otherwise the comparison mixes two changes.
4. **`TheatreShots.h` gained `SourceSceneDataRevision` (UPROPERTY, :124-125)** — a new serialized field. Fine for redirects, but
   the fixture must include a shot saved by a C2 build as well as one saved before it (both exist on disk until upgrades run).
5. **Format 3 does not remove the need for redirects** (1.5): format <= 2 sequences keep loading `.uasset`s and the upgrade reads them.

## 6. Alternatives rejected

- **Sequence keeps the name `Theatre`; L0 becomes new `TheatreCore`.** Fewer redirects for shot assets and the launcher's
  `FindObject` keeps working. Rejected because `UTheatreStageSettings` is needed below Sequence (Stage reads `RootPath`), so it
  would have to move and orphan `[/Script/Theatre.TheatreStageSettings]` in every project and in the launcher's string; and the
  launcher's include-path module would have to change. Trades redirectable names for non-redirectable ones.
- **A `UClass`-keyed registry filled in each module's `StartupModule`.** Works, but adds a load-order dependency for something
  reflection already knows. Used only for behaviour hooks, where it is unavoidable.
- **Package-wide `PackageRedirects /Script/Theatre -> ...`.** Impossible: one old package splits into five.
- **Four L1 peers talking only through interfaces** (the brief). Interfaces for downward calls that need none; see 2.1.
- **Merging AgentBridge into core and RenderEditor into Render** (the brief). See 2.3.
- **Keeping `TheatreSceneFormat` whole in core** (the brief's ownership table). It includes the uasset exporter, which names every
  take class (`TheatreSceneFormat.cpp:7`); in L0 that is an L0 -> Sequence -> Camera/Sim cycle.
- **Shot-design mode in Stage** (the brief's table). Its "scene view" test is "no shot loaded" (`TheatreStatics.cpp:1290-1298`),
  a Sequence fact. It goes to Sequence.

## 7. Open questions for the lead

1. **NavGroup.** Production code reaches `TheatreNavGroup` only through the console registration in `Theatre.cpp:9`. Delete it
   with the spikes, or keep it in the dev-only module for formation measurements?
2. **The name.** This ADR keeps the bottom module named `Theatre` and gives the new domain modules new names, because ini
   sections and the launcher's hard-coded strings cannot be redirected. Is that acceptable, or is the name "TheatreCore" wanted
   enough to pay for a settings migration?
3. **Merges.** The brief wanted the agent bridge folded into the bottom module and the render editor into the render module.
   This ADR recommends neither (saved agent settings would be lost; the render child would gain the whole editor model).
   Accept 21 modules, or delete the dev-only module to get to 20?
4. **Rollback after the move.** Once a moved build saves a shot, older builds cannot open its takes. Is "every hotfix build of
   the old branch carries reverse redirects" enough, or should the moved build back up each shot `.uasset` the first time it
   re-saves it?
5. **Order against format 3.** Should the take-registry change wait for the format-3 save work to merge (recommended), or should
   that work adopt the new virtual now?
6. **Waypoint take** is placed with shots and the timeline, not with simulation. Agree?
7. **The VCam exception.** The camera module keeps a Slate dependency for the VCam recording path until that path has a test.
   Agree, or move that UI into the Camera Console first?
8. **"Core under 40k lines".** Measured against the new bottom module it is about 5k. If the target was meant for something
   else (all model code outside simulation is about 31k), say which.
