# 112 — Scene format 3: scene and shot data in USD, and the upgrade to it

Status: BUILT and ON by default in Theatre 4.0.0 (2026-11-19). Updated 2026-11-20 to match Theatre 4.0.0.
Rewritten from the 2026-11-11 design. The original text is in git history; this version describes what the code does.
Brief: doc 110 (D8, D9, D10, D3, AC6-8). Slice plan and every carry-forward note: doc 115 (sections 10-21). Siblings: doc 111
(store / lock / transport), doc 113 (previz versioning), doc 117 (shot structure edits). Rules: doc 105.

How to read the labels. "Lead ruling" cites doc 110, 105 or a dated ruling in doc 115. Anything else is an agent decision,
and is marked as one where it matters. Claims below were checked against source on 2026-11-20 (files named inline).
"Slice" names are plain-worded: C1 = the upgrade and uasset exporter, C2 = loading and saving the timeline from USD,
A3 = the Python scene-data core, B3 = the Python 2 -> 3 upgrade step.

---

## 0. What shipped

| Piece | State in 4.0.0 |
|---|---|
| Format 3 on by default | Yes. theatre_py `SCENE_FORMAT_VERSION = 3`, `THEATRE_BUILD_MIN = 2` (`utils/scene_format.py`, `utils/theatre_compat.py`). |
| The sidecar `{seq}/{seq}_theatre.usda` | Written and read. Source of truth for the timeline of a format-3 scene. |
| Timeline load from USD | Built (C2 read half). USD wins. |
| Save to USD first, then refresh the uasset | Built (C2 save half). |
| Divergence warning + "Import from older Theatre" | Built. |
| "Found on disk" | Built (take "+" menu). |
| Upgrade 1 -> 3 and 2 -> 3 with a second confirmation | Built. Export contract `theatre_uasset_export/1`. |
| Per-scene rollback | Script, not in the editor: `.crew/scripts/c1_undo_format3_upgrade.py`. |
| Shot add / delete / rename / duplicate / move / resize on format 3 | Built (doc 117). Split is refused. |
| Python-registered takes (Niepce) show at once | Built (`ReloadShotSceneData`). |
| Read-only from `checkout.json` (D3) | **Not built.** Only the newer-format lock and C2's own locks exist (section 6). |
| Waypoint paths in USD | **Dropped** by lead ruling 2026-11-16. They are not exported (section 3.6). |

The plugin build number is `Theatre.uplugin` `"Version": 2`; theatre_py accepts builds `THEATRE_BUILD_MIN..THEATRE_BUILD_MAX`
= 2..2 and the dispatcher refuses to load outside that range. A build-1 Theatre must never run the format-3 upgrade.

### 0.1 The one switch

- C++ `TheatreSceneFormat::CurrentVersion = 3` is what this build CAN write (`Private/Usd/TheatreSceneFormat.h`).
- `TheatreSceneFormat::ActiveVersion()` is what a session USES: the lower of `CurrentVersion` and the format theatre_py
  writes, floored at 2. The editor asks once per session (`querylib.get_scene_format_version`). No answer means 2, logged.
- CVar `Theatre.SceneFormat.Format3` is only a **kill switch**. Default 1 = allowed, 0 = force 2 (a format-3 scene then
  opens read-only as "newer").
- So the feature is switched on by shipping theatre_py with `.crew/scripts/c1_enable_format3.py` applied, and off with
  `--revert`. No rebuild. The two ship **together**: this plugin build refuses an older theatre_py.
- `Theatre.SceneData.PreviewFormat3` (a read-only test CVar from before the bump) still exists and does nothing once
  theatre_py writes 3.
- New sequences start at format 3 with a header-only sidecar (`stagelib.create_scene_stage`). The sidecar is written
  before master is stamped, so a crash leaves a master no reader treats as format 3.
- Doc 105: theatre_py patches never bump a format (doc 115 section 9, ruling 6). Only a Theatre build does.

---

## 1. Field inventory

Classes:

- **Move**: stored in the sidecar (section 2).
- **Derive**: rebuilt from USD on load and never stored twice.
- **Local**: UI or session state that stays out of USD.
- **Drop**: not carried forward.

### UTheatreScene (`TheatreScene.h`)

| Field | Class | Rule as built |
|---|---|---|
| Name | Derive | From the sequence directory name. |
| Shots | Derive | Order and names from the clips layer `set1` (`scene_clip_windows`). **A shot folder with no window in the clips layer is not a shot** (lead ruling 2026-11-13, doc 115 section 15.1): it is left out and reported `SHOT_FOLDER_NOT_IN_SCENE`. Only a sequence with **no clips layer file at all** lists its folders, by name. Python reports which as `shot_list_source` (`clips` or `folders`). The C++ mapping applies the same rule itself (`BuildShotModels`), because theatre_py and Theatre can ship separately. |
| UsdStagePath | Drop | Machine-local absolute path. |
| StartFrame / EndFrame | Derive | First window start; sum of the shot lengths. C++ recomputes the end (`RecomputeShotStartFrame`); Python's `end_frame` differs by shots - 1 and is harmless. |
| `SourceSceneDataRevision` | Local to the uasset copy | New UPROPERTY. The stamp that ties a uasset to a sidecar revision (section 4.3). |

### UTheatreShots (`TheatreShots.h`)

