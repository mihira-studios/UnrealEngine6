# Doc 99 H4/H5 unattended check on cor sc_05 sh001 (desert, hero_1): a prop held in hero_1's right hand follows the hand after the
# bar's Record, and a SECOND Record after editing hero_1 pulls the FRESH prop in behind it (H5) and re-records it.
# Entry scripts: h45_setup.py (props + takes + hold, select actors), h45_edit.py (move hero_1's last mark), h45_verify.py (states,
# batch log lines, and the rendered prop vs the rendered hand at 3 frames). Never raises SystemExit; every verdict is an "[e2e]" line.
import base64, glob, json, math, os, sys

import unreal

PY_API = os.environ.get("THEATRE_PY_API", r"C:\dev\python")
if PY_API not in sys.path:
    sys.path.append(PY_API)
from scripts.theatre_dispatch import theatre_dispatch  # noqa: E402

S = "C:/projects/cor/publish/sequences/sc_05/sc_05_scene.usda"
SH = "sh001"
HERO = "/world/sc_05/chr/hero_1"
PROP = "/world/sc_05/prp/rifle_1"
EDITS = "C:/projects/cor/publish/sequences/sc_05/sh001/lay/layout/v001/sc_05_sh001_lay_v001_edits.usda"
STATE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "h45_state.json")
FRAMES = (1010, 1060, 1110)


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


def say(msg):
    unreal.log("[e2e] H45 " + msg)


def verdict(label, ok, detail=""):
    unreal.log("[e2e] %s  H45 %s%s" % ("PASS" if ok else "FAIL", label, ("  | " + detail) if detail else ""))
    return ok


def console(cmd):
    unreal.log("[e2e] console: " + cmd)
    unreal.SystemLibrary.execute_console_command(None, cmd)


def _world():
    return unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()


def _stage_actor():
    acts = unreal.GameplayStatics.get_all_actors_of_class(_world(), unreal.UsdStageActor)
    return acts[0] if acts else None


def _ground_z(x, y, z_hint):
    hit = unreal.SystemLibrary.line_trace_single(_world(), unreal.Vector(x, y, z_hint + 5000.0), unreal.Vector(x, y, z_hint - 5000.0),
                                                 unreal.TraceTypeQuery.TRACE_TYPE_QUERY1, False, [], unreal.DrawDebugTrace.NONE, True)
    try:
        return float(hit.to_tuple()[4].z) if hit and hit.to_tuple()[0] else z_hint
    except Exception:  # noqa: BLE001 - a hit struct this build exposes differently: keep the hint
        return z_hint


def setup():
    from pxr import Gf, Sdf

    cast = call("querylib.list_blocking_cast", stage_path=S, shot=SH)
    hero = next((c for c in cast["characters"] if c["prim_path"] == HERO), None)
    if not verdict("hero_1 is in the cast", hero is not None, str([c["name"] for c in cast["characters"]])):
        return
    loc, fwd = hero["location"], hero["facing"]["forward"]
    # The prop: a 80 x 6 x 6 cm box under prp/, authored in the shot's edits (Y-up metres), near the hand.
    edits = Sdf.Layer.FindOrOpen(EDITS)
    if not edits.GetPrimAtPath(PROP):
        xf = Sdf.CreatePrimInLayer(edits, PROP)
        xf.specifier, xf.typeName = Sdf.SpecifierDef, "Xform"
        geo = Sdf.PrimSpec(xf, "geo", Sdf.SpecifierDef, "Cube")
        Sdf.AttributeSpec(geo, "size", Sdf.ValueTypeNames.Double).default = 1.0
        Sdf.AttributeSpec(geo, "xformOp:scale", Sdf.ValueTypeNames.Double3).default = Gf.Vec3d(0.8, 0.06, 0.06)
        Sdf.AttributeSpec(geo, "xformOpOrder", Sdf.ValueTypeNames.TokenArray).default = ["xformOp:scale"]
        edits.Save()
    # hero_1: the take the tray shows (created when none), reset to START + one mark 600 cm ahead on the ground.
    tp = hero.get("default_take") or call("animlib.create_route_take", stage_path=S, shot=SH, prim_path=HERO, save=True)["take_path"]
    v = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=tp)
    for mk in reversed(v["marks"][1:]):
        call("animlib.remove_route_mark", stage_path=S, shot=SH, take_path=tp, mark_name=mk["name"], save=True)
    x, y = loc[0] + 600.0 * fwd[0], loc[1] + 600.0 * fwd[1]
    call("animlib.add_route_mark", stage_path=S, shot=SH, take_path=tp, location=[x, y, _ground_z(x, y, loc[2])], save=True)
    # rifle_1: a one-mark take held in hero_1's right hand (identity grip: the prop's pivot ON hand_r).
    prop_tp = call("animlib.create_route_take", stage_path=S, shot=SH, prim_path=PROP, save=True)["take_path"]
    held = call("animlib.set_route_hold", stage_path=S, shot=SH, take_path=prop_tp, holder=HERO, joint="hand_r", save=True)
    verdict("rifle_1 held by hero_1", bool(held.get("holds")), json.dumps(held.get("holds"))[:300])
    with open(STATE, "w", encoding="utf-8") as f:
        json.dump({"hero_take": tp, "prop_take": prop_tp}, f, indent=1)
    console("Theatre.Route.Take.Refresh")
    actor = _stage_actor()
    actors = [c.get_owner() for c in (actor.get_generated_component(p) for p in (HERO, PROP)) if c] if actor else []
    unreal.get_editor_subsystem(unreal.EditorActorSubsystem).set_selected_level_actors(actors)
    say("SETUP DONE hero %s prop %s (%d actors selected)" % (tp, prop_tp, len(actors)))


