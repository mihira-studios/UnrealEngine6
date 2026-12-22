# 118 - Retire the timeline's "+ New Take" menu; animation comes in by copy

Status: PLAN (2026-11-13). Lead rulings below; not built. Agents never build.

## Lead rulings 2026-11-13
1. GenAnim (marks) and Waypoint takes are no longer created anywhere (characters, props and cameras).
2. Cameras lose the + too: Controller and VCam takes are made from the Camera Console.
3. Animation is never referenced from an arbitrary place: an imported file is COPIED into the shot's take folder.
4. Taking a take on or off stays on the timeline; only creating moves.
5. Existing takes added with + keep loading as they are, and are copied into the anim folder at the format-3 upgrade.
6. In the Maya folders, only files named like the export count as takes (strays are logged).

## What the code does today (verified 2026-11-13)
- The + on a prim row (`STimelineOutliner::OnAddTake`, STimelineOutliner.cpp:251) is a menu:
  - camera: Controller, VCam, Animation, Waypoint;
  - character / prop: Waypoint, Animation, GenAnim (marks);
  - plus the read-only "Found on disk" list (C2).
- The per-take + (`SOutlinerTakeRow::AddSection`, STakeRow.cpp:316) opens the file dialog of an Animation take.
- **Character / prop Animation: NOT copied.** `UTheatreAnimTake::AddSection` (TheatreAnimTake.cpp:106-132):
  - the dialog accepts any file;
  - the absolute path is stored in the shot uasset;
  - `load_skel_anim_to_layer` payloads that file from `lay` (relative only when on the same drive, else absolute).
  - A file on another machine's drive, or moved, breaks the take; under show sync no one else has it.
- **Camera Animation: converted, not referenced.** `import_camera_take` → `import_camera_animation` writes a new
  Theatre take file at `takes/<cam>/import/import_vNNN/...`. That path already meets ruling 3.
- **Animation length is never set** by `AddSection`, so those takes show 0 frames (the fix is in flight separately).
- **Bug: the Camera Console's VCam button makes a Controller take.** `SCameraConsoleTimelineBar::OnAddTakeClicked(bool bVCam)`
  ignores `bVCam`, and the viewfinder injects `UTheatreCameraTake`. Ruling 2 depends on this; the fix is in flight separately.

## Target
| Take | Created from | Stored |
|---|---|---|
| Route (character / prop / camera) | choreoGRAPH | unchanged |
| Controller, VCam (camera) | Camera Console | unchanged |
| Character / prop animation | choreoGRAPH tab: **Import animation...** | copied to `takes/<prim>/anim/vNNN/{seq}_{shot}_{prim}_anim_vNNN.<ext>` |
| Camera animation (DCC) | Camera Console: **Import animation...** | `import_camera_animation`, unchanged (already a copy) |
| GenAnim, Waypoint | nowhere | existing ones keep playing |

An imported character or prop file lands under the Maya export name, so the existing disk discovery finds it as a
take. There is one way in, and the Maya previz export (doc 119; doc 116 is superseded) later calls the same import.

## Slices
**R1 - Import by copy (theatre_py + C++), M.** New `animlib.import_anim_take(stage_path, shot, prim_path, source_file)`:
- refuses a source already inside `sequences/`, and a prim the file has no animation for;
- next free `vNNN` under `takes/<prim>/anim/`, never overwrites;
- **self-contained copy**: a skel cache often pulls in sibling files (sublayers, references, payloads). Copying one file
  breaks those relative paths silently. Rule: when the source has dependencies (`UsdUtils.ComputeAllDependencies`), write
  a flattened copy; otherwise copy the bytes. Keep the source's format (.usdc stays binary);
- records the source path, its hash and the import time in the copy's `customLayerData` (provenance; never read for loading);
- activates the new take (the prim's previous take is deactivated, as today);
- writes go through the scene lock once show sync is on (a reader cannot import);
- tests: copy, version bump, flatten case, refusals, discovered as a take afterwards.
UI: the button on the choreoGRAPH character / prop tab's take row (the tray shows the take as "anim v003 - plays as
is": no marks, never dirty, Play / Record skip it). Camera Console gets the same button, calling the existing camera
import.

**R2 - Remove creation from the timeline (C++), S.**
- Delete the + on prim rows and on take rows (`OnAddTake`, `SOutlinerTakeRow::AddSection`, `CreateTakeOfType`).
- Keep `UTheatreGenAnimTake` / `UTheatreWaypointTake` / `UTheatreAnimTake` classes: existing takes load, play, switch
  and delete. The GenAnim gate (cor sc_02 sh001 `genAnim_9d16accf`, md5 `5bc2920f`) must still pass.
- Move "Found on disk" to the prim row's right-click menu.
- Console `Theatre.Take.Create`-style twins for anything a script still needs (none known; grep first).
- Lands AFTER R1 and the Console VCam fix; otherwise there is a window with no way to make those takes.

**R3 - Format-3 upgrade step (theatre_py), S.** Part of the format 2 → 3 upgrade (doc 105 rules: backed up,
idempotent, explicit):
- every registered Animation take whose file is outside the shot folder is copied in by R1's import, and its record is
  re-pointed;
- a missing file is listed and the take kept as a broken record (never dropped);
- old-format fixture test.

## Open / risks
- **Cast list:** doc 116 says Maya-animated characters are not choreoGRAPH-cast. They still need a tab to import into.
  Proposed: every character / prop in the shot gets a tab; casting stays about simulation. Lead to confirm when R1 lands.
- **Big caches:** flattening a large skel cache duplicates its size on disk and on the sync server. Accepted cost of
  ruling 3. Byte-copy when there are no dependencies keeps it the same size as the source.
- **Undo:** an import writes files; Ctrl+Z deactivates the take but does not delete the copy (versions are never
  deleted by undo, same as recordings).
