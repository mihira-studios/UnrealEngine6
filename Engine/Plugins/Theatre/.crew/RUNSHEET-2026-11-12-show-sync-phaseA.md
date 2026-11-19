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
- First command: `70 passed`.
- Second command: `3307 passed`, 1 failed: `test_blockout_style.py` (`amsterdam_canal_house.json` has CRLF line endings; a checkout line-ending issue, not code).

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

**Done for you 2026-11-17 on smb_race 1.1: SELFTEST PASSED (17/17 checks). Skip it.**
Blocks 1-2 are unaffected except showsync's lock fix, whose suite Claude also ran: 339 passed, 126 skipped.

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

Theatre's Open only opens the scene your launch context names, and Theatre.exe has no USD Stage editor, so open
the scratch copy from the console (this is the stage actor's own SetRootLayer, what the USD Stage editor's Open does):

```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/open_stage_root.py" C:/scratch/a0/sc_02/sc_02_scene.usda
```

Then:
1. Open a shot root the same way:

```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/open_stage_root.py" C:/scratch/a0/sc_02/sh001/sc_02_sh001.usda
```

2. Reload the level.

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

Two machines on `T:`. **Machine A = your laptop. Machine B = a Windows Sandbox on the same laptop** (2026-11-16), started
from `.crew\scripts\sync_spike\sandbox\machine_b.wsb`. Do these in order. The optional DFS, network-drop and Linux sittings
are in `.crew/scripts/sync_spike/RUNSHEET.md`.

Limits of a sandbox as machine B: the NAS sees both machines on the laptop's IP (the sandbox is NAT'ed), and both share
one network card, so the stale-read bound (V1 / S3) comes out optimistic. Create / rename (S1, S2, B1) are decided on the
NAS and stay valid. Before a TRUSTED_OK drops the lock service from v1, repeat 5d once with a real second desk machine.

**RUN2 (2026-11-17) replaces RUN1.** RUN1 (16 Nov, smb_race 1.0, drive letter only) tested Python's `open("xb")`,
not showsync's create call, and left 334 empty records nobody owned in T3 (evidence: `.crew\spikes\114\RUN1\`).
smb_race 1.1 makes showsync's exact call and gates on orphans (O1). Start again from 5a: the laptop runs a COPY of the
script, so 5a must be re-done (`--version` must print `smb_race 1.1`). If the sandbox is still open it already sees
1.1 (its folder is the repo); paste the 5c `env` line (RUN2) into it instead of restarting it.

### 5a. Machine A (laptop), normal PowerShell, once

```powershell
New-Item -ItemType Directory -Force -Path "C:\theatre_sync_spike" | Out-Null
Copy-Item -Force "C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\scripts\sync_spike\smb_race.py" "C:\theatre_sync_spike\smb_race.py"
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" --version
```

### 5b. Machine A (laptop), admin PowerShell, once

`-Profile Any`: the sandbox reaches the laptop through Hyper-V's virtual network, which Windows classes as Public.

```powershell
Remove-NetFirewallRule -DisplayName "theatre sync spike 47811" -ErrorAction SilentlyContinue
New-NetFirewallRule -DisplayName "theatre sync spike 47811" -Direction Inbound -Protocol TCP -LocalPort 47811 -Action Allow -Profile Any
```

### 5c. Machine A (laptop), admin PowerShell (a few minutes)

An admin window does not see drives mapped in your normal session, so map `T:` in it first (no password on the
domain; `/persistent:no` = gone when this window closes, your own mapping is untouched).

```powershell
if (-not (Test-Path T:\)) { net use T: \\nas01\TheatreSandbox /persistent:no }
net use T:
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" env --root "T:\_theatre_sync_spike" --run RUN2
"env exit code: $LASTEXITCODE"
```

### 5c-B. Machine B: start the sandbox (it does its own 5a and 5c)

**Do not start Windows Sandbox from the Start menu**: that one has no Python and no script. Double-click this file on
the laptop (or paste the line into PowerShell):

```powershell
Start-Process "C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\scripts\sync_spike\sandbox\machine_b.wsb"
```

A PowerShell window opens inside the sandbox by itself and:
1. maps `T:`: type your domain login `MVLHQ\<you>` and your password when asked (the sandbox is not on the domain);
2. prints the `smb_race` version (machine B's 5a; nothing to copy: the script is already at `C:\theatre_sync_spike`,
   read-only);
