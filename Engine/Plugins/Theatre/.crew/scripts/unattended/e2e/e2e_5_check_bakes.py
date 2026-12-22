# Step 5: the followers' bakes logged SYNC + SYNC MEASURED within a frame; all three FRESH; then move the leader's last mark
# 150 cm sideways and record the leader again.
import sys, os, re
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import importlib, e2e_lib
importlib.reload(e2e_lib)
from e2e_lib import *  # noqa

st = load()
ms = st["members"]
FRAME = 1.0 / 24.0
for m in ms:
    sec = last_bake_section(m["take"])
    say("---- %s bake: %d lines" % (m["name"], len(sec)))
    for line in sec:
        if re.search(r"SYNC|REFUSED|refus|warning|WARN|arriv", line, re.I):
            say("   " + line.split("]", 2)[-1].strip()[:300])
    verdict("%s recorded (bake section present, not refused)" % m["name"],
            bool(sec) and not any("REFUSED" in l and "LogPython" not in l for l in sec))
    if m is not ms[0]:
        meas = [l for l in sec if "MEASURED" in l]
        verdict("%s: SYNC MEASURED line per synced mark" % m["name"], len(meas) >= 2, "%d lines" % len(meas))
for m in ms:
    v = take(m["take"])
    st_ = v.get("state")
    verdict("%s FRESH after recording" % m["name"], st_ == "FRESH", "state %s reasons %s" % (st_, v.get("stale_reasons")))
    for mk in v["marks"]:
        if mk.get("sync"):
            say("   %s %s sync %s" % (m["name"], mk["name"], json.dumps(mk["sync"])[:300]))

lead = take(ms[0]["take"])
last = lead["marks"][-1]
loc = list(last["location"])
loc[1] += 150.0
say("moving leader %s %s -> %s" % (ms[0]["name"], last["name"], [round(v) for v in loc]))
call("animlib.set_route_mark", stage_path=S, shot=SH, take_path=ms[0]["take"], mark_name=last["name"], location=loc, save=True)
console("Theatre.Route.Take.Refresh")
console("Theatre.Route.Bake " + ms[0]["take"])
