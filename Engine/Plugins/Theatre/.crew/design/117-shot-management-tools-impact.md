# 117 - Shot-management tools under multi-user sync and scene format 3

Status: RESEARCH (unreal-engineer, 2026-11-13). No code was changed. Nothing here is a lead ruling. Every claim was
checked by reading source on 2026-11-13. Nothing was built or run, so every behaviour below is "by reading the code";
anything that needs a run to confirm is marked **UNVERIFIED**.

Inputs: docs 110 (brief), 111 (store and locks), 112 (scene format 3), 113 (previz pins), 115 (slice plan, sections 9
and 12), 116-c2-read-path-research (the C2 read half, written today in parallel). Docs 115 and 116-c2 were not edited.

Slice names used below, in plain words:

- **C1** = the uasset exporter and the 2 -> 3 upgrade wiring (Unreal).
- **C2** = loading and saving the timeline from USD, with one save function (USD first, then the uasset copy).
- **D1** = read-only mode and the session in Theatre (checkout file, gates, badge, close prompt).
- **A3** = the Python scene-data core (`utils/scene_data.py`, already written).

---

## Summary

1. **The scene-edit tools are broken in the current source, independent of sync.** `BeginSceneDraft` contains a pasted
   copy of `LoadShot`'s body. The first edit of any non-empty scene enters shot 1 and then reverts the edit (section 4,
   risk 1). Fix this first. The lead should check whether the build in use has it.
2. **Deleted shots come back under format 3.** Delete keeps the shot folder on disk. The format-3 shot list is derived
   from folders, and A3's `derive` appends every folder that has no playlist window. The C2 read mapping adopts that
   rule, so every deleted shot reappears (risk 2).
3. **Rename and duplicate have no sidecar path.** Only a per-shot `write_shot_data` exists. Without a copy/move record
   step, a renamed or duplicated shot loses its take names, sections, inactive takes and waypoint paths (risk 3).
4. **In a read-only scene the user cannot leave a shot.** `enter_shot` is exempt from the write guard but `exit_shot` is
   not. This already happens today for newer-format scenes (slice A0), and D1 will extend it to every scene the user
   has not locked (risk 4).
5. **Nothing gates the scene draft.** A read-only user can build a full draft, and the close prompt then offers "Apply"
   (risk 5).
6. **Shot files can be written into the wrong sequence.** `create_shot` builds its path from environment variables and
   from the first two parts of the scene path, not from the opened scene (risk 6).
7. **Agents can delete shot folders.** `delete_shot_files` is in `theatre_tools.json` and is not agent-refused (risk 7).
8. **Proposed changes:**
   - add one new medium slice, "shot management on format 3";
   - add one small "fix now" slice;
   - add concrete items to C1, C2 and D1;
   - one-way doors: the delete semantics and a shot id in the sidecar (section 6).

---

## 1. Inventory

### 1.1 How the tools are built today

All shot-structure edits go through one in-memory **scene draft** on `UTheatreTimeline`
(`TheatreTimeline.h:401-510`).

- **Editing.** Edits change the shot list and lengths in memory only. Each edit opens the draft with `BeginSceneDraft`,
  and the timeline previews the draft through `MapSceneDraftTime`.
- **Leaving the scene view.** While a draft exists, the scene view cannot be left (`CanLeaveCurrentShot`).
- **Apply** (`ApplySceneDraft`, `TheatreTimeline.cpp:1942-2284`) writes in four steps:
  1. create copies and new shots (folders, then uassets);
  2. re-write each resized shot;
  3. rebuild the clip playlist once;
  4. save the scene uasset, then delete the uassets of removed shots, and the folders of renamed shots.
- **Discard** (`DiscardSceneDraft`, 2286-2317) restores the snapshot.
- **Undo.** There are no `FScopedTransaction`s anywhere in these paths, and every Python call suppresses `GUndo`
  (`TheatreStatics.cpp:1331, 1401, 1420`). **The draft is the undo.** After Apply, nothing undoes.

### 1.2 Inventory table

Abbreviations: **SR** = shot root `{seq}/{shot}/{seq}_{shot}.usda`; **lay/edits** = `{shot}/lay/layout/vNNN/...`;
**clip** = `{shot}/clip/{seq}_{shot}_clip.usda`; **clips** = `{seq}_scene_clips.usda` set1; **manifest** =
`{seq}_scene_manifest.usda`; **shot uasset** = `/Game/sequences/{MVL_SCOPE}/{MVL_SCOPE}_{shot}`; **scene uasset** =
`.../{MVL_SCOPE}_master`.

