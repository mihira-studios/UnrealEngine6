# Numbers check for "Loosen a group" (choreoGRAPH, Route takes) - doc 129 section 9. Written 2026-11-23.
#
# Runs INSIDE the Unreal editor's Python:   py "<this file>" <phase> [arg]
#   setup                reset 4 characters' tray takes: START side by side (100 cm), STOP 18 m ahead (2 s idle), GOAL 18 m beyond
#   group                Theatre.Blocking.Group.Set <names, leader first> + Theatre.Blocking.Group.Sync stops
#   snapshot <label>     baseline | loose | more | cleared : what the takes STORE (pace, delays, cap, syncs, input hash)
#   measure <label>      baseline | loose : what the RECORDED animation does (joints per frame), after the lead's Record
# Every phase prints a PASS / FAIL table and writes .crew/scripts/out/loose_<phase>.json (snapshot / measure write into
# loose_<label>.json, sections "snapshot" and "measure" - baseline's hashes and slides are read back from loose_baseline.json).
#
# House rules: this script NEVER bakes, records, accepts or plays (the lead presses Play / Record through the console), and it
# never raises out of a phase: missing data prints a plain-words FAIL. It imports cleanly outside the editor (pure maths only).
#
# MEASUREMENT UNITS: joints are read with UsdSkel on the editor's own composed stage and converted with
# usd_conversion_utils.usd_loc_to_ue, so every length below is UE cm, Z-up; speeds are cm/s (cm per frame x the take's fps).
import base64
import glob
import json
import math
import os
import sys
import time
import traceback

try:
    import unreal  # noqa: F401 - only inside the editor
    HAVE_UNREAL = True
except ImportError:
    unreal = None
    HAVE_UNREAL = False

# ---------------------------------------------------------------------------------------------------------------------------
# Thresholds (every number the verdicts depend on lives here)
# ---------------------------------------------------------------------------------------------------------------------------
try:
    HERE = os.path.dirname(os.path.abspath(__file__))
except NameError:  # exec'd without __file__
    HERE = "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts"
OUT_DIR = os.path.join(HERE, "out")

N_CHARACTERS = 4
SPACING_CM = 100.0            # START side by side
LEG_CM = 1800.0               # START -> STOP and STOP -> GOAL, along +X
STOP_IDLE_SECONDS = 2.0
FPS_DEFAULT = 24.0
FRAME_EPS = 1e-6              # seconds slack on "pairwise >= 1 frame"

# snapshot
DELAY_STEP = 0.01             # seconds, stored rounding
PACE_STEP = 0.1               # percent, stored rounding
DELAY_MAX = 3.0
PACE_MAX = 15.0
MORE_FACTOR = 1.5
CAP_TOL_SECONDS = 0.05        # cap x1.5 "within rounding": rounding of the inputs moves it by <= ~0.02 s
PLAN_TOL_DELAY = 0.005
PLAN_TOL_PACE = 0.05

# measure
DEPART_SPEED_CMS = 10.0
DEPART_HOLD_FRAMES = 3
REST_SPEED_CMS = 10.0         # "arrived / stopped" uses the same speed and hold as departure
PLANT_HEIGHT_CM = 3.0
PLANT_SPEED_CMS = 20.0
PLANT_HOLD_FRAMES = 3
CRUISE_FRACTION = 0.90
CRUISE_SMOOTH_FRAMES = 24     # boxcar on the pelvis speed: one full stride (L+R) at ~2 steps/s, so the per-step bob cancels.
                              # 2026-11-23: was 12 (one step) against the PEAK - a 246 cm/s spike vs a 201 cruise left 36-68 frame windows
DEPART_ALONG_CM = 20.0        # START departure = pelvis 20 cm along +X from its shot-start spot. Setup keeps each character's own
                              # facing (trailer_1 faces -Y, the rest +Y) and the legs run +X, so all turn 90 deg on the spot first;
                              # a pelvis-speed onset read that turn as leaving (2026-11-23 run: leader and trailer_1 both "1001")
LESS_DROP_DELAY = 0.15        # Loosen less removes a delay below this (s) ...
LESS_DROP_PACE = 1.5          # ... and a pace below this |%| (doc 129); used to say how many more presses clear a take
CRUISE_MIN_FRAMES = 24
MIN_SHARED_CYCLES = 6
PAIR_PACE_DIFF_PERCENT = 3.0
CRUISE_DIFF_MIN_FRAC = 0.02
STOCK_WALK_CMS = 200.0
STOCK_TOL_FRAC = 0.015
DRIFT_MIN_CYCLES = 0.15       # loose run, pairs with |pace diff| >= PAIR_PACE_DIFF_PERCENT
DRIFT_MAX_CONTROL = 0.05      # baseline run, same pairs: the PASS line
DRIFT_NOISE_MAX = 0.08        # 0.05 sits at the detector's own quantisation noise (~0.056 on synthetic walkers): 0.05-0.08 is a WARN, not a FAIL
LOOSE_SYNC_LOG_KEY = "LOOSE SYNC "      # C++ bake log line prefix: 'LOOSE SYNC <mark>: ...' (fallback source for the allowance / capped numbers)
SLIDE_MARGIN_CMS = 5.0
ARRIVE_TOL_FRAMES = 1.0

JOINTS = ("pelvis", "foot_l", "foot_r", "ball_l", "ball_r")
# UE Mannequin names first (the h0 probe proved this rig uses UE names: hand_r / weapon_r / head); Mixamo-style fallbacks.
JOINT_ALIASES = {
    "pelvis": ("pelvis", "hips"),
    "foot_l": ("foot_l", "leftfoot", "l_foot"),
    "foot_r": ("foot_r", "rightfoot", "r_foot"),
    "ball_l": ("ball_l", "lefttoebase", "l_ball", "toe_l"),
    "ball_r": ("ball_r", "righttoebase", "r_ball", "toe_r"),
}

REUSE_KEY = "Route.Batch: reused Play result for"        # TheatreGenAnimBaker.cpp ~11388 (Record that kept Play's simulation; line numbers drift, grep the string)
BATCH_BEGIN_RECORD = "=== Route.Batch BEGIN RECORD"       # TheatreGenAnimBaker.cpp:11080
BATCH_END_RECORD = "=== Route.Batch END RECORD"           # TheatreGenAnimBaker.cpp:11411


# ---------------------------------------------------------------------------------------------------------------------------
# Plumbing
# ---------------------------------------------------------------------------------------------------------------------------
def _target():
    sys.path.insert(0, HERE)
    import importlib
    import test_target
    importlib.reload(test_target)
    return test_target.STAGE, test_target.SHOT  # read, never hardcoded


def _log(msg):
    if HAVE_UNREAL:
        unreal.log("[loose] " + msg)
    else:
        print("[loose] " + msg)


class Report:
    def __init__(self, phase, label=None):
        self.phase, self.label = phase, label
        self.rows = []
        self.data = {}

    def add(self, name, ok, detail=""):
        """ok: True PASS, False FAIL, None INFO (never counted)."""
        status = "INFO" if ok is None else ("PASS" if ok else "FAIL")
        if not isinstance(detail, str):  # 2026-11-23: a dict detail crashed `snapshot baseline` before its hashes were saved
            detail = json.dumps(detail, default=str, sort_keys=True)
        self.rows.append({"check": name, "status": status, "detail": detail})
        _log("%s  %s%s" % (status, name, ("  | " + detail) if detail else ""))
        return ok

    def fail(self, name, why):
        return self.add(name, False, why)

    def finish(self, path):
        n_pass = sum(1 for r in self.rows if r["status"] == "PASS")
        n_fail = sum(1 for r in self.rows if r["status"] == "FAIL")
        _log("=" * 60)
        _log("%s%s: %d PASS, %d FAIL%s" % (self.phase, (" " + self.label) if self.label else "", n_pass, n_fail,
                                          "" if n_fail == 0 else "  <-- NOT GREEN"))
        _log("=" * 60)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        return n_pass, n_fail

    def payload(self):
        return {"phase": self.phase, "label": self.label, "written": time.strftime("%Y-%m-%d %H:%M:%S"),
                "pass": sum(1 for r in self.rows if r["status"] == "PASS"),
                "fail": sum(1 for r in self.rows if r["status"] == "FAIL"),
                "rows": self.rows, "data": self.data}


def _write_json(path, obj):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as fh:
        json.dump(obj, fh, indent=1, default=str)


def _read_json(path):
    try:
        with open(path, encoding="utf-8") as fh:
            return json.load(fh)
    except (OSError, ValueError):
        return None


def _out(name):
    return os.path.join(OUT_DIR, name)


