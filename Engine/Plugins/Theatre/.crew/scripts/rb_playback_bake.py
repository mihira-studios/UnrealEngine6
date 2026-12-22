# Route bake test 2a (2026-10-12): make (or reuse) the beat-playback take on paler_1 and START its bake with verify.
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/rb_playback_bake.py"
# The take: START at paler_1 -> STOP 500 cm along +X with [turn +90, idle 2 s, turn -90] -> GOAL 400 cm along +Y with a
# face-direction turn to -X. Writes the route file once (first run only); the bake writes the artifact, the records and the lay.
# Check it when "=== Route.Bake END" is in the log:  py ".../rb_playback_check.py"
import sys
sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import importlib, rb_lib
importlib.reload(rb_lib)
from rb_lib import *

SIGNATURE = [[], ["turn", "idle", "turn"], ["turn"]]
view = find_take(SIGNATURE)
if view:
    print("reusing this script's take", view["take_path"], "state", view["state"])
else:
    view = make_take([
        (500.0, 0.0, [dict(kind="turn", turn_degrees=90.0), dict(kind="idle", duration_seconds=2.0), dict(kind="turn", turn_degrees=-90.0)]),
        (500.0, 400.0, [dict(kind="turn", face_direction=[-1.0, 0.0, 0.0])]),
    ])
    print("made take", view["take_path"])
for m in view["marks"]:
    print("  ", m["name"], m["kind"], [round(c, 1) for c in m["location"]], [(b["name"], b["kind"]) for b in m["beats"]])
print("shot frames", view["shot_start_frame"], "..", view.get("shot_end_frame"))
console("Theatre.Route.Bake " + view["take_path"] + " verify")
print("bake started (see the log). When '=== Route.Bake END' appears, run rb_playback_check.py")
