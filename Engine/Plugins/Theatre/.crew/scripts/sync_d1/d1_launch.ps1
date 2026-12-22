param([switch]$AsMe, [switch]$WithMarker)
# Slice D1 run sheet: start Theatre on the cor project with the launcher's environment (as run_plan.ps1), optionally
# with the run sheet's test identity (the launcher's MVL_COGNITO_SUB / MVL_MACHINE_ID contract) and the launcher's
# -TheatreSessionMarker argument. Does not wait for Theatre to exit.
$env:MVL_CONTAINER = 'master'; $env:MVL_PROJECT = 'cor'; $env:MVL_SCOPE = 'sc_02'; $env:MVL_STEP = 'lay'; $env:MVL_task = 'layout'
$env:MVL_TYPE = 'sequences'; $env:PROJECTS_ROOT_DIR = 'T:'
$env:THEATRE_BLOCKOUT_KIT_DIR = 'C:\dev\UnrealEngine6\UnrealEngine6\Engine\Plugins\Theatre\Content\BlockoutKit'; $env:THEATRE_PY_API = 'C:\dev\python'
if ($AsMe) { $env:MVL_COGNITO_SUB = 'd1-test-user-0001'; $env:MVL_MACHINE_ID = 'D1-TEST-MACHINE' }
else { Remove-Item Env:MVL_COGNITO_SUB -ErrorAction SilentlyContinue; Remove-Item Env:MVL_MACHINE_ID -ErrorAction SilentlyContinue }
$argList = @('-showprojectpath=C:\deployments\packages\TheatreProjects\cor\cor.uproject', '-NOSPLASH')
if ($WithMarker) { $argList += '-TheatreSessionMarker="C:/scratch/d1/cor/publish/sequences/sc_02/.theatre_sync/sessions/d1runsheet01.clean"' }
$p = Start-Process -FilePath 'C:\dev\UnrealEngine6\UnrealEngine6\Engine\Binaries\Win64\Theatre.exe' -ArgumentList $argList -PassThru
"Theatre pid $($p.Id)  identity: $(if ($AsMe) { 'd1-test-user-0001 / D1-TEST-MACHINE' } else { 'none' })  marker: $(if ($WithMarker) { 'd1runsheet01' } else { 'none' })"
