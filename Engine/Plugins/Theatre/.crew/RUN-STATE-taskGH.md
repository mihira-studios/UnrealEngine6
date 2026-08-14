# Task GH — Camera Console bug-fix pass (Fixes 3, 4, 6)

Scope per brief: `SCameraConsolePanel.cpp`/`.h` and `SCameraHudOverlay.cpp`/`.h`. Ended up also
touching `Contexts/FCameraMenuNavContext.cpp` (the D-pad twin of Fix 3's mouse path — the brief itself
says "fix BOTH, they must stay consistent"). **`TheatreCameraConsoleModule.cpp` was NOT touched** —
see the Fix 4 correction below for why that matters.

## Brief-vs-reality correction (flagging, not silently working around)

Fix 4's brief says: *"fix `SCameraConsolePanel.cpp`'s dock registration (wherever it calls
`ITheatreViewportService::RegisterDockPanel`...)"*. That call does **not** exist in
`SCameraConsolePanel.cpp` — it's in `FTheatreCameraConsoleModule::OpenConsoleForCamera`
(`TheatreCameraConsoleModule.cpp`, lines ~141-160), the exact file the brief separately named as the
*other* task's territory ("no overlap... safe to run alongside it"). Also: `FTheatreDockPanelDesc` has
no field for "reserve a sub-region of my own edge" — the closest levers are `PanelSize`/`PanelEdge`,
neither of which can carve an L-shaped gap out of one corner. I did not touch that file or that
struct. Instead I solved Fix 4 entirely inside `SCameraConsolePanel.cpp`'s own rendered content (see
below), which stays inside the assigned files and sidesteps the file-boundary conflict rather than
resolving it by argument.

## Fix 3 — Body/Sensor-Mode must change the live camera immediately

**Root cause confirmed**: both `SCameraConsolePanel::CommitSensorMode` (mouse path) and
`FCameraMenuNavContext::Confirm` (D-pad path) called `Store->RequestSetCameraIntrinsics` directly on
selection — exactly the bypass-the-actor design the brief says to overrule. Fixed both to set
`UCineCameraComponent::Filmback.SensorWidth/SensorHeight` on the live actor instead, matching the Lens
section's `OnValueChanged` → direct-actor-property pattern:
- `SCameraConsolePanel.cpp` `CommitSensorMode` — now `Cine->Filmback.SensorWidth/SensorHeight = Mode.GateWidthMm/GateHeightMm`, no VM/Store call.
- `Contexts/FCameraMenuNavContext.cpp` `Confirm()` — same actor write via `Cast<ACineCameraActor>(Actor.Get())->GetCineCameraComponent()`. Added `CineCameraActor.h`/`CineCameraComponent.h` includes (module already depends on `CinematicCamera`). Removed the now-unused `TheatreUsdOutlinerViewModels.h`/`TheatreUsdStageVm.h` includes from this file. `CameraNode` member is retained (unread now) rather than ripped out, since it's part of the ctor contract `SCameraConsolePanel::ToggleControllerBrowse` already relies on — noted in a comment.

**Commit Pose read-back — already correct, brief's premise was stale.** The brief says Commit Pose
"was never told to read `Filmback.SensorWidth/SensorHeight`." I read `OnCommitPoseClicked` before
touching anything: it **already** reads `Cine->Filmback.SensorWidth`/`SensorHeight` into
`horizontal_aperture_mm`/`vertical_aperture_mm` in the `TMap` passed to `RequestSetCameraIntrinsics`.
No code change was needed there. I added a one-line comment pointing at why those two entries matter
(so a future reader doesn't "fix" something that isn't broken) but made no functional change. This
means the "silent data-loss on Commit" half of Fix 3 the brief worried about did not actually exist in
this codebase state — only the live-preview half (the `CommitSensorMode`/`Confirm` bypass) was real.

## Fix 4 — console dock must never cover the Scene/Shot Design chips

