# Run sheet 2026-11-20: previz update-on-open (D2) + previz layout step (D3)

Needs: a build of the Theatre plugin with `Source/Theatre/Private/Usd/TheatrePrevizPins.*` (new) and the 3-line hook in
`Theatre.cpp`. No network drive. **Nothing here touches C:/projects**: the test sequence is a throwaway built under
`C:/scratch/d2_previz`. The shipped switch (`_wrapper_layers.PREVIZ_VERSIONED_LAYOUT_ON = False`) is NOT changed; blocks
2-6 turn it on in the editor session only (a restart is off again).

## Block 0: build, test, nothing changes by default

Build, launch, open any cor scene the normal way, then in the console:

```
Automation RunTests Theatre.PrevizPins
```

Expect: `Theatre.PrevizPins.Rules` green. Opening the cor scene showed NO previz notice (the Python check answers
"layout off" without reading a layer; at most a Verbose `LogTheatrePrevizPins` line).

## Block 1: build the fixture (any time; a command prompt, not the editor)

```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/d2_previz_fixture.py C:/scratch/d2_previz --fresh
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/d2_previz_fixture.py C:/scratch/d2_previz --check
```

Expect `fixture ready: ...pv_01_scene.usda`, then JSON with one `missing_version` alarm (kiosk v001), one offer
(`props/brownstone@v002`, 100 -> 200 cm) and `"upgrade_available": true` (shed v000 + one flat dprim cube).

## Block 2: open it with the layout on (editor console, one block)

```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/d2_previz_switch.py" on
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/open_stage_root.py" C:/scratch/d2_previz/cor/publish/sequences/pv_01/pv_01_scene.usda
```

Expect, within a second:
- the scene-format notice ("made with an older Theatre (scene format 2) ... Upgrade it?") - click **Not now** (not this test);
- a persistent RED notice: "kiosk v001 is pinned by 1 placement(s) (kiosk_1) but is NOT on this machine: they show as
  EMPTY prims ..." (kiosk_1 is indeed empty in the viewport);
- "brownstone v002 is available. This scene uses v001 for 2 placement(s) (bldg_1, bldg_2). Size changes from
  100 x 100 x 100 cm to 200 x 200 x 200 cm ..." with **Update all** / **Not now**;
- "This scene has 2 blockout placement(s) on the older previz layout ... Upgrade them?" with **Upgrade** / **Not now**.

## Block 3: the update is one undo step

Click **Update all** on the brownstone notice. Expect "brownstone v002: 2 placement(s) updated in master (not saved
yet). Ctrl+Z undoes it." and both buildings 2 m. Then press **Ctrl+Z** (both back to 1 m), then **Ctrl+Y** (2 m again).
Log: `previz update: brownstone v002, 2 placement(s), undo step recorded`, then `previz undo of ...` / `previz redo of ...`.

## Block 4: the layout step (D3)

Click **Upgrade** on the older-layout notice. Expect "Previz layout upgraded: 2 item(s) adopted, 1 placement path(s)
rewritten in master. Nothing changes on screen." (shed_1 and pillar_1 do not move or change), then a NEW notice
"shed v001 is available. This scene uses v000 for 1 placement(s) (shed_1). Same size (300 x 300 x 300 cm)." - click
**Not now**. On disk: `C:/scratch/d2_previz/cor/publish/props/previz/shed/v001/` and
`.../props/dprims/cube/<16 hex>/` exist; `pv_01/.theatre_backup/<UTC>/` holds master as it was.

## Block 5: read-only gating + the console twins (one block)

```
py "import os; os.makedirs('C:/scratch/d2_previz/cor/publish/sequences/pv_01/.theatre_sync', exist_ok=True)"
Theatre.Previz.Check
Theatre.Previz.Update props shed 1
```

Expect: the shed offer again, WITHOUT an Update button, ending "This scene is open read-only (no_checkout): check it out
in the launcher to update it."; the Update line gives a red "Previz update refused: ... no_checkout ...". (If the D1
build is in, the scene may also show D1's own read-only badge - expected.)

