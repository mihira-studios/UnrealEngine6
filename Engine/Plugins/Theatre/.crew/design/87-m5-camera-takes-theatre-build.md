# 87 — M5 camera takes: what Theatre built (T1–T4), for the agents repo

2026-10-13. Answers `mihira_agents/docs/HANDOFF_M5_CAMERA_TAKES.md`. Lead ruling: "build T1-T4". This
build applies the corrections from a code review of that handoff; they are stated below as findings with
file:line. **C++ (T4 and the shot-context reason) is written but NOT compiled. Nothing was run in
Unreal.** Python is unit-tested (`theatre_py/tests/test_m5_camera_takes.py`).

TP = `C:\dev\python\theatre_py\python`, T = `C:\dev\UnrealEngine\Engine\Plugins\Theatre`.

## T1 — `querylib.get_shot_layer_context(stage_path) -> dict`  (scope `read`)

```python
get_shot_layer_context(stage_path: str) -> {
  "shot": str, "start_frame": int, "end_frame": int,   # shot-local, [ShotStartFrame, EndFrame]
  "layout_layer_path": str,      # the LOADED lay layer (takes are sublayered here)
  "edits_layer_path": str,       # that layer's _edits.usda sublayer, absolute
  "edit_target": str,            # real path of the stage's edit-target layer (identifier if anonymous)
  "edit_target_is_shot_edits": bool }
```
All paths absolute and forward-slashed. `stage_path` is the scene root the editor has open.

Raises `RuntimeError`:
- no shot entered. The message carries Theatre's reason, e.g. `get_current_shot_context: no shot is
  entered; enter the shot the camera move belongs to first`. Treat it as "not in a shot".
- the layout layer will not open, has no `_edits.usda` sublayer or more than one, or its file name
  isn't the entered shot's;
- the layout or edits layer is not in `stage_path`'s layer stack (wrong stage, or the shot isn't
  entered on it).

It's read-only: no authoring, no save, no flatten. A test checks that every loaded layer's `dirty`
flag is unchanged. It lives in querylib because the dispatcher's scene-camera guard treats only querylib
as reads (`TP/utils/scene_camera.py`, `READ_LIBS`).

Findings behind it:
- **The C++ reason was lost.** `ue_bridge._bool_and_outs` (`TP/utils/ue_bridge.py:62-78` before
  this change; the docstring is at 65-71) returns `(False, (None,…))` when a bool UFUNCTION returns
  false. UE Python drops the out-params, OutMessage included. Fix: a new
  `UTheatreCameraTakeLibrary::GetCurrentShotContextRefusal() -> FString` (`""` when a shot is
  entered). `get_current_shot_context` calls it only on failure. On a build that predates it, the
  old generic text is used. `GetCurrentShotContext` keeps its signature and both functions share one
  helper, so `build_camera_move` is unchanged.
- **The edits path is not derived from `shot_layer_paths(stage_path, shot)`.** That function picks
  the newest `v###` directory on disk (`TP/stagelib/_shot_layer_paths.py:110`, `get_latest_version`),
  not the version that's loaded. The tool reads the `_edits.usda` entry of the loaded `lay` instead,
  the same rule as `TP/animlib/save_animation.py:134-144` (`_clear_shot_offset`). A test puts an
  empty `v002` next to the loaded `v001` and checks that `v001` is returned.
- `edit_target_is_shot_edits` uses the existing real-path identity check, `_gen_anim_paths.same_file`
  (the one `TP/animlib/_gen_anim.py:261` and `TP/animlib/_route_take.py:334` use).

## T2 — `querylib.list_sublayered_takes_for_prim(layout_layer_path, prim_path) -> list[dict]`  (scope `read`)

```python
[{"take_path": str, "family": str | None, "index": int}, ...]   # lay.subLayerPaths order = strongest first
```
- Returns ALL matches. `index` is the entry's position in `lay.subLayerPaths`; index 0 wins. `take_path`
  is absolute and forward-slashed. A prim with no sublayered takes gives `[]`. Take files on disk that
  aren't sublayered are never listed.
- **Matching rule (this fixes the leaf-name limit).** An entry is listed only when (1) its resolved path
  contains `/takes/<leaf>/`, AND (2) the take's own layer stack (the take layer plus its sublayers,
  recursively) has a prim spec at exactly `prim_path`. Takes are per shot (`{shot}/takes/<leaf>/…`, or
  the flat `{layout_dir}/takes/<leaf>/…`), so two sequences can't collide. Two prims with the same
  leaf in one shot can (`cameras/camA` and `prp/camA`, since prop waypoint takes come from the same
  `save_animation`), and rule 2 tells them apart. The recursion is needed for dcc takes:
  `create_camera_anim_take` writes a stub whose SUBLAYER authors the camera.
