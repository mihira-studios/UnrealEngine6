"""Compute the kit guns' grip + foregrip from Lyra's own data (lyra_gun_dump.json) and write them onto the kit items (doc 108).

Run with any Python that has pxr (no editor needed):
    C:/Python/Python313/python.exe "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/upperbody/author_gun_kit.py" [write]
Without `write` it prints the values and the checks only.

The chain, per gun (all from the dump; nothing hand-fitted):
  1. the gun in the hand  = Lyra's weapon_r BONE (UE5 Manny) at frame 0 of the gun's HIP clip, times the equipment's attach
                            rotation (-90 yaw, no offset - WID_* ActorsToSpawn). The gun's skeletal Root = Grip = that point.
  2. the left hand        = hand_l at the same frame (Lyra's ik_hand_l == hand_l there: the designed support-hand spot).
  3. static vs skeletal   = the kit was exported from the STATIC mesh, whose pivot is shifted from the skeletal one by
                            (SK bounds origin - SM bounds origin); every SK point is moved by that.
  4. the floor lift       = the kit item was lifted onto Y=0 (kit rule): + that lift (from the exported crate's own min Y).
  5. UE -> USD            = (x, y, z) cm -> (x, z, y) / 100 m: the mapping the export used (checked against the bounds).
Writes, on the kit item's interface root (`Content/BlockoutKit/props/<gun>/<gun>.usda`, /<gun>):
  theatre:hold:foregrip      double3  left hand (wrist) in the gun's own frame, stage units - read by the Route bake today
  theatre:hold:gripLocation  double3  the gun's pivot from the holding hand's bone, UE cm, bone basis (X fwd, Y right, Z up)
  theatre:hold:gripForward   double3  where the gun's own +X points, seen from that bone
  theatre:hold:gripUp        double3  where the gun's own +Z points, seen from that bone
  (gripLocation / Forward / Up = exactly animlib.set_route_hold's `grip` dict: the default a hold uses when none is captured)
"""
import json
import os
import sys

from pxr import Gf, Sdf, Usd, UsdGeom

HERE = os.path.dirname(os.path.abspath(__file__))
DUMP = os.path.join(HERE, "lyra_gun_dump.json")
KIT = "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/Content/BlockoutKit"
ATTACH = Gf.Quatd(0.7071067811865476, Gf.Vec3d(0.0, 0.0, -0.7071067811865476))   # WID_*: -90 yaw at weapon_r
# UE's actual bone frame -> the Python hold code's bone basis (animlib._route_holds.grip_from_ue / _joint_to_bone): a 90 deg turn
# about the bone's X. MEASURED 2026-11-11, not assumed: the same hip pose (MM_Rifle_Idle_Hipfire) in Lyra's clip vs Theatre's
# recording (sc_05 sh002, rt_bbba6512 v003): the right elbow seen from hand_r is (20.5, -13.1, -12.3) in Lyra and (17.7, -11.8,
# 17.1) in Theatre; (x, y, z) -> (x, z, -y) maps Lyra's to (20.5, -12.3, 13.1); the opposite turn gives (20.5, 12.3, -13.1).
# Without it the rifle's barrel points right (it runs along the bone's X) but the gun lies on its side - the lead's first look.
# CONFIRMED 2026-11-11 from 8 finger bases per hand (pose-independent): (x, y, z) -> (x, z, -y) on BOTH hands, 0.0 deg residual.
# It is a CONVENTION difference, not two skeletons: the recording is the visible UE5 Manny, the same skeleton as Lyra's clip.
# The grip is stored in the Python basis (the prop evaluator's); the left hand's orientation in UE's (the C++ bake's).
def lyra_to_theatre_bone(v):
    return [v[0], v[2], -v[1]]


WRIST_OFF_GUN_MAX_CM = 8.0     # the wrist sits beside a handguard, not inside it; farther than this = wrong frames


def tf(x):
    q = x["rotation_xyzw"]
    return Gf.Vec3d(*x["location"]), Gf.Quatd(q[3], Gf.Vec3d(q[0], q[1], q[2]))


def rot(q, v):
    return Gf.Rotation(q).TransformDir(Gf.Vec3d(v))


def to_local(frame, p):
    t, q = frame
    return rot(q.GetInverse(), Gf.Vec3d(p) - t)


