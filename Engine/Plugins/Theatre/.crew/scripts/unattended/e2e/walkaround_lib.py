# Lead UAT repro (2026-11-03): B one arm's length behind A, walks around A and settles facing A inside ~1.375 s.
# Natural walk is cut ~70% in; authored "arrive faster" at a walk refuses on sim ("A is too close to B"); only a run fits.
# A = paler_1 (wherever it stands at shot start), B = trailer_1, cor sc_02 sh003 (the agent's shot).
# Phases: preview() = solve previews of 4 variants, no writes; bake_setup() = a NEW alternative Route take on trailer_1 with the
# authored-walk variant, then a console Route.Bake of it; report() = the bake's log lines. Every verdict is an "[e2e] WA" line.
import base64, glob, json, math, os, sys

import unreal

PY_API = os.environ.get("THEATRE_PY_API", r"C:\dev\python")
if PY_API not in sys.path:
    sys.path.append(PY_API)
from scripts.theatre_dispatch import theatre_dispatch  # noqa: E402

S = "C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda"
SH = "sh003"
A = "/world/sc_02/chr/paler_1"
B = "/world/sc_02/chr/trailer_1"
STATE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "walkaround_state.json")
BEHIND_CM, SIDE_CM, FRONT_CM = 70.0, 85.0, 100.0


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


def say(msg):
    unreal.log("[e2e] WA " + msg)


def _geometry():
    cast = call("querylib.list_blocking_cast", stage_path=S, shot=SH)
    a = next(c for c in cast["characters"] if c["prim_path"] == A)
    loc, f = a["location"], a["facing"]["forward"]
    n = math.hypot(f[0], f[1]) or 1.0
    f = (f[0] / n, f[1] / n)
    r = (-f[1], f[0])  # UE left-handed: right of forward (x,y) is (-y, x)
    z = loc[2]
    start = [loc[0] - BEHIND_CM * f[0], loc[1] - BEHIND_CM * f[1], z]
    side = [loc[0] + SIDE_CM * r[0], loc[1] + SIDE_CM * r[1], z]
    front = [loc[0] + FRONT_CM * f[0], loc[1] + FRONT_CM * f[1], z]
    face_a = [-f[0], -f[1], 0.0]
    say("A at %s facing %s; B start %s side %s front %s" % ([round(c, 1) for c in loc], [round(c, 3) for c in f],
                                                             [round(c, 1) for c in start], [round(c, 1) for c in side],
                                                             [round(c, 1) for c in front]))
    return start, side, front, face_a


def _marks(variant, start, side, front, face_a):
    turn = [{"kind": "turn", "face_direction": face_a}]
    m = [{"name": "m001", "location": start}, {"name": "m002", "location": side}, {"name": "m003", "location": front, "beats": turn}]
    if variant == "authored_walk":
        m[1].update(travel_seconds=0.5, gait="walk")
        m[2].update(travel_seconds=0.55, gait="walk")
    elif variant == "authored_auto":
        m[1].update(travel_seconds=0.5)
        m[2].update(travel_seconds=0.55)
    elif variant == "run":
        m[1].update(gait="run")
        m[2].update(gait="run")
    return m


VARIANTS = ("natural", "authored_walk", "authored_auto", "run")


def preview():
    start, side, front, face_a = _geometry()
    for v in VARIANTS:
        try:
            r = call("querylib.preview_route_solve", stage_path=S, shot=SH, prim_path=B, marks=_marks(v, start, side, front, face_a))
        except Exception as exc:  # noqa: BLE001
            say("%s preview RAISED %r" % (v, exc))
            continue
        say("%s ok=%s failed_stage=%s message=%s total=%s invalid=%s" % (v, r.get("ok"), r.get("failed_stage"), r.get("message"),
                                                                       r.get("predicted_total_seconds"), r.get("invalid_reason")))
        for leg in r.get("legs") or []:
            say("  %s leg %s->%s gait=%s cruise=%s len=%s travel=%s src=%s band=%s infeasible=%s warn=%s" % (
                v, leg.get("from_mark"), leg.get("to_mark"), leg.get("gait"), leg.get("cruise_cm_s"), leg.get("rounded_length_cm"),
                leg.get("travel_seconds"), leg.get("travel_source"), leg.get("outside_gait_band"), leg.get("infeasible"),
                leg.get("warnings")))
        for mk in r.get("marks") or []:
            say("  %s mark %s arrive=%s leave=%s turn=%s/%ss" % (v, mk.get("name"), mk.get("predicted_arrive_seconds"),
                                                                mk.get("predicted_leave_seconds"), mk.get("turn_degrees"),
                                                                mk.get("turn_duration_seconds")))
        for w in (r.get("warnings") or []) + (r.get("corner_log") or [])[:6]:
            say("  %s note %s" % (v, w))
    say("PREVIEW DONE")


def bake_setup():
    start, side, front, face_a = _geometry()
    tp = call("animlib.create_route_take", stage_path=S, shot=SH, prim_path=B, start_location=start, display_name="walkaround_repro",
              save=True)["take_path"]
    marks = _marks("authored_walk", start, side, front, face_a)
    for mk in marks[1:]:
        name = call("animlib.add_route_mark", stage_path=S, shot=SH, take_path=tp, location=mk["location"], save=True)["mark_name"]
        call("animlib.set_route_mark", stage_path=S, shot=SH, take_path=tp, mark_name=name, travel_seconds=mk["travel_seconds"],
             gait=mk["gait"], save=True)
        for bt in mk.get("beats", []):
            call("animlib.add_route_beat", stage_path=S, shot=SH, take_path=tp, mark_name=name, kind="turn",
                 face_direction=bt["face_direction"], save=True)
    v = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=tp)
    say("take %s state %s reason %s bakeable %s" % (tp, v.get("state"), v.get("reason"), v.get("bakeable")))
    with open(STATE, "w", encoding="utf-8") as f:
        json.dump({"take": tp}, f)
    unreal.SystemLibrary.execute_console_command(None, "Theatre.Route.Take.Refresh")
    unreal.SystemLibrary.execute_console_command(None, "Theatre.Route.Bake %s" % tp)
    say("BAKE STARTED %s" % tp)


def report():
    unreal.SystemLibrary.execute_console_command(None, "FLUSHLOG")
    path = max(glob.glob(os.path.join(unreal.Paths.project_log_dir(), "*.log")), key=os.path.getmtime)
    tp = json.load(open(STATE, encoding="utf-8"))["take"]
    with open(path, encoding="utf-8", errors="replace") as fh:
        lines = fh.read().splitlines()
    i0 = max((i for i, ln in enumerate(lines) if "BAKE STARTED" in ln), default=0)
    for ln in lines[i0:]:
        low = ln.lower()
        if ("route.bake" in low or "too close" in low or "refus" in low or "error" in low or "clearance" in low or "infeasib" in low
                or "nav" in low and ("fail" in low or "warn" in low)) and "[e2e]" not in ln:
            say("LOG " + ln[ln.find("]", 30) + 1:][:400])
    v = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=tp)
    say("after bake: state %s reason %s" % (v.get("state"), v.get("reason")))
    say("REPORT DONE")
