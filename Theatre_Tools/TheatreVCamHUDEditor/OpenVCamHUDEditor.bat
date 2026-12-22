@echo off
rem Opens the full Unreal Editor on the Theatre VCam asset-editing project.
rem   OpenVCamHUDEditor.bat          -> editor, Content Browser shows Plugins > Theatre Content
rem   OpenVCamHUDEditor.bat hud      -> also opens MvlVCamHUD in the widget editor
rem   OpenVCamHUDEditor.bat actor    -> also opens MvlVCamActor
rem   OpenVCamHUDEditor.bat modifier -> also opens MvlTakeRecorderModifier
rem Close Theatre.exe first if you plan to save: both load the same plugin content.

setlocal
set "HERE=%~dp0"
set "EDITOR=%HERE%..\..\Engine\Binaries\Win64\UnrealEditor.exe"
set "PROJECT=%HERE%TheatreVCamHUDEditor.uproject"

if not exist "%EDITOR%" (
	echo UnrealEditor.exe not found at "%EDITOR%". Build the UnrealEditor target first.
	exit /b 1
)

set "ASSET="
if /i "%~1"=="hud"      set "ASSET=/Theatre/MvlVCamHUD"
if /i "%~1"=="actor"    set "ASSET=/Theatre/MvlVCamActor"
if /i "%~1"=="modifier" set "ASSET=/Theatre/Modifiers/MvlTakeRecorderModifier/MvlTakeRecorderModifier"

if defined ASSET (
	start "" "%EDITOR%" "%PROJECT%" -ExecCmds="py unreal.get_editor_subsystem(unreal.AssetEditorSubsystem).open_editor_for_assets([unreal.load_asset('%ASSET%')])"
) else (
	start "" "%EDITOR%" "%PROJECT%"
)
endlocal