| Field | Class | Rule as built |
|---|---|---|
| ShotName | Derive | From the clip asset path or the shot directory. |
| shot id | **Move** | `string theatre:shot:id`, a uuid4, written once, **kept on rename**, new on duplicate (lead rulings 2026-11-13, doc 115 section 15). C++ carries it in `FShotData` / `FShotModel` only. |
| ActorTakes / CameraTakes | **Move** | The take registry (section 2.4). Which list a take sits in is derived from the prim type (`IsCameraPrim`), the same test `BuildTakesMap` uses. |
| GenAnimTakes / RouteTakes | Derive | Unchanged. Already USD-sourced projections. |
| StartFrame, ShotStartFrame, ShotDuration, EndFrame | Derive | From the clip window and the shot root's start and end time codes. **Frames are integers.** C++ `ShotDuration` is a float, so 100 frames at 24 fps is stored as 4.1666665 s. The upgrade accepts a float32 of a whole number of frames (`_is_float32_of_whole_frames`) and keeps the shot root's frame count; any other mismatch is reported, not applied. |
| ShotPrims | **Move** | `rel theatre:shotPrims`. A usd-only shot stores none (section 5.3). |
| ActiveCamera | **Move** | `rel theatre:activeCamera`. A usd-only shot stores none. When none is stored the timeline uses `CreateShot`'s rule (`FindDefaultActiveCamera`) on load; `SyncMissingPrimsToShot` adds chr and camera slots in memory. |
| UsdStageActor, ShotActors, ShotLayer, take maps | Local | Unchanged. |

### UTheatreTakeBase (`TheatreTakeBase.h`), registry take types

| Field | Class | Rule as built |
|---|---|---|
| take id | **Move** | `string theatre:take:id`. New UPROPERTY `FGuid SceneDataTakeId` (transient). Not named `TakeId`: GenAnim and Route takes already declare `FString TakeId`. |
| TakeType | **Move** | `token theatre:take:type` = `camera`, `vcam`, `anim`, `waypoint`. Never the enum integer. GenAnim and Route are never registry entries. |
| Name | **Move** | `string theatre:take:name`. A take name of "None" (FName None through `ToString`) is stored literally; see section 9. |
| ParentPrimPath | **Move** | `rel theatre:take:prim`. |
| bIsBaked, bIsCamera, bIsTakeActive | Derive | File exists; prim type; active = the file is one of lay's sublayers. A prim with nothing active shows its newest registered take that has no file (the display-active rule). A recorded take that is not sublayered is never shown active. |
| TakeFilePath | **Move** | `asset theatre:take:file`, relative to the sidecar. Empty = never recorded. |
| TakeUsdPath | Not stored | **Not "no reader"**: the original design guessed that. It is a live field. An anim take holds its file in it (`UTheatreShots` collects anim files from it; the read half uses it to decide a DCC file is covered by the uasset), the GenAnim take uses it for its bake cache path, and the mocap review panel reads it. A registry take stores its file in `theatre:take:file` instead. |

### Camera / VCam sections (`FTheatreCameraSection`)

Section id, name, start frame and end frame are stored (`theatre:section:id`, `:name`, `:startFrame`, `:endFrame`,
shot-local, 1001-based). `Transforms` (a recording cache) is dropped: playback reads the take file. Section ids must be
unique by first 8 hex digits inside a take, because the section prim is named `sc_<8 hex>`; the save repairs a repeat
(`EnsureStorableSectionIds`).

### Anim takes (`UTheatreAnimTake`)

Superseded by lead rulings 2026-11-12 and 2026-11-13 (doc 115 sections 12 and 15.4):

- The registry does **not** model anim takes. They come from this machine's uasset, unchanged: `UTheatreAnimTake`s are
  duplicated into the in-memory shot. The save never removes an anim-typed registry entry.
- A DCC export in `{shot}/takes/<asset>/anim/<version>/` that the uasset does not hold is shown **read-only, from disk**
  (`get_scene_data` `dcc_anim_takes`). Only a file named `{seq}_{shot}_{prim}_anim_{version}.usd|usda|usdc` counts.
  Stray files are listed in `dcc_anim_ignored` and logged. Active = lay payloads the file. Length is read from the file,
  in **frames** (`querylib.get_anim_file_length`).
- Take folders Theatre writes itself are `<prefix>_vNNN`, never a bare version, so a choreoGRAPH prop recording
  (`route_vNNN`) or a `save_animation` take (`anim_vNNN`) is never a DCC anim take.
- **Unit mismatch, unresolved.** The sidecar schema defines `theatre:section:animationDurationSeconds` (seconds) and
  nothing writes it. C++ `FTheatreAnimationSection::AnimationDuration` holds frames. Fix the name or convert before
  anything writes it. This is a schema one-way door that is still open.

### Waypoint takes

The sidecar registers the take, its sections and `theatre:take:authoredFiles`. The waypoint **payload** (waypoints, travel
times, orientation settings, dirty flag) is **not exported and not stored** (lead ruling 2026-11-16: waypoint takes are no
longer created, doc 118 ruling 1). An existing waypoint take keeps its path in this machine's uasset only. The schema
still defines `theatre:waypoint:payload` and `payloadVersion`, and the writer and the editor's save carry a payload that
is already stored unchanged, but nothing produces one and the export refuses a payload key.

### GenAnim / Route takes

Nothing to move. They are projections of USD.

### Local UI state that stays out of USD

Current section and selection, view range, `ManualFocusDistanceOverridesCm`, focus method. None was persisted before.

---

## 2. The sidecar

### 2.1 Where it lives (one-way door)

