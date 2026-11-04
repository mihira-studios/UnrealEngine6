# Doc 102 P4 unattended check on cor sc_05 sh001 (desert): a ground-mode box (the "vehicle") drives ~200 m, and a follow camera
# sits 800 cm behind / 250 cm up in its yaw frame, lag 0. The bar's Record records both (vehicle first, the camera after it).
# Entry scripts: p4_setup.py (box + its ground take, the follow camera via animlib.build_follow_camera record=False, select actors),
# p4_verify.py (states, batch order, registration, RENDERED camera vs the vehicle frame offset at 3 frames, aim angle).
# Never raises SystemExit; every verdict is an "[e2e]" line.
import base64, glob, json, math, os, sys

import unreal

PY_API = os.environ.get("THEATRE_PY_API", r"C:\dev\python")
if PY_API not in sys.path:
    sys.path.append(PY_API)
from scripts.theatre_dispatch import theatre_dispatch  # noqa: E402

S = "C:/projects/cor/publish/sequences/sc_05/sc_05_scene.usda"
SH = "sh001"
SHOT_ROOT = "C:/projects/cor/publish/sequences/sc_05/sh001/sc_05_sh001.usda"
HERO = "/world/sc_05/chr/hero_1"                 # only used to find a spot on the terrain and a heading
_R = os.environ.get("P4_RUN", "1")
BOX = "/world/sc_05/prp/p4_box_%s" % _R
CAM_NAME = "cam_p4follow%s" % ("" if _R == "1" else _R)
CAM = "/world/sc_05/cameras/" + CAM_NAME
EDITS = "C:/projects/cor/publish/sequences/sc_05/sh001/lay/layout/v001/sc_05_sh001_lay_v001_edits.usda"
STATE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "p4_state.json")
OFFSET = {"forward": -800.0, "right": 0.0, "up": 250.0}
DRIVE_CM = 20000.0
POS_TOL_CM = 1.0
AIM_TOL_DEG = 0.5


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


def say(msg):
    unreal.log("[e2e] P4 " + msg)


def verdict(label, ok, detail=""):
    unreal.log("[e2e] %s  P4 %s%s" % ("PASS" if ok else "FAIL", label, ("  | " + detail) if detail else ""))
    return ok


def console(cmd):
    unreal.log("[e2e] console: " + cmd)
    unreal.SystemLibrary.execute_console_command(None, cmd)


def _world():
    return unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()


def _stage_actor():
    acts = unreal.GameplayStatics.get_all_actors_of_class(_world(), unreal.UsdStageActor)
    return acts[0] if acts else None


def _shot_frames():
    from pxr import Sdf

    lyr = Sdf.Layer.FindOrOpen(SHOT_ROOT)
    return int(lyr.startTimeCode), int(lyr.endTimeCode), float(lyr.timeCodesPerSecond or 24.0)


