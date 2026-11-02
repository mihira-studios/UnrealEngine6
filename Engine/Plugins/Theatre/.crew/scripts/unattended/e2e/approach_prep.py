# Give the C4a victim (paler_1 rt_c6002f2e) 4.6 s of idle so trailer_1 (right-side attacker, 0.36 s late at 4.0 s) is early and the
# new approach (leave later, trim, no stand at contact) is exercised by the next Record. Main agent 2026-10-25.
import sys, os, json
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import importlib, e2e_lib
importlib.reload(e2e_lib)
from e2e_lib import *  # noqa

V = "/world/sc_02/takes/paler_1_77fc2c32/rt_c6002f2e"
A = "/world/sc_02/takes/trailer_1_f81dfc7c/rt_504489d0"
v = take(V)
idle = next(b for b in v["marks"][0]["beats"] if b.get("kind") == "idle")
call("animlib.set_route_beat", stage_path=S, shot=SH, take_path=V, mark_name="m001", beat_name=idle["name"], duration_seconds=4.6, save=True)
console("Theatre.Route.Take.Refresh")
with open(os.path.join(HERE, "fight_batch_state.json"), "w") as f:
    json.dump({"victim": V, "attacker": A}, f)
say("victim idle %s -> 4.6 s; victim %s, attacker %s" % (idle.get("duration_seconds"), take(V).get("state"), take(A).get("state")))
