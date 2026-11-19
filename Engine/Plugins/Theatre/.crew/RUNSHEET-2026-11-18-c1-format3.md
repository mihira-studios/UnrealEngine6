# Run sheet 2026-11-18: uasset exporter + scene format 3 (slice C1)

Needs: a build of the Theatre plugin with the C1 + C2 source. No network drive needed. Test sequence: cor **sc_02**
(format 2 today). sc_02 holds the GenAnim gate, so block 4 (undo) is not optional.

UPDATED 2026-11-19 (lead: beta, no rebuild to switch): the build alone changes nothing. Format 3 is on exactly when
theatre_py writes 3 (block 2's script); the editor asks theatre_py once per session. `Theatre.SceneFormat.Format3` is
now a kill switch, default 1 = allowed; `Theatre.SceneFormat.Format3 0` forces format 2. Saving format-3 scenes
(slice C2) has its own blocks in the C2 report; this sheet stays the upgrade test.

## Block 1: build, tests, nothing changes by default

Build the plugin, launch the editor, then in the console:

```
Automation RunTests Theatre.SceneData+Theatre.SceneFormat
Theatre.Scene.Upgrade C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda
```

Expect: all tests green. The upgrade line logs "... is already the current scene format." (theatre_py writes 2).
LogTheatreSceneFormat says "theatre_py writes scene format 2 ...: this session uses 2". Opening any cor scene shows NO
upgrade offer.

## Block 2: switch theatre_py to format 3 (editor CLOSED)

```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/c1_enable_format3.py
```

## Block 3: the upgrade

Launch the editor, then in the console:

```
Theatre.Scene.Upgrade C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda
```

- If this machine's sc_02 timeline data misses a shot (or there is none), the log says "needs a second confirmation:
  No Theatre timeline data ... shot(s) ..." and "Nothing was written" (a red Python traceback in LogPython is
  expected). Then:

```
Theatre.Scene.Upgrade C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda usd-only
```

- Expect either way: `sc_02_theatre.usda` exists next to `sc_02_scene.usda`; master stamped 3;
  `sc_02/.theatre_backup/<UTC>/` holds master (+ `uasset_export.json` when timeline data existed); log lines
  "scene data ..."; the notice says to leave the shot and re-enter Shot Design (C2: the timeline then loads from
  USD and saves to it); running the Upgrade line again says it is already current.
- Optional, the dialog: open another cor format-2 sequence, click Upgrade on the notice, answer **No**. Expect nothing
  written. If no dialog appeared, that sequence was upgraded: undo it like sc_02 in block 4 (its own folder).

Paste the LogTheatreSceneFormat lines.

## Block 4: undo (editor CLOSED)

```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/c1_undo_format3_upgrade.py C:/projects/cor/publish/sequences/sc_02 --apply
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/c1_enable_format3.py --revert
```

Expect: sc_02 master stamped 2 again (its content otherwise unchanged - since 2026-11-19 the undo restamps in place
instead of copying the pre-upgrade master back), `sc_02_theatre.usda` MOVED to `sc_02/.theatre_backup/<UTC>_rollback/`
(never deleted), theatre_py back to format 2.