| Operation | UI entry point | C++ path | Python handler(s) | What it writes today |
|---|---|---|---|---|
| **Add shot** | "+" on the scene row (`STakeRow.cpp:600`) -> `SNewShotDialog.cpp:182`; console `Theatre.Shot.Create` (`TheatreEditor.cpp:2101-2117`); `UTheatreScene::AddShot` (`TheatreScene.cpp:10-32`) | `DraftAddShot` (`TheatreTimeline.cpp:987-1033`). Apply step 1: `CreateNewShotAsset` (907-985) -> `UTheatreStatics::UpdateShotClip(bUpdatePlaylist=false)` (`TheatreStatics.cpp:1319-1340`) | `add_shot_clip(update_playlist=False)` (`add_shot_clip.py:191-267`) -> `create_shot` (`create_shot.py:21-85`) + `flatten_stage_for_clip` + `bake_active_camera_to_clip` + `key_shot_overrides`. Then `rebuild_scene_clips` (`rebuild_scene_clips.py:12-108`) | **Creates** the shot folder, SR, lay, edits and clip. Rewrites clips and manifest. **Creates and saves** the shot uasset (`TheatreTimeline.cpp:976`, ungated). Saves the scene uasset (`WriteSceneAsset`, 768-775, ungated). If the playlist write fails, `delete_shot_files` removes what was made |
| **Duplicate** | Shot menu "Duplicate Shot" (`STimelineShotSection.cpp:521-528`) -> `STakeRow.cpp:822` | `DraftDuplicateShot` (1774-1841), named `<name>-<n>`. Apply: `CreateDuplicateShotAsset` (1533-1656) | `duplicate_shot_files` (`duplicate_shot_files.py:10-75`), then `rebuild_scene_clips(regenerate_manifest=True)` | **Copies every file** in the source folder (`shutil.copy2`, line 60): takes of every version, Route/GenAnim `.usdc` bake caches, anim takes and the clip. It renames shot-named files and re-points links in `.usda` files only (64-69). Rewrites clips and manifest. **Creates** the shot uasset with `DuplicateObject` (1599): the take UObjects come along with their section GUIDs, and file paths are re-pointed by a C++ copy of the renaming rule (1614-1634). Ungated save (1647) |
| **Rename** | Shot menu "Rename Shot" (`STimelineShotSection.cpp:493-499`) -> `SRenameShotDialog.cpp:153` | `DraftRenameShot` (1695-1772), which uses a stand-in copy. Apply: `CreateDuplicateShotAsset` under the new name, then `DeleteShotFilesAndAsset` on the old shot (2161-2171) | `duplicate_shot_files`, `rebuild_scene_clips`, `delete_shot_files` (`delete_shot_files.py:179-239`) | **A copy, then a delete. Never a move.** <ul><li>Copies the whole folder under the new name.</li><li>Rewrites clips and manifest.</li><li>`rmtree`s the old folder. Locked files are left behind and reported, not raised (230).</li><li>Deletes `{proj_root}/{proj}/.theatre/snapshots/{MVL_SCOPE}__{stem}.json`, which is **outside the sequence** (`scene_snapshot.py:524-534`).</li><li>Creates the new uasset and force-deletes the old one.</li><li>Links from files **outside** the old folder are not re-pointed (`TheatreTimeline.h:444-447`).</li></ul> |
| **Delete** | Shot menu "Delete Shot" (`STimelineShotSection.cpp:530-536`) -> confirm (`STakeRow.cpp:793-807`) | `DraftDeleteShot` (1414-1453). Apply step 4: `ObjectTools::ForceDeleteObjects` (2173-2177) | `rebuild_scene_clips` without the shot | Rewrites clips and manifest. **The shot folder stays on disk, untouched**, takes included (comment at 2159-2160). The shot uasset is **force-deleted**, ungated. The shot's name can never be used again on this machine (`GetShotNameTakenReason`, 848-856) |
| **Reorder / move** | Shot menu "Move Earlier/Later" (`STimelineShotSection.cpp:470-488`) -> `STakeRow.cpp:773` | `DraftMoveShot` (1372-1412) | `rebuild_scene_clips(regenerate_manifest=False)` for a pure move (`TheatreTimeline.cpp:2136`) | Rewrites clips only. Saves the scene uasset (ungated) |
| **Resize** (trim or extend; only the end moves, start stays 1001) | Drag a shot block's end (`STimelineShotSection.cpp:204/275/292` preview) -> `STakeRow.cpp:880` | `DraftResizeShot` (1455-1493). Apply step 2: `UpdateShotClip` per resized shot, then `SaveShot` (2036-2072) | `add_shot_clip(update_playlist=False)` -> `create_shot` (re-sets SR `endTimeCode`), re-flatten (the clip is trimmed to the window, `flatten_stage_for_clip.py:13`), camera bake. Then `rebuild_scene_clips(regenerate_manifest=True)` | Rewrites SR, the **whole clip** (re-flattened), clips and manifest. Saves the shot uasset (gated by `SaveShot`, `TheatreShots.cpp:390-400`) and the scene uasset (ungated). Take files are never touched. On failure it re-runs `add_shot_clip` with the old length (2054-2060) |
| **Split / cut** | Shot menu "Split at Playhead": **compiled out** (`THEATRE_SHOT_SPLIT_UI 0`, `STimelineShotSection.cpp:31, 500`). Reachable only through `STakeRow.cpp:861` | `DraftSplitShot` (1897-1940), `CanSplitShot` (1843-1895). Apply: `CreateDuplicateShotAsset(SplitOffset)`, then `ApplySplitToTakes` (`TheatreShots.cpp:140-156`): waypoint paths are split, anim take `TimeOffset` moves (`TheatreAnimTake.cpp:316-322`) | **`split_shot_files` does not exist** in theatre_py (grep finds nothing). Apply would fail at step 1 | Nothing today. The feature is withheld in both UI and Python |
| **Scene range spinners** | `STimeSlider::SetPlaybackRangeStart/End`, `SetClampRange` (`STimeSlider.cpp:586-601, 677-683`): **no callers** | `UTheatreTimeline::SetStartFrame/SetEndFrame` (341-370; `BlueprintCallable`). In a shot they change `ShotDuration` in memory, and that is written to USD on exit | none directly. `exit_shot` -> `add_shot_clip` writes the new end | Dead from the UI. Latent: Python or Blueprint can still call it |
| **Leave a shot** (rewrites playlist) | Scene button -> `STheatreTimeline::ExitToSceneView` (`STheatreTimeline.cpp:112-166`); stage change / shutdown `LeaveShotBeforeStageChange` | `ExitCurrentShot` (`TheatreTimeline.cpp:2481-2499`) -> `UTheatreStatics::ExitShot` (`TheatreStatics.cpp:1367-1410`) | `exit_shot` (`exit_shot.py:25-107`): saves edits, `add_shot_clip(update_playlist=False)`, `rebuild_scene_clips(regenerate_manifest=True)` | Every shot exit rewrites edits, SR, the clip, clips and manifest |
| **Rebuild all clips** | console `Theatre.RebuildSceneClips` | `RebuildSceneClips` (2886-2928) -> `AddShotClipFor` (2861-2884) | `add_shot_clip` **with the playlist upsert** (no `update_playlist=false`) | Every SR, clip, clips and manifest. See risk 9 for the index-shift bug |
| **Repair shot cameras** | console `Theatre.RepairShotCameras` | 2945-3022: scans `/Game/sequences/{seq}` **uassets**, `RepairCameras`, `AddShotClipFor` | `add_shot_clip` (upsert) | Rewrites SR, clip, clips and manifest **for every shot uasset found, including stale ones**. `create_shot` re-creates a missing folder (`create_or_open_layer.py:30, 55`) |
| **Legacy full rebuild** | none | `UTheatreStatics::UpdateMasterClips` (`TheatreStatics.cpp:1494-1550`): **no callers** | `update_master_clips` (env/proj_root based, index-shifted windows at line 80) | Dead from C++. Still in `theatre_tools.json` |
| **Close with a pending draft** | app close -> `FTheatreSceneDraftCloseGuard::CanCloseApp` (`TheatreSceneDraftCloseGuard.cpp:13-56`, registered `TheatreEditor.cpp:306`) | Apply or Discard, then close | as Apply | as Apply |

