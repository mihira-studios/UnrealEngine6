# Main agent 2026-11-04, lead: "when adding a prim/asset to the scene, we always put a default orient via the add prim/asset py
# file ... and then you just add the rots manually into the master usd files for now".
# add_asset now does it at birth (primlib/add_asset.py _declare_master_orient). This applies the SAME function to every prim
# already placed: each slot /world/<scope>/{prp,chr,fol,env}/<name> defined in a cor master gets `quatf xformOp:orient = identity`
# (+ a valueless translate declaration if master has none) and an xformOpOrder listing orient right after translate.
# Identity changes no pose anywhere. OFFLINE - editor CLOSED:
#   C:\Python\Python313\python retrofit_master_orient.py [--root C:/projects/cor/publish/sequences] [--dry]
import argparse
import glob
import os
import sys

sys.path.insert(0, "C:/dev/python")
from pxr import Sdf  # noqa: E402
from theatre_py.python.primlib.add_asset import _declare_master_orient  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("--root", default="C:/projects/cor/publish/sequences")
ap.add_argument("--dry", action="store_true")
a = ap.parse_args()

for master_path in sorted(glob.glob(os.path.join(a.root, "*", "master", "*_master.usda"))):
    layer = Sdf.Layer.FindOrOpen(master_path)
    world = layer.GetPrimAtPath("/world")
    done = []
    for scope in (list(world.nameChildren) if world else []):
        for kind in ("prp", "chr", "fol", "env"):
            parent = scope.nameChildren.get(kind) if scope else None
            for slot in (list(parent.nameChildren) if parent else []):
                if slot.specifier != Sdf.SpecifierDef:
                    continue
                order = slot.attributes.get("xformOpOrder")
                if "xformOp:orient" in slot.attributes and order is not None and "xformOp:orient" in list(order.default or []):
                    continue
                _declare_master_orient(master_path, str(slot.path))
                after = slot.attributes.get("xformOpOrder")
                if after is not None and "xformOp:orient" in list(after.default or []):
                    done.append(slot.name)  # matrix-op prims and deliberately-unlisted translates are left alone by the helper
    if done and not a.dry:
        layer.Save()
    print("%s: %d prim(s)%s %s" % (os.path.basename(master_path), len(done), " [dry]" if a.dry else "", ", ".join(done)))
