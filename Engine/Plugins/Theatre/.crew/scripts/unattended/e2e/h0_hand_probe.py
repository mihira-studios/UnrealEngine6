"""Doc 99 slice H0 spike (no product code): does Python's joint math put hand_r / weapon_r where the editor draws them?

For trailer_1 on the loaded shot, at 3 stage times: set the stage actor's time, wait some ticks, then compare
  (a) pxr: UsdSkel joint WORLD transform on the editor's own composed stage -> UE cm (usd_loc_to_ue)
  (b) UE : the generated SkeletalMeshComponent's GetSocketLocation / GetSocketRotation (bones are sockets too)
and (c) weapon_r's parent-bone-space transform in UE vs its USD joint local.
Writes h0_result.json next to this file and logs "H0 DONE".
"""
import json, math, os, sys

import unreal

PY_API = os.environ.get("THEATRE_PY_API", r"C:\dev\python")
if PY_API not in sys.path:
    sys.path.append(PY_API)

from pxr import Gf, Usd, UsdGeom, UsdSkel, UsdUtils  # noqa: E402
from theatre_py.python.utils import usd_conversion_utils as cu  # noqa: E402

CHAR = "trailer_1"
JOINTS = ("hand_r", "weapon_r", "head")
OUT = os.path.join(os.path.dirname(__file__), "h0_result.json")


def log(msg):
    unreal.log("H0 " + msg)


def _world():
    return unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()


def _stage_actor():
    acts = unreal.GameplayStatics.get_all_actors_of_class(_world(), unreal.UsdStageActor)
    for a in acts:
        log("stage actor " + a.get_name() + " root " + str(a.get_editor_property("root_layer").file_path))
    shot = [a for a in acts if "sh003" in str(a.get_editor_property("root_layer").file_path)]
    return (shot or acts or [None])[0]


def _pxr_stage(actor):
    want = os.path.normcase(os.path.abspath(str(actor.get_editor_property("root_layer").file_path)))
    for s in UsdUtils.StageCache.Get().GetAllStages():
        rl = s.GetRootLayer()
        if rl and os.path.normcase(rl.realPath) == want:
            return s
    raise RuntimeError("editor stage not in the stage cache: " + want)


def _find(stage):
    for p in stage.Traverse():
        if p.GetName() == CHAR and "/chr/" in str(p.GetPath()):
            char = p
            break
    else:
        raise RuntimeError("no character " + CHAR)
    skel_root = skel = None
    for p in Usd.PrimRange(char):
        if skel_root is None and p.IsA(UsdSkel.Root):
            skel_root = p
        if skel is None and p.IsA(UsdSkel.Skeleton):
            skel = p
    return char, skel_root, skel


def _component(actor, prims):
    for prim in prims:
        comp = actor.get_generated_component(str(prim.GetPath()))
        if comp is None:
            continue
        if isinstance(comp, unreal.SkeletalMeshComponent):
            return comp, str(prim.GetPath())
        for c in comp.get_children_components(True):
            if isinstance(c, unreal.SkeletalMeshComponent):
                return c, str(prim.GetPath()) + " (child)"
    return None, None


def _pxr_joints(stage, skel, t):
    cache = UsdSkel.Cache()
    q = cache.GetSkelQuery(UsdSkel.Skeleton(skel))
    names = [str(j).split("/")[-1] for j in q.GetJointOrder()]
    world = q.ComputeJointWorldTransforms(UsdGeom.XformCache(Usd.TimeCode(t)))
    local = q.ComputeJointLocalTransforms(Usd.TimeCode(t))
    out = {}
    for j in JOINTS:
        i = names.index(j)
        m = Gf.Matrix4d(world[i])
        pos = cu.usd_loc_to_ue(m.ExtractTranslation(), stage)
        # axes of the joint frame (scale stripped) expressed as UE directions
        axes = []
        for r in range(3):
            v = Gf.Vec3d(m[r][0], m[r][1], m[r][2])
            axes.append([round(c, 5) for c in cu.usd_dir_to_ue(v.GetNormalized(), stage)])
        lt = Gf.Matrix4d(local[i])
        out[j] = {"pos": [round(c, 3) for c in pos], "axes_ue": axes,
                  "local_t": [round(c, 4) for c in lt.ExtractTranslation()],
                  "local_q": [round(c, 5) for c in [lt.ExtractRotationQuat().GetReal(),
                                                    *lt.ExtractRotationQuat().GetImaginary()]]}
    return out