```
py "import shutil; shutil.rmtree('C:/scratch/d2_previz/cor/publish/sequences/pv_01/.theatre_sync')"
Theatre.Previz.Update props shed 1 /world/pv_01/prp/shed_1
```

Expect "shed v001: 1 placement(s) updated ... Ctrl+Z undoes it." (no visible change: same geometry). Ctrl+Z once.

## RERUN 2026-11-23 (replaces blocks 3-5; the first pass did not test them)

Why: (1) the scene-format notice was answered **Upgrade** and the layout step ran BEFORE Ctrl+Z, so the undo was
(correctly) refused - "master changed since"; (2) block 4's "shed v001 is available" offer cannot appear: the layout
step re-pins a byte-identical adopted placement to v001 (decision 2026-11-20, doc 115 section 23), so shed_1 is already
on v001 and `Update props shed 1` changes 0 placements; (3) block 5 created `.theatre_sync/` mid-session, but show
sync decides a scene's access ONCE per session (D1, `utils/sync_access.py` "STICKY"), so it stayed writable. The
read-only check needs the folder BEFORE Theatre opens the scene.

**R1 - fresh fixture, undo / redo first** (Theatre CLOSED; PowerShell):
```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/d2_previz_fixture.py C:/scratch/d2_previz --fresh
```
Launch Theatre (any cor scene), then the block 2 console paste. On the notices, in THIS order and nothing else first:
scene-format notice **Not now**; brownstone **Update all** (both buildings 2 m); **Ctrl+Z** (1 m); **Ctrl+Y** (2 m).
Log: `previz update: brownstone v002, 2 placement(s), undo step recorded`, `previz undo of ...`, `previz redo of ...`.

**R2 - the layout step:** click **Upgrade** on the older-layout notice. Expect `assemblies shed: adopted`,
`dprims cube: adopted`, shed_1 / pillar_1 unchanged on screen, and NO new shed offer (shed_1 re-pinned to v001).
On disk: `.../props/previz/shed/v001/`, `.../props/dprims/cube/<16 hex>/`, `pv_01/.theatre_backup/<UTC>/`.
Close Theatre WITHOUT saving.

**R3 - read-only gating** (Theatre CLOSED; PowerShell):
```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/d2_previz_fixture.py C:/scratch/d2_previz --fresh
New-Item -ItemType Directory -Force C:\scratch\d2_previz\cor\publish\sequences\pv_01\.theatre_sync | Out-Null
```
Launch Theatre (any cor scene), then (one block):
```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/d2_previz_switch.py" on
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/open_stage_root.py" C:/scratch/d2_previz/cor/publish/sequences/pv_01/pv_01_scene.usda
Theatre.Previz.Check
Theatre.Previz.Update props brownstone 2
```
Expect: the brownstone offer WITHOUT an Update button, ending "... check it out in the launcher to update it." (or
D1's read-only wording; D1's own read-only notice may show too); the older-layout notice without Upgrade; the Update
line refused. With the D1 build the editor refuses it first (the scene's layers are locked read-only), before Python:
a red notice "This scene is open read-only: the previz update was not applied." and (from the build after 2026-11-24)
the log line `previz update REFUSED: props brownstone v002 - this scene is open read-only. Nothing was changed.`
(Python's own `no_checkout` refusal is the second line of defence, covered by theatre_py's tests.) Then block 6.
Run 2026-11-24: PASS (read-only from open: `LogTheatreSync ... READ-ONLY (no_checkout)`, 2 layers locked; nothing written; lead: red refusal notice shown, offers shown WITHOUT Update / Upgrade buttons). R1 + R2 PASS the same day.

## Block 6: off again, then clean up

```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/d2_previz_switch.py" off
```

Close the editor WITHOUT saving pv_01, then delete `C:/scratch/d2_previz`.

Paste back: every `LogTheatrePrevizPins` line, and anything red in `LogPython`.

Known: the update is master in memory only (the save prompt persists it, as for every edit); "Choose..." per placement
is the console twin `Theatre.Previz.Update <type> <asset> <version> <prim ...>`, not a dialog.