Not shot management, but they share the save path and are covered by doc 116-c2: `AddPrimToCurrentShot` (521),
`SyncMissingPrimsToShot` (2450), take add/remove/activate (`SaveShot`), and `CreateScene` (753).

---

## 2. Impact of format 3 on each operation

Facts from doc 112 and A3 that drive this table:

- Format 3 **stores no frames and no shot list**. Both are derived from the clips layer windows and the shot root time
  codes (`scene_data.py:162-202`).
- The sidecar stores per-shot ShotPrims, ActiveCamera, dismissed files and the take registry, keyed by
  `sanitise_leaf(shot)` (`scene_data.py:746-801`).
- The only writer is `write_shot_data` / `write_shot_record`: one shot, replace subtree, save-through. **No API removes,
  renames or copies a shot record.**

| Operation | What must change once the sidecar is the truth | Write order and crash behaviour (proposed) | Identity | Frames, takes, undo |
|---|---|---|---|---|
| **Add** | <ul><li>Apply creates USD files, then **writes the new shot's sidecar record** (ActiveCamera, empty registry), then rebuilds the playlist.</li><li>The uasset becomes a refresh after the USD write, not a creation step that can fail Apply.</li><li>`CreateNewShotAsset`'s package save moves into the C2 save function.</li></ul> | Files, then record, then playlist (**the commit point**), then uasset. A crash before the playlist leaves a folder and a record with no window. That is invisible **only if `derive` drops unwindowed shots** (risk 2). Today it would appear as a shot | Shot identity is the folder name. The sidecar has no shot id (Q2) | None |
| **Duplicate** | <ul><li>Needs a **record copy** with every `./{src}/...` asset path re-pointed to `./{dst}/...`, using the same renaming rule as the files.</li><li>The rule exists **twice** today: Python `_renamed` (`duplicate_shot_files.py:78-86`, case-sensitive) and the C++ lambda (`TheatreTimeline.cpp:1614-1634`, case-insensitive). Make `duplicate_shot_files` return its old-to-new map and drive the record from it.</li><li>The new name's sanitised leaf must be checked for collision **before** copying (risk 10).</li></ul> | Copy files, then write the new record (harmless until the playlist names the shot), then playlist, then uasset refresh | **New take ids and new section ids** (Q3). `DuplicateObject` copies the C++ GUIDs today | The copy plays like the source. The clip is reused, not re-flattened (`duplicate_shot_files.py:18-19`) |
| **Rename** | <ul><li>Needs a **record move**: write the new record (re-pointed paths), then remove the old one.</li><li>Without this, the old record is orphaned and reported as `REGISTRY_SHOT_UNKNOWN` (`scene_data.py:458-461`). The renamed shot then shows only lay-active takes, named after their version folders, and loses waypoint paths, sections, inactive takes and manual props: **silent loss**.</li><li>Folder delete stays last.</li></ul> | Copy, write new record, playlist (commit), remove old record, delete old folder, uasset. A crash after the commit point leaves the old folder plus the old record. Both are inert if `derive` drops unwindowed shots | **Keep** take ids (same shot, new name) | Links from other shots into the old folder break (`TheatreTimeline.h:446-447`). At check-in, doc 111 section 10.2 refuses a missing file, so a rename can block check-in with a message about a file the user never touched |
| **Delete** | <ul><li>`derive` must **exclude** shots with no window whenever a clips layer exists. This is what doc 112 section 1 says ("If there is no clips layer, the shot directories sorted by name"). The code appends them anyway (`scene_data.py:183`), and the C2 mapping adopts the code (116-c2 section 3, row "Scene shot list / order").</li><li>The record should be removed, or kept as a tombstone (Q1).</li></ul> | Playlist (commit), record removal, uasset delete | n/a | The UI promises "its takes and sections" go with the asset (`STakeRow.cpp:795`). Under format 3 that is only true if the record is removed |
| **Reorder** | None in the sidecar: order is derived from the windows. Only the playlist write and the uasset refresh | Playlist is the only write | n/a | None |
| **Resize** | None in the sidecar: frames are derived. USD first (SR, clip, playlist), then uasset refresh | <ul><li>`add_shot_clip` writes SR **before** the clip (`add_shot_clip.py:229-264`). A crash between them leaves SR at the new length while the window is the old one.</li><li>C2's load should check that each window length equals the shot root length, and flag "playlist out of date, rebuild" instead of trusting either one.</li></ul> | n/a | <ul><li>**Takes partly outside the range.** Take files are never rewritten. The clip is trimmed, so a later lengthen brings the frames back.</li><li>Route takes read STALE because their recorded `shotEndFrame` differs (`_route_bake_records.py:874-876`, `_route_shot.py:1055`).</li><li>Camera, VCam and waypoint **section** frames are not clamped and may run past the new end. Show it, do not clamp (doc 105: recordings are never rewritten).</li><li>Niepce moves refuse frames outside the shot only at authoring time (`test_clip_trim.py:231`).</li></ul> |
| **Split** | <ul><li>Withheld today, and its Python half is missing.</li><li>It would need a record split: the second half's sections shifted, waypoint payload split, anim `TimeOffset`.</li><li>`TimeOffset` is a persisted UPROPERTY (`TheatreAnimTake.h:65-66`) that **is not in doc 112's inventory**. Ruling 12 leaves anim takes out of the registry, so under format 3 it lives only in the uasset (116-c2 section 6.2).</li></ul> | n/a | New ids for the second half | Recommend declaring split **out of scope for format 3 v1** and removing `DraftSplitShot` from the reachable surface until then |
| **Scene range setters** | Remove, or make them draft-only. In a shot, `SetEndFrame` changes the shot length outside the draft, and `exit_shot` then writes it to USD | n/a | n/a | n/a |
| **Shot exit** | No sidecar write | Unchanged | n/a | n/a |
| **Rebuild clips / Repair cameras** | <ul><li>Iterate the **model**, not `/Game/sequences` uassets (116-c2 section 4).</li><li>Call `add_shot_clip(update_playlist=False)` per shot, then one `rebuild_scene_clips` (risk 9).</li></ul> | n/a | n/a | n/a |

