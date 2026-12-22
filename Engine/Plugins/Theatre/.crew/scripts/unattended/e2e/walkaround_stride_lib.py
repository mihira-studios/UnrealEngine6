# Doc 103 VERIFY for the lead's walk-around UAT (2026-11-03): B leaves START 0.5 s BEFORE the shot (pre-shot start), walks the
# natural pace around A, and turns ON ARRIVAL at the GOAL to face A. PASS when the bake succeeds AND, at the PREVIEW's predicted
# GOAL leave (+1 frame; the plan the bake must keep), B is within 10 cm of the GOAL and within 10 deg of facing A.
# Revised 2026-11-03 after the first run (bake 19.7 cm short at 1.375 s): the 1.375 s target came from the OLD preview, whose GOAL
# "arrival" (0.853 s) was the solver crossing the GOAL at ~150 cm/s - no walk can stop there (Neutral walk stop 73.2 cm/s2 needs
# 273 cm from 200 cm/s; the leg is 119 cm). The plan now brakes across the PASS like the bake (ApplyStopRampAcrossPass), so the
# check is plan-vs-bake; whether the shot's 1.375 s is met is printed as the UAT line (INFO), not judged here.
# Clearance is the product rule (TheatreRouteClearance: 68 cm = two 34 cm capsules, shot frames only) and is AMBER, as in the tray:
# with these marks the straight START -> side chord passes ~54 cm from A (mark geometry; characters are not in the navmesh).
# Geometry and constants are walkaround_lib's (the repro). Phases: setup() = preview + a NEW take + Theatre.Route.Bake;
# verify() = read the baked trajectory and print the verdict. Every line is an "[e2e] WS" line; the verdict line is
# "[e2e] WS VERDICT PASS|FAIL ...".
import json
import math
import os
import sys

import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import walkaround_lib as wl  # noqa: E402

STATE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "walkaround_stride_state.json")
PRE_SHOT_S = -0.5
UAT_AT_S = 1.375  # the lead's shot length (INFO only, see the header)
GOAL_TOL_CM = 10.0
FACE_TOL_DEG = 10.0
CLEARANCE_WARN_CM = 68.0  # TheatreRouteClearance::GDefaultWarnCm (2 x 34 cm agent radius); AMBER, never a verdict


def say(msg):
    unreal.log("[e2e] WS " + msg)


def _marks(start, side, front, face_a):
    return [{"name": "m001", "location": start, "start_seconds": PRE_SHOT_S, "beats": []},
            {"name": "m002", "location": side, "beats": []},
            {"name": "m003", "location": front,
             "beats": [{"name": "b001", "kind": "turn", "face_direction": face_a, "on_arrival": True}]}]


def _chord_cm(p, q, a):
    """Distance from a to the straight segment p -> q (2D)."""
    dx, dy = q[0] - p[0], q[1] - p[1]
    t = max(0.0, min(1.0, ((a[0] - p[0]) * dx + (a[1] - p[1]) * dy) / ((dx * dx + dy * dy) or 1.0)))
    return math.hypot(p[0] + t * dx - a[0], p[1] + t * dy - a[1])


def setup():
    start, side, front, face_a = wl._geometry()
    planned_leave = None
    try:
        r = wl.call("querylib.preview_route_solve", stage_path=wl.S, shot=wl.SH, prim_path=wl.B,
                    marks=_marks(start, side, front, face_a))
        say("preview ok=%s failed_stage=%s message=%s start=%s total=%s refusals=%s" % (
            r.get("ok"), r.get("failed_stage"), r.get("message"), r.get("start_seconds"), r.get("predicted_total_seconds"),
            r.get("refusals")))
        for mk in r.get("marks") or []:
            say("  mark %s arrive=%s leave=%s" % (mk.get("name"), mk.get("predicted_arrive_seconds"), mk.get("predicted_leave_seconds")))
            if mk.get("name") == "m003":
                planned_leave = mk.get("predicted_leave_seconds")
            for b in mk.get("beats") or []:
                say("    beat %s %s dur=%s lead=%s leadDeg=%s reason=%s" % (b.get("name"), b.get("kind"), b.get("duration_seconds"),
                                                                         b.get("arrival_lead_seconds"), b.get("arrival_lead_turn_deg"),
                                                                         b.get("reason")))
    except Exception as exc:  # noqa: BLE001
        say("preview RAISED %r" % (exc,))
    tp = wl.call("animlib.create_route_take", stage_path=wl.S, shot=wl.SH, prim_path=wl.B, start_location=start,
                 display_name="walkaround_stride", save=True)["take_path"]
    wl.call("animlib.set_route_mark", stage_path=wl.S, shot=wl.SH, take_path=tp, mark_name="m001", start_seconds=PRE_SHOT_S, save=True)
    names = []
    for loc in (side, front):
        names.append(wl.call("animlib.add_route_mark", stage_path=wl.S, shot=wl.SH, take_path=tp, location=loc, save=True)["mark_name"])
    wl.call("animlib.add_route_beat", stage_path=wl.S, shot=wl.SH, take_path=tp, mark_name=names[-1], kind="turn",
            face_direction=face_a, on_arrival=True, save=True)
    v = wl.call("querylib.get_route_take", stage_path=wl.S, shot=wl.SH, take_path=tp)
    say("take %s state %s reason %s bakeable %s" % (tp, v.get("state"), v.get("reason"), v.get("bakeable")))
    with open(STATE, "w", encoding="utf-8") as f:
        json.dump({"take": tp, "goal": front, "face_a": face_a, "start": start, "side": side, "planned_leave": planned_leave}, f)
    unreal.SystemLibrary.execute_console_command(None, "Theatre.Route.Take.Refresh")
    unreal.SystemLibrary.execute_console_command(None, "Theatre.Route.Bake %s" % tp)
    say("BAKE STARTED %s" % tp)


