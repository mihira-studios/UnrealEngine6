# RUNSHEET 2026-11-12: show sync, Phase A (docs 110-115)

Run the blocks top to bottom. Each block is complete on its own; paste it whole into PowerShell (or the editor console
where it says so). Blocks 1-3 run on your machine and do not need `T:`. Block 4 needs your Theatre build. Blocks 5-7
need `T:` and two machines.

---

## Block 1: theatre_py (format guard, build-compatibility check, scene-data core)

Runs on this machine and takes about 14 minutes.

```powershell
Set-Location C:\dev\python\theatre_py
& C:\Python\Python313\python.exe -m pytest -q -p no:cacheprovider tests/test_scene_format_guard.py tests/test_scene_data.py
& C:\Python\Python313\python.exe -m pytest -q -p no:cacheprovider -rf
```

**Pass looks like this:**
- First command: `52 passed`.
- Second command: `3259 passed`, 0 failed.

The 8 earlier failures were stale tests, and they were updated on 2026-11-12 to match the lead's intended behaviour:
- the first add of a light or camera writes master;
- the kit cube is 0.18 grey;
- a route preview must change nothing, rather than every layer having to start clean. The fixture saves master before Record.

---

## Block 2: showsync core

Runs on this machine; the race test takes about 1 minute.

```powershell
Set-Location C:\dev\python\showsync
& C:\Python\Python313\python.exe -m pytest -q
& C:\Python\Python313\python.exe tools\ac11_scan.py src pyproject.toml --forbid-extras
"ac11 exit code: $LASTEXITCODE"
```

**Pass looks like this:**
- `188 passed, 71 skipped`. The 71 skips are the real-share tests, which run in block 6.
- `ac11 exit code: 0`.

---

## Block 3: self-check of the race-test script

Runs on this machine against a local temp folder and takes about 50 seconds. It shows the script works; it is not
evidence about the NAS.

```powershell
& C:\Python\Python313\python.exe -I "C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\scripts\sync_spike\smb_race.py" selftest
"exit code: $LASTEXITCODE"
```

**Pass looks like this:** `SELFTEST PASSED` and `exit code: 0`. The verdict line reads INCONCLUSIVE and is stamped
`SELF-TEST: NOT EVIDENCE`; that is expected.

---

## Block 4: newer-format guard in Theatre (A0, C++), after you build

### 4a. Shell: make a scratch copy of sc_02 stamped as format 3 (the real scene is not touched)

```powershell
Remove-Item -Recurse -Force C:\scratch\a0 -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force C:\scratch\a0 | Out-Null
Copy-Item -Recurse C:\projects\cor\publish\sequences\sc_02 C:\scratch\a0\sc_02
$m = "C:\scratch\a0\sc_02\master\sc_02_master.usda"
(Get-Content $m -Raw) -replace '"theatre:sceneFormat" = 2', '"theatre:sceneFormat" = 3' | Set-Content $m -NoNewline
Select-String -Path $m -Pattern sceneFormat
Get-ChildItem -Recurse C:\scratch\a0\sc_02 -File | Select-Object FullName, LastWriteTime | Export-Csv C:\scratch\a0\mtimes_before.csv -NoTypeInformation
```

**Pass looks like this:** the `Select-String` line shows `= 3`.

### 4b. Editor console

```
Automation RunTests Theatre.SceneFormat
```

**Pass looks like this:** `Theatre.SceneFormat.MasterResolution` and `Theatre.SceneFormat.ClassifyFormat` both pass.

### 4c. In the editor

1. Open `C:/scratch/a0/sc_02/sc_02_scene.usda` as the scene root.
2. Close it, then open it again through a shot root.
3. Reload the level.
4. Open it in the USD Stage editor.

**Pass looks like this, each time:**
- A persistent red notice: "This scene was made with a newer Theatre (format 3, this build reads up to 2). It is open
  READ-ONLY...". It appears only once per session.
- A `LogTheatreSceneFormat` line containing `READ-ONLY, N layer(s) locked`.

Then press the toolbar **Save**, try to add a prim to a shot, and run this in the console:

```
Theatre.Scene.Upgrade C:/scratch/a0/sc_02/sc_02_scene.usda
```

**Pass looks like this:** the log shows these lines:
- `REFUSED: SaveStage`
- `REFUSED: scene upgrade`
- `REFUSED: UTheatreTimeline...` or `REFUSED: UTheatreShots::SaveShot`

### 4d. Shell: prove nothing was written

```powershell
$before = Import-Csv C:\scratch\a0\mtimes_before.csv
$after = Get-ChildItem -Recurse C:\scratch\a0\sc_02 -File | Select-Object FullName, @{n='LastWriteTime';e={$_.LastWriteTime.ToString()}}
Compare-Object $before $after -Property FullName, LastWriteTime
"compare done"
```

**Pass looks like this:** only `compare done` is printed, with no differences.

### 4e. Control

Open the real `C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda`.

