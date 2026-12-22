# X5 (doc 89a, slice X5): make (or reuse) a traversal take on paler_1 in cor sc_02 <test_target.SHOT> and START its Route bake with verify.
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/x5_vault_bake.py" mantle
#                py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/x5_vault_bake.py" vault
# mantle: START -> STOP (idle 1 s) in front of /world/sc_02/prp/dirtester_1 -> GOAL ON TOP of it, no event (automatic mantle / climb).
# vault : START -> O on the box with a STORED pinned vault -> GOAL 300 cm past the box.
# Writes the route file once (first run only); the bake writes the artifact, the records and the lay. One bake at a time.
# Check it when "=== Route.Bake END" is in the log:  py ".../x5_vault_check.py" mantle|vault
import sys
sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import importlib, x5_lib  # noqa: E401
importlib.reload(x5_lib)
from x5_lib import *  # noqa: F401,F403

which = which_arg()
lo, hi = box_bounds()
cx = (lo[0] + hi[0]) / 2
top = hi[2]
print(f"=== X5 {which}: {OBST} min {[round(c, 1) for c in lo]} max {[round(c, 1) for c in hi]} (top {top:.1f}, {hi[0]-lo[0]:.0f} x {hi[1]-lo[1]:.0f} x {hi[2]-lo[2]:.0f} cm)")

view = find(which, top)
if view:
    print("reusing this script's", which, "take", view["take_path"], "state", view["state"])
else:
    t = call("animlib.create_route_take", stage_path=S, shot=SH, prim_path=P, save=True)
    tp = t["take_path"]
    sx, sy, sz = t["marks"][0]["location"]
    oy = min(max(sy, lo[1] + 60.0), hi[1] - 60.0)   # keep the crossing off the face's ends (agent radius + margin)
    if which == "mantle":
        stop = call("animlib.add_route_mark", stage_path=S, shot=SH, take_path=tp, location=[lo[0] - 250.0, oy, sz])["mark_name"]
        call("animlib.add_route_beat", stage_path=S, shot=SH, take_path=tp, mark_name=stop, kind="idle", duration_seconds=1.0)
        call("animlib.add_route_mark", stage_path=S, shot=SH, take_path=tp, location=[cx, oy, top])   # GOAL ON TOP, nothing stored
    else:
        o = [cx, oy, top]
        m2 = call("animlib.add_route_mark", stage_path=S, shot=SH, take_path=tp, location=o)["mark_name"]
        call("animlib.add_route_mark", stage_path=S, shot=SH, take_path=tp, location=[hi[0] + 300.0, oy, sz])
        # The tray writes the pin from TheatreRouteCrossing; here a square-on +X guess, re-pinned from the preview below if stale.
        call("animlib.add_route_event", stage_path=S, shot=SH, take_path=tp, mark_name=m2, kind="vault", obstacle_path=OBST,
             cross_point=o, cross_direction=[1.0, 0.0, 0.0])
    view = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=tp)
    print("made", which, "take", tp)

res = repin_if_stale(view, preview(view["take_path"]))
view = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=view["take_path"])
for m in view["marks"]:
    print("  ", m["name"], m["kind"], [round(c, 1) for c in m["location"]], [(b["name"], b["kind"]) for b in m["beats"]],
          [(e["name"], e["kind"]) for e in m.get("events", [])])
for tr in res.get("traversals") or []:
    print(f"  preview traversal [{tr['source']}] {tr['kind']} -> {tr['class']}: used={tr['used']} {tr['code']} {tr['reason']} | clip {tr['clip']}"
          f" | take-off {tr['take_off_seconds']} s, landing {tr['landing_seconds']} s")
if not res.get("ok"):
    print("  the preview failed:", res.get("failed_stage"), res.get("message"), "- the bake will refuse the same way")
print("shot frames", view["shot_start_frame"], "..", view.get("shot_end_frame"), "| state", view["state"], "| bakeable", view["bakeable"])
console("Theatre.Route.Bake " + view["take_path"] + " verify")
print(f"bake started (see the log). When '=== Route.Bake END' appears, run x5_vault_check.py {which}")
