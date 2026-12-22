# Manual Route editor test helper 2 (2026-10-12): provokes the REFUSAL the tray must show. A Character waits through beats and
# has no hold_seconds, so set_route_mark(hold_seconds=...) on a character mark is refused by the atomic. This goes through
# animlib.apply_manual_route_edit exactly as the tray does (minus the undo step), prints the message the tray will show, and
# proves nothing changed (the content hash is the same before and after). WRITES NOTHING.
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/re2_refusal.py"
# The same refusal through the TRAY (toast + inline message + log line), with a take selected:
#   Theatre.Route.ManualEdit animlib.set_route_mark {'mark_name':'m002','hold_seconds':2}
import base64, hashlib, json
from scripts.theatre_dispatch import theatre_dispatch


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


S = "C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda"
SH = "sh001"
P = "/world/sc_02/chr/paler_1"
TAKE_PATH = None          # None = the first readable paler_1 character take


def content_hash(take_path):
    v = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=take_path)
    return hashlib.md5(json.dumps(v["marks"], sort_keys=True).encode()).hexdigest()[:8], v["marks"]


takes = [t["take_path"] for t in call("querylib.list_route_takes", stage_path=S, shot=SH)["takes"]
         if t.get("prim_path") == P and t.get("body") == "character"]
take = TAKE_PATH or takes[0]
h0, marks = content_hash(take)
mark = marks[-1]["name"] if len(marks) > 1 else marks[0]["name"]
print("RE2 take", take, "mark", mark, "hash before", h0)
try:
    call("animlib.apply_manual_route_edit", stage_path=S, shot=SH, cmd="animlib.set_route_mark",
         kwargs={"take_path": take, "mark_name": mark, "hold_seconds": 2.0})
    print("RE2 FAIL: the edit was NOT refused")
except Exception as e:
    lines = [ln for ln in str(e).strip().splitlines() if ln.strip()]
    print("RE2 REFUSED as expected. Message the tray shows:", lines[-1] if lines else e)
h1, _ = content_hash(take)
print("RE2 hash after ", h1, "->", "PASS nothing changed" if h0 == h1 else "FAIL the take changed")
