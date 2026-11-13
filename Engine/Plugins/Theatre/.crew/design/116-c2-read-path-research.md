# 116 - C2 read path: research note (slice C2, first half)

Status: research for the C2 read half (doc 112 S4, doc 115 row C2). Every claim below was checked in source on
2026-11-13. Line numbers are as of that date; doc 112's line numbers predate the scene-draft work and are stale.

Note: there is already a `116-brief-maya-theatre-publish-bridge.md`. This file was named by the brief; the number is
shared, the file names differ.

## 1. Where the timeline data is loaded from today

| What | Where it comes from | Source |
|---|---|---|
| Scene object | `StaticLoadObject(UTheatreScene, "/Game/sequences/{MVL_SCOPE}/{MVL_SCOPE}_master...")` | `TheatreTimeline.cpp:656` (`LoadScene`, 638-687) |
| No scene uasset | `CreateScene` creates AND SAVES an empty one, ungated by the A0 read-only check | `TheatreTimeline.cpp:662`, `689-766` (save at 753) |
| Shot list and order | `UTheatreScene::Shots`, hard `TObjectPtr`s, loaded with the scene package | `TheatreScene.h:29`, `TheatreTimeline.cpp:677` |
| Takes | `UTheatreShots::ActorTakes` / `CameraTakes`, `Instanced` subobjects of the shot package | `TheatreShots.h:47-52` |
| Shot frames | `ShotStartFrame` (1001), `ShotDuration` (seconds) UPROPERTYs; `GetFrameCount = round(ShotDuration * TargetFps) + 1`; `EndFrame = ShotStartFrame + count - 1` | `TheatreShots.h:91-100`, `TheatreShots.cpp:730-745` |
| Scene frames | Never the stored `StartFrame`/`EndFrame`: `RecomputeShotStartFrame` accumulates each shot's frame count; end = sum - 1 | `TheatreTimeline.cpp:679-682`, `2691-2721` |
| ShotPrims | UPROPERTY; `SyncMissingPrimsToShot` adds every chr / camera slot on each shot load and saves | `TheatreShots.h:104`, `TheatreTimeline.cpp:2412-2453` |
| ActiveCamera | UPROPERTY | `TheatreShots.h:108` |
| Active take | `bIsTakeActive` UPROPERTY on each take (not read from USD) | `TheatreTakeBase.h:83` |
| GenAnim / Route takes | Transient projections rebuilt from USD on `OnShotLoad` (`TheatreGenAnim::OnShotLoaded`, `TheatreRoute::OnShotLoaded`); never in the take arrays | `TheatreShots.h:72-86`, `TheatreShots.cpp:176-179` |
| Camera / VCam / waypoint section spans | `FTheatreCameraSection` / `FTheatreWaypointSection` `StartFrame`/`EndFrame`, set by `CommitSection` (`SectionLength = (End-Start)/TargetFps`) | `TheatreCameraTake.cpp:445-460` |
| Waypoint authoring data | `FTheatreWaypointSection::Waypoints` + orientation fields + private `bWaypointsDirtySinceBake`, `AuthoredTakePaths` | `TheatreSection.h:203-236`, `TheatreWaypointTake.h:309-324` |

`LoadScene` is called from `STheatreTimeline::BuildWidget` on every build (`STheatreTimeline.cpp:622`), from
`SOutlinerShotsRow::Construct` when no scene is loaded (`STakeRow.cpp:543`), and from `LoadShot` (`TheatreTimeline.cpp:2328`).
`StaticLoadObject` returns the already-loaded object, so repeated calls keep object identity. A USD-built scene must
keep that property or `CurrentShot` dangles.

Uasset saves (all keyed on `GetPackage()`): `AddPrimToCurrentShot` (`TheatreTimeline.cpp:521`), `SaveScenePackage`
(787), `WriteSceneAsset` (774, ungated), `SyncMissingPrimsToShot` (2450), `CreateScene` (753, ungated),
`CreateNewShotAsset` (976, ungated), `CreateDuplicateShotAsset` (1647, ungated), `UTheatreShots::SaveShot`
(`TheatreShots.cpp:390-400`), which every take add / remove / activate / commit reaches.

## 2. What `querylib.get_scene_data` returns

`theatre_py/python/utils/scene_data.py:400-507`. Keys: `sequence`, `sequence_dir`, `scene_format`, `writable`,
`registry_source` (`"sidecar"` | `"none"`), `sidecar` (`file`, `version`, `revision`, `source`) | null, `start_frame`,
`end_frame`, `shots[]`, `problems[]`.

Per shot: `name`, `window` [start, end] | null, `start_frame`, `shot_start_frame`, `shot_end_frame`,
`duration_frames` (= end - start, exclusive), `fps`, `active_take_files`, `shot_prims` (null = not stored),
`active_camera`, `takes[]` (registry: `id`, `type`, `name`, `prim`, `file` (relative "./..." or null), `sections[]`
(`id`, `name`, `start_frame`, `end_frame`, anim extras), `authored_files`, `waypoint_payload`,
`waypoint_payload_version`, plus `active`, `file_exists`), `unregistered_active[]` and `found_on_disk[]` (`file`,
`prim_name`, `prim`, `prefix`, `version`, `type`, `active`), `dismissed[]`.

