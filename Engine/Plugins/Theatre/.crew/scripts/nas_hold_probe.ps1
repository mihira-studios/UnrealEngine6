<#
NAS hold probe (doc 115 section 28a). Writes small files the way show sync does (write a part, close, rename it),
then watches whether something on the share keeps them open.

  powershell -ExecutionPolicy Bypass -File nas_hold_probe.ps1 -Dir "T:\.theatre-store\tmp\probe"

-Dir           a folder on the share to test (created if missing; a run sub-folder is made and removed inside it)
-Count         files to write (default 20)
-WatchSeconds  how long to keep watching files that are held (default 120)

Prints one row per file and a summary, and saves the same to %TEMP%\nas_hold_probe_<machine>_<time>.txt.
Deletes its files at the end; lists any it could not delete.
#>
param(
    [Parameter(Mandatory = $true)][string]$Dir,
    [int]$Count = 20,
    [int]$WatchSeconds = 120
)

$ErrorActionPreference = 'Stop'
$stamp = (Get-Date).ToUniversalTime().ToString('yyyyMMddTHHmmssZ')
$machine = $env:COMPUTERNAME
$run = Join-Path $Dir ("probe-{0}-{1}" -f $machine, $stamp)
$log = Join-Path $env:TEMP ("nas_hold_probe_{0}_{1}.txt" -f $machine, $stamp)
New-Item -ItemType Directory -Force -Path $run | Out-Null

function Get-Why($err) {
    $e = $err.Exception
    while ($e.InnerException) { $e = $e.InnerException }
    $code = ('0x{0:X8}' -f $e.HResult)
    switch ($code) {
        '0x80070020' { return 'HELD (sharing violation)' }
        '0x80070021' { return 'HELD (lock violation)' }
        '0x80070005' { return 'ACCESS DENIED' }
        default { return ("{0} {1}" -f $code, $e.Message.Trim()) }
    }
}

# Can anyone else have it open? An exclusive open succeeds only when no one does.
function Test-Free($path) {
    try {
        $fs = [System.IO.File]::Open($path, 'Open', 'ReadWrite', 'None'); $fs.Dispose(); return $null
    } catch { return (Get-Why $_) }
}

$rows = @()
$rng = New-Object System.Random
for ($i = 1; $i -le $Count; $i++) {
    $part = Join-Path $run ("f{0:D2}.part" -f $i)
    $obj = Join-Path $run ("f{0:D2}.bin" -f $i)
    $bytes = New-Object byte[] 512; $rng.NextBytes($bytes)
    $r = [ordered]@{ File = ("f{0:D2}" -f $i); Write = 'ok'; AfterWrite = ''; Rename = ''; Renamed = $false;
                     SecondsHeld = 0; FreeAt = $null; Start = Get-Date }
    try {
        $fs = [System.IO.File]::Open($part, 'CreateNew', 'Write', 'None')
        $fs.Write($bytes, 0, $bytes.Length); $fs.Flush($true); $fs.Dispose()
    } catch { $r.Write = (Get-Why $_) }
    if ($r.Write -eq 'ok') {
        $held = Test-Free $part
        $r.AfterWrite = $(if ($held) { $held } else { 'free' })
        try { [System.IO.File]::Move($part, $obj); $r.Rename = 'ok first try'; $r.Renamed = $true }
        catch { $r.Rename = (Get-Why $_) }
    }
    $rows += New-Object psobject -Property $r
}

# Watch: keep retrying renames, and check renamed files are free, until all are fine or time runs out.
$deadline = (Get-Date).AddSeconds($WatchSeconds)
do {
    $pending = 0
    foreach ($r in $rows) {
        if ($r.Write -ne 'ok' -or $r.FreeAt) { continue }
        $part = Join-Path $run ($r.File + '.part'); $obj = Join-Path $run ($r.File + '.bin')
        if (-not $r.Renamed) {
            try { [System.IO.File]::Move($part, $obj); $r.Renamed = $true } catch { $pending++; continue }
        }
        if (Test-Free $obj) { $pending++ } else { $r.FreeAt = Get-Date; $r.SecondsHeld = [math]::Round(($r.FreeAt - $r.Start).TotalSeconds, 1) }
    }
    if ($pending -gt 0) { Start-Sleep -Seconds 2 }
} while ($pending -gt 0 -and (Get-Date) -lt $deadline)

$out = @()
$out += "NAS hold probe  machine=$machine  dir=$run  utc=$stamp  count=$Count  watch=${WatchSeconds}s"
$out += ('{0,-5} {1,-26} {2,-28} {3}' -f 'file', 'right after write', 'first rename', 'free after')
foreach ($r in $rows) {
    $free = $(if ($r.FreeAt) { "$($r.SecondsHeld) s" } elseif ($r.Write -ne 'ok') { "write failed: $($r.Write)" } else { "STILL HELD after ${WatchSeconds} s" })
    $out += ('{0,-5} {1,-26} {2,-28} {3}' -f $r.File, $r.AfterWrite, $r.Rename, $free)
}
$heldNow = @($rows | Where-Object { $_.AfterWrite -like 'HELD*' }).Count
$badRename = @($rows | Where-Object { $_.Rename -and $_.Rename -ne 'ok first try' }).Count
$stuck = @($rows | Where-Object { $_.Write -eq 'ok' -and -not $_.FreeAt }).Count
$out += "SUMMARY: $Count written; held right after write: $heldNow; first rename failed: $badRename; still held at the end: $stuck"

# Clean up
$left = @()
foreach ($f in Get-ChildItem -Path $run -File -ErrorAction SilentlyContinue) {
    try { Remove-Item -LiteralPath $f.FullName -Force } catch { $left += $f.Name }
}
try { Remove-Item -LiteralPath $run -Force } catch { }
if ($left.Count) { $out += "Could not delete (held): $($left -join ', ')  in $run" } else { $out += "Cleaned up." }

$out | Tee-Object -FilePath $log
Write-Host "Saved to $log"