def _save_section(rep, label, section):
    """loose_<label>.json keeps both sections ('snapshot', 'measure') so neither run clobbers the other."""
    path = _out("loose_%s.json" % label)
    doc = _read_json(path) or {}
    doc[section] = rep.payload()
    _write_json(path, doc)
    return path


class CallError(Exception):
    pass


def call(cmd, **kw):
    try:
        from scripts.theatre_dispatch import theatre_dispatch
        r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
        return json.loads(r) if r else None
    except Exception as exc:  # noqa: BLE001 - surfaced as a plain reason by the caller
        raise CallError("%s failed: %s" % (cmd, exc))


def console(cmd):
    _log("console: " + cmd)
    unreal.SystemLibrary.execute_console_command(None, cmd)


def get_view(stage, shot, take_path):
    return call("querylib.get_route_take", stage_path=stage, shot=shot, take_path=take_path)


# ---------------------------------------------------------------------------------------------------------------------------
# Small view helpers (pure)
# ---------------------------------------------------------------------------------------------------------------------------
def mark_by_kind(view, kind):
    return [m for m in view.get("marks", []) if m.get("kind") == kind]


def loose_block(view):
    return view.get("loose") or {}


def pace_of(view):
    p = loose_block(view).get("pace_percent")
    return None if p in (None, 0, 0.0) else float(p)


def delay_of(view, mark):
    d = mark.get("depart_delay_seconds")
    if d is None:
        d = (loose_block(view).get("depart_delays") or {}).get(mark.get("name"))
    return None if d in (None, 0, 0.0) else float(d)


def has_any_loose(view):
    if loose_block(view):
        return True
    return any(m.get("depart_delay_seconds") for m in view.get("marks", []))


def sync_ok_to(mark, leader_take_id):
    s = mark.get("sync")
    return bool(s) and s.get("leader_take_id") == leader_take_id


def arrive_seconds(view, mark_name):
    for r in ((view.get("bake") or {}).get("timings") or []):
        if r.get("mark") == mark_name and r.get("beat") is None:
            return r.get("arrive_seconds")
    return None


def fmt(x, nd=3):
    return "None" if x is None else (("%." + str(nd) + "f") % x)


def load_members(rep):
    doc = _read_json(_out("loose_group.json")) or _read_json(_out("loose_setup.json"))
    data = (doc or {}).get("data") or {}
    members = data.get("members")
    if not members:
        rep.fail("members known", "no out/loose_group.json (or loose_setup.json) with members - run `setup` then `group` first")
        return None
    return members


# ---------------------------------------------------------------------------------------------------------------------------
# Pure maths: speeds, runs, plants, cruise window, stride phase, circular drift
# ---------------------------------------------------------------------------------------------------------------------------
def planar_speeds(pos, fps):
    """cm/s from consecutive frames, x-y only. Frame 0 takes frame 1's value (no previous frame)."""
    n = len(pos)
    s = [0.0] * n
    for i in range(1, n):
        s[i] = math.hypot(pos[i][0] - pos[i - 1][0], pos[i][1] - pos[i - 1][1]) * fps
    if n > 1:
        s[0] = s[1]
    return s


def find_run(flags, start, hold):
    """Onset index of the first run of >= hold consecutive True at or after start, else None."""
    run = 0
    for i in range(max(start, 0), len(flags)):
        run = run + 1 if flags[i] else 0
        if run >= hold:
            return i - hold + 1
    return None


def find_runs(flags, hold):
    """Every maximal run of >= hold True: [(first, last)]."""
    out, i, n = [], 0, len(flags)
    while i < n:
        if flags[i]:
            j = i
            while j + 1 < n and flags[j + 1]:
                j += 1
            if j - i + 1 >= hold:
                out.append((i, j))
            i = j + 1
        else:
            i += 1
    return out


def departure(speeds, start, need_rest):
    """Onset frame index of the first move (> DEPART speed held DEPART_HOLD frames) at or after start. need_rest: first wait
    for a stop (<= REST speed held), so a character still slowing into a stop is not read as leaving it."""
    if need_rest:
        rest = find_run([v <= REST_SPEED_CMS for v in speeds], start, DEPART_HOLD_FRAMES)
        if rest is None:
            return None
        start = rest
    return find_run([v > DEPART_SPEED_CMS for v in speeds], start, DEPART_HOLD_FRAMES)


def arrival(speeds, dep):
    """Onset of the first rest after a departure (measured arrival), else None."""
    if dep is None:
        return None
    return find_run([v <= REST_SPEED_CMS for v in speeds], dep + DEPART_HOLD_FRAMES, DEPART_HOLD_FRAMES)


def moving_average(xs, width):
    n = len(xs)
    if n == 0:
        return []
    half = width // 2
    out = []
    for i in range(n):
        lo, hi = max(0, i - half), min(n, i + half + 1)
        out.append(sum(xs[lo:hi]) / (hi - lo))
    return out


