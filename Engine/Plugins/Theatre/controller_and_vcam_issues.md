# Theatre — Controller-Driven Cameras & VCam: Issues, Findings, Fixes

_Recorded 2026-07-17. Context: standalone `Theatre.exe` (UE 5.8) — a `Program`/editor-type target with its own Slate shell (`TheatreEditorLauncher`), stock `GEditor` (`UUnrealEdEngine`), `EWorldType::Editor`, no PlayerController, custom `TheatreViewportClient`, selection via launcher-side `TheatreSelectionBridge`. Branches in play: `Theatre-3.1.0` (baseline) and `Theatre-3.1.0-OutlinerMVVM` (current HEAD)._

Status legend: **VERIFIED** (confirmed from source/tooling) · **IDENTIFIED** (fix known, not yet applied) · **APPLIED** (change made, not yet built/tested) · **UNVERIFIED** (needs a live launch).

---

## Issue 1 — Game controllers no longer drive / animate cameras

### Symptom
In the older editor-hosted **Theatre-2.0.0** (UE 5.7.4), a gamepad drove a selected cine camera live and recorded the motion as a take. In the standalone Theatre (3.x / 5.8) the sticks do nothing — **both** live-drive and record are dead.

### What it is NOT (corrected mid-investigation)
- **Not a regression** in the "worked in this build, then broke" sense.
- **Not an unported feature.** An initial claim that the input subsystem was "absent / never ported to 3.1.0" was **WRONG** — it came from a buggy `git ls-tree` glob returning a false negative. Reliable checks (`git ls-files`, `git log`, `git cat-file -e`) confirm the code is **present, tracked, and committed on both branches**, added by commit `d51ec62 "Unreal 5.8 Integration"`, and already partially adapted for the 3.x viewport bus (the pilot-lock call was swapped from `GCurrentLevelEditingViewportClient->SetActorLock` to `ITheatreViewportService::SetPilotActor`).
  - _Lesson: verify presence with `ls-files`/`cat-file -e`, not `ls-tree` with wildcard pathspecs._

### The feature's mechanism (VERIFIED)
`UTheatreInputSubsystem` (a `UEditorSubsystem`) in `Engine/Plugins/Theatre/Source/Theatre/{Private,Public}/Input/TheatreInputSubsystem.{cpp,h}`:
- Registers an `IInputProcessor` (`FTheatreInputListener`) with `FSlateApplication` — `TheatreInputSubsystem.cpp:533` `RegisterInputPreProcessor(InputListener)`. This is a **host-agnostic** input path (no PlayerController / game world required).
- On camera selection, spawns a per-actor input handler (`FCameraInputHandler_LayoutB/C`) that drives the selected `ACineCameraActor` transform from `HandleAnalogInputEvent` (gamepad analog sticks).
- Record is Theatre's own `UTheatreCameraTake`, triggered by the gamepad **A-button** in `FCameraInputHandlerBase::HandleKeyDownEvent` (~`cpp:214-251`); an `FCameraCaptureWorker` samples the driven transform per frame and serializes to USD on stop. **No engine `TakeRecorder`, no PlayerController.**

### Root cause (VERIFIED from source)
`UTheatreInputSubsystem::Initialize()` binds camera-handler spawning to the **Level Editor's** selection bus:

```cpp
// TheatreInputSubsystem.cpp:536-538
if (FLevelEditorModule* LevelEditor = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor"))
    LevelEditor->OnActorSelectionChanged().AddUObject(this, &UTheatreInputSubsystem::OnActorSelectionChanged);
```

The `Theatre` module depends on `LevelEditor`, so the module pointer is non-null and the bind **succeeds silently** — but the standalone shell **never boots the Level Editor UI**, so `OnActorSelectionChanged()` **never broadcasts**. Therefore the per-camera input handler is never created, the listener fans analog events into an empty processor array, and the camera doesn't move. (The listener's own global hotkeys — `C` pilot toggle, `[`/`]` cycle — are wired but only matter once selection works.)

### Kill-shot resolved (VERIFIED): gamepad input DOES reach Slate in the shell
The shell's tick loop is stock `GEngineLoop.Tick()` (`TheatreEditorRun.cpp:616-618`). `FEngineLoop::Tick()` polls devices via `FSlateApplication::PollGameDeviceState()` (`LaunchEngineLoop.cpp:~5847`), gated only on `FSlateApplication::IsInitialized() && !bIdleMode` — both satisfied by the shell. Gamepad analog events are dispatched to registered `IInputProcessor` pre-processors before widget-focus routing. **No device-polling shim is needed** — the port is lift-and-rewire.

### Fix (IDENTIFIED — not yet applied)
Rebind selection from the Level Editor bus to the engine-level selection the shell already populates:
- In `Initialize()`, replace the `FLevelEditorModule::OnActorSelectionChanged` bind with `USelection::SelectionChangedEvent.AddUObject(...)` on `GEditor->GetSelectedActors()` (the bus `TheatreSelectionBridge` drives).
- Add a thin adapter: `USelection::SelectionChangedEvent` broadcasts a `UObject*`; read `GEditor->GetSelectedActors()` into a `TArray<UObject*>` and call the existing `OnActorSelectionChanged(...)` (which already filters for a single selected `ACineCameraActor`). All downstream logic (layout choice, prim-path capture, USD-resync restore) is unchanged and host-agnostic.
- Matching unbind in `Deinitialize()` (`cpp:544-546`).
- **Blast radius: 1–2 files** (`TheatreInputSubsystem.{cpp,h}`). Two-way door. No USD-module or build-config edits; does **not** touch the `SUPPRESS_PER_MODULE_INLINE_FILE` modules.