- **`family`** is the segment after `takes/<leaf>/` when the file sits deeper
  (`<family>/<family>_vNNN/<file>`). It's read from the path, not from a fixed list: niepce,
  controller, vcam, dcc, import, anim, waypoint, `genanim_<8hex>`, and so on. For the flat layout
  (`takes/<leaf>/<file>`) it's `null`.
- Raises `ValueError` when prim_path isn't an absolute prim path, or is the scene camera
  `/world/<s>/cameras/cam_<s>` (or anything under it). Raises `RuntimeError` when the layout won't
  open, or when a sublayer under `takes/<leaf>/` won't open. That case is loud on purpose, since it
  can't be classified either way.
- Read-only (the same dirty-flag test covers it).
- `animlib.get_active_take` still matches on the leaf only. Its docstring now says so and points here.

## T3 — scope tags

| Tool | `x-mutation-scope` |
|---|---|
| `animlib.get_active_take`, `animlib.list_takes_for_prim` | `read` (both verified write-free) |
| `animlib.activate_take`, `animlib.deactivate_take`, `animlib.remove_camera_take_sublayer`, `stagelib.save_root_layer` | `write-stage` |
| new: `querylib.get_shot_layer_context`, `querylib.list_sublayered_takes_for_prim` | `read` |
| new: `animlib.set_camera_take_active` | `write-stage` |

`T/Content/Python/scripts/theatre_tools.json` was regenerated with `gen_theatre_api.generate()`:
- 219 → 222 tools.
- read 35 → 39, write-stage 49 → 54, untagged 94 → 88; proposal 32 and write-asset 9 unchanged.

One exception: `propose_ops` was kept at its previous spec. Another agent is editing that handler
right now (a `require_integrity` parameter), and it should regenerate the spec when that work lands.

`animlib.activate_take` (`TP/animlib/activate_take.py:26-27`) returns early when the take is already
sublayered at ANY index. It never moves the take to index 0, and in that case it doesn't save or flatten.
**This behaviour is documented in its docstring but not changed.** Two consequences for the M5 rollback:
- re-activate weakest first, and only takes that are absent at that point;
- confirm the final order with `list_sublayered_takes_for_prim`.

## T4 — keep the timeline in sync: `SetCameraTakeActive`

C++ (`T/Source/Theatre/Public/Statics/TheatreCameraTakeLibrary.h`), next to `AdoptCameraTake`:
```cpp
UFUNCTION(BlueprintCallable, Category = "Theatre|Takes", meta = (CallInEditor = "true"))
static FString SetCameraTakeActive(const FString& ShotName, const FString& PrimPath, const FString& TakeFilePath,
    bool bActive, bool& bOutApplied);
UFUNCTION(BlueprintCallable, Category = "Theatre|Takes", meta = (CallInEditor = "true"))
static FString GetCurrentShotContextRefusal();
```
**It deliberately departs from the handoff's `bool …(…, FString& OutMessage)`.** A bool return would
lose the message on refusal, for the same reason as above. The function returns the message instead
and reports success in `bOutApplied`. In UE Python that comes back as `(message, applied)`.

Behaviour:
- **Refusals change nothing. The message starts with `refused: `.** Theatre refuses when:
  - ShotName isn't the current shot;
  - PrimPath is the scene camera (`/world/<s>/cameras/cam_<s>` by shape, or ending in
    `/cam_$MVL_SCOPE`);
  - a camera or VCam take is recording or counting down;
  - TakeFilePath isn't a take registered on PrimPath (the normalized, case-insensitive path match
    `AdoptCameraTake` already uses);
  - the take is Blocking-owned.
- **Off:** calls `Take->SetTakeActiveState(false)`. That sets `bIsTakeActive=false` first, so the row
  reads inactive, then runs `deactivate_take`: sublayer removed, layout saved, clip flattened.
- **On, from inactive:** goes through `UTheatreShots::ActivateTakeForPrim`, the timeline's own click
  path. The camera's other active registered take is deactivated first (one active registered take
  per camera), and the message names it.
- **On while already active (or off while already off):** calls `SetTakeActiveState` directly to
  re-sync the USD side. This repairs a row that reads active after its sublayer was removed from
  Python.
- After any change: `SaveShot()` and `OnTakesMapUpdated.Broadcast()`. The function then checks
  `IsTakeActive() == bActive`. If they differ it returns `error: …` with `bOutApplied=false`. That
  isn't a clean refusal, because the USD side may have changed.

Python:
- `ue_bridge.set_camera_take_active(shot, prim_path, take_path, active) -> {"applied", "message"}`
  never raises on a refusal. It also accepts a bare-string return and falls back to the prefix to
  decide.