`{seq}/{seq}_theatre.usda`. It is never sublayered, referenced or payloaded by any stage, so it cannot raise composition
notices and cannot be picked up by the clips or manifest pipeline. It is not master's `customLayerData`. The format stamp
stays on master (doc 105): format 3 means the sidecar exists and is the truth for everything marked Move above.
Writers go through `layer_registry` pinning, and a clean pinned copy is re-read from disk before each write, so a newer
file fetched from elsewhere is never overwritten with a stale copy of the other shots.

### 2.2 Versions and metadata

- Scene format on master: `theatre:sceneFormat` = 3.
- Sidecar `customLayerData`:
  - `theatre:sceneDataVersion` = 1 (int). The reader and writer match it **exactly**. A newer value is refused.
  - `theatre:sceneDataRevision` = a new uuid4 on **every** save. Used only for uasset divergence detection. Not a version.
  - `theatre:sceneDataSource` = `"uassets"`, `"usd-only"` or `"theatre"`. Set **once**, when the sidecar is first written:
    `uassets` when the upgrade's export covers at least one shot, `usd-only` when it covers none, `theatre` for a
    sequence created at format 3.

### 2.3 Layout

```
#usda 1.0
( defaultPrim = "theatre"
  customLayerData = { int "theatre:sceneDataVersion" = 1
                      string "theatre:sceneDataRevision" = "<uuid4>"
                      string "theatre:sceneDataSource" = "uassets" } )

def Scope "theatre"
{
    def Scope "shots"
    {
        def Scope "sh010"                                  # sanitised shot name (stagelib._route_paths.sanitise_leaf)
        {
            string theatre:shot:name = "sh010"             # the real name; the prim name is only a handle
            string theatre:shot:id = "7c0e...-..."         # permanent shot id
            rel theatre:shotPrims = [</world/sc_01/chr/manny1>, </world/sc_01/cameras/cam_a>]
            rel theatre:activeCamera = </world/sc_01/cameras/cam_a>
            asset[] theatre:shot:dismissedTakeFiles = [@./sh010/takes/cam_a/controller/controller_v002.usda@]

            def Scope "takes"
            {
                def Scope "tk_1a2b3c4d"                    # tk_ + first 8 hex of the id; a clash is refused
                {
                    string theatre:take:id = "1a2b3c4d-...-..."
                    token  theatre:take:type = "camera"
                    string theatre:take:name = "Take 3"
                    rel    theatre:take:prim = </world/sc_01/cameras/cam_a>
                    asset  theatre:take:file = @./sh010/takes/cam_a/niepce/niepce_v004.usda@   # empty = never recorded
                    def Scope "sections"
                    {
                        def Scope "sc_9f8e7d6c"
                        {
                            string theatre:section:id = "9f8e7d6c-..."
                            string theatre:section:name = "Niepce"
                            int    theatre:section:startFrame = 1001
                            int    theatre:section:endFrame = 1096
                        }
                    }
                }
            }
        }
    }
}
```

- Prims are typeless `Scope`s with namespaced attributes.
- Asset paths are relative to the sidecar and must stay **inside the sequence directory**. The writer refuses anything
  else (D10: no asset path may point at a local cache or into the uproject). Stored paths keep the file's own case; only
  comparisons case-fold (fixed 2026-11-18, doc 115 section 20).
- Frames are integers in shot-local stage frames.
- Two shot names that sanitise to the same leaf (`sh010-1` and `sh010_1`) cannot both have a record. The writer refuses,
  and the timeline refuses the name before any file is copied (section 8).

### 2.4 Take and shot identity (one-way door)

- **Shot id.** A uuid4, assigned on the shot's first write and never changed. A record may carry an `id` only while none
  is stored (how a rename carries it). An id that differs from the stored one, or that another shot holds, is refused, so a
  duplicate cannot inherit. A missing id reads as null (not an error). Two shots with one id read as `SHOT_ID_DUPLICATE`.
- **Take id.** A uuid. New takes created in the editor are given one by `stagelib.save_shot_data`: the deterministic upgrade
  id when the take has a file (so a later import recognises it), else a random uuid4.
- **Upgrade recipe (one-way once a sidecar is live).** `uuid5(TAKE_ID_NAMESPACE, key)`, where
  `TAKE_ID_NAMESPACE = 8e5b48dd-4ca1-50ec-94a7-f5c1dfd65d2e` (a literal, equal to
  `uuid5(NAMESPACE_URL, "theatre:scene-data:take-id")`), and `key` is `"{shot}|{file}"` for a take with a file and
  `"{shot}|{prim}|{UObject name}"` for one without. `{file}` is `"./"` + the posix path relative to the sequence
  directory, **case-folded**. A take registered from lay alone gets the same `"{shot}|{file}"` id, so a later import
  recognises it. Changing the recipe would duplicate every upgraded take on a re-run.
- **Duplicate gives new shot, take and section ids; rename keeps all of them** (lead ruling 2026-11-13, doc 115 15.3; the
  shot and section id parts are agent decisions). Built as `copy_shot_record` and `move_shot_record` (section 8).
- **One truth per fact.** The file is the evidence of a recording. Lay's sublayers are the truth of what is active. The
  registry holds only what neither can say: that a take exists (including empty ones), its type, name, prim, sections.
  The registry never stores an active flag.
- **Discovery.** `get_scene_data` scans `{shot}/takes/**` for take files. A file that is not registered and not dismissed:
  - sublayered in lay: an **unregistered active take**, shown as a take named after its version folder with one section
    spanning the shot. The first write of that shot registers it.
  - not sublayered: **found on disk**, listed in the take "+" menu as "Add to shot", never auto-added.
  - Route and GenAnim artifact trees and anim-typed files are not discovered as registry takes.