def _ue_joints(comp):
    out = {}
    for j in JOINTS:
        loc = comp.get_socket_location(j)
        rot = comp.get_socket_rotation(j)
        fwd, right, up = rot.get_forward_vector(), rot.get_right_vector(), rot.get_up_vector()
        out[j] = {"pos": [round(loc.x, 3), round(loc.y, 3), round(loc.z, 3)],
                  "fwd": [round(fwd.x, 5), round(fwd.y, 5), round(fwd.z, 5)],
                  "right": [round(right.x, 5), round(right.y, 5), round(right.z, 5)],
                  "up": [round(up.x, 5), round(up.y, 5), round(up.z, 5)]}
    tr = comp.get_socket_transform("weapon_r", unreal.RelativeTransformSpace.RTS_PARENT_BONE_SPACE)
    q = tr.rotation
    out["weapon_r_parent_space"] = {"t": [round(tr.translation.x, 4), round(tr.translation.y, 4), round(tr.translation.z, 4)],
                                    "q_wxyz": [round(q.w, 5), round(q.x, 5), round(q.y, 5), round(q.z, 5)]}
    return out


class Probe:
    def __init__(self):
        self.actor = _stage_actor()
        self.stage = _pxr_stage(self.actor)
        self.char, self.skel_root, self.skel = _find(self.stage)
        self.comp, self.comp_path = _component(self.actor, [self.skel_root, self.skel, self.char])
        s, e = self.stage.GetStartTimeCode(), self.stage.GetEndTimeCode()
        # the scene stage has no time range; sh003's clip window is stage 482..842 (= shot 1001..1361, sc_02_scene_clips.usda)
        self.times = [float(x) for x in os.environ.get("H0_TIMES", "1010,1180,1350").split(",")]
        log(f"stage {self.stage.GetRootLayer().identifier} range {s}..{e} actor time {self.actor.get_time()} "
            f"skelRoot {self.skel_root.GetPath() if self.skel_root else None} comp {self.comp_path} "
            f"actor xform {self.actor.get_actor_transform()}")
        self.results = {"stage": self.stage.GetRootLayer().identifier, "component": self.comp_path, "frames": []}
        self.i, self.wait = 0, -1
        self.handle = unreal.register_slate_post_tick_callback(self.tick)

    def tick(self, _dt):
        try:
            if self.comp is None:
                raise RuntimeError("no SkeletalMeshComponent generated for " + CHAR)
            if self.wait < 0:
                self.actor.set_time(float(self.times[self.i]))
                self.wait = 15
                return
            self.wait -= 1
            if self.wait > 0:
                return
            t = self.times[self.i]
            px, ue = _pxr_joints(self.stage, self.skel, t), _ue_joints(self.comp)
            row = {"time": t, "pxr": px, "ue": ue, "dist_cm": {}, "axis_dots": {}}
            for j in JOINTS:
                row["dist_cm"][j] = round(math.dist(px[j]["pos"], ue[j]["pos"]), 4)
                row["axis_dots"][j] = [round(sum(a * b for a, b in zip(px[j]["axes_ue"][r], ue[j][k])), 4)
                                       for r in range(3) for k in ("fwd", "right", "up")]
            log(f"t={t} dist_cm={row['dist_cm']}")
            self.results["frames"].append(row)
            self.i, self.wait = self.i + 1, -1
            if self.i >= len(self.times):
                self.finish()
        except Exception as exc:  # noqa: BLE001
            self.results["error"] = repr(exc)
            log("ERROR " + repr(exc))
            self.finish()

    def finish(self):
        unreal.unregister_slate_post_tick_callback(self.handle)
        with open(OUT, "w", encoding="utf-8") as f:
            json.dump(self.results, f, indent=1)
        log("DONE -> " + OUT)


_probe = Probe()
