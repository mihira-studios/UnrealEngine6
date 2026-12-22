$sp = 'C:\dev\UnrealEngine6\UnrealEngine6\Engine\Plugins\Theatre\.crew\scripts\unattended'; Set-Location $sp
$log = 'C:\dev\UnrealEngine6\UnrealEngine6\Engine\Source\Programs\TheatreEditor\Saved\Logs\TheatreEditor.log'
function Grab($name, $pattern) { Select-String -Path $log -Pattern $pattern | ForEach-Object { $l = $_.Line; $l.Substring(0, [Math]::Min(400, $l.Length)) } | Set-Content "results\$name.txt" }
pwsh -File run_plan.ps1 -Plan plans\plan_c15.json -Scope sc_05 | Out-Null; Grab c15b '\[e2e\]|deferred batch refresh|Route\.Batch END'
pwsh -File run_plan.ps1 -Plan plans\plan_g4h3_tests.json | Out-Null; Grab tests3 'Result=\{Fail|Test Completed|Automation Test Queue Empty'
pwsh -File run_plan.ps1 -Plan plans\plan_gate.json | Out-Null; Grab gate3 'gate CSV|md5'
pwsh -File run_plan.ps1 -Plan plans\plan_p4.json -Scope sc_05 | Out-Null; Grab p4b '\[e2e\]|AGENT DRIVER DONE'
"ALL DONE"
