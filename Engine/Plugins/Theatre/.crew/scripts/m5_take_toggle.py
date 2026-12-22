# M5 camera takes (doc 87), live check on the TEST SHOT (test_target.py: cor sc_02 sh002). Enter that shot first.
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/m5_take_toggle.py"
# Needs the Theatre module rebuilt with UTheatreCameraTakeLibrary::SetCameraTakeActive / GetCurrentShotContextRefusal.
#
# 1. prints querylib.get_shot_layer_context
# 2. SETS UP, on camera /world/sc_02/cameras/cam_m5_test (never cam_sc_02): a REGISTERED niepce take
#    (build_camera_move on the first run; author + register on a rerun) and an UNREGISTERED one (author only).
#    Both stay on disk in the test shot.
# 3. lists the camera's sublayered takes (expects the unregistered one strongest, then the registered one)
# 4. SetCameraTakeActive on the UNREGISTERED take -> refused, nothing changed
# 5. SetCameraTakeActive OFF then ON on the registered take, reading back after each that the timeline row
#    (bIsTakeActive) and the layout (lay.subLayerPaths) agree
# 6. restores the sublayer order captured after setup (re-activation put the registered take at index 0; the
#    unregistered one is removed and re-added at 0 from Python -- the weakest-first rollback rule) and checks it.
import base64, json, sys, importlib  # noqa: E401
import unreal
from scripts.theatre_dispatch import theatre_dispatch

sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import test_target  # noqa: E402
importlib.reload(test_target)
from theatre_py.python.utils import ue_bridge  # noqa: E402
importlib.reload(ue_bridge)

STAGE, SHOT = test_target.STAGE, test_target.SHOT
CAM_NAME = "cam_m5_test"
CAM = "/world/sc_02/cameras/" + CAM_NAME


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


def row_active(take_path):
    """bIsTakeActive of the registered take on CAM with this file (what the timeline row draws), or None."""
    shot = unreal.get_editor_subsystem(unreal.TheatreTimeline).get_current_shot()
    want = take_path.replace("\\", "/").lower()
    for take in shot.get_editor_property("CameraTakes") or []:
        if take and take.get_editor_property("TakeFilePath").replace("\\", "/").lower() == want:
            return bool(take.get_editor_property("bIsTakeActive"))
    return None


def lay_index(layout, take_path):
    for t in call("querylib.list_sublayered_takes_for_prim", layout_layer_path=layout, prim_path=CAM):
        if t["take_path"].lower() == take_path.replace("\\", "/").lower():
            return t["index"]
    return None


def check(label, take_path, want_active):
    row, idx = row_active(take_path), lay_index(ctx["layout_layer_path"], take_path)
    ok = row is want_active and (idx is not None) is want_active
    print("%s: row=%s lay_index=%s -> %s" % (label, row, idx, "OK" if ok else "MISMATCH"))
    return ok


results = {}
ctx = call("querylib.get_shot_layer_context", stage_path=STAGE)
print("get_shot_layer_context:", json.dumps(ctx, indent=1))
if ctx["shot"] != SHOT:
    raise SystemExit("entered shot is %r, the test shot is %r: enter %s first" % (ctx["shot"], SHOT, SHOT))
results["edit_target_is_shot_edits"] = ctx["edit_target_is_shot_edits"]

# --- 2. setup ---------------------------------------------------------------------------------------------------
from theatre_py.python.utils.usd_utils import get_stage  # noqa: E402
s0 = ctx["start_frame"]
fps = float(get_stage(STAGE).GetTimeCodesPerSecond())
end = min(s0 + 24, ctx["end_frame"])
samples = [{"frame": s0, "position": [0.0, -600.0, 170.0], "aim": [0.0, 0.0, 120.0], "focal_mm": 35.0,
            "focus_distance_cm": 600.0},
           {"frame": end, "position": [150.0, -550.0, 170.0], "aim": [0.0, 0.0, 120.0], "focal_mm": 35.0,
            "focus_distance_cm": 570.0}]
if not get_stage(STAGE).GetPrimAtPath(CAM):
    built = call("animlib.build_camera_move", stage_path=STAGE, cam_name=CAM_NAME, samples=samples, fps=fps,
                 horizontal_aperture_mm=36.0, vertical_aperture_mm=24.0, shot=SHOT)
    registered = built["take_path"]
else:
    t = call("animlib.author_camera_move_take", stage_path=STAGE, layout_layer_path=ctx["layout_layer_path"],
             prim_path=CAM, samples=samples, fps=fps, shot_frames=[ctx["start_frame"], ctx["end_frame"]])
    call("animlib.register_camera_take", shot=SHOT, prim_path=CAM, take_path=t["take_path"],
         start_frame=t["frames"][0], end_frame=t["frames"][1])
    registered = t["take_path"]
unregistered = call("animlib.author_camera_move_take", stage_path=STAGE, layout_layer_path=ctx["layout_layer_path"],
                    prim_path=CAM, samples=samples, fps=fps,
                    shot_frames=[ctx["start_frame"], ctx["end_frame"]])["take_path"]
print("registered take:  ", registered)
print("unregistered take:", unregistered)

# --- 3. list ----------------------------------------------------------------------------------------------------
listed = call("querylib.list_sublayered_takes_for_prim", layout_layer_path=ctx["layout_layer_path"], prim_path=CAM)
print("list_sublayered_takes_for_prim:", json.dumps(listed, indent=1))
original = [t["take_path"].lower() for t in listed]
results["list_strongest_first"] = (len(listed) >= 2 and original[0] == unregistered.replace("\\", "/").lower()
                                   and original[1] == registered.replace("\\", "/").lower())
results["setup_agrees"] = check("after setup, registered", registered, True)

# --- 4. unregistered -> refused ---------------------------------------------------------------------------------
r = ue_bridge.set_camera_take_active(SHOT, CAM, unregistered, False)
print("SetCameraTakeActive(unregistered, off):", r)
results["unregistered_refused"] = (not r["applied"] and "not a take registered" in r["message"]
                                   and lay_index(ctx["layout_layer_path"], unregistered) == 0)

# --- 5. off, then on --------------------------------------------------------------------------------------------
r = call("animlib.set_camera_take_active", shot=SHOT, prim_path=CAM, take_path=registered, active=False)
print("off:", r)
results["off_applied"] = r["applied"] is True
results["off_agrees"] = check("after OFF", registered, False)
r = call("animlib.set_camera_take_active", shot=SHOT, prim_path=CAM, take_path=registered, active=True)
print("on:", r)
results["on_applied"] = r["applied"] is True
results["on_agrees"] = check("after ON", registered, True)

# --- 6. restore the post-setup order ----------------------------------------------------------------------------
call("animlib.remove_camera_take_sublayer", layout_layer_path=ctx["layout_layer_path"], take_file_path=unregistered)
call("animlib.activate_take", layout_layer_path=ctx["layout_layer_path"], take_file_path=unregistered)
final = [t["take_path"].lower() for t in call("querylib.list_sublayered_takes_for_prim",
                                               layout_layer_path=ctx["layout_layer_path"], prim_path=CAM)]
results["order_restored"] = final == original
results["restored_agrees"] = check("after restore", registered, True)

print("\nM5 RESULTS:", json.dumps(results))
print("M5 ALL OK" if all(results.values()) else "M5 FAILED: " + ", ".join(k for k, v in results.items() if not v))
