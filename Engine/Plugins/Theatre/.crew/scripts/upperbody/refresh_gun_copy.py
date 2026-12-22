"""Refresh a project's frozen copy of a kit gun with the kit's CURRENT hold values (weapon, grip, foregrip) - nothing else.

Kit items are copied into a project on first use and then frozen on purpose (ADR 44: a later kit change never moves placements).
The gun's hold values are calibration, not shape, so when author_gun_kit.py rewrites them the copies already placed need them
too. This copies ONLY the theatre:hold:* attributes from the kit item's root prim onto the copy's root prim, in the editor's
live layer (the stage picks it up at once), and saves that one layer. Geometry, materials and every other opinion stay frozen.

Run in the editor console:
    py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/upperbody/refresh_gun_copy.py" <project_publish_root> <gun>
e.g.
    py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/upperbody/refresh_gun_copy.py" C:/projects/cor/publish rifle
Then Play / Record the holder again (the hold reads the new grip; its take reads out of date, as it should).
"""
import sys

import unreal
from pxr import Sdf

KIT = "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/Content/BlockoutKit"
NAMES = ("theatre:hold:weapon", "theatre:hold:foregrip", "theatre:hold:gripLocation", "theatre:hold:gripForward",
         "theatre:hold:gripUp", "theatre:hold:foregripForward", "theatre:hold:foregripUp")


def main(argv):
    if len(argv) != 2:
        unreal.log_error("[refresh_gun_copy] usage: <project_publish_root> <gun>")
        return
    root, gun = argv[0].rstrip("/\\"), argv[1]
    src = Sdf.Layer.FindOrOpen(f"{KIT}/props/{gun}/{gun}.usda")
    dst = Sdf.Layer.FindOrOpen(f"{root}/props/dprims/{gun}/{gun}.usda")
    if not src or not dst:
        unreal.log_error(f"[refresh_gun_copy] cannot open the kit item or the copy ({gun})")
        return
    s, d = src.GetPrimAtPath(f"/{gun}"), dst.GetPrimAtPath(f"/{gun}")
    if s is None or d is None:
        unreal.log_error(f"[refresh_gun_copy] /{gun} missing in the kit item or the copy")
        return
    changed = []
    with Sdf.ChangeBlock():
        for name in NAMES:
            sa = s.attributes.get(name)
            if sa is None:
                continue
            da = d.attributes.get(name) or Sdf.AttributeSpec(d, name, sa.typeName, sa.variability)
            da.custom = True
            if da.default != sa.default:
                changed.append(f"{name}: {da.default} -> {sa.default}")
            da.default = sa.default
    dst.Save()
    for c in changed:
        unreal.log(f"[refresh_gun_copy] {gun}: {c}")
    unreal.log(f"[refresh_gun_copy] {gun}: {len(changed)} value(s) refreshed in {dst.realPath}")


main(sys.argv[1:])
