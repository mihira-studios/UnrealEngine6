# Run sheet 2026-11-19: the format-3 beta (scene data in USD) - one build, one sitting

Covers C1 (upgrade + exporter), C2 (save to USD, import, found on disk) and the two beta blockers (Niepce takes show
at once; shot add / delete / rename / duplicate / move / resize). Supersedes running the C1 sheet and the agents'
separate blocks one by one. No network drive needed.

Test sequences: cor **sc_02** (format 2, holds the GenAnim gate) and cor **sc_03** (format 1: the 1 -> 2 -> 3 upgrade).
Both are backed up first and restored at the end (block 9). Never bb3 sq01.

Paste each block whole. Paste the `LogTheatreSceneFormat`, `LogTheatreSceneData`, `LogTheatreSceneDataSave` lines and
the lines starting `ApplySceneDraft (scene data)` after blocks 3, 4, 7 and 8.

## Block 0: back up (editor CLOSED)

```
robocopy C:\projects\cor\publish\sequences\sc_02 C:\scratch\beta\sc_02 /MIR
robocopy C:\projects\cor\publish\sequences\sc_03 C:\scratch\beta\sc_03 /MIR
```

## Block 1: build, then the build alone changes nothing (theatre_py still writes 2)

Build the Theatre plugin. Launch the editor. Console:

```
Automation RunTests Theatre.SceneData+Theatre.SceneFormat
py "import shutil, os, unreal; root = os.path.join(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir()), 'sequences'); [shutil.copytree(os.path.join(root, s), 'C:/scratch/beta/uassets_' + s, dirs_exist_ok=True) for s in ('sc_02', 'sc_03') if os.path.isdir(os.path.join(root, s))]; open('C:/scratch/beta/uassets_root.txt', 'w').write(root); print('uassets backed up from', root)"
Theatre.Scene.Upgrade C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda
```

Expect: all tests green (incl. `Theatre.SceneData.Save.*`, `.Reload.Plan`, `.ShotEdit.*`, `Theatre.SceneFormat.ActiveVersion`);
"uassets backed up from ..."; "theatre_py writes scene format 2 ... this session uses 2"; the upgrade line says "already
the current scene format". Opening a cor scene shows no upgrade offer.

## Block 2: switch theatre_py to format 3 (editor CLOSED)

```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/c1_enable_format3.py
```

## Block 3: upgrade sc_02 (2 -> 3) and sc_03 (1 -> 2 -> 3)

Launch the editor. Console:

```
Theatre.Scene.Upgrade C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda
Theatre.Scene.Upgrade C:/projects/cor/publish/sequences/sc_03/sc_03_scene.usda
```

- A line that says "needs a second confirmation: No Theatre timeline data ... shot(s) ..." + "Nothing was written" (a
  red Python traceback in LogPython is expected) means that sequence has shots with no timeline data on this machine.
  Then paste the matching line(s):

```
Theatre.Scene.Upgrade C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda usd-only
Theatre.Scene.Upgrade C:/projects/cor/publish/sequences/sc_03/sc_03_scene.usda usd-only
```

- Expect for each: `{seq}_theatre.usda` next to `{seq}_scene.usda`; master stamped 3; `{seq}/.theatre_backup/<UTC>/`
  holds master (+ `uasset_export.json` when timeline data existed); sc_03's report lists steps 1->2 and 2->3. Running
  an Upgrade line again says already current.
- RESTART the editor (found 2026-11-19: the timeline loads its scene once, when its widget is first built; entering
  Shot Design after an in-session upgrade does not reload it, so the timeline stays on the uasset and saves are refused
  as "loaded before that"). On startup with sc_02, `LogTheatreSceneData` logs "Timeline built from ... saves to USD".
  Then enter Shot Design.

## Block 4: saves go to USD (sc_02 sh002)

Open sh002. By hand: add a Controller take on a camera, switch the active take, delete one take. Console:

```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/c2_check_scene_data.py" C:/projects/cor/publish/sequences/sc_02
```

Expect: the changed takes listed, the deleted take's file counted as dismissed; sh002's uasset stamp and the scene
stamp equal the sidecar revision; `LogTheatreSceneDataSave` "saved to sc_02_theatre.usda" then "uasset package(s)
refreshed". Note whether take clicks feel slower than before (each now writes USD + two packages).

## Block 5: import and found on disk

```
Theatre.SceneData.Import
```

