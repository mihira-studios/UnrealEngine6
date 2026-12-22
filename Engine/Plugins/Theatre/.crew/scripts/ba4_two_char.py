# choreoGRAPH agent tools, test 1 (2026-10-13): drive a TWO-character proposal through the agent's own tool calls, in
# the order the agent prompt (.crew/design/83-blocking-agent-prompt.md) makes them - no LLM involved.
# Run with cor sc_02 <test_target.SHOT> ENTERED:
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/ba4_two_char.py"
# Writes NOTHING to disk (proposal only; replace=True restarts it). Then enter choreoGRAPH and look at the tray.
import base64, json, math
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

cast = call("querylib.list_blocking_cast", stage_path=S, shot=SH)
chars = cast["characters"]
print("characters:", [(c["name"], c["default_take"]) for c in chars], "refused:", [r["name"] for r in cast["refused"]])
if len(chars) < 2:
    raise SystemExit("ba4: FAIL - need two characters in sc_02 <test_target.SHOT>, found %d" % len(chars))
a, b = chars[0], chars[1]

# Ground a named place the way the agent does: resolve a landmark by name, take the approach point nearest to A.
# Nearest landmarks to A first (the ground slab at the origin is a poor place to walk to), at most 8 tried.
ax, ay, az = a["location"]
lms = call("querylib.list_landmarks", stage_path=S, shot=SH, max_results=400)["landmarks"]
lms = [l for l in lms if l["kind"] != "assembly" and max(l["footprint_cm"]) < 2000]
lms.sort(key=lambda l: math.hypot(l["center"][0] - ax, l["center"][1] - ay))
names = [l["name"] for l in lms[:8]]
res = None
for n in names:
    res = call("querylib.resolve_landmark", stage_path=S, shot=SH, query=n)
    if res["status"] == "resolved":
        break
if not res or res["status"] != "resolved":
    raise SystemExit("ba4: FAIL - no landmark name resolved uniquely; names: %s" % names[:20])
lm = res["landmark"]
pt = min(lm["approach_points"], key=lambda p: math.hypot(p["location"][0] - ax, p["location"][1] - ay))["location"]
print("landmark: %s (%s match) -> approach point %s" % (lm["name"], res["match"], [round(c) for c in pt]))

v = call("animlib.open_blocking_proposal", stage_path=S, shot=SH, replace=True,
         summary="%s walks to the %s, waits 2 s facing %s; %s steps forward" % (a["name"], lm["name"], b["name"], b["name"]))
print("opened", v["proposal_id"], "rev", v["revision"])


def take_for(c):
    # Always a NEW take inside the proposal, so the test never extends an existing (possibly baked) block; an agent
    # would normally edit c["default_take"] when there is one.
    return call("animlib.propose_create_route_take", stage_path=S, shot=SH, prim_path=c["prim_path"])["handle"]


ta, tb = take_for(a), take_for(b)
ma = call("animlib.propose_add_route_mark", stage_path=S, shot=SH, take_path=ta, location=pt)["handle"]
bx, by, bz = b["location"]
face = [bx - pt[0], by - pt[1], 0.0]
call("animlib.propose_add_route_beat", stage_path=S, shot=SH, take_path=ta, mark_name=ma, kind="turn", face_direction=face)
call("animlib.propose_add_route_beat", stage_path=S, shot=SH, take_path=ta, mark_name=ma, kind="idle", duration_seconds=2.0)
fw = b["facing"]["forward"]
call("animlib.propose_add_route_mark", stage_path=S, shot=SH, take_path=tb,
     location=[bx + 300.0 * fw[0], by + 300.0 * fw[1], bz])

pv = call("querylib.preview_blocking_proposal", stage_path=S, shot=SH)
for p in pv["previews"]:
    r = p.get("result") or {}
    print("preview", p["prim_path"].rsplit("/", 1)[-1], "skipped=%s" % p.get("skipped"), "ok=%s" % r.get("ok"),
          "failed=%s %s" % (r.get("failed_stage"), r.get("message", "")))
view = call("querylib.get_blocking_proposal", stage_path=S, shot=SH)
print("changes:", len(view["changes"]), "integrity ok:", view["integrity"]["ok"], "accept_ready:", view["accept_ready"],
      "blockers:", view["accept_blockers"])
ok = view["accept_ready"] and view["integrity"]["ok"] and len({t["prim_path"] for t in view["takes"]}) == 2
print("ba4 two-character proposal: %s" % ("PASS" if ok else "FAIL"))
print("NOW: in choreoGRAPH expect ghost marks for BOTH characters + the proposal strip. Accept, check with ba4_check.py,"
      " Ctrl+Z, check again.")
