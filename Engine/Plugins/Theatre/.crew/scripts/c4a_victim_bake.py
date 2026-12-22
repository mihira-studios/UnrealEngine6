# Doc 95 C4a - the VICTIM bake (2026-10-25). Makes (or reuses) this script's one-mark victim take on paler_1:
#     m001 (START) = [idle 3 s, paired victim takedown from behind, standing]
# and starts its Route bake with verify. Check it when "=== Route.Bake END" is in the log: c4a_victim_check.py.
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/c4a_victim_bake.py"
#                py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/c4a_victim_bake.py" new     (always a fresh take)
# Shot: test_target.SHOT (enter it first). Writes the route file (the new take) and, through the bake, the artifact, the records, the lay.
import sys
sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import importlib, rb_lib  # noqa: E401
importlib.reload(rb_lib)
from rb_lib import *  # noqa: F401,F403

SIGNATURE = [["idle", "paired"]]
fresh = len(sys.argv) > 1 and sys.argv[1] == "new"

view = None if fresh else find_take(SIGNATURE)  # noqa: F405
made = view is None
if made:
    t = call("animlib.create_route_take", stage_path=S, shot=SH, prim_path=P, save=True)  # noqa: F405
    tp = t["take_path"]
    call("animlib.add_route_beat", stage_path=S, shot=SH, take_path=tp, mark_name="m001", kind="idle", duration_seconds=3.0)  # noqa: F405
    call("animlib.add_route_beat", stage_path=S, shot=SH, take_path=tp, mark_name="m001", kind="paired", pair_role="victim",  # noqa: F405
         pair_kind="takedown", pair_direction="back", pair_entry="stand")
    view = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=tp)  # noqa: F405
tp = view["take_path"]
beat = view["marks"][0]["beats"][-1]
pair = beat.get("pair") or {}
print(("made take " if made else "reusing this script's take ") + tp, "| state", view["state"], "| bakeable", view["bakeable"],
      "| takedown", beat["name"], "clip", (pair.get("clip") or {}).get("id"), "status", pair.get("status"))
if not view["bakeable"]:
    print("  NOT bakeable:", [p.get("code") + ": " + str(p.get("detail") or p.get("message")) for p in view.get("problems", [])])
    raise RuntimeError("the victim take is not bakeable - see the line above; nothing baked")
console("Theatre.Route.Bake " + tp + " verify")  # noqa: F405
print("bake started (see the log). When '=== Route.Bake END' appears, run c4a_victim_check.py")
