# Doc 100 G5 + doc 99 H6 unattended UI check on cor sc_05 sh001 (the desert, hero_1, rifle_1 held by hero_1 from plan_h45):
#   setup   - a 4.5 x 1.9 x 1.5 m box prop vehicle_1 (pivot at its bottom centre) near hero_1, with a Route take (START only);
#   drive   - with the vehicle's tray tab open: the Follow ground toggle (Theatre.Route.FollowGround 1, the tab's own service call),
#             two Add Marks clicks ~100 m apart (Theatre.Route.PlaceMark: the placement path that makes a new mark follow the
#             ground), travel times through the tray's write path (Theatre.Route.ManualEdit);
#   verify  - after the bar's Record: the vehicle take FRESH with ";ground=" in its fingerprint, and the RENDERED vehicle resting on
#             the terrain at 3 frames: the mean of its 4 bottom corners' (terrain Z - corner Z) within 2 cm, terrain from the
#             evaluator's own ground reader (animlib._route_ground.GroundSampler).
# Never raises SystemExit; every verdict is an "[e2e]" line (PASS / FAIL).
import base64, json, math, os, sys, time

import unreal

PY_API = os.environ.get("THEATRE_PY_API", r"C:\dev\python")
if PY_API not in sys.path:
    sys.path.append(PY_API)
from scripts.theatre_dispatch import theatre_dispatch  # noqa: E402

S = "C:/projects/cor/publish/sequences/sc_05/sc_05_scene.usda"
SH = "sh001"
SCOPE = "sc_05"
HERO = "/world/sc_05/chr/hero_1"
VEH = "/world/sc_05/prp/vehicle_1"
EDITS = "C:/projects/cor/publish/sequences/sc_05/sh001/lay/layout/v001/sc_05_sh001_lay_v001_edits.usda"
STATE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "g5h6_state.json")
LENGTH_CM, WIDTH_CM, HEIGHT_CM = 450.0, 190.0, 150.0
LEG_CM = 10000.0                 # two legs: ~200 m over the dunes
TOL_CM = 2.0


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


def say(msg):
    unreal.log("[e2e] G5H6 " + msg)


def verdict(label, ok, detail=""):
    unreal.log("[e2e] %s  G5H6 %s%s" % ("PASS" if ok else "FAIL", label, ("  | " + detail) if detail else ""))
    return ok


def console(cmd):
    unreal.log("[e2e] console: " + cmd)
    unreal.SystemLibrary.execute_console_command(None, cmd)


def _world():
    return unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()


def _stage_actor():
    acts = unreal.GameplayStatics.get_all_actors_of_class(_world(), unreal.UsdStageActor)
    return acts[0] if acts else None


def _sampler():
    from theatre_py.python.animlib import _route_ground as rg
    from theatre_py.python.animlib import _route_take as rt

    ctx = rt.resolve_shot(S, SH, "g5h6")
    return rg.GroundSampler(ctx.stage, SCOPE, ctx.shot_start), ctx


def _route_points(start):
    """START + two marks LEG_CM apart, heading toward the desert's middle (it spans about +-508 m) so the route stays on it."""
    x, y = start[0], start[1]
    r = math.hypot(x, y)
    dx, dy = ((-x / r, -y / r) if r > 15000.0 else (1.0, 0.0))
    return [(x + dx * LEG_CM * k, y + dy * LEG_CM * k) for k in (1, 2)]