- Tool `animlib.set_camera_take_active(shot, prim_path, take_path, active) -> {"applied", "message",
  "shot", "prim_path", "take_path", "active", "sublayer_index"}`:
  - **refusal**: `applied: false`, plus the C++ message. This is a return value, not an exception.
  - **applied**: it reads `lay.subLayerPaths` back and raises if the layout disagrees. `sublayer_index`
    is the take's index after the call, or `null` when it's off. Activating leaves an
    already-sublayered take where it was (see `activate_take`).
  - **`error:` message**: raises.
  - **scene camera, or `active` not a bool**: `ValueError`. The dispatcher's agent guard also blocks
    the scene camera before the call is dispatched.

Why T4 matters (a correctness fix, not cosmetic). After a Python-only deactivate the take still has
`bIsTakeActive=true`. Then:
- deleting another take (`UTheatreShots::RemoveTake`, `T/Source/Theatre/Private/TimelineObjects/TheatreShots.cpp:299-306`)
  hands activation to `Takes[0]` and **re-sublayers a take the agent turned off**;
- `ActivateTakeForPrim`'s `!Take->IsTakeActive()` guard (`:323`) turns re-activating the stale take
  into a no-op;
- per the review, the camera console refuses new recordings. I did not re-verify this last one.

### OPEN LEAD DECISION

**A take sublayered by Python but never registered on the timeline: should `SetCameraTakeActive`
refuse it or register it first?** This hasn't been answered. Until it is, the default is **REFUSE**.
The message names the fallback, `animlib.remove_camera_take_sublayer`, which only edits USD, so the
timeline has nothing to go stale for that take.

## For the agents side's plan (findings)

1. **Read back at a shot frame, not at Default time.** `querylib.get_prim_world_transform` reads
   `Usd.TimeCode.Default()` when `time_code` is omitted (`TP/querylib/get_prim_world_transform.py:250`).
   Once the takes are off, Default does show the static edits pose. But a camera whose edits carry the
   per-shot offset op as a time sample (CLAUDE.md "Take-Animated Prims") reads differently at Default.
   Pass `time_code=start_frame` from `get_shot_layer_context`.
2. **Add `aim_camera` to the `camera_has_move` refusal list.** It goes through
   `primlib.set_prim_lookat` → `set_prim_transform`. `set_prim_lookat` reads positions at Default when
   `time_code` is omitted (`TP/primlib/set_prim_lookat.py:45`), then writes a static rotate (`:71`)
   that a sublayered take silently outranks. That's the same bug as `move_camera` / `set_lens`.
3. **The scene clip stays stale until `exit_shot`.** Each `remove_camera_take_sublayer` /
   `deactivate_take` re-runs a plain `flatten_stage_for_clip` (`TP/animlib/deactivate_take.py:50`).
   That flatten doesn't bake the camera onto `cam_<scope>` (`bake_active_camera_to_clip`,
   `TP/stagelib/add_shot_clip.py:76`) or add the static keys (`keyframe_static_xforms`, `:84`).
   Removing N takes also flattens N times. Either flatten once after the static write and save, or rely
   on `exit_shot`, which runs `add_shot_clip`. `SetCameraTakeActive` has the same property, because it
   goes through the same Python.
4. **Rollback order.** Restore weakest first. `activate_take` inserts at 0 and does nothing for a take
   that is already present (see T3). If a turn-off went through `set_camera_take_active`, roll it back
   with `set_camera_take_active(…, True)`, not `activate_take`. Otherwise the row stays inactive.
5. **Mixed sets.** A camera can have registered takes (use `set_camera_take_active`) and unregistered,
   Python-only ones (that call refuses them; use `remove_camera_take_sublayer`). The listing doesn't
   say which is which. Try `set_camera_take_active` first and fall back on a "not a take registered"
   refusal.

## Not verified here

- The handoff's two "verify live" items: the pose after a matrix-mode take is removed, and whether
  `xformOp:transform:theatreOffset` composes on top of a static pose from `set_prim_transform`. Both
  need Unreal and weren't run.
- C++ compile; UE Python's exact return shape for `FString` plus a `bool&` out-param. The wrapper
  accepts a tuple or a bare string.
- Live test: `T/.crew/scripts/m5_take_toggle.py`, on the test shot from `test_target.py`
  (cor sc_02 sh002). Enter the shot first.

## Side finding (not changed)

`utils/shot_layout_shape._parse_parts` splits the layout file name on `_` and returns
`(parts[0], parts[1])` as `(seq, shot)`. For an underscore scope such as `sc_02`, that gives
`("sc", "02")`. `create_camera_anim_take` (dcc import) uses it to name take files. Worth checking on
cor before relying on a dcc import there.