**Pass looks like this:** no read-only notice, and Save works normally.

---

## Block 5: race test on T: (doc 114; this decides whether v1 needs the lock service)

You need two machines on `T:`. Do these in order. The optional DFS, network-drop and Linux sittings are in
`.crew/scripts/sync_spike/RUNSHEET.md`.

### 5a. Both machines, once

On machine B, copy `smb_race.py` across first, then run only the first and third lines.

```powershell
New-Item -ItemType Directory -Force -Path "C:\theatre_sync_spike" | Out-Null
Copy-Item -Force "C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\scripts\sync_spike\smb_race.py" "C:\theatre_sync_spike\smb_race.py"
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" --version
```

### 5b. Machine A, admin PowerShell, once

```powershell
New-NetFirewallRule -DisplayName "theatre sync spike 47811" -Direction Inbound -Protocol TCP -LocalPort 47811 -Action Allow -Profile Domain,Private
```

### 5c. Both machines, admin PowerShell (a few minutes)

```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" env --root "T:\_theatre_sync_spike" --run RUN1
```

### 5d. Sitting 1: drive letter on both machines (20-30 minutes)

Run the three commands in three separate windows, coordinator first.

```powershell
# Machine A, window 1 (coordinator)
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" coord --root "T:\_theatre_sync_spike" --run RUN1 --label drive --workers 2 --tests t1,t2,t3,t4a,t4b,t5,t6,t8a --rounds 1000 --port 47811
```
```powershell
# Machine A, window 2 (worker)
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label drive --path-form drive
```
```powershell
# Machine B (worker)
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label drive --path-form drive
```

### 5e. Sitting 2: UNC paths on both machines

```powershell
# Machine A, window 1
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" coord --root "T:\_theatre_sync_spike" --run RUN1 --label unc --workers 2 --tests t1,t3,t5 --rounds 1000 --port 47811
```
```powershell
# Machine A, window 2
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label unc --path-form unc
```
```powershell
# Machine B
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label unc --path-form unc
```

### 5f. Sitting 3: machine A by drive letter, machine B by UNC

```powershell
# Machine A, window 1
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" coord --root "T:\_theatre_sync_spike" --run RUN1 --label mixed --workers 2 --tests t1,t3 --rounds 1000 --port 47811
```
```powershell
# Machine A, window 2
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label mixed --path-form drive
```
```powershell
# Machine B
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN1 --label mixed --path-form unc
```

If any worker shows 0 wins in t1 or t3, the race was not actually exercised. Re-run that sitting with `--jitter-ms 10`
added to its worker lines.

### 5g. Machine A: read the verdict and copy the results into the repo

```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" report --root "T:\_theatre_sync_spike" --run RUN1
"report exit code: $LASTEXITCODE"
New-Item -ItemType Directory -Force -Path "C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\spikes\114\RUN1" | Out-Null
Copy-Item -Force "T:\_theatre_sync_spike\RUN1\summary.json","T:\_theatre_sync_spike\RUN1\env-*.json" "C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\spikes\114\RUN1\"
```

**What the exit code means:**

| Exit code | Verdict | Meaning |
|---|---|---|
| 0 | TRUSTED_OK | v1 can run without the lock service |
| 2 | SERVICE_ONLY | the lock service comes back into v1 |
| 3 | INCONCLUSIVE | see the reasons it prints |

If the only reason given is E1 (Offline Files / DFS), ask the NAS admin to confirm that the share's CachingMode is None
and that it has a single DFS target. Then run:

```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" report --root "T:\_theatre_sync_spike" --run RUN1 --e1 pass --e1-note "CachingMode None, single DFS target, confirmed by <admin name> <date>"
```

---

## Block 6: showsync contract tests on the real share (checks the UNC long-path form and SMB rename-over)

Runs on machine A, on `T:`. The share address is taken from the `T:` mapping.

```powershell
New-Item -ItemType Directory -Force "T:\_showsync_contract" | Out-Null
$unc = (Get-PSDrive T).DisplayRoot
if (-not $unc) { throw "T: is not a mapped network drive" }
Set-Location C:\dev\python\showsync
$env:SHOWSYNC_TEST_SHARE = "T:\_showsync_contract"
& C:\Python\Python313\python.exe -m pytest -q
$env:SHOWSYNC_TEST_SHARE = "$unc\_showsync_contract"
& C:\Python\Python313\python.exe -m pytest -q
Remove-Item Env:SHOWSYNC_TEST_SHARE
```

**Pass looks like this:** both runs pass with 0 skipped. The tests leave their folders under
`T:\_showsync_contract`, and block 7 removes them.

---

## Block 7: clean up (only after you have reviewed the results)

```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" cleanup --root "T:\_theatre_sync_spike" --run RUN1 --yes
Remove-Item -Recurse -Force "T:\_showsync_contract"
Remove-NetFirewallRule -DisplayName "theatre sync spike 47811"
```

The last line closes the firewall port and must be run in an admin PowerShell.