def setup():
    from pxr import Gf, Sdf

    from theatre_py.python.utils.usd_conversion_utils import ue_loc_to_usd_d
    from theatre_py.python.utils.usd_utils import get_stage

    cast = call("querylib.list_blocking_cast", stage_path=S, shot=SH)
    hero = next((c for c in cast["characters"] if c["prim_path"] == HERO), None)
    if not verdict("hero_1 is in the cast", hero is not None, str([c["name"] for c in cast["characters"]])):
        return
    sampler, ctx = _sampler()
    sx, sy = hero["location"][0] + 1500.0, hero["location"][1] + 1500.0          # 15 m off hero_1, on the sand
    try:
        sz = sampler.height(sx, sy, "the vehicle's start")
    except Exception as exc:  # noqa: BLE001
        verdict("ground under the vehicle's start", False, repr(exc))
        return
    edits = Sdf.Layer.FindOrOpen(EDITS)
    stage = get_stage(S)
    if not edits.GetPrimAtPath(VEH):
        xf = Sdf.CreatePrimInLayer(edits, VEH)
        xf.specifier, xf.typeName = Sdf.SpecifierDef, "Xform"
        t = Sdf.AttributeSpec(xf, "xformOp:translate", Sdf.ValueTypeNames.Double3)
        t.default = Gf.Vec3d(*ue_loc_to_usd_d([sx, sy, sz], stage))
        Sdf.AttributeSpec(xf, "xformOpOrder", Sdf.ValueTypeNames.TokenArray).default = ["xformOp:translate"]
        geo = Sdf.PrimSpec(xf, "geo", Sdf.SpecifierDef, "Cube")
        Sdf.AttributeSpec(geo, "size", Sdf.ValueTypeNames.Double).default = 1.0
        # Y-up metres: 4.5 m long (X), 1.5 m tall (Y), 1.9 m wide (Z); lifted half its height so the pivot is the bottom centre
        Sdf.AttributeSpec(geo, "xformOp:translate", Sdf.ValueTypeNames.Double3).default = Gf.Vec3d(0.0, HEIGHT_CM / 200.0, 0.0)
        Sdf.AttributeSpec(geo, "xformOp:scale", Sdf.ValueTypeNames.Double3).default = Gf.Vec3d(
            LENGTH_CM / 100.0, HEIGHT_CM / 100.0, WIDTH_CM / 100.0)
        Sdf.AttributeSpec(geo, "xformOpOrder", Sdf.ValueTypeNames.TokenArray).default = ["xformOp:translate", "xformOp:scale"]
        edits.Save()
    takes = [t for t in call("querylib.list_route_takes", stage_path=S, shot=SH)["takes"] if t["prim_path"] == VEH]
    tp = takes[0]["take_path"] if takes else call("animlib.create_route_take", stage_path=S, shot=SH, prim_path=VEH,
                                                  save=True)["take_path"]
    v = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=tp)
    for mk in reversed(v["marks"][1:]):                     # a re-run starts from START only, free
        call("animlib.remove_route_mark", stage_path=S, shot=SH, take_path=tp, mark_name=mk["name"], save=True)
    call("animlib.set_route_mark", stage_path=S, shot=SH, take_path=tp, mark_name=v["marks"][0]["name"],
         clear=["height_mode"], save=True)
    fps = float(v.get("fps") or 24.0)
    start_f, end_f = float(v["shot_start_frame"]), float(v.get("shot_end_frame") or v["shot_start_frame"] + 240)
    travel = max(2.0, round(((end_f - start_f) / fps - 1.0) / 2.0, 2))
    points = _route_points((sx, sy))
    with open(STATE, "w", encoding="utf-8") as f:
        json.dump({"veh_take": tp, "start": [sx, sy, sz], "points": points, "travel": travel,
                   "frames": [start_f, end_f]}, f, indent=1)
    console("Theatre.Route.Take.Refresh")
    say("SETUP DONE vehicle %s start (%.0f, %.0f, %.0f) travel %.2f s per leg" % (tp, sx, sy, sz, travel))


class _Drive:
    """The tray's edits apply one at a time (an edit in flight refuses a ground-following placement, and the next one reads the view the
    previous one wrote), so the console twins are issued ONE per step and each step is VERIFIED against the take (a fresh
    get_route_take) before the next: a step that does not land within its timeout fails the check loudly and stops - it never hangs and
    never carries on over a lost edit. Runs on the slate post-tick so the editor keeps ticking between steps."""

    STEP_TIMEOUT_S = 25.0

    def __init__(self):
        self.st = json.load(open(STATE, encoding="utf-8"))
        self.tp = self.st["veh_take"]
        self.sampler, _ = _sampler()
        self.todo = [("follow", None)] + [("place", p) for p in self.st["points"]] + [("travel", None)]
        self.cur, self.issued_at, self.base = None, 0.0, 0
        self.travel_i = 0
        self.handle = unreal.register_slate_post_tick_callback(self.tick)

    def _take(self):
        return call("querylib.get_route_take", stage_path=S, shot=SH, take_path=self.tp)

    def _finish(self, ok=True):
        if self.handle is not None:
            unreal.unregister_slate_post_tick_callback(self.handle)
            self.handle = None
        if ok:
            v = self._take()
            modes = [(m["name"], m.get("height_mode")) for m in v["marks"]]
            verdict("3 marks, every one follows the ground (toggle + 2 placed marks)",
                    len(modes) == 3 and all(h == "ground" for _, h in modes), str(modes))
            verdict("vehicle take bakeable", bool(v.get("bakeable")), str(v.get("kinematic_reason") or v.get("reason") or ""))
            p = call("querylib.preview_route_kinematic", stage_path=S, shot=SH, take_path=self.tp, frame_step=24)
            g = p.get("ground") or {}
            verdict("preview follows the ground", bool(p.get("bakeable")) and bool(g),
                    "reason %s; max pitch %s, max roll %s, max penetration %s cm" % (
                        p.get("reason"), g.get("max_pitch_deg"), g.get("max_roll_deg"), g.get("max_penetration_cm")))
            say("tray should show: vehicle_1 tab 'Follow ground: on' (highlighted), 3 cards; viewport: a violet path draped over the "
                "dunes, rings on the sand under each mark with a dashed drop line from each handle")
        say("DRIVE DONE" if ok else "DRIVE DONE (a step did not land - see the FAIL above; Record skipped its checks)")

    def _issue(self, kind, arg):
        v = self._take()
        self.base = len(v["marks"])
        if kind == "follow":
            console("Theatre.Route.FollowGround 1")
        elif kind == "place":
            z = self.st["start"][2]
            try:
                z = self.sampler.height(arg[0], arg[1], "a vehicle mark")
            except Exception as exc:  # noqa: BLE001
                verdict("ground under the planned mark (%.0f, %.0f)" % (arg[0], arg[1]), False, repr(exc))
            console("Theatre.Route.PlaceMark %.1f %.1f %.1f" % (arg[0], arg[1], z + 50.0))
        elif kind == "travel":
            m = v["marks"][1 + self.travel_i]
            console("Theatre.Route.ManualEdit animlib.set_route_mark {'mark_name':'%s','travel_seconds':%s}" % (m["name"], self.st["travel"]))

    def _landed(self, kind):
        v = self._take()
        if kind == "follow":
            return all(m.get("height_mode") == "ground" for m in v["marks"])
        if kind == "place":
            return len(v["marks"]) == self.base + 1 and all(m.get("height_mode") == "ground" for m in v["marks"])
        if kind == "travel":
            m = v["marks"][1 + self.travel_i]
            return abs(float(m.get("travel_seconds") or 0.0) - float(self.st["travel"])) < 0.01
        return True

    def tick(self, _dt):
        try:
            now = time.time()
            if self.cur is None:
                if not self.todo:
                    self._finish(True)
                    return
                self.cur = self.todo.pop(0)
                self.issued_at = now
                self._issue(*self.cur)
                self.next_poll = now + 1.0
                return
            if now < self.next_poll:
                return
            self.next_poll = now + 1.0
            kind = self.cur[0]
            if self._landed(kind):
                say("step %s landed after %.1f s" % (kind, now - self.issued_at))
                if kind == "travel":
                    self.travel_i += 1
                    if self.travel_i < len(self._take()["marks"]) - 1:
                        self.todo.insert(0, ("travel", None))
                self.cur = None
            elif now - self.issued_at > self.STEP_TIMEOUT_S:
                verdict("step %s landed within %.0f s" % (kind, self.STEP_TIMEOUT_S), False,
                        "the take did not change: is vehicle_1's tab open (log: 'input not applied')? marks now %s" % [
                            (m["name"], m.get("height_mode")) for m in self._take()["marks"]])
                self._finish(False)
        except Exception as exc:  # noqa: BLE001
            verdict("drive ran", False, repr(exc))
            self._finish(False)


