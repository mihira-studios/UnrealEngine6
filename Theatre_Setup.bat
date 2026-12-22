@echo off
REM ============================================================================
REM Theatre_Setup.bat — studio-owned setup steps for the Theatre engine fork.
REM
REM WHY THIS FILE EXISTS
REM   These steps used to live inline in Setup.bat. Setup.bat is an EPIC-OWNED
REM   file: every merge from upstream can conflict on it or silently take Epic's
REM   side, and when that happens the studio block disappears with no build
REM   error — branding just stops applying and nobody notices. That has already
REM   happened at least once in this fork.
REM
REM   So the logic lives here, in a filename Epic ships nothing by, and Setup.bat
REM   retains a single guarded line:
REM
REM       if exist "%~dp0Theatre_Setup.bat" call "%~dp0Theatre_Setup.bat" %*
REM
REM   If a resync eats that line, you lose one line — not sixty — and this file
REM   is still here to run by hand.
REM
REM RUNNING IT
REM   Standalone:      .\Theatre_Setup.bat
REM   Via Setup.bat:   automatic, after GitDependencies and the redists.
REM   Both are supported; it is idempotent.
REM
REM EXIT CODES
REM   0 = all steps succeeded. Non-zero = a step failed and the reason is logged.
REM   Setup.bat checks this, so a failure here fails the whole setup rather than
REM   being swallowed.
REM ============================================================================

setlocal EnableExtensions

REM --- Resolve important paths (this script lives at the engine fork root) ---
set "UE_ROOT=%~dp0"
REM Trim trailing backslash if present
if "%UE_ROOT:~-1%"=="\" set "UE_ROOT=%UE_ROOT:~0,-1%"

REM --- Prefer pwsh (PS7) if available; else fall back to Windows PowerShell ---
where /q pwsh
if %errorlevel%==0 (
  set "PS_EXEC=pwsh -NoLogo -NoProfile -ExecutionPolicy Bypass"
) else (
  set "PS_EXEC=powershell -NoLogo -NoProfile -ExecutionPolicy Bypass"
)

REM ============================================================================
REM STEP 1 — Studio branding (External/TheatreBranding submodule)
REM ============================================================================

set "BRANDING_DIR=%UE_ROOT%\External\TheatreBranding"
set "APPLY_SCRIPT=%BRANDING_DIR%\tools\apply_branding.ps1"

if not exist "%APPLY_SCRIPT%" (
  echo [Branding] ERROR: Script not found: "%APPLY_SCRIPT%"
  echo [Branding]        The TheatreBranding submodule is probably not checked out.
  echo [Branding]        Run: git submodule update --init --recursive
  goto :error
)

echo [Branding] Applying studio branding from "%BRANDING_DIR%" to "%UE_ROOT%"...
REM NOTE: -Version is a DEAD PARAMETER. apply_branding.ps1 declares $Version and
REM never reads it, and the value below says UE5.6 while this fork is 5.8. Carried
REM verbatim from the original Setup.bat block so this fork is behaviour-identical;
REM delete the argument and the param together when someone touches that script.
%PS_EXEC% -File "%APPLY_SCRIPT%" ^
  -EngineRoot "%UE_ROOT%" ^
  -BrandingRoot "%BRANDING_DIR%" ^
  -Version "UE5.6"

if errorlevel 1 (
  echo [Branding] ERROR: Branding apply script failed.
  goto :error
)

echo [Branding] Done.