3. runs `env` (machine B's 5c, a few minutes).

**Pass looks like this:** a version line, `env exit code: 0`, then `machine B is ready` in green. Keep that window: it
is where every "Machine B" line below is pasted. **Keep the sandbox open until 5g is done**: closing it wipes it,
including the `T:` mapping. If the window never appeared, run this inside the sandbox:

```powershell
powershell -ExecutionPolicy Bypass -File C:\theatre_sync_spike\sandbox\setup_machine_b.ps1
```

If `C:\theatre_sync_spike` does not exist inside the sandbox, it was not started from `machine_b.wsb`: close it and
start it again with the line above.

### 5d. Sitting 1: drive letter on both machines (about 2 hours)

Measured in RUN1: 1 h 46 min. T3's first ~475 rounds take ~10 s each (Windows' SMB directory cache,
DirectoryCacheLifetime 10 s: after a machine lists the folder it answers "not found" for a file the other machine just
created until the cache expires); past ~500 files the listing outgrows the 64 KB cache (DirectoryCacheEntrySizeMax),
and the rest take ~0.1 s. Not a hang. 5e takes about 1 h 40 min, 5f about 1 h 10 min; they can run back to back.
Do not change the cache settings on either machine: artists' machines have the defaults, which is what is measured.

Run the three commands in three separate windows, coordinator first.

```powershell
# Machine A, window 1 (coordinator)
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" coord --root "T:\_theatre_sync_spike" --run RUN2 --label drive --workers 2 --tests t1,t2,t3,t4a,t4b,t5,t6,t8a --rounds 1000 --port 47811
```
```powershell
# Machine A, window 2 (worker)
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN2 --label drive --path-form drive
```
```powershell
# Machine B (worker)
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN2 --label drive --path-form drive
```

**5d result (RUN2, 2026-11-17 11:43): done.** S1 S2 S3 B1 E1 safe: 0 multi-winner, 0 multi-creator, 0 forks, 0 second
creates after a kill. Verdict INCONCLUSIVE only for (a) coverage, which 5e and 5f fill, and (b) O1 = 200 empty orphans in T3,
all in contested rounds after the folder outgrew the client's directory cache (one before round 500). In each one the loser's
create took ~15 ms instead of ~1 ms and reported AlreadyExists on a name it had in fact created, while the winner probed it.
Mechanism unproven; share mode 0 did not remove it (RUN1: 334). **O1 ruled ACCEPTED (main agent, 2026-11-17; lead may overrule):**
the orphan is always empty and never owned, and showsync waits stale_bound_s before burning it (store/commit.py, store/_create.py)
or tombstoning it (locks/generations.py), so it costs a 30 s stall on a same-instant collision, never a second owner. The final
summary will still print INCONCLUSIVE because of O1: read it as "decided" if S1 passes once 5e and 5f have run.

### 5e. Sitting 2: UNC paths on both machines

```powershell
# Machine A, window 1
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" coord --root "T:\_theatre_sync_spike" --run RUN2 --label unc --workers 2 --tests t1,t3,t5 --rounds 1000 --port 47811
```
```powershell
# Machine A, window 2
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN2 --label unc --path-form unc
```
```powershell
# Machine B
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN2 --label unc --path-form unc
```

### 5f. Sitting 3: machine A by drive letter, machine B by UNC

```powershell
# Machine A, window 1
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" coord --root "T:\_theatre_sync_spike" --run RUN2 --label mixed --workers 2 --tests t1,t3 --rounds 1000 --port 47811
```
```powershell
# Machine A, window 2
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN2 --label mixed --path-form drive
```
```powershell
# Machine B
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" worker --root "T:\_theatre_sync_spike" --run RUN2 --label mixed --path-form unc
```

In each sitting: start window 1 (coordinator) then window 2 on the laptop, then paste the "Machine B" line into
the sandbox's PowerShell window. A worker stuck on `waiting for the coordinator ...` = the firewall (5b) or a domain
policy ignoring local firewall rules: tell Claude.

If any worker shows 0 wins in t1 or t3, the race was not actually exercised. Re-run that sitting with `--jitter-ms 10`
added to its worker lines.

### 5g. Machine A: read the verdict and copy the results into the repo

