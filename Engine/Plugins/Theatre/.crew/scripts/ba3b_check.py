# BA3b test check (2026-10-12): read-only. Prints paler_1's Route take marks and whether a proposal is open.
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/ba3b_check.py"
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
print("paler_1 character route takes:", len(mine))
for t in mine:
    marks = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=t["take_path"])["marks"]
    print(" ", t["take_path"], "state", t.get("state"), "->", len(marks), "marks:", [(m["name"], [round(c) for c in m["location"]]) for m in marks])
try:
    v = call("querylib.get_blocking_proposal", stage_path=S, shot=SH)
    print("proposal OPEN:", v["proposal_id"], "rev", v["revision"], "ops", len(v["ops"]))
except Exception as e:
    print("no open proposal:", str(e)[:120])
