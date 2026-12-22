# Main agent 2026-11-03: everything after the merge build, one editor at a time; results to results\*.txt
$sp = 'C:\dev\UnrealEngine6\UnrealEngine6\Engine\Plugins\Theatre\.crew\scripts\unattended'; Set-Location $sp
$log = 'C:\dev\UnrealEngine6\UnrealEngine6\Engine\Source\Programs\TheatreEditor\Saved\Logs\TheatreEditor.log'
New-Item -ItemType Directory -Force results | Out-Null
function Grab($name, $pattern) { Select-String -Path $log -Pattern $pattern | ForEach-Object { $l = $_.Line; $l.Substring(0, [Math]::Min(500, $l.Length)) } | Set-Content "results\$name.txt" }
pwsh -File run_plan.ps1 -Plan plans\plan_g4h3_tests.json | Out-Null; Grab tests 'Result=\{Fail|Test Completed|Automation Test Queue Empty'
pwsh -File run_plan.ps1 -Plan plans\plan_gate.json | Out-Null; Grab gate 'gate CSV|md5'
pwsh -File run_plan.ps1 -Plan plans\plan_walkaround_stride.json | Out-Null; Grab walk '\[e2e\]|Route\.Bake END|AGENT DRIVER DONE'
pwsh -File run_plan.ps1 -Plan plans\plan_p3.json -Scope sc_05 | Out-Null; Grab p3 '\[e2e\]|Route\.Batch END|AGENT DRIVER DONE'
pwsh -File run_plan.ps1 -Plan plans\plan_p4.json -Scope sc_05 | Out-Null; Grab p4 '\[e2e\]|Route\.Batch END|AGENT DRIVER DONE'
$w = Start-Job { pwsh -File 'C:\dev\UnrealEngine6\UnrealEngine6\Engine\Plugins\Theatre\.crew\scripts\unattended\shot_watcher.ps1' }
pwsh -File run_plan.ps1 -Plan plans\plan_g5h6.json -Scope sc_05 | Out-Null; Grab g5h6 '\[e2e\]|Route\.Batch END|AGENT DRIVER DONE'
Stop-Job $w -ErrorAction SilentlyContinue
"ALL DONE"
