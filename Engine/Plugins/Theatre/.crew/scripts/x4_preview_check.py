# X4 (doc 89a + doc 89 lead rulings 2026-10-13) - traversal planning + preview check. Run in the UE editor with cor sc_02
# <test_target.SHOT> entered:
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/x4_preview_check.py"
#
# Writes at most TWO route files (Route takes on /world/sc_02/chr/paler_1, reused on later runs, never stacked):
#   VAULT  : START -> a pass-through mark on /world/sc_02/prp/dirtester_1 (stored "Pass by: vault", pinned) -> GOAL past the box.
#   MANTLE : START -> a mark ON TOP of dirtester_1 with a stored "Arrive by: mantle" (an override; see C below for the automatic one).
# Everything else is previewed AS DATA (nothing saved):
#   A. vault take, saved                  -> times: take-off / O (= crossing) / landing / goal; the polyline goes over the box.
#   B. the same marks WITHOUT the event    -> walks around; the preview lists a "vault available" suggestion.
#   C. mantle marks WITHOUT any event      -> mantle / climb AUTOMATICALLY (marks[].traversal.source == "auto"), nothing stored.
#   D. mantle take, saved (stored event)  -> source "stored" overrides the automatic one.
# Prints PASS / FAIL per check; the preview is read-only, so re-running is free.
import base64, json, sys, importlib as _il  # noqa: E401
import unreal
from scripts.theatre_dispatch import theatre_dispatch

sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import test_target as _tt  # noqa: E402
_il.reload(_tt)
import theatre_py.python.utils.ue_bridge as _ueb  # noqa: E402

S, SH = _tt.STAGE, _tt.SHOT
P = "/world/sc_02/chr/paler_1"
OBST = "/world/sc_02/prp/dirtester_1"
FPS_NOTE = "seconds from the shot start"


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


def check(label, ok, detail=""):
    print(f"  {'PASS' if ok else 'FAIL'}  {label}{(' - ' + str(detail)) if detail else ''}")
    return ok


def box_bounds(prim_path):
    """World AABB of everything the stage generated under prim_path (min, max) - from the stage, not from a guess."""
    actor = _ueb.find_stage_actor()
    if actor is None:
        raise RuntimeError("no USD stage actor in the level")
    comp = actor.get_generated_component(prim_path)
    if comp is None:
        raise RuntimeError(f"{prim_path} has nothing generated on the stage (loaded? visible?)")
    parts = [comp] + list(comp.get_children_components(True))
    lo, hi = [1e18] * 3, [-1e18] * 3
    for c in parts:
        if not isinstance(c, unreal.PrimitiveComponent):
            continue
        origin, extent, _ = unreal.SystemLibrary.get_component_bounds(c)
        for i, (o, e) in enumerate(zip((origin.x, origin.y, origin.z), (extent.x, extent.y, extent.z))):
            lo[i] = min(lo[i], o - e)
            hi[i] = max(hi[i], o + e)
    if lo[0] > hi[0]:
        raise RuntimeError(f"{prim_path} has no primitive with bounds")
    return lo, hi


def fmt(v):
    return "None" if v is None else (f"{v:.3f}" if isinstance(v, float) else str(v))


def show(res, label):
    print(f"--- {label}: ok={res.get('ok')} {res.get('failed_stage') or ''} {res.get('message') or ''}")
    for m in res.get("marks", []):
        t = m.get("traversal") or {}
        print(f"  mark {m['name']} {m['route_kind']}: arrive {fmt(m['predicted_arrive_seconds'])}s leave {fmt(m['predicted_leave_seconds'])}s"
              f" | traversal source={t.get('source')} kind={t.get('kind')} class={t.get('class')} rise={fmt(t.get('rise_cm'))}"
              f" used={t.get('used')} {t.get('code') or ''} {t.get('reason') or ''}"
              f" | suggestion={(t.get('suggestion') or {}).get('text')}")
    for t in res.get("traversals", []) or []:
        print(f"  traversal {t['event']} [{t['source']}] {t['kind']} over {t['obstacle_path']}: used={t['used']} {t['code']} {t['reason']}")
        print(f"     class {t['class']} height {fmt(t['height_cm'])} depth {fmt(t['depth_cm'])} clip {t['clip']} (for {t['chosen_for_gait']},"
              f" reselected {t['gait_reselected']}) entry {fmt(t['entry_speed_cm_s'])} exit {fmt(t['exit_speed_cm_s'])} cm/s")
        print(f"     take-off {t['take_off']} @ {fmt(t['take_off_seconds'])}s | crossing @ {fmt(t['crossing_seconds'])}s"
              f" | landing {t['landing']} @ {fmt(t['landing_seconds'])}s  ({FPS_NOTE})")
        for w in t.get("warnings") or []:
            print("     warning:", w)
    for key in ("suggestions", "ignored", "warnings", "traversal_notes"):
        for line in res.get(key) or []:
            print(f"  {key}: {line}")
    print("  decision:", res.get("traversal_decision"))