REM ============================================================================
REM STEP 2 — Locomotion payload (version-pinned, from the studio share)
REM
REM The GAS-derived locomotion content: UEFN_Mannequin meshes, animation
REM sequences, the forked locomotion ABP and its chooser tables. Kept OUT of the
REM engine fork's git history per ADR 32 A1.1(ii).
REM
REM NOT A SUBMODULE. Measured 2026-09-08 on the real artefact, the payload is
REM 4486 MB / 4.381 GiB logical across 3055 files — earlier "172 MB" and
REM "2902 MB" figures were both wrong (du under-reports against the compressing
REM NAS), and the plain-submodule + Git-LFS design they justified would have put
REM 4.5 GB of opaque binaries into every clone of this fork, forever. So the
REM payload lives in immutable version directories on
REM \\nas01\devs\deployments\TheatreLocomotion, and git carries only
REM Theatre_Tools\{apply_locomotion.ps1, locomotion.version}. The .uplugin
REM travels with the payload and is parse-checked after the mirror, because a
REM descriptor UE cannot read means the plugin never mounts — silently.
REM Nothing binary enters git.
REM
REM Runs on EVERY setup, not once: /MIR makes a no-op cost seconds, and the
REM deployed .locomotion-version stamp is what makes a stale payload detectable
REM instead of silent.
REM
REM THE COPY TARGET MUST BE GITIGNORED. Engine/Plugins/TheatreLocomotion/ is
REM written by this step, so without a .gitignore entry every dev carries the
REM whole 4.5 GB as untracked files in the ENGINE fork's git status, and someone
REM eventually commits it — the exact outcome this arrangement exists to prevent.
REM ============================================================================

set "LOCOMOTION_SCRIPT=%UE_ROOT%\Theatre_Tools\apply_locomotion.ps1"

if not exist "%LOCOMOTION_SCRIPT%" (
  echo [Locomotion] ERROR: Script not found: "%LOCOMOTION_SCRIPT%"
  echo [Locomotion]        This is part of the fork, not a submodule — an incomplete
  echo [Locomotion]        checkout is the likely cause. Verify Theatre_Tools\ exists.
  goto :error
)

echo [Locomotion] Deploying the pinned locomotion payload into "%UE_ROOT%"...
%PS_EXEC% -File "%LOCOMOTION_SCRIPT%" ^
  -EngineRoot "%UE_ROOT%"

if errorlevel 1 (
  echo [Locomotion] ERROR: Locomotion apply script failed.
  goto :error
)

echo [Locomotion] Done.

REM ============================================================================
REM STEP 3 — Python dependencies into the Theatre plugin's bundled site-packages
REM ============================================================================

set "PLUGIN_ROOT=%UE_ROOT%\Engine\Plugins\Theatre"
set "PLUGIN_PY_SITE=%PLUGIN_ROOT%\Content\Python\Lib\site-packages"
REM UE 5.9 moved the bundled Python under a version folder (Python3\3.13\Win64);
REM 5.8 and earlier had Python3\Win64. Take the old layout if present, else the
REM newest versioned one, so this file survives the next Python bump too.
set "UE_PYTHON_EXE=%UE_ROOT%\Engine\Binaries\ThirdParty\Python3\Win64\python.exe"
if not exist "%UE_PYTHON_EXE%" (
  for /f "delims=" %%D in ('dir /b /ad /on "%UE_ROOT%\Engine\Binaries\ThirdParty\Python3" 2^>nul') do (
    if exist "%UE_ROOT%\Engine\Binaries\ThirdParty\Python3\%%D\Win64\python.exe" set "UE_PYTHON_EXE=%UE_ROOT%\Engine\Binaries\ThirdParty\Python3\%%D\Win64\python.exe"
  )
)

if not exist "%UE_PYTHON_EXE%" (
  echo [Python] ERROR: UE Python not found: "%UE_PYTHON_EXE%"
  echo [Python]        GitDependencies has probably not run yet - run Setup.bat first.
  goto :error
)

if not exist "%PLUGIN_PY_SITE%" (
	echo [Python] Creating Python site-packages directory: "%PLUGIN_PY_SITE%"
	mkdir "%PLUGIN_PY_SITE%"
)

echo [Python] Installing pandas + requests into "%PLUGIN_PY_SITE%"
"%UE_PYTHON_EXE%" -m pip install --upgrade --target "%PLUGIN_PY_SITE%" pandas requests anthropic mcp fastapi uvicorn[standard] httpx pydantic python-dotenv pytest pytest-asyncio respx

if errorlevel 1 (
	echo [Python] ERROR: Failed to install pandas/requests for Theatre.
	goto :error
)

echo [Python] Python packages installed successfully

REM ============================================================================
echo [Theatre_Setup] All studio setup steps completed.
endlocal
exit /b 0

:error
echo [Theatre_Setup] FAILED. See the error above.
endlocal
exit /b 1
