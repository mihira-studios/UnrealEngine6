@echo off
setlocal
pushd "%~dp0"

rem Figure out if we should append the -prompt argument
set PROMPT_ARGUMENT=
for %%P in (%*) do if /I "%%P" == "--prompt" goto no_prompt_argument
for %%P in (%*) do if /I "%%P" == "--force" goto no_prompt_argument
set PROMPT_ARGUMENT=--prompt
:no_prompt_argument

rem Sync the dependencies...
.\Engine\Binaries\DotNET\GitDependencies\win-x64\GitDependencies.exe %PROMPT_ARGUMENT% %*
if %ERRORLEVEL% NEQ 0 goto error

rem Setup the git hooks...
if not exist .git\hooks goto no_git_hooks_directory
echo Registering git hooks...
echo #!/bin/sh >.git\hooks\post-checkout
echo Engine/Binaries/DotNET/GitDependencies/win-x64/GitDependencies.exe %* >>.git\hooks\post-checkout
echo #!/bin/sh >.git\hooks\post-merge
echo Engine/Binaries/DotNET/GitDependencies/win-x64/GitDependencies.exe %* >>.git\hooks\post-merge
:no_git_hooks_directory

rem Installing VC++ Redistributable for Engine...
echo Installing VC++ Redistributable for Engine...
start /wait Engine\Extras\Redist\en-us\vc_redist.x64.exe /quiet /norestart

rem Installing Game Input Redistributable for Engine...
echo Installing Game Input Redistributable for Engine...
start /wait Engine\Extras\Redist\en-us\GameInputRedist.msi /quiet /norestart

rem Register the engine installation...
if not exist .\Engine\Binaries\Win64\UnrealVersionSelector-Win64-Shipping.exe goto :no_unreal_version_selector
.\Engine\Binaries\Win64\UnrealVersionSelector-Win64-Shipping.exe /register
:no_unreal_version_selector

rem ---------------------------------------------------------------------------
rem STUDIO HOOK - keep this to ONE line.
rem
rem Everything studio-specific (TheatreBranding apply, the proxy-animation
rem payload fetch, Theatre's Python deps) lives in Theatre_Setup.bat, NOT here.
rem This file is Epic-owned: an upstream merge can conflict on it or silently
rem take Epic's side, and when that happens any studio logic living here
rem disappears with no build error. That has already happened once in this fork.
rem
rem Losing this single line costs one line and is obvious. Losing sixty lines of
rem inlined setup is not. If it does go missing, Theatre_Setup.bat still runs
rem standalone - just execute it directly.
rem ---------------------------------------------------------------------------
if exist "%~dp0Theatre_Setup.bat" call "%~dp0Theatre_Setup.bat" %*
if %ERRORLEVEL% NEQ 0 goto error

rem Done!
goto :end

rem Error happened. Wait for a keypress before quitting.
:error
pause

:end
popd
