# CHECKPOINT 2026-09-29 — Shot Design chrome, per-shot placement in scene clips, exit_shot failure handling — RESUME HERE

Previous checkpoint: `.crew/CHECKPOINT-2026-09-28-genanim-review-and-fixes.md`. Its "ON RESUME" list (build -> console camera
save test -> Batch 2 test -> STOP/GOAL bake) was NOT worked today and still stands, after the items below.

## Build / verification state at end of day
| Change set | Where | Built | Verified |
|---|---|---|---|
| Shot Design scene view: game view on + Outliner card/chip hidden; shot open / Set Design reverses | TheatreEditor C++ | yes | lead: "built, and fine" |
| Per-shot static xforms keyed into value clips + master values as manifest defaults | theatre_py | n/a | scratch copy of cor sc_01 + tests; lead saw it work once in editor |
| Camera bake saves once (not per attr) + `save_layer` rename retry | theatre_py | n/a | scratch copy (full enter/exit cycle, real cam_02_mcu_backs) + tests |
| Failed exit_shot stays in the shot (re-EnterShot + toast; mode switch snaps back) | Theatre / TheatreTimeline / TheatreEditor C++ | **NO** | no |
| theatre_py suite | | | 435 pass / 1 known fail (`test_author_kit_item`) |

Nothing committed. Lead was about to commit theatre_py.

## 1. Shot Design scene-view chrome (built, verified)
`FTheatreEditorModule::IsInShotDesignSceneView()` = bIsShotDesignMode && no current shot. `UpdateSceneViewChrome` runs on EDGES
from `TickConsoleVisibilityCoordination` (0.1 s): snapshot Outliner open state -> close it + `SetGameView(true)`; reverse =
`SetGameView(false)` + restore snapshot. Outliner restore chip Collapsed while active. Skipped while the Camera Console is open
(console owns game view/Outliner; edge applies after close). Deliberate: Outliner restores to prior state (not forced open);
game view forced OFF on leaving (per lead); O key still opens the card in scene view (chip-dock shortcut is launcher-side).

## 2. Per-shot placement lost in scene playback (theatre_py)
Symptom (cor sc_01): sh002's genanim played from the characters' MASTER placement in scene mode. Cause: gizmo drags in a shot's
edits layer are static defaults; value clips only source TIME SAMPLES, and `filter_manifest_to_animated` strips statics.
Verified USD 25.05 semantics: clip defaults ignored; one sample holds for the clip window; once an attr is in the manifest a clip
without samples resolves the MANIFEST DEFAULT, else None (never falls through to master). Pre-existing sibling bug fixed too:
waypoint car `xformOp:translate` was None during sh002.
Fix (`stagelib/_manifest_utils.py`): `keyframe_static_xforms(clip_layer, shot_start)` (xformOp:* varying defaults with no
samples -> one sample; skips `takes` subtree), `apply_master_defaults` (master value as manifest default; LoadNone stage, falls back
to master's layer stack below unloaded payloads), `regenerate_scene_manifest` (+ force-reload of the live manifest after Export),
`scene_manifest_paths`. Called from `add_shot_clip`, `update_master_clips`, `enter_shot_design` (refreshes master snapshot).
Test: `tests/test_clip_static_xform_keyframe.py`.
Known gaps: manifest `Animation.scales` still showed NO master default in regenerated manifests (only matters for a shot with no
GenAnim take) - unexplained, not chased. Uniform `xformOpOrder` can't come from clips: a shot whose edits change op order vs master
is ignored in scene playback. Visibility per shot has the same loss (lead asked for position only).

## 3. exit_shot dying half-way (root cause of "sh002 breaks everything")
Editor traceback: `bake_active_camera_to_clip` -> `set_time_sampled_attr` -> `layer.Save()` -> TfSafeOutputFile rename
"Access is denied" on sh002's 8.5 MB clip. The bake saved the WHOLE clip once per attribute (~9 rewrites/second); a transient
lock (probably AV/indexer - UNPROVEN) lost one rename; exit_shot raised after the flatten, before manifest/scene_clips/sublayer
swap; C++ unloaded the shot anyway -> half-exited stage. Leftover temp files in `sh002/clip/` (.gs8q2n/.qmjzzh/.rgfglw/.6fx3b4)
are failed-save debris - safe to delete.
theatre_py fix: `set_time_sampled_attr(save=True)` param (other callers unchanged); bake passes save=False, holds a STRONG ref to
the clip layer for the whole bake (first attempt without it lost every edit - the M3 weak-registry bug), saves once via new
`utils/layer_save.save_layer` (retries ONLY the rename failure: 0.1/0.25/0.5/1.0 s). Keyframe saves use it too.
Test: `tests/test_layer_save_retry.py`.

## 4. Failed exit stays in the shot (C++, UNBUILT)
- `UTheatreStatics::ExitShot` -> `bool`, `FString* OutError`; dispatches via `TheatreExecutePythonCmdJson` with kwargs
  (stage_path, shot_name, master_start, shot_start, shot_end, shot_cam).
- `STheatreTimeline::ExitToSceneView`: on failure log + `UTheatreStatics::EnterShot` (restores shot composition + edit target;
  exit_shot is not atomic) + fail toast, return false (no UnloadShot / EnterSceneMode).
- Mode switch (`TheatreEditor.cpp` BuildModeSwitch): ExitToSceneView false -> snap pill back to Shot Design, return.

## ON RESUME - in order
1. **Build** (C++ #4 unbuilt): `cd /d C:\dev\UnrealEngine` / `Engine\Build\BatchFiles\Build.bat TheatreEditor Win64 Development -WaitMutex`
2. **Failure-path test:** `attrib +R C:\projects\cor\publish\sequences\sc_01\sh002\clip\sc_01_sh002_clip.usda`; enter sh002 ->
   Scene: ~2 s of `save_layer: ... retrying`, error line, toast, STILL in sh002 (takes/characters intact), no "destroying GenAnim
   marks" line. Same via Set Design switch (pill snaps back). `attrib -R` -> Scene exits normally.
3. **Happy path:** restart editor, exit sh002 once (rewrites clip with full cam bake + character keys), then scene playback:
   characters in sh001 at master placement, sh002 at edits placement, both animated, car not collapsing in sh002.
4. Commit theatre_py (stage selectively if wanted - working tree also holds the whole uncommitted GenAnim lib set +
   `find_skel_root_in_asset.py`, which is not from this session).
5. Then the 2026-09-28 list: console camera save test -> Batch 2 + Travel test -> STOP/GOAL bake.

## Open / backlog from today
- `LoadShot` shot->shot never calls exit_shot (edits not flattened into the clip on a direct switch).
- A failed exit still leaves steps that already ran (edits saved, clip possibly re-flattened) - re-derived on next good exit.
- `save_animation` / `import_camera_animation` also save once per attribute (take files; smaller, same race).
- Manifest `Animation.scales` master default not landing (see #2).
- Confirm the AV/indexer hypothesis (Process Monitor, or Defender exclusion for C:\projects) if rename failures recur.