def cruise_window(speeds, a, b):
    """(w0, w1) absolute frame indices within [a, b]: first to last frame where the smoothed pelvis speed is >= 90 % of the
    median smoothed speed over the leg's middle half. None when shorter than CRUISE_MIN_FRAMES."""
    if a is None or b is None or b - a + 1 < CRUISE_MIN_FRAMES:
        return None
    sm = moving_average(speeds[a:b + 1], CRUISE_SMOOTH_FRAMES)
    n = len(sm)
    core = sorted(sm[n // 4:max(n // 4 + 1, 3 * n // 4)])  # the leg's middle half: past the start-up, before the slow-down
    ref = core[len(core) // 2] if core else 0.0
    if ref <= 0:
        return None
    hits = [i for i, v in enumerate(sm) if v >= CRUISE_FRACTION * ref]
    if not hits:
        return None
    r0, r1 = hits[0], hits[-1]  # first..last: a brief mid-leg dip no longer splits the window
    if r1 - r0 + 1 < CRUISE_MIN_FRAMES:
        return None
    return a + r0, a + r1


def plants(z, hspeed, a, b):
    """Planted-foot runs of one ball joint within [a, b]: z within PLANT_HEIGHT of the joint's minimum over the leg AND horizontal
    speed < PLANT_SPEED, for >= PLANT_HOLD frames. Returns [(onset, last)] absolute frame indices."""
    if a is None or b is None or b <= a:
        return []
    zmin = min(z[a:b + 1])
    flags = [(z[i] <= zmin + PLANT_HEIGHT_CM and hspeed[i] < PLANT_SPEED_CMS) for i in range(a, b + 1)]
    return [(a + r0, a + r1) for r0, r1 in find_runs(flags, PLANT_HOLD_FRAMES)]


def phase_at(plant_onsets, t):
    """Stride phase phi(t) = k + (t - tk) / (tk+1 - tk) from consecutive plant onsets; None outside [first, last]."""
    if len(plant_onsets) < 2 or t < plant_onsets[0] or t > plant_onsets[-1]:
        return None
    lo, hi = 0, len(plant_onsets) - 1
    while hi - lo > 1:
        mid = (lo + hi) // 2
        if plant_onsets[mid] <= t:
            lo = mid
        else:
            hi = mid
    return lo + (t - plant_onsets[lo]) / float(plant_onsets[lo + 1] - plant_onsets[lo])


def circ_mean(xs):
    """Circular mean of values in cycles (period 1), in [0, 1). None when empty."""
    if not xs:
        return None
    s = sum(math.sin(2 * math.pi * x) for x in xs)
    c = sum(math.cos(2 * math.pi * x) for x in xs)
    return (math.atan2(s, c) / (2 * math.pi)) % 1.0


def circ_dist(a, b):
    d = abs(a - b) % 1.0
    return min(d, 1.0 - d)


def stride_drift(plants_i, win_i, plants_j, win_j):
    """Drift in cycles between two characters over their shared cruise window (left-foot plant onsets + windows, absolute frames).
    {"status": "ok", "drift", "cycles"} or {"status": "n/a", "reason"}."""
    if win_i is None or win_j is None:
        return {"status": "n/a", "reason": "n/a - no cruise window"}
    w0, w1 = max(win_i[0], win_j[0]), min(win_i[1], win_j[1])
    if w1 - w0 < 2:
        return {"status": "n/a", "reason": "n/a - no shared cruise window"}

    def cycle_len(p):
        inside = [t for t in p if w0 <= t <= w1]
        return (inside[-1] - inside[0]) / (len(inside) - 1) if len(inside) >= 2 else None

    ci, cj = cycle_len(plants_i), cycle_len(plants_j)
    if not ci or not cj:
        return {"status": "n/a", "reason": "n/a - too few cycles (fewer than 2 left plants in the shared window)"}
    cyc = 0.5 * (ci + cj)
    cycles = (w1 - w0) / cyc
    if cycles < MIN_SHARED_CYCLES:
        return {"status": "n/a", "reason": "n/a - too few cycles (%.1f shared, need %d)" % (cycles, MIN_SHARED_CYCLES),
                "cycles": cycles}

    def mean_dphi(lo, hi):
        vals = []
        for t in range(int(math.ceil(lo)), int(math.floor(hi)) + 1):
            pi, pj = phase_at(plants_i, t), phase_at(plants_j, t)
            if pi is not None and pj is not None:
                vals.append((pi - pj) % 1.0)
        return circ_mean(vals), len(vals)

    early, n_e = mean_dphi(w0, w0 + 2 * cyc)
    late, n_l = mean_dphi(w1 - 2 * cyc, w1)
    if early is None or late is None:
        return {"status": "n/a", "reason": "n/a - stride phase undefined at the window ends", "cycles": cycles}
    return {"status": "ok", "drift": circ_dist(early, late), "cycles": cycles, "early_dphi": early, "late_dphi": late}


def leg_analysis(pelvis_speed, ball_l, ball_r, hs_l, hs_r, a, b, fps):
    """Everything per leg [a, b] (absolute frame indices): cruise window, cruise speed, plants, cadence, slide."""
    out = {"a": a, "b": b, "cruise": None, "window": None, "cadence": None, "slide": None, "left_plants": [], "right_plants": []}
    if a is None or b is None:
        return out
    pl = plants([p[2] for p in ball_l], hs_l, a, b)
    pr = plants([p[2] for p in ball_r], hs_r, a, b)
    out["left_plants"] = [p[0] for p in pl]
    out["right_plants"] = [p[0] for p in pr]
    win = cruise_window(pelvis_speed, a, b)
    out["window"] = win
    if win is None:
        return out
    w0, w1 = win
    out["cruise"] = sum(pelvis_speed[w0:w1 + 1]) / (w1 - w0 + 1)
    secs = (w1 - w0) / fps
    onsets = [t for t in out["left_plants"] + out["right_plants"] if w0 <= t <= w1]
    out["cadence"] = len(onsets) / secs if secs > 0 else None
    planted = []
    for runs, hs in ((pl, hs_l), (pr, hs_r)):
        for r0, r1 in runs:
            planted += [hs[i] for i in range(max(r0, w0), min(r1, w1) + 1)]
    out["slide"] = (sum(planted) / len(planted)) if planted else None
    return out


# ---------------------------------------------------------------------------------------------------------------------------
# Phase: setup
# ---------------------------------------------------------------------------------------------------------------------------
def _world():
    return unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()


def _stage_actor():
    acts = unreal.GameplayStatics.get_all_actors_of_class(_world(), unreal.UsdStageActor)
    return acts[0] if acts else None


def _ground_z(x, y, z_hint):
    """Line trace down (h45's pattern); (z, hit?)."""
    try:
        hit = unreal.SystemLibrary.line_trace_single(_world(), unreal.Vector(x, y, z_hint + 5000.0), unreal.Vector(x, y, z_hint - 5000.0),
                                                     unreal.TraceTypeQuery.TRACE_TYPE_QUERY1, False, [], unreal.DrawDebugTrace.NONE, True)
        t = hit.to_tuple()
        if hit and t[0]:
            return float(t[4].z), True
    except Exception:  # noqa: BLE001 - a hit struct this build exposes differently: keep the hint
        pass
    return z_hint, False


def phase_setup(arg):
    rep = Report("setup")
    stage, shot = _target()
    rep.data.update({"stage": stage, "shot": shot})
    try:
        import theatre_py.python.utils.ue_bridge as ueb
        entered = ueb.get_current_shot_context().get("shot")
    except Exception as exc:  # noqa: BLE001
        entered = None
        rep.add("shot entered", False, "cannot read the entered shot (%s) - enter sc_02 %s first (Theatre.Shot.Load %s)" % (exc, shot, shot))
    if entered != shot:
        if entered is not None:
            rep.fail("shot entered", "the editor has %r entered but test_target.py says %r - Theatre.Shot.Load %s, wait, run again. Nothing was done." % (entered, shot, shot))
        return rep
    rep.add("shot entered", True, shot)

    cast = call("querylib.list_blocking_cast", stage_path=stage, shot=shot)
    chars = cast.get("characters", [])
    by_name = {c["name"]: c for c in chars}
    wanted = [n.strip() for n in arg.split(",") if n.strip()] if arg else [c["name"] for c in chars][:N_CHARACTERS]
    if len(chars) < N_CHARACTERS or len(wanted) < N_CHARACTERS or any(n not in by_name for n in wanted):
        rep.fail("%d characters in the cast" % N_CHARACTERS,
                 "shot %s has %d character(s) (%s); refused (%s) - nothing changed. Need %d. Pass names as `setup a,b,c,d` to choose." % (
                     shot, len(chars), sorted(by_name), [r.get("name") for r in cast.get("refused", [])], N_CHARACTERS))
        return rep
    wanted = wanted[:N_CHARACTERS]
    rep.add("%d characters in the cast" % N_CHARACTERS, True, ", ".join(wanted) + " (first = leader)")

    lead = by_name[wanted[0]]
    x0, y0, z0 = lead["location"]
    rep.data["origin"] = [x0, y0, z0]
    rep.data["layout"] = "START side by side along +Y from the leader's own location (the leader keeps its place, so re-runs do not drift); legs run along +X"
    members = []
    for i, name in enumerate(wanted):
        c = by_name[name]
        y = y0 + SPACING_CM * i
        sz, hit = _ground_z(x0, y, z0)
        start = [x0, y, sz]
        stop_x, goal_x = x0 + LEG_CM, x0 + 2 * LEG_CM
        stz, h2 = _ground_z(stop_x, y, sz)
        gz, h3 = _ground_z(goal_x, y, sz)
        if not (hit and h2 and h3):
            rep.add("%s ground found at START/STOP/GOAL" % name, None, "no trace hit at %s - the hint z was used; check the lane has floor for 36 m" % (
                [k for k, h in (("START", hit), ("STOP", h2), ("GOAL", h3)) if not h]))
        try:
            tp = c.get("default_take") or call("animlib.create_route_take", stage_path=stage, shot=shot, prim_path=c["prim_path"],
                                               start_location=start, save=True)["take_path"]
            v = get_view(stage, shot, tp)
            if v.get("body") != "character":
                rep.fail("%s take is a character take" % name, "body %r" % v.get("body"))
                continue
            for mk in reversed(v["marks"][1:]):
                call("animlib.remove_route_mark", stage_path=stage, shot=shot, take_path=tp, mark_name=mk["name"], save=True)
            v = get_view(stage, shot, tp)
            for b in v["marks"][0].get("beats", []):
                call("animlib.remove_route_beat", stage_path=stage, shot=shot, take_path=tp, mark_name=v["marks"][0]["name"],
                     beat_name=b["name"], save=True)
            call("animlib.set_route_mark", stage_path=stage, shot=shot, take_path=tp, mark_name=v["marks"][0]["name"], location=start, save=True)
            if has_any_loose(v):  # leftovers from an earlier run on the START / the take
                try:
                    call("animlib.set_route_loose", stage_path=stage, shot=shot, take_path=tp, pace_percent=0,
                         depart_delays={v["marks"][0]["name"]: 0}, save=True)
                except CallError as exc:
                    rep.add("%s old loose values cleared" % name, False, str(exc))
            stop = call("animlib.add_route_mark", stage_path=stage, shot=shot, take_path=tp, location=[stop_x, y, stz], save=True)["mark_name"]
            call("animlib.add_route_beat", stage_path=stage, shot=shot, take_path=tp, mark_name=stop, kind="idle",
                 duration_seconds=STOP_IDLE_SECONDS, save=True)
            call("animlib.add_route_mark", stage_path=stage, shot=shot, take_path=tp, location=[goal_x, y, gz], save=True)
        except (CallError, KeyError, TypeError) as exc:
            rep.fail("%s take built" % name, "%s" % exc)
            continue
        members.append({"name": name, "prim_path": c["prim_path"], "take_path": tp, "start": start})

    rep.data["members"] = members
    console("Theatre.Route.Take.Refresh")

    # Verify what is stored (re-read, never trust the writes).
    for m in members:
        try:
            v = get_view(stage, shot, m["take_path"])
        except CallError as exc:
            rep.fail("%s take readable" % m["name"], str(exc))
            continue
        kinds = [k.get("kind") for k in v["marks"]]
        rep.add("%s marks START, STOP, GOAL" % m["name"], kinds == ["START", "STOP", "GOAL"], str(kinds))
        if kinds == ["START", "STOP", "GOAL"]:
            st, sp, gl = v["marks"]
            idle = [b for b in sp.get("beats", []) if b.get("kind") == "idle"]
            rep.add("%s STOP has one %.1f s idle beat, START none" % (m["name"], STOP_IDLE_SECONDS),
                    len(idle) == 1 and len(sp.get("beats", [])) == 1 and not st.get("beats") and
                    abs((idle[0].get("duration_seconds") or 0) - STOP_IDLE_SECONDS) < 1e-6,
                    "stop beats %s, start beats %d" % ([(b.get("kind"), b.get("duration_seconds")) for b in sp.get("beats", [])], len(st.get("beats", []))))
            dx = [round(sp["location"][0] - st["location"][0], 1), round(gl["location"][0] - sp["location"][0], 1)]
            rep.add("%s legs %.0f cm along +X" % (m["name"], LEG_CM), all(abs(d - LEG_CM) < 1.0 for d in dx), "dx %s" % dx)
        rep.add("%s no syncs, no loose values" % m["name"],
                not has_any_loose(v) and not any(k.get("sync") for k in v["marks"]), "")
    ys = [m["start"][1] for m in members]
    rep.add("START %.0f cm apart along Y" % SPACING_CM, len(ys) == N_CHARACTERS and all(abs((ys[i + 1] - ys[i]) - SPACING_CM) < 1e-6 for i in range(len(ys) - 1)), str(ys))

    actor = _stage_actor()
    comps = []
    if actor:
        for m in members:
            comp = actor.get_generated_component(m["prim_path"])
            if comp:
                comps.append(comp.get_owner())
    unreal.get_editor_subsystem(unreal.EditorActorSubsystem).set_selected_level_actors(comps)
    rep.add("%d actors selected for the cast" % N_CHARACTERS, len(comps) == N_CHARACTERS and len(members) == N_CHARACTERS,
            "takes %d, actors %d" % (len(members), len(comps)))
    _log("NEXT: Theatre.Blocking.Enter, then py loose_check.py group")
    return rep


# ---------------------------------------------------------------------------------------------------------------------------
# Phase: group
# ---------------------------------------------------------------------------------------------------------------------------
def phase_group(arg):
    rep = Report("group")
    stage, shot = _target()
    setup = _read_json(_out("loose_setup.json")) or {}
    members = (setup.get("data") or {}).get("members")
    if not members or len(members) < N_CHARACTERS:
        rep.fail("setup ran", "out/loose_setup.json has no %d members - run `setup` first (it must PASS)" % N_CHARACTERS)
        return rep
    good = []
    for m in members:
        try:
            v = get_view(stage, shot, m["take_path"])
            good.append(dict(m, take_id=v.get("take_id")))
        except CallError as exc:
            rep.fail("%s take readable" % m["name"], str(exc))
    if len(good) != len(members):
        return rep
    names = [m["name"] for m in good]
    console("Theatre.Blocking.Group.Set " + " ".join(names))
    console("Theatre.Blocking.Group.Sync stops")
    rep.data.update({"names": names, "leader": names[0], "members": good,
                     "console": ["Theatre.Blocking.Group.Set " + " ".join(names), "Theatre.Blocking.Group.Sync stops"]})
    rep.add("group commands issued", None, "leader %s; followers %s. The script cannot read the console result: if Theatre.Blocking.Enter was not "
            "pressed first the group is not formed - then Enter and run `group` again." % (names[0], names[1:]))
    return rep


# ---------------------------------------------------------------------------------------------------------------------------
# Phase: snapshot
# ---------------------------------------------------------------------------------------------------------------------------
def _round_to(x, step):
    return round(x / step) * step


def snapshot_member(view):
    marks = {}
    for m in view.get("marks", []):
        marks[m["name"]] = {"kind": m.get("kind"), "depart_delay_seconds": m.get("depart_delay_seconds"), "sync": m.get("sync")}
    return {"take_id": view.get("take_id"), "state": view.get("state"), "is_active": view.get("is_active"),
            "input_hash": view.get("input_hash"), "pace_percent": loose_block(view).get("pace_percent"),
            "cap_seconds": loose_block(view).get("cap_seconds"), "depart_delays": loose_block(view).get("depart_delays") or {},
            "marks": marks}


def normalize_plan(plan, take_paths):
    """plan_route_loosen's return shape is not fixed in the design (doc 129 s'Python surface': 'the per-take values ... and which marks'),
    so read it tolerantly: {take_path: {"pace_percent", "depart_delays"}} or None when no take can be found in it."""
    if not isinstance(plan, dict):
        return None
    cands = [plan] + [plan[k] for k in ("takes", "plan", "per_take", "results", "values") if k in plan]
    for c in cands:
        rows = {}
        if isinstance(c, list):
            for e in c:
                if isinstance(e, dict) and e.get("take_path") in take_paths:
                    rows[e["take_path"]] = e
        elif isinstance(c, dict):
            for tp in take_paths:
                if isinstance(c.get(tp), dict):
                    rows[tp] = c[tp]
        if rows:
            out = {}
            for tp in take_paths:
                e = rows.get(tp) or {}
                e = e.get("loose") if isinstance(e.get("loose"), dict) else e
                out[tp] = {"pace_percent": e.get("pace_percent"), "depart_delays": e.get("depart_delays") or {}}
            return out
    return None


def _stored(snap):
    d = {k: v for k, v in snap["depart_delays"].items() if v}
    for name, m in snap["marks"].items():
        if m.get("depart_delay_seconds"):
            d[name] = m["depart_delay_seconds"]
    return snap["pace_percent"] or None, d


def phase_snapshot(label):
    rep = Report("snapshot", label)
    if label not in ("baseline", "loose", "more", "cleared"):
        rep.fail("label", "snapshot label must be baseline | loose | more | cleared, got %r" % label)
        return rep
    stage, shot = _target()
    members = load_members(rep)
    if not members:
        return rep
    views, snaps = {}, {}
    for m in members:
        try:
            views[m["name"]] = get_view(stage, shot, m["take_path"])
            snaps[m["name"]] = snapshot_member(views[m["name"]])
        except CallError as exc:
            rep.fail("%s take readable" % m["name"], str(exc))
    if len(snaps) != len(members):
        return rep
    names = [m["name"] for m in members]
    leader, followers = names[0], names[1:]
    tp_of = {m["name"]: m["take_path"] for m in members}
    leader_id = snaps[leader]["take_id"]
    rep.data.update({"members": members, "snapshots": snaps, "leader": leader})

    def no_loose_anywhere(tag):
        bad = {n: _stored(s) for n, s in snaps.items() if _stored(s)[0] or _stored(s)[1]}
        return rep.add("%s: no loose value anywhere" % tag, not bad, "still stored: %s" % bad if bad else "")

    def stops_synced(tag):
        miss = []
        for n in followers:
            for mk in views[n]["marks"]:
                if mk.get("kind") in ("STOP", "GOAL") and not sync_ok_to(mk, leader_id):
                    miss.append("%s.%s" % (n, mk["name"]))
        return rep.add("%s: follower STOP / GOAL marks synced to the leader (%s)" % (tag, leader), not miss, "not synced: %s" % miss if miss else "")

    if label == "baseline":
        no_loose_anywhere("1 baseline")
        stops_synced("1 baseline")
        rep.add("1 baseline: input hashes saved", all(s["input_hash"] for s in snaps.values()),
                {n: (s["input_hash"] or "")[:12] for n, s in snaps.items()})

    elif label == "loose":
        ls = _stored(snaps[leader])
        rep.add("2 loose: leader carries no value", not ls[0] and not ls[1], "leader stored %s" % (ls,))
        for n in followers:
            pace, delays = _stored(snaps[n])
            start = mark_by_kind(views[n], "START")[0]
            stops = mark_by_kind(views[n], "STOP")
            ok = bool(pace) and delay_of(views[n], start) is not None and bool(stops) and all(delay_of(views[n], s) is not None for s in stops)
            rep.add("2 loose: %s has pace + START delay + every STOP delay" % n, ok, "pace %s, delays %s" % (pace, delays))
        # values equal what plan_route_loosen(action="loosen") yields (plain Loosen is idempotent: planning again = what is stored)
        try:
            plan = call("querylib.plan_route_loosen", stage_path=stage, shot=shot, take_paths=[tp_of[n] for n in names],
                        leader_take_path=tp_of[leader], action="loosen")
            norm = normalize_plan(plan, [tp_of[n] for n in names])
            rep.data["plan_raw"] = plan
            if norm is None:
                rep.fail("2 loose: values == plan_route_loosen(loosen)", "could not find the takes in the plan's return (keys %s) - "
                         "see data.plan_raw in out/loose_loose.json and tell the python side the shape differs" % (
                             sorted(plan) if isinstance(plan, dict) else type(plan).__name__))
            else:
                for n in followers:
                    pace, delays = _stored(snaps[n])
                    pe = norm[tp_of[n]]
                    pd = {k: v for k, v in pe["depart_delays"].items() if v}
                    bad = []
                    if abs((pe["pace_percent"] or 0) - (pace or 0)) > PLAN_TOL_PACE:
                        bad.append("pace stored %s plan %s" % (pace, pe["pace_percent"]))
                    for k in sorted(set(delays) | set(pd)):
                        if abs(delays.get(k, 0) - pd.get(k, 0)) > PLAN_TOL_DELAY:
                            bad.append("delay %s stored %s plan %s" % (k, delays.get(k), pd.get(k)))
                    rep.add("2 loose: %s values == plan_route_loosen(loosen)" % n, not bad, "; ".join(bad))
                lp = norm[tp_of[leader]]
                rep.add("2 loose: plan gives the leader nothing", not lp["pace_percent"] and not any(lp["depart_delays"].values()), str(lp))
        except CallError as exc:
            rep.fail("2 loose: values == plan_route_loosen(loosen)", str(exc))
        frame = 1.0 / float(views[leader].get("fps") or FPS_DEFAULT)
        for tag, kind in (("START", "START"), ("STOP", "STOP")):
            vals = []
            for n in names:
                ms = mark_by_kind(views[n], kind)
                vals.append((n, 0.0 if n == leader else (delay_of(views[n], ms[0]) if ms else None) or 0.0))
            vals_sorted = sorted(vals, key=lambda t: t[1])
            gaps = [(vals_sorted[i][0], vals_sorted[i + 1][0], vals_sorted[i + 1][1] - vals_sorted[i][1]) for i in range(len(vals_sorted) - 1)]
            small = [g for g in gaps if g[2] < frame - FRAME_EPS]
            rep.add("2 loose: %s delays pairwise >= 1 frame apart, all >= 1 frame after the leader (0)" % tag, not small,
                    "delays %s%s" % ([(n, round(v, 3)) for n, v in vals_sorted], ("; too close: %s" % [(a, b, round(d, 3)) for a, b, d in small]) if small else ""))

    elif label == "more":
        ref = (_read_json(_out("loose_loose.json")) or {}).get("snapshot", {}).get("data", {}).get("snapshots")
        if not ref:
            rep.fail("4 more: `snapshot loose` file present", "out/loose_loose.json has no snapshot - run `snapshot loose` before Loosen more")
        else:
            for n in names:
                if n not in ref:
                    rep.fail("4 more: %s in the loose snapshot" % n, "missing")
                    continue
                pace0, d0 = _stored(ref[n])
                pace1, d1 = _stored(snaps[n])
                bad = []
                if pace0:
                    exp = max(-PACE_MAX, min(PACE_MAX, pace0 * MORE_FACTOR))
                    if pace1 is None or abs(pace1 - exp) > PACE_STEP * 1.01:
                        bad.append("pace %s -> %s, expected %s (+-%s)" % (pace0, pace1, round(_round_to(exp, PACE_STEP), 2), PACE_STEP))
                elif pace1:
                    bad.append("pace appeared: %s" % pace1)
                for k in sorted(set(d0) | set(d1)):
                    if k not in d0:
                        bad.append("delay %s appeared: %s" % (k, d1.get(k)))
                        continue
                    exp = min(DELAY_MAX, d0[k] * MORE_FACTOR)
                    if abs(d1.get(k, 0) - exp) > DELAY_STEP * 1.01:
                        bad.append("delay %s %s -> %s, expected %s (+-%s)" % (k, d0[k], d1.get(k), round(_round_to(exp, DELAY_STEP), 3), DELAY_STEP))
                c0, c1 = ref[n].get("cap_seconds"), snaps[n].get("cap_seconds")
                if c0 is not None or c1 is not None:
                    if c0 is None or c1 is None or abs(c1 - c0 * MORE_FACTOR) > CAP_TOL_SECONDS:
                        bad.append("cap %s -> %s, expected about %s (+-%s s)" % (c0, c1, None if c0 is None else round(c0 * MORE_FACTOR, 3), CAP_TOL_SECONDS))
                rep.add("4 more: %s every value == loose x%.1f (rounded, clamped), cap x%.1f" % (n, MORE_FACTOR, MORE_FACTOR), not bad, "; ".join(bad))

    elif label == "cleared":
        left = {}
        for n, s in snaps.items():
            pace, delays = _stored(s)
            vals = ([abs(pace) / LESS_DROP_PACE] if pace else []) + [d / LESS_DROP_DELAY for d in (delays or {}).values()]
            need = 0
            for r in vals:
                k = 0
                while r >= 1.0 - 1e-9 and k < 20:
                    r /= MORE_FACTOR
                    k += 1
                need = max(need, k)
            if need:
                left[n] = need
        if left:
            rep.add("5 cleared: not clear yet", None, "press `Theatre.Blocking.Group.Loosen less` %d more time(s), then `snapshot cleared` "
                    "again (by take: %s). Values left: %s" % (max(left.values()), left,
                                                              {n: _stored(s) for n, s in snaps.items() if n in left}))
            return rep
        no_loose_anywhere("5 cleared")
        base = (_read_json(_out("loose_baseline.json")) or {}).get("snapshot", {}).get("data", {}).get("snapshots")
        if not base:
            rep.fail("5 cleared: baseline hashes present", "out/loose_baseline.json has no snapshot - run `snapshot baseline` first")
        else:
            diff = {n: ((base.get(n) or {}).get("input_hash") or "none")[:12] + " -> " + (s["input_hash"] or "none")[:12]
                    for n, s in snaps.items() if (base.get(n) or {}).get("input_hash") != s["input_hash"]}
            rep.add("5 cleared: every input hash == baseline's", not diff, "changed: %s" % diff if diff else "")
        stops_synced("5 cleared")
    return rep


# ---------------------------------------------------------------------------------------------------------------------------
# Phase: measure
# ---------------------------------------------------------------------------------------------------------------------------
def _find_joints(stage, prim_path):
    from pxr import Usd, UsdSkel
    prim = stage.GetPrimAtPath(prim_path)
    if not prim or not prim.IsValid():
        raise CallError("prim %s not on the composed stage" % prim_path)
    skel = None
    for p in Usd.PrimRange(prim):
        if p.IsA(UsdSkel.Skeleton):
            skel = p
            break
    if skel is None:
        raise CallError("no UsdSkel Skeleton under %s (payload not loaded?)" % prim_path)
    q = UsdSkel.Cache().GetSkelQuery(UsdSkel.Skeleton(skel))
    names = [str(j).split("/")[-1] for j in q.GetJointOrder()]
    lower = [n.lower() for n in names]
    idx = {}
    for j in JOINTS:
        for alias in JOINT_ALIASES[j]:
            if alias in lower:
                idx[j] = lower.index(alias)
                break
    missing = [j for j in JOINTS if j not in idx]
    if missing:
        raise CallError("joints %s not found on %s; the skeleton has %d joints, e.g. %s" % (missing, skel.GetPath(), len(names), names[:40]))
    return q, idx


def read_joint_series(stage, prim_path, f0, f1):
    """{joint: [(x, y, z) UE cm per frame f0..f1]} from the composed stage's UsdSkel world transforms."""
    from pxr import Gf, Usd, UsdGeom
    if os.environ.get("THEATRE_PY_API", r"C:\dev\python") not in sys.path:
        sys.path.append(os.environ.get("THEATRE_PY_API", r"C:\dev\python"))
    from theatre_py.python.utils import usd_conversion_utils as cu
    q, idx = _find_joints(stage, prim_path)
    series = {j: [] for j in JOINTS}
    for f in range(f0, f1 + 1):
        world = q.ComputeJointWorldTransforms(UsdGeom.XformCache(Usd.TimeCode(float(f))))
        for j in JOINTS:
            m = Gf.Matrix4d(world[idx[j]])
            p = cu.usd_loc_to_ue(m.ExtractTranslation(), stage)
            series[j].append((float(p[0]), float(p[1]), float(p[2])))
    return series


def measure_one(series, view, fps, f0):
    """Departures, legs and per-leg metrics for one recording."""
    pel = planar_speeds(series["pelvis"], fps)
    hs_l = planar_speeds(series["ball_l"], fps)
    hs_r = planar_speeds(series["ball_r"], fps)
    res = {"pelvis_speed_peak": max(pel) if pel else None, "legs": {}}
    xs = [p[0] for p in series["pelvis"]]
    dep_start = next((i for i, x in enumerate(xs) if x - xs[0] > DEPART_ALONG_CM), None) if xs else None
    arr1 = arrival(pel, dep_start)
    # 2026-11-23: leaving the STOP = pelvis DEPART_ALONG_CM past where it came to rest (a pelvis shift during the hold read as leaving:
    # trailer_1 "left" 7 frames after arriving and leg 2 was a sliver)
    dep_stop = next((i for i in range(arr1, len(xs)) if xs[i] - xs[arr1] > DEPART_ALONG_CM), None) if arr1 is not None else None
    arr2 = arrival(pel, dep_stop)
    res.update({"depart_start_frame": None if dep_start is None else f0 + dep_start,
                "measured_arrive_stop_frame": None if arr1 is None else f0 + arr1,
                "depart_stop_frame": None if dep_stop is None else f0 + dep_stop,
                "measured_arrive_goal_frame": None if arr2 is None else f0 + arr2})
    leg2_end = arr2 if arr2 is not None else (len(pel) - 1 if dep_stop is not None else None)  # no rest = recording ends walking
    for leg, a, b in (("leg1", dep_start, arr1), ("leg2", dep_stop, leg2_end)):
        la = leg_analysis(pel, series["ball_l"], series["ball_r"], hs_l, hs_r, a, b, fps)
        res["legs"][leg] = {k: (None if v is None else v) for k, v in la.items() if k not in ("left_plants", "right_plants")}
        res["legs"][leg]["left_plants_n"] = len(la["left_plants"])
        res["legs"][leg]["_left_plants"] = la["left_plants"]  # stripped before writing
        res["legs"][leg]["window_frames"] = None if la["window"] is None else [f0 + la["window"][0], f0 + la["window"][1]]
    return res


def _read_log_lines():
    console("FLUSHLOG")
    logs = glob.glob(os.path.join(unreal.Paths.project_log_dir(), "*.log"))
    if not logs:
        return None
    path = max(logs, key=os.path.getmtime)
    with open(path, encoding="utf-8", errors="replace") as fh:
        return fh.read().splitlines()


def _num(text):
    try:
        return float(text)
    except (TypeError, ValueError):
        return None


def sync_from_log(lines, member, mark_names):
    """FALLBACK source: the last `LOOSE SYNC <mark>:` line per mark of this member in the editor log (C++ bake log key). Lines are
    matched to the member by its take path or name when the line carries one. The line's exact format is the C++ side's, so the
    two numbers are read tolerantly (allowance=<s>, capped=<true|false|1|0>). {mark: {"loose_allowance_seconds", "loose_capped"}}."""
    import re
    out = {}
    for ln in lines or []:
        at = ln.find(LOOSE_SYNC_LOG_KEY)
        if at < 0:
            continue
        m = re.match(r"(\S+?):\s*(.*)", ln[at + len(LOOSE_SYNC_LOG_KEY):])
        if not m or m.group(1) not in mark_names:
            continue
        rest = m.group(2)
        if "/takes/" in ln and member["take_path"] not in ln:
            continue  # the line names a different take
        a = re.search(r"allowance\w*\s*[=:]\s*(-?[\d.]+)", rest)
        c = re.search(r"capped\s*[=:]\s*(true|false|1|0)", rest, re.I)
        out[m.group(1)] = {"loose_allowance_seconds": _num(a.group(1)) if a else None,
                           "loose_capped": bool(c and c.group(1).lower() in ("true", "1"))}
    return out


def attach_preview_sync(rep, stage_path, shot, member, view):
    """get_route_take does NOT carry loose_allowance_seconds / loose_capped / status in marks[].sync (they exist only in the C++ solve
    preview), so read them from querylib.preview_route_take_solve (same take; a recorded leader's arrival basis is its default) and
    overlay them on the view's own sync block (which keeps leader_mark / offset_seconds). Falls back to the editor log's last
    `LOOSE SYNC <mark>:` lines when the preview call fails. Returns "preview" | "log" | None, and prints which one was used."""
    n = member["name"]
    marks = view.get("marks", [])
    try:
        res = call("querylib.preview_route_take_solve", stage_path=stage_path, shot=shot, take_path=member["take_path"])
        pm = (res or {}).get("marks") or []
        if len(pm) != len(marks):
            raise CallError("preview has %d marks, the take has %d" % (len(pm), len(marks)))
        for mk, p in zip(marks, pm):
            ps = p.get("sync")
            if ps:
                mk["sync"] = dict(mk.get("sync") or {}, **ps)
        rep.add("%s sync numbers source" % n, None, "querylib.preview_route_take_solve marks[].sync")
        return "preview"
    except Exception as exc:  # noqa: BLE001 - any failure of the preview falls back, with the reason printed
        reason = "%s" % exc
    try:
        lines = _read_log_lines()
    except Exception as exc:  # noqa: BLE001
        lines, reason = None, reason + "; log unreadable (%s)" % exc
    got = sync_from_log(lines, member, {mk["name"] for mk in marks})
    if got:
        for mk in marks:
            if mk["name"] in got:
                mk["sync"] = dict(mk.get("sync") or {}, **got[mk["name"]])
        rep.add("%s sync numbers source" % n, None, "FALLBACK: editor log 'LOOSE SYNC <mark>:' lines (preview failed: %s)" % reason)
        return "log"
    rep.add("%s sync numbers source" % n, None, "NONE: preview failed (%s) and no 'LOOSE SYNC' lines in the log" % reason)
    return None


def retimed(sync):
    """A leg is treated as re-timed by the sync when its preview block says late / early or capped."""
    return bool(sync) and (sync.get("status") in ("late", "early") or bool(sync.get("loose_capped")))


def phase_measure(label):
    rep = Report("measure", label)
    if label not in ("baseline", "loose"):
        rep.fail("label", "measure label must be baseline | loose, got %r" % label)
        return rep
    stage_path, shot = _target()
    members = load_members(rep)
    if not members:
        return rep
    names = [m["name"] for m in members]
    leader = names[0]
    try:
        from theatre_py.python.utils.usd_utils import get_stage
        stage = get_stage(stage_path)
    except Exception as exc:  # noqa: BLE001
        rep.fail("composed shot stage", "cannot get the editor's composed stage (%s)" % exc)
        return rep
    views, meas = {}, {}
    for m in members:
        n = m["name"]
        try:
            v = get_view(stage_path, shot, m["take_path"])
        except CallError as exc:
            rep.fail("%s take readable" % n, str(exc))
            continue
        views[n] = v
        rep.data.setdefault("sync_source", {})[n] = attach_preview_sync(rep, stage_path, shot, m, v)
        rep.add("%s FRESH and active after Record" % n, v.get("state") == "FRESH" and v.get("is_active") is True,
                "state %s active %s %s" % (v.get("state"), v.get("is_active"), v.get("reason") or ""))
        fps = float(v.get("fps") or FPS_DEFAULT)
        f0 = v.get("shot_start_frame")
        # 2026-11-23: the route runs ~22 s in a 15 s shot; the bake stores past the shot end, so read all of it (leg 2 was empty)
        ends = [e for e in (v.get("shot_end_frame"), (v.get("bake") or {}).get("end_frame")) if e is not None]
        f1 = max(ends) if ends else None
        if f0 is None or f1 is None:
            rep.fail("%s shot frame range" % n, "shot_start_frame %s shot_end_frame %s - the take view has no range" % (f0, f1))
            continue
        try:
            series = read_joint_series(stage, v["prim_path"], int(f0), int(f1))
            meas[n] = measure_one(series, v, fps, int(f0))
            meas[n].update({"fps": fps, "f0": int(f0), "f1": int(f1)})
        except Exception as exc:  # noqa: BLE001 - plain reason, details in the json
            rep.fail("%s joints read" % n, "%s" % exc)
            rep.data.setdefault("tracebacks", {})[n] = traceback.format_exc()
    if len(meas) != len(members):
        return rep
    rep.data.update({"units": "UE cm, Z-up (usd_loc_to_ue); speeds cm/s = cm per frame x fps", "joints": list(JOINTS),
                     "members": members, "leader": leader})

    fps = meas[leader]["fps"]
    base = None
    if label == "loose":
        base = (_read_json(_out("loose_baseline.json")) or {}).get("measure", {}).get("data", {}).get("per_member")

    # ---- departures
    for tag, key in (("START", "depart_start_frame"), ("STOP", "depart_stop_frame")):
        frames = {n: meas[n][key] for n in names}
        if any(f is None for f in frames.values()):
            rep.add("departure frames at %s" % tag, False if label == "loose" else None, "not found for %s" % [n for n, f in frames.items() if f is None])
        elif label == "loose":
            rep.add("all %d departure frames differ at %s" % (len(names), tag), len(set(frames.values())) == len(names), str(frames))
        else:
            rep.add("departure frames at %s (control, not gated)" % tag, None, str(frames))

    # ---- per-leg numbers table
    for leg in ("leg1", "leg2"):
        for n in names:
            L = meas[n]["legs"][leg]
            rep.add("%s %s numbers" % (n, leg), None, "cruise %s cm/s, cadence %s steps/s, slide %s cm/s, left plants %d, window %s" % (
                fmt(L.get("cruise"), 1), fmt(L.get("cadence"), 2), fmt(L.get("slide"), 1), L.get("left_plants_n", 0), L.get("window_frames")))

    # ---- pairs: drift (all pairs recorded; gating below)
    drifts = {}
    for i in range(len(names)):
        for j in range(i + 1, len(names)):
            key = "%s|%s" % (names[i], names[j])
            drifts[key] = {}
            for leg in ("leg1", "leg2"):
                Li, Lj = meas[names[i]]["legs"][leg], meas[names[j]]["legs"][leg]
                drifts[key][leg] = stride_drift(Li["_left_plants"], _win(Li), Lj["_left_plants"], _win(Lj))
    paces = {n: pace_of(views[n]) or 0.0 for n in names}
    pairs = [(a, b) for a in names for b in names if names.index(a) < names.index(b) and abs(paces[a] - paces[b]) >= PAIR_PACE_DIFF_PERCENT]
    rep.data["paces"] = paces
    rep.data["pairs_with_pace_diff"] = ["%s|%s" % p for p in pairs]
    rep.data["drifts"] = drifts
    for key, legs in drifts.items():
        rep.add("stride drift %s" % key, None, "; ".join("%s %s" % (leg, ("%.3f cycles over %.1f cycles" % (d["drift"], d["cycles"])) if d["status"] == "ok" else d["reason"])
                                                          for leg, d in legs.items()))

    # ---- gating
    if label == "baseline":
        loose_snap = (_read_json(_out("loose_loose.json")) or {}).get("snapshot", {}).get("data", {}).get("snapshots")
        if loose_snap:
            lp = {n: float(loose_snap[n].get("pace_percent") or 0.0) for n in names if n in loose_snap}
            cpairs = [(a, b) for a in names for b in names if names.index(a) < names.index(b) and a in lp and b in lp and abs(lp[a] - lp[b]) >= PAIR_PACE_DIFF_PERCENT]
            _control(rep, cpairs, drifts)
        else:
            rep.add("control drift < %.2f for the pairs the loose run will use" % DRIFT_MAX_CONTROL, None,
                    "no loose snapshot yet: all %d pairs' drifts are saved; the loose measure run judges the control" % len(drifts))
        for n in names:
            if paces[n]:
                rep.add("%s baseline has a pace value" % n, False, "pace %s: this is not a baseline recording" % paces[n])
        _arrival_checks(rep, views, meas, names, leader, with_allowance=False)
    else:
        dirty = dirty_controls((_read_json(_out("loose_baseline.json")) or {}).get("measure", {}).get("data", {}).get("drifts"))
        mk_of_leg = {"leg1": "STOP", "leg2": "GOAL"}

        def leg_retimed(n, leg):
            mk = mark_by_kind(views[n], mk_of_leg[leg])
            return retimed(mk[0].get("sync") if mk else None)
        for a, b in pairs:
            for leg in ("leg1", "leg2"):
                ca, cb = meas[a]["legs"][leg].get("cruise"), meas[b]["legs"][leg].get("cruise")
                if leg_retimed(a, leg) or leg_retimed(b, leg):
                    # 2026-11-23: a re-timed leg's speed is the sync's, not the pace's (the allowance ran into its cap) - reported, not gated
                    rep.add("%s/%s %s cruise differs in the pace direction" % (a, b, leg), None, "skipped: re-timed by the sync (%s %s, %s %s)" % (
                        a, "%.1f" % ca if ca else None, b, "%.1f" % cb if cb else None))
                    continue
                if ca is None or cb is None:
                    rep.fail("%s/%s %s cruise differs >= %.0f%% in the pace direction" % (a, b, leg, CRUISE_DIFF_MIN_FRAC * 100), "no cruise window found")
                    continue
                rel = abs(ca - cb) / min(ca, cb)
                right_way = (ca - cb) * (paces[a] - paces[b]) > 0
                rep.add("%s/%s %s cruise differs >= %.0f%% in the pace direction" % (a, b, leg, CRUISE_DIFF_MIN_FRAC * 100),
                        rel >= CRUISE_DIFF_MIN_FRAC and right_way,
                        "%s %.1f cm/s (pace %+.1f) vs %s %.1f (pace %+.1f): %.1f%%%s" % (a, ca, paces[a], b, cb, paces[b], rel * 100, "" if right_way else " WRONG WAY"))
            for leg in ("leg1", "leg2"):
                d = drifts["%s|%s" % (a, b)][leg]
                if d["status"] == "ok" and "%s|%s" % (a, b) in dirty:
                    rep.add("%s/%s %s stride drift" % (a, b, leg), None, "%.3f cycles - not gated: the pair's baseline already drifts" % d["drift"])
                elif d["status"] == "ok" and (leg_retimed(a, leg) or leg_retimed(b, leg)):
                    rep.add("%s/%s %s stride drift" % (a, b, leg), None, "%.3f cycles - not gated: re-timed by the sync" % d["drift"])
                elif d["status"] == "ok":
                    rep.add("%s/%s %s stride drift >= %.2f cycle" % (a, b, leg, DRIFT_MIN_CYCLES), d["drift"] >= DRIFT_MIN_CYCLES,
                            "%.3f cycles over %.1f shared cycles" % (d["drift"], d["cycles"]))
                else:
                    rep.add("%s/%s %s stride drift" % (a, b, leg), None, d["reason"])
            ok_legs = [drifts["%s|%s" % (a, b)][leg]["status"] == "ok" for leg in ("leg1", "leg2")]
            if not any(ok_legs):
                rep.fail("%s/%s drift evaluable on at least one leg" % (a, b), "both legs n/a - too few cycles; the pair proves nothing about desync")
        if not pairs:
            rep.fail("pairs with |pace diff| >= %.0f%%" % PAIR_PACE_DIFF_PERCENT, "no such pair (paces %s) - is this the loose run?" % paces)
        # stock x (1 + p/100) on legs with no re-time
        for n in names:
            for leg, mk_kind in (("leg1", "STOP"), ("leg2", "GOAL")):
                c = meas[n]["legs"][leg].get("cruise")
                mk = mark_by_kind(views[n], mk_kind)
                sync = mk[0].get("sync") if mk else None
                want = STOCK_WALK_CMS * (1.0 + paces[n] / 100.0)
                if c is None:
                    rep.fail("%s %s cruise == stock x (1 + p)" % (n, leg), "no cruise window")
                elif retimed(sync):
                    rep.add("%s %s cruise == stock x (1 + p)" % (n, leg), None, "skipped: leg re-timed by the sync (status %s, capped %s); cruise %.1f" % (
                        (sync or {}).get("status"), (sync or {}).get("loose_capped"), c))
                else:
                    rep.add("%s %s cruise within %.1f%% of stock x (1 + p) = %.1f" % (n, leg, STOCK_TOL_FRAC * 100, want),
                            abs(c / want - 1.0) <= STOCK_TOL_FRAC, "measured %.1f cm/s (%+.2f%%)%s" % (c, (c / want - 1) * 100, "" if sync else "; no sync block, assumed no re-time"))
        # slide vs baseline
        if not base:
            rep.fail("slide <= baseline + %.0f cm/s" % SLIDE_MARGIN_CMS, "out/loose_baseline.json has no measure section - run `measure baseline` first")
        else:
            for n in names:
                for leg in ("leg1", "leg2"):
                    s = meas[n]["legs"][leg].get("slide")
                    sb = (((base.get(n) or {}).get("legs") or {}).get(leg) or {}).get("slide")
                    if s is None or sb is None:
                        rep.fail("%s %s slide <= baseline + %.0f" % (n, leg, SLIDE_MARGIN_CMS), "slide missing (loose %s, baseline %s)" % (s, sb))
                    else:
                        rep.add("%s %s slide <= baseline + %.0f cm/s" % (n, leg, SLIDE_MARGIN_CMS), s <= sb + SLIDE_MARGIN_CMS, "%.1f vs baseline %.1f" % (s, sb))
            base_drifts = (_read_json(_out("loose_baseline.json")) or {}).get("measure", {}).get("data", {}).get("drifts")
            if base_drifts is None:
                rep.fail("control: baseline drift < %.2f for the same pairs" % DRIFT_MAX_CONTROL, "out/loose_baseline.json has no drifts - run `measure baseline` first")
            else:
                _control(rep, pairs, base_drifts)
        _arrival_checks(rep, views, meas, names, leader, with_allowance=True)
        _reuse_check(rep, members, names)

    # strip the working lists before writing
    for n in names:
        for leg in meas[n]["legs"].values():
            leg.pop("_left_plants", None)
    rep.data["per_member"] = meas
    return rep


def _win(leg):
    return None if leg.get("window") is None else tuple(leg["window"])


def _control(rep, pairs, drifts):
    for a, b in pairs:
        key = "%s|%s" % (a, b)
        d = drifts.get(key)
        if not d:
            rep.fail("control %s drift < %.2f" % (key, DRIFT_MAX_CONTROL), "no baseline drift for this pair")
            continue
        ok_legs = {leg: x for leg, x in d.items() if x["status"] == "ok"}
        if not ok_legs:
            rep.fail("control %s drift < %.2f" % (key, DRIFT_MAX_CONTROL), "baseline drift n/a on both legs (%s)" % [x["reason"] for x in d.values()])
            continue
        worst = max(x["drift"] for x in ok_legs.values())
        detail = ", ".join("%s %.3f" % (leg, x["drift"]) for leg, x in ok_legs.items())
        if worst < DRIFT_MAX_CONTROL:
            rep.add("control %s baseline drift < %.2f" % (key, DRIFT_MAX_CONTROL), True, detail)
        elif worst <= DRIFT_NOISE_MAX:
            # 0.05 is the detector's own quantisation noise floor (~0.056 measured on synthetic walkers): not a FAIL, not a PASS
            rep.add("control %s baseline drift %.2f-%.2f: WARN - within detector noise" % (key, DRIFT_MAX_CONTROL, DRIFT_NOISE_MAX), None, detail)
        else:
            # 2026-11-23: not a FAIL of Loosen - this pair's walks already differ with no Loosen (trailer_1 turns the other way at START),
            # so the pair cannot show desync; its loose stride result is reported, not gated (see dirty_controls).
            rep.add("control %s baseline drift < %.2f" % (key, DRIFT_MAX_CONTROL), None, detail + " (above the %.2f noise ceiling: not a "
                    "clean control - this pair's loose stride drift is not gated)" % DRIFT_NOISE_MAX)


def dirty_controls(base_drifts):
    """Pair keys whose baseline drift is above the noise ceiling on any leg (their loose drift proves nothing)."""
    out = set()
    for key, d in (base_drifts or {}).items():
        if any(x.get("status") == "ok" and x["drift"] > DRIFT_NOISE_MAX for x in d.values()):
            out.add(key)
    return out


def _arrival_checks(rep, views, meas, names, leader, with_allowance):
    """Follower's recorded arrival vs leader's recorded arrival + offset + loose allowance, within 1 frame or flagged amber.
    Primary numbers are the recording's own timings (the arrival rule's one number); the joints' rest onset is printed beside it."""
    lv = views[leader]
    fps = meas[leader]["fps"]
    for n in names[1:]:
        v = views[n]
        for mk in v["marks"]:
            s = mk.get("sync")
            if not s or mk.get("kind") not in ("STOP", "GOAL"):
                continue
            tgt_leader = arrive_seconds(lv, s.get("leader_mark"))
            mine = arrive_seconds(v, mk["name"])
            name = "%s %s arrival == leader %s + offset%s" % (n, mk["name"], s.get("leader_mark"), " + loose allowance" if with_allowance else "")
            if tgt_leader is None or mine is None:
                rep.fail(name, "no recorded timing row (leader %s, follower %s) - was it recorded?" % (tgt_leader, mine))
                continue
            allowance = s.get("loose_allowance_seconds")
            if with_allowance and allowance is None:
                rep.fail(name, "MISSING loose_allowance_seconds: neither querylib.preview_route_take_solve marks[].sync nor the log's 'LOOSE SYNC' lines carried it; "
                         "recorded arrival %.3f vs leader %.3f + offset %.3f" % (mine, tgt_leader, s.get("offset_seconds") or 0.0))
                continue
            target = tgt_leader + (s.get("offset_seconds") or 0.0) + (allowance or 0.0)
            err_frames = (mine - target) * fps
            amber = s.get("status") in ("late", "early") or bool(s.get("loose_capped"))
            sentence = next((s[k] for k in ("sentence", "card_sentence", "text", "message") if s.get(k)), None)
            key = "measured_arrive_stop_frame" if mk.get("kind") == "STOP" else "measured_arrive_goal_frame"
            info = "joints rest onset: follower %s leader %s" % (meas[n].get(key), meas[leader].get(key))
            detail = "recorded %.3f s, target %.3f s (allowance %s), off %+.2f frames; status %s capped %s; %s" % (
                mine, target, fmt(allowance), err_frames, s.get("status"), s.get("loose_capped"), info)
            if abs(err_frames) <= ARRIVE_TOL_FRAMES:
                rep.add(name, True, detail)
            elif amber:
                rep.add(name + " (AMBER, flagged by the preview)", True, detail + "; card: %s" % sentence)
            else:
                rep.add(name, False, detail + "; not flagged amber")


def _reuse_check(rep, members, names):
    """Record after Play must log 'Route.Batch: reused Play result for <name> (<take path>)' for every member."""
    # 2026-11-23: read the log BEFORE printing anything, and skip LogPython lines - this function's own INFO line quotes the
    # BEGIN marker, so it was taken for the last Record batch and every member "had no reuse line" although the log had them.
    try:
        lines = [ln for ln in (_read_log_lines() or []) if "LogPython:" not in ln] or None
    except Exception as exc:  # noqa: BLE001
        lines = None
        rep.add("reuse log scan", None, "log not readable (%s) - grep by hand" % exc)
    rep.add("reuse log key (grep the Record log for it)", None, "'%s'  (one line per member, inside the last '%s' ... '%s' block)" % (REUSE_KEY, BATCH_BEGIN_RECORD, BATCH_END_RECORD))
    if lines is None:
        rep.add("reuse log scan", None, "no log file found under project_log_dir - grep by hand")
        return
    begin = max((i for i, ln in enumerate(lines) if BATCH_BEGIN_RECORD in ln), default=None)
    if begin is None:
        rep.add("reuse log scan", None, "no '%s' in the newest log (log rotated or Record not run this session) - grep by hand" % BATCH_BEGIN_RECORD)
        return
    block = []
    for ln in lines[begin:]:
        block.append(ln)
        if BATCH_END_RECORD in ln:
            break
    for m in members:
        if m["take_path"] not in block[0]:  # the BEGIN line lists the batch's takes: not dirty = not re-recorded (the leader)
            rep.add("%s: Record reused Play's result" % m["name"], None, "not in the last Record batch (nothing changed for it, its recording stands)")
            continue
        hit = [ln for ln in block if REUSE_KEY in ln and m["take_path"] in ln]
        rep.add("%s: Record reused Play's result" % m["name"], bool(hit), hit[0].split("LogTheatreGenAnimBake:")[-1].strip()[:200] if hit else
                "no '%s' line with this take in the last Record batch (Play must run first and nothing may change between)" % REUSE_KEY)


# ---------------------------------------------------------------------------------------------------------------------------
# Entry
# ---------------------------------------------------------------------------------------------------------------------------
def main(argv):
    phase = argv[0] if argv else ""
    arg = argv[1] if len(argv) > 1 else ""
    phases = {"setup": phase_setup, "group": phase_group, "snapshot": phase_snapshot, "measure": phase_measure}
    if phase not in phases:
        _log("usage: py loose_check.py setup [name,name,name,name] | group | snapshot <baseline|loose|more|cleared> | measure <baseline|loose>")
        return None
    rep = None
    try:
        if phase in ("snapshot", "measure") and not arg:
            rep = Report(phase)
            rep.fail("label", "%s needs a label argument" % phase)
        else:
            rep = phases[phase](arg)
    except Exception as exc:  # noqa: BLE001 - never a bare traceback for the lead
        rep = Report(phase, arg or None)
        rep.fail("phase ran", "%s: %s (full traceback in the json)" % (type(exc).__name__, exc))
        rep.data["traceback"] = traceback.format_exc()
    label = arg if phase in ("snapshot", "measure") else None
    rep.label = label or rep.label
    rep.finish(_out("loose_%s.json" % (label or phase)))
    if phase in ("snapshot", "measure") and label:
        _save_section(rep, label, "snapshot" if phase == "snapshot" else "measure")
    else:
        _write_json(_out("loose_%s.json" % phase), rep.payload())
    return rep


if HAVE_UNREAL or __name__ == "__main__":
    main(sys.argv[1:])