```powershell
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" report --root "T:\_theatre_sync_spike" --run RUN2
"report exit code: $LASTEXITCODE"
New-Item -ItemType Directory -Force -Path "C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\spikes\114\RUN2" | Out-Null
Copy-Item -Force "T:\_theatre_sync_spike\RUN2\summary.json","T:\_theatre_sync_spike\RUN2\env-*.json" "C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\spikes\114\RUN2\"
Get-ChildItem "T:\_theatre_sync_spike\RUN2" -Directory | ForEach-Object {
    $d = "C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\spikes\114\RUN2\$($_.Name)"
    New-Item -ItemType Directory -Force -Path $d | Out-Null
    Copy-Item -Force (Join-Path $_.FullName "rounds.jsonl") $d -ErrorAction SilentlyContinue }
Copy-Item -Force "T:\_theatre_sync_spike\RUN2\label-*.json" "C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\spikes\114\RUN2\"
"files kept: " + (Get-ChildItem -Recurse "C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\spikes\114\RUN2" -File).Count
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
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" report --root "T:\_theatre_sync_spike" --run RUN2 --e1 pass --e1-note "CachingMode None, single DFS target, confirmed by <admin name> <date>"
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
& "C:\Python\Python313\python.exe" -I "C:\theatre_sync_spike\smb_race.py" cleanup --root "T:\_theatre_sync_spike" --run RUN2 --yes
if (Test-Path "T:\_showsync_contract") { Remove-Item -Recurse -Force "T:\_showsync_contract" }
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

**Pass looks like this:** `70 passed` (the same command as block 1; includes the 2026-11-13 rulings and the
export-name filter for Maya takes).

### 8b. Shell: a scratch copy of sc_02 stamped format 3, with a sidecar (the real scene is not touched)

```powershell
Remove-Item -Recurse -Force C:\scratch\c2 -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force C:\scratch\c2 | Out-Null
Copy-Item -Recurse C:\projects\cor\publish\sequences\sc_02 C:\scratch\c2\sc_02
# the scene's asset paths are relative (../../../props/...): from C:\scratch\c2\sc_02\master they land in C:\scratch,
# so link C:\scratch\characters, \props, \environments to the real publish folders (links only; read, never written)
foreach ($d in 'characters','props','environments') { if (-not (Test-Path C:\scratch\$d)) { New-Item -ItemType Junction -Path C:\scratch\$d -Target C:\projects\cor\publish\$d | Out-Null } }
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
Automation RunTests Theatre.AnimTake.LengthFromFile
```

**Pass looks like this:** eight `Theatre.SceneData` tests pass (`Paths`, `Parse`, `ShotList`, `Mapping`,
`DisplayActive`, `Diff`, `Divergence`, `DccAnimTakes`), and both `Theatre.SceneFormat` tests still pass.
`DccAnimTakes` logs expected warnings (`read-only` x2, `the shot has no layout layer open` x4); they are declared in
the test, so they do not fail it. Since 2026-11-13 it also checks that a Maya take can be switched off and on again
while adding a section to it or removing it is still refused. `Theatre.AnimTake.LengthFromFile` passes (it writes two
small .usda files to the automation temp folder and reads their length in frames).

### 8d. Editor: control - a real scene behaves exactly as before

Open `C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda` as the scene root, enter Shot Design, open a shot,
switch a take, save.

**Pass looks like this:** everything as before; the Output Log has **no** `LogTheatreSceneData` line at all (no
sidecar = one file check, no Python call).

### 8e. Editor: the scratch copy without the preview - still the uassets

Open the scratch copy as the scene root, then enter Shot Design:

```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/open_stage_root.py" C:/scratch/c2/sc_02/sc_02_scene.usda
```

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
foreach ($d in 'characters','props','environments') { cmd /c rmdir C:\scratch\$d }
```

Remove the links with `rmdir` exactly as above. Never `Remove-Item -Recurse` a link: Windows PowerShell 5.1 follows it
and deletes the real publish folder's contents.

---

## Block 9: the 2026-11-13 fixes, after you build

Uses the same build as blocks 4 and 8. **Run 9d while block 8's scratch copy is open with the preview on (8f), before
8g and 8h.**

### 9a. Add Shot in a scene with one shot (the `BeginSceneDraft` fix)

In a cor scene that has exactly one shot (never bb3 sq01): open the scene, Add Shot, fill the dialog, Create.

**Pass looks like this:** the dialog closes, a second shot appears on the scene timeline, and the timeline stays on
the scene. Before the fix the dialog closed and the existing shot opened, with no error.

### 9b. Camera Console: the VCam button

Open a shot, open the Camera Console on a camera, take sheet, click **VCam**.

**Pass looks like this:** the new take row has the VCam icon and opens a VCam session when recorded. Before the fix it
made a Controller take.

### 9c. Anim take lengths

1. Open a shot that has an anim take added with the timeline's file dialog before 2026-11-13.
2. Add a new anim take with the file dialog in any cor shot.

**Pass looks like this:** step 1 logs `UTheatreShots::FillMissingAnimTakeLengths: ... read from their files`, the take
shows its real length, and the shot is NOT marked unsaved. Step 2 shows the file's length in frames at once.

### 9d. Switching away from a Maya take (scratch copy from block 8, preview on)

In sh001 of `C:\scratch\c2\sc_02`, character `scaler_1` has the read-only Maya take `anim v001` (made by 8b):

1. Make `anim v001` active (eye icon), then make the character's previous take active again.
2. Try to delete `anim v001`.

**Pass looks like this:** both switches work; each logs `... switched in memory only, nothing written` (a timeline
built from USD is read-only in this build, so a switch is not saved and is gone on reload - expected for now).
Delete is refused with a `read-only` warning. 8g afterwards must still show nothing written.
