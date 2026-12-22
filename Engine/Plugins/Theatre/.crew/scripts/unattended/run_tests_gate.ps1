# Main agent 2026-11-04 evening: automation + GenAnim gate after the gait-table / camera-body / sky build.
$sp = 'C:\dev\UnrealEngine6\UnrealEngine6\Engine\Plugins\Theatre\.crew\scripts\unattended'; Set-Location $sp
$log = 'C:\dev\UnrealEngine6\UnrealEngine6\Engine\Source\Programs\TheatreEditor\Saved\Logs\TheatreEditor.log'
New-Item -ItemType Directory -Force results | Out-Null
function Grab($name, $pattern) { Select-String -Path $log -Pattern $pattern | ForEach-Object { $l = $_.Line; $l.Substring(0, [Math]::Min(500, $l.Length)) } | Set-Content "results\$name.txt" }
pwsh -File run_plan.ps1 -Plan plans\plan_g4h3_tests.json | Out-Null; Grab tests_1104c 'Result=\{Fail|Test Completed|Automation Test Queue Empty'
pwsh -File run_plan.ps1 -Plan plans\plan_gate.json | Out-Null; Grab gate_1104c 'gate CSV|md5'
"ALL DONE"
