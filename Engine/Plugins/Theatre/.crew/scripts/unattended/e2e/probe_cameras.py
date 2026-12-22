# Every Camera prim on the open stage vs the actor/component Unreal generated for it, plus every CineCameraActor in the world.
#   py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/unattended/e2e/probe_cameras.py"
import os

import unreal
from pxr import UsdGeom, UsdUtils

world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
stage_actor = next(iter(unreal.GameplayStatics.get_all_actors_of_class(world, unreal.UsdStageActor)), None)
root = os.path.normcase(os.path.abspath(stage_actor.get_editor_property("root_layer").file_path)) if stage_actor else ""
stage = next((s for s in UsdUtils.StageCache.Get().GetAllStages()
              if s.GetRootLayer() and os.path.normcase(s.GetRootLayer().realPath) == root), None)
unreal.log("[cam-probe] stage %s time %s" % (root, stage_actor.get_time() if stage_actor else None))
if stage:
    for prim in stage.Traverse():
        if not prim.IsA(UsdGeom.Camera):
            continue
        path = str(prim.GetPath())
        comp = stage_actor.get_generated_component(path)
        owner = comp.get_owner() if comp else None
        unreal.log("[cam-probe] prim %-45s vis=%-9s component=%s actor=%s" % (
            path, UsdGeom.Imageable(prim).ComputeVisibility(stage_actor.get_time()),
            comp.get_class().get_name() if comp else "NONE", owner.get_actor_label() if owner else "NONE"))
for a in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.CineCameraActor):
    unreal.log("[cam-probe] CineCameraActor %s (hidden=%s)" % (a.get_actor_label(), a.is_hidden_ed()))

# The camera BODY (the editor-only proxy mesh) of each camera actor: is it there, visible, hidden in game?
for a in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
    cams = a.get_components_by_class(unreal.CameraComponent)
    if not cams:
        continue
    for m in a.get_components_by_class(unreal.StaticMeshComponent):
        mesh = m.get_editor_property("static_mesh")
        unreal.log("[cam-probe] body %-28s comp=%-28s mesh=%-24s visible=%s hiddenInGame=%s isVisible=%s" % (
            a.get_actor_label(), m.get_name(), mesh.get_name() if mesh else "NONE",
            m.get_editor_property("visible"), m.get_editor_property("hidden_in_game"), m.is_visible()))
    for c in cams:
        unreal.log("[cam-probe] cam  %-28s comp=%-28s visible=%s" % (a.get_actor_label(), c.get_name(), c.get_editor_property("visible")))

# camera1 as the LIVE editor holds it: every layer opinion on the prim (in-memory edits included), and its composed pose.
if stage:
    from pxr import Gf
    p = stage.GetPrimAtPath("/world/sc_02/cameras/camera1")
    if p:
        for spec in p.GetPrimStack():
            props = {k: (str(v.default)[:90] if v.default is not None else "(no default)") for k, v in spec.attributes.items()}
            unreal.log("[cam-probe] camera1 spec in %s (dirty=%s): %s" % (spec.layer.GetDisplayName(), spec.layer.dirty, props))
        m = UsdGeom.Xformable(p).ComputeLocalToWorldTransform(stage_actor.get_time())
        rows = [Gf.Vec3d(m[i][0], m[i][1], m[i][2]) for i in range(3)]
        unreal.log("[cam-probe] camera1 composed scale %s det %.4f visibility %s purpose %s" % (
            [round(r.GetLength(), 4) for r in rows], m.GetDeterminant3(),
            UsdGeom.Imageable(p).ComputeVisibility(stage_actor.get_time()), UsdGeom.Imageable(p).ComputePurpose()))
