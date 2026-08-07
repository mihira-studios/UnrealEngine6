# Task C — run state

Status: DONE (edits made, NOT compiled — build/launch explicitly out of scope per task constraint).

## Files changed

1. `Source/TheatreEditor/Private/TheatreUsdStageTreeView.cpp` (Site 1 — scene outliner)
   - Added `#include "TheatreCameraConsoleModule.h"` and `#include "Widgets/STheatreIconButton.h"`.
   - In `STheatreVmStageTreeRow::Construct()`, added a fourth `Trailing->AddSlot()` immediately
     after the existing Payload/count-badge slot, gated on `Snapshot != nullptr && Snapshot->bIsCamera`
     (eagerly evaluated at construction — see note below). Holds an `STheatreIconButton`
     (`bFlat(true)`, `Width/Height(24.f)`, `IconSize(16.f)`, `CornerRadius(6.f)`, `IconColor` =
     `Theatre.Colours.TextSecondary`, `Icon` = `Theatre.Icons.Camera`, tooltip "Open Camera
     Console") wired via `.OnClicked(this, &STheatreVmStageTreeRow::OnOpenCameraConsole, Snapshot->Path)`.
   - Added private method `FReply OnOpenCameraConsole(FString PrimPath) const` that calls
     `FTheatreCameraConsoleModule::Get().OpenConsoleForCamera(PrimPath)` and returns
     `FReply::Handled()`. No USD/pxr touch, no reach into camera-console internals — matches the
     row's existing `Store->Set*`/`ITheatreViewportService` discipline.

2. `Source/TheatreTimeline/Private/Widgets/STimelineOutliner.cpp` (Site 2 — timeline outliner)
   - Added `#include "TheatreCameraConsoleModule.h"`.
   - In `CreatePrimRowWidget()`, added a second `bIsCamera`-gated `Trailing->AddSlot()` immediately
     after the existing "make active camera" slot (same `STheatreIconButton` size/style: 24x24,
     IconSize 16, CornerRadius 6, `TextSecondary` tint), icon = `Theatre.Icons.Camera`, tooltip
     "Open Camera Console", `.OnClicked(this, &STimelineOutliner::OnOpenCameraConsole, Prim)`.
   - Added `FReply STimelineOutliner::OnOpenCameraConsole(FString Prim) const` calling
     `FTheatreCameraConsoleModule::Get().OpenConsoleForCamera(Prim)`.

3. `Source/TheatreTimeline/Public/Widgets/STimelineOutliner.h`
   - Added declaration `FReply OnOpenCameraConsole(FString Prim) const;` next to `MakeCameraActive`.

4. `Source/TheatreEditor/TheatreEditor.Build.cs`
   - Added `"TheatreCameraConsole"` to `PrivateDependencyModuleNames` (same list `TheatreUsdOutlinerViewModels`/`TheatreTimeline` already live in).

5. `Source/TheatreTimeline/TheatreTimeline.Build.cs`
   - Added `"TheatreCameraConsole"` to `PrivateDependencyModuleNames` (same list `TheatreUsdOutlinerViewModels` already lives in).

## Deviation from the task's literal premise (flagged per pushback-core, not silently absorbed)

The brief says to match "the exact construction pattern of the neighboring Eye/Payload
icon-button slots" in Site 1. That premise doesn't hold: I read `Construct()` end-to-end and
neither the Eye slot (`BuildVisibilityWidget()` — a hand-built `SButton`+`SImage`) nor the Payload
slot (a raw `SCheckBox`) uses `STheatreIconButton` anywhere in this file — I grepped to confirm.
There is nothing there to literally match. I resolved this by mirroring Site 2's *actual*
`STheatreIconButton` icon-button pattern (24x24 / IconSize 16 / CornerRadius 6 / `TextSecondary`
tint) instead, since that is the one real precedent in this codebase for "small icon-button in an
outliner trailing slot," and applied the identical sizing to both sites so the two outliners read
as one system. This is a two-way door (pure visual styling) — no escalation, but noting it rather
than silently pretending the Eye/Payload slots were the template.

## Icon token choice

No console/terminal-shaped icon is registered in `FTheatreAppStyle`, and the task explicitly says
not to add new registrations. I used the already-registered `Theatre.Icons.Camera` token. This
isn't just "closest available guess" — I found actual precedent: `Source/TheatreEditor/Private/TheatreEditor.cpp`
(~line 1970) already uses this exact icon/brush to open a per-camera tools panel
(Orientation/Move/Angles/Lenses/Variants — `ViewportMenuSwitcher->SetActiveWidgetIndex(1)`), which
looks like the very "camera console" concept this task's button opens. Verify once Task B's module
lands whether that viewport-toolbar camera panel and `FTheatreCameraConsoleModule` are the same
surface — if they are, there may be a UX argument for these two paths to converge, but that's out
of scope for this task.

## Compile-risk points for manual check

- **`TheatreCameraConsoleModule.h` / `FTheatreCameraConsoleModule::Get().OpenConsoleForCamera(FString)`
  don't exist yet in this working copy** (Task B is building them in parallel, per the brief). Both
  call sites and both Build.cs edits will not compile/resolve until that module lands with exactly
  that header name, class name, and a `static FTheatreCameraConsoleModule& Get()` +
  `void OpenConsoleForCamera(const FString&)` signature. This is the single biggest risk in this
  change and is entirely outside my control.
- **New module-graph edge, possible cycle.** `TheatreEditor` already depends on `TheatreTimeline`
  (`TheatreEditor.Build.cs`, confirmed). This change makes both `TheatreEditor` and `TheatreTimeline`
  depend on `TheatreCameraConsole`. That is safe ONLY if `TheatreCameraConsole` does not itself
  depend on `TheatreEditor` or `TheatreTimeline` — I have no visibility into Task B's Build.cs.
  **Must be checked once Task B lands** (a `TheatreCameraConsole → TheatreTimeline` or
  `→ TheatreEditor` edge would be a hard circular-dependency UBT error, not a warning).
- **Module registration in `Theatre.uplugin`.** I did not check whether Task B is expected to add a
  `TheatreCameraConsole` entry to the plugin's module list — if it isn't registered there, UBT will
  still resolve the Build.cs dependency (it's a source dependency, not a plugin-module load
  dependency) but the module won't load at runtime and `Get()` will likely check/fatal on an
  unregistered module. Not mine to fix, flagging as a cross-task seam.
- **`.OnClicked(this, &Class::Method, Arg)` binding on `STheatreVmStageTreeRow`.** Verified this
  pattern is legal here: `SWidget` publicly inherits `TSharedFromThis<SWidget>` (confirmed by
  reading `SWidget.h`'s base-class list historically used elsewhere in this codebase for the same
  binding style on `STimelineOutliner`, which is also an `SWidget`-derived type), so `CreateSP`-style
  binding via `this` works on any Slate widget subclass, including this row. Not independently
  re-verified against this engine checkout's exact `SWidget.h` — low risk, same pattern already
  ships elsewhere in this file (`BuildVisibilityWidget`'s `OnClicked_Lambda` capturing `this`
  implicitly via `[this, ...]` in the `ColorAndOpacity_Lambda` at line ~585 confirms `this` is a
  valid capture/bind target in this exact class).
- **`STheatreIconButton::FArguments::ToolTipText(...)`.** `STheatreIconButton`'s own
  `SLATE_BEGIN_ARGS` block does not declare a `ToolTipText`/`ToolTip` argument itself. I verified
  this resolves via the generic `SLATE_BEGIN_ARGS` macro (`Engine/Source/Runtime/SlateCore/Public/Widgets/DeclarativeSyntaxSupport.h`)
  — every widget's `FArguments` derives from `TSlateBaseNamedArgs<WidgetType>`, which supplies
  `.ToolTipText(...)` for free. Read the header directly to confirm rather than assuming — this one
  I did verify, not just flag.
- **`Snapshot->Path` captured by value at construction (Site 1).** Same staleness caveat the row's
  own class-comment already documents for the Icon/IconColor/IsCategoryFolder eager reads: if a
  camera prim is renamed/moved after this row materializes, the bound `OnClicked` arg still holds
  the path from construction time. Per the row's own reasoning (`bIsCamera`/`TypeName` is immutable
  per node ID under ADR-04 — a schema change is an honest remove+add under a fresh ID), the row
  itself is torn down and rebuilt on any change that would flip `bIsCamera`, so this is only at risk
  from a plain rename/move that doesn't change the prim's type — in which case the button opens the
  console for the OLD path string. Not fixed here (would require widening to a live
  `TAttribute<FString>`/lambda re-read, out of scope for a straight port of the existing pattern);
  flagging as a known behavior gap, consistent with how the row already documents its other eager
  reads.
- **Timeline site's `Prim` capture** has the identical staleness property and is pre-existing
  behavior (the neighboring `MakeCameraActive(Prim)` binding already captures the same way) — no
  new risk introduced there, just inherited.

No build, launch, or compile was attempted, per the standing constraint.