Expect "Imported from older Theatre: 0 take(s) added" with a backup path. In the take "+" menu, a "Found on disk" entry
(if any) can be added and becomes active.

## Block 6: a Python-registered take shows at once (Niepce's path)

```
Theatre.Shot.Load sh003
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/beta_reload_check.py"
```

Expect `RESULT: ALL PASS` (registered in the sidecar; row active at once; still registered after an editor save;
removed cleanly). Add ` keep` after the script path to leave the take on the timeline to look at.

## Block 7: shot edits (leave the shot with the Scene button first; click Apply after each edit)

1. Console `Theatre.Shot.Create zt01 48`, then `py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/beta_shot_records.py"`.
   Expect zt01 last, 48 frames, an id.
2. Rename zt01 to zt02, Apply, run the records script. Expect the same id; zt01 not among the shots.
3. Duplicate sh003, Apply, run the script. Expect sh003-1 with a new id, the same take count, different take ids.
   Enter sh003-1, look at its takes, leave.
4. zt02: Move Earlier, Apply; Move Later, Apply. Expect the order restored.
5. Drag zt02's end to about 60 frames, Apply. Expect the new frame count.
6. Rename zt02 to `sh003_1`. Expect a refusal ("stored under the same key ...").
7. Make any edit, then Discard. Expect the records script output unchanged.
8. Delete zt02 and sh003-1, Apply, run the script. Expect both gone from shots and records; their folders listed under
   "shot folders on disk that are NOT shots".
9. Switch to Set Design and back to Shot Design. Expect no deleted shot back; a "things to check" notice naming
   `SHOT_FOLDER_NOT_IN_SCENE` is expected.

Do NOT run `Theatre.RebuildSceneClips` or `RepairShotCameras` on a format-3 scene (known gap: they can put a deleted
shot back).

## Block 8: missing scene-data file (editor CLOSED, then reopen sc_02)

Rename `C:\projects\cor\publish\sequences\sc_02\sc_02_theatre.usda` to `sc_02_theatre.usda.off`. Launch, open sc_02,
enter Shot Design: expect a "timeline data file is missing" notice with a Rebuild button; clicking a take logs
"REFUSED ... Rebuild scene data". Console:

```
Theatre.SceneData.Import
```

Expect a Yes/No dialog if any shot has no older data; afterwards a new `sc_02_theatre.usda` exists.

## Block 9: restore everything (editor CLOSED; paste into PowerShell - the uasset line is PowerShell syntax)

```
robocopy C:\scratch\beta\sc_02 C:\projects\cor\publish\sequences\sc_02 /MIR
robocopy C:\scratch\beta\sc_03 C:\projects\cor\publish\sequences\sc_03 /MIR
$r = (Get-Content C:\scratch\beta\uassets_root.txt).Trim(); foreach ($s in 'sc_02','sc_03') { if (Test-Path "C:\scratch\beta\uassets_$s") { robocopy "C:\scratch\beta\uassets_$s" (Join-Path $r $s) /MIR } }
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/c1_enable_format3.py --revert
```

Expect sc_02 stamped 2, sc_03 unstamped, no `_theatre.usda` files, no zt / sh003-1 folders, theatre_py at 2.

## Optional block 10: the per-scene rollback an artist would use

Repeat blocks 2-4 on sc_02 only, then (editor CLOSED):

```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/c1_undo_format3_upgrade.py C:/projects/cor/publish/sequences/sc_02 --apply
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/c1_enable_format3.py --revert
```

Launch, open sc_02 sh002: format 2, no upgrade offer, the timeline shows block 4's takes (from the uasset); the sidecar
is under `.theatre_backup/*_rollback/`. Then block 9 again.

## Before handing the beta out (after this sheet passes)

1. Apply `c1_enable_format3.py` to the theatre_py you ship.
2. Ship the plugin build and that theatre_py TOGETHER (this build refuses an older theatre_py).
3. Tell beta users: upgrading a scene is per scene and backed up; split shot is not available on upgraded scenes;
   do not run RebuildSceneClips / RepairShotCameras on upgraded scenes; an older Theatre opens an upgraded scene
   read-only.
4. Also tell them: after upgrading a scene, enter any shot and leave it (or restart Theatre) before editing; if
   "older Theatre data differs" shows right after an upgrade, click "Import from older Theatre" (adds nothing).
5. Before handout: rebuild with the 2026-11-19 notice text fix, then repeat blocks 0-4 on cor sc_01 or sc_04 (a format-1
   sequence WITH shots) and block 9 for it.