**Investigation.** The mode switch + Layers + Log cluster is `FTheatreEditorModule`'s
`ModeSwitchOverlayWidget` (`TheatreEditor.cpp` ~line 494), mounted via a **raw**
`ITheatreViewportService::AddViewportOverlay` call — **not** a chip-dock panel or chip. Its footprint:
`HAlign_Right`/`VAlign_Top`, `Padding(0, 12, 12, 0)`, all three children (Layers, Log,
`BuildModeSwitch`'s `STheatreToggleSwitch`) sharing `Height(30.f)`.

**Finding: no reserved-region API covers this.** `ITheatreViewportService::GetDockPanelEdgeExtent` /
`GetDockEdgeChromeExtent` (and the launcher's `STheatreChipDock::EdgeReserve`/`EdgeOccupancy` behind
them) only see `FPanelRecord`s registered via `RegisterDockPanel`, or registered chips. The mode-switch
cluster is neither — it bypasses the chip dock's collision-proofing entirely (that system's own header
comment claims "a panel can never cover a chip strip," which is true only for panels vs. registered
chips/panels; this cluster isn't one). So there is genuinely no live value this panel can query for
that cluster's size — confirmed by reading `STheatreChipDock.cpp` in full, not inferred.

**Why the overlap happens.** The console panel is a Right-edge chip-dock float
(`PanelEdge = Right`, `bDisplaceViewport = false`, `PanelSize = 0`). `STheatreChipDock.cpp`'s
`FloatVAlign(Right)` returns `VAlign_Fill` (only Top/Bottom floats get `VAlign_Top`/`VAlign_Bottom`),
so the panel's opaque background spans the *entire* viewport height on the right, including the top-
right corner. Compounding it: `STheatreChipDock::BuildInterior` composites the viewport (slot 0) first
and every open dock-panel float afterward in the same `SOverlay`, so *any* right/left/top/bottom float
draws on top of the mode-switch cluster (which lives one level deeper, inside the viewport's own
nested overlay) regardless of any Z-order — there is no Z-order lever from this side either.

**Fix landed** (`SCameraConsolePanel.cpp::Construct`): reserve an empty, `SelfHitTestInvisible`
top-of-panel gap sized to clear the cluster (`12.f` top inset + `30.f` height, plus
`ViewportService->GetDockChromeGap()` for a matching spacing unit), then put the panel's real content
(header + border chrome) below it in a second, `FillHeight(1.f)` slot. Since the gap clears the
cluster's full height, there's no vertical overlap regardless of how wide either region is — the
panel's card literally does not paint above that line.

**Known drift risk, disclosed rather than silently absorbed**: the `12.f`/`30.f` constants duplicate
`TheatreEditor.cpp`'s literals by hand (cross-module, no shared constant, no query API). If that
cluster's padding or button height changes there, this clearance goes stale silently. Treated as a
two-way door (cheap pixel-value fix later) per `pushback-core`, not escalated — recorded in-code at the
constant definitions in `SCameraConsolePanel.cpp`.

## Fix 6 — HUD readout must survive the Timeline expanding

**Mechanism confirmed (not guessed):** the Timeline's dock desc (`TheatreEditor.cpp`'s
`MakeTimelineDockDesc`) has `bDisplaceViewport = false` — it is a **float**, not a displacing slice.
The 3D viewport does **not** shrink when the Timeline opens/expands; the Timeline draws *over* it. The
HUD readout is mounted via `SCameraHudOverlay`'s own `AddViewportOverlay` call, which lands inside
`STheatreViewport`'s own nested `ViewportOverlay` — composited as `Center`'s first (bottom-most) slot
in `STheatreChipDock::BuildInterior`, i.e. **structurally below every dock-panel float**, Timeline
included. So this is the second branch the brief named ("Timeline overlays a viewport that doesn't
resize"), and — same as Fix 4 — no `ZOrder` value passed to `AddViewportOverlay` can fix it, because
that parameter only orders widgets within the viewport's own nested overlay, never against a sibling
of the *outer* chip-dock overlay.

**Fix landed** (`SCameraHudOverlay.cpp::Construct`): replaced the static
`.Padding(24.f, 0.f, 0.f, 24.f)` on the readout's `SOverlay::Slot` with
`.Padding(TAttribute<FMargin>::CreateLambda(...))`, recomputing the bottom margin every layout pass as
`24.f + ViewportService->GetDockEdgeChromeExtent(ETheatreDockEdge::Bottom)`. This is the exact API
`ITheatreViewportService.h` documents for this shape of problem ("the camera PIP has to clear the
Asset Library in Set Design and the Timeline in Shot Design... without caring which panel is
registered"), and its own doc comment says to query it live rather than cache it — which is what the
lambda does.

## Files changed
- `Source\TheatreCameraConsole\Private\Widgets\SCameraConsolePanel.cpp` — Fix 3 (`CommitSensorMode`,
  comment-only note on `OnCommitPoseClicked`) + Fix 4 (`Construct`, new anonymous-namespace constants,
  `#include "ITheatreViewportService.h"`).
- `Source\TheatreCameraConsole\Private\Widgets\SCameraHudOverlay.cpp` — Fix 6 (`Construct`,
  `#include "ITheatreViewportService.h"`).
- `Source\TheatreCameraConsole\Private\Contexts\FCameraMenuNavContext.cpp` — Fix 3 D-pad twin
  (`Confirm`), include changes.
- No header (`.h`) changes were needed for any of the three fixes.
- `TheatreCameraConsoleModule.cpp`, `SCameraGuideLayer.*`, and anything under `TheatreEditorLauncher`
  or `TheatreEditor.cpp` — **not touched**.

**`SCameraConsolePanel.cpp` edits are fully landed** — safe for the queued slider-widget redesign task
to start editing it now.

## Compile-risk / runtime checkpoints (not build-verified — per standing constraint)

1. `TAttribute<FMargin>::CreateLambda(...)` passed to `SOverlay::Slot().Padding(...)` — verified against
   the real signature in `Engine\Source\Runtime\SlateCore\Public\Layout\BasicLayoutWidgetSlot.h`
   (`TPaddingWidgetSlotMixin::FSlotArgumentsMixin::Padding(TAttribute<FMargin>)`); there is **no**
   `Padding_Lambda` convenience setter on a slot (that pattern only exists on widget `FArguments` via
   the `SLATE_ATTRIBUTE` macro) — checked Tier-3 source directly rather than assuming symmetry with
   widget-level lambdas.
2. `ITheatreViewportService.h` newly included in both `.cpp` files — `Theatre` is already a
   `PublicDependencyModuleNames` entry in `TheatreCameraConsole.Build.cs`, so this should resolve, but
   was not compiled.
3. `CineCameraActor.h`/`CineCameraComponent.h` added to `FCameraMenuNavContext.cpp` — `CinematicCamera`
   is already a private dependency (same headers `SCameraConsolePanel.cpp` already includes), not
   compiled.
4. **Runtime checkpoint (Fix 3):** pick a Sensor/Mode entry with a visibly different aspect ratio than
   the camera's current gate, via the mouse picker — confirm the framing changes immediately in the
   viewport before touching Commit Pose. Repeat via the D-pad picker (`FCameraMenuNavContext`) with a
   gamepad attached. Then Commit Pose and reopen the console (or inspect the USD attrs) to confirm
   `horizontal_aperture_mm`/`vertical_aperture_mm` persisted.
5. **Runtime checkpoint (Fix 4):** open the Camera Console and visually confirm its card no longer
   overlaps the Layers/Log buttons or the Set Design/Shot Design switch at any window size; if there's
   still a sliver of overlap or an oversized empty gap, the `12.f`/`30.f` constants in
   `SCameraConsolePanel.cpp` (search `ModeSwitchClusterTopInset`/`ModeSwitchClusterHeight`) are the
   pixel values to retune — a two-way door, not a structural fix.
6. **Runtime checkpoint (Fix 6):** expand the Timeline drawer in Shot Design with the camera console's
   HUD readout visible; confirm the readout box slides up to sit above the drawer rather than being
   covered, and slides back down when the Timeline collapses. Also check Set Design with the Asset
   Library strip open, since `GetDockEdgeChromeExtent(Bottom)` reports whichever bottom panel is
   occupying that edge, not Timeline specifically.

## Standing constraint honored
No build run, no editor launch, no compile attempted.
