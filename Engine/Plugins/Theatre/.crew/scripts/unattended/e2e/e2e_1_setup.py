# Step 1: per character, the take the tray would show (list_blocking_cast default_take; created when there is none), reset to a
# lone START side by side; then select their actors so choreoGRAPH seeds its cast. Re-runnable on the same shot.
# (2026-10-25 run 2: activating a never-recorded take is refused, so with two unrecorded takes the tray picks one by its own
# rule - the test must use THAT take, not a new one.)
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import importlib, e2e_lib
importlib.reload(e2e_lib)
from e2e_lib import *  # noqa

cast = call("querylib.list_blocking_cast", stage_path=S, shot=SH)
by_name = {c["name"]: c for c in cast["characters"]}
say("cast on %s: %s (refused %s)" % (SH, sorted(by_name), [r["name"] for r in cast.get("refused", [])]))
st = {"members": [], "rows_built": 0}
for i, n in enumerate(NAMES):
    c = by_name.get(n)
    if not c:
        verdict("character %s in cast" % n, False)
        continue
    start = [125.0 + 100.0 * i, 450.0, 15.0]
    tp = c.get("default_take")
    if not tp:
        tp = call("animlib.create_route_take", stage_path=S, shot=SH, prim_path=c["prim_path"], start_location=start,
                  save=True)["take_path"]
    v = take(tp)
    for mk in reversed(v["marks"][1:]):
        call("animlib.remove_route_mark", stage_path=S, shot=SH, take_path=tp, mark_name=mk["name"], save=True)
    call("animlib.set_route_mark", stage_path=S, shot=SH, take_path=tp, mark_name=v["marks"][0]["name"], location=start,
         save=True)
    st["members"].append({"name": n, "prim": c["prim_path"], "take": tp, "start": start, "forward": c["facing"]["forward"]})
    say("%s take %s reset to START %s (had %d marks)" % (n, tp, start, len(v["marks"])))
save(st)
console("Theatre.Route.Take.Refresh")

# Select the three actors (choreoGRAPH seeds its cast from the selection at Enter).
stage_actor = None
for a in unreal.GameplayStatics.get_all_actors_of_class(unreal.EditorLevelLibrary.get_editor_world(), unreal.UsdStageActor):
    stage_actor = a
    break
actors = []
if stage_actor:
    for m in st["members"]:
        comp = stage_actor.get_generated_component(m["prim"])
        if comp:
            actors.append(comp.get_owner())
unreal.get_editor_subsystem(unreal.EditorActorSubsystem).set_selected_level_actors(actors)
verdict("setup: 3 takes and 3 actors selected", len(st["members"]) == 3 and len(actors) == 3,
        "takes %d actors %d" % (len(st["members"]), len(actors)))
