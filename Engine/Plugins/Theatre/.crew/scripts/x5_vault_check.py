# X5 (doc 89a, slice X5): check the traversal bake started by x5_vault_bake.py. Read-only (the preview is read-only too).
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/x5_vault_check.py" mantle
#                py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/x5_vault_check.py" vault
# Checks: BEGIN / END OK, root determinism 0 (<= 0.001 cm), READBACK PASS, the take FRESH + active + complete, the record's traversal
# row (source auto for the mantle / stored for the vault, clip, measured hand-off / hand-back), hand-off within ONE frame of the
# preview's take-off time, hand-back within one frame of the preview's landing time, and where it ends: ON the top (mantle - the
# hand-back on the top's height, the GOAL at rest on its mark - or, when the clip lands at or past the mark (lead ruling 2026-10-13,
# "yes, treat landing as arrival"), at rest on the landing, no further from the mark than the reported distance) / PAST the box
# (vault - the hand-back beyond the far face).
import sys
sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import importlib, re, x5_lib  # noqa: E401
importlib.reload(x5_lib)
from x5_lib import *  # noqa: F401,F403

which = which_arg()
lo, hi = box_bounds()
top = hi[2]
view = find(which, top)
if not view:
    raise SystemExit(f"no X5 {which} take on paler_1 - run x5_vault_bake.py {which} first")
tp = view["take_path"]
obstacle_mark = view["marks"][2 if which == "mantle" else 1]["name"]
bake = view.get("bake") or {}
print(f"=== X5 {which} check: take {tp} | state {view['state']} | active {view['is_active']} | obstacle mark {obstacle_mark}")
ok = True

print("=== record")
ok &= verdict("take FRESH and active", view["state"] == "FRESH" and view["is_active"] is True, f"{view['state']} active={view['is_active']}")
ok &= verdict("outcome complete", bake.get("outcome") == "complete", str(bake.get("outcome")))
rows = bake.get("traversals") or []
for r in rows:
    print("  row:", {k: (round(v, 3) if isinstance(v, float) else v) for k, v in r.items()})
row = next((r for r in rows if r["mark"] == obstacle_mark), None)
ok &= verdict(f"one traversal row, on {obstacle_mark}", len(rows) == 1 and row is not None, f"{len(rows)} row(s)")
want_source = "auto" if which == "mantle" else "stored"
if row:
    ok &= verdict(f"source {want_source}", row["source"] == want_source, row["source"])
    ok &= verdict("class plays the kind (mantle: mantle|climb by the 150 cm split; vault: vault)",
                  row["class"] in (("mantle", "climb") if which == "mantle" else ("vault",)), f"{row['kind']} -> {row['class']}, height {row['height_cm']:.1f} cm")
    ok &= verdict("clip recorded (an object path)", isinstance(row.get("clip"), str) and row["clip"].startswith("/"), str(row.get("clip")))
    ok &= verdict("obstacle recorded", row.get("obstacle_path") == OBST, str(row.get("obstacle_path")))
    ok &= verdict("measured hand-off and hand-back recorded", row.get("hand_off_seconds") is not None and row.get("hand_back_seconds") is not None,
                  f"{row.get('hand_off_seconds')} / {row.get('hand_back_seconds')}")
    if which == "mantle":
        ok &= verdict("rise recorded (automatic)", row.get("rise_cm") is not None, str(row.get("rise_cm")))
    ok &= verdict("decision recorded and in the solver fingerprint", bool(row.get("decision"))
                  and ("traversal@" + obstacle_mark + "=" + row["decision"]) in (bake.get("solver_fingerprint") or ""), row.get("decision"))

print("=== against the preview (the same planner, read-only)")
res = preview(tp)
tr = next(iter(res.get("traversals") or []), None)
if res.get("ok") and tr and tr.get("used") and row and row.get("hand_off_seconds") is not None:
    d_off = (row["hand_off_seconds"] - tr["take_off_seconds"]) / FRAME
    ok &= verdict("hand-off within one frame of the preview's take-off", abs(d_off) <= 1.0 + 1e-6,
                  f"bake {row['hand_off_seconds']:.4f} s vs preview {tr['take_off_seconds']:.4f} s ({d_off:+.2f} frames)")
    if row.get("hand_back_seconds") is not None:
        d_back = (row["hand_back_seconds"] - tr["landing_seconds"]) / FRAME
        ok &= verdict("hand-back within one frame of the preview's landing", abs(d_back) <= 1.0 + 1e-6,
                      f"bake {row['hand_back_seconds']:.4f} s vs preview {tr['landing_seconds']:.4f} s ({d_back:+.2f} frames)")
    ok &= verdict("the bake played the clip the preview chose", tr.get("clip") == row.get("clip"), f"{tr.get('clip')} vs {row.get('clip')}")
else:
    ok &= verdict("the preview has the used traversal and the record its hand-off", False, f"{res.get('failed_stage')} {res.get('message')}")