Rejected alternatives: exposing a delegate from the launcher-side `TheatreSelectionBridge` (would couple the plugin to a launcher type — violates the no-launcher-link-in-plugin rule); adding a selection signal to `ITheatreViewportService` (heavier than a signal `USelection` already provides).

### Still UNVERIFIED (require a live launch)
1. **Subsystem auto-instantiation** in this shell. `UEditorSubsystem`s are created by `GEditor`'s subsystem collection; favorable by engine mechanics but unobserved here. Make-or-break — verify first. Contingency if it doesn't auto-create: force once from the launcher after module load (`GEditor->GetEditorSubsystem<UTheatreInputSubsystem>()`), ~1 line.
2. **Record prerequisites**: the A-button path needs `UTheatreTimeline::GetCurrentShot()` to return a current shot, and the `FCameraCaptureWorker` tick must fire in the shell.

### Minor risk
`PollGameDeviceState` is skipped under `bIdleMode` (unfocused/idle-throttled window). Normally fine (a director keeps the viewport focused); if a dead pad on a background window is reported, disable idle throttling while a controller is active.

### Open decisions
- **Branch target** for the fix: `Theatre-3.1.0` vs `Theatre-3.1.0-OutlinerMVVM` (both have the file; identical).
- **The dead `FLevelEditorModule` bind**: remove outright vs keep as a harmless no-op for editor-hosted parity. _Recommendation: remove/guard it._

---

## Issue 2 — Does Theatre support VCam out of the box?

Answer: **partially** — VCam *recording* is wired in; the *phone/iPad companion* workflow was not, until the change below.

### Findings (VERIFIED)
- **Plugins compiled in:** `VirtualCamera` + `VirtualCameraCore` are in `TheatreEditor.Target.cs` `EnablePlugins`; `VirtualCameraCore` is in `Theatre.uplugin`. (Enabling `VirtualCamera` also pulls `VCamExtensions`, `CineCameraRigs`, `MultiUserTakes`, `CineCameraSceneCapture`.)
- **Bespoke Theatre VCam recording integration exists** on 3.1.0:
  - `UVCamTheatreBridgeFunctionLibrary` (`Source/Theatre/{Private,Public}/Systems/VCamTheatreBridgeFunctionLibrary.{cpp,h}`) — its own comment: _"re-directing the VCam Record flow into Theatre Camera Takes."_ Exposes `BeginRecordingToCurrentShot(SourceCameraActor, CameraPrimPath, ...)`, `TickRecording()`, `StopRecording()`, `IsRecording()`, meant to be called from the VCam Blueprint UI.
  - `UTheatreVCamTake` take type.
  - **Camera-source-agnostic:** `BeginRecordingToCurrentShot` samples *any* `SourceCameraActor`'s transforms — so this is the general "record a driven camera" path and is very likely the **same record path the controller feature (Issue 1) reuses.**
- **Companion-app path was NOT out of the box:** the iPad/phone-drives-the-camera workflow needs `RemoteSession` (device connection + touch/transport) and `LiveLink` (ARKit tracking). Both were `EnabledByDefault: false`, not in Theatre's `EnablePlugins`, and not module deps of any Theatre module.

### Change (APPLIED — not yet built/tested)
Added `RemoteSession` and `LiveLink` as Theatre requirements, enabled by default (Theatre-scoped; did **not** flip Epic's engine-wide `EnabledByDefault` flags):
- `Engine/Plugins/Theatre/Theatre.uplugin` → both added to `Plugins[]` with `"Enabled": true`.
- `Engine/Source/Programs/TheatreEditor/Source/TheatreEditor.Target.cs` → both added to `EnablePlugins` (required because they are `EnabledByDefault=false` engine plugins; the program's explicit allowlist must name them or they fail to load at PreInit).
- **Landed on branch `Theatre-3.1.0-OutlinerMVVM`.** May belong on the `Theatre-3.1.0` baseline instead — TBD.

### Caveats
- **Enabling ≠ functional.** This makes the plugins present/loaded; it does **not** prove the phone-VCam workflow runs in the standalone editor-world shell (no PlayerController, `EWorldType::Editor`). Needs a live test: launch, connect a device, drive a camera, record via the bridge.
- `RemoteSession` is an **Experimental** plugin (API not stable across engine versions).
- Adds real module trees (LiveLink, RemoteSession) to `Theatre.exe` — **watch the first boot after rebuild** for PreInit plugin-load failures or a bb3-load regression.

### Next steps
1. Regenerate project files + rebuild.
2. Boot-test (clean bb3 load = go/no-go).
3. Live-test the VCam device workflow to convert "enabled" → "works."

---

## Cross-cutting notes
- Issues 1 and 2 share the record path (`UTheatreCameraTake` via the VCam bridge, camera-source-agnostic) — fixing controller drive (Issue 1) should make controller *recording* work through the same mechanism VCam uses.
- Neither fix intersects the USD/Outliner heap-corruption issue (the `SUPPRESS_PER_MODULE_INLINE_FILE` modules) — see the separate crash record.
- As of this writing: **Issue 1 fix is not applied** (awaiting branch decision + go-ahead); **Issue 2 plugin change is applied but not built/tested.**
