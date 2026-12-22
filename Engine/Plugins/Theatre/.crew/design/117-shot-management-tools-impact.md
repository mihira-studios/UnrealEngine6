# 117 - Shot-management tools under multi-user sync and scene format 3

Status: BUILT for scene format 3 in Theatre 4.0.0 (2026-11-19), except the read-only gates and a few hardening items listed
in section 6. Updated 2026-11-20 to match Theatre 4.0.0.
Rewritten from the 2026-11-13 research report (unreal-engineer). The original line numbers are gone because the files moved;
claims below were checked against source on 2026-11-20.

Inputs: docs 110 (brief), 111 (store and locks), 112 (scene format 3), 113 (previz), 115 (slice plan; sections 15, 16, 20, 21
carry the rulings and the build notes), 116-c2-read-path-research.

Slice names in plain words:

- **C1** = the uasset exporter and the 2 -> 3 upgrade wiring.
- **C2** = loading and saving the timeline from USD, with one save function (USD first, then the uasset copy).
- **D1** = read-only mode and the session in Theatre (checkout file, gates, badge, close prompt). **Not built.**
- **A3** = the Python scene-data core (`utils/scene_data.py`).

---

## Summary

1. **Shot structure edits work on format-3 scenes.** Add, delete, rename, duplicate, move and resize go through
   `UTheatreTimeline::ApplySceneDraftToSceneData`. The format-2 body of `ApplySceneDraft` is untouched.
2. **The playlist is the one commit point.** The pure planner `TheatreSceneData::PlanShotStructureApply` orders the steps:
   additive steps first, then the clips-layer playlist, then deletions. All-or-nothing: a failed step undoes the earlier
   ones in reverse and the draft is kept.
3. **Sidecar record handlers exist**: `create_shot_record`, `copy_shot_record`, `move_shot_record`, `remove_shot_record`, and
   `write_shot_records(remove=)`. All are `THEATRE_AGENT_REFUSED`. Duplicate gives new shot, take and section ids. Rename
   keeps them.
4. **A windowless shot folder is not a shot** (lead ruling 2026-11-13). A deleted shot no longer comes back.
5. **Split is refused** on a scene stored in USD.
6. **`BeginSceneDraft` bug and `Theatre.Shot.Create` bug are fixed.**
7. **Still open:** `Theatre.RebuildSceneClips` and `Theatre.RepairShotCameras` (being changed to refuse on format-3 scenes,
   in progress for 4.0.1), the read-only gates (D1), `create_shot`'s environment-variable path, agent access to the shot
   file tools, and a rename's links from outside the folder.

---

## 1. How the tools are built

All shot-structure edits go through one in-memory **scene draft** on `UTheatreTimeline`.

- **Editing.** Edits change the shot list and lengths in memory only. Each edit opens the draft with `BeginSceneDraft`, and
  the timeline previews it through `MapSceneDraftTime`.
- **Leaving the scene view** is blocked while a draft exists (`CanLeaveCurrentShot`).
- **Apply** is `ApplySceneDraft`. For a scene built from scene data it calls `ApplySceneDraftToSceneData` (section 2).
  For every other scene the format-2 body runs as before: create copies and new shots (folders, then uassets), re-write
  each resized shot, rebuild the clip playlist once, save the scene uasset, delete removed shots' uassets and renamed
  shots' folders.
- **Discard** (`DiscardSceneDraft`) restores the snapshot.
- **Undo.** There are no `FScopedTransaction`s in these paths, and every Python call suppresses `GUndo`. **The draft is the
  undo.** After Apply nothing undoes. Do not wrap Apply in a transaction: `ForceDeleteObjects` clears undo references to
  deleted shots.

### 1.1 Operations, and what each does now

