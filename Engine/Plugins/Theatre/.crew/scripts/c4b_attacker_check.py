# Doc 95 C4b - check the ATTACKER bake started by c4b_attacker_bake.py (after "=== Route.Bake END" is in the log).
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/c4b_attacker_check.py" /world/sc_02/chr/<attacker>
# Doc 95 C4b test: "the two clips start on the same step (log both). Correction under 2 cm on a clean run." Also: the attacker reads
# FRESH (the projection's ;pair= recompute), and the record's victim numbers equal the victim record's.
import sys
sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import importlib, rb_lib  # noqa: E401
importlib.reload(rb_lib)
from rb_lib import *  # noqa: F401,F403

if len(sys.argv) < 2:
    raise RuntimeError("usage: c4b_attacker_check.py /world/sc_02/chr/<attacker prim>")
ATTACKER = sys.argv[1]
DT = 1.0 / 72.0

victim = find_take([["idle", "paired"]])  # noqa: F405
vbeat = victim["marks"][-1]["beats"][-1]["name"]
vrow = {(r["mark"], r["beat"]): r for r in (victim.get("bake") or {}).get("timings", [])}.get((victim["marks"][-1]["name"], vbeat), {})
att = None
for t in call("querylib.list_route_takes", stage_path=S, shot=SH)["takes"]:  # noqa: F405
    if t.get("prim_path") == ATTACKER:
        v = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=t["take_path"])  # noqa: F405
        last = v["marks"][-1]["beats"][-1] if v["marks"] and v["marks"][-1]["beats"] else {}
        if (last.get("pair") or {}).get("role") == "attacker":
            att = v
if not att:
    raise RuntimeError("no attacker take on " + ATTACKER)
tp = att["take_path"]
lines = bake_section(log_lines(), tp)  # noqa: F405
for key in ("PAIR STEP0", "PAIR AIM", "PAIR APPROACH", "PINNED HOLD", "PAIR START CORRECTION", "PAIRED CLIP START", "PAIRED CLIP HAND-BACK",
            "ATTACKER:", "PLAYED", "=== Route.Bake END"):
    for line in lines:
        if key in line:
            print("   ", line.split("LogTheatreGenAnimBake: ", 1)[-1][:400])
end = [x for x in lines if "=== Route.Bake END" in x]
ok = verdict("the attacker bake ended without failing", bool(end) and "FAILED" not in end[-1], end[-1][-200:] if end else "no END line")  # noqa: F405
abeat = att["marks"][-1]["beats"][-1]["name"]
arow = {(r["mark"], r["beat"]): r for r in (att.get("bake") or {}).get("timings", [])}.get((att["marks"][-1]["name"], abeat), {})
vs, as_ = vrow.get("clip_start_seconds"), arow.get("clip_start_seconds")
ok &= verdict("the two clips start on the same step", vs is not None and as_ is not None and round(vs / DT) == round(as_ / DT),  # noqa: F405
              "victim %r, attacker %r" % (vs, as_))
ok &= verdict("the attacker aimed at the victim's recorded numbers", arow.get("pair_leader_clip_start_seconds") == vs  # noqa: F405
              and arow.get("pair_leader_clip_start_pose") == vrow.get("clip_start_pose"),
              "%r %r vs %r %r" % (arow.get("pair_leader_clip_start_seconds"), arow.get("pair_leader_clip_start_pose"), vs, vrow.get("clip_start_pose")))
corr = arow.get("pair_correction") or [99, 99, 99, 99]
cm = (corr[0] ** 2 + corr[1] ** 2) ** 0.5
ok &= verdict("start correction under 2 cm / 2 deg", cm < 2.0 and abs(corr[3]) < 2.0, "%.2f cm / %.2f deg" % (cm, corr[3]))  # noqa: F405
fp = (att.get("bake") or {}).get("solver_fingerprint") or ""
ok &= verdict("fingerprint carries ;pair=", ";pair=" in fp, fp[-120:])  # noqa: F405
ok &= verdict("the attacker reads FRESH", att["state"] == "FRESH", att["state"])  # noqa: F405
print("C4b attacker check:", "ALL PASS" if ok else "SOMETHING FAILED (lines above)")
print("Next by hand: move the victim's START 20 cm -> the attacker's preview reads PAIR_MARK_STALE; re-record the victim with a different "
      "idle -> the attacker reads STALE (INPUT_CHANGED: the pair token).")
