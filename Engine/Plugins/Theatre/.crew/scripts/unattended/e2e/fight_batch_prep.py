# Play / Record with a takedown pair (main agent 2026-10-25): lengthen the victim's idle 3.0 -> 3.5 s (victim dirty; the attacker's
# victim clip start moves), select both actors so choreoGRAPH's cast is exactly them. Then the plan runs Play and Record.
import sys, os, json
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import importlib, e2e_lib
importlib.reload(e2e_lib)
from e2e_lib import *  # noqa

takes = call("querylib.list_route_takes", stage_path=S, shot=SH)["takes"]


def find(prim, pred):
    for t in takes:
        if t.get("prim_path") != prim:
            continue
        v = take(t["take_path"])
        if pred(v):
            return v
    return None


victim = find("/world/sc_02/chr/paler_1", lambda v: [[b.get("kind") for b in m.get("beats", [])] for m in v["marks"]] == [["idle", "paired"]])
attacker = find("/world/sc_02/chr/trailer_1", lambda v: v["marks"] and (v["marks"][-1].get("beats") or [{}])[-1].get("kind") == "paired")
say("victim %s (%s) attacker %s (%s)" % (victim and victim["take_path"], victim and victim["state"], attacker and attacker["take_path"],
                                       attacker and attacker["state"]))
idle = victim["marks"][0]["beats"][0]["name"]
cur = victim["marks"][0]["beats"][0].get("duration_seconds")
new = 4.0 if abs((cur or 0) - 3.5) < 1e-6 else 3.5   # toggle so the victim is always dirty
say("victim idle %s -> %s s" % (cur, new))
call("animlib.set_route_beat", stage_path=S, shot=SH, take_path=victim["take_path"], mark_name="m001", beat_name=idle,
     duration_seconds=new, save=True)
console("Theatre.Route.Take.Refresh")
st = {"victim": victim["take_path"], "attacker": attacker["take_path"]}
with open(os.path.join(HERE, "fight_batch_state.json"), "w") as f:
    json.dump(st, f)
for k, tp in st.items():
    v = take(tp)
    say("%s now %s %s" % (k, v.get("state"), v.get("stale_reasons")))

stage_actor = next(iter(unreal.GameplayStatics.get_all_actors_of_class(unreal.EditorLevelLibrary.get_editor_world(), unreal.UsdStageActor)), None)
actors = [c.get_owner() for c in (stage_actor.get_generated_component(p) for p in ("/world/sc_02/chr/paler_1", "/world/sc_02/chr/trailer_1")) if c]
unreal.get_editor_subsystem(unreal.EditorActorSubsystem).set_selected_level_actors(actors)
verdict("fight batch prep: both takes found, 2 actors selected", bool(victim and attacker) and len(actors) == 2)
