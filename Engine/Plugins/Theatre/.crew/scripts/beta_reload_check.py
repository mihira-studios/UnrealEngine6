# Format-3 beta blocker 1, live check (2026-11-19): a take registered from Python shows on the open timeline at once and
# survives the editor's next save. On the TEST SHOT (test_target.py), on a cor sc_02 already upgraded to scene format 3.
# Enter that shot first, then:
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/beta_reload_check.py"
#   ... add  keep  at the end to stop after step 3 and look at the new take on the timeline (remove it by hand after).
# Needs the Theatre build with UTheatreSceneDataLibrary::ReloadShotSceneData.
#
# 1. refuses unless the sequence is format 3 with scene data read from its sidecar and writable
# 2. build_camera_move on camera cam_beta_reload (created if missing; never cam_sc_02): format-3 registration (sidecar
#    write) + editor re-read -> the take must be a timeline row, active, with a registry id
# 3. an EDITOR save of that shot (SetCameraTakeActive re-applies the current state -> UTheatreShots::SaveShot) -> the
#    registry must still hold the take (the save base fix) and the editor's row must still be there
# 4. cleanup: RemoveCameraTake -> the row goes, the registry drops it, its file is dismissed (stays on disk)
# Prints PASS / FAIL per step. The camera prim and the take file stay in the shot: the run sheet's undo block restores.
import base64, json, sys, importlib  # noqa: E401
import unreal
from scripts.theatre_dispatch import theatre_dispatch

sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import test_target  # noqa: E402
importlib.reload(test_target)
from theatre_py.python.utils import ue_bridge  # noqa: E402
importlib.reload(ue_bridge)

STAGE, SHOT = test_target.STAGE, test_target.SHOT
CAM_NAME = "cam_beta_reload"
CAM = "/world/sc_02/cameras/" + CAM_NAME
results = {}


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


def norm(path):
    return (path or "").replace("\\", "/").lower()


def row(take_path):
    """(bIsTakeActive) of the timeline row on CAM whose file is take_path, or None when there is no row."""
    shot = unreal.get_editor_subsystem(unreal.TheatreTimeline).get_current_shot()
    for take in shot.get_editor_property("CameraTakes") or []:
        if take and norm(take.get_editor_property("TakeFilePath")) == norm(take_path):
            return bool(take.get_editor_property("bIsTakeActive"))
    return None


def registry_entry(take_path):
    data = call("querylib.get_scene_data", stage_path=STAGE)
    shot = next(s for s in data["shots"] if s["name"] == SHOT)
    base = norm(take_path).rsplit("/", 1)[-1]
    return next((t for t in shot["takes"] if norm(t.get("file")).endswith("/" + base)), None), shot


def report(name, ok, detail=""):
    results[name] = bool(ok)
    print("%s: %s %s" % (name, "PASS" if ok else "FAIL", detail))


# --- 1 ------------------------------------------------------------------------------------------------------------
data = call("querylib.get_scene_data", stage_path=STAGE)
if data["scene_format"] != 3 or data["registry_source"] != "sidecar" or not data["writable"]:
    raise SystemExit("not a writable format-3 scene with scene data: format %r, registry %r, writable %r - run the C1 "
                     "upgrade first" % (data["scene_format"], data["registry_source"], data["writable"]))
ctx = call("querylib.get_shot_layer_context", stage_path=STAGE)
if ctx["shot"] != SHOT:
    raise SystemExit("entered shot is %r, the test shot is %r: enter %s first" % (ctx["shot"], SHOT, SHOT))

# --- 2 ------------------------------------------------------------------------------------------------------------
from theatre_py.python.utils.usd_utils import get_stage  # noqa: E402
s0 = ctx["start_frame"]
fps = float(get_stage(STAGE).GetTimeCodesPerSecond())
end = min(s0 + 24, ctx["end_frame"])
samples = [{"frame": s0, "position": [0.0, -600.0, 170.0], "aim": [0.0, 0.0, 120.0], "focal_mm": 35.0,
            "focus_distance_cm": 600.0},
           {"frame": end, "position": [150.0, -550.0, 170.0], "aim": [0.0, 0.0, 120.0], "focal_mm": 35.0,
            "focus_distance_cm": 570.0}]
built = call("animlib.build_camera_move", stage_path=STAGE, cam_name=CAM_NAME, samples=samples, fps=fps,
             horizontal_aperture_mm=36.0, vertical_aperture_mm=24.0, shot=SHOT)
take = built["take_path"]
print("build_camera_move:", json.dumps(built, indent=1))
entry, shot_d = registry_entry(take)
report("2a registered in the sidecar", entry is not None, entry and entry["id"])
report("2b timeline row, active, at once", row(take) is True, "row=%r" % row(take))

# --- 3 ------------------------------------------------------------------------------------------------------------
applied = ue_bridge.set_camera_take_active(SHOT, CAM, take, True)       # re-apply = an editor save of the shot
print("set_camera_take_active:", applied)
entry_after, _ = registry_entry(take)
report("3a still registered after an editor save", entry_after is not None and entry and entry_after["id"] == entry["id"])
report("3b row still there", row(take) is not None)

if "keep" in sys.argv[1:]:
    print("kept the take for a look (step 4 skipped):", take)
    print("RESULT:", "ALL PASS" if all(results.values()) else "FAILED: " + ", ".join(k for k, v in results.items() if not v))
    raise SystemExit(0)

# --- 4 ------------------------------------------------------------------------------------------------------------
removed = ue_bridge.remove_camera_take(SHOT, CAM, take)
print("remove_camera_take:", removed)
entry_gone, shot_after = registry_entry(take)
report("4a row removed", row(take) is None)
report("4b registry dropped it, file dismissed", entry_gone is None
       and any(norm(d).endswith("/" + norm(take).rsplit("/", 1)[-1]) for d in shot_after.get("dismissed", [])))

print("\nRESULT:", "ALL PASS" if all(results.values()) else "FAILED: " + ", ".join(k for k, v in results.items() if not v))
