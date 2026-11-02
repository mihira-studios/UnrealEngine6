# After Play then Record with the pair: log the batch lines since the last batch BEGIN and both takes' states.
import sys, os, re, json
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import importlib, e2e_lib
importlib.reload(e2e_lib)
from e2e_lib import *  # noqa

with open(os.path.join(HERE, "fight_batch_state.json")) as f:
    st = json.load(f)
lines = log_lines()
start = max([i for i, l in enumerate(lines) if "=== Route.Batch BEGIN" in l and "LogPython" not in l] or [0])
for l in lines[start:]:
    if "LogPython" in l:
        continue
    if re.search(r"Route\.Batch|re-checked|reused|skipped|waits for|PAIR AIM|PINNED HOLD|PAIR m\d+/b\d+ ATTACKER|PAIR RAGDOLL m|REFUSED|Record finished|Play finished", l):
        say("   " + l.split("]", 2)[-1].strip()[:330])
for k, tp in st.items():
    v = take(tp)
    say("%s %s state %s reasons %s" % (k, tp.rsplit("/", 1)[-1], v.get("state"), v.get("stale_reasons")))
    verdict("%s FRESH after the batch" % k, v.get("state") == "FRESH", str(v.get("state")))
say("FIGHT BATCH DONE")