- **Deleting a take** removes the entry and writes its file into `dismissedTakeFiles`. The file stays on disk. A file any
  take names is never dismissed, so adding a dismissed file back removes it from the list.
- **Python registration.** `animlib.register_camera_take` at format 3 writes the registry through `add_take_to_shot`, then
  asks the editor to re-read the shot (`ue_bridge.reload_shot_scene_data` -> `UTheatreSceneDataLibrary::ReloadShotSceneData`).
  At format 2 it still goes through `AdoptCameraTake`. It never writes the shot's ActiveCamera at format 3.
- **Write order.** The take file is written first, the registry entry second. A crash between leaves an unregistered file
  that discovery shows. It never leaves an entry pointing at nothing.

### 2.5 Reading

- `utils/scene_data.py` plus `querylib.get_scene_data(stage_path)` (read scope). It returns `sequence`, `scene_format`,
  `writable`, `registry_source`, `sidecar {file, version, revision, source}`, frames, `shot_list_source`, per-shot data
  (`id`, `shot_prims`, `active_camera`, `takes` with `active` and `file_exists`, `unregistered_active`, `found_on_disk`,
  `dismissed`, `dcc_anim_takes`, `dcc_anim_ignored`) and `problems`.
- Problem codes include `SIDECAR_MISSING`, `SIDECAR_UNREADABLE`, `SIDECAR_IGNORED` (sidecar present below format 3),
  `FORMAT_NEWER`, `REGISTRY_SHOT_NOT_IN_SCENE`, `REGISTRY_SHOT_UNKNOWN`, `SHOT_ID_DUPLICATE`, `TAKE_ID_DUPLICATE`,
  `TAKE_FILE_MISSING`, `TAKE_PRIM_UNRESOLVED`, `TAKE_TYPE_MISMATCH`.
- A sidecar record for a folder that is not a shot is not removed on read. `remove_shot_record` removes it when the editor
  deletes the shot.
- It works with no Unreal, and on a read-only scene.

---

## 3. Load in Unreal

### 3.1 What decides the source (D9 made exact)

| Master format | Sidecar | Behaviour as built |
|---|---|---|
| >= 3 and this session's format is 3 | present, readable | **Load from USD** (`TheatreSceneData::LoadSceneFromUsd`). This machine's uasset is read only to compare (4.3). |
| >= 3 and this session's format is 3 | **missing** | Build the model **in memory** from derivation and discovery. Never the uasset. A persistent notice with a **Rebuild** button; clicking a take logs `REFUSED ... Rebuild scene data`. **Saves to the sidecar are refused until rebuilt** (`bSidecarMissing`). This is a *soft lock*: USD itself stays saveable. It deviates from the original design, which said read-only. |
| 2 or below | n/a | The uasset path, unchanged, and the upgrade offer. With no uasset a format-2 build still creates an empty one. A format-2 scene is **not** derived in memory (not built). |
| > `CurrentVersion` (newer), or format 3 with the kill switch on 0 | any | Open **read-only** with a persistent notice "made with a newer Theatre". Built in slice A0 (2026-11-11), before this doc's save half. |
| any | sidecar unreadable, Python failure, or sequence name differs from `MVL_SCOPE` | Fall back to the uasset path with a loud log line. See the known gap in section 9. |

`LoadScene` first calls `LoadSceneFromUsd`. No sidecar file means one file check and no Python call.

### 3.2 The model

- `UTheatreScene`, `UTheatreShots` and take objects are built in the **transient package**. Save All never sees them and
  `MarkPackageDirty` does nothing on them. (The original design named `/Temp/TheatreScene/{seq}`.)
- Object identity is kept. The scene is rebuilt only when no shot and no scene draft is open and the sidecar file, master
  or preview setting changed. A scene not built from the sidecar is never swapped out while a shot is open.
- The entry points `LoadScene` / `CreateScene` / `CreateShot` / `LoadShot` keep their signatures, so the roughly 600
  references to the model classes did not change.
- `SyncMissingPrimsToShot` and the GenAnim / Route projections run on the transient objects unchanged.
- `UTheatreTimeline::LoadScene` runs once, when the timeline widget is built. **Entering Shot Design again does not reload
  it; leaving a shot does.** After an in-session upgrade the notice says "Enter any shot and leave it (or restart
  Theatre)". Saves are refused meanwhile (the stale-timeline guard, 4.1).

### 3.3 Session

`FSceneDataSession` (`TheatreSceneDataLoad.h`) is one per scene built from scene data: master path, sequence directory and
name, the sidecar revision last read or written, `bSaveAllowed` and the reason when false, `bSidecarMissing`,
`bUassetRefreshHeld`. After the editor's own sidecar write, `NoteSidecarWritten` stores the new revision so the next load
keeps the objects instead of rebuilding.

---

## 4. Save

### 4.1 The one save

`UTheatreShots::SaveShot` is the single entry every take add, remove, activate, commit and section edit reaches. For a shot
built from scene data it calls `TheatreSceneData::SaveShot` (`TheatreSceneDataSave.cpp`):

1. **Refused** (logged, notice, nothing written) when: the scene is read-only; format 3 is not this session's format;
   theatre_py is not writing format 3; or the sidecar is missing.
2. **USD first.** The shot as the editor holds it goes to `stagelib.save_shot_data`, which merges it into the sidecar and
   saves it (save-through). On failure: an error notice, the in-memory change stays, the uasset is not touched.
