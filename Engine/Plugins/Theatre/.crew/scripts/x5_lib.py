# Shared helpers for the X5 traversal-bake scripts (x5_vault_bake.py / x5_vault_check.py), 2026-10-13. Not run on its own.
# Stage: cor sc_02 <test_target.SHOT> (sh002, fair game). Character: paler_1. Obstacle: /world/sc_02/prp/dirtester_1. Never bb3 sq01.
#
# Two takes, each made once and reused (never stacked):
#   MANTLE : START -> a STOP (idle 1 s) in front of the box -> the GOAL ON TOP of the box, NO event: the mantle / climb is AUTOMATIC
#            (doc 89 lead ruling "CLIMB IS AUTOMATIC" - nothing stored; the bake records the decision).
#   VAULT  : START -> a pass-through mark O on the box with a STORED, pinned vault ("Pass by: vault") -> the GOAL 300 cm past the box.
import sys
sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import importlib, rb_lib  # noqa: E401
importlib.reload(rb_lib)
from rb_lib import *  # noqa: F401,F403  (call, console, log_lines, bake_section, verdict, S, SH, P, FRAME)
import unreal
import theatre_py.python.utils.ue_bridge as _ueb

OBST = "/world/sc_02/prp/dirtester_1"


def box_bounds(prim_path=OBST):
    """World AABB of everything the stage generated under prim_path (min, max) - from the stage, not from a guess (x4_preview_check)."""
    actor = _ueb.find_stage_actor()
    if actor is None:
        raise RuntimeError("no USD stage actor in the level")
    comp = actor.get_generated_component(prim_path)
    if comp is None:
        raise RuntimeError(f"{prim_path} has nothing generated on the stage (loaded? visible?)")
    lo, hi = [1e18] * 3, [-1e18] * 3
    for c in [comp] + list(comp.get_children_components(True)):
        if not isinstance(c, unreal.PrimitiveComponent):
            continue
        origin, extent, _ = unreal.SystemLibrary.get_component_bounds(c)
        for i, (o, e) in enumerate(zip((origin.x, origin.y, origin.z), (extent.x, extent.y, extent.z))):
            lo[i] = min(lo[i], o - e)
            hi[i] = max(hi[i], o + e)
    if lo[0] > hi[0]:
        raise RuntimeError(f"{prim_path} has no primitive with bounds")
    return lo, hi


def _takes():
    for t in call("querylib.list_route_takes", stage_path=S, shot=SH)["takes"]:
        if t.get("prim_path") != P or t.get("body") != "character":
            continue
        try:
            yield call("querylib.get_route_take", stage_path=S, shot=SH, take_path=t["take_path"])
        except Exception:
            continue  # a take in a hard state is not ours


def is_mantle_take(v, top):
    ms = v.get("marks", [])
    return (len(ms) == 3 and [b.get("kind") for b in ms[1].get("beats", [])] == ["idle"] and not ms[2].get("events")
            and not ms[1].get("events") and abs(ms[2]["location"][2] - top) <= 5.0)


def is_vault_take(v):
    ms = v.get("marks", [])
    return len(ms) == 3 and [e.get("kind") for e in ms[1].get("events", [])] == ["vault"] and ms[1]["events"][0].get("obstacle_path") == OBST


def find(which, top):
    for v in _takes():
        if (which == "mantle" and is_mantle_take(v, top)) or (which == "vault" and is_vault_take(v)):
            return v
    return None


def preview(take_path):
    return call("querylib.preview_route_take_solve", stage_path=S, shot=SH, take_path=take_path)


def repin_if_stale(view, res):
    """A stored pin the marks no longer give is INVALID PIN_STALE (the bake refuses it): re-pin once from the preview, as the tray does."""
    m = view["marks"][1]
    if not m.get("events"):
        return res
    ev = m["events"][0]["name"]
    tr = next((t for t in res.get("traversals") or [] if t["event"] == ev), None)
    if tr and tr["code"] == "PIN_STALE" and tr["pin_point"] and tr["pin_direction"]:
        print(f"  re-pinning {ev}: {tr['stored_pin_direction']} -> {tr['pin_direction']}")
        call("animlib.set_route_event", stage_path=S, shot=SH, take_path=view["take_path"], mark_name=m["name"], event_name=ev,
             cross_point=tr["pin_point"], cross_direction=tr["pin_direction"])
        return preview(view["take_path"])
    return res


def which_arg():
    which = (sys.argv[1] if len(sys.argv) > 1 else "").lower()
    if which not in ("mantle", "vault"):
        raise SystemExit("usage: py \".../x5_vault_bake.py\" mantle|vault   (and the same for x5_vault_check.py)")
    return which
