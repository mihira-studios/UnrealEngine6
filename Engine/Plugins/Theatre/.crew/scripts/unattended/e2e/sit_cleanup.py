"""Unattended sit test cleanup: remove the sitOn beat and the sit place (saved, so sh003's files lose them even if the bake saved them),
then delete the in-memory bench prim (master is never saved)."""
import json, os, sys
sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import test_target as tt
from theatre_py.python.animlib.remove_route_beat import remove_route_beat
from theatre_py.python.stagelib.delete_place import delete_place
_sp = os.path.join(os.path.dirname(os.path.abspath(__file__)), "sit_state.json")
st = json.load(open(_sp)) if os.path.exists(_sp) else None


def _rm_session(path):
    from pxr import Sdf
    from theatre_py.python.utils.usd_utils import get_stage
    layer = get_stage(tt.STAGE).GetSessionLayer()
    spec = layer.GetPrimAtPath(path)
    if spec:
        del spec.nameParent.nameChildren[spec.name]
    return True
if st is None:
    print("[e2e] %s: no sit_state.json (setup failed) - skipped" % os.path.basename(__file__))
for what, fn in () if st is None else (("beat", lambda: remove_route_beat(tt.STAGE, tt.SHOT, st["take_path"], st["mark"], st["beat"], save=True)),
                 ("place", lambda: delete_place(tt.STAGE, tt.SHOT, st["place_id"], save=True)),
                 ("bench", lambda: __import__("theatre_py.python.utils.usd_utils", fromlist=["get_stage"]).get_stage(tt.STAGE).GetSessionLayer().GetPrimAtPath(st["bench"]) and __import__("pxr").Sdf.BatchNamespaceEdit and _rm_session(st["bench"]))):
    try:
        fn(); print(f"[e2e] sit_cleanup: {what} removed")
    except Exception as e:
        print(f"[e2e] sit_cleanup: {what} FAILED {e!r}")
