"""Measure a kit gun's grip and foregrip from a calibrated hold, and write them onto the gun's KIT ITEM (doc 108, 2026-11-10).

What it writes, on the kit item's interface root prim (Content/BlockoutKit/props/<gun>/<gun>.usda, /<gun>):
  theatre:hold:grip      matrix4d  the prop's pivot in the holding JOINT's frame - exactly the hold's own grip convention
                                   (theatre:route:hold:grip: USD row vectors, joint units, rigid). Copied from the hold you captured.
  theatre:hold:foregrip  double3   the SUPPORT hand's point in the prop's own frame, stage units - what the Route bake already
                                   reads (animlib._route_upper.A_HOLD_FOREGRIP). Measured: where the stance clip puts the support
                                   hand (hand_l for a right-hand hold), relative to the gun placed by that grip.

Calibrate first, once per gun (any test shot; the shot is not changed by this script):
  1. A character holds the gun (prop tab: Held by <character>, right hand) and has a HIP stance; Play (or Record) it.
  2. Drag the gun into the hand until it sits right, then Capture grip (prop tab). Play again if you want to eyeball it.
  3. Pick a frame where the stance is settled (not blending in, not firing).

Run in the editor console with that shot entered:
  py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/upperbody/measure_gun_grip.py" <seq> <shot> <prop> <gun> <frame> [write]
e.g.
  py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/upperbody/measure_gun_grip.py" sc_05 sh002 rifle_1 rifle 1040
  (prints the measurement only)  ... then the same line with `write` at the end writes it onto the kit item.

The math is the hold evaluator's own (animlib._route_kinematic.held_pose: P = grip x J_world, scale stripped; joints from the
holder's PLAYING recording, or its Play result). The support hand is sampled over frame-6..frame+6 and the median is used; a
spread over 1 cm, or a point more than 15 cm outside the gun's bounds, is reported as a warning (re-pick the frame).

Placed guns are FROZEN copies of the kit item: a gun placed before this ran keeps its old values - re-place it.
"""
import os
import statistics
import sys

import unreal  # noqa: F401  (editor only)
from pxr import Gf, Sdf, Usd, UsdGeom

from theatre_py.python.animlib import _route_kinematic as rk
from theatre_py.python.animlib import _route_shot as rs
from theatre_py.python.animlib import _route_take as rt
from theatre_py.python.querylib.list_route_takes import list_route_takes

KIT = "C:/dev/UnrealEngine/Engine/Plugins/Theatre/Content/BlockoutKit"
A_GRIP = "theatre:hold:grip"
A_FOREGRIP = "theatre:hold:foregrip"
SUPPORT = {"hand_r": "hand_l", "hand_l": "hand_r"}
SPREAD_WARN_CM = 1.0
OUTSIDE_WARN_CM = 15.0
WHO = "measure_gun_grip"


def log(msg):
    unreal.log(f"[{WHO}] {msg}")


def fail(msg):
    unreal.log_error(f"[{WHO}] FAIL  {msg}")
    raise SystemExit(1)