**Atomicity across the sidecar and the clip layers.** Nothing is atomic across files today. Apply stops at the first
failure and keeps what it wrote (`TheatreTimeline.h:498-503`). The proposal makes the clips layer's `set1` write the
**single commit point** for every structural edit:

- Before it: only additive writes (new folders, new records). An unwindowed shot is inert.
- After it: only deletions (old records, old folders, uassets).
- A crash on either side leaves inert extras, never a broken scene.
- This needs exactly one rule change, in `derive` (risk 2), and a "Clean up" that lists unwindowed folders and orphan
  records.

**Undo and redo.** Keep today's model: the draft is the undo, and Apply is final. A USD-first write cannot be rolled
back by a UE transaction anyway. The store's version history (doc 111) is the coarse undo across check-ins. Nothing
needs to change. The one thing that must not happen is wrapping Apply in an `FScopedTransaction`: `ForceDeleteObjects`
already clears undo references to deleted shots (`TheatreTimeline.cpp:1524-1525`).

---

## 3. Impact of sync

### 3.1 Read-only gating: where the gate must go

Gates that exist today (slice A0, newer-format scenes only):

- `RefuseSaveIfReadOnly` in `SaveShot`, `SaveScenePackage`, `AddPrimToCurrentShot`, `SyncMissingPrimsToShot`;
- `SaveStage` (`TheatreStatics.cpp:473-478`);
- the Python `write_guard` (`write_guard.py:105-123`), which refuses every unscoped or `write-*` handler whose
  `*path` argument points into a newer sequence;
- layer `SetPermissionToSave(false)`.

**What is ungated today, in the shot tools:**

- The `Draft*` functions themselves.
- `ApplySceneDraft`.
- `WriteSceneAsset` (768-775).
- `CreateNewShotAsset` / `CreateDuplicateShotAsset` package saves (976, 1647).
- `ForceDeleteObjects` (978, 1527, 1649, 2174): **deletes uassets on a read-only scene**.
- The close guard's Apply.
- The `Theatre.Shot.Create`, `Theatre.RebuildSceneClips` and `Theatre.RepairShotCameras` consoles.
- File operations that Sdf permissions never see: `shutil.copy2` and `rmtree` in `duplicate_shot_files` /
  `delete_shot_files`. They are covered **only** by the Python guard.

On a newer-format scene today, Apply fails at its first Python call, so nothing is written. But the user can build a
whole draft first and only learns at Apply.

Proposed gate set for D1. There should be one predicate, so nothing slips:

1. **C++ predicate** `UTheatreTimeline::CanEditScene(FText* OutReason)`, with the same pattern as `CanLeaveCurrentShot`.
   It is keyed on the **opened stage's** sequence, not `MVL_SCOPE`. It reads `TheatreSceneFormat::IsStageReadOnly`,
   extended with the `checkout.json` state.
   - Every `Draft*`, `ApplySceneDraft`, `SetStartFrame` / `SetEndFrame`, the three consoles and
     `CreateNew/DuplicateShotAsset` / `DeleteShotFilesAndAsset` / `WriteSceneAsset` check it first.
