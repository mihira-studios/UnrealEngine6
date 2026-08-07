# Worklist — Camera Console / Input-Context-Stack Build Plan

**Status:** Companion to Docs 14-18. Read Doc 14 (context stack), Doc 15 (tracking), Doc 16 (panel),
Doc 17 (HUD), Doc 18 (schema) before assigning any ticket below — this file intentionally does not
repeat their rationale, only the concrete file list and the cross-doc fix found while compiling it.

---

## 0. Correction to Doc 14 §1.1 — module ownership of the context classes (found while compiling this worklist)

Doc 14 §1.1 sketches `ITheatreCameraInputContext`/`FTheatreCameraContextStack` as "New, Theatre
module." Doc 16 §4 separately (and correctly) puts the console panel, its state, and its input
contexts in a **new sibling module** (`TheatreCameraConsole`) specifically so neither outliner module
gains a dependency on the other. Those two statements conflict: if `FCameraLiveOperationContext`
(the concrete class replacing Layout B/C) lives in `TheatreCameraConsole`, but
`UTheatreInputSubsystem::OnActorSelectionChanged` (which spawns it on camera selection) lives in
`Theatre`, and `TheatreCameraConsole` depends on `Theatre` (Doc 16 §4's module graph, for
`ITheatreViewportService`/dispatch/actor types) — then `Theatre` calling directly into
`TheatreCameraConsole` to construct the context would be a **dependency cycle**.

