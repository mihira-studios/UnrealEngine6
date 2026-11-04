# Doc 101 (P3, convoy follow-the-leader) unattended check on cor sc_05 sh001 (desert): a ground-mode box (the leader) drives ~200 m
# over the dunes; two ground-mode boxes follow it in a column at 1200 cm spacing (follower 2 follows follower 1: a chain). The bar's
# Record records all three (leader first). Verdicts: all FRESH; batch order leader -> f1 -> f2; each follower 1200 cm behind its leader
# ALONG the leader's composed path (within 5 cm) at 3 frames; each follower on the terrain (its origin vs the mean terrain height
# under its four footprint corners, within 2 cm) at the same frames; rendered == composed (within 0.5 cm).
# Entry scripts: p3_setup.py, p3_verify.py. Never raises SystemExit; every verdict is an "[e2e]" line.
import base64, glob, json, math, os, sys

import unreal

PY_API = os.environ.get("THEATRE_PY_API", r"C:\dev\python")
if PY_API not in sys.path:
    sys.path.append(PY_API)
from scripts.theatre_dispatch import theatre_dispatch  # noqa: E402

S = "C:/projects/cor/publish/sequences/sc_05/sc_05_scene.usda"
SH = "sh001"
SCOPE = "sc_05"
SHOT_ROOT = "C:/projects/cor/publish/sequences/sc_05/sh001/sc_05_sh001.usda"
HERO = "/world/sc_05/chr/hero_1"                 # only used to find a spot on the terrain and a heading
LEAD = "/world/sc_05/prp/p3_lead_1"
F1 = "/world/sc_05/prp/p3_follow_1"
F2 = "/world/sc_05/prp/p3_follow_2"
EDITS = "C:/projects/cor/publish/sequences/sc_05/sh001/lay/layout/v001/sc_05_sh001_lay_v001_edits.usda"
STATE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "p3_state.json")
DRIVE_CM = 20000.0
SPACING_CM = 1200.0
LENGTH_CM, WIDTH_CM = 400.0, 200.0               # the box footprint (contact point = the pivot: the box floor sits on it)
SPACING_TOL_CM = 5.0
GROUND_TOL_CM = 2.0
RENDER_TOL_CM = 0.5


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


def say(msg):
    unreal.log("[e2e] P3 " + msg)


def verdict(label, ok, detail=""):
    unreal.log("[e2e] %s  P3 %s%s" % ("PASS" if ok else "FAIL", label, ("  | " + detail) if detail else ""))
    return ok


def console(cmd):
    unreal.log("[e2e] console: " + cmd)
    unreal.SystemLibrary.execute_console_command(None, cmd)


def _world():
    return unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()


def _stage_actor():
    acts = unreal.GameplayStatics.get_all_actors_of_class(_world(), unreal.UsdStageActor)
    return acts[0] if acts else None


def _pxr_stage(actor):
    from pxr import UsdUtils

    want = os.path.normcase(os.path.abspath(str(actor.get_editor_property("root_layer").file_path)))
    for s in UsdUtils.StageCache.Get().GetAllStages():
        rl = s.GetRootLayer()
        if rl and os.path.normcase(rl.realPath) == want:
            return s
    raise RuntimeError("editor stage not in the stage cache: " + want)


def _shot_frames():
    from pxr import Sdf

    lyr = Sdf.Layer.FindOrOpen(SHOT_ROOT)
    return int(lyr.startTimeCode), int(lyr.endTimeCode), float(lyr.timeCodesPerSecond or 24.0)


