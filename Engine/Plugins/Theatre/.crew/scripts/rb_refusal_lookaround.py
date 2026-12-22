# RETIRED 2026-10-13 (doc 84): a look-around now BAKES (in-place overlay montage), so this refusal test no longer applies - running it
# would bake its take. The look-around test is lb_lookaround_bake.py / lb_lookaround_check.py. Kept for the record; exits at once.
raise SystemExit("rb_refusal_lookaround.py is retired: lookAround bakes now - use lb_lookaround_bake.py + lb_lookaround_check.py")

# Route bake test 3 (2026-10-12): a take with a lookAround beat is REFUSED before anything happens, and nothing is written.
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/rb_refusal_lookaround.py"
# Makes (first run only) a take on paler_1: START -> STOP with [idle 1 s, lookAround 2 s] -> GOAL. The refusal is synchronous, so
# this one script runs the bake command and checks the result.
import sys
sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import importlib, rb_lib
importlib.reload(rb_lib)
from rb_lib import *

view = find_take([[], ["idle", "lookAround"], []])
if not view:
    view = make_take([(400.0, 0.0, [dict(kind="idle", duration_seconds=1.0), dict(kind="lookAround", duration_seconds=2.0)]),
                      (400.0, 300.0, [])])
    print("made take", view["take_path"])
tp = view["take_path"]
stop = view["marks"][1]
print("take", tp, "| stop", stop["name"], [(b["name"], b["kind"]) for b in stop["beats"]])

before_files, before_dirs, before_bake = snapshot_files(), artifact_dirs(), view.get("bake")
console("Theatre.Route.Bake " + tp + " verify")
lines = log_lines()
refused = [line for line in lines if "=== Route.Bake REFUSED:" in line]
last = refused[-1].split("LogTheatreGenAnimBake: ")[-1].strip() if refused else ""
print("  log:", last or "(no REFUSED line)")
look = next(b["name"] for b in stop["beats"] if b["kind"] == "lookAround")
ok = verdict("REFUSED, naming the mark and the lookAround beat", bool(last) and f"mark {stop['name']} beat {look} (lookAround)" in last and "montage" in last)
ok &= verdict("no Route.Bake BEGIN for this take (refused before the session)", not bake_section(lines, tp))
after = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=tp)
added, changed = diff_files(before_files, snapshot_files())
ok &= verdict("nothing written under the shot folder", not added and not changed, f"added {added[:3]} changed {changed[:3]}")
ok &= verdict("no artifact version folder created", artifact_dirs() == before_dirs)
ok &= verdict("bake record unchanged", after.get("bake") == before_bake, f"state {after['state']}")
print("=== OVERALL", "PASS" if ok else "FAIL")