| Operation | UI entry | Python handlers | Format-2 effect (unchanged) | Format-3 effect (as built) |
|---|---|---|---|---|
| **Add** | "+" on the scene row, `SNewShotDialog`; console `Theatre.Shot.Create` | `add_shot_clip(update_playlist=False)` -> `create_shot`, `flatten_stage_for_clip`, camera bake | Creates the folder, shot root, lay, edits and clip; creates and saves the shot uasset | Same files, then `create_shot_record` (an id, ActiveCamera), then the playlist. The uasset is a refresh after USD, never a step that can fail Apply |
| **Duplicate** | Shot menu; name `<name>-<n>` | `duplicate_shot_files`, then the playlist | Copies every file in the folder; renames shot-named files and re-points links in `.usda` files only; `DuplicateObject` for the uasset | Same file copy, then `copy_shot_record`: new shot id, new take ids, new section ids, paths re-pointed by the same renaming rule |
| **Rename** | Shot menu | `duplicate_shot_files`, playlist, `delete_shot_files` | A copy, then a delete. Never a move | Copy files, `move_shot_record` (**ids kept**, one save), playlist, then `delete_shot_files` of the old folder |
| **Delete** | Shot menu | playlist without the shot | Folder stays on disk; shot uasset force-deleted | Playlist without the shot, then `remove_shot_record`. The folder stays and is not a shot (no window). The name stays blocked on this machine while the folder exists |
| **Move earlier / later** | Shot menu | playlist (`regenerate_manifest=False`) | Clips only | Same; the sidecar is not touched (order is derived from the windows) |
| **Resize** | Drag a block's end | `add_shot_clip(update_playlist=False)` | Re-writes the shot root, re-flattens the whole clip, camera bake | Same, as `ResizeShotFiles`; frames are derived, nothing in the sidecar changes |
| **Split** | Compiled out (`THEATRE_SHOT_SPLIT_UI 0`) | `split_shot_files` does not exist | Withheld | **Refused** (`RefuseShotSplit`), always, on a scene stored in USD |
| **Leave a shot** | Scene button | `exit_shot` | Saves edits, rewrites the clip and playlist | Unchanged; no sidecar write |
| **Rebuild all clips** | console `Theatre.RebuildSceneClips` | `add_shot_clip` with the playlist upsert | Every shot root, clip and playlist | **Unchanged, and unsafe on format 3** (section 5, risk 9) |
| **Repair shot cameras** | console `Theatre.RepairShotCameras` | `add_shot_clip` (upsert) | Scans `/Game/sequences/{seq}` uassets | **Unchanged, and unsafe on format 3** |
| **Close with a pending draft** | app close, `FTheatreSceneDraftCloseGuard` | as Apply | as Apply | as Apply |

Not shot management but on the same save path: take add, remove and activate (`SaveShot`), `AddPrimToCurrentShot`,
`SyncMissingPrimsToShot`.

---

## 2. Apply at format 3

`PlanShotStructureApply(SavedOrder, Draft)` returns a plan, or a refusal with no steps. A refusal happens for a split, a
repeated shot name, a shot renamed twice or renamed and also kept, and a copy or rename of a shot that is not saved.

**Before the commit point (additive only).** In this order:

1. Shot files, in draft order: `CreateShotFiles` for a new shot, `CopyShotFiles` for a copy or rename (copied under the new
   name).
2. Records: `CreateRecord` for a new shot, `CopyRecord` for a copy. A copy reads its source's record, which a later move may
   remove, so copies come first.
3. `MoveRecord` for every rename.
4. `ResizeShotFiles`, in draft order. A copy or rename starts at its source's saved length.

