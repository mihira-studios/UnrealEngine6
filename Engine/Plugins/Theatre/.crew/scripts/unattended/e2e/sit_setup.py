"""Unattended sit test setup (2026-11-11), cor sc_02 sh003 (the agent's own shot). IN MEMORY ONLY for the stage: a 60x60x45 cm kit cube
'sitbench' is placed under the chosen character's GOAL (master, never saved), a sit place on it (direction file, save=False) facing the
previous mark, and a sitOn beat appended to the GOAL (route file, save=False). Writes the handles to sit_state.json for sit_cleanup.py
and the bake console line to sit_bake_cmd.txt. Prints [e2e] lines."""
import json
import math
import os
import sys

sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import test_target as tt  # noqa: E402

from theatre_py.python.querylib.list_route_takes import list_route_takes  # noqa: E402
from theatre_py.python.querylib.get_route_take import get_route_take  # noqa: E402
from theatre_py.python.stagelib.create_place import create_place  # noqa: E402
from theatre_py.python.animlib.add_route_beat import add_route_beat  # noqa: E402
from theatre_py.python.utils.usd_utils import get_stage  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
STATE = os.path.join(HERE, "sit_state.json")
SEAT_CM = 45.0
PREFER = ("Bro_1", "paler_1", "trailer_1", "scaler_1")


def log(msg):
    print(f"[e2e] sit_setup: {msg}")


def main():
    S, SHOT = tt.STAGE, tt.SHOT
    from theatre_py.python.stagelib.ensure_direction_arc import ensure_direction_arc
    try:
        log(f"ensure_direction_arc: {ensure_direction_arc(S, SHOT)}")
    except Exception as e:
        log(f"ensure_direction_arc: {e!r}")
    takes = list_route_takes(S, SHOT)["takes"]
    chosen = None
    for name in PREFER:
        for t in takes:
            if str(t.get("prim_path", "")).rsplit("/", 1)[-1] != name:
                continue
            v = get_route_take(S, SHOT, t["take_path"])
            marks = v.get("marks") or []
            if len(marks) >= 2 and all(b.get("kind") != "sitOn" for m in marks for b in (m.get("beats") or []))\
                    and marks[-1].get("location"):
                chosen = (t, marks)
                break
        if chosen:
            break
    if not chosen:
        log("FAIL no character take with >= 2 marks in " + SHOT + ": " + json.dumps(
            [(t.get("prim_path"), t.get("display_name"), t.get("body"), t.get("take_path")) for t in takes])[:1500])
        return
    t, marks = chosen
    goal, prev = marks[-1], marks[-2]
    L, P = goal["location"], prev["location"]
    dx, dy = P[0] - L[0], P[1] - L[1]
    n = math.hypot(dx, dy) or 1.0
    facing = [dx / n, dy / n, 0.0]
    log(f"take {t['take_path']} ({t.get('display_name')}) goal {goal['name']} at {[round(x, 1) for x in L]}, "
        f"prev {prev['name']} at {[round(x, 1) for x in P]}, beats on goal {[b['kind'] for b in goal.get('beats') or []]}")

    stage = get_stage(S)
    scope = f"/world/{os.environ.get('MVL_SCOPE', 'sc_02')}/prp"
    # A plain UsdGeom.Cube in the SESSION layer: never saved, no kit / dprim pipeline. Size 1 (centred), so translate = the box centre.
    from pxr import Usd, UsdGeom, Gf
    from theatre_py.python.utils.usd_conversion_utils import ue_loc_to_usd, ue_scale_to_usd
    bench = f"{scope}/e2e_sitbench"
    mpu_cm = UsdGeom.GetStageMetersPerUnit(stage) * 100.0
    with Usd.EditContext(stage, stage.GetSessionLayer()):
        cube = UsdGeom.Cube.Define(stage, bench)
        cube.CreateSizeAttr(1.0)
        xf = UsdGeom.Xformable(cube)
        xf.ClearXformOpOrder()
        xf.AddTranslateOp().Set(Gf.Vec3d(*ue_loc_to_usd([L[0], L[1], L[2] + SEAT_CM / 2.0], stage)))
        xf.AddScaleOp().Set(Gf.Vec3f(*ue_scale_to_usd([60.0 / mpu_cm, 60.0 / mpu_cm, SEAT_CM / mpu_cm], stage)))
    import unreal
    unreal.SystemLibrary.execute_console_command(None, "Theatre.Stage.ApplyComplexAsSimple")
    log(f"bench {bench} 60x60x{SEAT_CM:.0f} cm at the goal (in memory, never saved)")

    # 2026-11-11: what the tray's "Pick the seat" submits - ONE manual edit, the click point on the seat's top, facing defaulted.
    from theatre_py.python.animlib.apply_manual_route_edit import apply_manual_route_edit
    r = apply_manual_route_edit(S, SHOT, cmd="animlib.add_route_sit",
                                kwargs={"take_path": t["take_path"], "mark_name": goal["name"], "anchor_prim_path": bench,
                                        "location": [L[0] + 3.0, L[1] + 4.0, L[2] + SEAT_CM]})
    res = r["result"]
    pid = res["place_id"]
    beat = [{"name": res["beat_name"]}]
    log(f"add_route_sit: place {pid} created={res['place_created']} slot {res['place_slot']} beat {res['beat_name']}; "
        f"layers {[l['kind'] for l in r['layers']]} unsaved {r['unsaved']}")
    json.dump({"take_path": t["take_path"], "mark": goal["name"], "beat": beat[-1]["name"] if beat else None,
               "place_id": pid, "bench": bench}, open(STATE, "w"), indent=1)
    log("OK state written")


try:
    main()
except Exception as e:  # never SystemExit; the driver greps [e2e]
    import traceback
    log("FAIL " + repr(e))
    traceback.print_exc()
