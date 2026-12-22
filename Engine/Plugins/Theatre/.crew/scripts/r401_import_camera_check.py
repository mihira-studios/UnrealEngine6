# Theatre 4.0.1 fix 5, live check (2026-11-20): a camera brought in with animlib.import_camera_take (an agent's or a
# script's DCC camera import) is REGISTERED at scene format 3 and shows on the open timeline at once. On the TEST SHOT
# (test_target.py), on a cor sc_02 already upgraded to scene format 3. Enter that shot first, then:
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/r401_import_camera_check.py"
#   ... add  keep  at the end to stop after step 2 and look at the new take on the timeline (remove it by hand after).
#
# 1. refuses unless the sequence is format 3 with scene data read from its sidecar and writable
# 2. writes a one-camera DCC file to C:/scratch/r401/dcc_import_cam.usda and runs import_camera_take through the normal
#    dispatch onto the first real camera of the sequence (never cam_sc_02): the take must be in the sidecar registry and
#    be a timeline row, active, at once (register_camera_take's format-3 path + ReloadShotSceneData)
# 3. cleanup: RemoveCameraTake -> the row goes, the registry drops it, its file is dismissed (stays on disk)
# Prints PASS / FAIL per step. The camera's previously active take is deactivated by the registration (AddTakeForPrim's
# rule) and the take file stays in the shot: the run sheet's restore block puts everything back.
import base64, json, os, sys, importlib  # noqa: E401
import unreal
from pxr import Gf, Sdf, Usd, UsdGeom
from scripts.theatre_dispatch import theatre_dispatch

sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import test_target  # noqa: E402
importlib.reload(test_target)
from theatre_py.python.utils import scene_data, scene_format, ue_bridge  # noqa: E402
importlib.reload(ue_bridge)

STAGE, SHOT = test_target.STAGE, test_target.SHOT
# A new file per run: a layer an earlier run created stays open in this editor process (USD's layer registry), and
# Usd.Stage.CreateNew refuses an identifier that is already open ("A layer already exists with identifier ...").
import time  # noqa: E402
SOURCE = "C:/scratch/r401/dcc_import_cam_%s.usda" % time.strftime("%Y%m%dT%H%M%S")
results = {}


def call_raw(cmd, **kw):
    return theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())


def call(cmd, **kw):
    r = call_raw(cmd, **kw)
    return json.loads(r) if r else None


def norm(path):
    return (path or "").replace("\\", "/").lower()


def row(cam, take_path):
    """(bIsTakeActive) of the timeline row on cam whose file is take_path, or None when there is no row."""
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
    raise SystemExit("not a writable format-3 scene with scene data: format %r, registry %r, writable %r - upgrade it "
                     "first" % (data["scene_format"], data["registry_source"], data["writable"]))
ctx = call("querylib.get_shot_layer_context", stage_path=STAGE)
if ctx["shot"] != SHOT:
    raise SystemExit("entered shot is %r, the test shot is %r: enter %s first" % (ctx["shot"], SHOT, SHOT))
layout = scene_format.sequence_layout(STAGE)
seq = layout.name
master = Sdf.Layer.FindOrOpen(str(layout.master))
cams = sorted(p for p, t in scene_data.master_prim_types(master).items()
              if t == "Camera" and p.startswith("/world/%s/cameras/" % seq) and p.rsplit("/", 1)[-1] != "cam_" + seq)
if not cams:
    raise SystemExit("no camera under /world/%s/cameras other than cam_%s: add one first" % (seq, seq))
CAM = cams[0]
print("target camera:", CAM)

# --- 2 ------------------------------------------------------------------------------------------------------------
os.makedirs(os.path.dirname(SOURCE), exist_ok=True)
s0, s1 = float(ctx["start_frame"]), float(min(ctx["start_frame"] + 24, ctx["end_frame"]))
src = Usd.Stage.CreateNew(SOURCE)
UsdGeom.SetStageUpAxis(src, UsdGeom.Tokens.y)
UsdGeom.SetStageMetersPerUnit(src, 0.01)
src.SetTimeCodesPerSecond(24.0)
src.SetStartTimeCode(s0)
src.SetEndTimeCode(s1)
dcc = UsdGeom.Camera.Define(src, "/dcc/shotcam")
dcc.GetFocalLengthAttr().Set(35.0)
translate = dcc.AddTranslateOp()
translate.Set(Gf.Vec3d(0.0, 170.0, 600.0), s0)
translate.Set(Gf.Vec3d(150.0, 170.0, 550.0), s1)
dcc.AddOrientOp().Set(Gf.Quatf(1.0, 0.0, 0.0, 0.0))
src.GetRootLayer().Save()

# A str result comes back as it is (not JSON), hence call_raw.
take = call_raw("import_camera_take", layout_layer_path=ctx["layout_layer_path"], prim_path=CAM, source_file_path=SOURCE,
                shot_start=s0)
print("import_camera_take:", take)
entry, shot_d = registry_entry(take)
report("2a registered in the sidecar", entry is not None, entry and "%s %r" % (entry["id"], entry["name"]))
report("2b timeline row, active, at once", row(CAM, take) is True, "row=%r" % row(CAM, take))

if "keep" in sys.argv[1:]:
    print("kept the take for a look (step 3 skipped):", take)
    print("RESULT:", "ALL PASS" if all(results.values()) else "FAILED: " + ", ".join(k for k, v in results.items() if not v))
    raise SystemExit(0)

# --- 3 ------------------------------------------------------------------------------------------------------------
removed = ue_bridge.remove_camera_take(SHOT, CAM, take)
print("remove_camera_take:", removed)
entry_gone, shot_after = registry_entry(take)
report("3a row removed", row(CAM, take) is None)
report("3b registry dropped it, file dismissed", entry_gone is None
       and any(norm(d).endswith("/" + norm(take).rsplit("/", 1)[-1]) for d in shot_after.get("dismissed", [])))

print("\nRESULT:", "ALL PASS" if all(results.values()) else "FAILED: " + ", ".join(k for k, v in results.items() if not v))