def main(argv):
    write = bool(argv) and argv[-1].lower() == "write"
    args = argv[:-1] if write else argv
    if len(args) != 5:
        fail("usage: <seq> <shot> <prop> <gun> <frame> [write]")
    seq, shot, prop, gun, frame = args[0], args[1], args[2], args[3], int(args[4])
    stage_path = f"C:/projects/cor/publish/sequences/{seq}/{seq}_scene.usda"
    prop_path = f"/world/{seq}/prp/{prop}"
    interface = f"{KIT}/props/{gun}/{gun}.usda"
    if not os.path.isfile(interface):
        fail(f"no kit item {interface}")

    # the prop's active take and its (single) hold, raw: the grip matrix exactly as captured
    takes = [t for t in list_route_takes(stage_path, shot)["takes"] if t["prim_path"] == prop_path and t["body"] == "prop"]
    active = [t for t in takes if t["is_active"]]
    if len(active) != 1:
        fail(f"{prop_path}: expected one ACTIVE prop take, found {len(active)} of {len(takes)}")
    t = rt.open_take(stage_path, shot, active[0]["take_path"], WHO)
    holds = rt.read_holds_raw(t.take_spec, WHO)
    if not holds:
        fail(f"{prop} is not held - set Held by first")
    hold = holds[0]
    joint = str(hold["joint"]) if hold.get("joint") is not None else rt.DEFAULT_HOLD_JOINT
    if joint not in SUPPORT:
        fail(f"{prop} is held at {joint}; a gun is calibrated held in a hand (hand_r / hand_l)")
    if hold.get("grip") is None:
        fail(f"{prop}'s hold has no captured grip (it is the default: pivot on the joint) - drag it into the hand and Capture grip first")
    grip = Gf.Matrix4d(hold["grip"])
    holder = str(hold["holder"])

    # the joints, through the evaluator's own reader (the holder's playing recording / Play result)
    ctx = rt.resolve_shot(stage_path, shot, WHO)
    targets = rk._Targets(ctx, rs.build(stage_path, shot, WHO), prop_path, None)
    hold_at, (first, last) = targets.holder_joint(holder, joint)
    support_at, _ = targets.holder_joint(holder, SUPPORT[joint])
    lo, hi = max(int(first), frame - 6), min(int(last), frame + 6)
    if not lo <= frame <= hi:
        fail(f"frame {frame} is outside {holder.rsplit('/', 1)[-1]}'s recording ({first:.0f}..{last:.0f})")

    points = []
    for f in range(lo, hi + 1):
        t_ws, q_ws = rk.held_pose(grip, hold_at(f))            # the gun's rigid world, as the evaluator places it
        prop_world = Gf.Matrix4d().SetRotate(Gf.Rotation(q_ws)) * Gf.Matrix4d().SetTranslate(Gf.Vec3d(t_ws))
        hand = support_at(f).ExtractTranslation()
        points.append(prop_world.GetInverse().Transform(hand))
    fg = Gf.Vec3d(*(statistics.median(p[i] for p in points) for i in range(3)))
    units_cm = UsdGeom.GetStageMetersPerUnit(ctx.stage) * 100.0
    spread_cm = max((p - fg).GetLength() for p in points) * units_cm

    # sanity: the point should be on (or near) the gun
    kit_stage = Usd.Stage.Open(interface)
    rng = UsdGeom.BBoxCache(Usd.TimeCode.Default(), ["default", "render"]).ComputeWorldBound(
        kit_stage.GetPrimAtPath(f"/{gun}")).ComputeAlignedRange()
    clamped = Gf.Vec3d(*(min(max(fg[i], rng.GetMin()[i]), rng.GetMax()[i]) for i in range(3)))
    outside_cm = (fg - clamped).GetLength() * units_cm

    log(f"{gun}: held by {holder.rsplit('/', 1)[-1]} at {joint}; frames {lo}..{hi}")
    log(f"  grip (prop pivot in the {joint} frame, joint units): translation {tuple(round(v, 4) for v in grip.ExtractTranslation())}")
    log(f"  foregrip ({SUPPORT[joint]} in the gun's frame, stage units): {tuple(round(v, 4) for v in fg)} "
        f"= {tuple(round(v * units_cm, 1) for v in fg)} cm; spread over the frames {spread_cm:.2f} cm; "
        f"{outside_cm:.1f} cm outside the gun's bounds")
    if spread_cm > SPREAD_WARN_CM:
        unreal.log_warning(f"[{WHO}] the support hand moves {spread_cm:.1f} cm over these frames - pick a settled stance frame")
    if outside_cm > OUTSIDE_WARN_CM:
        unreal.log_warning(f"[{WHO}] the support hand is {outside_cm:.0f} cm off the gun - check the captured grip before writing")
    if not write:
        log("measured only. Add `write` to the same line to put it on the kit item.")
        return

    layer = Sdf.Layer.FindOrOpen(interface)
    spec = layer.GetPrimAtPath(f"/{gun}")
    for name, type_name, value in ((A_GRIP, Sdf.ValueTypeNames.Matrix4d, grip),
                                   (A_FOREGRIP, Sdf.ValueTypeNames.Double3, fg)):
        attr = spec.attributes.get(name) or Sdf.AttributeSpec(spec, name, type_name, Sdf.VariabilityUniform)
        attr.custom = True
        attr.default = value
    layer.Save()
    log(f"WROTE {A_GRIP} and {A_FOREGRIP} on {interface} /{gun}. Guns placed from now on carry them; re-place any placed earlier.")


main(sys.argv[1:])
