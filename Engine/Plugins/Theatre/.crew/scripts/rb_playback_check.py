# Route bake test 2b (2026-10-12; arrival rule + stop-creep checks added 2026-10-13): check the beat-playback bake started by
# rb_playback_bake.py. Read-only.
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/rb_playback_check.py"
import sys
sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import importlib, rb_lib
importlib.reload(rb_lib)
from rb_lib import *

view = find_take([[], ["turn", "idle", "turn"], ["turn"]])
if not view:
    raise SystemExit("no beat-playback take on paler_1 - run rb_playback_bake.py first")
tp = view["take_path"]
stop, goal = view["marks"][1], view["marks"][2]
bake = view.get("bake") or {}
print("take", tp, "| state", view["state"], "| active", view["is_active"])
ok = True

print("=== record")
ok &= verdict("take FRESH and active", view["state"] == "FRESH" and view["is_active"] is True, f"{view['state']} active={view['is_active']}")
ok &= verdict("outcome complete", bake.get("outcome") == "complete", str(bake.get("outcome")))
want_start = view["shot_start_frame"] - 120
ok &= verdict("cache starts 5 s (120 frames) before the shot - the timeline section starts there", bake.get("start_frame") == want_start,
              f"start_frame {bake.get('start_frame')} want {want_start}, end_frame {bake.get('end_frame')}, shot end {view.get('shot_end_frame')}")
ok &= verdict("cache ends between shot end + 5 s and + 15 s",
              view.get("shot_end_frame") is not None and view["shot_end_frame"] + 120 <= (bake.get("end_frame") or 0) <= view["shot_end_frame"] + 360)
rows = {(r["mark"], r.get("beat")): r for r in bake.get("timings", [])}
want_rows = sum(1 + len(m["beats"]) for m in view["marks"])
ok &= verdict("a timing row for every mark and beat", len(rows) == want_rows, f"{len(rows)} of {want_rows}")
b = [rows.get((stop["name"], x["name"])) for x in stop["beats"]]
srow = rows.get((stop["name"], None))
if all(b) and srow:
    t0 = b[0]["arrive_seconds"]
    offs = [r["arrive_seconds"] - t0 for r in b]
    leave = srow["leave_seconds"] - t0
    print("  stop", stop["name"], "beats begin at arrival +", [round(o, 3) for o in offs], "| leaves at +", round(leave, 3), "| mark arrive", srow["arrive_seconds"])
    for want, got, what in ((0.75, offs[1], "idle begins ~0.75 s after arrival"), (2.75, offs[2], "second turn begins ~2.75 s after arrival"),
                            (3.5, leave, "leaves ~3.5 s after arrival")):
        ok &= verdict(what + " (within one frame)", abs(got - want) <= FRAME + 1e-6, f"{got:.4f} s")
# The arrival rule (2026-10-13): a mark arrives on the step its beats begin with the character on the mark - one number for both rows.
for mk in (stop, goal):
    mrow = rows.get((mk["name"], None))
    brows = [rows.get((mk["name"], x["name"])) for x in mk["beats"]]
    if mrow and brows and all(brows) and "arrive_seconds" in mrow:
        ok &= verdict(f"{mk['name']}: first beat begins exactly at the mark's arrive", abs(brows[0]["arrive_seconds"] - mrow["arrive_seconds"]) < 1e-6,
                      f"beat {brows[0]['arrive_seconds']:.4f} mark {mrow['arrive_seconds']:.4f}")
        ok &= verdict(f"{mk['name']}: no beat begins before the mark arrives", all(r["arrive_seconds"] >= mrow["arrive_seconds"] - 1e-6 for r in brows),
                      str([round(r["arrive_seconds"], 4) for r in brows]))
    else:
        ok &= verdict(f"{mk['name']}: mark row + beat rows present", False)

print("=== log (run 0's per-beat lines)")
sec = bake_section(log_lines(), tp)
if not sec:
    ok &= verdict("found this take's '=== Route.Bake BEGIN' in the log", False)
