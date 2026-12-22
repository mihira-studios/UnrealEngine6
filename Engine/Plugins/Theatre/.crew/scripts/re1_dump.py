# Manual Route editor test helper 1 (2026-10-12): READ-ONLY. Prints paler_1's character Route takes (sc_02 sh001): every mark,
# its authored leg fields and its beats, plus a short HASH of that content, so "Ctrl+Z restored it" is a number you can compare.
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/re1_dump.py"
import base64, hashlib, json
from scripts.theatre_dispatch import theatre_dispatch


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


S = "C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda"
SH = "sh001"
P = "/world/sc_02/chr/paler_1"

takes = [t for t in call("querylib.list_route_takes", stage_path=S, shot=SH)["takes"]
         if t.get("prim_path") == P and t.get("body") == "character"]
print("RE1 paler_1 character Route takes:", len(takes))
for t in takes:
    try:
        v = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=t["take_path"])
    except Exception as e:                      # a hard-state take refuses to read: say so, keep going
        print("RE1  ", t["take_path"], "state", t.get("state"), "UNREADABLE:", str(e).strip().splitlines()[-1][:160])
        continue
    keep = ("name", "location", "gait", "travel_seconds", "leg_path", "end_behavior", "beats")
    rows = [{k: m.get(k) for k in keep} for m in v["marks"]]
    h = hashlib.md5(json.dumps(rows, sort_keys=True).encode()).hexdigest()[:8]
    print("RE1  ", t["take_path"], "'%s'" % v.get("display_name", ""), "state", t.get("state"), "| %d marks | content hash %s" % (len(rows), h))
    for m in v["marks"]:
        print("RE1      %s %-9s loc=%s gait=%s travel=%s end=%s" % (
            m["name"], m["kind"], [round(c, 1) for c in (m["location"] or [])], m["gait"], m["travel_seconds"], m["end_behavior"]))
        for b in m["beats"]:
            f = {k: b[k] for k in ("duration_seconds", "elastic", "until_shot_end", "turn_degrees", "face_direction", "target",
                                   "provider", "variant") if b.get(k) not in (None, False)}
            print("RE1          beat %s %-10s %s" % (b["name"], b["kind"], f))
