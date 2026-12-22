# Step 4 (run once per follower): record the next follower.
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import importlib, e2e_lib
importlib.reload(e2e_lib)
from e2e_lib import *  # noqa

st = load()
i = st.get("next_follower", 1)
st["next_follower"] = i + 1
save(st)
console("Theatre.Route.Bake " + st["members"][i]["take"])
