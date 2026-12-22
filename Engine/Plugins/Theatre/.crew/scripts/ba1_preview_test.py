# BA1 solve-preview test (2026-10-12). Run in the UE editor with cor sc_02 <test_target.SHOT> entered:
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/ba1_preview_test.py"
# Writes ONE real route file (a Route take on /world/sc_02/chr/paler_1); the previews themselves write nothing.
import base64, importlib, json
from scripts.theatre_dispatch import theatre_dispatch
import theatre_py.python.utils.ue_bridge as _ueb
importlib.reload(_ueb)  # pick up the 2026-10-12 return-shape fix without restarting the editor


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


S = "C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda"
import sys as _sys, importlib as _il  # noqa: E401
_sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import test_target as _tt  # noqa: E402
_il.reload(_tt)
SH = _tt.SHOT  # the test shot: set it in test_target.py
P = "/world/sc_02/chr/paler_1"

print("=== BA1 0. camera take must be REFUSED (characters only)")
takes = call("querylib.list_route_takes", stage_path=S, shot=SH)["takes"]
cams = [t for t in takes if t.get("body") == "camera"]
if cams:
    try:
        print("NOT REFUSED (bug):", call("querylib.preview_route_take_solve", stage_path=S, shot=SH, take_path=cams[0]["take_path"]))
    except Exception as e:
        print("EXPECTED REFUSAL:", e)
else:
    print("(no camera route take in this shot - skipped)")

print("=== BA1 1. character take on paler_1: 3 marks, idle 2 s + turn 90 at m2, run 3 s into m3")
def _is_ba1_take(view):
    # THIS script's take: exactly 3 marks, the 2nd carrying [idle, turn] - never another test's take on the same prim
    # (paler_1 also carries the Blocking-proposal test take, 4 marks, edited by hand).
    ms = view.get("marks", [])
    return len(ms) == 3 and [b.get("kind") for b in ms[1].get("beats", [])] == ["idle", "turn"]

mine = []
for t in takes:
    if t.get("prim_path") == P and t.get("body") == "character":
        view = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=t["take_path"])
        if _is_ba1_take(view):
            mine.append((t, view))
if mine:
    # A previous run of this script already made it: reuse, never stack a second take.
    tp = mine[0][0]["take_path"]
    x, y, z = mine[0][1]["marks"][0]["location"]
    print("reusing this script's existing take")
else:
    t = call("animlib.create_route_take", stage_path=S, shot=SH, prim_path=P, save=True)
    tp = t["take_path"]
    x, y, z = t["marks"][0]["location"]
    m2 = call("animlib.add_route_mark", stage_path=S, shot=SH, take_path=tp, location=[x + 500, y, z])["mark_name"]
    m3 = call("animlib.add_route_mark", stage_path=S, shot=SH, take_path=tp, location=[x + 500, y + 400, z])["mark_name"]
    call("animlib.set_route_mark", stage_path=S, shot=SH, take_path=tp, mark_name=m3, gait="run", travel_seconds=3.0)
    call("animlib.add_route_beat", stage_path=S, shot=SH, take_path=tp, mark_name=m2, kind="idle", duration_seconds=2.0)
    call("animlib.add_route_beat", stage_path=S, shot=SH, take_path=tp, mark_name=m2, kind="turn", turn_degrees=90)
print("take:", tp)

print("=== BA1 2a. preview the SAVED take")
res = call("querylib.preview_route_take_solve", stage_path=S, shot=SH, take_path=tp)
print(json.dumps({k: res.get(k) for k in ("ok", "failed_stage", "message", "predicted_total_seconds", "prediction_note")}, indent=1))
for m in res.get("marks", []):
    print(" ", m["name"], m["route_kind"], "arrive", m["predicted_arrive_seconds"], "leave", m["predicted_leave_seconds"],
          "hold", m["hold_seconds"], "caveats", m["arrive_caveats"], m["leave_caveats"],
          [(b["kind"], b["status"]) for b in m["beats"]])
    # doc 81 C2c: the shared beat schedule (arrive-relative; None = unknown until baked)
    for b in m["beats"]:
        print("      beat", b["name"], b["kind"], "offset_seconds", b["offset_seconds"], "duration_seconds", b["duration_seconds"],
              "timing", b["timing"], "facing_delta_after_deg", b["facing_delta_after_deg"])
