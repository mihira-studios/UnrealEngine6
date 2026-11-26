# Run sheet 2026-11-20: show sync slice D1 (Theatre read-only + session)

Needs: a build of the Theatre plugin with the D1 source (`Source/Theatre/Private/Sync/`, `Public/Sync/`). No network
drive, no launcher. Everything runs on a SCRATCH COPY of cor sc_02 at `C:/scratch/d1/cor/publish/sequences/sc_02`;
the real sc_02 is only read (copied). Its timeline uasset folder (`cor/Content/sequences/sc_02`, shared by name with
the copy) is backed up in block 0 and put back in block 9. Scripts: `.crew/scripts/sync_d1/`.

The launcher does not exist yet, so the scripts play its part: `d1_checkout.py` writes the `checkout.json` it would
write, and `d1_launch.ps1 -AsMe` starts Theatre with the identity it would pass (`MVL_COGNITO_SUB=d1-test-user-0001`,
`MVL_MACHINE_ID=D1-TEST-MACHINE`). Close Theatre with the window's X (the save prompt hangs on the window close, not
on the `quit` command).

**Before you start (2026-11-23):** sc_02 was cleared and rebuilt by the lead with ONE shot, `sh001`. The copy is taken
from it, so the new sc_02 needs: scene format 3 (a new sequence starts at 3), shot `sh001`, and in sh001 one camera
with TWO takes (block 2 step 4 clicks the other take). "Enter any shot" below = sh001.

## Block 0: setup (editor CLOSED, PowerShell)

```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_setup.py setup
cd C:/dev/python/theatre_py; C:\Python\Python313\python -m pytest tests/test_sync_access.py -q -p no:cacheprovider
cd C:/dev/python/showsync; C:\Python\Python313\python -m pytest tests/worktree/test_session_deps.py -q -p no:cacheprovider
```

Expect: `SETUP OK`; 25 passed; 44 passed (31 when this sheet was written; the 2026-11-20 follow-up added cases - any count with 0 failed is right).

## Block 1: build, tests, an unmanaged scene is untouched

```
powershell -ExecutionPolicy Bypass -File C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_launch.ps1
```

In the editor console (one block):

```
Automation RunTests Theatre.Sync
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/open_stage_root.py" C:/scratch/d1/cor/publish/sequences/sc_02/sc_02_scene.usda
Theatre.Sync.Status
Theatre.Sync.Prepare
```

Expect:
- `Theatre.Sync.CheckoutCases`, `Theatre.Sync.SessionCases`, `Theatre.Sync.Rules` pass. (They read the shared fixtures
  from `C:/dev/python/showsync/tests/fixtures/` through `THEATRE_PY_API`; a missing fixture is a FAIL, not a skip.)
- The copy opens exactly as today: no badge, no READ-ONLY notice. Status lists it `unmanaged, WRITABLE (unmanaged)`.
- Prepare logs `... Saved/Theatre/Sync/cor_sc_02_deps.json written: N problem(s)` (outside the scene). `PROBLEM missing`
  lines are expected for anything the copy reaches by a relative path outside its own folder (dprims / previz trees
  were not copied).
- `C:/scratch/d1/cor/publish/sequences/sc_02/.theatre_sync` does NOT exist afterwards (Prepare never creates it).

Close Theatre (X). Expect no save prompt.

## Block 2: checked out by someone else -> READ-ONLY (editor CLOSED first)

```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_checkout.py other
powershell -ExecutionPolicy Bypass -File C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_launch.ps1 -AsMe
```

Editor console:

```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/open_stage_root.py" C:/scratch/d1/cor/publish/sequences/sc_02/sc_02_scene.usda
Theatre.Sync.Status
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_try_write.py"
```

Expect:
- A persistent red notice: "This scene is open READ-ONLY: it is checked out by Ada Lovelace on WS-OTHER since
  2026-11-20 09:15:00 UTC. Nothing you change will be saved." No upgrade offer.