2. **UI.** Bind `IsEnabled` / `bEnabled` and the tooltip to the predicate on:
   - every shot menu entry (`STimelineShotSection.cpp:466-536`; Rename, Duplicate and Delete have no `bEnabled`
     today);
   - the edge-drag resize;
   - the "+" Add Shot button (`STakeRow.cpp:600`);
   - Apply (`STheatreTimeline.cpp:327-329`).
3. **Close guard.** On a read-only scene it must Discard silently (with a log line), never offer Apply. It must also run
   **before** D1's save-all prompt, `deps.json` and the clean-shutdown marker, so a close-time Apply is in the files the
   launcher checks in.
4. **Python.** Extend `write_guard.check_call` with the checkout test, alongside the newer-format test. Today it covers
   `delete_shot_files`, `duplicate_shot_files`, `add_shot_clip`, `rebuild_scene_clips` and `exit_shot` through
   `scene_root_path` / `stage_path`. `create_shot` and `update_master_clips` take no layer path, so they must call the
   extended `assert_sequence_writable` themselves (they already call the newer-format half: `create_shot.py:37-40`,
   `update_master_clips.py:20-22`).
5. **A read-only way out of a shot.**
   - `enter_shot` is exempt from the guard, as "viewing" (`write_guard.py:58-63`). `exit_shot` is not, because it
     saves edits and the clip.
   - On a read-only scene `ExitToSceneView` therefore fails and **keeps the user in the shot**, with "Couldn't leave
     sh010 - its clip was not saved" (`STheatreTimeline.cpp:147-165`).
   - D1 needs a viewing-only exit that drops lay and restores `[scene_clips, master]` in memory, like
     `exit_shot_design` (which `LeaveShotBeforeStageChange` already falls back to).
   - **This trap exists today for newer-format scenes.** It has not been run (UNVERIFIED at runtime).

### 3.2 How the launcher's scan/diff check-in sees each operation

Doc 111 sections 9.2-9.3 diff the tree by path against the base manifest, and blobs are content-addressed.

| Operation | Manifest diff | Upload cost | Notes |
|---|---|---|---|
| Add | adds | small | |
| Duplicate | adds the whole folder | **Small**: identical bytes deduplicate. Only the relinked `.usda` files and the retitled clip are new blobs | Doubles disk on every machine that materialises the scene |
| Rename | deletes the whole old folder and adds the whole new one | small (dedup) | <ul><li>Shows as N deletes + N adds, never a move.</li><li>Locked files the `rmtree` could not remove (`left_behind`) stay and **are checked in** as orphans.</li><li>On Windows a memory-mapped `.usdc` the stage still holds cannot be deleted. UNVERIFIED how often this happens.</li></ul> |
| Delete | **no file change** except clips and manifest | small | The folder is kept, so it is fetched by every user forever. History is append-only and has no GC in v1 (lead ruling 4 in doc 115) |
| Resize | SR, **whole clip**, clips, manifest | **The clip is re-flattened** (megabytes per shot), a new blob each time | |
| Shot exit | edits, SR, clip, clips, manifest | Clip re-flattened on **every exit**. Whether the flatten is byte-stable is UNVERIFIED. If it is not, every visited shot uploads a new clip on every check-in. Feed this into the doc 115 ruling 4 measurement | |

Orphaned files that end up in check-ins:

- deleted-shot folders (by design);
- rename leftovers;
- folders from an Apply that crashed before the playlist write;
- `.theatre/snapshots` is outside the unit and never synced, so it is fine.

### 3.3 Writes outside the scene's own sequence directory

1. **`create_shot` ignores the opened scene.** It rebuilds the path from `PROJECTS_ROOT_DIR` / `MVL_PROJECT` /
   `MVL_SCOPE` (`create_shot.py:28-42`).
   - `add_shot_clip` passes `proj_root = scn_path.parts[0] + scn_path.parts[1]` (`add_shot_clip.py:229`). That is
     correct only when the projects root is exactly one folder below a drive root (`C:/projects`).
   - For `T:/cor/...` or `D:/work/projects/...` the shot is created somewhere else. `rebuild_scene_clips` then fails
     with "shot root missing", and the cleanup deletes in the right sequence, which leaves the stray folder in place.
   - Every Add, Resize, shot exit and Rebuild goes through it. UNVERIFIED on real client roots.
2. **Two sources of truth for which sequence is open.**
   - The timeline model is keyed on `MVL_SCOPE`: `LoadScene` (`TheatreTimeline.cpp:640-656`), shot asset paths, and
     `GetShotNameTakenReason` (826-829).
   - The USD writes use the opened stage.
   - `TheatreOpenUsdStage.cpp:90-103` opens a different scene in the same session, and nothing resets `CurrentScene`
     (grep: only the setter exists, `TheatreTimeline.h:354`).
   - So after opening scene B, the timeline still shows scene A's shots, and Apply writes A's shot names into B's
     playlist. With matching names that is silent corruption. UNVERIFIED at runtime. Doc 112 section 3.2 already says
     the sequence must come from the stage directory. C2 must apply that to **every** `MVL_SCOPE` use above, and D1's
     gate must key on the stage.
3. `delete_shot_files` deletes `{proj_root}/{proj}/.theatre/snapshots/{MVL_SCOPE}__{seq}_{shot}.json`
   (`scene_snapshot.py:532-534`). It is a local cache outside every unit. Harmless, but it is keyed on the env scope.