else:
    for line in sec:
        if (" beat " in line and ("hold " in line)) or ": LEFT at yaw" in line or "READBACK" in line or "=== Route.Bake END" in line                 or ": ARRIVED" in line or "[creep-probe]" in line or "arrival rule" in line or "reached by STALL" in line or ": arrive " in line:
            print("   ", line.split("LogTheatreGenAnimBake: ")[-1].strip())
    beat_t = [float(m.group(1)) for line in sec for m in [re.search(r"t=([\d.]+)s mark " + re.escape(stop["name"]) + r" beat ", line)] if m]
    left = {}
    for line in sec:
        m = re.search(r"t=([\d.]+)s mark (\S+): LEFT at yaw ([-\d.]+)deg \| yaw when its beats began ([-\d.]+)deg \| planned arrival heading (\S+) \| planned departure ([-\d.]+)deg \(left ([-+\d.]+)deg", line)
        if m:
            left[m.group(2)] = dict(t=float(m.group(1)), yaw=float(m.group(3)), began=float(m.group(4)), arrival=m.group(5), departure=float(m.group(6)), off=float(m.group(7)))
    if len(beat_t) >= 3 and stop["name"] in left:
        t0 = beat_t[0]
        print("  log: stop beats at +", [round(t - t0, 3) for t in beat_t[:3]], "| LEFT at +", round(left[stop["name"]]["t"] - t0, 3))
        for want, got, what in ((0.75, beat_t[1] - t0, "log: idle line ~0.75 s after the first turn line"),
                                (2.75, beat_t[2] - t0, "log: second turn line ~2.75 s after"),
                                (3.5, left[stop["name"]]["t"] - t0, "log: LEFT line ~3.5 s after")):
            ok &= verdict(what + " (within one frame)", abs(got - want) <= FRAME + 1e-6, f"{got:.4f} s")
        L = left[stop["name"]]
        ok &= verdict("stop: yaw on leaving == the arrival heading the turns were planned from (+-0.01 deg)", abs(L["off"]) <= 0.01,
                      f"left at {L['yaw']:.3f}, planned arrival heading {L['arrival']}, planned departure {L['departure']:.3f}, off {L['off']:+.3f}")
        print(f"  info: the live yaw when the stop's beats began was {L['began']:.3f} deg ({delta_deg(L['departure'], L['began']):+.3f} from the path heading; orient-to-movement lag, not gated)")
    else:
        ok &= verdict("log: three beat lines and a LEFT line for the stop", False, f"{len(beat_t)} beat lines, LEFT {'yes' if stop['name'] in left else 'no'}")
    if goal["name"] in left:
        G = left[goal["name"]]
        ok &= verdict("goal: final yaw == the face direction (-X = 180 deg) (+-0.01 deg)",
                      abs(G["off"]) <= 0.01 and abs(delta_deg(G["departure"], 180.0)) <= 0.01,
                      f"left at {G['yaw']:.3f}, planned departure {G['departure']:.3f}")
    else:
        ok &= verdict("log: a LEFT line for the goal", False)
    # Stop-creep fix (2026-10-13): the stop and the goal arrive on their predicted time (were +46.5 / +46.3 frames), nothing stalls.
    arr = {}
    for line in sec:
        m = re.search(r"mark (\S+) (START|STOP|GOAL): arrive ([\d.]+)s \(predicted ([\d.]+)s, ([-+\d.]+) frames\)", line)
        if m:
            arr[m.group(1)] = (float(m.group(3)), float(m.group(4)), float(m.group(5)))
    for mk in (stop, goal):
        a = arr.get(mk["name"])
        ok &= verdict(f"log: {mk['name']} arrives within 2 frames of its prediction", a is not None and abs(a[2]) <= 2.0,
                      f"arrive {a[0]:.3f} predicted {a[1]:.3f} ({a[2]:+.2f} frames)" if a else "no arrive line")
    ok &= verdict("log: no mark reached by STALL", not any("reached by STALL" in line for line in sec))
    arrived = [float(m.group(1)) for line in sec for m in [re.search(r"t=([\d.]+)s mark " + re.escape(stop["name"]) + r": ARRIVED", line)] if m]
    if arrived and beat_t:
        ok &= verdict("log: the stop's ARRIVED line and its first beat line carry the same time", abs(arrived[0] - beat_t[0]) < 1e-6,
                      f"ARRIVED {arrived[0]:.3f}, first beat {beat_t[0]:.3f}")
    else:
        print("  info: no ARRIVED line for the stop (it was not dispatched mid-glide) - the first beat line is its arrival")
    ok &= verdict("READBACK PASS", any("=== READBACK PASS" in line for line in sec))
    ok &= verdict("=== Route.Bake END OK", any("=== Route.Bake END OK" in line for line in sec))
print("=== OVERALL", "PASS" if ok else "FAIL")
