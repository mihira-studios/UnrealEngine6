# Doc 100 G6 / doc 93 risk: what does a 15-vehicle Record cost? (main agent, 2026-11-03 night, cor sc_05 sh001 desert)
# A ground-mode leader box drives ~200 m; 14 boxes follow in a chained column at 1200 cm. Record #1 = all 15 new; then the leader's
# last mark moves 3 m and Record #2 re-records all 15 (the convoy pull). Logs the wall time of each batch and every take's FRESH state.
import importlib, json, math, os, sys, time

import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import p3_lib as p3  # noqa: E402
importlib.reload(p3)

N = 15
STATE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "c15_state.json")
# FIXED prim names (code review 2026-11-04): the boxes now live in MASTER via add_asset, so a per-run name would add 15 prims to
# every sc_05 shot per run. A re-run reuses the prims; every run creates NEW takes (create_route_take below), so nothing hides
# behind the previous run's FRESH takes. C15_RUN still overrides; later phases read the run id back from the state file.
RUN = os.environ.get("C15_RUN") or "fixed"


def _prims(run):
    # add_asset suffixes the first free number: each box is its own name_base, so it comes out ..._v00_1
    return ["/world/sc_05/prp/c15_%s_v%02d_1" % (run, i) for i in range(N)]


def say(msg):
    unreal.log("[e2e] C15 " + msg)


def setup():
    cast = p3.call("querylib.list_blocking_cast", stage_path=p3.S, shot=p3.SH)
    hero = next(c for c in cast["characters"] if c["prim_path"] == p3.HERO)
    loc, fwd = hero["location"], hero["facing"]["forward"]
    h = math.hypot(fwd[0], fwd[1]) or 1.0
    fx, fy = fwd[0] / h, fwd[1] / h
    PRIMS = _prims(RUN)
    for p in PRIMS:                                   # the convoy box, through primlib.add_asset into master (p3._box)
        if not p3._box(p):
            return
    start, end, fps = p3._shot_frames()
    travel = max(2.0, 0.85 * (end - start) / fps)
    sx, sy = loc[0] + 6000.0 * fy, loc[1] - 6000.0 * fx            # 60 m to the other side of hero_1 from the P3 column
    mid = (sx + 0.5 * p3.DRIVE_CM * fx + 2500.0 * fy, sy + 0.5 * p3.DRIVE_CM * fy - 2500.0 * fx)
    end_xy = (sx + p3.DRIVE_CM * fx, sy + p3.DRIVE_CM * fy)
    takes = []
    lead = p3.call("animlib.create_route_take", stage_path=p3.S, shot=p3.SH, prim_path=PRIMS[0], start_location=[sx, sy, loc[2]],
                   display_name="c15 lead", save=True)["take_path"]
    p3.call("animlib.set_route_mark", stage_path=p3.S, shot=p3.SH, take_path=lead, mark_name="m001", height_mode="ground", save=True)
    for i, (x, y) in enumerate((mid, end_xy)):
        m = p3.call("animlib.add_route_mark", stage_path=p3.S, shot=p3.SH, take_path=lead, location=[x, y, loc[2]], save=True)["mark_name"]
        p3.call("animlib.set_route_mark", stage_path=p3.S, shot=p3.SH, take_path=lead, mark_name=m, height_mode="ground",
                travel_seconds=travel / 2.0, ease="easeIn" if i == 0 else "easeOut", orient="faceTravel", save=True)
    takes.append(lead)
    for i in range(1, N):
        tp = p3.call("animlib.create_route_take", stage_path=p3.S, shot=p3.SH, prim_path=PRIMS[i], start_location=[sx, sy, loc[2]],
                     display_name="c15 f%02d" % i, save=True)["take_path"]
        p3.call("animlib.set_route_mark", stage_path=p3.S, shot=p3.SH, take_path=tp, mark_name="m001", height_mode="ground", save=True)
        p3.call("animlib.set_route_follow", stage_path=p3.S, shot=p3.SH, take_path=tp, leader=PRIMS[i - 1], spacing_cm=1200.0, save=True)
        takes.append(tp)
    with open(STATE, "w", encoding="utf-8") as f:
        json.dump({"takes": takes, "run": RUN}, f)
    p3.console("Theatre.Route.Take.Refresh")
    actor = p3._stage_actor()
    actors = [c.get_owner() for c in (actor.get_generated_component(p) for p in PRIMS) if c] if actor else []
    unreal.get_editor_subsystem(unreal.EditorActorSubsystem).set_selected_level_actors(actors)
    say("SETUP DONE %d takes, %d actors selected, travel %.2f s" % (len(takes), len(actors), travel))


def mark_time(tag):
    with open(STATE, encoding="utf-8") as f:
        st = json.load(f)
    st[tag] = time.time()
    with open(STATE, "w", encoding="utf-8") as f:
        json.dump(st, f)
    say("TIME %s" % tag)


def edit():
    st = json.load(open(STATE, encoding="utf-8"))
    v = p3.call("querylib.get_route_take", stage_path=p3.S, shot=p3.SH, take_path=st["takes"][0])
    last = v["marks"][-1]
    x, y, z = last["location"]
    p3.call("animlib.set_route_mark", stage_path=p3.S, shot=p3.SH, take_path=st["takes"][0], mark_name=last["name"],
            location=[x, y + 300.0, z], save=True)
    p3.console("Theatre.Route.Take.Refresh")
    say("EDIT DONE")


def verify(round_name):
    st = json.load(open(STATE, encoding="utf-8"))
    fresh = 0
    for tp in st["takes"]:
        v = p3.call("querylib.get_route_take", stage_path=p3.S, shot=p3.SH, take_path=tp)
        fresh += v["state"] == "FRESH"
    lines = p3._log_lines()
    written = sum(1 for ln in lines if "Route.Batch:" in ln and "kinematic) written -" in ln and ("c15_%s_" % st.get("run", "")) in ln)
    t0, t1 = st.get(round_name + "_start"), st.get(round_name + "_end")
    wall = (t1 - t0) if t0 and t1 else -1.0
    p3.verdict("C15 %s: all %d FRESH" % (round_name, N), fresh == N, "%d FRESH" % fresh)
    say("RESULT %s wall %.1f s for %d vehicles (%.2f s each); written lines so far %d" % (round_name, wall, N, wall / N, written))
    say("VERIFY %s DONE" % round_name)
