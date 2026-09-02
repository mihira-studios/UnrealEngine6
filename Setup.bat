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

setlocal EnableExtensions

REM --- Resolve important paths (Setup.bat lives at UE root) ---
set "UE_ROOT=%~dp0"
REM Trim trailing backslash if present
if "%UE_ROOT:~-1%"=="\" set "UE_ROOT=%UE_ROOT:~0,-1%"

REM Path to the branding repo (as submodule) and script
set "BRANDING_DIR=%UE_ROOT%\External\TheatreBranding"
set "APPLY_SCRIPT=%BRANDING_DIR%\tools\apply_branding.ps1"

if not exist "%APPLY_SCRIPT%" (
  echo [Branding] ERROR: Script not found: "%APPLY_SCRIPT%"
  exit /b 1
)

REM --- Prefer pwsh (PS7) if available; else fall back to Windows PowerShell ---
where /q pwsh
if %errorlevel%==0 (
  set "PS_EXEC=pwsh -NoLogo -NoProfile -ExecutionPolicy Bypass"
) else (
  set "PS_EXEC=powershell -NoLogo -NoProfile -ExecutionPolicy Bypass"
)

REM --- Run the script ---
echo [Branding] Applying studio branding from "%BRANDING_DIR%" to "%UE_ROOT%"...
%PS_EXEC% -File "%APPLY_SCRIPT%" ^
  -EngineRoot "%UE_ROOT%" ^
  -BrandingRoot "%BRANDING_DIR%" ^
  -Version "UE5.6"

if errorlevel 1 (
  echo [Branding] ERROR: Branding apply script failed.
  goto :error
)

echo [Branding] Done.

REM --- Install Python dependencies: pandas, numpy, requests ---
set "PLUGIN_ROOT=%UE_ROOT%\Engine\Plugins\Theatre"
set "PLUGIN_PY_SITE=%PLUGIN_ROOT%\Content\Python\Lib\site-packages"
set "UE_PYTHON_EXE=%UE_ROOT%\Engine\Binaries\ThirdParty\Python3\Win64\python.exe"

if not exist "%PLUGIN_PY_SITE%" (
	echo [Python] Creating Python site-packages directory: "%PLUGIN_PY_SITE%"
	mkdir "%PLUGIN_PY_SITE%"
)

echo [Python] Installing pandas + requests into "%PLUGIN_PY_SITE%"
"%UE_PYTHON_EXE%" -m pip install --upgrade --target "%PLUGIN_PY_SITE%" pandas requests anthropic mcp fastapi uvicorn[standard] httpx pydantic python-dotenv pytest pytest-asyncio respx

if errorlevel 1 (
	echo [Python] error: Failed to install pandas/requests for Theatre.
	goto :error
)

echo [Python] Python packages installed successfully
endlocal

rem Done!
goto :end

rem Error happened. Wait for a keypress before quitting.
:error
pause

:end
popd