**Resolution, applied below, not left as an open question:** reuse the exact idiom this codebase
already uses for the identical shape of problem — `ITheatreViewportService`
(`Source/Theatre/Public/ITheatreViewportService.h`), a pure-abstract interface owned by the
*lower* module, implemented and registered by the *higher* one via `IModularFeatures` (which lives in
`Core`, linked by both, breaking the cycle exactly as that header's own design-note explains). Concretely:

- **New, in `Theatre` module**: `ITheatreCameraHandlerFactory` (`Source/Theatre/Public/Input/ITheatreCameraHandlerFactory.h`) —
  ```cpp
  class ITheatreCameraHandlerFactory : public IModularFeature
  {
  public:
      static FName GetFeatureName() { static const FName Name(TEXT("TheatreCameraHandlerFactory")); return Name; }
      virtual TSharedPtr<IInputProcessor> CreateRootCameraContext(AActor* CameraActor) = 0;
  };
  inline ITheatreCameraHandlerFactory* GetTheatreCameraHandlerFactory() { /* mirrors GetTheatreViewportService() exactly */ }
  ```
  Signature takes a raw `AActor*` and returns the existing `IInputProcessor` type Theatre already
  knows — no `FCameraConsoleState` type crosses this boundary, so `Theatre` never needs to know that
  type exists. `TheatreCameraConsole` owns and looks up `FCameraConsoleState` internally, keyed by
  actor, entirely on its own side.
- `UTheatreInputSubsystem::OnActorSelectionChanged` (`TheatreInputSubsystem.cpp:668-720`) replaces
  `MakeShared<FCameraInputHandler_LayoutC/B>(...)` with
  `GetTheatreCameraHandlerFactory() ? GetTheatreCameraHandlerFactory()->CreateRootCameraContext(SelectedCameraActor.Get()) : nullptr`
  — degrading gracefully (no camera handler spawned, exactly like today's "no gamepad attached"
  degradation) if `TheatreCameraConsole` somehow isn't loaded, rather than crashing.
- `FTheatreCameraConsoleModule::StartupModule()`/`ShutdownModule()` register/unregister this feature,
  mirroring how the Theatre.exe launcher registers `ITheatreViewportService` — same mechanism, just
  both sides are plugin DLLs this time rather than an exe/DLL split, which is an easier case of the
  identical broker.

This is the single most structurally important correction in this pass — flagging it prominently
rather than letting Doc 14 and Doc 16 quietly disagree.

---

## 1. File worklist

### 1.0 `TheatreSlateStyle` module — changed (added in the 2026-08-07 thematic-conformance amendment; see Doc 16 §5, Doc 17 §4)

| File | Change |
|---|---|
| `Public/Widgets/STheatreHudBindingRow.h` | **New.** The one genuinely new widget this whole feature needs — physical-channel glyph (plain text, e.g. `"LS ▲▼"`, no new icon asset) + assigned-param label / idle placeholder + held state. Used 6x by `SCameraHudOverlay` (full size, Doc 17 §4.2) and once per bindable Lens param by `SCameraConsolePanel` (`bCompact=true`, Doc 16 §5.4). Styled entirely via already-registered tokens (`Theatre.Font.Small/Body`, `Theatre.Colours.TextSecondary/TextPrimary/TextMuted`) — no new `FTheatreAppStyle` accessors. |
| `Private/Widgets/STheatreHudBindingRow.cpp` | Implementation. |

**Not added, and why:** no new `FSlateBrush`/icon registrations (Doc 17 §4.2 — the stick/trigger glyphs
are plain Unicode text, not art), no new color tokens (the `pv`-badge and guide-line colors both map to
already-registered tokens, Doc 16 §5.3/§5.5, Doc 17 §4.3), and — recommended but explicitly non-blocking
— an optional `"Theatre.ExpandableArea"` `FExpandableAreaStyle` registration (Doc 16 §5.2) reusing the
already-registered `Theatre.Icons.ChevronDown`/`ChevronLeft` brushes for the collapse/expand chevron; add
it to `FTheatreAppStyle::Initialize()` only if there's headroom in this pass, it is not required for the
panel to be on-theme (the border/background fix in Doc 16 §5.2 is the part that actually matters and
costs nothing extra — it's a per-instance `SExpandableArea` constructor arg, not a new registration).

### 1.1 `Theatre` module — changed

| File | Change |
|---|---|
| `Source/Theatre/Public/Input/ITheatreCameraHandlerFactory.h` | **New.** Interface + `GetTheatreCameraHandlerFactory()`, per §0 above. |
| `Source/Theatre/Public/Input/TheatreInputSubsystem.h` | Remove `SwitchLayout()` declaration (concept retired, Doc 14 §2). `bIsPiloting`, `CycleCamera`/`CyclePilotCamera`/`ToggleCameraPilot`, selection-bus plumbing all **unchanged**. |
| `Source/Theatre/Private/Input/TheatreInputSubsystem.cpp` | Delete `FCameraInputHandlerBase`, `FCameraInputHandler_LayoutB`, `FCameraInputHandler_LayoutC` (moved to `TheatreCameraConsole`, reworked per Doc 14 §4). Delete `CVarCameraLayout`. Rewrite `OnActorSelectionChanged`'s handler-construction branch per §0. `FTheatreInputListener` **unchanged** (Doc 14 §1.2 — its fan-out loop needs no edits; the "stack" is a construction-order convention on top of it, not a rewrite of it). |

### 1.2 `TheatreCameraConsole` module — new

| File | Contents |
|---|---|
| `Source/TheatreCameraConsole/TheatreCameraConsole.Build.cs` | Deps: `Theatre`, `TheatreUsdOutlinerViewModels`, **`TheatreSlateStyle`** (added in the 2026-08-07 amendment — the original list omitted it; every widget file below includes `FTheatreAppStyle.h` and at least one `STheatreXxx` header, so this was a hard compile blocker, not a style nicety — verified against `TheatreEditor.Build.cs`/`TheatreTimeline.Build.cs`, which already carry this exact dependency in `PrivateDependencyModuleNames` for the identical reason), `InputCore`, `Slate`, `SlateCore`, `Json`, `UnrealUSDWrapper`/`USDStage`/`USDClasses` (actor resolution by prim path, same as `TheatreInputSubsystem.cpp` already needs). |
| `Public/TheatreCameraConsoleModule.h` / `Private/TheatreCameraConsoleModule.cpp` | `FTheatreCameraConsoleModule : IModuleInterface, ITheatreCameraHandlerFactory`. `OpenConsoleForCamera(const FString& PrimPath)` (Doc 16 §2). Registers/unregisters the modular feature (§0). Owns the `TMap<TWeakObjectPtr<AActor>, TSharedRef<FCameraConsoleState>>` table. |
| `Public/CameraConsoleState.h` | `FCameraConsoleState`: `Assignment` (channel→param), `HeldParams`, gear index, `bEnableLookAtTracking` mirror + target description (Doc 14 §1.1, read by the HUD without reaching into the active context). |
| `Private/Contexts/FCameraLiveOperationContext.h/.cpp` | The unified replacement for `FCameraInputHandlerBase`+LayoutB+LayoutC: movement/rotation Tick (unchanged shape), recording (unchanged, verbatim A/B logic), focus near/far (unchanged, verbatim X/Y logic), **new**: rebind algorithm (Doc 14 §4.5), hold-toggle routing (§4.2), gear-modifier chord (§2.2), tracking-override-on-touch (Doc 15 §2). |
| `Private/Contexts/FCameraMenuNavContext.h/.cpp` | D-pad list browse, two sub-levels (Body, Sensor-Mode) — Doc 16 §3.1-3.2. |
| `Private/Contexts/FCameraTargetPickContext.h/.cpp` | Three sub-modes (Track Prim / Median / Fixed Point) — Doc 15 §3. |
| `Private/TheatreCameraContextStack.h/.cpp` | `ITheatreCameraInputContext`, `FTheatreCameraContextStack` (Push/Pop/Reset) — Doc 14 §1.1-1.2. |
| `Private/Widgets/SCameraConsolePanel.h/.cpp` | Five sections (Doc 16 §3): Body, Sensor/Mode, Lens, Pose (+ Aim/Commit), Guides. Registers itself via `ITheatreViewportService::RegisterDockPanel` on first open. |
| `Private/Widgets/SCameraHudOverlay.h/.cpp` | Binding readout + tracking/manual line (Doc 17 §1, §3). Mounted via `AddViewportOverlay` on `FCameraLiveOperationContext::OnActivated`. |
| `Private/Widgets/SCameraGuideLayer.h/.cpp` | `SLeafWidget`-derived painter: thirds/golden-ratio (mutually exclusive)/safe-areas/aspect-mattes (Doc 17 §2). |
| `Private/CameraSensorDB.h/.cpp` | `FCameraBodyEntry`/`FCameraModeEntry` (Doc 18 §2), loader off `IPluginManager`, cached at module startup. |

### 1.3 `TheatreEditor` module — changed

| File | Change |
|---|---|
| `Source/TheatreEditor/TheatreEditor.Build.cs` | Add `TheatreCameraConsole` to `PrivateDependencyModuleNames`. |
| `Source/TheatreEditor/Private/TheatreUsdStageTreeView.cpp` | `STheatreVmStageTreeRow::Construct` (~line 280): add a `bIsCamera`-gated `Trailing->AddSlot()` calling `FTheatreCameraConsoleModule::Get().OpenConsoleForCamera(Snapshot->Path)` — Doc 16 §2.1. |

### 1.4 `TheatreTimeline` module — changed

| File | Change |
|---|---|
| `Source/TheatreTimeline/TheatreTimeline.Build.cs` | Add `TheatreCameraConsole` to `PrivateDependencyModuleNames`. |
| `Source/TheatreTimeline/Private/Widgets/STimelineOutliner.cpp` | `CreatePrimRowWidget` (line 273-331): add a second `bIsCamera`-gated `Trailing->AddSlot()` alongside the existing "Add Take" button — Doc 16 §2.2. |

### 1.5 Plugin content — new

| File | Owner |
|---|---|
| `Content/Resources/CameraSensorDB.json` | Generated by the extraction script (§1.6), committed to git (Doc 18 §4). |

### 1.6 `theatre_py` / plugin Python tooling — new, one file, and it does NOT go where Doc 18 left ambiguous

**Location, pinned down here:** the extraction script is a **plugin content-generation tool**, not a
`theatre_dispatch` handler — it never runs through `theatre_dispatch`, is not one of `primlib/
stagelib/animlib/querylib/assetlib`, and its output (`Content/Resources/CameraSensorDB.json`) is a
plugin file, not stage data. Per CLAUDE.md's own convention table ("`tools/` | Non-dispatchable:
`gen_theatre_api.py`..., `mock_agent_server.py`, smoke tests"), it belongs **in the plugin**, not in
the external `theatre_py` repo:

| File | Contents |
|---|---|
| `Content/Python/scripts/tools/extract_camera_sensor_db.py` | Doc 18 §5's spec, exactly: locate `CAM_DB=[...]` in the `.jsx` source, apply Doc 18 §2.1's field-mapping table, apply the `""`/`0`→`null` sentinel conversion (§1.3 there), write `Content/Resources/CameraSensorDB.json`. **No new `theatre_py` files at all are needed for this deliverable** — every USD-side atomic the console calls already exists (`set_prim_transform`, `set_camera_intrinsics`, `get_bounds_centroid`, `do_raycast`, `set_prim_lookat`, all verified present in Docs 15/16/18). |

---

## 2. Judgment calls made in this pass — flagged for explicit sign-off (hard tier: named, not buried)

| # | Call | Where | Door |
|---|---|---|---|
| 1 | **`Store->Request*` doesn't cover property writes; static-pose-commit calls `TheatreExecutePythonCmd(set_prim_transform/set_camera_intrinsics)` directly instead**, on the reading that CLAUDE.md's real invariant is "no direct pxr:: from UI," not "literally only ever call `Store->Request*`." | Doc 16 §1 | **The one call in this pass I'd want the lead to actually read and confirm**, not rubber-stamp — it's the most CLAUDE.md-adjacent decision here. Mechanical fallback provided (add a thin `RequestSetTransform` pass-through) if overruled. |
| 2 | Trigger Throttle retired outright; Speed Gears survives as a `Special_Right`-chorded modifier on `LB`/`RB`. | Doc 14 §2 | Two-way (pure input-routing code, no persisted state) — flagged for awareness, not blocking. |
| 3 | Hold-toggle → physical-channel fixed mapping (`LB↔LS_X, RB↔LS_Y, DPad-L↔RS_X, DPad-U↔RS_Y, DPad-R↔LT, DPad-D↔RT`). | Doc 14 §4.2 | Two-way (one-line table, HUD makes any wrong pairing immediately visible — explicitly does **not** trip `over-engineering-guard`, reasoned through in Doc 14 §4.2). |
| 4 | 10-param priority order (`Pan,Tilt,Dolly,Truck,Pedestal,Roll,Focus,Focal,SensorShiftH,SensorShiftV`). | Doc 14 §4.3 | Two-way. |
| 5 | Manual-override-on-touch (option b) instead of ignore-while-tracking (option a), justified by the existing `FocusMethod=Manual`-on-touch precedent. | Doc 15 §2 | Behavioral, moderate — worth a deliberate look since it changes shot-to-shot feel, but reversible (one boolean's worth of logic). |
| 6 | Median-of-characters target uses `get_bounds_centroid` (AABB centroid) rather than a new head/eyeline-joint query. | Doc 15 §3(b) | Deferred, not decided against — named as a follow-up query if the bbox-centroid default proves wrong in practice. |
| 7 | Thirds and Golden-ratio guides are mutually exclusive (segmented, not two checkboxes). | Doc 17 §2 | Two-way, cosmetic. |
| 8 | JSON schema: array-of-bodies (not manufacturer-keyed), fields renamed to descriptive keys, `""`/`0` sentinels converted to `null`, `provenance` kept as an open string. | Doc 18 §2-3 | The `null`-conversion is **not** a judgment call — it's a correctness fix for a verified data-quality issue (Doc 18 §1.3) and should not be relitigated. The renaming/array-shape choices are two-way. |
| 9 | Extraction script lives in the plugin (`Content/Python/scripts/tools/`), not `theatre_py` — per CLAUDE.md's own dispatchable/non-dispatchable split. | §1.6 above | Structural, low-risk — it's a placement call following an existing documented convention, not an invented one. |
| 10 | **(2026-08-07 amendment)** Doc 16/17's original text asserted two "matches existing style" claims that don't survive a check against the source: (a) the panel's five sections should match "`Theatre.TableRow`" (that token is a row-*selection* style for `STableRow`, not a panel-section container style); (b) the HUD's channel glyphs "reuse the existing `FTheatreAppStyle` icon set" (verified: zero gamepad glyphs exist in the full icon registration list). Corrected: (a) → `Theatre.Panels.Background` + `STheatreSubHeaderStrip` per section (Doc 16 §5.1); (b) → plain Unicode text glyphs via the new `STheatreHudBindingRow`, no new icon art at all (Doc 17 §4.2). | Doc 16 §5.1, Doc 17 §4.2 | Two-way to fix, but worth the lead's eyes once — these are the two places a "reuse existing style" instruction was taken on faith instead of verified, in the exact pass whose whole point was verifying it. |
| 11 | `SExpandableArea`'s default border/chevron chrome is stock engine styling (`ExpandableArea.Border` / `FCoreStyle`'s `FExpandableAreaStyle`), confirmed by reading `SExpandableArea.h` directly — not themed automatically just because the widget type already appears once elsewhere in this codebase (that one use rides inside an already-themed `STableRow`, where the bare border is easy to miss; the console's use is the section's own top-level chrome). Fixed via per-instance `.BorderImage`/`.BorderBackgroundColor`/`.BodyBorderImage` args (free, no new registration); a themed chevron glyph (`Theatre.ExpandableArea`) is left as a recommended, non-blocking follow-up. | Doc 16 §5.2 | The border/background fix is not optional — that's the actual "no new visual language" gap. The chevron-glyph polish is the two-way part. |
| 12 | Aspect-matte guide fill is plain `FLinearColor::Black` (~0.85 alpha), deliberately **not** a `Theatre.Colours.*` token — grepping this plugin's `Source/` for the native `bConstrainAspectRatio` letterbox mechanism returns zero hits (it's pure engine chrome, carries no Theatre styling), so matching it means *not* branding the guide. The three line-drawing guides (thirds/golden/safe-areas) correctly do use a Theatre token (`Theatre.Colours.TextSecondary`, alpha reduced locally) since there's no external element for those to match. | Doc 17 §4.3 | Two-way, cosmetic, but the reasoning matters more than the pick — flagged so nobody "fixes" this later by making it a token for consistency's sake and reintroduces the seam against the real letterbox bars. |
| 13 | `STheatreDropDown` was the obvious first-guess reuse for the Body/Sensor-Mode "searchable combo list" purely from its name, and was rejected on functional, not cosmetic, grounds: its contract (flat string list, no trailing-content slot, no text filter, click-to-close popup) can't carry the `pv` badge, the search box, or controller D-pad browsing. Mapped instead to `SSearchBox` (`Theatre.SearchBox` style, already used by `STheatreAssetLibrary`) + `SListView` of `STheatreOutlineRow`. | Doc 16 §5.3 | Not reversible-by-preference like the others — a correctness finding, recorded so `STheatreDropDown` isn't re-proposed here without re-reading why it doesn't fit. |

---

## 3. Named checkpoints for the user (nobody on this build compiles or runs the editor — orchestrator hands this list over verbatim)

**Compile-only checkpoints:**
1. `TheatreCameraConsole` builds with no circular-dependency error — verifies §0's `IModularFeatures`
   indirection actually breaks the `Theatre` ↔ `TheatreCameraConsole` cycle as designed, not just on
   paper.
2. `Source/Theatre/Public/Input/ITheatreCameraHandlerFactory.h`'s addition compiles cleanly against
   `IModularFeature` — no vtable/ABI concern expected (it's a brand-new interface, not an addition to
   an existing one), but confirm the include chain (`Features/IModularFeature.h` already pulled in by
   `ITheatreViewportService.h`) resolves the same way in the new header.
3. `TheatreEditor`/`TheatreTimeline`'s new `TheatreCameraConsole` dependency does not reintroduce a
   cycle given `TheatreEditor` already depends on `TheatreTimeline` — confirm UBT accepts the graph
   in §1.1's diagram (Doc 16 §4).
4. **(2026-08-07 amendment)** `TheatreCameraConsole.Build.cs` declares `TheatreSlateStyle` in
   `PrivateDependencyModuleNames` (§1.0/§1.2 fix) — without it, none of `SCameraConsolePanel.cpp`/
   `SCameraHudOverlay.cpp`/`SCameraGuideLayer.cpp` can include `FTheatreAppStyle.h` or any `STheatreXxx`
   widget header; confirm the include resolves and the module actually links.
5. **(2026-08-07 amendment)** The new `STheatreHudBindingRow` compiles against `FTheatreAppStyle`'s
   *actual* accessor names (`GetColor("Theatre.Colours.TextSecondary"/"TextPrimary"/"TextMuted")`,
   `GetFontStyle("Theatre.Font.Small"/"Body")`) — no new tokens were added for this widget (Doc 17
   §4.2), so any compile failure here means an accessor name was mistyped against the real style set,
   not that a token is missing; don't add one to make it compile, fix the name.

**Runtime/manual-verification checkpoints (visual/interactive — architect cannot verify these):**
4. Select a camera with a gamepad attached: confirm the HUD overlay (Doc 17) actually renders in
   Theatre.exe — this is the one thing `SViewportStatusMessage`/`STheatreToast` are verified to get
   wrong today (§0 of Doc 14), so it's the single highest-value visual check in this whole pass.
5. Rapid-toggle a hold button (e.g. `LB`) on and off several times quickly: confirm no visible flicker
   or channel-assignment "jumping" beyond the one channel being toggled (Doc 14 §4.5's stability claim).
6. With `bEnableLookAtTracking` active (via a target picked per Doc 15 §3), nudge the right stick:
   confirm tracking turns off the same frame and the HUD's `TRACKING`/`MANUAL` line flips immediately.
7. Hold `Special_Right` and tap `LB`/`RB`: confirm gear steps (not a hold-toggle on `LS_X`/`LS_Y`);
   release `Special_Right` and tap `LB`/`RB` again: confirm it now toggles the hold instead.
8. Dial a pose via console sliders with no controller attached, click **Commit Pose**, force a stage
   resync (e.g. reload the layer), confirm the pose persisted rather than reverting.
9. Click the new camera-console button on a camera row in both the scene outliner and the timeline
   outliner; click it on a non-camera row (should not appear at all) — confirms the `bIsCamera` gate
   in both injection points (Doc 16 §2) against live USD data, not just the reconciler's test fixtures.
10. Run the extraction script (§1.6) against the real `.jsx` file; spot-check the output for at least
    one `provenance:"mixed"` row (`sony_fx9`) and one `null`-converted `aspectRatio`/resolution row
    (also `sony_fx9`) rendering as "—" in the console's Sensor/Mode picker, not as `0`/blank.
11. Toggle each Guide independently at a couple of common viewport aspect ratios (16:9 window,
    ultrawide) — confirm the aspect-matte bars use the *previewed* mode's aspect ratio and do not
    fight with the native `bConstrainAspectRatio` letterboxing already shipped (recent commit
    "letterboxing cameras to correct aspect ratios") when both happen to be active at once.
12. **(2026-08-07 amendment)** Open the console panel and visually compare its five `SExpandableArea`
    sections against any other Theatre dock panel side by side — confirm no stock-engine grey
    border/arrow is visible (Doc 16 §5.2's fix); if the optional `Theatre.ExpandableArea` chevron
    registration was skipped, confirm the default engine triangle glyph is at least small/monochrome
    enough not to read as a visual mismatch on its own.
13. **(2026-08-07 amendment)** Decide and implement the actual "held" strikethrough mechanism for
    `STheatreHudBindingRow` (Doc 17 §4.2 flagged this as unresolved — Slate's `FTextBlockStyle` has no
    built-in strikethrough) before treating that widget as done; confirm the chosen mechanism (manual
    line overlay, or muted-color-without-strike) reads correctly at the HUD's small font sizes.
14. Place the aspect-matte guide preview and the real committed `bConstrainAspectRatio` letterbox side
    by side at the same aspect ratio (select a Sensor/Mode entry matching the camera's own committed
    aspect, per Doc 17 §4.3's corrected plain-black fill) — confirm the two bars are visually
    contiguous/indistinguishable, not just "both roughly black."
