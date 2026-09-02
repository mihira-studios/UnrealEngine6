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
REM STEP 2 — Proxy animation payload (External/TheatreProxyAnim submodule)
REM
REM Not wired yet: the submodule does not exist. When it lands (ADR 32 A1.1, the
REM 2.7 GB UEFN_Mannequin subset kept OUT of the engine fork's git history), it
REM mirrors STEP 1 exactly:
REM
REM   set "PROXYANIM_DIR=%UE_ROOT%\External\TheatreProxyAnim"
REM   set "PROXYANIM_SCRIPT=%PROXYANIM_DIR%\tools\apply_proxy_anim.ps1"
REM   ... same not-found guard, same %PS_EXEC% invocation, same errorlevel check.
REM
REM The copy target (Engine/Plugins/TheatreProxyAnimation/Content/) must be
REM gitignored, or every dev ends up with 2.7 GB of untracked files in git status
REM and someone eventually commits it — the exact outcome the submodule avoids.
REM ============================================================================

REM ============================================================================
REM STEP 3 — Python dependencies into the Theatre plugin's bundled site-packages
REM ============================================================================

set "PLUGIN_ROOT=%UE_ROOT%\Engine\Plugins\Theatre"
set "PLUGIN_PY_SITE=%PLUGIN_ROOT%\Content\Python\Lib\site-packages"
set "UE_PYTHON_EXE=%UE_ROOT%\Engine\Binaries\ThirdParty\Python3\Win64\python.exe"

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
