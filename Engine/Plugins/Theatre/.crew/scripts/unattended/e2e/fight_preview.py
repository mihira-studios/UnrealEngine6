# Takedown PREVIEW check on cor sc_02 sh003 (main agent 2026-10-25): scaler_1 = victim (START, idle 2 s, rear takedown),
# paler_1 = attacker (START 4 m behind; contact mark placed by hand ~1 m behind, then re-placed at the preview's derived spot).
# Writes route files on sh003 (the lead's spike shot). Never raises SystemExit.
import sys, os, json
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import importlib, e2e_lib
importlib.reload(e2e_lib)
from e2e_lib import *  # noqa

cast = call("querylib.list_blocking_cast", stage_path=S, shot=SH)
by = {c["name"]: c for c in cast["characters"]}


def reset(name, start):
    tp = by[name]["default_take"] or call("animlib.create_route_take", stage_path=S, shot=SH, prim_path=by[name]["prim_path"],
                                         start_location=start, save=True)["take_path"]
    v = take(tp)
    for mk in reversed(v["marks"][1:]):
        call("animlib.remove_route_mark", stage_path=S, shot=SH, take_path=tp, mark_name=mk["name"], save=True)
    for b in reversed(take(tp)["marks"][0].get("beats", [])):
        call("animlib.remove_route_beat", stage_path=S, shot=SH, take_path=tp, mark_name="m001", beat_name=b["name"], save=True)
    call("animlib.set_route_mark", stage_path=S, shot=SH, take_path=tp, mark_name="m001", location=start, save=True)
    return tp


def pair_rows(pv):
    out = []
    for mk in pv.get("marks", []):
        for b in mk.get("beats", []) or []:
            if b.get("pair"):
                out.append((mk.get("name"), b.get("name"), b["pair"]))
    return out


def show(label, tp):
    v = take(tp)
    probs = [(p.get("code"), p.get("message", "")[:160]) for p in v.get("problems", [])]
    say("%s %s state %s problems %s" % (label, tp.rsplit("/", 1)[-1], v.get("state"), probs))
    try:
        pv = call("querylib.preview_route_take_solve", stage_path=S, shot=SH, take_path=tp)
    except Exception as exc:  # report, do not stop
        say("%s preview FAILED: %s" % (label, exc))
        return None
    say("%s preview ok=%s standing_take=%s msg=%s" % (label, pv.get("ok"), pv.get("standing_take"), (pv.get("message") or "")[:200]))
    for m, b, p in pair_rows(pv):
        say("   %s %s pair %s" % (m, b, json.dumps(p)[:600]))
    return pv


victim = reset("scaler_1", [125.0, 450.0, 15.0])
attacker = reset("paler_1", [125.0, 50.0, 15.0])
call("animlib.add_route_beat", stage_path=S, shot=SH, take_path=victim, mark_name="m001", kind="idle", duration_seconds=2.0,
     save=True)
vb = call("animlib.add_route_beat", stage_path=S, shot=SH, take_path=victim, mark_name="m001", kind="paired",
          pair_role="victim", pair_kind="takedown", pair_direction="back", pair_entry="stand",
          variant="takedown_stand_back", save=True)["beat_name"]
say("victim beat %s" % vb)
pa = call("animlib.place_route_pair_attacker", stage_path=S, shot=SH, take_path=attacker, leader_take_path=victim,
          leader_mark="m001", leader_beat=vb, location=[125.0, 350.0, 15.0], save=True)
say("attacker placed by hand: mark %s beat %s" % (pa["mark_name"], pa["beat_name"]))
console("Theatre.Route.Take.Refresh")
pv_v = show("VICTIM", victim)
pv_a = show("ATTACKER", attacker)

derived = None
for src in (pv_a, pv_v):
    for _m, _b, p in (pair_rows(src) if src else []):
        if p.get("derived_attacker"):
            derived = p["derived_attacker"]
            break
    if derived:
        break
verdict("preview gives a derived attacker pose", derived is not None, json.dumps(derived))
if derived:
    call("animlib.place_route_pair_attacker", stage_path=S, shot=SH, take_path=attacker, leader_take_path=victim,
         leader_mark="m001", leader_beat=vb, location=derived["location"], mark_name=pa["mark_name"], save=True)
    say("re-placed at derived %s" % [round(c, 1) for c in derived["location"]])
    pv_a2 = show("ATTACKER (re-placed)", attacker)
    rows = pair_rows(pv_a2) if pv_a2 else []
    st = rows[0][2].get("status") if rows else None
    verdict("re-placed attacker is not stale", bool(rows) and "PAIR_MARK_STALE" not in (rows[0][2].get("message") or ""),
            "status %s" % st)
console("Theatre.Route.PreviewSolve " + victim)
console("Theatre.Route.PreviewSolve " + attacker)
say("FIGHT PREVIEW DONE")
