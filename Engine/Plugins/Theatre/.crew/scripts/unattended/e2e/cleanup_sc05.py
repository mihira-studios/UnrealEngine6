# Main agent 2026-11-04, lead: "delete all the older/unimportant stuff as its cluttering up the scene".
# OFFLINE (editor CLOSED): run with  C:\Python\Python313\python cleanup_sc05.py [--seq <sc_05 dir>] [--dry]
#
# DELETES the e2e test clutter on cor sc_05 sh001, everything it touches:
#   - prims  /world/sc_05/prp/c15_*  (both 15-box timing runs), /world/sc_05/prp/p4_box_1, /world/sc_05/cameras/cam_p4follow (orphan)
#   - their take folders  sh001/takes/<name>  and  sh001/takes/<name>_<8hex>
#   - their take prims in edits  /world/sc_05/takes/<name>_<8hex>,  their lay sublayers, their bake-record rows
# KEEPS hero_1, rifle_1, vehicle_1, p3_lead_1 / p3_follow_1 / p3_follow_2, p4_box_0130, cam_p4follow0130, cam_sc_05.
# And PROMOTES the kept test props' defs (def Xform + its geo, no per-shot attrs) from edits to master, so the scene view has them
# (they were defined only in the shot; clips carry samples, never defs). Then re-flattens the shot clip.
import argparse
import os
import re
import shutil
import sys

from pxr import Sdf

ap = argparse.ArgumentParser()
ap.add_argument("--seq", default="C:/projects/cor/publish/sequences/sc_05")
ap.add_argument("--dry", action="store_true")
a = ap.parse_args()

SEQ = a.seq.replace("\\", "/")
MASTER = SEQ + "/master/sc_05_master.usda"
LAYDIR = SEQ + "/sh001/lay/layout/v001"
LAY = LAYDIR + "/sc_05_sh001_lay_v001.usda"
EDITS = LAYDIR + "/sc_05_sh001_lay_v001_edits.usda"
TAKES = SEQ + "/sh001/takes"
BAKES = TAKES + "/_direction/bakes/v001/sc_05_sh001_direction_bakes.usda"
S = "/world/sc_05"

DEL_PRP = re.compile(r"^(c15_.*|p4_box_1)$")
DEL_CAM = re.compile(r"^cam_p4follow$")
KEEP_PROMOTE = re.compile(r"^(p3_lead_1|p3_follow_1|p3_follow_2|p4_box_0130|vehicle_1|rifle_1)$")
HEX = re.compile(r"^(?P<name>.+)_[0-9a-f]{8}$")

edits, lay, master = Sdf.Layer.FindOrOpen(EDITS), Sdf.Layer.FindOrOpen(LAY), Sdf.Layer.FindOrOpen(MASTER)
bakes = Sdf.Layer.FindOrOpen(BAKES) if os.path.exists(BAKES) else None


def children(layer, path):
    spec = layer.GetPrimAtPath(path)
    return [c.name for c in spec.nameChildren] if spec else []


dead = set(n for n in children(edits, S + "/prp") if DEL_PRP.match(n)) | set(n for n in children(edits, S + "/cameras") if DEL_CAM.match(n))
dead_dirs = sorted(d for d in os.listdir(TAKES) if d in dead or (HEX.match(d) and HEX.match(d)["name"] in dead))
print("delete prims (%d): %s" % (len(dead), ", ".join(sorted(dead))))
print("delete take folders (%d)" % len(dead_dirs))


def remove(layer, path):
    spec = layer.GetPrimAtPath(path)
    if spec is None:
        return False
    parent = spec.nameParent
    del parent.nameChildren[spec.name]
    return True


n_specs = 0
for n in dead:
    for parent in (S + "/prp", S + "/cameras"):
        for layer in (edits, master):
            n_specs += remove(layer, Sdf.Path(parent + "/" + n))
for d in dead_dirs:
    if HEX.match(d):
        for layer in (edits, master):
            n_specs += remove(layer, Sdf.Path(S + "/takes/" + d))
print("removed prim specs: %d" % n_specs)

subs = list(lay.subLayerPaths)
keep = [p for p in subs if not any(("/takes/%s/" % d) in p.replace("\\", "/") for d in dead_dirs)]
print("lay sublayers: %d -> %d" % (len(subs), len(keep)))

n_rows = 0
if bakes is not None:
    root = bakes.GetPrimAtPath("/_bakes")
    for row in list(root.nameChildren) if root else []:
        art = row.attributes.get("theatre:bake:artifacts")
        paths = [str(p.path).replace("\\", "/") for p in (art.default or [])] if art and art.default else []
        if paths and all(any(("/%s/" % d) in "/" + p for d in dead_dirs) for p in paths):
            del root.nameChildren[row.name]
            n_rows += 1
print("bake-record rows removed: %d" % n_rows)

promoted = []
for n in children(edits, S + "/prp"):
    src = edits.GetPrimAtPath(S + "/prp/" + n)
    if KEEP_PROMOTE.match(n) and src.specifier == Sdf.SpecifierDef and src.typeName and master.GetPrimAtPath(src.path) is None:
        Sdf.CreatePrimInLayer(master, src.path.GetParentPath())
        Sdf.CopySpec(edits, src.path, master, src.path)
        top = master.GetPrimAtPath(src.path)
        for name in list(top.attributes.keys()):
            top.RemoveProperty(top.attributes[name])
        # the scene view composes master + clips, and clips carry time samples only: the op ORDER must come from master, else the
        # clip's translate / orient samples are never applied (seen: boxes at the origin). Same order a camera has in master.
        order = Sdf.AttributeSpec(top, "xformOpOrder", Sdf.ValueTypeNames.TokenArray, variability=Sdf.VariabilityUniform)
        order.default = ["xformOp:translate", "xformOp:orient"]
        # ... and the ops must EXIST on the composed stage for the clip samples to apply (a camera declares them in master too).
        # Declared valueless, typed as the prop's own take authors them.
        types = {"xformOp:translate": Sdf.ValueTypeNames.Double3, "xformOp:orient": Sdf.ValueTypeNames.Quatf}
        for sub in lay.subLayerPaths:
            if ("/takes/%s/" % n) in sub.replace("\\", "/"):
                tl = Sdf.Layer.FindOrOpen(os.path.normpath(os.path.join(LAYDIR, sub)))
                for op in types:
                    spec = tl.GetAttributeAtPath(src.path.AppendProperty(op)) if tl else None
                    if spec is not None:
                        types[op] = spec.typeName
        for op, vt in types.items():
            Sdf.AttributeSpec(top, op, vt)
        promoted.append(n)
print("promoted to master: %s" % ", ".join(promoted))

if a.dry:
    print("DRY RUN - nothing written")
    sys.exit(0)

lay.subLayerPaths.clear()
for p in keep:
    lay.subLayerPaths.append(p)
for layer in (edits, lay, master) + ((bakes,) if bakes is not None else ()):
    layer.Save()
for d in dead_dirs:
    shutil.rmtree(os.path.join(TAKES, d))
print("saved layers, deleted %d take folders" % len(dead_dirs))

sys.path.insert(0, "C:/dev/python")
os.environ.setdefault("THEATRE_PY_API", "C:/dev/python")
from theatre_py.python.stagelib.flatten_stage_for_clip import flatten_stage_for_clip  # noqa: E402
print("re-flattened clip: %s" % flatten_stage_for_clip(LAY))
print("DONE")