def find_take(match):
    for t in call("querylib.list_route_takes", stage_path=S, shot=SH)["takes"]:
        if t.get("prim_path") == P and t.get("body") == "character":
            view = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=t["take_path"])
            if match(view):
                return t["take_path"], view
    return None, None


def repin_if_stale(tp, mark_name, event_name, res):
    """The pin the marks give is in the preview (pin_point / pin_direction); a stale stored pin is INVALID PIN_STALE -> re-pin once."""
    tr = next((t for t in res.get("traversals") or [] if t["event"] == event_name), None)
    if tr and tr["code"] == "PIN_STALE" and tr["pin_point"] and tr["pin_direction"]:
        print(f"  re-pinning {event_name}: {tr['stored_pin_direction']} -> {tr['pin_direction']}")
        call("animlib.set_route_event", stage_path=S, shot=SH, take_path=tp, mark_name=mark_name, event_name=event_name,
             cross_point=tr["pin_point"], cross_direction=tr["pin_direction"])
        return call("querylib.preview_route_take_solve", stage_path=S, shot=SH, take_path=tp)
    return res


# ---- the obstacle, from the stage
lo, hi = box_bounds(OBST)
cx, cy = (lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2
top = hi[2]
print(f"=== X4: {OBST} bounds min {lo} max {hi}  (centre {cx:.1f},{cy:.1f}; top {top:.1f}; {hi[0]-lo[0]:.0f} x {hi[1]-lo[1]:.0f} x {hi[2]-lo[2]:.0f} cm)")

# ---- A. the vault take: START -> O on the box (pass through) -> GOAL past the box, square-on along +X


def _is_vault_take(v):
    ms = v.get("marks", [])
    return len(ms) == 3 and [e.get("kind") for e in ms[1].get("events", [])] == ["vault"] and ms[1]["events"][0].get("obstacle_path") == OBST


tp, view = find_take(_is_vault_take)
if tp is None:
    t = call("animlib.create_route_take", stage_path=S, shot=SH, prim_path=P, save=True)
    tp = t["take_path"]
    sx, sy, sz = t["marks"][0]["location"]
    oy = min(max(sy, lo[1] + 60.0), hi[1] - 60.0)   # keep the crossing off the face's ends (agent radius + margin)
    o = [cx, oy, top]
    g = [hi[0] + 300.0, oy, sz]
    m2 = call("animlib.add_route_mark", stage_path=S, shot=SH, take_path=tp, location=o)["mark_name"]
    call("animlib.add_route_mark", stage_path=S, shot=SH, take_path=tp, location=g)
    # The tray writes the pin from TheatreRouteCrossing; here a square-on +X guess, re-pinned from the preview if stale.
    call("animlib.add_route_event", stage_path=S, shot=SH, take_path=tp, mark_name=m2, kind="vault", obstacle_path=OBST,
         cross_point=o, cross_direction=[1.0, 0.0, 0.0])
    view = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=tp)
    print("created vault take", tp)
else:
    print("reusing vault take", tp)
marks = view["marks"]
m2, ev = marks[1]["name"], marks[1]["events"][0]["name"]
print("=== A. vault take (saved, stored Pass by: vault)")
res = call("querylib.preview_route_take_solve", stage_path=S, shot=SH, take_path=tp)
res = repin_if_stale(tp, m2, ev, res)
show(res, "A")
tr = next((t for t in res.get("traversals") or [] if t["event"] == ev), None)
if res.get("ok") and tr:
    check("A1 the vault is used (valid)", tr["used"], f"{tr['code']} {tr['reason']}")
    mo = res["marks"][1]
    if tr["used"]:
        check("A2 O's time = take-off + time to the ledge", abs(mo["predicted_arrive_seconds"] - (tr["take_off_seconds"] + tr["seconds_to_ledge"])) < 1e-6,
              f"O {mo['predicted_arrive_seconds']:.3f} vs {tr['take_off_seconds']:.3f} + {tr['seconds_to_ledge']:.3f}")
        check("A3 crossing == O's arrive == O's leave (passed mid-clip)",
              abs(tr["crossing_seconds"] - mo["predicted_arrive_seconds"]) < 1e-6 and abs(mo["predicted_leave_seconds"] - mo["predicted_arrive_seconds"]) < 1e-9)
        check("A4 landing = take-off + hand-back", abs(tr["landing_seconds"] - (tr["take_off_seconds"] + tr["seconds_to_hand_back"])) < 1e-6)
        poly = res["driven_polyline"]
        seg = poly[tr["take_off_driven_index"]:tr["landing_driven_index"] + 1]
        print("  polyline take-off -> landing:", [[round(c, 1) for c in p] for p in seg])
        over = any(lo[0] <= p[0] <= hi[0] and lo[1] <= p[1] <= hi[1] and p[2] >= top - 5.0 for p in seg)
        check("A5 the driven polyline crosses the box (a point over its footprint at its top)", over)
        check("A6 O is the AUTHORED mark (never snapped)", any(all(abs(a - b) < 1e-3 for a, b in zip(p, marks[1]["location"])) for p in seg))
        print(f"  TIMES: take-off {tr['take_off_seconds']:.3f}s | O {mo['predicted_arrive_seconds']:.3f}s | landing {tr['landing_seconds']:.3f}s"
              f" | goal {res['marks'][2]['predicted_arrive_seconds']:.3f}s  (frames {tr.get('take_off_frame')} / {tr.get('crossing_frame')}"
              f" / {tr.get('landing_frame')} / {res['marks'][2].get('predicted_arrive_frame')})")
