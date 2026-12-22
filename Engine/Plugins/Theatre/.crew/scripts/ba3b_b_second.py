# BA3b test B (2026-10-12): a SECOND proposal, for Reject. Run after test A was accepted (paler_1 then has a Route take):
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/ba3b_b_second.py"
# Writes NOTHING to disk. Then press Reject in the tray: expect nothing to change on disk and the ghosts to vanish.
import base64, json
from scripts.theatre_dispatch import theatre_dispatch


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


S = "C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda"
SH = "sh001"
P = "/world/sc_02/chr/paler_1"

mine = [t for t in call("querylib.list_route_takes", stage_path=S, shot=SH)["takes"]
        if t.get("prim_path") == P and t.get("body") == "character"]
assert mine, "paler_1 has no Route take - accept test A first"
tp = mine[0]["take_path"]
marks = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=tp)["marks"]
print("take", tp, "has", len(marks), "marks; last at", marks[-1]["location"])
x, y, z = marks[-1]["location"]

call("animlib.open_blocking_proposal", stage_path=S, shot=SH, summary="second proposal - to be REJECTED (BA3b test)", replace=True)
for dx in (300, 600):
    r = call("animlib.propose_add_route_mark", stage_path=S, shot=SH, take_path=tp, location=[x + dx, y, z])
    print("add_route_mark +%d -> rev %d accept_ready=%s" % (dx, r["revision"], r["accept_ready"]))
print("NOW: press Reject in the tray, then run ba3b_check.py: the take must still have", len(marks), "marks.")
