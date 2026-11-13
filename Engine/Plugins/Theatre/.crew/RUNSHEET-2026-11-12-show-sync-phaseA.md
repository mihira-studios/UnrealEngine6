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
- First command: `67 passed`.
- Second command: `3286 passed`, 1 failed: `test_blockout_style.py` (`amsterdam_canal_house.json` has CRLF line endings; a checkout line-ending issue, not code).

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
- `335 passed, 124 skipped` (updated 2026-11-13 for the store and lock slices B1/B2; it was `188 passed, 71 skipped`).
  The 124 skips are the real-share tests, which run in block 6.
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

### 6b. Store and lock tests on the share only (slices B1/B2, added 2026-11-13)

The two runs above already include these. Use this block to re-run only the store and lock tests against the
share, for example after a fix. It runs the 53 real-share variants (head and lock races, lost replies, torn
records, fencing, the store format guard), once by drive letter and once by UNC.

```powershell
New-Item -ItemType Directory -Force "T:\_showsync_contract" | Out-Null
$unc = (Get-PSDrive T).DisplayRoot
if (-not $unc) { throw "T: is not a mapped network drive" }
Set-Location C:\dev\python\showsync
$env:SHOWSYNC_TEST_SHARE = "T:\_showsync_contract"
& C:\Python\Python313\python.exe -m pytest -q -p no:cacheprovider tests\store -k smb-share
"store/locks on T: exit code: $LASTEXITCODE"
$env:SHOWSYNC_TEST_SHARE = "$unc\_showsync_contract"
& C:\Python\Python313\python.exe -m pytest -q -p no:cacheprovider tests\store -k smb-share
"store/locks on UNC exit code: $LASTEXITCODE"
Remove-Item Env:SHOWSYNC_TEST_SHARE
```

**Pass looks like this:** each run prints `53 passed, 147 deselected` and `exit code: 0`. A failure in
`test_concurrent_head_advance_exactly_one_winner` or `test_lock_race_exactly_one_holder` means the share's
create-exclusive is not atomic between threads of one machine: stop and report it, because it is the same
question block 5 answers across machines.

---

## Block 7: clean up (only after you have reviewed the results)

```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" cleanup --root "T:\_theatre_sync_spike" --run RUN1 --yes
Remove-Item -Recurse -Force "T:\_showsync_contract"
Remove-NetFirewallRule -DisplayName "theatre sync spike 47811"
```

The last line closes the firewall port and must be run in an admin PowerShell.

---

## Block 8: scene data read from USD (slice C2, read half), after you build

What it shows: a sequence with a `{seq}_theatre.usda` sidecar gets its timeline (shots, frames, camera / VCam /
waypoint takes) from USD, read-only, with a warning where this machine's uassets differ; a sequence without one
(every real scene today) behaves exactly as before. Since the lead's 2026-11-13 rulings (doc 115 sections 15 and 16) it
also shows: a shot folder with no window in the clips layer is not a shot; each shot has a permanent id in the sidecar;
anim takes exported from Maya into `{shot}/takes/<asset>/anim/<version>/` that this machine's uasset does not hold are
shown read-only. Design notes: doc 116 (`116-c2-read-path-research.md`) and doc 115 sections 14 and 16. Launch Theatre
for cor `sc_02` as usual (MVL_SCOPE = sc_02).

### 8a. Shell: theatre_py scene-data tests

```powershell
Set-Location C:\dev\python\theatre_py
& C:\Python\Python313\python.exe -m pytest -q -p no:cacheprovider tests/test_scene_format_guard.py tests/test_scene_data.py
```