- A red badge at the top of the viewport: "READ-ONLY - checked out by Ada Lovelace on WS-OTHER since ...".
- Status: `managed, READ-ONLY (other_user), unit cor/scene/sc_02, session <32 hex>`.
- d1_try_write: `[d1] REFUSED as expected: True` (the agent path's write guard).

Then by hand, and paste the LogTheatreSync / LogTemp lines:
1. Set Design: move any prop, press Save. Expect `REFUSED: SaveStage - this scene is open READ-ONLY: it is checked out
   by Ada Lovelace ...` (at most once a minute, also from autosave).
2. Enter any shot, then leave it (back to scene view). Expect both to work (leaving a read-only shot swaps the layers in
   memory and saves nothing).
3. Timeline: add a shot (or rename one) and apply. Expect the apply refused: `REFUSED: UTheatreTimeline::ApplySceneDraft
   (shot edits) - this scene is open READ-ONLY ...`; the draft stays pending (Discard it).
4. Click a different take. Expect `REFUSED: TheatreSceneData::SaveShot (scene data) ...` (the format-3 save).

With Theatre STILL OPEN, in PowerShell:

```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_inspect.py
```

Expect `session.json` with this Theatre's pid, `"access":"readonly","reason":"other_user"`, and
`launcher view: state=open ...; session_open=True`.

Close Theatre (X): no save prompt (nothing here may be saved). Run d1_inspect again. Expect `state=closed_clean` and a
`sessions/<id>.clean` marker with `"deps_written":false`.

## Block 3: no identity (Theatre not started by the launcher) -> READ-ONLY

```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_checkout.py mine
powershell -ExecutionPolicy Bypass -File C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_launch.ps1
```

Editor console:

```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/open_stage_root.py" C:/scratch/d1/cor/publish/sequences/sc_02/sc_02_scene.usda
Theatre.Sync.Status
```

Expect: READ-ONLY notice "Theatre does not know who is signed in. Start Theatre from the launcher to edit a scene that
is managed by show sync."; badge "READ-ONLY - not signed in (start Theatre from the launcher)"; Status identity
`(no MVL_COGNITO_SUB) / (no MVL_MACHINE_ID)`, reason `no_identity`. Close Theatre (X).

## Block 4: checked out by you, launched with the session marker -> writable, save prompt, deps.json, marker

```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_checkout.py mine
powershell -ExecutionPolicy Bypass -File C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_launch.ps1 -AsMe -WithMarker
```

Editor console:

```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/open_stage_root.py" C:/scratch/d1/cor/publish/sequences/sc_02/sc_02_scene.usda
Theatre.Sync.Status
Theatre.Sync.Prepare
```

Expect: NO read-only notice; a green badge "Checked out by you since 2026-11-20 09:15:00 UTC"; Status `WRITABLE
(held_by_you)`, `session d1runsheet01` and `marker argument: d1runsheet01 in C:/scratch/d1/.../sc_02`; Prepare writes
`.../sc_02/.theatre_sync/deps.json`. In PowerShell (Theatre open): d1_inspect shows `session_id":"d1runsheet01"`,
`state=open`, `deps.json: unit=cor/scene/sc_02 ... stale files now: none`.

Then: Set Design, move a prop, do NOT save. Do not touch the timeline (takes, shots) in this block. Close Theatre (X).
Expect a dialog "sc_02 has unsaved changes. Unsaved changes are NOT uploaded when the scene is checked in - only what is
saved to disk is. Save before closing?" Answer **Yes**. Then:

```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_inspect.py
```

Expect `state=closed_clean`; marker `sessions/d1runsheet01.clean` with `"save_prompt":"saved"`, `"deps_written":true`;
`deps.json` regenerated at close, `stale files now: none`.

## Block 5: the lock is broken WHILE Theatre is open

```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_checkout.py mine
powershell -ExecutionPolicy Bypass -File C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_launch.ps1 -AsMe
```

Editor console:

```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/open_stage_root.py" C:/scratch/d1/cor/publish/sequences/sc_02/sc_02_scene.usda
```

Green badge. Now, with Theatre open, in PowerShell:

```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_checkout.py broken
```

Expect within ~2 s: a persistent red notice "Your lock on sc_02 was broken by Ada Admin: d1 run sheet test. You can
keep saving, but your changes will be moved to .orphaned when Theatre closes and will NOT be published."; the badge
turns red "LOCK BROKEN by Ada Admin - what you save will NOT be published"; LogTheatreSync `lock LOST while open
(lock_broken)`. Saving still works (by design, doc 111 section 12: locking now would only lose unsaved work). Move a
prop, close Theatre (X): the dialog says the lock was broken and saved work goes to .orphaned. Answer **No**. d1_inspect:
marker `"save_prompt":"discarded"`.

## Block 6 (optional): a lock broken BEFORE opening, and a read-only fetch

```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_checkout.py broken
powershell -ExecutionPolicy Bypass -File C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_launch.ps1 -AsMe
```

Open the copy (open_stage_root line above). Expect READ-ONLY: "your lock was broken by Ada Admin (d1 run sheet test).
Nothing you change is saved; ...". Close; repeat with `d1_checkout.py readonly`: "it was fetched read-only. Check it
out from the launcher to edit it."

## Block 7 (optional): two Theatres on one scene

With `d1_checkout.py mine`, launch `d1_launch.ps1 -AsMe` TWICE and open the copy in both. Expect the second one
READ-ONLY: "another Theatre on this machine has it open. (pid N)", and `session.json` still naming the first.

## Block 8: VIEWING a read-only scene writes no file into it (show sync, then newer format)

Any file that appears in a read-only synced tree is a local edit to show sync's scan (it blocks refreshes and
orphaning). `d1_tree_hash.py` lists every file under the copy (sha256), before opening and after viewing;
`.theatre_sync/` is left out (Theatre's own session files, excluded from the scan too). The Python tests
first, editor CLOSED, PowerShell:

```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_checkout.py other
cd C:/dev/python/theatre_py; C:\Python\Python313\python -m pytest tests/test_read_only_viewing.py -q -p no:cacheprovider
powershell -ExecutionPolicy Bypass -File C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_launch.ps1 -AsMe
```

Expect: 21 passed.

Editor console (one block):

```
Automation RunTests Theatre.Sync
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_tree_hash.py" snapshot
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/open_stage_root.py" C:/scratch/d1/cor/publish/sequences/sc_02/sc_02_scene.usda
```

Expect: `Theatre.Sync.ReadOnlyScene.SkyBakeWritesNothing` passes with the three block-1 tests; `[d1] snapshot: N files`;
the READ-ONLY notice and badge (Ada Lovelace).

Then by hand, the viewing tour (paste any Python error / `REFUSED` / `refusing` line it logs):
1. Shot Design (scene view); play a few seconds.
2. Enter a shot; play and scrub. 3. Leave it (back to the scene view). 4. Set Design. 5. Shot Design again.
6. Set Design: move a prop and wait one autosave interval (Project Settings > Theatre, default a few minutes). Expect
   NO autosave countdown card (a read-only scene cannot be saved, so none is offered); the toolbar Save badge may
   still show unsaved changes (they are in memory only).

Expect: no error on any step. In particular step 1 / 5 log no `save_layer: ... is open read-only` and no
`enter_shot_design` failure. Then:

```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_tree_hash.py" compare
```

Expect `[d1] TREE UNCHANGED (N files)`, N as at the snapshot. A `TREE CHANGED` line names each file Theatre wrote:
paste them all. (Before this change, step 1 rewrote `sc_02_scene_manifest.usda`.)

Close Theatre (X). Now the same on a NEWER-FORMAT copy (slice A0's read-only, no show sync). Editor CLOSED,
PowerShell:

```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_checkout.py clear
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_tree_hash.py stamp-newer
powershell -ExecutionPolicy Bypass -File C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_launch.ps1 -AsMe
```

Expect `[d1] sc_02_master.usda stamped scene format 99`. Editor console (one block):

```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_tree_hash.py" snapshot
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/open_stage_root.py" C:/scratch/d1/cor/publish/sequences/sc_02/sc_02_scene.usda
```

Expect the persistent red notice "This scene was made with a newer Theatre (format 99, this build reads up to 3). It
is open READ-ONLY ..."; no badge (not managed). Repeat the viewing tour, steps 1 to 6. Expect: step 3 LEAVES the shot
(before this change it failed with `exit_shot: refusing to write: this sequence is scene format 99`), step 1 / 5 enter
Shot Design with no `create_clip_layer: refusing to write` error, no autosave card. Then:

```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_tree_hash.py" compare
```

Expect `[d1] TREE UNCHANGED (N files)`. Close Theatre (X), then in PowerShell:

```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_tree_hash.py stamp-restore
```

Expect `[d1] sc_02_master.usda restored byte for byte`.

Not covered here: Theatre's own Open (which adds the default light rig and bakes its sky image next to master) only
opens the launch scope, so this copy is opened with `open_stage_root.py`; the sky bake's read-only skip is covered by
`Theatre.Sync.ReadOnlyScene.SkyBakeWritesNothing` above.

## Block 9: restore (editor CLOSED)

```
C:\Python\Python313\python C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_setup.py restore
```

Expect `RESTORE OK` (the scratch copy deleted; `cor/Content/sequences/sc_02` byte-identical to its block-0 backup,
restored first if anything changed). The Prepare report from block 1 (`.../Saved/Theatre/Sync/cor_sc_02_deps.json`,
path in its log line) is a harmless leftover; delete it if you like.

Paste: every LogTheatreSync line, the REFUSED lines, the d1_inspect outputs, and a screenshot of each badge.
