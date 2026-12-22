# After dragging a STATIC prim in the viewport: prints what the drag wrote on the edit target (expected: translate / orient /
# scale, no xformOp:transform). Select the dragged actor, then:
#   py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/unattended/e2e/check_drag_trs.py"
import unreal
from pxr import UsdGeom


def main():
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_selected_level_actors()
    stage_actor = next(iter(unreal.GameplayStatics.get_all_actors_of_class(unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world(), unreal.UsdStageActor)), None)
    if not actors or stage_actor is None:
        unreal.log_warning("[drag-check] select the dragged actor (and have a USD stage open)")
        return
    import os
    from pxr import UsdUtils
    root = os.path.normcase(os.path.abspath(stage_actor.get_editor_property("root_layer").file_path))
    stage = next((s for s in UsdUtils.StageCache.Get().GetAllStages()
                  if s.GetRootLayer() and os.path.normcase(s.GetRootLayer().realPath) == root), None)
    for actor in actors:
        comp = actor.get_editor_property("root_component")
        path = stage_actor.get_source_prim_path(comp) if comp else ""
        if not path:
            unreal.log_warning("[drag-check] %s: no USD prim" % actor.get_actor_label())
            continue
        prim = stage.GetPrimAtPath(path) if stage else None
        if not prim:
            unreal.log_warning("[drag-check] %s: prim not found in the python stage cache" % path)
            continue
        xf = UsdGeom.Xformable(prim)
        layer = stage.GetEditTarget().GetLayer()
        spec = layer.GetPrimAtPath(path)
        own = sorted(spec.attributes.keys()) if spec else []
        ok = list(xf.GetXformOpOrderAttr().Get() or []) == ["xformOp:translate", "xformOp:orient", "xformOp:scale"] and "xformOp:transform" not in own
        unreal.log("[drag-check] %s %s | order %s | in %s: %s" % ("PASS" if ok else "CHECK", path, list(xf.GetXformOpOrderAttr().Get() or []),
                                                            layer.GetDisplayName(), [a for a in own if a.startswith("xformOp")]))


main()
