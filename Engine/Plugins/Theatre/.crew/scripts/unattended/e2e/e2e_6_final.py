# Step 6: after the leader's re-record, each follower reads out of date BECAUSE the leader moved (LEADER_CHANGED), ideally
# without INPUT_CHANGED (that would be the last-bit precision limit the Python agent flagged).
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import importlib, e2e_lib
importlib.reload(e2e_lib)
from e2e_lib import *  # noqa

st = load()
ms = st["members"]
console("Theatre.Route.Take.Refresh")
v0 = take(ms[0]["take"])
verdict("leader FRESH after re-record", v0.get("state") == "FRESH", "state %s" % v0.get("state"))
for m in ms[1:]:
    v = take(m["take"])
    reasons = v.get("stale_reasons") or []
    say("%s state %s reasons %s details %s" % (m["name"], v.get("state"), reasons, json.dumps(v.get("stale_details"))[:400]))
    verdict("%s out of date with LEADER_CHANGED" % m["name"], v.get("state") == "STALE" and "LEADER_CHANGED" in reasons)
    verdict("%s: no INPUT_CHANGED alongside (lossless leader time)" % m["name"], "INPUT_CHANGED" not in reasons)
console("Theatre.Route.Take.List")
say("E2E DONE")
