# 112 — Scene format 3: scene and shot data in USD, and the 2 -> 3 upgrader

Status: DESIGN (architect, 2026-11-11). Not built. Brief: doc 110 (D8, D9, D10, D3, AC6-8). Siblings: doc 111
(store / lock / transport, owns `.theatre_sync/checkout.json`), doc 113 (previz pinning). Rules: doc 105.

Nothing in this document is a lead ruling unless it cites doc 110 or doc 105. Everything else is an **agent proposal**
and is labelled as such where it matters. Open questions for the lead are in section 8.

---

## 0. What reading the code changed

These findings shape the design. Each was checked in source on 2026-11-11.

| # | Finding | Where | Consequence |
|---|---|---|---|
| F1 | Format-2 C++ does **not** refuse a newer format. It returns quietly when `Found >= CurrentVersion`. | `TheatreSceneFormat.cpp:363` | A shipped format-2 build opens a format-3 scene with no warning. |
| F2 | theatre_py does not refuse a newer format either. `upgrade_scene_format` returns `already: True` for `previous >= SCENE_FORMAT_VERSION`. `_take_trs_upgrade` only tests `< SCENE_FORMAT_VERSION`. No reader raises on a newer value. | `upgrade_scene_format.py:189`, `_take_trs_upgrade.py:110` | Same as F1, on the Python side. |
| F3 | Most of what the uassets hold can **already be derived from USD**. Shot list and scene windows come from the clips layer's `set1` (`scene_format.scene_clip_windows`). Shot frames come from the shot root's start/endTimeCode. The active takes are lay's non-edits sublayers (`sequence_layout`). GenAnim and Route takes are already Transient projections of USD (`TheatreShots.h:72-86`). | `scene_format.py`, `TheatreShots.h` | Format 3 stores only what cannot be derived. Less schema, fewer one-way surfaces, and less that an older build can make diverge. |
| F4 | What **only** the uasset holds: the take registry (which take UObjects exist, their type, name and file), inactive and empty takes, section names, ids and spans, `ActiveCamera`, manually added `ShotPrims` (props), and **all waypoint authoring data**. The waypoint data never reaches USD: "The waypoints and the curve through them are authoring data and never reach USD" (`TheatreWaypointTake.h:17`). | take headers | This is the real migration payload. Waypoint paths are the largest item, and they exist on one machine only. |
| F5 | Deleting a camera / VCam / controller take only **deactivates** its sublayer. The take file stays on disk (`TheatreShots.h:179-183`, `deactivate_take.py`). | | A take file on disk does not mean the take is live. Discovery from disk alone would bring deleted takes back. |
| F6 | `UsdStagePath` (scene and shot) is an **absolute, machine-local path**. | `TheatreShots.cpp:528` | Must never be moved to USD (D10 in spirit). Drop it. |
| F7 | Shot length is rounded two ways. `CreateShot` sums `CeilToInt(ShotDuration * fps)` (`TheatreTimeline.cpp:896`). `SetEndFrame` truncates `(int32)(ShotDuration * 24)` (`TheatreShots.cpp:662`). | | They disagree by one frame for a duration that is not a whole number of frames. Format 3 stores integral frames, taken from the shot root (section 1). |
| F8 | On a machine with no scene uasset, a format-2 build creates an **empty** one (`LoadScene` -> `CreateScene`, `TheatreTimeline.cpp:628-632`). Its `CreateShot` still writes USD (`create_shot` and `AddShotClip`). | | Old-build shot additions reach USD. Its take metadata does not. See section 6. |
| F9 | `UTheatreShots` / `UTheatreScene` are referenced about 600 times across about 90 files. | grep | Keep them as the in-memory model. Change where they come from, not what they are. |

---

## 1. Field inventory

Classes:

- **Move**: stored in the new sidecar layer (section 2).
- **Derive**: rebuilt from USD on load and never stored twice.
- **Local**: UI or session state that stays out of USD.
- **Drop**: not carried forward.

"Writer" is who sets the field today.

### UTheatreScene (`TheatreScene.h`)

| Field | Type | Meaning / writer | Class | Rule |
|---|---|---|---|---|
| Name | FName | `{seq}_master`, set by `CreateScene` | Derive | From the sequence directory name. |
| Shots | TArray<UTheatreShots*> | Shot list, `CreateShot` | Derive | Order and names from the clips layer `set1` `active` / `assetPaths` (`scene_clip_windows`). If there is no clips layer, the shot directories sorted by name (`sequence_layout`). **A shot folder with no window in the clips layer is not a shot** (lead ruling 2026-11-13, doc 115 section 15.1): it is left out and reported as `SHOT_FOLDER_NOT_IN_SCENE`, never listed (a deleted shot keeps its folder). Built 2026-11-13 in theatre_py `derive` and the C++ read mapping (`shot_list_source`). |
| UsdStagePath | FString | Never set by current code | Drop | F6. |
| StartFrame | FFrameNumber | Default 0 | Derive | First clip window start, or 0. |
| EndFrame | FFrameNumber | `CreateShot`: sum of shot frame counts | Derive | Sum of `(end - start)` of the shot roots in clip order. This equals today's `NewTotal` whenever durations are whole frames (F7). |
| OnStart/EndFrameChanged | delegates | | Local | Runtime only. |