3. **Then the uasset refresh** (section 4.2). A failure here is a warning, because USD is already saved.

The save is a documented exception to the house no-save rule, like `build_prim_hierarchy_over`.

Other routes (`ChooseSaveRoute`): a shot not built from scene data saves its package as before (format 2). A format-3
sequence whose timeline was **loaded from the uasset** (just upgraded in this session) is refused (`RefuseStaleUasset`),
because its next load comes from USD and a uasset-only edit would be silently replaced.

### 4.2 The merge (`utils/scene_data.merge_editor_shot_record`)

The editor's in-memory shot is the truth for what it models, with carry-overs so a save cannot lose what the editor has not
seen:

- A take the sidecar registers that is **not** in the editor's base id set was registered by someone else since (Niepce):
  kept as it is.
- An anim-typed registry entry is kept whatever the editor sends.
- A take in both keeps the sidecar's waypoint payload and, when the editor sends none, its authored files.
- A take the editor sends that cannot be stored (file outside the sequence, invalid field) is refused alone, not the whole
  save. If the sidecar already has it, the stored entry is kept.
- A take in the base set that the editor no longer sends was deleted: removed, and its file dismissed.
- The editor never sends the shot id, the dismissed list, the waypoint payload or anim takes.
- The returned base set is the ids the **editor** holds, excluding takes kept from others. Putting those in the base made
  the editor's next save dismiss every Python-registered take (bug found and fixed 2026-11-19).

### 4.3 The uasset refresh and divergence

The refresh exists so an older Theatre (and the rollback) still finds data. It is **temporary**: it goes in December
(section 10).

- **Refresh** = duplicate the in-memory shot into `/Game/sequences/{seq}/{seq}_{shot}` and the scene into `{seq}_master`,
  each stamped with the sidecar revision just written (`SourceSceneDataRevision`, a UPROPERTY on `UTheatreScene` and
  `UTheatreShots`). Also refreshed: every other shot whose uasset is missing or has no stamp (`ShouldRefreshShotUasset`).
- **Held.** While this machine's uasset holds older-Theatre data USD lacks, the refresh is skipped and logged, and the
  uasset is never overwritten until the user runs "Import from older Theatre".
- **Divergence**, per package, on load (`DifferencesToReport`):

  | Uasset state when a format-3 scene opens | Action |
  |---|---|
  | None | Nothing (AC6). |
  | Stamp equals the sidecar revision | Nothing. |
  | Stamp present, different | Ignored silently: another user's newer USD is the normal case (AC7). |
  | **Stamp absent** | An older Theatre wrote it. The uasset is exported and compared with USD (`stagelib.diff_uasset_export`, a dry run of the merge). Any difference gives one persistent warning and holds the refresh. |

- **Import from older Theatre** (`Theatre.SceneData.Import`, or the button): exports this machine's scene uasset, runs
  `stagelib.import_scene_data` (agent-refused, **fill-only**, never overwrites), releases the hold, and the next load
  rebuilds from USD. With a **missing** sidecar the same command is "Rebuild scene data": it builds the sidecar the way the
  upgrade does, with the second confirmation when shots have no older data.
- **Found on disk** = `UTheatreShots::FoundOnDiskTakes` (in memory), shown as "Add to shot" entries in the take "+" menu
  (disabled in the read half, live since the save half; `STimelineOutliner.cpp`). Adding one registers it and makes it
  active. The original design drew a timeline row; the menu is the smaller surface.

Measured on the beta run sheet (lead, cor sc_02, 2026-11-19): a take click saves in about 25 ms (USD) plus about 7 ms (uasset
stamp) against about 2.5 s for the existing take switch. Each click is one sidecar write and two package saves.

---

## 5. Upgrade 1 -> 3 and 2 -> 3

Opening an older sequence by any path offers "made with an older Theatre. Upgrade it?" (doc 105). Console:
`Theatre.Scene.Upgrade [stage path] [usd-only]`. Agents never run it (`THEATRE_AGENT_REFUSED`).

### 5.1 Who runs what

Python cannot read uassets, so the 2 -> 3 step has two halves joined by a JSON file.

1. `TheatreSceneFormat::RunUpgrade` asks `TheatreSceneData::ExportUassets` for this machine's timeline data. It uses the
   scene uasset **already in memory** first, else loads it read-only (never saved). It writes
   `theatre_uasset_export/1` to `{Project}/Saved/Theatre/SceneUpgrade/{seq}_uasset_export_<UTC>.json`. It exports
   the scene uasset's **Shots list** only, never every shot uasset in the folder (a failed delete leaves stale ones).
   No scene uasset on this machine means no file. A failed export stops the upgrade; nothing is written.
2. C++ calls `stagelib.upgrade_scene_format(stage_path, uasset_export_path, usd_only_confirmed)`.
3. Python **picks the backup directory** `{seq}/.theatre_backup/<UTC>/`, copies the export into it as
   `uasset_export.json` (the evidence of what was read), and C++ then deletes its temporary file. If the Python call fails,
   C++ keeps the temporary file and logs where it is.
4. 1 -> 3 runs the 1 -> 2 step, then the 2 -> 3 step, into one backup. Each step stamps **its own target**, so a crash
   between them leaves a consistent format 2.

The step runs only while `previous < 3 <= SCENE_FORMAT_VERSION`. Python raises `UnsupportedSceneFormatError` for a sequence
newer than it writes (it does not return `already`, as the old format-2 code did).