def main(write):
    d = json.load(open(DUMP, encoding="utf-8"))
    results = {}
    for gun in ("rifle", "pistol", "shotgun"):
        g = d["guns"][gun]
        clip = next(v for k, v in g["clips"].items() if k.endswith("Idle_Hipfire"))["frame0"]
        hand_r, hand_l, weapon_r = tf(clip["hand_r"]), tf(clip["hand_l"]), tf(clip["weapon_r"])
        gun_frame = (weapon_r[0], weapon_r[1] * ATTACH)                       # 1. the gun (SK component space) in the world

        sk_o, sm_o = Gf.Vec3d(*g["sk_bounds"]["origin"]), Gf.Vec3d(*g["sm_bounds"]["origin"])
        delta = sk_o - sm_o                                                   # 3. SK point - delta = SM point
        sm_ext = Gf.Vec3d(*g["sm_bounds"]["extent"])
        lift_cm = -(sm_o[2] - sm_ext[2])                                      # 4. the SM's lowest point (UE Z) lifted to 0

        def sk_to_kit_usd(p_sk):
            p = Gf.Vec3d(p_sk) - delta
            return Gf.Vec3d(p[0], p[2] + lift_cm, p[1]) / 100.0               # 5. UE cm -> kit USD m (Y-up)

        left_sk = to_local(gun_frame, hand_l[0])                              # 2. the left hand in the gun
        foregrip = sk_to_kit_usd(left_sk)
        # 2026-11-11: the left hand's ORIENTATION in the gun, in UE's ACTUAL bone frame (Lyra's own axes, NO basis turn): the C++
        # bake builds the hand goal in UE's bone frame (TheatreUpperBody::PyBoneBasisToUe turns the grip into it). As gun-local
        # directions, then UE -> kit USD axes (no unit, no lift).
        gun_from_hand_l = gun_frame[1].GetInverse() * hand_l[1]
        to_usd_dir = lambda v: [v[0], v[2], v[1]]
        foregrip_forward = to_usd_dir(rot(gun_from_hand_l, (1, 0, 0)))
        foregrip_up = to_usd_dir(rot(gun_from_hand_l, (0, 0, 1)))

        pivot_sk = Gf.Vec3d(0.0, 0.0, -lift_cm) + delta                       # the kit origin, back in SK space
        pivot_world = gun_frame[0] + rot(gun_frame[1], pivot_sk)
        hand_to_gun = hand_r[1].GetInverse() * gun_frame[1]
        grip = {"location": lyra_to_theatre_bone(to_local(hand_r, pivot_world)),
                "forward": lyra_to_theatre_bone(rot(hand_to_gun, (1, 0, 0))),
                "up": lyra_to_theatre_bone(rot(hand_to_gun, (0, 0, 1)))}

        # checks, on the KIT geometry itself
        st = Usd.Stage.Open(f"{KIT}/props/{gun}/{gun}.usda")
        rng = UsdGeom.BBoxCache(Usd.TimeCode.Default(), ["default", "render"]).ComputeWorldBound(st.GetPrimAtPath(f"/{gun}")).ComputeAlignedRange()
        clamp = Gf.Vec3d(*(min(max(foregrip[i], rng.GetMin()[i]), rng.GetMax()[i]) for i in range(3)))
        off_cm = (foregrip - clamp).GetLength() * 100.0
        min_y = rng.GetMin()[1]
        ok = off_cm <= WRIST_OFF_GUN_MAX_CM and abs(min_y) < 1e-4
        results[gun] = {"foregrip_m": list(foregrip), "grip": grip, "wrist_off_gun_cm": off_cm, "ok": ok,
                        "foregrip_forward": foregrip_forward, "foregrip_up": foregrip_up}
        print(f"{gun:7s} foregrip {tuple(round(v * 100, 1) for v in foregrip)} cm (kit frame) | wrist {off_cm:.1f} cm off the gun | "
              f"grip loc {tuple(round(v, 1) for v in grip['location'])} cm fwd {tuple(round(v, 2) for v in grip['forward'])} "
              f"up {tuple(round(v, 2) for v in grip['up'])} | left hand fwd {tuple(round(v, 2) for v in foregrip_forward)} "
              f"up {tuple(round(v, 2) for v in foregrip_up)} | kit min Y {min_y:.5f} | {'OK' if ok else 'CHECK FAILED'}")

    if not write:
        print("printed only; add `write` to put these on the kit items")
        return
    if not all(r["ok"] for r in results.values()):
        sys.exit("a check failed - nothing written")
    for gun, r in results.items():
        path = f"{KIT}/props/{gun}/{gun}.usda"
        layer = Sdf.Layer.FindOrOpen(path)
        spec = layer.GetPrimAtPath(f"/{gun}")
        for name, value in (("theatre:hold:foregrip", Gf.Vec3d(*r["foregrip_m"])),
                            ("theatre:hold:gripLocation", Gf.Vec3d(*r["grip"]["location"])),
                            ("theatre:hold:gripForward", Gf.Vec3d(*r["grip"]["forward"])),
                            ("theatre:hold:gripUp", Gf.Vec3d(*r["grip"]["up"])),
                            ("theatre:hold:foregripForward", Gf.Vec3d(*r["foregrip_forward"])),
                            ("theatre:hold:foregripUp", Gf.Vec3d(*r["foregrip_up"]))):
            attr = spec.attributes.get(name) or Sdf.AttributeSpec(spec, name, Sdf.ValueTypeNames.Double3, Sdf.VariabilityUniform)
            attr.custom = True
            attr.default = value
        layer.Save()
        print(f"WROTE {path}")


main(len(sys.argv) > 1 and sys.argv[1] == "write")
