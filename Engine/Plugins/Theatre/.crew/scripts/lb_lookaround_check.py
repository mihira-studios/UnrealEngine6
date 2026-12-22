# Look-around Route bake check (doc 84, 2026-10-13): checks the bake lb_lookaround_bake.py started. READ-ONLY (the preview it runs
# writes nothing).
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lb_lookaround_check.py"
# Checks: the record names the clip the resolver must pick (default = first listed, or the beat's variant); the preview timed the
# same clip; the beat's baked begin / length are within one frame of the preview's; the montage really played (log); root
# determinism 0; READBACK PASS; END OK.
import sys
sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import importlib, lb_lib
importlib.reload(lb_lib)
from lb_lib import *

view = find_take(SIGNATURE)
if not view:
    raise SystemExit("no look-around take on paler_1 - run lb_lookaround_bake.py first")
tp = view["take_path"]
stop, beat = look_beat(view)
want = expected_clip(beat.get("variant"))
bake = view.get("bake") or {}
print("take", tp, "| state", view["state"], "| active", view["is_active"], "| beat", beat["name"], "variant", repr(beat.get("variant")))
print("  expected clip", want)
ok = True

print("=== record")
ok &= verdict("take FRESH and active", view["state"] == "FRESH" and view["is_active"] is True, f"{view['state']} active={view['is_active']}")
ok &= verdict("outcome complete", bake.get("outcome") == "complete", str(bake.get("outcome")))
rows = {(r["mark"], r.get("beat")): r for r in bake.get("timings", [])}
brow, mrow = rows.get((stop["name"], beat["name"])), rows.get((stop["name"], None))
ok &= verdict("the record has the beat row and the stop row", bool(brow and mrow))
if brow:
    ok &= verdict("the record names the clip" + (" (the variant's)" if beat.get("variant") else " (the default: first listed)"),
                  want is not None and brow.get("clip") == want, f"record {brow.get('clip')}")

print("=== preview (read-only) vs bake")
pre = call("querylib.preview_route_take_solve", stage_path=S, shot=SH, take_path=tp)
if not pre.get("ok"):
    ok &= verdict("preview solved", False, f"{pre.get('failed_stage')}: {pre.get('message')}")
else:
    pm = next(m for m in pre["marks"] if m["name"] == stop["name"])
    pb = next(b for b in pm["beats"] if b["name"] == beat["name"])
    print(f"  preview: stop arrive {pm['predicted_arrive_seconds']:.4f} s, beat offset {pb.get('offset_seconds')}, duration {pb.get('duration_seconds')}, "
          f"clip {pb.get('clip')} ({pb.get('clip_seconds')} s), status {pb.get('status')}/{pb.get('timing')}")
    ok &= verdict("the preview timed the same clip", pb.get("clip") == want, str(pb.get("clip")))
    ok &= verdict("the preview models the beat (timed from the clip)", pb.get("status") == "modeled" and pb.get("duration_seconds") is not None,
                  f"{pb.get('status')} / {pb.get('reason')}")
    if brow and pb.get("duration_seconds") is not None and pb.get("offset_seconds") is not None:
        p_begin = pm["predicted_arrive_seconds"] + pb["offset_seconds"]
        b_len = brow["leave_seconds"] - brow["arrive_seconds"]
        ok &= verdict("beat begins within one frame of the preview", abs(brow["arrive_seconds"] - p_begin) <= FRAME + 1e-6,
                      f"bake {brow['arrive_seconds']:.4f} preview {p_begin:.4f} ({(brow['arrive_seconds'] - p_begin) / FRAME:+.2f} frames)")
        ok &= verdict("beat lasts the preview's time within one frame", abs(b_len - pb["duration_seconds"]) <= FRAME + 1e-6,
                      f"bake {b_len:.4f} preview {pb['duration_seconds']:.4f} ({(b_len - pb['duration_seconds']) / FRAME:+.2f} frames)")
        ok &= verdict("the beat begins on the stop's arrival (arrival rule)", abs(brow["arrive_seconds"] - mrow["arrive_seconds"]) < 1e-6,
                      f"beat {brow['arrive_seconds']:.4f} mark {mrow['arrive_seconds']:.4f}")
        ok &= verdict("the stop is left when the beat ends", abs(brow["leave_seconds"] - mrow["leave_seconds"]) < 1e-6,
                      f"beat {brow['leave_seconds']:.4f} mark {mrow['leave_seconds']:.4f}")

print("=== log")
sec = bake_section(log_lines(), tp)
if not sec:
    ok &= verdict("found this take's '=== Route.Bake BEGIN' in the log", False)
else:
    for line in sec:
        if "MONTAGE" in line or "clip facts" in line or "beat clips:" in line or "READBACK" in line or "root determinism" in line \
                or "=== Route.Bake END" in line or (" beat " in line and stop["name"] in line and "hold " in line) or "LEFT at yaw" in line:
            print("   ", line.split("LogTheatreGenAnimBake: ")[-1].strip())
    started = [line for line in sec if ": MONTAGE " in line and " started at clip position " in line]
    finished = [re.search(r"MONTAGE (\S+) finished .*?slot weight ([\d.]+): ([\d.]+)s played\)", line) for line in sec if ": MONTAGE " in line and " finished " in line]
    finished = [m for m in finished if m]
    ok &= verdict("log: the montage started once on run 0, with the expected clip", len(started) == 1 and want is not None and want in started[0],
                  f"{len(started)} start line(s)")
    # The baker prints "plays 4.7333 s (length ..." (a space before the unit).
    facts = [re.search(r"plays ([\d.]+) ?s \(length", line) for line in sec if "clip facts:" in line]
    clip_s = float(facts[0].group(1)) if facts and facts[0] else None
    if finished and clip_s is not None:
        ok &= verdict("log: the montage played its whole clip (within one frame)", abs(float(finished[0].group(3)) - clip_s) <= FRAME + 1e-6,
                      f"played {finished[0].group(3)} s of {clip_s:.4f} s")
        ok &= verdict("log: the anim graph showed the clip (its slot weight rose above 0; 1.000 expected mid-clip)", float(finished[0].group(2)) > 0.0,
                      f"max slot weight {finished[0].group(2)}")
    else:
        ok &= verdict("log: a MONTAGE finished line and a clip-facts line", False, f"finished {len(finished)}, facts {clip_s}")
    det = [re.search(r"root determinism (PASS|FAIL): max ([\d.]+)cm", line) for line in sec]
    det = [m for m in det if m]
    ok &= verdict("root determinism 0 (Theatre.GenAnim.Bake.VerifyRootDeterminism 1)", bool(det) and det[-1].group(1) == "PASS" and float(det[-1].group(2)) == 0.0,
                  f"{det[-1].group(0) if det else 'no determinism line - was the CVar on?'}")
    ok &= verdict("READBACK PASS", any("=== READBACK PASS" in line for line in sec))
    ok &= verdict("=== Route.Bake END OK", any("=== Route.Bake END OK" in line for line in sec))
    ok &= verdict("no 'NOT played' warning", not any("was NOT played" in line for line in sec))
print("=== OVERALL", "PASS" if ok else "FAIL")