### 5.2 The step: merge the export into the sidecar

Inputs: derivation (needs none), the export's Move fields, and discovery. Rules (`stagelib/_scene_data_upgrade.py`):

- **Fill-only, set-if-unset.** Nothing already in the sidecar is overwritten. A take whose id or file is already registered
  is kept. ShotPrims and ActiveCamera are each set only when the sidecar stores none for the shot (the whole field, not a
  union: a union would re-add a prop the user removed, which has no tombstone).
- **Which shots.** Only shots the scene derives (clips windows). An export shot with no window is not written
  (`shots_not_in_scene`).
- **Discovery.** An unregistered take file that lay sublayers is registered (lay is the truth of what plays). An
  unregistered **inactive** file, for a shot the export covers, is a take the uasset deleted (deleting only deactivates):
  it is **dismissed**. For a shot the export does not cover, it stays "found on disk".
- **Anim-typed files** (`anim_vNNN`, `route_vNNN`) are neither registered nor dismissed. They are reported as
  `anim_takes_not_registered`.
- A take whose file is not on disk is kept and reported in `missing_files`.
- **Backup.** Master, any partial sidecar, and the export. Take files are never rewritten. Uassets are only read.
- **Order.** Backup, write the sidecar (save-through), read it back and verify every planned take, then stamp master 3
  **last**. A crash before the stamp leaves format 2 and a sidecar the re-run merges into.
- **Unsaved work in master** (the light rig after open): the stamp goes in through a fresh copy of the file; master's
  unsaved work is never saved for the user (the `stamp_master` pattern).
- The same planner, against an existing sidecar, is "Import from older Theatre" and "Rebuild scene data".

### 5.3 No uasset data on this machine (the second confirmation)

A machine with no uasset would otherwise build the sidecar from USD alone, and the author's section names, inactive takes,
manual props and active camera would be silently gone from then on. So:

- If there is no export, **or** the export covers **none** of the scene's shots, **or** it is missing **any** scene shot
  (the conservative reading), `upgrade_scene_format` raises `UsdOnlyConfirmationRequired` (message starts
  `USD_ONLY_CONFIRMATION_REQUIRED:`) **before anything is written**. The case "export exists but covers nothing" is the
  trap: a format-2 build on a machine with no scene uasset creates an empty one, which would export cleanly.
- C++ shows a Yes / No dialog naming the shots (**default No**; an unattended run gets No). The console twin needs the
  explicit word: `Theatre.Scene.Upgrade <path> usd-only`. Without it the log names the shots and says nothing was written.
- Confirmed: the shot is built from USD alone. The sidecar is stamped `usd-only` when the export covered no shot, else
  `uassets` (partial coverage is listed in `shots_from_usd_only`).
- **A usd-only shot stores no ActiveCamera and no ShotPrims.** The original design said ActiveCamera would use
  `CreateShot`'s rule in Python. The load derives both instead, so a Python copy of the C++ rule cannot drift from it
  (agent decision, doc 115 section 19). Nothing is lost: the next editor write stores them.
- Any later build on a machine that holds a **stamp-less** uasset for that scene gets the divergence warning and the import.
- The proposed store rule "refuse to import or check in a sequence below format 3" is **not built** (the store is not wired
  to Theatre in 4.0.0).

### 5.4 The export contract `theatre_uasset_export/1`

Pinned by golden files `tests/fixtures/uasset_export_sq78_v1.json` and `uasset_export_sq78_empty_v1.json`, and by the
automation test `Theatre.SceneData.UassetExport` (C++ must produce the file byte for byte, canonical form
`json.dumps(indent=2, ensure_ascii=False) + "\n"`). Full shape in the `_scene_data_upgrade.py` docstring:

- Top: `schema`, `sequence` (must equal the directory name), `shots`.
- Shot: `name`, `shot_duration_seconds` (report only), `shot_prims`, `active_camera` (null for ""), `takes`.
- Take: `uobject_name`, `type`, `name`, `prim` (an absolute prim path, else the take is left out and logged), `is_camera`
  and `is_active` (report only), `file`, `sections`; waypoint takes also carry `authored_files`.
- `file` is `"./<rel>"` relative to the sequence directory, forward slashes, `""` = never recorded. For an anim take it
  is `LastImportedTakeFilePath` when `TakeFilePath` is empty and only when that value is an absolute path (skeletal targets
  store the strings "True" or "False" there). A file outside the sequence is exported absolute and refused (D10).
- **Strict keys:** a missing or unknown key anywhere is refused. A waypoint payload key is an unknown key.
- **Export repairs** (C++, agent decisions): a section with no id or a repeated id gets a deterministic id from
  `seq|shot|take|index`; a second take object with the same name exports under its object path.
- Two-way until December, then frozen with the exporter.

### 5.5 Report

`stagelib.upgrade_scene_format` returns `already`, `previous_format`, `scene_format`, `master`, `steps`, `saved`,
`unsaved_kept`, `backup_dir`, plus per step. The 2 -> 3 part is `scene_data`: `shots` (name, frames, from, active_camera,
prims_added, id), `takes_registered`, `takes_kept`, `takes_found_on_disk`, `dismissed`, `missing_files`,
`anim_takes_not_registered`, `waypoint_paths_not_exported`, `refused`, `mismatches` (including a non-whole frame
duration), `shots_not_in_scene`, `shots_from_usd_only`, `sidecar_shots_kept`, `sidecar`, `sidecar_created`, `revision`,
`source`, `uasset_export`. Every entry is also logged one line each. The editor posts a summary notice.

