# Lead 2026-10-25: "clean up Bro_1 too". Bro_1's takes carry "Arrive with" links to paler_1's OLD take rt_4873297d (left by the
# side-by-side tests), which gives its island a problem and makes Record skip it. Clear exactly those links (set_route_mark_sync with
# no leader = clear); nothing else changes. Main agent. Never raises SystemExit.
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import importlib, e2e_lib
importlib.reload(e2e_lib)
from e2e_lib import *  # noqa

OLD = "/world/sc_02/takes/paler_1_77fc2c32/rt_4873297d"
cleared = 0
for t in call("querylib.list_route_takes", stage_path=S, shot=SH)["takes"]:
    if not t["prim_path"].endswith("/Bro_1"):
        continue
    v = take(t["take_path"])
    for m in v["marks"]:
        sy = m.get("sync") or {}
        if sy.get("leader_take_path") == OLD:
            call("animlib.set_route_mark_sync", stage_path=S, shot=SH, take_path=t["take_path"], mark_name=m["name"], save=True)
            cleared += 1
            say("cleared %s %s (arrived with paler_1's old take %s)" % (t["take_path"], m["name"], sy.get("leader_mark")))
console("Theatre.Route.Take.Refresh")
for t in call("querylib.list_route_takes", stage_path=S, shot=SH)["takes"]:
    if t["prim_path"].endswith("/Bro_1"):
        v = take(t["take_path"])
        say("Bro_1 %s state %s problems %s syncs %s" % (t["take_path"].rsplit("/", 1)[-1], v.get("state"), [p.get("code") for p in v.get("problems", [])],
                                                   [m["name"] for m in v["marks"] if m.get("sync")]))
verdict("Bro_1 cleanup: links to the old paler_1 take cleared", cleared > 0, "%d mark(s)" % cleared)