def setup():
    from pxr import Gf, Sdf

    cast = call("querylib.list_blocking_cast", stage_path=S, shot=SH)
    hero = next((c for c in cast["characters"] if c["prim_path"] == HERO), None)
    if not verdict("hero_1 is in the cast (a spot on the terrain)", hero is not None):
        return
    loc, fwd = hero["location"], hero["facing"]["forward"]
    h = math.hypot(fwd[0], fwd[1]) or 1.0
    fx, fy = fwd[0] / h, fwd[1] / h
    # The vehicle: a 400 x 200 x 150 cm box (UE: 4 m long along its rig forward = local +Y), authored in the shot's edits (Y-up m).
    edits = Sdf.Layer.FindOrOpen(EDITS)
    if not edits.GetPrimAtPath(BOX):
        xf = Sdf.CreatePrimInLayer(edits, BOX)
        xf.specifier, xf.typeName = Sdf.SpecifierDef, "Xform"
        geo = Sdf.PrimSpec(xf, "geo", Sdf.SpecifierDef, "Cube")
        Sdf.AttributeSpec(geo, "size", Sdf.ValueTypeNames.Double).default = 1.0
        # Y-up stage: a UE (x, y, z) extent is USD (x, z, y), so UE 2 m (x, right) x 4 m (y, rig forward) x 1.5 m (z) = USD (2, 1.5, 4)
        Sdf.AttributeSpec(geo, "xformOp:translate", Sdf.ValueTypeNames.Double3).default = Gf.Vec3d(0.0, 0.75, 0.0)
        Sdf.AttributeSpec(geo, "xformOp:scale", Sdf.ValueTypeNames.Double3).default = Gf.Vec3d(2.0, 1.5, 4.0)
        Sdf.AttributeSpec(geo, "xformOpOrder", Sdf.ValueTypeNames.TokenArray).default = ["xformOp:translate", "xformOp:scale"]
        edits.Save()
    start, end, fps = _shot_frames()
    travel = max(2.0, 0.8 * (end - start) / fps)
    sx, sy = loc[0] + 1500.0 * fy, loc[1] - 1500.0 * fx           # 15 m to the side of hero_1, so the box never drives through it
    ex, ey = sx + DRIVE_CM * fx, sy + DRIVE_CM * fy
    box_tp = call("animlib.create_route_take", stage_path=S, shot=SH, prim_path=BOX, start_location=[sx, sy, loc[2]],
                  display_name="p4 vehicle", save=True)["take_path"]
    call("animlib.set_route_mark", stage_path=S, shot=SH, take_path=box_tp, mark_name="m001", height_mode="ground", save=True)
    m = call("animlib.add_route_mark", stage_path=S, shot=SH, take_path=box_tp, location=[ex, ey, loc[2]], save=True)["mark_name"]
    call("animlib.set_route_mark", stage_path=S, shot=SH, take_path=box_tp, mark_name=m, height_mode="ground",
         travel_seconds=travel, ease="easeInOut", orient="faceTravel", save=True)
    v = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=box_tp)
    verdict("vehicle take bakeable", v.get("kinematic_reason") is None, str(v.get("kinematic_reason")))
    # The follow camera, as an agent makes it: build_follow_camera, record=False (the bar records it, behind the vehicle).
    out = call("animlib.build_follow_camera", stage_path=S, cam_name=CAM_NAME, vehicle=BOX, offset=OFFSET,
               horizontal_aperture_mm=36.0, vertical_aperture_mm=24.0, focal_mm=35.0, clipping_far_cm=2000000.0)
    verdict("follow camera stored", bool(out and out.get("take_path")), json.dumps(out)[:400])
    with open(STATE, "w", encoding="utf-8") as f:
        json.dump({"box_take": box_tp, "cam_take": out["take_path"], "travel": travel}, f, indent=1)
    console("Theatre.Route.Take.Refresh")
    actor = _stage_actor()
    actors = [c.get_owner() for c in (actor.get_generated_component(p) for p in (BOX, CAM)) if c] if actor else []
    unreal.get_editor_subsystem(unreal.EditorActorSubsystem).set_selected_level_actors(actors)
    say("SETUP DONE box %s cam %s travel %.2f s (%d actors selected)" % (box_tp, out["take_path"], travel, len(actors)))


def _log_lines():
    console("FLUSHLOG")
    path = max(glob.glob(os.path.join(unreal.Paths.project_log_dir(), "*.log")), key=os.path.getmtime)
    with open(path, encoding="utf-8", errors="replace") as fh:
        return fh.read().splitlines()


def _active_cam_sublayers(layout):
    from pxr import Sdf

    lay = Sdf.Layer.FindOrOpen(layout)
    base = os.path.dirname(lay.realPath)
    return [s for s in (os.path.normpath(os.path.join(base, p)).replace("\\", "/") for p in lay.subLayerPaths)
            if "/takes/%s/" % CAM_NAME in s]


