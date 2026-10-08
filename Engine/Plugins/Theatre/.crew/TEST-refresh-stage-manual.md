# Manual test — stage refresh (retranslate / reload_from_disk)

Written 2026-09-30 by the refresh implementer. Not yet run. Use a scratch shot (cor sc_01, never bb3 sq01), with
`THEATRE_PY_API` set. Run the blocks in the Output Log in order; globals persist between Python entries.

Note (added after this was written): reload now also covers asset layers (references/payloads/clips), so step 7
also needs every composed asset layer to be clean.

## Block A (Python)
```python
import os, sys, unreal
from pxr import UsdGeom, UsdUtils
if os.environ["THEATRE_PY_API"] not in sys.path: sys.path.append(os.environ["THEATRE_PY_API"])
from theatre_py.python.stagelib.refresh_stage import refresh_stage
world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
actor = unreal.GameplayStatics.get_all_actors_of_class(world, unreal.UsdStageActor)[0]
root = unreal.TheatreStageRefreshLibrary.get_base_stage_root_layer_real_path(actor)
norm = lambda p: os.path.normcase(os.path.normpath(p))
stage = next(s for s in UsdUtils.StageCache.Get().GetAllStages() if s.GetRootLayer().realPath and norm(s.GetRootLayer().realPath) == norm(root))
target = stage.GetEditTarget().GetLayer(); was_clean = not target.dirty; PROBE = "/world/_refresh_probe"
print("root:", root, "| edit target:", target.identifier, "| clean before:", was_clean)
UsdGeom.Cube.Define(stage, PROBE)
comp_before = actor.get_generated_component(PROBE)
actor.set_time(actor.get_time() + 7.0); t_before = actor.get_time()
print("1 unsaved probe: dirty=", target.dirty, "component=", comp_before)
r1 = refresh_stage(mode="retranslate"); print("2", r1)
comp_after = actor.get_generated_component(PROBE)
print("2 CHECK retranslated:", r1["retranslated"] is True)
print("2 CHECK edit kept in memory:", bool(target.GetPrimAtPath(PROBE)) and target.dirty)
print("2 CHECK edit not on disk:", ("_refresh_probe" not in open(target.realPath, encoding="utf-8", errors="ignore").read()) if target.realPath.endswith(".usda") else "n/a binary")
print("2 CHECK component rebuilt:", comp_after is not None, "| old one invalid:", not unreal.SystemLibrary.is_valid(comp_before))
print("2 CHECK time kept:", abs(actor.get_time() - t_before) < 1e-3, actor.get_time(), t_before)
```

## Block B (Output Log → Cmd)
```
Theatre.RefreshStage retranslate
Theatre.RefreshStage reload
```
Expected: an `OK` line from `LogTheatreStageRefresh`, then a `REFUSED - unsaved layers would be discarded` warning
listing the edit target.

## Block C (Python)
```python
print("3 CHECK edit survived console retranslate+reload:", bool(target.GetPrimAtPath(PROBE)) and target.dirty)
r2 = refresh_stage(mode="reload_from_disk"); print("4", r2)
print("4 CHECK refused, nothing reloaded/retranslated:", r2["refused"] is True and r2["retranslated"] is False and r2["reloaded_layers"] == [])
print("4 CHECK edit target listed dirty:", target.identifier in [d["path"] for d in r2["dirty_layers"]])
print("4 CHECK edit still kept:", bool(target.GetPrimAtPath(PROBE)) and target.dirty)
try:
    refresh_stage(mode="reload_from_disk", discard_unsaved="false"); print("5 FAIL: string accepted")
except TypeError:
    print("5 CHECK string 'false' rejected:", bool(target.GetPrimAtPath(PROBE)))
stage.RemovePrim(PROBE)
if was_clean: target.Reload(force=True)   # safe ONLY because it was clean before this test
print("6 cleanup: probe gone:", not stage.GetPrimAtPath(PROBE), "| target dirty:", target.dirty)
r3 = refresh_stage(mode="reload_from_disk"); print("7 (only passes if every pinned/stack/asset layer is clean):", r3["refused"], r3["reloaded_layers"], r3["dirty_layers"])
```

## Visual checks
- After step 2, the cube is visible and camera frustum gizmos are correct.
- The Outliner is intact, but its selection has cleared.
- The toolbar Refresh button now does a retranslate. It used to be a no-op.

## Telling the two causes apart (next real "edit didn't show" case)
1. Run `Theatre.RefreshStage` (retranslate).
2. If it's still wrong, save the layers, then run `Theatre.RefreshStage reload`.
3. Record which one fixed it:
   - Retranslate fixed it: UE translated the stage wrongly.
   - Only reload fixed it: the in-memory layer was stale.
