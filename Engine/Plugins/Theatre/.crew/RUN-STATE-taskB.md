# Task B — Camera Console (TheatreCameraConsole module) — run state

Status: DONE (all files written, NOT compiled — build/launch explicitly out of scope per the
standing constraint).

## Cross-task state observed at start

All four parallel tasks had already landed in the working tree before this task started writing:
- **Task A**: `Source/Theatre/Public/Input/ITheatreCameraHandlerFactory.h` added;
  `TheatreInputSubsystem.cpp/.h` rewired to call
  `GetTheatreCameraHandlerFactory()->CreateRootCameraContext()`; deleted
  `FCameraInputHandlerBase`/`_LayoutB`/`_LayoutC`/`CVarCameraLayout`/`SwitchLayout()`. The original
  deleted source was recovered via `git diff` (the delete is uncommitted, so `git show HEAD~N`
  doesn't have it) and used as the verbatim port source for `FCameraLiveOperationContext`.
- **Task C**: `STheatreVmStageTreeRow::Construct` (`TheatreUsdStageTreeView.cpp`) and
  `STimelineOutliner::CreatePrimRowWidget` already call
  `FTheatreCameraConsoleModule::Get().OpenConsoleForCamera(Prim)` behind a `bIsCamera` gate, and
  both Build.cs files already list `TheatreCameraConsole` as a dependency. **This task did not
  touch either outliner .cpp/.h/.Build.cs again** — only built the module they already call into.
- **Task D**: `Content/Resources/CameraSensorDB.json` + extraction script already exist (23
  bodies, 204 modes — note the header comment's "198 modes" claim is stale per Task D's own
  verification; schemaVersion 1, matches Doc 18 §2's shape exactly).
- **Task E**: `FTheatreUsdStageVm::RequestSetTransform(FNodeId, FVector, FQuat,
  FOnVmOpCompleted={})` and `RequestSetCameraIntrinsics(FNodeId, TMap<FString,float>,
  FOnVmOpCompleted={})` already added to `TheatreUsdStageVm.h`. Confirmed intrinsics key
  whitelist: `focal_mm`, `horizontal_aperture_mm`, `vertical_aperture_mm`, `f_stop`,
  `focus_distance_cm`, `clipping_near_cm`, `clipping_far_cm`.

## Corrections applied (the two flagged in the task prompt)

1. **Doc 16 §1 static-pose-commit routing — overridden per the prompt's explicit instruction.**
   `SCameraConsolePanel::OnCommitPoseClicked` calls `Store->RequestSetTransform(...)` /
   `Store->RequestSetCameraIntrinsics(...)` (Task E's ops) — NOT
   `UTheatreStatics::TheatreExecutePythonCmd` directly against `set_prim_transform`/
   `set_camera_intrinsics`. `CameraNodeId` is resolved once via `Store->ResolveByPath(PrimPath)`
   in `SCameraConsolePanel::SetCamera` and cached. Same routing used by
   `FCameraMenuNavContext::Confirm` (Sensor/Mode leaf commit) and
   `SCameraConsolePanel::CommitSensorMode` (non-controller path) for `RequestSetCameraIntrinsics`.

2. **Rebind algorithm — the task-prompt-corrected version (Pedestal two-channel vacate) is what's
   implemented, not Doc 14 §4.5's literal text.** `FCameraLiveOperationContext::OnHoldToggleOn`
   (`Contexts/FCameraLiveOperationContext.cpp`) vacates **every** channel currently mapped to the
   param being held, not just the toggled channel — found by scanning `State->Assignment` for all
   entries whose value equals the held param, with the just-toggled channel first in the vacated
   list (stable order), then reassigning each vacated channel independently.
   **Explicit confirmation, traced by hand against the default state:** holding only `DPad_Right`
   (channel `LT`, default-mapped to `Pedestal`) — `Assignment.Find(LT)` = `Pedestal` →
   `Held.Add(Pedestal)` → scan finds `RT` also maps to `Pedestal` → `VacatedChannels = [LT, RT]` →
   both removed from `Assignment` → `LT` reassigned to the next highest-priority eligible param
   (`Roll`, since Pan/Tilt/Dolly/Truck are still on the four sticks) → `RT` reassigned to the next
   (`Focus`) → **`Assignment` now has zero entries for `Pedestal`**, satisfying the invariant
   exactly as specified. `OnHoldToggleOff(LT)` later un-holds `Pedestal` (read from
   `HeldParamByToggleChannel[LT]`, recorded at ON-time — **not** `Assignment.Find(LT)`, which by
   then holds `Roll`) with no reassignment, per spec.

## Self-caught bug (worth flagging explicitly)

The root context's `OnActivated()`/`OnDeactivated()` (HUD mount/unmount) are never called by
anything external — `ITheatreCameraInputContext`'s virtuals are invoked by
`FTheatreCameraContextStack::Push/Pop/Reset` for the two **transient overlay** contexts, but the
root (`FCameraLiveOperationContext`) is never itself `Push()`ed onto any stack; it owns one, for
overlays on top of it. Caught while wiring the module and fixed by calling `OnActivated()`/
`OnDeactivated()` directly from the root context's own constructor/destructor. Without this the
HUD would silently never mount — exactly the kind of pre-existing bug class Doc 14 §0(b) warns
about for the two *dead* overlay widgets, reintroduced fresh here if missed.

## Judgment calls / implementation-time decisions (not fully pinned down by the docs)

1. **Optical-channel rates** (Focal mm/s, Focus channel cm/s, Sensor-shift mm/s, Roll deg/s when
   channel-driven) — no design doc specifies these. Chosen: Focal 25 mm/s, Focus-channel 50 cm/s
   (matches the existing digital near/far rate), Sensor-shift 5 mm/s, Roll 45 deg/s (matches the
   old DPad-roll rate). Two-way door: wrong feel is immediately visible/retunable via the stick and
   the HUD, not silently-wrong data — no over-engineering-guard trigger.
2. **Pan/Tilt/Roll rotation model kept byte-for-byte "as broken/frame-rate-dependent" as the old
   code** — `CameraInput.X/Y` were accumulated per-frame and added directly to `Rot.Yaw/Pitch` with
   **no `DeltaTime` scaling** in the deleted original. Ported verbatim (Pan/Tilt); Roll (new, since
   it never had an analog channel before) was given an explicit `RollRateDegPerSec * DeltaTime`
   scale instead, since it has no old precedent to match and an unscaled-by-dt roll would be
   wildly framerate-dependent for a *newly analog* control. Recorded as a deliberate asymmetry.
3. **`FCameraTargetPickContext`'s three sub-modes are implemented as public methods
   (`ConfirmTrackPrim`/`ConfirmMedianOfCharacters`/`ConfirmFixedPointFromRaycast`/
   `ConfirmFixedPointFromWorldPoint`) rather than a fully wired segmented-control UI in the panel.**
   `SCameraConsolePanel::OnPickTargetClicked` currently always pushes `ETargetPickMode::TrackPrim`.
   Doc 15 §3's segmented control (Track Prim / Median / Fixed Point) and the Median mode's
   multi-select-driven "Compute & Set Fixed Point" button are not built out in the panel UI in this
   pass — the underlying context methods are complete and correct, but the panel doesn't yet expose
   a control to pick the other two sub-modes or to feed `ConfirmMedianOfCharacters` a multi-selected
   path list. Flagged as the single biggest scope-trim in this pass, given the size of everything
   else specified. Not a silent gap: recorded here and the method signatures are ready for a
   follow-up pass to wire the segmented control + multi-select read to them.
4. **`do_raycast`/`get_bounds_centroid` origin/direction args sent as plain 3-double JSON lists**
   (`VecToListArg` helper), not the `{__type__:"vec3"}` form `TheatreJson::Val(FVector)` produces —
   matches Task E's own documented precedent for `set_prim_transform`'s `translate` arg (both
   Python functions type-hint `list`, not a `Gf.Vec3f`-shaped kwarg) rather than introducing a
   second, inconsistent encoding for the same "plain coordinate list" shape.
5. **HUD idle-fade implemented as a plain time-tracked lerp in `SCameraHudOverlay::Tick`**, not a
   literal `FCurveSequence` instance — functionally equivalent (bright for 3s after a rebind, fades
   to ~25% opacity over the next 1s), simpler to reason about. `RenderOpacity` has no declarative
   `SLATE_ATTRIBUTE` on the base `SWidget::FArguments` (confirmed by reading `SWidget.h` — it's
   `SetRenderOpacity()`-only, imperative), so the readout `SBorder` is held via `SAssignNew` and
   pushed a fresh value every `Tick()` rather than bound as a declarative attribute.
6. **Held-state "strikethrough" mechanism for `STheatreHudBindingRow`** (the one thing the prompt
   explicitly said to decide-and-disclose, not ask): a thin 1px line-brush `SOverlay`'d across the
   full row width, vertically centered, tinted `Theatre.Colours.TextMuted`, shown only when
   `bHeld` — plus the label color itself switches to `TextMuted`. Not a true per-glyph strike (it
   doesn't measure text run width), but reads correctly as "struck out" at the HUD's small font
   sizes without new layout-measurement code.
7. **`SCameraHudOverlay`'s "Held: ..." strip is a plain `STextBlock`**, not N additional
   `STheatreHudBindingRow` instances — Doc 17 §3's literal mock text ("Held: Roll, SensorShiftV")
   is a single line, and a held param has no channel/glyph to show, so the six-row widget's
   glyph+label+placeholder shape doesn't fit that content anyway. `STheatreHudBindingRow` is used
   for the six fixed per-channel HUD rows (never held, by construction — a channel's occupant is
   never a currently-Held param) and for the console's per-Lens-param compact rows (where `bHeld`
   is genuinely meaningful, since Focus/Focal/SensorShiftH/V *can* be frozen).
8. **`SCameraConsolePanel`'s D-pad-controller-browse entry point** is a plain toggle button
   ("D-Pad Browse") in the Body section header rather than true focus-detection ("pushed when the
   Body or Sensor-Mode picker is *focused* while a controller is present," Doc 16 §3.1's literal
   wording) — Slate focus-tracking on an `SListView`/`SSearchBox` to auto-push/pop the context on
   focus-enter/exit was judged too large an addition for this pass; an explicit toggle achieves the
   same reachable state (push/pop `FCameraMenuNavContext`) with a visible, discoverable affordance
   instead of an implicit one. Gated on `IsGamepadAttached()`.
9. **Pose-section "read back on open" (Doc 16 §3.1) reads live actor state, not a
   `primlib.get_prim_transform`/camera-intrinsic-getter round-trip.** I did not verify a
   `get_prim_transform` (or equivalent camera-intrinsics getter) atomic exists under that exact
   name in `theatre_py` — only the *setters* (`set_prim_transform`, `set_camera_intrinsics`) were
   confirmed present during this task's reads. Reading live `ACineCameraActor`/
   `UCineCameraComponent` state instead is correct for the common case (right after a stage sync
   the generated actor already reflects the authored USD values) but will show stale values if the
   panel is opened on a camera whose actor-local state has drifted from USD without a resync in
   between. Flagged as a scoped-down implementation relative to the doc's literal "read back on
   open" wording — not silently dropped, recorded here.
10. **Camera-console dock panel placement**: right-edge floating panel (`ETheatreDockEdge::Right`
    for both chip and panel edge), self-sizing (`PanelSize = 0.f`), starts closed, no
    `ToggleKey` (opened only via the two outliner buttons Task C already wired) — no doc pins this
    down explicitly; modeled on the Outliner's left-column floating-panel precedent in
    `TheatreEditor.cpp` since Left/Bottom are already taken by Outliner/Asset-Library/Timeline.

## File list — created / changed

**New module `TheatreCameraConsole`:**
- `Source/TheatreCameraConsole/TheatreCameraConsole.Build.cs`
- `Source/TheatreCameraConsole/Public/TheatreCameraConsoleModule.h`
- `Source/TheatreCameraConsole/Private/TheatreCameraConsoleModule.cpp`
- `Source/TheatreCameraConsole/Public/CameraConsoleState.h`
- `Source/TheatreCameraConsole/Private/TheatreCameraContextStack.h`
- `Source/TheatreCameraConsole/Private/TheatreCameraContextStack.cpp`
- `Source/TheatreCameraConsole/Private/Contexts/FCameraLiveOperationContext.h`
- `Source/TheatreCameraConsole/Private/Contexts/FCameraLiveOperationContext.cpp`
- `Source/TheatreCameraConsole/Private/Contexts/FCameraMenuNavContext.h`
- `Source/TheatreCameraConsole/Private/Contexts/FCameraMenuNavContext.cpp`
- `Source/TheatreCameraConsole/Private/Contexts/FCameraTargetPickContext.h`
- `Source/TheatreCameraConsole/Private/Contexts/FCameraTargetPickContext.cpp`
- `Source/TheatreCameraConsole/Private/CameraSensorDB.h`
- `Source/TheatreCameraConsole/Private/CameraSensorDB.cpp`
- `Source/TheatreCameraConsole/Private/Widgets/SCameraConsolePanel.h`
- `Source/TheatreCameraConsole/Private/Widgets/SCameraConsolePanel.cpp`
- `Source/TheatreCameraConsole/Private/Widgets/SCameraHudOverlay.h`
- `Source/TheatreCameraConsole/Private/Widgets/SCameraHudOverlay.cpp`
- `Source/TheatreCameraConsole/Private/Widgets/SCameraGuideLayer.h`
- `Source/TheatreCameraConsole/Private/Widgets/SCameraGuideLayer.cpp`

**New widget in `TheatreSlateStyle` (existing module):**
- `Source/TheatreSlateStyle/Public/Widgets/STheatreHudBindingRow.h`
- `Source/TheatreSlateStyle/Private/Widgets/STheatreHudBindingRow.cpp`

**Changed:**
- `Theatre.uplugin` — added the `TheatreCameraConsole` module entry (`Editor` /
  `PostEngineInit`), inserted after `TheatreTimeline`.

**Confirmed NOT re-touched (Task C already did these):**
- `Source/TheatreEditor/TheatreEditor.Build.cs`, `Source/TheatreEditor/Private/TheatreUsdStageTreeView.cpp`
- `Source/TheatreTimeline/TheatreTimeline.Build.cs`, `Source/TheatreTimeline/Public/Widgets/STimelineOutliner.h`, `Source/TheatreTimeline/Private/Widgets/STimelineOutliner.cpp`

## Compile-risk checkpoints (merged with Doc 19 §3's list — new items marked NEW)

1. `TheatreCameraConsole` builds with no circular-dependency error (Doc 19 checkpoint 1).
2. `ITheatreCameraHandlerFactory.h` compiles cleanly (Doc 19 checkpoint 2) — already true, Task A's
   file, unmodified by this task.
3. `TheatreEditor`/`TheatreTimeline`'s dependency on `TheatreCameraConsole` doesn't reintroduce a
   cycle (Doc 19 checkpoint 3) — already Task C's concern; my module's own Build.cs depends only on
   `Theatre` + `TheatreUsdOutlinerViewModels` + `TheatreSlateStyle` + engine/USD modules, no reverse
   edge onto `TheatreEditor`/`TheatreTimeline`.
4. `TheatreCameraConsole.Build.cs` declares `TheatreSlateStyle` (Doc 19 checkpoint 4) — done.
5. `STheatreHudBindingRow` compiles against real `FTheatreAppStyle` accessor names (Doc 19
   checkpoint 5) — used `Theatre.Colours.TextSecondary/TextPrimary/TextMuted`,
   `Theatre.Font.Small/Body`, all verified present in `FTheatreAppStyle.cpp` before use.
6. **NEW** — `SCameraConsolePanel.h`/`.cpp` forward-declares `struct FCameraBodyEntry`/
   `FCameraModeEntry` but stores them by `TSharedPtr` in `TArray` members; the .cpp includes the
   full `CameraSensorDB.h` definition before any destructor-triggering usage, but this pattern is
   worth a compiler pass to confirm no incomplete-type instantiation error at the header/cpp
   boundary.
7. **NEW** — `SCameraGuideLayer::OnPaint`'s `FSlateDrawElement::MakeBox` calls with
   `AllottedGeometry.ToPaintGeometry(Size, FSlateLayoutTransform(Offset))` — verify this exact
   `ToPaintGeometry` overload signature against the installed engine version; if it's been
   renamed/reshaped, this is the one spot in the guide painter most likely to need adjustment.
8. **NEW** — `STheatreNumericBox<float>` is a header-only template; every
   `SNew(STheatreNumericBox<float>)` call site in `SCameraConsolePanel.cpp` instantiates it fresh —
   no issue expected, but it's a lot of template instantiations in one .cpp, worth watching build
   time on.
9. **NEW** — `FCameraLiveOperationContext`'s `GearSpeeds`/`GearNames` `static constexpr` arrays are
   declared and defined inline in the header (matching the original deleted code's pattern) — C++17
   inline-static-constexpr should need no out-of-line definition, but flagging since this exact
   shape was one to double-check in the original code too.
10. **NEW** — `FCameraMenuNavContext`/`FCameraTargetPickContext` both call
    `FTheatreCameraConsoleModule::Get().PopOverlayContext(Actor.Get())` from inside their own
    `HandleKeyDownEvent`/`Confirm`/`Cancel` methods, which (via `FTheatreCameraContextStack::Pop`)
    unregisters and destroys the calling object's last strong reference while still executing one of
    its own member functions if nothing else holds a ref. `FTheatreCameraContextStack::Contexts`
    holds a `TSharedRef`, and `Pop()` keeps a local `TSharedRef<ITheatreCameraInputContext> Popped`
    alive for the duration of the call, so the object survives until `Pop()` returns — but this is
    exactly the kind of self-destruction-during-a-virtual-call pattern worth a second look in review.

## Runtime/manual-verification checkpoints (merged with Doc 19 §3 — new items marked NEW)

1. Select a camera with a gamepad attached: confirm the HUD overlay actually renders in
   Theatre.exe (Doc 19 checkpoint 4/highest-value check).
2. Rapid-toggle a hold button (e.g. `LB`) on/off several times: confirm no flicker beyond the one
   channel toggled (Doc 19 checkpoint 5).
3. With tracking active, nudge the right stick: confirm tracking turns off the same frame and the
   HUD's TRACKING/MANUAL line flips immediately (Doc 19 checkpoint 6).
4. Hold `Special_Right` and tap `LB`/`RB`: confirm gear steps, not hold-toggle; release and tap
   again: confirm hold-toggle now fires (Doc 19 checkpoint 7).
5. Dial a pose via console sliders (no controller), click Commit Pose, force a stage resync,
   confirm the pose persisted (Doc 19 checkpoint 8) — **this is now going through
   `Store->RequestSetTransform`/`RequestSetCameraIntrinsics`, not direct dispatch; also confirm the
   VM's notice-confirmed reconciliation round-trip doesn't introduce a visible delay/flicker Doc 16
   §1's rejected-fallback path wouldn't have had.**
6. Click the camera-console button on a camera row in both outliners; confirm it does not appear
   on a non-camera row (Doc 19 checkpoint 9) — **Task C's concern, but worth re-confirming end to
   end now that the module they call into actually exists.**
7. Run the extraction script; spot-check a `provenance:"mixed"` row and a `null`-converted
   aspectRatio/resolution row render as "—" (Doc 19 checkpoint 10) — **Task D's concern, already
   done per its own RUN-STATE; re-verify the C++ side (`FCameraSensorDB::Load` /
   `SCameraConsolePanel`'s mode-row rendering) actually surfaces the `TOptional` unset state as "—",
   not blank/0 — I did not add an explicit "—" fallback string in the mode-row label in this pass
   (only the guide-toggle greyout reads `AspectRatio.IsSet()`); the mode list row itself shows only
   `Mode.Name`, not the aspect ratio value, so there is currently no on-screen "—" to check for
   aspect ratio specifically — flagging this as an incomplete surface, not a wrong one.**
8. Toggle each Guide independently at a couple of viewport aspect ratios; confirm aspect-matte bars
   use the previewed mode's ratio and don't fight the native `bConstrainAspectRatio` letterboxing
   (Doc 19 checkpoint 11).
9. Open the console panel and compare its five `SExpandableArea` sections against another Theatre
   dock panel side by side; confirm no stock engine border/arrow reads as a mismatch (Doc 19
   checkpoint 12) — the optional `Theatre.ExpandableArea` chevron registration was **not** added in
   this pass (recommended, non-blocking per Doc 16 §5.2); the border/background fix (the part that
   actually matters) **was** applied via the per-instance `.BorderImage`/`.BorderBackgroundColor`/
   `.BodyBorderImage` args on every `SExpandableArea` in `SCameraConsolePanel.cpp`.
10. Confirm the chosen held-state strikethrough mechanism (full-row 1px muted line, judgment call
    #6 above) reads correctly at the HUD's small font sizes (Doc 19 checkpoint 13).
11. Place the aspect-matte guide preview next to the real committed letterbox at the same ratio;
    confirm visual contiguity (Doc 19 checkpoint 14).
12. **NEW** — Exercise `FCameraTargetPickContext`'s Median-of-Characters and Fixed-Point-from-raycast
    paths directly (they have no panel UI hook yet, per judgment call #3) — either via a temporary
    debug call or as the first item in a follow-up pass — before relying on them; only Track Prim is
    reachable from the shipped panel UI in this pass.
13. **NEW** — Verify `SCameraGuideLayer`'s aspect-matte fill is visually black/opaque-enough at
    0.85 alpha over a bright viewport background, and that the vertical-vs-horizontal matte-bar
    branch picks the correct axis at a genuinely wide (ultrawide) and genuinely tall (portrait-ish)
    window size, not just 16:9.
14. **NEW** — Confirm `SCameraConsolePanel`'s "D-Pad Browse" toggle button (judgment call #8) is
    discoverable/legible as the substitute for Doc 16 §3.1's implicit focus-driven entry — this is a
    UX simplification, not a hidden feature, but it changes the interaction model from what the doc
    describes and is worth the user's explicit sign-off.
