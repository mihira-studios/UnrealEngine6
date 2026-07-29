---
name: Pixel Streaming Editor Architecture
description: Source-verified architecture of PixelStreamingEditor and PixelStreaming2Editor modules including stream types, signalling server, CVars, plugin layout, and PS1 vs PS2 differences
type: reference
---

# Pixel Streaming Editor Architecture (UE5 Source-Verified)

## Plugin Locations

### PixelStreaming (v1, legacy — still present in this repo)
- Plugin: `Engine/Plugins/Media/PixelStreaming/PixelStreaming.uplugin`
- Editor module: `Engine/Plugins/Media/PixelStreaming/Source/PixelStreamingEditor/`
- Key class: `FPixelStreamingEditorModule` (implements `IPixelStreamingEditorModule`)
- Public interface: `IPixelStreamingEditorModule.h`
- Signalling server utilities: `Engine/Plugins/Media/PixelStreaming/Source/PixelStreamingServers/Public/PixelStreamingServers.h`
- Module type in uplugin: `UncookedOnly`, LoadingPhase: `PreDefault`

### PixelStreaming2 (v2, current/preferred)
- Plugin: `Engine/Plugins/Media/PixelStreaming2/PixelStreaming2.uplugin`
- Editor module: `Engine/Plugins/Media/PixelStreaming2/Source/PixelStreaming2Editor/`
- Key class: `FPixelStreaming2EditorModule` (namespace `UE::EditorPixelStreaming2`)
- Public interface: `IPixelStreaming2EditorModule.h`
- Module type in uplugin: `Editor`, LoadingPhase: `PreDefault`

## Stream Types

Both plugins expose two modes via an enum:

### PixelStreaming v1: `UE::EditorPixelStreaming::EStreamTypes`
- `LevelEditorViewport = 0` — streams only the level editor 3D viewport
- `Editor = 1` — streams the entire editor UI (all Slate windows composited)

### PixelStreaming2: `EPixelStreaming2EditorStreamTypes` (UENUM, in PixelStreaming2SettingsEnums.h)
- `LevelEditorViewport = 0`
- `Editor = 1`

## Capture Architecture

### Full Editor mode (`Editor`)
- Uses `FPixelStreamingVideoInputBackBufferComposited` (v1) / `FVideoProducerBackBufferComposited` (v2)
- Hooks `FSlateApplication::GetRenderer()->OnBackBufferReadyToPresent()` for each SWindow
- Also hooks `FSlateApplication::OnPreTick()` to enumerate all visible windows
- Composites all top-level Slate windows into a single BGRA8 RDG texture via `FModifyAlphaSwizzleRgbaPS`
- Editor typically renders RGB10A2; the compositing pass converts to BGRA8 for WebRTC compatibility
- Modal windows handled via staging texture carry-forward hack (noted in source comments)
- Max composited texture clamped to 16384x16384

### Level Editor Viewport mode (`LevelEditorViewport`)
- Uses `FPixelStreamingVideoInputViewport` (v1) / `FVideoProducerLevelEditor` (v2)
- Gets `FLevelEditorModule::GetFirstActiveLevelViewport()` -> `FSceneViewport`
- Sets input routing to that window specifically

## Signalling Server

### Embedded C++ signalling server (default)
- Created via `UE::PixelStreamingServers::MakeSignallingServer()` (v1) or `UE::PixelStreaming2Servers::MakeSignallingServer()` (v2)
- Default ports: Streamer port 8888, Viewer (HTTP) port configurable
- Supports `--HttpPort`, `--StreamerPort` process args
- v2 also supports `--ServeHttps`, `--CertificatePath`, `--PrivateKeyPath` for HTTPS

### External signalling server
- Controlled via `PixelStreaming.Editor.UseRemoteSignallingServer` CVar (v1) or `CVarEditorUseRemoteSignallingServer` (v2)
- When true, embedded server is not started; streamer connects to user-supplied URL

### Server download
- `DownloadPixelStreamingServers()` / `DownloadPixelStreaming2Servers()` — downloads Pixel Streaming frontend/servers via `get_ps_servers` script
- Only downloads if not already present (controlled by bSkipIfPresent)

## Key CVars

### PixelStreaming v1 (Settings.cpp)
- `PixelStreaming.Editor.StartOnLaunch` (bool, default false) — also parseable as `-EditorPixelStreamingStartOnLaunch`
- `PixelStreaming.Editor.UseRemoteSignallingServer` (bool, default false) — also `-EditorPixelStreamingUseRemoteSignallingServer`
- `PixelStreaming.Editor.Source` (string, default "Editor") — also `-EditorPixelStreamingSource=`

### Command line args (both versions)
- `-EditorPixelStreamingRes=1920x1080` — resize editor window to specified resolution
- `-EditorPixelStreamingResX=1920` / `-EditorPixelStreamingResY=1080`
- `-PixelStreamingID=MyStreamerName` — override the default "Editor" streamer ID

### PixelStreaming2 additional CVars (UPixelStreaming2PluginSettings)
- `CVarEditorUseRemoteSignallingServer` (bool)
- `CVarAutoStreamPIE` (bool, default true) — auto-stream when PIE starts
- `CVarEditorStartOnLaunch` (bool, default false)
- `CVarEditorSource` (string, "Editor" or "LevelEditorViewport")

## Editor Behavior
- On streaming start: automatically disables `UEditorPerformanceSettings::bThrottleCPUWhenNotForeground`
- On streaming stop: restores the above setting
- Shows Slate notification if falling back to VP8 software encoding
- Resolution command from browser (`{type:"Command", Resolution.Width:..., Resolution.Height:...}`) triggers editor window resize in Editor mode or viewport resize in LevelEditorViewport mode

## PIE Auto-Streaming (PS2 only)
- `FPixelStreaming2EditorModule` binds `FEditorDelegates::PostPIEStarted` / `EndPIE`
- Creates a separate PIEStreamer (using `FVideoProducerPIEViewport`) distinct from the EditorStreamer
- Controlled by `CVarAutoStreamPIE`

## Toolbar Integration
- Registers under `LevelEditor.LevelEditorToolBar.User` menu extension
- Section name: "PixelStreaming"
- Menu entry: "Pixel Streaming" (combo button)
- Allows: switching between embedded/external signalling, starting/stopping signalling, choosing stream source (Editor vs LevelEditor), codec selection (H264, AV1, VP8, VP9)

## Codec Support
Both v1 and v2 support H264, AV1, VP8, VP9. Hardware encoders: NVENC (Win64/Linux), AMF (Win64), VideoToolbox (Mac).
Falls back to VP8 software if no hardware encoder available.

## Platform Constraints
- Win64, Linux, Mac only (PlatformAllowList in uplugin)
- Win64:arm64 explicitly denied in PixelStreaming2
- Server target excluded (`TargetDenyList: Server`)
