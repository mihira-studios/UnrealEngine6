# Main agent 2026-11-04: the first build of the TRS drag rewrote cor sc_02 block_211 in MASTER as translate / orient / scale,
# but block_211 is in the scene manifest (sh002 holds its own per-shot matrix, carried by the sh002 clip), so master must keep
# the matrix op or the scene view drops sh002's placement. Puts the SAME pose back as a single xformOp:transform in master.
# In the open editor:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/unattended/e2e/restore_master_matrix.py"
from pxr import Gf, Sdf

MASTER = "C:/projects/cor/publish/sequences/sc_02/master/sc_02_master.usda"
PRIMS = ["/world/sc_02/prp/block_211"]


def log(msg):
    try:
        import unreal
        unreal.log("[restore-matrix] " + msg)
    except ImportError:
        print("[restore-matrix] " + msg)


layer = Sdf.Layer.FindOrOpen(MASTER)
for path in PRIMS:
    spec = layer.GetPrimAtPath(path)
    attrs = spec.attributes if spec else {}
    order = attrs.get("xformOpOrder")
    if order is None or list(order.default or []) != ["xformOp:translate", "xformOp:orient", "xformOp:scale"]:
        log("%s: order is %s - left alone" % (path, list(order.default or []) if order else None))
        continue
    t = Gf.Vec3d(attrs["xformOp:translate"].default)
    q = attrs["xformOp:orient"].default
    s = Gf.Vec3d(attrs["xformOp:scale"].default)
    m = Gf.Matrix4d(1.0).SetScale(s) * Gf.Matrix4d(1.0).SetRotate(Gf.Quatd(q.GetReal(), Gf.Vec3d(q.GetImaginary())))
    m.SetTranslateOnly(t)
    mat = attrs.get("xformOp:transform") or Sdf.AttributeSpec(spec, "xformOp:transform", Sdf.ValueTypeNames.Matrix4d)
    mat.default = m
    order.default = ["xformOp:transform"]
    for name in ("xformOp:translate", "xformOp:orient", "xformOp:scale"):
        spec.RemoveProperty(spec.attributes[name])
    log("%s: back to xformOp:transform %s" % (path, m))
layer.Save()
log("master saved")