Animated prims the 1 -> 2 step leaves alone (real takes) are listed in a persistent warning: "re-record their takes".

### 5.6 Tests

- Python (Python 3.13, USD 0.26): `tests/test_upgrade_scene_format_3.py`, `test_scene_data.py`, `test_scene_data_save.py`,
  `test_shot_records.py`.
- C++ automation: `Theatre.SceneData.*` (Paths, Parse, ShotList, DccAnimTakes, Mapping, DisplayActive, Diff, Divergence,
  Save.Route / Record / SectionIds / Divergence, Reload.Plan, ShotEdit.SanitisedLeaf / Plan / IdMap, UassetExport,
  UassetExportRules), `Theatre.SceneFormat.*` (MasterResolution, ClassifyFormat, SequenceDir, Format3, ActiveVersion).
- Beta run sheet: `.crew/RUNSHEET-2026-11-19-beta-format3.md`. **Passed 2026-11-19** (lead, cor sc_02 and sc_03).

---

## 6. Read-only (D3)

What exists:

- **Newer format.** A sequence newer than `CurrentVersion` opens read-only: every layer of its stack and every used layer in
  its folder gets `SetPermissionToSave(false)`, Theatre's save paths refuse (`RefuseSaveIfReadOnly`, `SaveStage`,
  `RunUpgrade`), one persistent notice per sequence per session. It can still be edited in memory. Built in slice A0.
- **Python.** `utils/write_guard` refuses unscoped and `write-*` handlers whose path argument points into a newer sequence.
  `assert_supported` raises on a newer or malformed stamp.
- **C2's own locks.** `TheatreSceneFormat::LockReadOnly` is used when a scene built from scene data may not be saved (format 3
  not this session's format, theatre_py not writing it). A missing sidecar is the soft lock in 3.1.
- **Shot structure edits** are refused (`RefuseShotStructureEdit`) when the scene may not be saved; split is always refused
  on a scene stored in USD.

**Not built: D3 proper.** Nothing in C++ or Python reads `{seq}/.theatre_sync/checkout.json` (grep of `Source/` finds no
mention). So "read-only unless this user holds the checkout", the `CanEditScene` predicate, the viewing-only shot exit and
the close-guard behaviour from doc 117 section 3.1 do not exist. They belong to the show-sync Theatre slice (D1 in doc 115).
Until then, an unmanaged or managed scene is writable in Theatre regardless of any lock.

Open from doc 115 section 14: uasset writes on a read-only scene are not all gated (`WriteSceneAsset`, `CreateNewShotAsset`,
`CreateDuplicateShotAsset`, and `CreateScene`, which the USD path never reaches).

---

## 7. Rollback, per scene

An artist who must go back to format 2:

1. Close the editor (it holds master open in memory).
2. `C:\Python\Python313\python .crew/scripts/c1_undo_format3_upgrade.py <sequence dir>` prints the plan. Add `--apply`.
   - Restamps master `3 -> 2` **in place**. Nothing else in master changes, so work saved to master after the upgrade is
     kept. (Before 2026-11-19 the script copied the pre-upgrade master back and lost that work.)
   - **Moves** the sidecar to `{seq}/.theatre_backup/<UTC>_rollback/`. Never deletes it. If the upgrade found a sidecar
     already there, that copy is put back.
   - Take files are never touched.
3. Run `.crew/scripts/c1_enable_format3.py --revert` so theatre_py writes 2 again, or the scene opens read-only as newer.

The format-2 timeline then comes from this machine's uasset, which every format-3 save refreshed. **Lost to it:** saves made
while the refresh was held or reported "not refreshed", Python-registered takes not yet saved from the editor, refused stale
edits, and the ids and dismissed list.

---

## 8. Shot edits on format 3

Full account in doc 117. Summary:

- `ApplySceneDraft` calls `UTheatreTimeline::ApplySceneDraftToSceneData` for a scene built from scene data. The format-2
  body is untouched.
- The pure `PlanShotStructureApply` orders the steps: additive steps (shot files, then new / copied records, then moved
  records, then resizes), then the **playlist (clips layer) as the commit point**, then deletions.
- New agent-refused handlers: `stagelib.create_shot_record`, `copy_shot_record`, `move_shot_record`, `remove_shot_record`,
  and `write_shot_records(remove=)`. Duplicate gives new ids; rename keeps them.
- A sanitised-name collision is refused at name entry (`GetShotNameTakenReason`). At format 3, `/Game` uassets no longer
  decide whether a name is free.
- **Split is refused.** Its Python half (`split_shot_files`) does not exist, and an anim take's `TimeOffset` has no place in
  the sidecar.
- Undo is the draft (Discard). There is no `FScopedTransaction`.
- Delete removes the shot's record (lossy, like deleting the shot uasset at format 2). The folder stays on disk and, having
  no window, is not a shot.

---

## 9. Known gaps in 4.0.0

Everything here is recorded in doc 115 sections 14, 16 and 19-21 unless a source is named.

1. **Stamp-less uassets right after an upgrade.** A take the upgrade registered from a shot's layout or from disk (never
   in the uasset, for example an `import_camera_take` camera) shows a persistent "older Theatre data differs" notice and
   holds the uasset refresh, because the uassets are unstamped. Workaround: click "Import from older Theatre" (adds
   nothing, releases the hold). The real fix is stamping the uassets at upgrade time (new package-save code in the upgrade
   path). Not built.