print("=== log")
sec = bake_section(log_lines(), tp)
if not sec:
    ok &= verdict("found this take's '=== Route.Bake BEGIN' in the log", False)
else:
    for line in sec:
        if ("TRAVERSAL" in line or "HAND-OFF" in line or "HAND-BACK" in line or "root determinism" in line or "READBACK" in line
                or "=== Route.Bake" in line or ": arrive " in line or "traversal" in line):
            print("   ", line.split("LogTheatreGenAnimBake: ")[-1].strip())
    ok &= verdict("=== Route.Bake BEGIN", any("=== Route.Bake BEGIN" in line for line in sec))
    ok &= verdict("TRAVERSAL ... PLAYED line", any(("TRAVERSAL " + obstacle_mark + " PLAYED") in line for line in sec))
    det = [m for line in sec for m in [re.search(r"root determinism (PASS|FAIL): max ([\d.]+)cm", line)] if m]
    ok &= verdict("root determinism PASS at <= 0.001 cm through the traversal", bool(det) and det[-1].group(1) == "PASS" and float(det[-1].group(2)) <= 0.001,
                  det[-1].group(0) if det else "no determinism line (Theatre.GenAnim.Bake.VerifyRootDeterminism 1?)")
    ok &= verdict("READBACK PASS", any("=== READBACK PASS" in line for line in sec))
    ok &= verdict("=== Route.Bake END OK", any("=== Route.Bake END OK" in line for line in sec))
    back = [m for line in sec for m in [re.search(r"traversal \S+: HAND-BACK \((.*?)\) at X=([-\d.]+) Y=([-\d.]+) Z=([-\d.]+)", line)] if m]
    if back and row:
        hx, hy, hz = (float(back[-1].group(i)) for i in (2, 3, 4))
        if which == "mantle":
            ok &= verdict("handed back ON the top (root within 5 cm of the top's height)", abs(hz - top) <= 5.0, f"root Z {hz:.2f}, top {top:.2f} ({back[-1].group(1)})")
            arr = [m for line in sec for m in [re.search(r"mark " + re.escape(obstacle_mark) + r" GOAL: arrive ([\d.]+)s .*?rest ([\d.]+)cm", line)] if m]
            # Lead ruling 2026-10-13 ("yes, treat landing as arrival"): a mantle landing at or past its mark ARRIVES at the landing. The
            # bake then measures the rest from where the clip left the feet and appends "| arrives at the landing: planned Xcm past the
            # mark (Ycm from it), ..., Wcm from the authored mark". At rest on the mark = within D13 of the arrival AND no further from the
            # authored mark than the reported landing offset Y (+ D13).
            land = [m for line in sec for m in [re.search(r"mark " + re.escape(obstacle_mark) + r" GOAL: arrive .*?\| arrives at the landing: planned ([-\d.]+)cm past the mark \(([\d.]+)cm from it\).*?, ([\d.]+)cm from the authored mark", line)] if m]
            if land:
                planned_past, reported, authored = (float(land[-1].group(i)) for i in (1, 2, 3))
                ok &= verdict("the GOAL arrived AT THE LANDING (no walk back) and came to rest there (D13: <= 5 cm)", bool(arr) and float(arr[-1].group(2)) <= 5.0,
                              arr[-1].group(0) if arr else "no GOAL arrive line")
                ok &= verdict(f"... past the mark within the reported distance ({authored:.2f} cm from the authored mark <= {reported:.1f} + 5 cm)",
                              authored <= reported + 5.0, f"planned {planned_past:.1f} cm past along the crossing, {reported:.1f} cm from it")
                pa = (tr or {}).get("arrival") or {}
                ok &= verdict("the preview says the same (traversals[].arrival.at_landing)", pa.get("at_landing") is True, str(pa.get("text")))
            else:
                ok &= verdict("the GOAL on the top came to rest on its mark (D13: <= 5 cm)", bool(arr) and float(arr[-1].group(2)) <= 5.0,
                              arr[-1].group(0) if arr else "no GOAL arrive line")
        else:
            d = row["cross_direction"]
            n = (d[0] ** 2 + d[1] ** 2) ** 0.5 or 1.0
            ux, uy = d[0] / n, d[1] / n
            cp = row["cross_point"]
            far = max((x - cp[0]) * ux + (y - cp[1]) * uy for x in (lo[0], hi[0]) for y in (lo[1], hi[1]))
            past = (hx - cp[0]) * ux + (hy - cp[1]) * uy
            ok &= verdict("handed back PAST the box (beyond its far face along the crossing)", past > far,
                          f"{past:.1f} cm along the crossing vs the far face at {far:.1f} cm ({back[-1].group(1)})")
            ok &= verdict("handed back on the ground beyond (root within 5 cm of the start's height)", abs(hz - view["marks"][0]["location"][2]) <= 5.0,
                          f"root Z {hz:.2f}")
    else:
        ok &= verdict("a HAND-BACK line in the log", False)
print("=== OVERALL", "PASS" if ok else "FAIL")
