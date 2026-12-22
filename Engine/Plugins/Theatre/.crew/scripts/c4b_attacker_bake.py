# Doc 95 C4b - the ATTACKER bake (2026-10-25). Needs the C4a victim take (c4a_victim_bake.py) RECORDED and playing first.
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/c4b_attacker_bake.py" /world/sc_02/chr/<attacker>
#                py ".../c4b_attacker_bake.py" /world/sc_02/chr/<attacker> new      (always a fresh attacker take)
# Makes (or reuses) a take on <attacker>: START at its slot -> a contact mark placed by animlib.place_route_pair_attacker at the pose
# the victim's preview derives (derived_attacker), tied to the victim's takedown; then bakes it with verify. The bake aims from the
# victim's RECORDING (PAIR AIM line), pins its clip to the victim's recorded play step (PINNED HOLD / PAIRED CLIP START) and corrects
# the residual at the clip start (PAIR START CORRECTION). Check with c4b_attacker_check.py once "=== Route.Bake END" is in the log.
import sys
sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import importlib, rb_lib  # noqa: E401
importlib.reload(rb_lib)
from rb_lib import *  # noqa: F401,F403

if len(sys.argv) < 2 or not sys.argv[1].startswith("/"):
    raise RuntimeError("usage: c4b_attacker_bake.py /world/sc_02/chr/<attacker prim> [new]")
ATTACKER = sys.argv[1]
fresh = len(sys.argv) > 2 and sys.argv[2] == "new"

victim = find_take([["idle", "paired"]])  # noqa: F405
if not victim:
    raise RuntimeError("no C4a victim take on paler_1 - run c4a_victim_bake.py (and let it record) first")
vtp = victim["take_path"]
vm = victim["marks"][-1]["name"]
vb = victim["marks"][-1]["beats"][-1]["name"]
print("victim", vtp, vm, vb, "| state", victim["state"])

# the derived attacker pose from the victim's own preview (what Place attacker uses)
pv = call("querylib.preview_route_solve", stage_path=S, shot=SH, prim_path=P, marks=victim["marks"])  # noqa: F405
pbeat = next((b for b in pv.get("marks", [{}])[-1].get("beats", []) if b.get("name") == vb), {}) if pv.get("ok") else {}
derived = (pbeat.get("pair") or {}).get("derived_attacker")
if not derived:
    raise RuntimeError("the victim's preview gives no derived attacker pose: %s" % ((pbeat.get("pair") or {}).get("message") or pv.get("message")))
print("derived attacker", derived)


def attacker_take():
    for t in call("querylib.list_route_takes", stage_path=S, shot=SH)["takes"]:  # noqa: F405
        if t.get("prim_path") != ATTACKER or t.get("body") != "character":
            continue
        view = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=t["take_path"])  # noqa: F405
        last = view["marks"][-1]["beats"][-1] if view["marks"] and view["marks"][-1]["beats"] else {}
        pair = last.get("pair") or {}
        if last.get("kind") == "paired" and pair.get("role") == "attacker" and (pair.get("leader") or {}).get("take_path") == vtp:
            return view
    return None


view = None if fresh else attacker_take()
if view is None:
    t = call("animlib.create_route_take", stage_path=S, shot=SH, prim_path=ATTACKER, save=True)  # noqa: F405
    tp = t["take_path"]
    call("animlib.place_route_pair_attacker", stage_path=S, shot=SH, take_path=tp, leader_take_path=vtp, leader_mark=vm,  # noqa: F405
         leader_beat=vb, location=derived["location"])
    view = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=tp)  # noqa: F405
    print("made attacker take", tp)
else:
    tp = view["take_path"]
    call("animlib.place_route_pair_attacker", stage_path=S, shot=SH, take_path=tp, leader_take_path=vtp, leader_mark=vm,  # noqa: F405
         leader_beat=vb, location=derived["location"], mark_name=view["marks"][-1]["name"])      # Re-place onto today's pose
    view = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=tp)  # noqa: F405
    print("reusing attacker take", tp, "(re-placed)")
lead = view["marks"][-1]["beats"][-1]["pair"]["leader"]
print("  state", view["state"], "| bakeable", view["bakeable"], "| victim recorded clip start", lead.get("recorded_clip_start_seconds"),
      "pose", lead.get("recorded_clip_start_pose"), "from", lead.get("recorded_from"))
if not view["bakeable"]:
    raise RuntimeError("the attacker take is not bakeable: %s" % [p.get("code") for p in view.get("problems", [])])
console("Theatre.Route.Bake " + tp + " verify")  # noqa: F405
print("bake started. When '=== Route.Bake END' appears, run c4b_attacker_check.py " + ATTACKER)
