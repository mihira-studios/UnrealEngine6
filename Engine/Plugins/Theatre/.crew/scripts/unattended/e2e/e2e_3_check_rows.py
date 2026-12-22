# Step 3: every follower's row marks arrive with the leader's; then record the LEADER.
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import importlib, e2e_lib
importlib.reload(e2e_lib)
from e2e_lib import *  # noqa

st = load()
ms = st["members"]
views = [take(m["take"]) for m in ms]
for m, v in zip(ms, views):
    say("%s marks: %s" % (m["name"], [(mk["name"], mk.get("kind"), (mk.get("sync") or {}).get("leader_mark")) for mk in v["marks"]]))
lead = views[0]
ok_all = verdict("leader has START + 2 row marks", len(lead["marks"]) == 3, "%d marks" % len(lead["marks"]))
for m, v in zip(ms[1:], views[1:]):
    row_marks = v["marks"][1:]
    synced = [mk for mk in row_marks if (mk.get("sync") or {}).get("leader_mark")]
    ok_all &= verdict("%s: both row marks arrive with the leader" % m["name"], len(row_marks) == 2 and len(synced) == 2,
                      "%d row marks, %d synced" % (len(row_marks), len(synced)))
st["rows_ok"] = bool(ok_all)
save(st)
if os.environ.get("E2E_BAKE_LEADER", "1") == "1" and not st.get("no_console_bake"):
    console("Theatre.Route.Bake " + ms[0]["take"])
