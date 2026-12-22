# Before c4b_attacker_bake.py: an attacker take on trailer_1 that STARTS 3.5 m behind the C4a victim (paler_1) and is already placed +
# tied, so the agent's script finds it and re-places it onto the derived pose (instead of starting trailer_1 at its far-away slot,
# which would only test the "too late" refusal). Main agent 2026-10-25. Never raises SystemExit.
import sys
sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import importlib, rb_lib  # noqa: E401
importlib.reload(rb_lib)
from rb_lib import *  # noqa: F401,F403

ATT = "/world/sc_02/chr/trailer_1"
victim = find_take([["idle", "paired"]])
vtp = victim["take_path"]
vm = victim["marks"][-1]["name"]
vb = victim["marks"][-1]["beats"][-1]["name"]
vx, vy, vz = victim["marks"][0]["location"]
pv = call("querylib.preview_route_solve", stage_path=S, shot=SH, prim_path=P, marks=victim["marks"])
pbeat = next((b for b in pv.get("marks", [{}])[-1].get("beats", []) if b.get("name") == vb), {}) if pv.get("ok") else {}
derived = (pbeat.get("pair") or {}).get("derived_attacker")
print("[c4b-prep] victim", vtp, "START", [round(c) for c in (vx, vy, vz)], "| derived", derived)
start = [vx, vy - 350.0, vz]
t = call("animlib.create_route_take", stage_path=S, shot=SH, prim_path=ATT, start_location=start, save=True)
tp = t["take_path"]
call("animlib.place_route_pair_attacker", stage_path=S, shot=SH, take_path=tp, leader_take_path=vtp, leader_mark=vm,
     leader_beat=vb, location=derived["location"] if derived else [vx, vy - 91.4, vz], save=True)
print("[c4b-prep] attacker take", tp, "START", [round(c) for c in start])