### UTheatreShots (`TheatreShots.h`)

| Field | Type | Meaning / writer | Class | Rule |
|---|---|---|---|---|
| ShotName | FName | `CreateShot` | Derive | From the clip asset path or the shot directory. |
| (new) shot id | - | The sidecar writer | **Move** (new) | `string theatre:shot:id`, a UUID: the shot's permanent identity (lead ruling 2026-11-13, doc 115 section 15.2). See 2.4. |
| UsdStagePath | FString | Legacy `LoadOrCreateShotLayer` (dead path) | Drop | F6. |
| ActorTakes / CameraTakes | Instanced TArray | `AddTakeForPrim`, `RemoveTake`, `RepairCameras` | **Move** | Becomes the take registry (2.4). Which list a take sits in is **derived** from the prim type. A camera prim goes in CameraTakes with bIsCamera = true. This is the same test `BuildTakesMap` uses (`IsCameraPrim`). The upgrader reports any take whose stored bIsCamera disagrees. |
| GenAnimTakes / RouteTakes | Transient maps | Projections | Derive | Unchanged. Already USD-sourced. |
| StartFrame | FFrameNumber | Shot's place on the scene timeline | Derive | Its clip window start. |
| ShotStartFrame | FFrameNumber | 1001 | Derive | Shot root `startTimeCode`. |
| ShotDuration | float s | `CreateShot` | Derive | `(endTimeCode - startTimeCode) / fps`. Integral frames are now the stored truth (F7). |
| EndFrame | FFrameNumber (persisted, VisibleAnywhere) | `SetEndFrame` | Derive | Shot root `endTimeCode`. |
| ShotPrims | TArray<FString> | `AddPrimToShot`, `PopulateInitialPrims` (auto: chr and camera slots), `RepairCameras` | **Move** | `rel theatre:shotPrims`. The automatic chr / camera members are re-added by `SyncMissingPrimsToShot` on every load anyway. Storing the full list keeps manual props and the order. |
| ActiveCamera | FString | `CreateShot`, `AddTakeForPrim`, `SetActiveCameraActor`, `RepairCameras` | **Move** | `rel theatre:activeCamera`. |
| UsdStageActor, ShotActors, ShotLayer, ActorTakesMap, CameraTakesMap | transient / runtime | | Local | Unchanged. |

### UTheatreTakeBase (`TheatreTakeBase.h`), all take types

| Field | Type | Class | Rule |
|---|---|---|---|
| TakeType | enum | **Move** | `token theatre:take:type`. The token names the class: `camera`, `vcam`, `anim`, `waypoint`. Never the enum integer. GenAnim and Route are never registry entries. |
| Name | FName | **Move** | `string theatre:take:name`. |
| ParentPrimPath | FString | **Move** | `rel theatre:take:prim`. |
| bIsBaked | bool | Derive | The take file exists. For waypoint takes, the file exists and the take is not dirty (payload). |
| bIsCamera | bool | Derive | From the prim type (see ActorTakes above). |
| ParentShot | UTheatreShots* | Derive | Hierarchy. |
| CurrentSectionId | int32, Transient | Local | Already transient. |
| bIsTakeActive | bool | Derive | Active means the take file is one of lay's sublayers. That is what actually plays. Rule for a prim with **no** sublayered take, for example a freshly added empty take: its newest registry entry is shown active in the UI. Nothing is stored. *Agent proposal*: losing "which empty take was selected" on reload costs one click and stores no second truth. |
| TakeUsdPath | FString (VisibleAnywhere) | Drop, after a check | Set only through `SetTakeUsdPath`. S4 must confirm there is no reader. If one exists, it maps to `theatre:take:file`. |
| TakeFilePath | FString (absolute) | **Move** | `asset theatre:take:file`, **relative to the sidecar**. It is empty for a take that has never been recorded. |

### Camera / VCam take sections (`FTheatreCameraSection`)

| Field | Class | Rule |
|---|---|---|
| SectionId (FGuid) | **Move** | `string theatre:section:id`. |
| Name | **Move** | `string theatre:section:name`. Examples: "Niepce", "choreoGRAPH". |
| SectionLength (s) | Derive | `(end - start) / fps`. |
| StartFrame / EndFrame | **Move** | `int theatre:section:startFrame` / `endFrame`, shot-local (1001-based), exactly as `CommitSection` stores them. |
| Transforms (`TMap<FFrameNumber, FTransformInfo>` incl. lens intrinsics) | **Drop** | A recording cache. Playback reads the USD take: "FTheatreCameraSection::Transforms is never read for camera takes" (`TheatreCameraTake.h:77`). S4 must confirm the VCam take has no reader either. Dropping it also removes the biggest item from the uasset. |

