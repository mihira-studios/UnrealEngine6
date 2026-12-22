# Look-around Route bake (doc 84, 2026-10-13): make (or reuse) the paler_1 take START -> STOP [lookAround] -> GOAL, set which clip
# the look-around plays, and START its bake with verify. Check it when "=== Route.Bake END" is in the log: lb_lookaround_check.py.
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lb_lookaround_bake.py"          (default clip)
#                py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lb_lookaround_bake.py" variant  (variant override)
# default: clears the beat's variant -> the bake must play the FIRST lookAround clip of Content/Direction/beat_clips.json.
# variant: sets the beat's variant to the asset name of another listed clip (the first one that resolves, probed READ-ONLY through
#          the preview first) -> the bake must play THAT clip. Writes the route file (the variant) and, through the bake, the artifact,
#          the records and the lay.
import sys
sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import importlib, lb_lib
importlib.reload(lb_lib)
from lb_lib import *

phase = sys.argv[1] if len(sys.argv) > 1 else "default"
if phase not in ("default", "variant"):
    raise SystemExit("usage: lb_lookaround_bake.py [default|variant]")

view, made = the_take()
tp = view["take_path"]
stop, beat = look_beat(view)
print(("made take " if made else "reusing this script's take ") + tp, "| state", view["state"], "| stop", stop["name"], "beat", beat["name"],
      "| variant now", repr(beat.get("variant")))

if phase == "default":
    if beat.get("variant"):
        call("animlib.set_route_beat", stage_path=S, shot=SH, take_path=tp, mark_name=stop["name"], beat_name=beat["name"],
             clear=["variant"], save=True)
        print("  cleared the variant")
else:
    # Probe the other listed clips READ-ONLY (the preview runs the same resolver as the bake) and pin the first one that resolves.
    chosen = None
    for clip in listed_clips()[1:]:
        marks = [dict(m) for m in view["marks"]]
        marks[1] = dict(marks[1], beats=[dict(b, variant=asset_name(clip)) if b["name"] == beat["name"] else b for b in marks[1]["beats"]])
        probe = call("querylib.preview_route_solve", stage_path=S, shot=SH, prim_path=P, marks=marks)
        pb = next((b for b in probe.get("marks", [{}] * 2)[1].get("beats", []) if b["name"] == beat["name"]), {}) if probe.get("ok") else {}
        print("  probe", asset_name(clip), "->", pb.get("clip") or ("refused: " + str(pb.get("reason") or probe.get("message"))))
        if pb.get("clip") == clip:
            chosen = clip
            break
    if not chosen:
        raise SystemExit("no other listed lookAround clip resolves - see the probe lines; nothing written")
    call("animlib.set_route_beat", stage_path=S, shot=SH, take_path=tp, mark_name=stop["name"], beat_name=beat["name"],
         variant=asset_name(chosen), save=True)
    print("  variant set to", asset_name(chosen), "->", chosen)

view = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=tp)
stop, beat = look_beat(view)
print("  beat", beat["name"], "variant", repr(beat.get("variant")), "-> expected clip", expected_clip(beat.get("variant")))
console("Theatre.Route.Bake " + tp + " verify")
print("bake started (see the log). When '=== Route.Bake END' appears, run lb_lookaround_check.py")
