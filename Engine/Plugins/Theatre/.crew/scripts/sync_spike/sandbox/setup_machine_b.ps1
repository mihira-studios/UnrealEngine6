# Runs inside the Windows Sandbox at logon (machine_b.wsb). Maps T: like the host, then does block 5a + 5c for machine B.
# The sandbox is not on the domain: net use asks for your domain login (MVLHQ\<you>) and password.
$py = "C:\Python\Python313\python.exe"
$race = "C:\theatre_sync_spike\smb_race.py"
Write-Host "machine B (sandbox) host name: $env:COMPUTERNAME" -ForegroundColor Cyan

$mapped = $false
foreach ($share in '\\nas01\TheatreSandbox', '\\nas01.mvlhq.mihiralabs.com\TheatreSandbox') {
    Write-Host "mapping T: to $share (enter MVLHQ\<you> and your password when asked)"
    net use T: $share /persistent:no
    if ($LASTEXITCODE -eq 0) { $mapped = $true; break }
}
if (-not $mapped) { Write-Host "T: could not be mapped; paste the error to Claude" -ForegroundColor Red; return }
net use T:

Write-Host "`n--- 5a (machine B): version" -ForegroundColor Cyan
& $py -I $race --version

Write-Host "`n--- 5c (machine B): env (a few minutes)" -ForegroundColor Cyan
& $py -I $race env --root "T:\_theatre_sync_spike" --run RUN2
"env exit code: $LASTEXITCODE"
Write-Host "`nmachine B is ready. Paste its worker lines (5d/5e/5f, 'Machine B') into this window." -ForegroundColor Green
