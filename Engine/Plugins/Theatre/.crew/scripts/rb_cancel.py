# Route bake test 4 (2026-10-12): cancelling a Route bake writes nothing. ONE paste, ~10 s:
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/rb_cancel.py"
# A: bake + cancel in the same call (before the proxy spawns). B: a new bake, cancelled ~6 s (wall) later from a Slate tick -
# in the 5.5 s pre-roll or in run 0, the log line before the END says which. Uses the beat-playback take (made if missing).
import sys, time
sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import importlib, rb_lib
importlib.reload(rb_lib)
from rb_lib import *

CANCEL_AFTER_WALL_SECONDS = 6.0

view = find_take([[], ["turn", "idle", "turn"], ["turn"]])
if not view:
    view = make_take([
        (500.0, 0.0, [dict(kind="turn", turn_degrees=90.0), dict(kind="idle", duration_seconds=2.0), dict(kind="turn", turn_degrees=-90.0)]),
        (500.0, 400.0, [dict(kind="turn", face_direction=[-1.0, 0.0, 0.0])]),
    ])
tp = view["take_path"]
print("take", tp)
before = dict(files=snapshot_files(), dirs=artifact_dirs(), bake=view.get("bake"))


def proxies():
    return [a.get_name() for a in unreal.EditorLevelLibrary.get_all_level_actors() if "CharacterProxy" in a.get_class().get_name()]


def check(label):
    lines = log_lines()
    sec = bake_section(lines, tp)
    end = next((line for line in reversed(sec) if "=== Route.Bake END" in line), "")
    where = [line for line in sec if "[run " in line or "stored pre-roll" in line or "t=0 (after" in line]
    print(f"--- {label}")
    print("  last progress line before the cancel:", where[-1].split("LogTheatreGenAnimBake: ")[-1].strip() if where else "(none: before the spawn)")
    print("  log:", end.split("LogTheatreGenAnimBake: ")[-1].strip() if end else "(no END line)")
    after = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=tp)
    added, changed = diff_files(before["files"], snapshot_files())
    ok = verdict("END FAILED ... cancelled ... nothing written", "END FAILED" in end and "cancelled" in end and "nothing written" in end)
    ok &= verdict("fixed time step restored", any("fixed time step restored" in line for line in sec))
    ok &= verdict("nothing written under the shot folder", not added and not changed, f"added {added[:3]} changed {changed[:3]}")
    ok &= verdict("no new artifact version folder", artifact_dirs() == before["dirs"])
    ok &= verdict("bake record unchanged", after.get("bake") == before["bake"])
    ok &= verdict("no proxy left in the world", not proxies(), str(proxies()))
    return ok


# ---- A: start + cancel in the same call
console("Theatre.Route.Bake " + tp)
console("Theatre.Route.Bake.Cancel")
results = [check("A: cancelled at once (before the spawn)")]

# ---- B: start on the next Slate tick, cancel CANCEL_AFTER_WALL_SECONDS later
state = {"t0": None, "handle": None}


def _tick(_dt):
    if state["t0"] is None:
        console("Theatre.Route.Bake " + tp)
        state["t0"] = time.time()
        return
    if time.time() - state["t0"] < CANCEL_AFTER_WALL_SECONDS:
        return
    unreal.unregister_slate_post_tick_callback(state["handle"])
    console("Theatre.Route.Bake.Cancel")
    results.append(check(f"B: cancelled {CANCEL_AFTER_WALL_SECONDS:.0f} s (wall) into the bake"))
    print("=== OVERALL", "PASS" if all(results) else "FAIL")


state["handle"] = unreal.register_slate_post_tick_callback(_tick)
print(f"B scheduled: the bake starts next frame and is cancelled {CANCEL_AFTER_WALL_SECONDS:.0f} s later; its result prints then.")