Camera and VCam takes hold **one** current file and, after re-recording, one section (`CommitSection` and `KeepOnlySection` overwrite). The schema still allows several sections, as the class does.

### Anim take (`UTheatreAnimTake`, `FTheatreAnimationSection`)

**Superseded for the registry by lead rulings 2026-11-12 and 2026-11-13** (doc 115 sections 12 and 15.4): anim takes
are exported from a DCC into `{shot}/takes/<asset>/anim/<versionnum>/` and are left alone. The registry does not model
them. A machine whose uasset does not hold one shows it **read-only, from disk** (`get_scene_data` `dcc_anim_takes`;
active = lay payloads the file; length read from the file, in frames). Nothing about them is written. The table below
is kept as the record of what the uasset holds.

| Field | Class | Rule |
|---|---|---|
| Sections: id / name / start / end | **Move** | As for camera sections. |
| AnimationFilePath | **Move, as provenance** | `string theatre:section:sourceFile`. It is a **string, not an asset**. It is the DCC export the user picked, often outside the sequence and machine-local. Nothing may resolve or sync it (D10 in spirit). |
| AnimationName, AnimationDuration | **Move** | `string theatre:section:animationName`, `double theatre:section:animationDurationSeconds`. |
| LastImportedTakeFilePath | **Move** (merged) | This is the take file the anim take sublayers. It becomes `theatre:take:file` when TakeFilePath is empty. If the two disagree, the upgrader reports it. |
| AnimationLayer (UE::FSdfLayer) | Local | Runtime handle. |

### Waypoint take (`UTheatreWaypointTake`, `FTheatreWaypointSection`)

| Field | Class | Rule |
|---|---|---|
| Sections: id / name / start / end | **Move** | As above. |
| Waypoints[] (Location, TravelTimeToNext, WaitTime, bCustomDirection, Direction) | **Move** | Payload (2.5). |
| bAutoOrient, RotationOffset, bKeepTangentRelative, TangentRelativeRotation | **Move** | Payload. |
| bWaypointsDirtySinceBake | **Move** | Payload. It must persist so that a reopened shot cannot make a stale bake look current. |
| AuthoredTakePaths[] | **Move** | `asset[] theatre:take:authoredFiles`, relative paths. |
| Transforms, BoneTransforms (recording caches) | **Drop** | The bake is in the take file. `WriteToUsd` is the only reader of BoneTransforms and is a legacy path. |
| CurveCache, CaptureWorker | Local | Already runtime only. |

### GenAnim / Route takes

Nothing to move. All of their UPROPERTYs (marks, State, bActive, SlotName / SlotKey, the Route section) are projections that are rebuilt from USD. `ETheatreTakeType::GenAnimTake` and `RouteTake` are never written to a package (`TheatreTakeBase.h:26-34`).

### Local UI state that stays out of USD

- CurrentSectionId and section selection.
- View range.
- `ManualFocusDistanceOverridesCm` (one session only).
- Focus Method (it has no USD attribute, `TheatreShots.h:184`).

None of these are persisted today, so this design changes nothing for them.

---

## 2. Schema

### 2.1 Where the data lives — Door: one-way

**Decision: its own layer, `{seq}/{seq}_theatre.usda`, a sidecar that is never sublayered, referenced or payloaded by any stage.** It is not master's `customLayerData`.

| Concern | Sidecar | Master customLayerData |
|---|---|---|
| Write contention | Writes touch only this file. | Master is routinely dirty with unsaved user work (the light rig after open; doc 105 `_write_dirty`). Every take registration would have to save master with the user's work, or repeat the fresh-copy-and-export dance. |
| Composition / stage notices | Not composed, so no resync risk. | Master is in every shot root and the scene root. Changing its metadata on each take record raises layer-change notices on the live stage actor (cost unmeasured). |
| Visibility from shot / scene roots | Not needed. `customLayerData` is not composed either. Readers find the sidecar through `find_sequence_dir` from any layer, exactly as `ReadSceneFormat` finds master today. | Same lookup. No advantage. |
| Typing | Prims with typed attributes and relationships. Readable in usdview and diffable. | One VtDictionary. No relationships. A large nested blob. |
| Clips / manifest pipeline | Cannot pick it up: it is never in a layer stack that `flatten_stage_for_clip` or `GenerateClipManifestFromLayers` sees. | Not picked up either. |
| Size | Waypoint payloads and many takes stay out of the most-opened file. | Grows master. |
| Pinning | One pinned layer. | Master is already pinned. |

The format stamp **stays on master** (doc 105). Format 3 means the sidecar exists and is the source of truth for everything in "Move" above.

### 2.2 Versions