2. **Take names stored as the literal "None".** Every C++ writer and reader does it alike, so it round-trips. A future fix
   must read "None" as empty.
3. **Untested:** 1 -> 3 on a format-1 sequence that **has shots** (sc_01, sc_04). The run sheet's sc_03 had no shots. A take
   click while the sidecar is missing (the `REFUSED` line).
4. **The timeline model is keyed on `MVL_SCOPE`, not on the opened stage.** `LoadSceneFromUsd` falls back to the uasset path
   when the sequence differs from `MVL_SCOPE` (log: "this session's sequence (MVL_SCOPE) is ..."). The original design
   (3.2) said the name comes from the stage's directory. `GetShotNameTakenReason`, `CreateShot`, the asset paths and others
   still read `MVL_SCOPE` (`TheatreTimeline.cpp`). Opening a second scene in one session is not safe (doc 117 risk 6).
5. **`TAKE_TYPE_MISMATCH` is wrong for waypoint and animation takes on a camera prim.** The take menu creates them;
   theatre_py flags any non-camera, non-vcam take on a camera prim.
6. **Anim take duration unit** (section 1).
7. **Anim takes made inside Theatre** live in this machine's uasset only; only DCC exports are shown from disk. On a fresh
   machine the rest are not in the timeline although their USD still plays.
8. **`Theatre.RebuildSceneClips` and `Theatre.RepairShotCameras`** still walk `/Game` uassets and can put a deleted shot back
   in the playlist. They are being changed to refuse on format-3 scenes (in progress, 4.0.1). Until then: do not run them on
   upgraded scenes.
9. **`create_shot` still builds its path from environment variables** and the first two parts of the scene path (doc 117
   risk 6). Add and resize use it.
10. **Per-click re-read cost** is unmeasured beyond the run sheet. Each take click is one sidecar write and two package
    saves.
11. **Stale comments in code.** The docstrings of `stagelib/upgrade_scene_format.py` (lines 22-25) and
    `_scene_data_upgrade.py` (GATING) still say `SCENE_FORMAT_VERSION` "is still 2". It is 3. `utils/theatre_compat.py`
    still says MIN "stays 1". It is 2. The code is right; the comments are not.
12. **Upgrade is per scene, on the artist's own machine**, never run centrally and never silent. An older Theatre opens an
    upgraded scene read-only.

---

## 10. December retirement of the uasset

**Delete:** the uasset refresh, `SourceSceneDataRevision` and the divergence check, and every `/Game/sequences` package save
and load path in `TheatreTimeline` and `UTheatreShots`.

**Keep (question Q7, not ruled in doc 115 sections 14-21):** the uasset exporter and the model UPROPERTY layout it reads.
Doc 105 says Theatre reads every older format. After December, a format-2 scene with uassets can only be upgraded fully
through the exporter. Without it the upgrade degrades to `usd-only`.

---

## 11. One-way doors, as shipped

| Item | Door |
|---|---|
| Sidecar name and location `{seq}/{seq}_theatre.usda`, never composed | **One-way** |
| Prim, attribute and token names, relative-asset rule (2.3) | **One-way** |
| Take id recipe and the namespace uuid (2.4) | **One-way** |
| `theatre:shot:id` (uuid, written once, kept on rename) | **One-way** |
| Registry stores existence and metadata only; active = lay sublayers; dismissed list | **One-way** |
| `theatre:section:animationDurationSeconds` (seconds) vs C++ frames | One-way **and open** (section 1) |
| Export `theatre_uasset_export/1` | Two-way until December |
| Transient model, save-through, the refresh | Two-way |
| Newer = read-only | Two-way |

These became permanent with the first artist's upgrade.

---

## 12. The original open questions and how they ended

| # | Question | Outcome |
|---|---|---|
| Q1 | Downgrade vs AC7 | USD wins. Warn with the diff, offer an explicit additive import. **Built** (4.3). |
| Q2 | Upgrade with no uassets | Second confirmation, stamped `usd-only`. **Built** (5.3). "The store refuses format < 3" **not built**. |
| Q3 | Scene with no `.theatre_sync/` | Writable. Moot until D3 is built (section 6). |
| Q4 | Newer format | Read-only with a notice. **Built** (A0). |
| Q5 | Waypoint payload in UE units | **Superseded**: not exported (lead 2026-11-16). |
| Q6 | theatre_py pinned per build? | Yes (lead ruling 6, doc 115 section 9): `THEATRE_BUILD_MIN` / `MAX`, checked by the dispatcher. |
| Q7 | December: keep reading uassets? | Not ruled in the sources read. Section 10. |

### Where each out-of-date note from doc 115 landed

| Doc 115 note | Fixed in |
|---|---|
| 5.1 file handoff, Shots list, in-memory first | 5.1 |
| 5.3 usd-only stores no ActiveCamera / ShotPrims | 1 (ShotPrims, ActiveCamera), 5.3 |
| 5.4 `waypoint_payloads` -> `waypoint_paths_not_exported` | 1 (waypoint takes), 5.5 |
| 5.5 golden has no waypoint payload | 5.4 |
| 6.2 / S3 newer -> read-only built in A0 | 3.1, 6 |
| Section 1 `LastImportedTakeFilePath` | 5.4 |
| F7 float durations | 1 (UTheatreShots) |
| 3.1 row 2 (missing sidecar) | 3.1 |
| 3.3 (write path) | 4.1 |
| 3.4 (divergence) | 4.3 |
| S4 (load / save slice) | 3, 4 |