4. Uassets under `/Game/sequences/{MVL_SCOPE}/` (local by design, D9/D10).
5. `update_master_clips` (dead from C++, still agent-visible) is env/proj_root based.

### 3.4 Anim takes and the shot's takes folder (report only, no change proposed)

The lead's ruling (doc 115 section 12) is that anim takes live at `publish/sequences/<seq>/<shot>/takes/<asset>/anim/<ver>`
and are to be left alone. What each shot operation does to that folder today:

| Operation | Effect on `{shot}/takes/` (anim takes included) |
|---|---|
| Duplicate | Copied byte for byte to `{new}/takes/...`. Lay's payload links are re-pointed to the copies (`.usda` only). The new shot has its **own copies**: a new anim version later published into the source shot's folder does not reach the copy |
| Rename | Copied to the new folder, then the old folder is `rmtree`d. The anim takes **move to a new path** |
| Delete | Untouched (the folder stays) |
| Resize | Untouched. Only the clip is trimmed |
| Split | Would have mirrored the folder, with anim files listed in `keep_files` left un-renumbered (`TheatreTimeline.cpp:1569-1576`); `TimeOffset` carries the cut. Withheld today |

**Conflict to flag.** Rename moves, and duplicate copies, the anim take folders. Is that compatible with "leave them
alone"? Anything outside Theatre that writes anim takes by shot name will write into the old name after a rename. It
re-creates `{old}/takes/...` with no shot root:

- it is not a shot by `sequence_layout`'s rule (`scene_format.py:183-185`);
- it is checked in as an orphan.

The Maya bridge brief (doc 116-maya) identifies shots by name and says Maya never writes into `sequences/`, so it is
not affected as written. Studio export tooling is UNVERIFIED. No change to anim takes is proposed. This is Q4.

---

## 4. Risks, ranked

| # | Risk | Evidence | Belongs to |
|---|---|---|---|
| 1 | **Every scene-draft edit is broken in the current source.** `BeginSceneDraft` (`TheatreTimeline.cpp:1041-1127`) contains a copy of `LoadShot`'s body inside its loop: it enters the first saved shot (`EnterShot`, 1082), broadcasts `OnShotLoaded`, then `return`s **without** setting `bSceneDraftActive`. The calling edit then sees an edit count of 0 (`GetSceneDraftEditCount`, 1143-1146), so `OnSceneDraftEdited` restores the snapshot and ends the draft (1203-1207). <ul><li>Move, delete, resize, duplicate and rename all enter shot 1 and silently revert.</li><li>Add works only on an empty scene.</li><li>The pasted block also carries `RefreshCameraBodyVisibility()` (1113), which `LoadShot` (2319-2410) **lacks**: the camera-body fix of 2026-11-04 seems to have landed in the wrong function.</li><li>File dated 2026-11-12; git status was clean, so it is committed. No automation test covers drafts (grep).</li></ul> | **New "fix now" slice** (S). Not sync work |
| 2 | **Deleted shots resurrect under format 3.** Delete keeps the folder. `derive` appends unwindowed shot folders even when a clips layer exists (`scene_data.py:183`), against doc 112 section 1. The C2 mapping adopts it. The same path surfaces crash orphans and failed-rename leftovers that still have a shot root | `scene_data.py:162-202`, `scene_format.py:172-213`, 116-c2 section 3 | A3 rule fix + C2 (S within C2). Semantics are Q1 |
| 3 | **Rename and duplicate lose scene data under format 3.** There is no record copy/move/remove; `write_shot_record` only replaces one shot. Waypoint authoring data exists nowhere else (doc 112 F4) | `scene_data.py:746-801`, `write_shot_data.py` | New slice |
| 4 | **A read-only user is trapped in a shot.** `exit_shot` is guarded, `enter_shot` is not | `write_guard.py:58-63`, `STheatreTimeline.cpp:147-165` | D1 (exists today under A0) |
| 5 | **No read-only gate on drafts.** Draft edits, Apply, close-guard Apply, ungated uasset saves and `ForceDeleteObjects` on a read-only scene | section 3.1 | D1 |
| 6 | **Writes into the wrong sequence.** `create_shot`'s env path, the two-part `proj_root`, and the model keyed on `MVL_SCOPE` while the stage is another scene | section 3.3 | C2 (`MVL_SCOPE` -> stage) + new slice (`create_shot` takes the sequence dir) |
| 7 | **Agents can rmtree a shot.** `delete_shot_files`, `duplicate_shot_files`, `rebuild_scene_clips`, `add_shot_clip`, `create_shot`, `update_master_clips` and `exit_shot` are in `theatre_tools.json`, unscoped and not `THEATRE_AGENT_REFUSED` (`theatre_tools.json:10189-10208`). `/exec` runs them. `delete_shot_files` does not check that the shot has left the playlist (its docstring only asks callers to). Whether Jeeves binds unscoped tools is UNVERIFIED | `delete_shot_files.py:179-239`, `theatre_dispatch.py:304-316` | New slice (S part); D1 can carry it |
| 8 | **Apply is not atomic and a crash gets checked in.** D5 offers check-in after a crash, so a half-applied draft (folder copied, playlist not written) becomes version N+1. Under risk 2 it shows as a shot. Fix: the playlist-as-commit-point ordering (section 2) plus a "Clean up" listing | `TheatreTimeline.cpp:1983-2141` | New slice |
| 9 | **The legacy playlist upsert shifts windows by shot index.** `AddShotClipFor` (used by `Theatre.RebuildSceneClips` and `RepairShotCameras`) passes `master_start = StartFrame`, which `RecomputeShotStartFrame` already spaces by `len + 1`. `add_shot_clip` then adds `target_idx` (306-308) and keeps stale boundary pairs (320-324). Result: windows drift by i frames, and the scene timeline disagrees with what composes. `RepairShotCameras` also iterates stale uassets, and `create_shot` **re-creates** a deleted or renamed shot's folder and upserts it into the playlist. UNVERIFIED at runtime | `TheatreTimeline.cpp:2861-2884, 2691-2705`, `add_shot_clip.py:297-324` | C2 (iterate model) + new slice (`update_playlist=False` + one rebuild) |
| 10 | **A sanitised-name collision fails after the copy.** Names allow `-` and `_` (`GetShotNameFormatProblem`, 864-883). `sanitise_leaf` maps both to `_` (`_route_paths.py:77-82`), so `sh010-1` (auto duplicate name) and an existing `sh010_1` collide, and `write_shot_record` refuses. `IsShotNameFree` does not check this | `scene_data.py:782-786` | New slice |
| 11 | **Rename breaks links from outside the folder.** It then blocks check-in via the dependency closure (doc 111 section 10.2) with a missing-file message. Route `source_shot` cross-shot references are UNVERIFIED | `TheatreTimeline.h:446-447` | New slice (scan and warn before Apply) |
| 12 | **Name availability depends on the machine.** `GetShotNameTakenReason` refuses a name if a local `/Game` shot uasset exists (857-860). Uassets are not synced, so the same scene accepts a name on one machine and refuses it on another | `TheatreTimeline.cpp:824-862` | C2 (drop the uasset test at format 3) |
| 13 | **Large-file churn.** Rename is copy-then-delete, never a move. Resize and every shot exit re-flatten the clip | section 3.2 | Measure in the A1 / pilot (doc 115 ruling 4) |
| 14 | **`Theatre.Shot.Create` problems.** <ul><li>It calls `ApplySceneDraft` even when `DraftAddShot` failed, so it applies any **unrelated** pending draft.</li><li>Its "duration in frames" makes frames + 1 (`RoundToInt(frames/24 * 24) + 1`, 1023).</li><li>Its help text's example `0010` fails the leading-letter rule.</li></ul> | `TheatreEditor.cpp:2101-2117` | New slice (S) |
| 15 | **Doc 112's save-path list is stale and incomplete.** Section 3.3 cites lines 492, 715-725, 741, 871-881 and 1046, which no longer match. It omits `CreateNewShotAsset`, `CreateDuplicateShotAsset`, `WriteSceneAsset` and the four `ForceDeleteObjects` calls. The C2 "single save function" must cover them. 116-c2 section 1 has the current save list but not the deletes | this doc section 1.2 | C2 |
| 16 | **`TimeOffset` is missing from doc 112's anim-take inventory.** It is derivable from lay's payload offset only if `load_skel_anim_to_layer` / `import_camera_take` author it as a layer offset (UNVERIFIED). Under ruling 12 it stays in the uasset | `TheatreAnimTake.h:65-66`, `TheatreStatics.cpp:543-546` | C1 (exporter) / lead (anim takes) |