**Pass looks like this:** `67 passed` (block 1's 52, the 3 preview tests and the 12 tests for the 2026-11-13 rulings).

### 8b. Shell: a scratch copy of sc_02 stamped format 3, with a sidecar (the real scene is not touched)

```powershell
Remove-Item -Recurse -Force C:\scratch\c2 -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force C:\scratch\c2 | Out-Null
Copy-Item -Recurse C:\projects\cor\publish\sequences\sc_02 C:\scratch\c2\sc_02
Remove-Item -Force C:\scratch\c2\sc_02\sc_02_theatre.usda -ErrorAction SilentlyContinue
$m = "C:\scratch\c2\sc_02\master\sc_02_master.usda"
(Get-Content $m -Raw) -replace '"theatre:sceneFormat" = 2', '"theatre:sceneFormat" = 3' | Set-Content $m -NoNewline
Select-String -Path $m -Pattern sceneFormat
New-Item -ItemType Directory -Force C:\scratch\c2\sc_02\sh099 | Out-Null
Copy-Item C:\scratch\c2\sc_02\sh008\sc_02_sh008.usda C:\scratch\c2\sc_02\sh099\sc_02_sh099.usda
& C:\Python\Python313\python.exe -c "from pxr import Sdf; import os; d=r'C:/scratch/c2/sc_02/sh001/takes/scaler_1/anim/v001'; os.makedirs(d, exist_ok=True); l=Sdf.Layer.CreateNew(d+'/sc_02_sh001_scaler_1_anim_v001.usda'); Sdf.PrimSpec(l, 'Animation', Sdf.SpecifierDef, 'SkelAnimation'); l.startTimeCode=1001; l.endTimeCode=1040; l.timeCodesPerSecond=24; l.Save(); print('dcc anim file written')"
& C:\Python\Python313\python.exe "C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\scripts\c2_make_sidecar_fixture.py" C:/scratch/c2/sc_02
"fixture exit code: $LASTEXITCODE"
Get-ChildItem -Recurse C:\scratch\c2\sc_02 -File | Select-Object FullName, LastWriteTime | Export-Csv C:\scratch\c2\mtimes_before.csv -NoTypeInformation
```

**Pass looks like this:** the `Select-String` line shows `= 3`; `dcc anim file written`; one line per shot such as
`sh001 (id 1b2c...): 2 take(s) registered, active camera /world/sc_02/cameras/..., 3 found on disk, 1 DCC anim take(s)
on disk -> ./sc_02_theatre.usda ...`, and **no `sh099` line** (a folder with no window is not a shot); then
`done: N shot(s)` and `fixture exit code: 0`. The fixture names every registered take `usd <version>` on purpose, so
the editor has name differences to report. `sh099` (a copied shot root with no window) and the Maya-style anim file
exist only in this scratch copy.

### 8c. Editor console: automation tests

```
Automation RunTests Theatre.SceneData
Automation RunTests Theatre.SceneFormat
```

**Pass looks like this:** eight `Theatre.SceneData` tests pass (`Paths`, `Parse`, `ShotList`, `Mapping`,
`DisplayActive`, `Diff`, `Divergence`, `DccAnimTakes`), and both `Theatre.SceneFormat` tests still pass.
`DccAnimTakes` logs four expected `read-only` warnings (they are declared in the test, so they do not fail it).

### 8d. Editor: control - a real scene behaves exactly as before

Open `C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda` as the scene root, enter Shot Design, open a shot,
switch a take, save.

**Pass looks like this:** everything as before; the Output Log has **no** `LogTheatreSceneData` line at all (no
sidecar = one file check, no Python call).

### 8e. Editor: the scratch copy without the preview - still the uassets

Open `C:/scratch/c2/sc_02/sc_02_scene.usda` as the scene root, then enter Shot Design.

**Pass looks like this:**
- A0's red READ-ONLY notice ("made with a newer Theatre (format 3 ...)"), as in block 4.
- One `LogTheatreSceneData` line: `... sc_02_theatre.usda exists but is not read at scene format 3 (FORMAT_NEWER):
  the timeline comes from this machine's uassets as before. Theatre.SceneData.PreviewFormat3 1 previews it read-only.`
- The timeline shows your usual sc_02 take names (from the uassets).

### 8f. Editor: the scratch copy WITH the preview - the timeline from USD

Leave Shot Design to Set Design (no shot open), then paste in the console:

```
Theatre.SceneData.PreviewFormat3 1
```

Enter Shot Design again.

**Pass looks like this:**
- Log: `LogTheatreSceneData: Timeline built from C:/scratch/c2/sc_02/sc_02_theatre.usda (revision ..., source
  theatre, scene format 3, preview): N shot(s), M take(s) (0 sublayered but not registered), K anim take(s) carried
  from /Game/sequences/sc_02/sc_02_master, 1 DCC anim take(s) shown read-only from disk, F found on disk. READ-ONLY.`
- Log: `sc_02_theatre.usda: SHOT_FOLDER_NOT_IN_SCENE [sh099] shot folder sh099 has a shot root but no window ...`.
  The timeline has **no** `sh099`, and the problems notice lists `SHOT_FOLDER_NOT_IN_SCENE`.
- `DIFFERS sh00x: camera take 'usd niepce_v00x' on cam_...: name - USD: usd niepce_v00x; this machine: <your take
  name>` lines (and others for any take only one side has), then one red notice: "This scene's timeline comes from
  its USD scene data. This machine's older Theatre data differs in N place(s) ... USD is shown".
- Press **Import from older Theatre** on that notice: a toast "Import from older Theatre is not in this build yet
  ..." and a log line saying nothing was changed.
- The shots have the same names, order and lengths as before. Open a shot: its camera takes are named
  `usd <version>`, the active one is the one that plays, and playback looks as it did.
- Click a camera's take "+" button: below "New Take:" a **Found on disk:** section lists that camera's inactive take
  files (`niepce_v00x (camera) - Add to shot`), greyed out, with the file path in the tooltip. (A camera with no
  inactive take file has no such section.)
- If any take of the shot had a waypoint path in USD (not with this fixture), a notice says "waypoint path not shown
  yet".
- Open `sh001`. `scaler_1` has an anim take named `sc_02_sh001_scaler_1_anim_v001` (section
  `sc_02_sh001_scaler_1_anim_v001.usda`, spanning the shot), not active (lay does not payload it). Click its eye
  icon: nothing changes, and the log says `UTheatreShots::ActivateTakeForPrim: ... is read-only (shown from disk)`.
  Your own scaler_1 anim takes from the uassets (if any) are listed as before.

Then set it back and confirm the switch back to the uassets (leave to Set Design first, then enter Shot Design):

```
Theatre.SceneData.PreviewFormat3 0
```

**Pass looks like this:** your own take names are back (from the uassets). No new `LogTheatreSceneData` line: the
8e answer for this file and setting is remembered for the session.

### 8g. Shell: prove nothing was written

```powershell
$before = Import-Csv C:\scratch\c2\mtimes_before.csv
$after = Get-ChildItem -Recurse C:\scratch\c2\sc_02 -File | Select-Object FullName, @{n='LastWriteTime';e={$_.LastWriteTime.ToString()}}
Compare-Object $before $after -Property FullName, LastWriteTime
"compare done"
```

**Pass looks like this:** only `compare done`. Also check that your project's `Content/sequences/sc_02` uassets kept
their timestamps (the read path never saves them).

### 8h. Clean up

```powershell
Remove-Item -Recurse -Force C:\scratch\c2
```
