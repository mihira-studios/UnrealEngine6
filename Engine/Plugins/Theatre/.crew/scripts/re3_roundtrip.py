# Manual Route editor test helper 3 (2026-10-12): the WRITE + UNDO + REDO mechanism, with no UI. WRITES paler_1's route file
# (adds a mark, then undoes and redoes it exactly as the tray's FCommandChange does, then undoes it again so the content ends
# where it started; only the take's nextSerial counter stays bumped - serials are never reused by design).
# It proves animlib.apply_manual_route_edit returns a restorable before/after snapshot and that animlib.restore_blocking_layers
# accepts it: changed=True both ways, content hash back to the original after the final undo.
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/re3_roundtrip.py"
# Run it with the Blocking tray CLOSED (or run the console command Theatre.Route.ReloadView afterwards): it changes USD behind the tray's back.
import base64, hashlib, json
from scripts.theatre_dispatch import theatre_dispatch


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


S = "C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda"
SH = "sh001"
P = "/world/sc_02/chr/paler_1"
TAKE_PATH = None          # None = the first readable paler_1 character take


def view(take_path):
    return call("querylib.get_route_take", stage_path=S, shot=SH, take_path=take_path)


def h(v):
    keep = ("name", "location", "gait", "travel_seconds", "leg_path", "end_behavior", "beats")
    return hashlib.md5(json.dumps([{k: m.get(k) for k in keep} for m in v["marks"]], sort_keys=True).encode()).hexdigest()[:8]


def restore(layers, to_after):
    rows = [{"path": l["path"], "kind": l["kind"], "order": l["order"],
             "target_text": l["after_text" if to_after else "before_text"],
             "expected_key": l["before_key" if to_after else "after_key"]} for l in layers]
    return call("animlib.restore_blocking_layers", stage_path=S, shot=SH, layers=rows)


takes = [t["take_path"] for t in call("querylib.list_route_takes", stage_path=S, shot=SH)["takes"]
         if t.get("prim_path") == P and t.get("body") == "character"]
take = TAKE_PATH or takes[0]
v0 = view(take)
last = v0["marks"][-1]["location"]
print("RE3 take", take, "| marks", len(v0["marks"]), "| hash", h(v0))

edit = call("animlib.apply_manual_route_edit", stage_path=S, shot=SH, cmd="animlib.add_route_mark",
            kwargs={"take_path": take, "location": [last[0] + 200.0, last[1], last[2]]})
print("RE3 EDIT   add_route_mark: changed=%s, %d layer(s), new mark %s, hash %s" % (
    edit["changed"], len(edit["layers"]), edit["result"].get("mark_name"), h(view(take))))
r = restore(edit["layers"], to_after=False)
print("RE3 UNDO   changed=%s unsaved=%s hash %s" % (r["changed"], r["unsaved"], h(view(take))))
r = restore(edit["layers"], to_after=True)
print("RE3 REDO   changed=%s unsaved=%s hash %s" % (r["changed"], r["unsaved"], h(view(take))))
r = restore(edit["layers"], to_after=False)
v1 = view(take)
print("RE3 UNDO   changed=%s unsaved=%s hash %s -> %s" % (r["changed"], r["unsaved"], h(v1), "PASS back to the original" if h(v1) == h(v0) else "FAIL differs from the original"))
