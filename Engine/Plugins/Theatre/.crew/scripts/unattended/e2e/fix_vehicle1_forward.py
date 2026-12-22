# Main agent 2026-11-04: vehicle_1 (cor sc_05) was built by the g5h6 test script long along X; Theatre props face rig +Y (USD Z on this
# Y-up stage), so faceTravel turned it broadside. Swap its box to the convoy boxes' layout: length along the rig forward.
# Run in the open editor:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/unattended/e2e/fix_vehicle1_forward.py"
from pxr import Gf, Sdf

MASTER = "C:/projects/cor/publish/sequences/sc_05/master/sc_05_master.usda"
GEO = "/world/sc_05/prp/vehicle_1/geo"

layer = Sdf.Layer.FindOrOpen(MASTER)
attr = layer.GetAttributeAtPath(GEO + ".xformOp:scale")
if attr is None:
    # a vehicle_1 placed through primlib.add_asset (e2e_place.py) has no /geo child: its length is already along the rig forward
    msg = "vehicle_1 has no /geo box (placed through add_asset) - nothing to fix"
else:
    old = Gf.Vec3d(attr.default)
    if old[0] > old[2]:
        attr.default = Gf.Vec3d(old[2], old[1], old[0])     # (4.5, 1.5, 1.9) -> (1.9, 1.5, 4.5): long along USD Z = rig forward
        layer.Save()
        msg = "vehicle_1 box %s -> %s (length now along the rig forward); master saved" % (tuple(old), tuple(attr.default))
    else:
        msg = "vehicle_1 box already long along the rig forward: %s - nothing changed" % (tuple(old),)
try:
    import unreal
    unreal.log("[fix-vehicle1] " + msg)
except ImportError:
    print(msg)