- The scene format goes **2 -> 3**. C++ `TheatreSceneFormat::CurrentVersion = 3` and Python `SCENE_FORMAT_VERSION = 3` change in the same change.
- The sidecar carries its own `customLayerData["theatre:sceneDataVersion"] = 1` (int). This follows the doc 105 per-file-type precedent (route, direction, GenAnim). The reader matches it **exactly**. The first bump must make it read version 1. A newer value is refused. *Agent proposal*: a sidecar-only additive change can then bump this version without forcing an upgrade prompt on every sequence.
- `customLayerData["theatre:sceneDataRevision"]` (string, a new UUID on every save). It is used only for uasset divergence detection (3.4). It is not a version.
- `customLayerData["theatre:sceneDataSource"]` (string): `"uassets"`, `"usd-only"` or `"theatre"`. It records how the data was first produced (5.3).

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
        def Scope "sh010"                                  # sanitised shot name (stagelib._route_paths.sanitise_leaf rule)
        {
            string theatre:shot:name = "sh010"             # the real name; the prim name is only a handle
            string theatre:shot:id = "7c0e...-..."         # permanent shot id (2.4): written once, kept on rename
            rel theatre:shotPrims = [</world/sc_01/chr/manny1>, </world/sc_01/cameras/cam_a>, </world/sc_01/prp/crate>]
            rel theatre:activeCamera = </world/sc_01/cameras/cam_a>
            asset[] theatre:shot:dismissedTakeFiles = [@./sh010/takes/cam_a/controller/controller_v002.usda@]

            def Scope "takes"
            {
                def Scope "tk_1a2b3c4d"                    # tk_ + first 8 hex of the id; collision = refuse
                {
                    string theatre:take:id = "1a2b3c4d-...-..."       # stable id, never a UObject name
                    token  theatre:take:type = "camera" (allowedTokens = ["camera", "vcam", "anim", "waypoint"])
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

- Prims are typeless `Scope`s with namespaced attributes. No codeless schema is needed.
- Asset paths are relative to the sidecar, so they survive moving between machines and roots. They must point inside the sequence directory. The writer refuses anything else, which also enforces **D10**: no asset path may point at a local cache or into the uproject. String fields such as `sourceFile` are provenance and are never resolved.
- Frames are integers in shot-local stage frames.
- Values are UE-agnostic except the waypoint payload (2.5).

### 2.4 Take identity and the registry vs the files — Door: one-way

- **Shot identity** (lead ruling 2026-11-13, doc 115 section 15.2). Every shot record carries `string
  theatre:shot:id`, a UUID, from sidecar version 1.
  - Written once, never changed, **kept on rename**. Nothing keys on the shot name for identity once this exists.
  - The writer (`write_shot_record`, so `write_shot_data` and `add_take_to_shot`) creates it on the shot's first write
    when the sidecar has none, as a random uuid4, and never overwrites it. A record may carry an `id` only while none is
    stored (how a rename step carries it over); an id that differs from the stored one, or that another shot already
    holds, is refused, so a duplicated shot can never inherit its source's id. (Agent decisions: doc 115 section 16.)
  - The reader returns it (`get_scene_data` shot `id`). A missing id on read is **not an error**: it reads as null and
    the C1 upgrade (or the next write) assigns one. Two shots holding one id read as `SHOT_ID_DUPLICATE`.
  - **No format bump.** The sidecar is not live yet (theatre_py writes it only at scene format 3, which no build writes
    today), so adding the field to sidecar version 1 changes nothing on any disk. Doc 115 section 9 ruling 6: a
    theatre_py patch never bumps a format.
- **Duplicate gives new take ids; rename keeps them** (lead ruling 2026-11-13, doc 115 section 15.3). A duplicated
  shot is a new shot: its record gets a new shot id and every take in it a new `theatre:take:id`. A renamed shot is the
  same shot: its shot id and every take id are kept. *Agent proposal, not ruled*: section ids follow their take (new on
  duplicate, kept on rename). No duplicate or rename helper exists in the scene-data code yet; the shot-management
  slice (doc 117 section 5) implements this rule.
- **Identity.** A take is identified by `theatre:take:id`, a UUID.
  - New takes get one at creation. A new UPROPERTY `FGuid TakeId` is added to UTheatreTakeBase.
  - The upgrader assigns a **deterministic** id to existing takes: uuid5(Theatre namespace, `"{shot}|{relative take file}"`). A take with no file uses `"{shot}|{prim}|{UObject name}"` instead. Re-running the upgrade therefore yields the same ids, which is what makes it idempotent.
- **One truth per fact.**
  - The **file** is the evidence of a recording.
  - **lay's sublayers** are the truth of what is active.
  - The **registry** holds only what neither of those can express: that the take exists (including empty takes), its type, name, prim and sections.
  - The registry never stores an active flag.
- **Discovery** removes the AdoptCameraTake rule (D8). The reader scans `{shot}/takes/**` for `.usd*` take files (excluding Route / GenAnim artifact trees, which have their own projections). A file that is not registered and not in `dismissedTakeFiles` is an **unregistered take**:
  - If it is sublayered in lay, it is shown as a normal take, with its name derived from the file name and its type inferred from the prefix directory (`controller|niepce|choreograph` -> camera, `vcam` -> vcam, `anim` -> anim; the waypoint prefix is to be verified in S1). The first write of that shot registers it.
  - Otherwise it is listed under a timeline "Found on disk" row with "Add to shot", and never auto-added (F5).
- **Deleting a take** writes the file into `dismissedTakeFiles` and removes the registry entry. The file stays on disk, as today.
- **`animlib.register_camera_take`** becomes a plain Python registry write: it no longer needs the editor. When `unreal` is importable it then asks the editor to refresh its projection through `ue_bridge`. `AdoptCameraTake` remains as the in-editor route to that same write.
- **Write order rule.** The take file is written first and the registry entry second. A crash between the two leaves an unregistered file, which discovery surfaces. It never leaves an entry pointing at nothing.

### 2.5 Waypoint payload — Door: one-way (field set); the format inside is versioned

- `string theatre:waypoint:payload` (JSON) and `int theatre:waypoint:payloadVersion = 1` on the take prim.
- The JSON holds the sections' waypoints, orientation settings and `dirtySinceBake`, in **UE conventions** (cm, FRotator degrees, FQuat xyzw). The field names say so: `locationUeCm`, `directionUeRotator`, and so on.
- *Agent proposal*, and a deliberate exception to "internal USD holds USD-native values":
  - The only consumer is the UE waypoint take.
  - `RotationOffset` is in the prim's own UE axes, and its USD-native equivalent depends on the rig convention. Converting it is exactly the silently-wrong transform class ADR 45 warns about, done for a reader that does not exist.
  - Python never interprets the payload. It only carries it.
- Open question Q5.

### 2.6 Reading

- One Python reader: `utils/scene_data.py` (non-dispatchable) plus `querylib.get_scene_data(stage_path)` (read scope).
- It returns the derived shot list, frames, ShotPrims, ActiveCamera, registry, discovery results, and `problems` (missing file, prim missing, id collision, bIsCamera mismatch, sidecar missing at format 3).
- C++ builds its model from that one JSON call. This is the Route projection pattern (`querylib.get_shot_direction`).
- It works with no Unreal, and on a read-only scene.
- If the sidecar is **not dirty** when a scene is (re)opened, the reader calls `layer_registry.reload_pinned` for it, so a pinned copy from earlier in the session never hides a newer fetched file (doc 110 risk).

---

## 3. Load and save in Unreal

### 3.1 What "USD present" means (D9 made exact)

| Master format | Sidecar | Behaviour |
|---|---|---|
| >= 3 | present | **Load from USD. Never load the uasset.** (AC6, AC7) |
| >= 3 | missing | Corrupt. Loud error. Build the model **in memory** from derivation and discovery, force **read-only**, and offer "Rebuild scene data" (5.3). **Never** fall back to the uasset. A stale uasset would look right and be wrong. |
| <= 2 | n/a | D9 "USD absent". Load the uasset as today (unchanged code path) and offer the upgrade. With no uasset: derive in memory (the format-2 equivalent of the `usd-only` build), so a read-only format-2 scene still shows its shots and active takes. |
| > 3 (newer) | any | Open **read-only** with a persistent notice "made with a newer Theatre (format N)". *Agent proposal*: this replaces doc 105's "refused" (Q4). |

### 3.2 Building the model — agent proposal

When the USD is present, `UTheatreScene` and `UTheatreShots` and their takes are created **transient**: outer is a `/Temp/TheatreScene/{seq}` package, and they are never saved.

- They are filled from `get_scene_data`.
- The uasset package is not opened at all. That makes AC7 hold by construction: nothing in a stale uasset can leak into the model.
- `SyncMissingPrimsToShot`, `RepairCameras` and the GenAnim / Route projections run on the transient objects unchanged.
- The `LoadScene` / `CreateScene` / `CreateShot` / `LoadShot` entry points keep their signatures, so the roughly 600 references (F9) do not change.
- The sequence name comes from the stage's sequence directory, not from `MVL_SCOPE`.

### 3.3 Write path (D9)

`UTheatreShots::SaveShot`, `UTheatreTimeline::SaveScenePackage` and the five direct `SavePackages` / `SavePackage` calls in `TheatreTimeline.cpp` (lines 492, 715-725, 741, 871-881, 1046) all go through one function, `TheatreSceneData::SaveShot(Shot)`:

1. Read-only? Refuse, log it, and show the notification (section 4). Stop.
2. Serialise the shot to JSON and call `stagelib.write_shot_data(stage_path, shot, record)`.
   - It replaces that shot's subtree in the sidecar, sets a new revision and **saves the sidecar** (save-through).
   - It is `THEATRE_AGENT_REFUSED`.
   - On failure: error notification, the in-memory change stays, the uasset is not touched. Stop.
3. **v1 only:** refresh the downgrade uasset.
   - Duplicate the transient objects into `/Game/sequences/{seq}/...` (the same package names as today) and set the new UPROPERTY `SourceSceneDataRevision` on the scene and on each shot.
   - Save.
   - A failure here is a warning, not an error, because the USD is already saved.

Why save-through: the uasset is save-through today (`SaveShot` on every take add, remove and activate). Keeping that parity means:

- the doc 110 D5 "save all dirty layers" prompt never needs to know about the sidecar;
- the sidecar is never dirty at close;
- the registry cannot be lost on a crash.

This is a documented exception to the house no-save rule, the `build_prim_hierarchy_over` precedent. Atomic replace on save is a known USD behaviour for `.usda`, but **verify it in S1**.

Repair-camera tooling (`Theatre.RepairShotCameras`, line 1569) iterates the model's shots instead of scanning `/Game/sequences` assets.

### 3.4 Uasset divergence detection (AC7 and the downgrade case)

| Uasset state when a format-3 scene opens | Meaning | Action |
|---|---|---|
| None | Fresh machine | None (AC6). |
| `SourceSceneDataRevision` == sidecar revision | In step | None. |
| Stamp present, different | Another user checked in newer USD | **Ignored silently** (AC7). This is the normal case. |
| **Stamp absent** | An older Theatre build wrote it. Unknown tagged properties are dropped when an older class re-saves the package: **verify in S4**. | Run the exporter, then `stagelib.diff_uasset_export` (dry run of the 5.2 merge). If anything differs, show a persistent warning naming what this machine's older-build data holds that USD lacks. Proposed default for Q1: an explicit **"Import from older Theatre"** button, additive only. Nothing is imported automatically. |

---

## 4. Read-only (D3), enforced inside Theatre

- **Decision input** (doc 111 contract): `{seq_dir}/.theatre_sync/checkout.json`. Present and matching the current user and machine = writable. Anything else = read-only.
- **Agent proposal (Q3):** a sequence with **no `.theatre_sync/` directory at all** is unmanaged and stays **writable**. Without this, every scene on every dev machine and every pre-store show becomes read-only on day one.
- Read once on scene open and cached per sequence. Shown as a viewport and timeline badge: "Read-only — held by X" (holder details from doc 111 if available).

Enforcement, in order of strength:

1. **USD.** `SetPermissionToEdit(false)` and `SetPermissionToSave(false)` on every layer of the sequence (master, clips, manifest, scene root, each shot's root / lay / edits, the sidecar) when they are opened. Both C++ and Python authoring then fail loudly instead of writing.
   - UE's own drag write-back and the session layer need checking in S5. The stage actor may try to author on actor moves, so gate them in the UI rather than spam errors.
2. **Python dispatch.** `theatre_dispatch` refuses any handler whose `THEATRE_MUTATION_SCOPE` is `write-stage` or `write-asset` on a read-only sequence. This covers `/exec`, MCP and agents.
3. **Unreal save paths.** `TheatreSceneData::SaveShot`, `SaveStage` / `save_root_layer`, autosave, and the D5 close prompt (which lists nothing on a read-only scene).
4. **UI.** Record, Add Take, Add Shot, Upgrade, choreoGRAPH Accept / Record and Set Design edits are disabled with a tooltip.
5. **No uasset writes at all** on a read-only scene, and **no upgrade offer**. An upgrade writes.

---

## 5. Upgrader 2 -> 3

### 5.1 Who runs what — agent proposal

Python cannot read uassets, so the upgrade has two halves joined by a JSON contract.

1. **C++ exporter** (`TheatreSceneData::ExportUassets(SeqDir) -> JSON`).
   - It loads `/Game/sequences/{seq}/` scene and shot packages **read-only** (they are never saved).
   - It writes `theatre_uasset_export/1` JSON holding every Move field from section 1, plus bIsCamera and bIsTakeActive for reporting.
2. **Python** `stagelib.upgrade_scene_format(stage_path, uasset_export_path=None)` gains a `previous == 2` step that merges the export into a new sidecar (5.2) and stamps master 3, **last**.
3. `TheatreSceneFormat::RunUpgrade` runs the exporter, writes the JSON into the backup directory `{seq}/.theatre_backup/<UTC>/uasset_export.json` (the evidence of what was read), then dispatches the upgrade with that path.
   - The console twin `Theatre.Scene.Upgrade` does the same.
   - Agents never run it (`THEATRE_AGENT_REFUSED`, unchanged).
4. 1 -> 3 runs the existing 1 -> 2 step, then 2 -> 3.

### 5.2 The 2 -> 3 step = "merge export into sidecar"

The step builds the sidecar from three inputs:

- derivation, which needs no input;
- the export's Move fields;
- discovery.

For an export take whose file is **not** on disk, the entry is kept and marked `missing file` in the report.

The step is idempotent:

- take ids are deterministic;
- the merge is **set-if-unset** and never overwrites a value already in the sidecar;
- master is stamped last, so a crash part-way re-runs cleanly.

The same function, run against an existing sidecar, is the additive "Import from older Theatre" (3.4) and "Rebuild scene data" (3.1).

Other properties:

- **Backup:** master, because of the stamp. The sidecar is new: it is reported as `created`, or backed up if a partial one exists. Uassets are only read, so they get no backup. **Take files are never rewritten** (doc 105).
- **Unsaved work in master:** use the existing `_write_dirty` pattern for the stamp only.

### 5.3 No uasset on this machine

This is the kill shot of the whole migration. A machine without the uassets upgrades first, the sidecar is born from USD alone, and from then on D9 ignores the author's uasset forever. Section names, waypoint paths, inactive takes, manual props and the active camera are silently gone.

Mitigation (Q2):

- The notice says: "No Theatre timeline data for this scene on this machine. Upgrading builds it from USD alone. If another machine worked on this scene, upgrade there."
- It needs a second confirm.
- The result is stamped `theatre:sceneDataSource = "usd-only"`.
- Active (sublayered) take files are registered. Inactive ones go to "Found on disk". ActiveCamera uses `CreateShot`'s rule (the first real camera that is not the scene camera).
- Any later format-3 build on a machine that holds a **stamp-less** uasset for that scene gets the 3.4 import offer. The author's data stays recoverable instead of silently lost.

Also proposed as a doc 111 contract: **the store refuses to import or check in a sequence below format 3.** Then the upgrade always runs on the machine that has the data, before the scene is shared.

### 5.4 Report

`{already, previous_format, scene_format, master, sidecar, source: uassets|usd-only, shots: [{name, frames, active_camera, prims_added}], takes_registered: [{shot, id, type, name, prim, file}], takes_found_on_disk, missing_files, dismissed, mismatches: [{shot, take, what}] (bIsCamera vs prim type, TakeFilePath vs LastImportedTakeFilePath, non-integral ShotDuration (F7)), waypoint_payloads, saved, unsaved_kept, backup_dir}`

Every entry is also logged one line each, as the 1 -> 2 step does.

### 5.5 Fixture tests (doc 105, in the same change)

The binary uasset cannot be the fixture: it is machine-local and engine-versioned. The fixture is the **export JSON**, and both ends are tested against one golden file:

- **Python** (`tests/test_upgrade_scene_format_3.py`, run with Python313 / USD 0.26):
  - a synthetic format-2 sequence built in tmp through the real pipeline (the `test_upgrade_scene_format.py` pattern);
  - a checked-in `tests/fixtures/uasset_export_sq78_v1.json` covering each take type, an empty take, an inactive take, a deleted (file-only) take, a waypoint take with a payload, a manual prop, and a non-integral duration.
  - It asserts: the sidecar contents; idempotence (a second run returns `already` and the sidecar is byte-identical); take files unchanged (hash); the master backup exists; the `usd-only` path; newer-format refusal; discovery and dismissal; the D10 asset-path guard.
- **C++ automation** `Theatre.SceneData.UassetExport`: build transient `UTheatreShots` with the same content and assert the exporter output equals the golden JSON. That JSON is the contract.

---

## 6. Downgrade, and the December retirement

### 6.1 A shipped format-2 build on a format-3 scene

It opens silently (F1, F2). That build cannot be changed.

- **Safe:** format 3 changes **no composed USD**. It only adds the sidecar and a stamp value. Everything the old build authors (transforms, takes, shots via `create_shot` / `AddShotClip`) is valid format-2/3 composed USD.
- **Survives on return to format 3:**
  - its recordings, as take files: sublayered ones show as takes and others under "Found on disk";
  - its new shots (clips and shot root are derived).
- **Lost to the format-3 view:** anything it put only in its uasset. That is take names and sections, ActiveCamera changes, manual ShotPrims, waypoint edits, and deletions (its deactivation shows; its registry removal does not). Section 3.4 detects this and offers the explicit additive import. The conflict itself is Q1.
- **On a fresh machine** it creates an empty scene uasset (F8). The user sees no shots in its timeline. Its `CreateShot` with an existing shot name may collide with existing shot directories: **verify** `create_shot`'s behaviour on an existing directory.

### 6.2 Builds shipped after this change

Every format-3-aware build refuses newer formats, in this change:

- C++ `OfferUpgradeIfOlder` -> read-only plus notice when `Found > CurrentVersion`.
- Python `scene_format.assert_supported(master)`, called by the dispatch write guard and the upgrade. `upgrade_scene_format` **raises** on newer instead of returning `already`.

Format 4 therefore cannot repeat F1.

Considered and rejected: writing the stamp as a non-int to trip old readers. That breaks doc 105's int contract forever and fails old builds at random later points.

Unknown: whether theatre_py is pinned per build (Q6). If it is not, the newer-format guard reaches shipped C++ builds through Python.

### 6.3 December

**Delete:**

- the uasset refresh (3.3 step 3);
- `SourceSceneDataRevision` and the divergence check (3.4);
- every `/Game/sequences` package save and load path in `TheatreTimeline` / `UTheatreShots` (the five calls in 3.3, `CreateScene`'s package creation and `LoadScene`'s `StaticLoadObject`).

**Keep** (Q7): the uasset **exporter** and the `UTheatreScene` / `UTheatreShots` / take UPROPERTY layout it deserialises.

- Doc 105 says Theatre reads every older format. After December, a format-2 scene with uassets can only be upgraded fully through the exporter. Without it, the upgrade degrades to `usd-only`, which is the 5.3 data loss.
- The classes stay anyway, as the transient model.
- Format < 3 without the exporter would open in memory, read-only, from derivation (3.1), with "upgrade on a machine that has this scene's Theatre data".

---

## 7. Risks and one-way doors

| Item | Door |
|---|---|
| Sidecar file name and location `{seq}/{seq}_theatre.usda`, never composed | **One-way** |
| Prim / attribute names, types, token values (2.3), relative-asset rule | **One-way** |
| Take identity = UUID, plus the deterministic uuid5 recipe for upgraded takes | **One-way** (re-running a changed recipe duplicates takes) |
| Shot identity `theatre:shot:id` (UUID, written once, kept on rename; ruled 2026-11-13) | **One-way** once a sidecar is live |
| Registry stores existence and metadata only; active = lay sublayers; dismissed list | **One-way** |
| Waypoint payload as versioned JSON in UE units | **One-way** for the field. The content is versioned. |
| Export JSON `theatre_uasset_export/1` | Two-way until December, then frozen with the exporter |
| Transient model, save-through sidecar, Unreal touch points | Two-way |
| Newer-format = read-only (vs refuse) | Two-way |

Risks:

1. The `usd-only` first upgrade (5.3). It is the largest risk.
2. Shipped format-2 builds (6.1).
3. Unknown-property drop on re-save is unverified (3.4).
4. UE stage-actor authoring under `SetPermissionToEdit(false)` may log errors (S5).
5. Discovery prefix inference is heuristic. A wrong guess is only a display type, and the take file is untouched.
6. A sanitised shot name collision. The writer refuses it.

---

## 8. Open questions for the lead

| # | Question | Proposed default | Why |
|---|---|---|---|
| Q1 | **Downgrade / AC7 conflict.** A shipped format-2 build edits a format-3 scene. Its uasset-only changes are invisible under D9. What should happen? | Keep D9 (USD wins, nothing auto-imported), **plus** warn with the concrete diff and offer an explicit additive "Import from older Theatre". | D9 and AC7 hold. The work is never silently lost. The import is explicit and only fills gaps. |
| Q2 | Upgrade on a machine with no uassets | Allowed after a second confirm, stamped `usd-only`, later importable. The store refuses format < 3 (doc 111). | Prevents the 5.3 silent loss without blocking machines that never had data. |
| Q3 | Scene with no `.theatre_sync/` | Writable (unmanaged). | Otherwise every existing workflow goes read-only. |
| Q4 | Newer format: doc 105 says "refused". | Open read-only with a loud notice. | Read-only exists now (D3). It is strictly more useful than a refusal and writes nothing. |
| Q5 | Waypoint payload in UE units | Yes, a JSON field in UE units with unit-named fields. | The only reader is UE, and converting the offset is the ADR-45 bug class. |
| Q6 | Is theatre_py pinned per Theatre build? | Ask. | Decides whether 6.2 protects any shipped build. |
| Q7 | December "retire uassets": does it include reading them? | Retire writing. Keep the read-only exporter. | Doc 105 says read every older format. |

---

## 9. Slices

**One change** (doc 105): S1 + S2 + S3 + S4 land together behind the version bump. S5 can follow. S6 runs on the result.

| Slice | Discipline | Size | Depends on | Content | AC |
|---|---|---|---|---|---|
| S1 scene-data core | python | M | — | `utils/scene_data.py`: derive, read, discovery, D10 guard. `querylib.get_scene_data`, `stagelib.write_shot_data`, registry-writing `register_camera_take`, newer-format guards. Verify the waypoint prefix and save atomicity. | 6 |
| S2 upgrade 2->3 | python | M | S1 | `previous == 2` step = merge; `diff_uasset_export`; usd-only path; report; golden JSON plus fixture tests; versions -> 3. | 8 |
| S3 exporter + upgrade wiring | unreal | M | S2 (golden JSON) | `ExportUassets`, `RunUpgrade` export-then-dispatch, the usd-only second confirm, `CurrentVersion = 3`, newer -> read-only, `Theatre.SceneData.UassetExport` test. | 8 |
| S4 load/save from USD | unreal | L | S1 | Transient model; D9 table; `TheatreSceneData::SaveShot` replacing every package save; uasset refresh plus revision stamp; divergence warning and Import; "Found on disk" row; TakeId; `AdoptCameraTake` -> registry write; drop dead fields (verify TakeUsdPath / VCam Transforms readers); verify unknown-property drop. | 6, 7 |
| S5 read-only | unreal + python | M | S4, doc 111 contract | `checkout.json` read; layer permissions; dispatch write guard; save / UI gates; badge; no uasset writes or upgrade offer. | (D3, AC1 support) |
| S6 lead run sheet | qa | S | S1-S5 | AC6: delete `/Game/sequences/{seq}`, open, switch every take. AC7: stale stamped uasset ignored; stamp-less uasset warns. AC8: format-2 cor fixture copy upgraded twice, backup checked. Full pasteable command blocks. | 6, 7, 8 |
