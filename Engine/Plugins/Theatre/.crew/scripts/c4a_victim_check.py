# Doc 95 C4a - check the VICTIM bake started by c4a_victim_bake.py (run after "=== Route.Bake END" is in the log).
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/c4a_victim_check.py"
# Doc 95 C4a test: "Guard at START, idle 3 s, takedown from behind. Clip starts at 3.000 s +- 1 step; root motion plays; record
# fields present". Prints PASS / FAIL per line, from the bake's own log section and the take's record (get_route_take).
import sys
sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import importlib, rb_lib  # noqa: E401
importlib.reload(rb_lib)
from rb_lib import *  # noqa: F401,F403

DT = 1.0 / 72.0
view = find_take([["idle", "paired"]])  # noqa: F405
if not view:
    raise RuntimeError("no c4a victim take on paler_1 in this shot - run c4a_victim_bake.py first")
tp = view["take_path"]
lines = bake_section(log_lines(), tp)  # noqa: F405
print("take", tp, "| state", view["state"], "|", len(lines), "bake log lines")
for key in ("PAIR STEP0", "  PAIR m", "PAIRED CLIP START", "PAIR NOTIFY", "PAIR RAGDOLL", "PAIRED CLIP HAND-BACK", "PLAYED", "=== Route.Bake END"):
    for line in lines:
        if key in line:
            print("   ", line.split("LogTheatreGenAnimBake: ", 1)[-1][:400])
end = [x for x in lines if "=== Route.Bake END" in x]
ok = verdict("the bake ended without failing", bool(end) and "FAILED" not in end[-1], end[-1][-200:] if end else "no END line")  # noqa: F405
ok &= verdict("the clip started (PAIRED CLIP START)", any("PAIRED CLIP START" in x for x in lines))  # noqa: F405
# C5: a takedown whose catalogue entry says victimEnds "ragdoll" falls at its trigger (no hand-back); any other ends with the hand-back.
rag = [x for x in lines if "PAIR RAGDOLL" in x and "started t=" in x]
ok &= verdict("the victim fell (PAIR RAGDOLL) or handed back", bool(rag) or any("PAIRED CLIP HAND-BACK" in x for x in lines))  # noqa: F405
gate = [x for x in lines if "PAIR RAGDOLL" in x and ("PASS" in x or "FAIL" in x)]
if gate:
    ok &= verdict("ragdoll determinism vs the previous simulation (0.5 cm / 1 deg)", "PASS" in gate[-1], gate[-1][-160:])  # noqa: F405
else:
    print("  (ragdoll determinism: run c4a_victim_bake.py again - the second Record logs PASS / FAIL against the first)")

bake = view.get("bake") or {}
rows = {(r["mark"], r["beat"]): r for r in bake.get("timings", [])}
beat = view["marks"][0]["beats"][-1]["name"]
row = rows.get(("m001", beat), {})
start = row.get("clip_start_seconds")
ok &= verdict("record: pair_clip / pair_clip_id / clip_start_seconds / clip_start_pose present",  # noqa: F405
              all(row.get(k) is not None for k in ("pair_clip", "pair_clip_id", "clip_start_seconds", "clip_start_pose")),
              "%s %s start=%s pose=%s" % (row.get("pair_clip"), row.get("pair_clip_id"), start, row.get("clip_start_pose")))
ok &= verdict("clip starts at 3.000 s +- 1 step", start is not None and abs(start - 3.0) <= DT + 1e-9, "start=%r" % start)  # noqa: F405
ok &= verdict("the takedown beat begins with the clip", start is not None and row.get("arrive_seconds") is not None  # noqa: F405
              and abs(row["arrive_seconds"] - start) <= DT + 1e-9, "beat arrive=%r" % row.get("arrive_seconds"))
ok &= verdict("no clip-list `clip` on the paired row (fingerprint rule)", row.get("clip") is None)  # noqa: F405
fp = bake.get("solver_fingerprint") or ""
ok &= verdict("fingerprint carries ;pair= and ;pairs=", ";pair=" in fp and ";pairs=" in fp, fp[-120:])  # noqa: F405
ok &= verdict("the take reads FRESH after the record (not permanently out of date)", view["state"] == "FRESH", view["state"])  # noqa: F405
print("C4a victim check:", "ALL PASS" if ok else "SOMETHING FAILED (lines above)")
