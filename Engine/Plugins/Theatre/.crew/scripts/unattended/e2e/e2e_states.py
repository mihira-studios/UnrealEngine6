# Log each member take's state / marks, and the batch lines since the last Route.Batch BEGIN (Play / Record evidence).
import sys, os, re
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import importlib, e2e_lib
importlib.reload(e2e_lib)
from e2e_lib import *  # noqa

st = load()
st["states_n"] = st.get("states_n", 0) + 1
save(st)
say("==== states #%d" % st["states_n"])
lines = log_lines()
start = 0
for i, line in enumerate(lines):
    if "=== Route.Batch BEGIN" in line and "LogPython" not in line:
        start = i
for line in lines[start:]:
    if "LogPython" in line:
        continue
    if re.search(r"Route\.Batch|re-checked|reused|skipped|waits for|SYNC m|sync_basis|Play:|Record:|REFUSED", line):
        say("   " + line.split("]", 2)[-1].strip()[:320])
for m in st["members"]:
    v = take(m["take"])
    say("%s %s state %s reasons %s" % (m["name"], m["take"].rsplit("/", 1)[-1], v.get("state"), v.get("stale_reasons")))
    for mk in v["marks"]:
        sy = mk.get("sync") or {}
        say("   %s %s at %s gait %s travel %s beats %s sync %s" % (
            mk["name"], mk.get("kind"), [round(c) for c in mk["location"]], mk.get("gait"), mk.get("travel_seconds"),
            [b.get("kind") for b in mk.get("beats", [])], (sy.get("leader_character"), sy.get("leader_mark")) if sy else None))
