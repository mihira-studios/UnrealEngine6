# Step 2 (run once per row): + Row centred 450 cm further along the +Y from the cast's START centroid.
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import importlib, e2e_lib
importlib.reload(e2e_lib)
from e2e_lib import *  # noqa

st = load()
ms = st["members"]
cx = sum(m["start"][0] for m in ms) / len(ms)
cy = sum(m["start"][1] for m in ms) / len(ms)
cz = max(m["start"][2] for m in ms)
fx, fy = 0.0, 1.0  # travel along +Y, across the starts (which stand along X)
k = st["rows_built"] + 1
d = 450.0 * k
x, y = cx + d * fx, cy + d * fy
say("row %d at %.1f %.1f %.1f" % (k, x, y, cz))
console("Theatre.Route.Row.BuildAt %.1f %.1f %.1f" % (x, y, cz))
st["rows_built"] = k
save(st)