def _box(edits, path):
    from pxr import Gf, Sdf

    if edits.GetPrimAtPath(path):
        return
    xf = Sdf.CreatePrimInLayer(edits, path)
    xf.specifier, xf.typeName = Sdf.SpecifierDef, "Xform"
    geo = Sdf.PrimSpec(xf, "geo", Sdf.SpecifierDef, "Cube")
    Sdf.AttributeSpec(geo, "size", Sdf.ValueTypeNames.Double).default = 1.0
    # Y-up metres: UE 2 m (right) x 4 m (rig forward, local +Y) x 1.5 m (up) = USD (2, 1.5, 4); floor on the pivot
    Sdf.AttributeSpec(geo, "xformOp:translate", Sdf.ValueTypeNames.Double3).default = Gf.Vec3d(0.0, 0.75, 0.0)
    Sdf.AttributeSpec(geo, "xformOp:scale", Sdf.ValueTypeNames.Double3).default = Gf.Vec3d(2.0, 1.5, 4.0)
    Sdf.AttributeSpec(geo, "xformOpOrder", Sdf.ValueTypeNames.TokenArray).default = ["xformOp:translate", "xformOp:scale"]


def setup():
    from pxr import Sdf

    cast = call("querylib.list_blocking_cast", stage_path=S, shot=SH)
    hero = next((c for c in cast["characters"] if c["prim_path"] == HERO), None)
    if not verdict("hero_1 is in the cast (a spot on the terrain)", hero is not None):
        return
    loc, fwd = hero["location"], hero["facing"]["forward"]
    h = math.hypot(fwd[0], fwd[1]) or 1.0
    fx, fy = fwd[0] / h, fwd[1] / h
    edits = Sdf.Layer.FindOrOpen(EDITS)
    for p in (LEAD, F1, F2):
        _box(edits, p)
    edits.Save()
    start, end, fps = _shot_frames()
    travel = max(2.0, 0.85 * (end - start) / fps)
    # 30 m to the other side of hero_1 from P4's box, a gentle S over ~200 m (a bend to test the spacing ALONG the path)
    sx, sy = loc[0] - 3000.0 * fy, loc[1] + 3000.0 * fx
    mid = (sx + 0.5 * DRIVE_CM * fx - 2500.0 * fy, sy + 0.5 * DRIVE_CM * fy + 2500.0 * fx)
    end_xy = (sx + DRIVE_CM * fx, sy + DRIVE_CM * fy)
    lead_tp = call("animlib.create_route_take", stage_path=S, shot=SH, prim_path=LEAD, start_location=[sx, sy, loc[2]],
                   display_name="p3 leader", save=True)["take_path"]
    call("animlib.set_route_mark", stage_path=S, shot=SH, take_path=lead_tp, mark_name="m001", height_mode="ground", save=True)
    for i, (x, y) in enumerate((mid, end_xy)):
        m = call("animlib.add_route_mark", stage_path=S, shot=SH, take_path=lead_tp, location=[x, y, loc[2]], save=True)["mark_name"]
        call("animlib.set_route_mark", stage_path=S, shot=SH, take_path=lead_tp, mark_name=m, height_mode="ground",
             travel_seconds=travel / 2.0, ease="easeIn" if i == 0 else "easeOut", orient="faceTravel", save=True)
    v = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=lead_tp)
    verdict("leader take bakeable", v.get("kinematic_reason") is None, str(v.get("kinematic_reason")))
    takes = {"lead_take": lead_tp}
    for key, prim, leader in (("f1_take", F1, LEAD), ("f2_take", F2, F1)):
        tp = call("animlib.create_route_take", stage_path=S, shot=SH, prim_path=prim, start_location=[sx, sy, loc[2]],
                  display_name="p3 " + key[:2], save=True)["take_path"]
        call("animlib.set_route_mark", stage_path=S, shot=SH, take_path=tp, mark_name="m001", height_mode="ground", save=True)
        fv = call("animlib.set_route_follow", stage_path=S, shot=SH, take_path=tp, leader=leader, spacing_cm=SPACING_CM, save=True)
        verdict("%s follows %s" % (prim.rsplit("/", 1)[-1], leader.rsplit("/", 1)[-1]), bool(fv.get("follows")),
                json.dumps(fv.get("follows"))[:300])
        takes[key] = tp
    takes["travel"] = travel
    with open(STATE, "w", encoding="utf-8") as f:
        json.dump(takes, f, indent=1)
    console("Theatre.Route.Take.Refresh")
    actor = _stage_actor()
    actors = [c.get_owner() for c in (actor.get_generated_component(p) for p in (LEAD, F1, F2)) if c] if actor else []
    unreal.get_editor_subsystem(unreal.EditorActorSubsystem).set_selected_level_actors(actors)
    say("SETUP DONE %s travel %.2f s (%d actors selected)" % (json.dumps(takes), travel, len(actors)))


