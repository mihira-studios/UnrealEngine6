# Task A — run state

Status: DONE (edits made, NOT compiled — build/launch explicitly out of scope per task constraint).

## Files changed

1. **NEW** `Source/Theatre/Public/Input/ITheatreCameraHandlerFactory.h`
   Modular-feature broker interface, mirroring `ITheatreViewportService.h`'s exact idiom
   (`GetFeatureName()` / `IModularFeatures` register-lookup / inline free-function getter).
   `ITheatreCameraHandlerFactory::CreateRootCameraContext(AActor*) -> TSharedPtr<IInputProcessor>`,
   plus `GetTheatreCameraHandlerFactory()`.

2. `Source/Theatre/Public/Input/TheatreInputSubsystem.h`
   - Deleted `void SwitchLayout();` declaration.
   - Retyped `SelectionInputProcessor` from `TSharedPtr<ITheatreSelectedActorInputHandler>` to
     `TSharedPtr<IInputProcessor>` (verified via grep: every use in the .cpp is only
     assignment/Register/Unregister — nothing calls `SetActor()` or any
     `ITheatreSelectedActorInputHandler`-specific member on it).
   - `FTheatreInputListener`, `ITheatreSelectedActorInputHandler` untouched.

3. `Source/Theatre/Private/Input/TheatreInputSubsystem.cpp`
   - Deleted `static TAutoConsoleVariable<int32> CVarCameraLayout` (+ its comment).
   - Deleted `FCameraInputHandlerBase`, `FCameraInputHandler_LayoutB`, `FCameraInputHandler_LayoutC`
     in full (ctor/dtor/Tick/Handle*Event/private state — all of it).
   - Deleted `UTheatreInputSubsystem::SwitchLayout()` definition.
   - Rewrote the handler-construction branch of `OnActorSelectionChanged` to go through
     `GetTheatreCameraHandlerFactory()->CreateRootCameraContext()`, degrading to
     `SelectionInputProcessor = nullptr` (no register call) when the factory/module isn't
     loaded. Diagnostic log line changed from reporting "layout" to reporting
     "factory available=0/1" since the layout concept no longer exists.
   - Added `#include "Input/ITheatreCameraHandlerFactory.h"`.
   - Removed now-dead includes that only the deleted classes used: `CineCameraComponent.h`,
     `Camera/CameraComponent.h`, `Widgets/SViewportStatusMessage.h`, `Widgets/STheatreToast.h`,
     `Systems/TheatreTimeline.h`, `TimelineObjects/TheatreCameraTake.h`,
     `TimelineObjects/TheatreShots.h`. Confirmed via grep across the full file (post-edit) that
     none of their symbols (`UCineCameraComponent`, `UCameraComponent`, `SViewportStatusMessage`,
     `STheatreToast`, `UTheatreTimeline`, `UTheatreShots`, `UTheatreCameraTake`) are referenced
     anywhere else in the file. This wasn't explicitly requested in the task brief but is
     zero-risk (dead includes, .cpp-local, no other TU depends on them) and standard hygiene —
     flagging it here rather than silently doing it.
   - Everything else (`OnEditorSelectionChanged`, `OnUsdPrimChanged`, `EnsureBoundToStage`,
     `CycleCamera`, `CyclePilotCamera`, `ToggleCameraPilot`, `FTheatreInputListener`'s full body
     including the `C`/`[`/`]` global hotkeys) left byte-for-byte unchanged.

## Compile-risk points for manual check

- **`Factory != nullptr` in the UE_CLOG diagnostic line (line ~200 of the .cpp).** I initially
  wrote this with `Factory` declared inside the `if (ITheatreCameraHandlerFactory* Factory = ...)`
  condition, which put it out of scope at the log line — caught and fixed by hoisting the
  declaration above the `if`. Worth a second look since it's the one spot I got wrong on the
  first pass.
- **`CreateRootCameraContext` return type vs. `SelectionInputProcessor`'s new declared type.**
  Both are `TSharedPtr<IInputProcessor>` now, so the assignment at line ~186 needs no cast. If
  `TheatreCameraConsole`'s actual implementation (Task B/C/D/E, not seen by me) returns something
  incompatible, this is the seam that breaks.
- **Module load order / registration timing.** `GetTheatreCameraHandlerFactory()` returns
  nullptr whenever `TheatreCameraConsole` hasn't registered the feature yet (module not loaded,
  or loaded but hasn't run its `StartupModule` registration). I did not verify
  `TheatreCameraConsole`'s module type/load phase — if it's not `PostEngineInit` or later relative
  to `Theatre`, the "not loaded" branch may fire on every selection even when the module is
  present. Not my module to check, but flagging the dependency.
- **Removed includes.** Confirmed via grep (not compiled) that `CineCameraComponent.h`,
  `Camera/CameraComponent.h`, `SViewportStatusMessage.h`, `STheatreToast.h`,
  `Systems/TheatreTimeline.h`, `TimelineObjects/TheatreCameraTake.h`,
  `TimelineObjects/TheatreShots.h` are unused post-edit. Grep can miss macro-expanded or
  preprocessor-conditional usage — worth a compiler pass to be sure.
- **`ITheatreCameraHandlerFactory.h` include set.** I included `CoreMinimal.h` even though
  `ITheatreViewportService.h` (the pattern I mirrored) does not — that file relies on transitive
  includes from elsewhere in the module. Since `IModularFeature.h`/`IModularFeatures.h`/
  `IInputProcessor.h` don't by themselves pull in `FName`/`TSharedPtr` guarantees on every UE
  version, I added `CoreMinimal.h` for safety; this is a deliberate deviation from the literal
  mirror, not an oversight.
- **No other module** in this plugin (grepped) still references `SwitchLayout`,
  `CVarCameraLayout`, or the three deleted `FCameraInputHandler_*` classes — only design docs
  (`.crew/design/*.md`) and `controller_and_vcam_issues.md` mention them, which are notes, not
  code.

No build, launch, or compile was attempted, per the standing constraint.
