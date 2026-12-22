# BA3b test A (2026-10-12): open a Blocking proposal on cor sc_02 sh001 / paler_1 and propose a NEW character take with
# 3 extra marks. Run in the UE editor with sc_02 sh001 ENTERED (Shot Design, shot open), Blocking mode open or not:
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/ba3b_a_open.py"
# Writes NOTHING to disk (a proposal is in-memory until the tray's Accept). Safe to re-run: replace=True restarts it.
import base64, json
from scripts.theatre_dispatch import theatre_dispatch


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


S = "C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda"
SH = "sh001"
P = "/world/sc_02/chr/paler_1"

existing = [t for t in call("querylib.list_route_takes", stage_path=S, shot=SH)["takes"]
            if t.get("prim_path") == P and t.get("body") == "character"]
print("existing character route takes on paler_1:", [t["take_path"] for t in existing])
if existing:
    print("NOTE: paler_1 already has a Route take (an earlier run was accepted). This script then proposes a SECOND new"
          " take; use ba3b_b_second.py instead to extend the existing one.")

v = call("animlib.open_blocking_proposal", stage_path=S, shot=SH, summary="paler_1 walks the long way round (BA3b test)", replace=True)
print("opened:", v["proposal_id"], "rev", v["revision"])

r = call("animlib.propose_create_route_take", stage_path=S, shot=SH, prim_path=P)
print("create_route_take ->", r["handle"], "rev", r["revision"])
view = call("querylib.get_blocking_proposal", stage_path=S, shot=SH)
x, y, z = view["takes"][0]["marks"][0]["location"]
take_ref = view["takes"][0]["take_ref"]
print("START mark at", (x, y, z), "take_ref", take_ref)

for dx, dy in ((400, 0), (400, 400), (0, 400)):
    r = call("animlib.propose_add_route_mark", stage_path=S, shot=SH, take_path=take_ref, location=[x + dx, y + dy, z])
    print("add_route_mark +(%d,%d) -> rev %d accept_ready=%s" % (dx, dy, r["revision"], r["accept_ready"]))

view = call("querylib.get_blocking_proposal", stage_path=S, shot=SH)
print("changes:")
for c in view["changes"]:
    print("  ", c)
print("accept_ready:", view["accept_ready"], "blockers:", view["accept_blockers"])
print("NOW: enter Blocking mode (Theatre.Blocking.Enter if not already). Expect the tray proposal strip, 4 green ghosts"
      " (paler_1's mesh at each mark) and a path/chord line.")