def _log_lines():
    console("FLUSHLOG")
    path = max(glob.glob(os.path.join(unreal.Paths.project_log_dir(), "*.log")), key=os.path.getmtime)
    with open(path, encoding="utf-8", errors="replace") as fh:
        return fh.read().splitlines()


def _station_back(poly, upto, pt):
    """Distance along poly[0..upto] from its end back to pt's projection onto it (cm)."""
    total, best, s_best, s = 0.0, None, 0.0, 0.0
    segs = list(zip(poly[:upto], poly[1:upto + 1]))
    for a, b in segs:
        total += math.dist(a, b)
    for a, b in segs:
        ab = [b[k] - a[k] for k in range(3)]
        l2 = sum(c * c for c in ab)
        u = 0.0 if l2 == 0.0 else max(0.0, min(1.0, sum((pt[k] - a[k]) * ab[k] for k in range(3)) / l2))
        q = [a[k] + ab[k] * u for k in range(3)]
        d = math.dist(q, pt)
        if best is None or d < best:
            best, s_best = d, s + math.sqrt(l2) * u
        s += math.sqrt(l2)
    return total - s_best, best


class _Verify:
    def __init__(self):
        from pxr import Usd, UsdGeom

        from theatre_py.python.utils.usd_conversion_utils import usd_loc_to_ue

        self.st = json.load(open(STATE, encoding="utf-8"))
        views = {}
        for key in ("lead_take", "f1_take", "f2_take"):
            v = views[key] = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=self.st[key])
            verdict("%s FRESH after Record" % key, v["state"] == "FRESH", "%s %s" % (v["state"], v.get("reason") or ""))
        for key, leader in (("f1_take", LEAD), ("f2_take", F1)):
            v = views[key]
            verdict("%s depends on %s (follows)" % (key, leader.rsplit("/", 1)[-1]),
                    any(d.get("to_prim") == leader and d.get("kind") == "follows" for d in v.get("depends_on") or []))
            verdict("%s fingerprint carries ;convoy= and ;ground=" % key,
                    ";convoy=" in (v.get("kinematic_fingerprint") or "") and ";ground=" in (v.get("kinematic_fingerprint") or ""),
                    v.get("kinematic_fingerprint") or "")
        lines = _log_lines()
        written = [(i, ln) for i, ln in enumerate(lines) if "Route.Batch:" in ln and "kinematic) written -" in ln]
        idx = {k: [i for i, ln in written if self.st[k] in ln] for k in ("lead_take", "f1_take", "f2_take")}
        verdict("leader, follower 1, follower 2 Written by the bar in that order",
                all(idx.values()) and idx["lead_take"][-1] < idx["f1_take"][-1] < idx["f2_take"][-1], json.dumps(idx))

        actor = self.actor = _stage_actor()
        stage = _pxr_stage(actor)
        start, end, _ = _shot_frames()
        n = end - start
        self.frames = (start + int(0.4 * n), start + int(0.6 * n), start + int(0.8 * n))
        xfs = {p: UsdGeom.Xformable(stage.GetPrimAtPath(p)) for p in (LEAD, F1, F2)}

        def at(p, f):
            return tuple(float(c) for c in usd_loc_to_ue(xfs[p].ComputeLocalToWorldTransform(Usd.TimeCode(f))
                                                         .ExtractTranslation(), stage))

        self.composed = {p: {f: at(p, f) for f in range(start, end + 1)} for p in (LEAD, F1, F2)}
        from theatre_py.python.animlib import _route_ground as rg

        sampler = rg.GroundSampler(stage, SCOPE, start)
        worst_sp, worst_gr = 0.0, 0.0
        for f in self.frames:
            for prim, leader in ((F1, LEAD), (F2, F1)):
                poly = [self.composed[leader][k] for k in range(start, f + 1)]
                back, off = _station_back(poly, len(poly) - 1, self.composed[prim][f])
                worst_sp = max(worst_sp, abs(back - SPACING_CM))
                say("frame %d %s is %.3f cm behind %s along its path (%.3f cm off the path)"
                    % (f, prim.rsplit("/", 1)[-1], back, leader.rsplit("/", 1)[-1], off))
                # terrain: the pivot (= contact) vs the mean terrain height under the four corners of the yaw-only footprint
                m = xfs[prim].ComputeLocalToWorldTransform(Usd.TimeCode(f))
                o = self.composed[prim][f]
                from pxr import Gf

                fwd_usd = m.TransformDir(Gf.Vec3d(0.0, 0.0, 1.0))   # local +Z (USD) = rig forward = UE local +Y
                from theatre_py.python.utils.usd_conversion_utils import usd_dir_to_ue

                fw = usd_dir_to_ue(fwd_usd, stage)
                hh = math.hypot(fw[0], fw[1]) or 1.0
                fx, fy = fw[0] / hh, fw[1] / hh
                rx, ry = -fy, fx
                zs = [sampler.height(o[0] + a * 0.5 * LENGTH_CM * fx + b * 0.5 * WIDTH_CM * rx,
                                     o[1] + a * 0.5 * LENGTH_CM * fy + b * 0.5 * WIDTH_CM * ry) for a in (1, -1) for b in (1, -1)]
                dz = o[2] - sum(zs) / 4.0
                worst_gr = max(worst_gr, abs(dz))
                say("frame %d %s origin z %.3f, mean corner terrain %.3f (dz %.3f cm)" % (f, prim.rsplit("/", 1)[-1], o[2],
                                                                                        sum(zs) / 4.0, dz))
        verdict("followers %g cm behind along the path at %s" % (SPACING_CM, self.frames), worst_sp <= SPACING_TOL_CM,
                "worst %.3f cm" % worst_sp)
        verdict("followers on the terrain at %s" % (self.frames,), worst_gr <= GROUND_TOL_CM, "worst %.3f cm" % worst_gr)
        self.comps = {p: actor.get_generated_component(p) if actor else None for p in (LEAD, F1, F2)}
        self.i, self.wait, self.worst_r = 0, -1, 0.0
        if not verdict("box components found", all(self.comps.values())):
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
            f = self.frames[self.i]
            for p, c in self.comps.items():
                r = c.get_world_location()
                d = math.dist((r.x, r.y, r.z), self.composed[p][f])
                self.worst_r = max(self.worst_r, d)
                say("frame %d %s rendered %s composed %s (%.3f cm)" % (f, p.rsplit("/", 1)[-1], r, self.composed[p][f], d))
            self.i, self.wait = self.i + 1, -1
            if self.i >= len(self.frames):
                self.finish()
        except Exception as exc:  # noqa: BLE001
            verdict("verify ran", False, repr(exc))
            self.finish()

    def finish(self):
        unreal.unregister_slate_post_tick_callback(self.handle)
        verdict("rendered boxes == composed USD at %s" % (self.frames,), self.worst_r <= RENDER_TOL_CM, "worst %.3f cm" % self.worst_r)
        say("VERIFY DONE")


_verify = None


def verify():
    global _verify
    try:
        _verify = _Verify()
    except Exception as exc:  # noqa: BLE001
        verdict("verify ran", False, repr(exc))
        say("VERIFY DONE")
        return
    if getattr(_verify, "handle", None) is None:
        say("VERIFY DONE")
