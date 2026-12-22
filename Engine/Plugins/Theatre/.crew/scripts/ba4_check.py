# choreoGRAPH agent tools, check (2026-10-13): what is on disk / in the proposal right now for every character of
# cor sc_02 <test_target.SHOT>. Run before Accept, after Accept, and after Ctrl+Z. Read-only.
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/ba4_check.py"
import base64, json
from scripts.theatre_dispatch import theatre_dispatch


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


S = "C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda"
import sys as _sys, importlib as _il  # noqa: E401
_sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import test_target as _tt  # noqa: E402
_il.reload(_tt)
SH = _tt.SHOT  # the test shot: set it in test_target.py
for c in call("querylib.list_blocking_cast", stage_path=S, shot=SH)["characters"]:
    line = "%s: %d take(s)" % (c["name"], len(c["takes"]))
    for t in c["takes"]:
        if t["state"] in ("ORPHANED", "SHADOWED", "UNREFERENCED", "BODY_CHANGED", "DUPLICATE_SLOT", "INVALID"):
            line += " | %s %s" % (t["take_path"].rsplit("/", 1)[-1], t["state"])
            continue
        marks = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=t["take_path"])["marks"]
        line += " | %s %s marks=%d beats=%d" % (t["take_path"].rsplit("/", 1)[-1], t["state"], len(marks),
                                                sum(len(m.get("beats") or []) for m in marks))
    print(line)
try:
    v = call("querylib.get_blocking_proposal", stage_path=S, shot=SH)
    print("open proposal:", v.get("proposal_id"), v.get("status"), "rev", v.get("revision"), "ops", len(v.get("ops") or []))
except Exception as exc:
    print("open proposal: none (%s)" % str(exc).splitlines()[-1][:120])