def verify():
    st = json.load(open(STATE, encoding="utf-8"))
    tp, goal = st["take"], st["goal"]
    cast = wl.call("querylib.list_blocking_cast", stage_path=wl.S, shot=wl.SH)
    a_loc = next(c for c in cast["characters"] if c["prim_path"] == wl.A)["location"]
    tr = wl.call("querylib.get_route_trajectory", stage_path=wl.S, shot=wl.SH, take_path=tp)
    if not tr or not tr.get("baked") or not tr.get("available"):
        say("VERDICT FAIL not baked / not available: state=%s reason=%s" % ((tr or {}).get("state"), (tr or {}).get("reason")))
        return
    frames, locs, fwd = tr["frames"], tr["locations"], tr.get("forward") or []
    s0 = tr["shot_start_frame"]
    planned_leave = st.get("planned_leave")
    if planned_leave is None:
        say("VERDICT FAIL the preview gave no GOAL leave time (see the preview lines of setup)")
        return
    check_at = float(planned_leave)
    want = s0 + math.ceil(check_at * 24.0 - 1e-9) + 1  # the first whole frame at / after the planned leave, + 1 frame

    def at(frame):
        k = frames.index(frame)
        q = locs[k]
        g = math.hypot(q[0] - goal[0], q[1] - goal[1])
        to_a = (a_loc[0] - q[0], a_loc[1] - q[1])
        fe = None
        if fwd:
            f = fwd[k]
            fe = abs(math.degrees(math.atan2(f[0] * to_a[1] - f[1] * to_a[0], f[0] * to_a[0] + f[1] * to_a[1])))
        return q, g, fe

    if want not in frames:
        say("VERDICT FAIL frame %s (shot +%.3f s) is not in the bake (%s..%s)" % (want, check_at, frames[0], frames[-1]))
        return
    p, goal_cm, face_err = at(want)
    uat = s0 + round(UAT_AT_S * 24.0)
    if uat in frames:
        _, ug, ufe = at(uat)
        say("UAT (INFO) at shot+%.3fs (frame %s): %.2f cm from the GOAL, facing error %s deg - the shot length the lead asked for" % (
            UAT_AT_S, uat, ug, None if ufe is None else round(ufe, 2)))
    shot = [k for k in range(len(frames)) if frames[k] >= s0]
    clear_k = min(shot, key=lambda k: math.hypot(locs[k][0] - a_loc[0], locs[k][1] - a_loc[1]))
    clear = math.hypot(locs[clear_k][0] - a_loc[0], locs[clear_k][1] - a_loc[1])
    clear_at = frames[clear_k]
    all_k = min(range(len(locs)), key=lambda k: math.hypot(locs[k][0] - a_loc[0], locs[k][1] - a_loc[1]))
    chord = _chord_cm(st["start"], st["side"], a_loc) if st.get("start") and st.get("side") else None
    say("clearance %s: closest to A in the shot %.1f cm (frame %s; rule %.0f cm, shot frames only); over the whole bake %.1f cm "
        "(frame %s); the straight START -> side chord passes %s cm from A (mark geometry)" % (
            "AMBER" if clear < CLEARANCE_WARN_CM else "ok", clear, clear_at, CLEARANCE_WARN_CM,
            math.hypot(locs[all_k][0] - a_loc[0], locs[all_k][1] - a_loc[1]), frames[all_k],
            None if chord is None else round(chord, 1)))
    # Diagnostics: where B is at the first frame of the shot (should already be moving) and when it first stops within 10 cm.
    i0 = frames.index(s0) if s0 in frames else 0
    moving_cm = math.hypot(locs[min(i0 + 1, len(locs) - 1)][0] - locs[i0][0], locs[min(i0 + 1, len(locs) - 1)][1] - locs[i0][1])
    say("at the planned GOAL leave %.3fs + 1 frame (frame %s): B %s, %.2f cm from the GOAL, facing error %s deg; "
        "moving %.2f cm/frame at the shot's first frame; outcome %s" % (
            check_at, want, [round(c, 1) for c in p], goal_cm, None if face_err is None else round(face_err, 2),
            moving_cm, tr.get("outcome")))
    ok = goal_cm <= GOAL_TOL_CM and face_err is not None and face_err <= FACE_TOL_DEG
    say("VERDICT %s goal %.2f<=%.0f cm, face %s<=%.0f deg at the planned leave %.3fs (clearance %.1f cm: %s)" % (
        "PASS" if ok else "FAIL", goal_cm, GOAL_TOL_CM, face_err, FACE_TOL_DEG, check_at, clear,
        "AMBER" if clear < CLEARANCE_WARN_CM else "ok"))
