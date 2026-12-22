param([Parameter(Mandatory=$true)][string]$Plan, [string]$Scope = 'sc_02', [string]$EnvFile = '')
# Unattended Theatre editor run driven by agent_driver.py (main agent; lead authorised 2026-10-25).
$sp = 'C:\dev\UnrealEngine6\UnrealEngine6\Engine\Plugins\Theatre\.crew\scripts\unattended'
$env:MVL_CONTAINER = 'master'; $env:MVL_PROJECT = 'cor'; $env:MVL_SCOPE = $Scope; $env:MVL_STEP = 'lay'; $env:MVL_task = 'layout'
$env:MVL_TYPE = 'sequences'; $env:PROJECTS_ROOT_DIR = 'T:'
$env:THEATRE_BLOCKOUT_KIT_DIR = 'C:\dev\UnrealEngine6\UnrealEngine6\Engine\Plugins\Theatre\Content\BlockoutKit'; $env:THEATRE_PY_API = 'C:\dev\python'
# -EnvFile: a .ps1 of $env: lines dot-sourced AFTER the defaults above (it wins), e.g. the brief 138 sandbox block
# (sandbox\138\dressing_e2e_env.ps1: PROJECTS_ROOT_DIR=M:, MVL_WAREHOUSE_URL, MVL_PROJECT_ID, ...). Never echoed.
if ($EnvFile) { . (Resolve-Path -LiteralPath $EnvFile -ErrorAction Stop).Path }
$env:UE_PYTHONPATH = "$sp\driver_boot"; $env:AGENT_DRIVER_PLAN = (Resolve-Path -LiteralPath $Plan -ErrorAction Stop).Path  # absolute: the editor resolves a relative path from its own cwd (2026-11-02: "no plan")
$logDir = 'C:\dev\UnrealEngine6\UnrealEngine6\Engine\Source\Programs\TheatreEditor\Saved\Logs'
$p = Start-Process -FilePath 'C:\dev\UnrealEngine6\UnrealEngine6\Engine\Binaries\Win64\Theatre.exe' `
    -ArgumentList '-showprojectpath=C:\deployments\packages\TheatreProjects\cor\cor.uproject', '-NOSPLASH' -PassThru
$p.WaitForExit()
"EDITOR EXIT $($p.ExitCode)"
Select-String -Path "$logDir\TheatreEditor.log" -Pattern '\[e2e\]|AGENT DRIVER DONE|Route\.Bake (BEGIN|END|REFUSED)|SYNC|LogTheatreRouteGroup|\[blocking\] group|Test Queue Empty|Result=\{Fail|DRESSINGE2E' |
    ForEach-Object { $_.Line.Substring(0, [Math]::Min(400, $_.Line.Length)) }