else:
    check("A0 preview ran with a traversal", False, f"{res.get('failed_stage')} {res.get('message')}")

# ---- B. the same leg as data WITHOUT the event: walk around + a suggestion
print("=== B. same marks, no event (as data): walks around, suggests the vault")
data = [{"name": m["name"], "location": m["location"]} for m in (marks[0], marks[2])]
resb = call("querylib.preview_route_solve", stage_path=S, shot=SH, prim_path=P, marks=data)
show(resb, "B")
sug = (resb.get("marks") or [{}, {}])[1].get("traversal", {}).get("suggestion")
check("B1 a vault is SUGGESTED for the leg (nothing stored, nothing played)", bool(sug) and not resb.get("traversals"), sug and sug.get("text"))

# ---- C. a mark ON TOP, no event (as data): automatic mantle / climb


start = marks[0]["location"]
oy = min(max(start[1], lo[1] + 60.0), hi[1] - 60.0)
on_top = [cx, oy, top]
print("=== C. START -> a mark on top of the box, NO event (as data): automatic mantle / climb")
resc = call("querylib.preview_route_solve", stage_path=S, shot=SH, prim_path=P,
            marks=[{"name": "a", "location": start}, {"name": "b", "location": on_top}])
show(resc, "C")
tc = (resc.get("marks") or [{}, {}])[-1].get("traversal") or {}
check("C1 source auto, nothing stored", tc.get("source") == "auto", f"{tc.get('source')} {tc.get('detection', {}).get('reason')}")
check("C2 the class follows the rise (mantle <= 150 cm < climb)", tc.get("class") in ("mantle", "climb") and tc.get("rise_cm") is not None
      and (tc["class"] == "mantle") == (tc["rise_cm"] <= 150.0), f"{tc.get('class')} rise {tc.get('rise_cm')}")

# ---- D. the mantle take, saved, with a stored Arrive by: mantle (the override)


def _is_mantle_take(v):
    ms = v.get("marks", [])
    return len(ms) == 2 and [e.get("kind") for e in ms[1].get("events", [])] == ["mantle"] and ms[1]["events"][0].get("obstacle_path") == OBST


tpm, viewm = find_take(_is_mantle_take)
if tpm is None:
    t = call("animlib.create_route_take", stage_path=S, shot=SH, prim_path=P, save=True)
    tpm = t["take_path"]
    mm = call("animlib.add_route_mark", stage_path=S, shot=SH, take_path=tpm, location=on_top)["mark_name"]
    call("animlib.add_route_event", stage_path=S, shot=SH, take_path=tpm, mark_name=mm, kind="mantle", obstacle_path=OBST,
         cross_point=on_top, cross_direction=[1.0, 0.0, 0.0])
    viewm = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=tpm)
    print("created mantle take", tpm)
else:
    print("reusing mantle take", tpm)
print("=== D. mantle take (saved, stored Arrive by: mantle)")
resd = call("querylib.preview_route_take_solve", stage_path=S, shot=SH, take_path=tpm)
resd = repin_if_stale(tpm, viewm["marks"][1]["name"], viewm["marks"][1]["events"][0]["name"], resd)
show(resd, "D")
td = (resd.get("marks") or [{}, {}])[-1].get("traversal") or {}
check("D1 source stored (the override wins over the automatic one)", td.get("source") == "stored", td.get("source"))
check("D2 used (valid)", td.get("used"), f"{td.get('code')} {td.get('reason')}")
trd = next(iter(resd.get("traversals") or []), None)
if trd and trd.get("used"):
    print(f"  TIMES: take-off {trd['take_off_seconds']:.3f}s | hand on the ledge {trd['crossing_seconds']:.3f}s | landing (on top)"
          f" {trd['landing_seconds']:.3f}s | mark arrive {resd['marks'][-1]['predicted_arrive_seconds']:.3f}s")

print(f"=== X4 done. Console: Theatre.Route.PreviewSolve {tp}   /   Theatre.Route.PreviewSolve {tpm}")