_drive = None


def drive():
    global _drive
    _drive = _Drive()


class _Verify:
    """Take state + fingerprint, then the RENDERED vehicle (its generated component) at 3 frames vs the terrain under its corners."""

    def __init__(self):
        self.handle = None
        self.st = json.load(open(STATE, encoding="utf-8"))
        v = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=self.st["veh_take"])
        verdict("vehicle take FRESH after Record", v["state"] == "FRESH", "%s %s" % (v["state"], v.get("reason") or ""))
        fp = ((v.get("bake") or {}).get("solver_fingerprint") or "")
        verdict("recorded fingerprint carries ;ground=", ";ground=" in fp, fp)
        start_f, end_f = self.st["frames"]
        self.frames = [round(start_f + (end_f - start_f) * k) for k in (0.1, 0.5, 0.9)]
        self.sampler, _ = _sampler()
        self.actor = _stage_actor()
        self.comp = self.actor.get_generated_component(VEH) if self.actor else None
        if not verdict("vehicle component found", self.comp is not None):
            return
        self.i, self.wait, self.rows = 0, -1, []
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
            xf = self.comp.get_world_transform()
            deltas = []
            for cx, cy in ((LENGTH_CM / 2, WIDTH_CM / 2), (LENGTH_CM / 2, -WIDTH_CM / 2), (-LENGTH_CM / 2, WIDTH_CM / 2),
                           (-LENGTH_CM / 2, -WIDTH_CM / 2)):
                c = xf.transform_location(unreal.Vector(cx, cy, 0.0))
                deltas.append(self.sampler.height(c.x, c.y, "a vehicle corner") - c.z)
            o = self.comp.get_world_location()
            centre = self.sampler.height(o.x, o.y, "the vehicle") - o.z
            mean = sum(deltas) / 4.0
            self.rows.append((self.frames[self.i], mean))
            verdict("frame %d: vehicle rests on the terrain (mean corner gap within %.0f cm)" % (self.frames[self.i], TOL_CM),
                    abs(mean) <= TOL_CM,
                    "mean %.3f cm, corners %s cm, terrain at the centre %.2f cm above the pivot (a crest / trough under the "
                    "middle - not a wheel), pivot (%.0f, %.0f, %.1f)" % (mean, [round(d, 2) for d in deltas], centre, o.x, o.y, o.z))
            self.i, self.wait = self.i + 1, -1
            if self.i >= len(self.frames):
                self.finish()
        except Exception as exc:  # noqa: BLE001
            verdict("verify ran", False, repr(exc))
            self.finish()

    def finish(self):
        unreal.unregister_slate_post_tick_callback(self.handle)
        say("VERIFY DONE")


_verify = None


def verify():
    global _verify
    _verify = _Verify()
    if _verify.handle is None:
        say("VERIFY DONE")