Doc 116-c2 already notes that Python's derived `end_frame` differs from C++'s by (shots - 1) and that this is harmless
because C++ recomputes. Checked: it is harmless for the shot tools too. None of them read Python's scene frames.

---

## 5. Proposed slice changes

### New slice "Fix now: scene draft entry" - S, unreal, no dependencies, ship before anything else

- Restore `BeginSceneDraft` to snapshot-and-activate only.
- Put `RefreshCameraBodyVisibility()` into `LoadShot`, if that was its intent; **ask the lead**.
- Add an automation test for each `Draft*` + Discard on a two-shot transient scene: the edit count, and that no shot
  was entered.

### New slice "Shot management on format 3" - M, python + unreal, depends on A3, lands in the format-3 bundle

Python (`stagelib`):

- `copy_shot_record(seq, src, dst, path_map, new_ids=True)`: **new take ids** (lead ruling 2026-11-13, doc 115
  section 15.3). Agent proposals, not ruled: a duplicate is a new shot, so it also gets a **new shot id** (the sidecar
  writer refuses a shot id another shot holds, so a copied id cannot slip through), and section ids follow their take.
- `move_shot_record(seq, old, new, path_map)`: a rename is the same shot. It **keeps the shot id** (`theatre:shot:id`,
  ruling 15.2) and **every take id** (ruling 15.3). The writer accepts a carried id only while the new record has none
  stored, which is exactly the move case.
- `remove_shot_record(seq, shot)`.
- All three are save-through, `THEATRE_AGENT_REFUSED` and guarded.
- `duplicate_shot_files` returns its old-to-new relative path map, the one renaming rule; the C++ copy of the rule is
  removed.
- `create_shot` takes the sequence directory, not env and drive parts.
- `AddShotClipFor` callers switch to `update_playlist=False` + one `rebuild_scene_clips`.
- Mark `delete_shot_files`, `duplicate_shot_files`, `rebuild_scene_clips`, `add_shot_clip`, `create_shot`,
  `update_master_clips` and `exit_shot` `THEATRE_AGENT_REFUSED`. Regenerate `theatre_tools.json` deliberately (CLAUDE.md
  warns that the mtime check goes stale).
- `delete_shot_files` refuses a shot that is still in the playlist.

Unreal:

- `ApplySceneDraft` reordered so the playlist write is the commit point: additive writes before, deletions after
  (section 2).