_m2 = next((m for m in res.get("marks", []) if m["route_kind"] == "STOP"), None)
if _m2:
    ok = (abs(_m2["predicted_arrive_seconds"] - 4.048) < 0.01 and abs(_m2["predicted_leave_seconds"] - 6.798) < 0.01
          and abs(_m2["hold_seconds"] - 2.75) < 0.001
          and [(b["offset_seconds"], b["duration_seconds"]) for b in _m2["beats"]] == [(0.0, 2.0), (2.0, 0.75)])
    print("  BA1 vector (m002 arrive 4.048 / leave 6.798 / hold 2.75, beats idle 0+2.0, turn 2.0+0.75):", "PASS" if ok else "FAIL")
print("  driven points:", len(res.get("driven_polyline", [])), "| legs:", res.get("legs"))
print("  ignored:", res.get("ignored"), "| warnings:", res.get("warnings"), "| untimed_beats:", res.get("untimed_beats"))

print("=== BA1 2b. preview marks AS DATA (nothing saved; same marks minus the turn)")
marks = [{"name": "a", "location": [x, y, z]},
         {"name": "b", "location": [x + 500, y, z], "beats": [{"kind": "idle", "duration_seconds": 2.0}]},
         {"name": "c", "location": [x + 500, y + 400, z], "gait": "run", "travel_seconds": 3.0}]
res2 = call("querylib.preview_route_solve", stage_path=S, shot=SH, prim_path=P, marks=marks)
print("  ok", res2.get("ok"), "total", res2.get("predicted_total_seconds"),
      "| arrive/leave:", [(m["name"], m["predicted_arrive_seconds"], m["predicted_leave_seconds"]) for m in res2.get("marks", [])])

print("=== BA1 2c. second pass (doc 82): a face-direction turn at b, marks AS DATA (nothing saved)")
marks_fd = [{"name": "a", "location": [x, y, z]},
            {"name": "b", "location": [x + 500, y, z], "beats": [{"kind": "turn", "face_direction": [0.0, 1.0, 0.0]}]},
            {"name": "c", "location": [x + 500, y + 400, z], "gait": "run", "travel_seconds": 3.0}]
res3 = call("querylib.preview_route_solve", stage_path=S, shot=SH, prim_path=P, marks=marks_fd)
_b = next((m for m in res3.get("marks", []) if m["name"] == "b"), None) if res3.get("ok") else None
if _b:
    _t = _b["beats"][0]
    _arr = _b["arrival_yaw_deg"]
    print("  solve_passes", res3.get("solve_passes"), "| b arrival yaw", _arr, "departure yaw", _b["departure_yaw_deg"],
          "| turn", _t["timing"], _t["status"], "duration", _t["duration_seconds"], "| b arrive/leave",
          _b["predicted_arrive_seconds"], _b["predicted_leave_seconds"])
    _delta = None if _arr is None else ((90.0 - _arr + 180.0) % 360.0) - 180.0
    ok3 = (res3.get("solve_passes") == 2 and _t["timing"] == "timed" and _delta is not None
           and abs(_b["departure_yaw_deg"] - 90.0) < 0.01 and abs(_t["duration_seconds"] - abs(_delta) / res3["turn_rate_deg_s"]) < 1e-6
           and abs(_b["hold_seconds"] - _t["duration_seconds"]) < 1e-6)
    print("  second pass (2 solves, face-direction turn timed from the arrival heading, leaves facing +Y):", "PASS" if ok3 else "FAIL")
else:
    print("  second pass: preview failed:", res3.get("failed_stage"), res3.get("message"))

print("=== BA1 3. refusals (each must REFUSE or return ok:false - never a plausible time)")
for label, bad in (("hold_seconds on a character", [{"location": [x, y, z]}, {"location": [x + 9, y, z], "hold_seconds": 1.0}]),
                   ("leg_path direct", [{"location": [x, y, z]}, {"location": [x + 9, y, z], "leg_path": "direct"}])):
    try:
        r = call("querylib.preview_route_solve", stage_path=S, shot=SH, prim_path=P, marks=bad)
        print(" ", label, "->", "ok:false" if not r.get("ok") else "NOT REFUSED (bug)", r.get("failed_stage"), r.get("message"))
    except Exception as e:
        print(" ", label, "-> REFUSED:", e)

print("=== BA1 done. Console next:  Theatre.Route.PreviewSolve " + tp)