class _Verify:
    def __init__(self):
        self.st = json.load(open(STATE, encoding="utf-8"))
        views = {}
        for key in ("box_take", "cam_take"):
            v = views[key] = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=self.st[key])
            verdict("%s FRESH after Record" % key, v["state"] == "FRESH", "%s %s" % (v["state"], v.get("reason") or ""))
        cam = views["cam_take"]
        verdict("camera depends on the vehicle", any(d.get("to_prim") == BOX for d in cam.get("depends_on") or []))
        verdict("camera fingerprint carries camfollow", ";camfollow=" in (cam.get("kinematic_fingerprint") or ""))
        lines = _log_lines()
        written = [(i, ln) for i, ln in enumerate(lines) if "Route.Batch:" in ln and "kinematic) written -" in ln]
        wb = [i for i, ln in written if self.st["box_take"] in ln]
        wc = [i for i, ln in written if self.st["cam_take"] in ln]
        verdict("vehicle and camera Written by the bar, vehicle first", bool(wb and wc) and wb[-1] < wc[-1],
                "box lines %s cam lines %s" % (wb, wc))
        art = (cam.get("bake") or {}).get("artifact") or cam.get("active_artifact")
        from theatre_py.python.utils import ue_bridge

        ctx = ue_bridge.get_current_shot_context()
        reg = ue_bridge.set_camera_take_active(SH, CAM, art, True) if art else {"applied": False, "message": "no artifact"}
        verdict("camera take registered (timeline row)", reg["applied"], reg["message"])
        subs = _active_cam_sublayers(ctx["layout_layer_path"])
        verdict("exactly one camera take sublayered in the layout", len(subs) == 1, str(subs))
        start, end, _ = _shot_frames()
        self.frames = (start + 5, (start + end) // 2, end - 5)
        actor = self.actor = _stage_actor()
        self.box = actor.get_generated_component(BOX) if actor else None
        camc = actor.get_generated_component(CAM) if actor else None
        self.cam = None
        for c in ([camc] + list(camc.get_children_components(True)) if camc else []):
            if isinstance(c, unreal.CameraComponent):
                self.cam = c
                break
        self.i, self.wait, self.worst_pos, self.worst_aim = 0, -1, 0.0, 0.0
        if not verdict("box + camera components found", bool(self.box and self.cam)):
            return
        self.handle = unreal.register_slate_post_tick_callback(self.tick)

    def tick(self, _dt):
        try:
            if self.wait < 0:
                self.actor.set_time(float(self.frames[self.i]))
                self.wait = 15
                return
            self.wait -= 1
            if self.wait > 0:
                return
            b = self.box.get_world_location()
            fwd = self.box.get_right_vector()            # rig forward = local +Y (Maya rig convention)
            h = math.hypot(fwd.x, fwd.y)
            fx, fy = fwd.x / h, fwd.y / h                 # yaw frame: heading only
            want = (b.x + OFFSET["forward"] * fx - OFFSET["right"] * fy, b.y + OFFSET["forward"] * fy + OFFSET["right"] * fx,
                    b.z + OFFSET["up"])
            c = self.cam.get_world_location()
            d = math.dist((c.x, c.y, c.z), want)
            look = self.cam.get_forward_vector()
            to = (b.x - c.x, b.y - c.y, b.z - c.z)
            n = math.sqrt(sum(t * t for t in to)) or 1.0
            cosang = (look.x * to[0] + look.y * to[1] + look.z * to[2]) / n
            ang = math.degrees(math.acos(max(-1.0, min(1.0, cosang))))
            self.worst_pos, self.worst_aim = max(self.worst_pos, d), max(self.worst_aim, ang)
            say("frame %d box %s cam %s want (%.2f, %.2f, %.2f) pos err %.3f cm aim err %.4f deg"
                % (self.frames[self.i], b, c, want[0], want[1], want[2], d, ang))
            self.i, self.wait = self.i + 1, -1
            if self.i >= len(self.frames):
                self.finish()
        except Exception as exc:  # noqa: BLE001
            verdict("verify ran", False, repr(exc))
            self.finish()

    def finish(self):
        unreal.unregister_slate_post_tick_callback(self.handle)
        verdict("camera on the vehicle-frame offset at %s" % (self.frames,), self.worst_pos <= POS_TOL_CM,
                "worst %.3f cm" % self.worst_pos)
        verdict("camera aims at the vehicle", self.worst_aim <= AIM_TOL_DEG, "worst %.4f deg" % self.worst_aim)
        say("VERIFY DONE")


_verify = None


def verify():
    global _verify
    _verify = _Verify()
    if getattr(_verify, "handle", None) is None:
        say("VERIFY DONE")