**The commit point.** The playlist (`UTheatreStatics::RebuildSceneClips` with the draft's shot names, in order). If it
fails, every step done is undone in reverse (`UndoShotStep`: delete files, remove a created or copied record, move a record
back, restore the old length), and the saved playlist is written again over the restored files. The draft stays.

**After the commit point (deletions only).** Per saved shot that left the draft: `RemoveRecord`, then `DeleteShotUasset`.
Per rename: `DeleteShotFolder` of the old folder, then `DeleteShotUasset` of the old name. Failures are reported and the edit
stands. The uasset deletions are skipped while the uasset refresh is held (the uasset may hold data USD lacks).

After the commit point C++ re-reads every created shot from the sidecar (`ReloadShotsFromSceneData`) and carries take ids
(`CarrySceneDataIds`: new ids from `copy_shot_record` for a duplicate, kept for a rename), then refreshes the uassets.

A crash on either side of the playlist leaves inert extras, never a broken scene, because an unwindowed shot is not a shot.
Two cases to know:

- **A rename moves its record before the playlist** (the writer refuses one shot id in two records). A crash between the two
  leaves the old name in the playlist with no record. (Implementer decision, doc 115 section 21.)
- **A failed step in the additive phase rolls back; a failed deletion does not.**

### 2.1 Sidecar record handlers

- `create_shot_record(stage_path, shot, active_camera=None)` creates an empty record with a new id.
- `copy_shot_record(stage_path, src, dst)` returns `{written, id, revision, take_ids, section_ids}`. The two maps are old
  id -> new id. Paths into the source folder are re-pointed with `scene_data.shot_path_remapper`, which **imports
  `duplicate_shot_files`' own renaming rule**, so there is one rule for files and for the records that point at them.
- `move_shot_record(stage_path, old, new)` moves the record in **one save**, keeping every id. Calling it with the names
  swapped moves it back (the undo).
- `remove_shot_record(stage_path, shot)` removes the record. The editor calls it after the playlist no longer names the shot.
- A `write_shot_records(..., remove=)` call lets one save delete a record and write another whose id it carries.
- All refuse below format 3 (`SceneDataError`) and above this Theatre's format (`UnsupportedSceneFormatError`).

### 2.2 Name rules at format 3

`GetShotNameTakenReason` (`TheatreTimeline.cpp`) now:

- refuses a name whose **sanitised leaf** equals another shot's (`sh010-1` vs `sh010_1`: "stored under the same key as the
  shot ..."), before any file is copied. The leaf rule is `TheatreSceneData::SanitisedShotLeaf`, a twin of theatre_py's
  `sanitise_leaf`: every character other than A-Z a-z 0-9 `_` becomes `_`, a leading digit gets a `_` prefix, empty =
  `prim`;
- still refuses a name whose folder exists (a deleted shot's folder, "so the name can't be used again");
- **no longer consults `/Game` uassets** at format 3 (they are an unsynced copy, so the same scene used to accept a name on
  one machine and refuse it on another).

### 2.3 `Theatre.Shot.Create <shot> <frames>`

Fixed. It refuses while the scene has unapplied edits (it used to apply any unrelated draft), converts N frames to
`(N - 1) / fps` seconds because `DraftAddShot` stores `round(seconds x fps) + 1` frames, and its help example is `sh0010`.
The fix shows at format 2 as well.

---

## 3. What a shot operation does to the folder, for sync

This section is unchanged in substance. It is how the launcher's scan and diff (doc 111 sections 9.2-9.3) will see each
operation. The store is **not wired to Theatre in 4.0.0** (doc 115 sections 20-21), so none of it has run against a store.

| Operation | Manifest diff | Upload cost |
|---|---|---|
| Add | adds | small |
| Duplicate | adds the whole folder | small: identical bytes deduplicate; only relinked `.usda` files and the clip are new blobs. Doubles disk on every machine that materialises the scene |
| Rename | deletes the whole old folder, adds the whole new one | small (dedup). Shows as N deletes + N adds, never a move. Files the `rmtree` cannot delete (memory-mapped `.usdc`) are left behind and **would be checked in as orphans** (unverified how often) |
| Delete | no file change except the clips layer and manifest | small. The folder is kept, so every user fetches it forever; history is append-only with no collection in v1 |
| Resize | shot root, **whole clip**, clips, manifest | the clip is re-flattened (megabytes per shot), a new blob each time |
| Shot exit | edits, shot root, clip, clips, manifest | the clip is re-flattened on every exit. Whether the flatten is byte-stable is **unverified**; if not, every visited shot uploads a new clip on every check-in |

Anim takes in the shot's `takes/` folder: duplicate copies them with the shot, rename moves them to the new path, delete
leaves them. Anything outside Theatre that writes anim takes by shot name will write into the **old** name after a rename and
re-create `{old}/takes/...` with no shot root (not a shot, checked in as an orphan). The Maya bridge (doc 116) identifies
shots by name but never writes into `sequences/`, so it is not affected as written. Studio export tooling is unverified.
No change to anim takes was made (lead ruling, doc 115 section 12).

---

## 4. Read-only gating (D1, not built)

What exists today is the newer-format lock (slice A0), C2's own locks, and `RefuseShotStructureEdit`. That function refuses a
shot structure edit on a scene built from scene data when the scene's data may not be saved (format 3 not this session's
format, theatre_py not writing it, the sidecar missing) or its stage is read-only, and on a format-3 sequence whose timeline
was loaded from the uasset. It is called by every `Draft*` function and by Apply, so a draft cannot be built that Apply must
refuse.

What does **not** exist, because nothing reads `checkout.json` yet:

1. The single predicate `UTheatreTimeline::CanEditScene(FText*)` keyed on the opened stage, and its UI bindings on the shot
   menu, edge-drag resize, "+" Add Shot and Apply.
2. A close guard that discards silently on a read-only scene (today a read-only user can still be offered Apply).
3. The Python `write_guard` checkout test, and `create_shot` / `update_master_clips` calling it themselves.
4. **A viewing-only way out of a shot.** `enter_shot` is exempt from the write guard and `exit_shot` is not, so on a
   read-only scene `ExitToSceneView` fails and keeps the user in the shot. This trap exists today for newer-format scenes.
   It has not been run (unverified).
5. Ungated uasset saves and `ForceDeleteObjects` on a read-only format-2 scene (`WriteSceneAsset`,
   `CreateNewShotAsset`, `CreateDuplicateShotAsset`).

---

## 5. Risks, with status

| # | Risk | Status in 4.0.0 |
|---|---|---|
| 1 | `BeginSceneDraft` held a pasted copy of `LoadShot`'s body, so every draft edit entered shot 1 and reverted | **Fixed 2026-11-13** (main agent). The pasted block is gone. `RefreshCameraBodyVisibility` moved into `LoadShot`. No automation test covers drafts |
| 2 | Deleted shots resurrect under format 3 | **Fixed.** A shot folder with no window is not a shot (`SHOT_FOLDER_NOT_IN_SCENE`; a sidecar record for it reads `REGISTRY_SHOT_NOT_IN_SCENE`). The code names differ from the ones this report proposed. `PLAYLIST_STALE` (window length differs from the shot root) was **not built** |
| 3 | Rename and duplicate lose scene data | **Fixed** (section 2.1) |
| 4 | A read-only user is trapped in a shot | **Open** (D1, section 4) |
| 5 | No read-only gate on drafts | **Partly fixed** (`RefuseShotStructureEdit`). Close guard and UI bindings open (section 4) |
| 6 | Writes into the wrong sequence: `create_shot` builds its path from `PROJECTS_ROOT_DIR` / `MVL_SCOPE` and `add_shot_clip` passes `scn_path.parts[0] + scn_path.parts[1]`; the model is keyed on `MVL_SCOPE` while the stage may be another scene | **Open.** Both still true in source (`create_shot.py:28-30`, `add_shot_clip.py:57`; `TheatreTimeline.cpp` reads `MVL_SCOPE` throughout). Add and resize use `create_shot`. Correct only when the projects root is one folder below a drive root |
| 7 | Agents can `rmtree` a shot: `delete_shot_files`, `duplicate_shot_files`, `rebuild_scene_clips`, `add_shot_clip`, `create_shot`, `update_master_clips`, `exit_shot` are unscoped and not `THEATRE_AGENT_REFUSED` | **Open.** Only the four new record handlers are agent-refused. `delete_shot_files` still does not check that the shot has left the playlist. `theatre_tools.json` was not touched. Whether Jeeves binds unscoped tools is unverified |
| 8 | Apply is not atomic and a crash gets checked in | **Fixed at format 3** by the playlist-as-commit-point order and the all-or-nothing rollback. A "Clean up" report listing unwindowed folders was **not built**; they show in `get_scene_data` problems and the "things to check" notice |
| 9 | The legacy playlist upsert shifts windows by shot index (`AddShotClipFor`, used by `Theatre.RebuildSceneClips` and `RepairShotCameras`); `RepairShotCameras` iterates stale uassets; `create_shot` re-creates a deleted shot's folder | **Open. Being changed to refuse on format-3 scenes (in progress, 4.0.1).** Until then, do not run either command on a format-3 scene: with the uasset refresh held a deleted shot's uasset survives and Repair can put it back in the playlist |
| 10 | A sanitised-name collision fails after the copy | **Fixed** (section 2.2) |
| 11 | Rename breaks links from outside the old folder, then blocks check-in with a missing-file message | **Open.** No scan-and-warn was added (doc 115 section 21 lists none). Route `source_shot` cross-shot references unverified |
| 12 | Name availability depends on the machine's `/Game` uassets | **Fixed at format 3** (section 2.2) |
| 13 | Large-file churn from rename (copy then delete) and clip re-flattening | Unmeasured; see section 3 |
| 14 | `Theatre.Shot.Create` problems | **Fixed** (section 2.3) |
| 15 | Doc 112's save-path list was stale and incomplete | Moot: the structure edits are covered by `ApplySceneDraftToSceneData`; doc 112 was rewritten |
| 16 | `TimeOffset` (anim take) is missing from doc 112's inventory | Unchanged: it lives in the uasset only. Split, which needed it, is refused |

---

## 6. What was built, against what this report proposed

| Proposal | Result |
|---|---|
| Fix-now slice: restore `BeginSceneDraft` | Done by the main agent 2026-11-13 |
| `copy_shot_record`, `move_shot_record`, `remove_shot_record`, agent-refused | Done, plus `create_shot_record`. They take `(stage_path, shot names)`; there is no `path_map` argument |
| `duplicate_shot_files` returns its old-to-new map, the C++ copy of the rule removed | **Not done as written.** The record side imports the Python rule. A C++ copy of the renaming rule still exists (`TheatreTimelineShotFolders::RetargetIntoShotFolder`), used to re-point the in-memory shot |
| `create_shot` takes the sequence directory | Not done (risk 6) |
| `AddShotClipFor` callers switch to `update_playlist=False` plus one rebuild | Done for Apply (`add_shot_clip(update_playlist=False)` per shot, one `RebuildSceneClips`). Not done for the two console commands |
| Mark the shot file tools `THEATRE_AGENT_REFUSED`, regenerate `theatre_tools.json` | Not done (risk 7) |
| `delete_shot_files` refuses a shot still in the playlist | Not done |
| Apply reordered, playlist as commit point | Done |
| `IsShotNameFree` checks the sanitised-leaf collision | Done (in `GetShotNameTakenReason`) |
| Scan and warn on links into the old folder before a rename | Not done |
| A "Clean up" report | Not done |
| Fix `Theatre.Shot.Create` | Done |
| Declare split out of format-3 v1 and make `DraftSplitShot` unreachable | Declared; `DraftSplitShot` is not removed but **refuses** (`RefuseShotSplit`) |
| C1: export only the scene uasset's `Shots` list; do not register takes of unwindowed shots | Done (`shots_not_in_scene`) |
| C1: `TimeOffset` in the export | Not done |
| C2: one save covers drafts, creation and deletion | Done through `ApplySceneDraftToSceneData` and `RefreshUassetsAfterChange` |
| C2: every `MVL_SCOPE` use switches to the stage | **Not done** (risk 6; doc 112 section 9) |
| C2: Rebuild / Repair iterate the model | Not done (risk 9) |
| C2: name availability stops consulting `/Game` | Done |
| C2: new take and section ids on duplicate | Done |
| D1 items | Not built (section 4) |

Verified on the beta run sheet (lead, 2026-11-19, cor sc_02): create, rename (same id), duplicate (sh005: 3 takes -> new
shot, take and section ids, files re-pointed to the copy), move, resize, delete. Not run: split (refused by design), a crash
between steps.

---

## 7. One-way doors and decisions

One-way, now decided:

1. **What an unwindowed shot folder means:** not a shot whenever a clips layer exists (lead ruling 2026-11-13).
2. **Shot identity:** `theatre:shot:id`, a uuid, kept on rename, new on duplicate (lead ruling 2026-11-13).
3. **Take ids on duplicate:** new ids; rename keeps them (lead ruling 2026-11-13). New section ids on duplicate is an agent
   decision.

Two-way, as built: playlist as commit point; record operations as separate handlers; split out of v1; **delete removes the
shot's record** (lossy, as format 2 deleting the shot uasset); undo is the draft; show but do not clamp sections past a
shortened end.

The questions this report asked were answered by the lead on 2026-11-13 (doc 115 section 15). Q4 was not answered as asked:
ruling 15.4 (DCC anim takes shown read-only from disk) answers the C2 read-path report, and section 12 (leave anim takes
alone) still holds. Q5 was settled by the `BeginSceneDraft` fix.
