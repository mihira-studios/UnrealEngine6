param([Parameter(Mandatory=$true)][string]$Plan, [string]$Scope = 'sc_02')
# Unattended Theatre editor run driven by agent_driver.py (main agent; lead authorised 2026-10-25).
$sp = 'C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\scripts\unattended'
$env:MVL_CONTAINER = 'master'; $env:MVL_PROJECT = 'cor'; $env:MVL_SCOPE = $Scope; $env:MVL_STEP = 'lay'; $env:MVL_task = 'layout'
$env:MVL_TYPE = 'sequences'; $env:PROJECTS_ROOT_DIR = 'T:'
$env:THEATRE_BLOCKOUT_KIT_DIR = 'C:\dev\UnrealEngine\Engine\Plugins\Theatre\Content\BlockoutKit'; $env:THEATRE_PY_API = 'C:\dev\python'
$env:UE_PYTHONPATH = "$sp\driver_boot"; $env:AGENT_DRIVER_PLAN = (Resolve-Path -LiteralPath $Plan -ErrorAction Stop).Path  # absolute: the editor resolves a relative path from its own cwd (2026-11-02: "no plan")
$logDir = 'C:\dev\UnrealEngine\Engine\Source\Programs\TheatreEditor\Saved\Logs'
$p = Start-Process -FilePath 'C:\dev\UnrealEngine\Engine\Binaries\Win64\Theatre.exe' `
    -ArgumentList '-showprojectpath=C:\deployments\packages\TheatreProjects\cor\cor.uproject', '-NOSPLASH' -PassThru
$p.WaitForExit()
"EDITOR EXIT $($p.ExitCode)"
Select-String -Path "$logDir\TheatreEditor.log" -Pattern '\[e2e\]|AGENT DRIVER DONE|Route\.Bake (BEGIN|END|REFUSED)|SYNC|LogTheatreRouteGroup|\[blocking\] group|Test Queue Empty|Result=\{Fail' |
    ForEach-Object { $_.Line.Substring(0, [Math]::Min(400, $_.Line.Length)) }
