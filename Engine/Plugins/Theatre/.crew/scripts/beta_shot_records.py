# Format-3 beta blocker 2, live check helper (2026-11-19): print what USD holds for the test sequence's shots after a
# shot add / rename / duplicate / move / resize / delete, so each run-sheet step can be read off one block.
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/beta_shot_records.py"
# Read-only (querylib.get_scene_data + a folder listing). Prints, in playlist order: name, permanent shot id, frames,
# take count and take ids; then the shot folders on disk that are not shots, the sidecar records that are not shots,
# and every problem code.
import base64, json, os, sys, importlib  # noqa: E401
from scripts.theatre_dispatch import theatre_dispatch

sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import test_target  # noqa: E402
importlib.reload(test_target)

STAGE = test_target.STAGE


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


data = call("querylib.get_scene_data", stage_path=STAGE)
print("sequence %s: scene format %s, registry %s, writable %s, sidecar revision %s" % (
    data["sequence"], data["scene_format"], data["registry_source"], data["writable"], (data.get("sidecar") or {}).get("revision")))
names = []
for shot in data["shots"]:
    names.append(shot["name"])
    takes = shot.get("takes", [])
    print("  %-10s id=%s frames %s..%s (%s) takes=%d %s" % (
        shot["name"], shot.get("id"), shot.get("shot_start_frame"), shot.get("shot_end_frame"), shot.get("duration_frames"),
        len(takes), [(t.get("id") or "")[:8] for t in takes]))
seq_dir = data["sequence_dir"]
folders = sorted(d for d in os.listdir(seq_dir)
                 if os.path.isfile(os.path.join(seq_dir, d, "%s_%s.usda" % (data["sequence"], d))))
print("shot folders on disk that are NOT shots:", [f for f in folders if f not in names])
codes = {}
for p in data.get("problems", []):
    codes.setdefault(p["code"], []).append(p.get("shot"))
print("problems:", json.dumps(codes))