def edit():
    st = json.load(open(STATE, encoding="utf-8"))
    v = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=st["hero_take"])
    last = v["marks"][-1]
    x, y, z = last["location"]
    call("animlib.set_route_mark", stage_path=S, shot=SH, take_path=st["hero_take"], mark_name=last["name"],
         location=[x, y + 150.0, _ground_z(x, y + 150.0, z)], save=True)
    console("Theatre.Route.Take.Refresh")
    say("EDIT DONE moved %s by +150 cm Y" % last["name"])


def _log_lines():
    console("FLUSHLOG")
    path = max(glob.glob(os.path.join(unreal.Paths.project_log_dir(), "*.log")), key=os.path.getmtime)
    with open(path, encoding="utf-8", errors="replace") as fh:
        return fh.read().splitlines()


class _Verify:
    """States + batch lines at once, then the RENDERED prop vs the rendered hand_r at FRAMES (set the actor's time, wait ticks)."""

    def __init__(self):
        self.st = json.load(open(STATE, encoding="utf-8"))
        for key in ("hero_take", "prop_take"):
            v = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=self.st[key])
            verdict("%s FRESH after Record" % key, v["state"] == "FRESH", "%s %s" % (v["state"], v.get("reason") or ""))
        lines = _log_lines()
        verdict("2nd Record pulled rifle_1 in (H5)", any("re-checked rifle_1 (prop, kinematic)" in ln and "it runs" in ln for ln in lines))
        written = [ln for ln in lines if "Route.Batch:" in ln and self.st["prop_take"] in ln and "kinematic) written -" in ln]
        verdict("rifle_1 Written in a batch", len(written) >= 2, "%d Written lines" % len(written))
        actor = _stage_actor()
        self.actor = actor
        self.prop = actor.get_generated_component(PROP) if actor else None
        hero = actor.get_generated_component(HERO) if actor else None
        self.skel = None
        for c in ([hero] + list(hero.get_children_components(True)) if hero else []):
            if isinstance(c, unreal.SkeletalMeshComponent):
                self.skel = c
                break
        self.i, self.wait, self.worst = 0, -1, 0.0
        if not verdict("prop + skeletal mesh components found", bool(self.prop and self.skel)):
            return
        self.handle = unreal.register_slate_post_tick_callback(self.tick)

    def tick(self, _dt):
        try:
            if self.wait < 0:
                self.actor.set_time(float(FRAMES[self.i]))
                self.wait = 15
                return
            self.wait -= 1
            if self.wait > 0:
                return
            p, h = self.prop.get_world_location(), self.skel.get_socket_location("hand_r")
            d = math.dist((p.x, p.y, p.z), (h.x, h.y, h.z))
            self.worst = max(self.worst, d)
            say("frame %d prop %s hand_r %s dist %.3f cm" % (FRAMES[self.i], p, h, d))
            self.i, self.wait = self.i + 1, -1
            if self.i >= len(FRAMES):
                self.finish()
        except Exception as exc:  # noqa: BLE001
            verdict("verify ran", False, repr(exc))
            self.finish()

    def finish(self):
        unreal.unregister_slate_post_tick_callback(self.handle)
        verdict("rifle_1 on hero_1's hand_r at %s (identity grip)" % (FRAMES,), self.worst <= 0.5, "worst %.3f cm" % self.worst)
        say("VERIFY DONE")


_verify = None


def verify():
    global _verify
    _verify = _Verify()
    if getattr(_verify, "handle", None) is None:
        say("VERIFY DONE")
