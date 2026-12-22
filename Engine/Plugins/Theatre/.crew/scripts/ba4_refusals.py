# choreoGRAPH agent tools, refusals (2026-10-13): a landmark MISS comes back structured (no location, candidates),
# and a camera take is refused inside a proposal. Writes NOTHING (a refused op is never recorded).
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/ba4_refusals.py"
import base64, json
from scripts.theatre_dispatch import theatre_dispatch


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


S = "C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda"
import sys as _sys, importlib as _il  # noqa: E401
_sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import test_target as _tt  # noqa: E402
_il.reload(_tt)
SH = _tt.SHOT  # the test shot: set it in test_target.py

m = call("querylib.resolve_landmark", stage_path=S, shot=SH, query="the spaceship")
print("miss: status=%s landmark=%s candidates=%s other_landmarks(first 8)=%s" % (
    m["status"], m["landmark"], [c["name"] for c in m["candidates"]], m["other_landmarks"][:8]))
ok_miss = m["status"] == "miss" and m["landmark"] is None

# A camera that is NOT the scene camera (cam_sc_02 is never used, not even for a refusal).
cams = [p for p in (call("querylib.list_cameras_on_stage", stage_path=S) or [])
        if isinstance(p, str) and p.startswith("/world/sc_02/") and not p.endswith("/cam_sc_02")]
cam = cams[0] if cams else None
opened = call("animlib.open_blocking_proposal", stage_path=S, shot=SH, summary="refusal test")
ok_cam = False
if cam is None:
    print("camera refusal: SKIPPED - no camera other than cam_sc_02 on the stage")
else:
    try:
        call("animlib.propose_create_route_take", stage_path=S, shot=SH, prim_path=cam)
        print("camera refusal: NOT refused for", cam)
    except Exception as exc:
        ok_cam = "CHARACTER takes only" in str(exc)
        print("camera refusal for %s: %s" % (cam, str(exc).splitlines()[-1][:200]))
if not opened.get("reused"):
    call("animlib.reject_blocking_proposal", stage_path=S, shot=SH, proposal_id=opened["proposal_id"])  # only ours
print("ba4 refusals: landmark miss %s, camera %s" % ("PASS" if ok_miss else "FAIL", "PASS" if ok_cam else "FAIL/SKIP"))