- The record ops are called at the right steps.
- `IsShotNameFree` checks the sanitised-leaf collision.
- Before a rename is applied, scan for links into the old folder from outside it and warn.
- A "Clean up" console/report listing unwindowed shot folders and orphan records. It only reports.
- Fix `Theatre.Shot.Create`.
- Declare split out of format-3 v1, and make `DraftSplitShot` unreachable.

Tests:

- Python, Python313/USD 0.26: record copy/move/remove; path-map round trip; collision refusal; crash-between-steps
  fixtures (an orphan folder is not a shot).
- C++: Apply ordering with a fault-injected playlist failure.

### Additions to existing slices

| Slice | Add |
|---|---|
| **A3 rule** (small; whoever owns A3 or C2) | **Done 2026-11-13** (lead ruling, doc 115 section 15.1; code `SHOT_FOLDER_NOT_IN_SCENE`, not the name proposed here; C++ mapping too). `derive`: when a clips layer exists, shots with no window are **not** shots (doc 112 section 1's own rule). Report them as a problem `SHOT_NOT_IN_PLAYLIST`. A window length that differs from the shot root's length is a problem `PLAYLIST_STALE`. Doc 116-c2's mapping row "Scene shot list / order" must follow this |
| **C1** (exporter + upgrade) | <ul><li>Export only shots in the scene uasset's `Shots` list, not every shot uasset in the folder (stale ones exist after a failed `ForceDeleteObjects`).</li><li>The upgrader must not register takes of unwindowed (deleted) shot folders.</li><li>Add `TimeOffset` to the export if anim takes get any home (risk 16).</li><li>Q2 was accepted (doc 115 section 15.2): `theatre:shot:id` is in sidecar version 1, written by the sidecar writer (done 2026-11-13). The upgrader only has to let the writer assign it.</li></ul> |
| **C2** (load/save from USD) | <ul><li>The single save function covers the draft's creation, deletion and scene saves, not just `SaveShot` (risk 15).</li><li>Every `MVL_SCOPE` use in the timeline and draft code switches to the opened stage's sequence directory (risk 6).</li><li>`RebuildSceneClips` / `RepairShotCameras` iterate the model (risk 9).</li><li>Name availability stops consulting `/Game` uassets at format 3 (risk 12).</li><li>New take and section ids on duplicate.</li></ul> |
| **D1** (read-only + session) | <ul><li>`CanEditScene` predicate and the UI bindings (section 3.1).</li><li>Close-guard behaviour and ordering before the marker.</li><li>`write_guard` checkout test, plus the two self-checking handlers.</li><li>A viewing-only shot exit (risk 4; it also fixes A0's newer-format trap).</li></ul> |

---

## 6. One-way doors

1. **What an unwindowed shot folder means** (Q1). Once format 3 ships, every reader (C++, Python, the upgrader, the
   launcher's closure check) depends on it. Recommended: "not a shot" whenever a clips layer exists. This matches doc
   112's text, so it is a fix, not a new rule.
2. **Shot identity** (Q2). The sidecar keys shots by sanitised name only. Adding an id later is additive, but anything
   that keys on shot name in the meantime (render outputs, review notes, the Maya bridge, Route `source_shot`) is
   broken by every rename. Cheapest now: sidecar version 1 has not shipped.
3. **Take ids on duplicate** (Q3). They persist in files from the first duplicate on.

Two-way, with defaults chosen here:

- playlist as the commit point;
- record ops as separate handlers rather than one transactional handler;
- split out of v1;
- show-but-don't-clamp for sections past a shortened end.

---

## 7. Questions for the lead

| # | Question | Recommended answer | Why |
|---|---|---|---|
Answered by the lead on 2026-11-13: doc 115 section 15 (Q1: a windowless folder is not a shot; Q2: yes, rename keeps
it; Q3: new take ids on duplicate, rename keeps them). Q4 was not answered as asked; ruling 15.4 (anim takes on a
machine with no uasset are shown read-only from disk; section 12 still holds) answers the C2 read-path report. Q5 was
settled by the main agent's `BeginSceneDraft` fix (`RefreshCameraBodyVisibility` moved into `LoadShot`).

| Q1 | Under format 3 and sync, what does Delete do? | Keep today's behaviour (the folder stays on disk and the name stays blocked). Make it invisible: `derive` ignores unwindowed folders, and the sidecar record is removed. Revisit moving deleted shots out of the scene once the store-growth numbers exist (ruling 4) | No data loss, smallest change, and consistent with doc 112's text. The cost is that kept folders sync to everyone |
| Q2 | Should the sidecar carry a stable shot id (`theatre:shot:id`, UUID), kept on rename and new on duplicate? | Yes, now, before sidecar version 1 ships | Rename otherwise changes identity silently. Adding it later needs a version bump |
| Q3 | A duplicated shot's takes: new ids or copied ids? | New take ids and new section ids. Rename keeps them | Two shots sharing ids is a latent collision for anything that later keys on take id |
| Q4 | Shot rename moves, and duplicate copies, `{shot}/takes/<asset>/anim/<ver>`. Is that within "leave anim takes alone"? | Yes: the files are carried unchanged with their shot. Tell whoever exports anim takes by shot name that a rename changes the target folder | Report only. No change to anim takes is proposed |
| Q5 | `BeginSceneDraft` carries `RefreshCameraBodyVisibility()`, which `LoadShot` lacks. Was it meant for `LoadShot`? | Yes, move it there in the fix-now slice | It matches the "bodies show inside a shot" comment |
