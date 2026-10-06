# Theatre VCam HUD editor

Content-only project for editing Theatre's VCam assets in the full Unreal Editor.
`Theatre.exe` has no asset editors, so the HUD and the VCam actor are edited here.
There is no game code and no content of its own. Everything you save lands in
`Engine/Plugins/Theatre/Content`, which is what `Theatre.exe` loads.

## Open it

```
Theatre_Tools\TheatreVCamHUDEditor\OpenVCamHUDEditor.bat            editor only
Theatre_Tools\TheatreVCamHUDEditor\OpenVCamHUDEditor.bat hud        + opens MvlVCamHUD
Theatre_Tools\TheatreVCamHUDEditor\OpenVCamHUDEditor.bat actor      + opens MvlVCamActor
Theatre_Tools\TheatreVCamHUDEditor\OpenVCamHUDEditor.bat modifier   + opens MvlTakeRecorderModifier
```

Close `Theatre.exe` before saving; both load the same plugin content. Relaunch
Theatre to pick up your changes.

## What to edit

All under **Plugins > Theatre Content** in the Content Browser.

| Asset | Edit it for |
|---|---|
| `MvlVCamHUD` | What the phone shows: layout, buttons, dials, ear menus |
| `Modifiers/MvlTakeRecorderModifier` | What the HUD's record button does. Calls `VCamTheatreBridgeFunctionLibrary` (`BeginRecordingToCurrentShot` / `StopRecording` / `IsRecording`) to record into the Theatre VCam take |
| `MvlVCamActor` | The VCam's modifier stack, its output provider (Pixel Streaming) and which HUD it shows |

`MvlVCamHUD` is a cut-down copy of Epic's `/VirtualCamera/VCamHUD`. Epic's widgets
under **Plugins > VirtualCamera Content > WidgetLibrary** are the building blocks
to reuse. Don't edit Epic's originals; copy them into Theatre content first.

## Known gaps

- The right-hand ear menus are blank. The HUD's custom `Mvl_MH_EarMenu_Right` /
  `Mvl_MBWS_EarMenu_Right` widgets were never recovered. Rebuild them, or point
  the HUD back at Epic's `MH_EarMenu_Right` / `MBWS_EarMenu_Right`.
- On startup Theatre's Python bridge logs `THEATRE_PY_API environment variable is
  not set`. That's harmless here: asset editing doesn't use it.