Facts that shape the read path:

- **The sidecar is read only when `3 <= format <= SCENE_FORMAT_VERSION`** (`scene_data.py:431`). Today
  `SCENE_FORMAT_VERSION` is 2, so `registry_source` is never `"sidecar"` in any shipped combination: a format-3 scene
  is FORMAT_NEWER (derived data only), and a sidecar on a format-2 scene is SIDECAR_IGNORED. **The C2 read path is
  therefore dormant until the C1/B3 bump.** To let the lead test it now, this slice adds a read-only
  `preview_format_3` flag (section 5).
- Python's scene `end_frame` = start + sum(end - start). C++'s scene end = sum(end - start + 1) - 1. They differ by
  (shots - 1). Harmless: C++ recomputes the layout from the shots and never reads Python's scene frames.
- `writable` is false for any format above `SCENE_FORMAT_VERSION`; C++ reads its own read-only state instead
  (`TheatreSceneFormat::IsStageReadOnly`).

## 3. The mapping (USD -> in-memory objects)

| Model field | From | Rule |
|---|---|---|
| Scene `Name` | `sequence` | `{seq}_master`, the name the uasset carries (shown in the outliner) |
| Scene shot list / order | `shots[]` order | Clip-window order. **Updated 2026-11-13** (lead ruling, doc 115 section 15.1): with a clips layer, a shot folder with no window is not a shot; theatre_py drops it (`SHOT_FOLDER_NOT_IN_SCENE`) and the C++ mapping drops it too (`shot_list_source`, inferred when an older theatre_py omits it). Only with no clips layer are the folders the shots, by name |
| Shot `ShotName` | `shots[].name` | |
| Shot `ShotStartFrame` | `shot_start_frame` | 1001 when absent (+ problem) |
| Shot frame count | `duration_frames + 1` via `SetFrameCount` | Inclusive count, so `EndFrame == shot_end_frame`; independent of shot fps vs target fps |
| Shot `StartFrame` (scene place) | recomputed | `RecomputeShotStartFrame`, as today |
| `ShotPrims` | `shot_prims` | Stored list as is; null = empty. `SyncMissingPrimsToShot` adds chr / camera slots on shot load (in memory; its save is refused on a read-only scene) |
| `ActiveCamera` | `active_camera` | Null = `FindDefaultActiveCamera()` (CreateShot's rule, doc 112 5.3) |
| Take class | `type` | camera -> `UTheatreCameraTake`, vcam -> `UTheatreVCamTake`, waypoint -> `UTheatreWaypointTake`. anim -> not built (ruling 12, last row); the entry is noted `ANIM_TAKE_NOT_MODELLED` |
| Take `Name` / `ParentPrimPath` | `name` / `prim` | |
| `bIsCamera` (which array) | prim type on the stage (`UTheatreStatics::IsCameraPrim`) | doc 112: derived from the prim, not the type. Camera prims legitimately carry waypoint and anim takes (`STimelineOutliner.cpp:302-326`) |
| `TakeFilePath` | `file` | Absolute (sequence dir + relative path); empty = never recorded |
| `bIsBaked` | `file_exists` | |
| `bIsTakeActive` | `active` (lay sublayers) | Set directly, never through `SetTakeActiveState` (that dispatches USD activation). A prim with no active take: its newest registered take with no file is shown active (doc 112 2.4); nothing is stored |
| Sections | `sections[]` | `SectionId` = FGuid parsed from the id (text round-trips), `Name`, `StartFrame`, `EndFrame`, `SectionLength = (end-start)/TargetFps` (as `CommitSection`) |
| Waypoint `AuthoredTakePaths` | `authored_files` | Absolute |
| Waypoint path (`Waypoints`, orientation, dirty flag) | `waypoint_payload` | **Not read in this slice**: the payload's JSON layout is defined by the exporter (C1) and does not exist yet. The take shows with its bake and sections, no path; the payload is kept in memory untouched for the save half; a warning names each such take |
| Take id | `id` | New transient `UTheatreTakeBase::SceneDataTakeId` (FGuid). Not `TakeId`: GenAnim / Route takes already declare `FString TakeId` |
| Unregistered sublayered files | `unregistered_active[]` | Shown as normal active takes: type from Python, name = version folder (`niepce_v004`), one section spanning the shot, no id. Anim-typed ones are skipped: theatre_py types choreoGRAPH prop recordings (`route` prefix) as anim, and the Route projection already shows them |
| Found on disk | `found_on_disk[]` | `UTheatreShots::FoundOnDiskTakes` (in memory), listed in the take "+" menu as "Found on disk", "Add to shot" stubbed (save half) |
| `UTheatreAnimTake` objects | **the uasset**, then **disk** | Lead ruling 2026-11-12 (doc 115 section 12): the registry does not model anim takes, leave them alone. They are duplicated from this machine's shot uasset into the in-memory shot, unchanged. **Added 2026-11-13** (ruling 15.4): DCC anim files under `{shot}/takes/<asset>/anim/<versionnum>/` (`dcc_anim_takes`) that no carried take covers (same file) are built READ-ONLY (`UTheatreAnimTake::InitFromDiskReadOnly`): active = lay payloads the file, length in frames from the file |

## 4. Consumers of these objects (none needs to change for the read half)

| Consumer | Reads | Source |
|---|---|---|
| choreoGRAPH | `GenAnimTakes` / `RouteTakes` projections (rebuilt from USD on shot load, unaffected), `ShotPrims` (cast list), `GetActiveTakeForPrim` before activating a character | `TheatreBlockingMode.cpp:963`, `TheatreCharacterActivation.cpp:42`, `TheatreBlockingBakeController.cpp:693` |
| Recording (controller, VCam, waypoint, Niepce adopt) | `GetCurrentShot()`, `CommitSection` -> `SaveShot`; `AdoptCameraTake` resolves the timeline's current shot | `TheatreCameraTake.cpp:445`, `TheatreVCamTake.cpp:1500-1525`, `TheatreCameraTakeLibrary.cpp:25` |
| Camera take timeline | `ShotPrims`, `FindTakesForPrim`, `GetActiveTakeForPrim`, sections | `STimelineOutliner.cpp:477, 692, 924`, `STheatreTimeline.cpp:500, 533`, `SCameraConsoleTimelineBar.cpp:360, 845` |
| Shot Design / scene view | `GetShots()`, shot frames, `ActiveCamera` | `STakeRow.cpp:577-766`, `STimelineShotSection.cpp:591`, `TheatreEditor.cpp:2221` (`EnterSceneMode`) |
| Render launcher | `GetShots()`, `ActiveCamera` | `TheatreRenderLauncher.cpp:304, 538, 594` |
| Mocap review | `ShotPrims`, `GetTakeUsdPath` (anim takes) | `STheatreMocapReview.cpp:302, 712, 1075` |
| `Theatre.RepairShotCameras` | Scans `/Game/sequences` packages, not the model | `TheatreTimeline.cpp:2995-3011` |

Doc 112's "verify" items: `TakeUsdPath` has readers, but only for anim and GenAnim takes (`TheatreShots.cpp:131`,
`TheatreAnimTake.cpp:83/132`, `STheatreMocapReview.cpp`), so it maps to nothing for camera / vcam / waypoint takes.
`FTheatreCameraSection::Transforms` on a VCam take is written once (`TheatreVCamTake.cpp:1520`) and read by nothing
after (the USD write at 1535 reads the worker's local map): droppable as doc 112 says.

## 5. Can the read half land without the save half?

**Yes, with one guard.** Objects built from USD are only unsafe if something saves them as the truth while the
sidecar is not updated: edits would land in the uasset only and be reverted (with a warning) on the next load.

- In this build a sidecar is only read at format 3 (or by the preview flag, also format 3). C++
  `CurrentVersion` is 2, so A0 makes every format-3 scene READ-ONLY and refuses every gated uasset and USD save.
  Nothing built from USD can be saved.
- The guard: if a scene built from USD is ever writable (C1 bumps `CurrentVersion` before the save half lands), the
  read path locks the sequence read-only itself, with a notice. The read half can never cause edit loss.
- The objects live in the transient package, so the editor's own "Save All" never sees them.

So the slice proceeds. Gaps found that belong to later slices are listed in doc 115 section 14.

## 6. Findings outside this slice

1. **Python flags legitimate takes.** `TAKE_TYPE_MISMATCH` (`scene_data.py:484-488`) treats any non-camera / non-vcam
   take on a camera prim as a mismatch, but the take menu creates Animation and Waypoint takes on cameras
   (`STimelineOutliner.cpp:302-326`). The upgrader (B3) will report every such take. Not changed here (the A3 owner's
   call).
2. **Anim takes have no home at format 3.** Ruling 12 keeps them out of the registry, and doc 112 D9 never opens the
   uasset at format 3. On a machine with no uasset they disappear from the timeline (their USD still plays). Needs a
   lead decision before C1 ships.
3. **Ungated uasset writes on a read-only scene:** `CreateScene`, `WriteSceneAsset`, `CreateNewShotAsset`,
   `CreateDuplicateShotAsset` save without `RefuseSaveIfReadOnly`. The read path avoids `CreateScene`; the rest is
   D1's.
4. **The waypoint payload layout is undefined.** Doc 112 2.5 names a few fields ("locationUeCm, directionUeRotator, and
   so on"). It is a one-way door that C1's exporter must settle; the read half does not invent it.
5. **Anim duration unit.** Doc 112 / A3 store `theatre:section:animationDurationSeconds`, but C++
   `FTheatreAnimationSection::AnimationDuration` holds FRAMES (`TheatreAnimTake.cpp:140` stores `NumFrames`, `:151`
   returns it as the take length in frames). Moot while ruling 12 keeps anim takes out of the registry; a one-way
   naming issue if anything ever writes it.
