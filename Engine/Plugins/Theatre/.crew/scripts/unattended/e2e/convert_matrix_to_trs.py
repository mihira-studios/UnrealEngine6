# Main agent 2026-11-04, lead: "go for it, do all three" (one transform convention: translate / orient / scale everywhere).
# Converts every prim spec whose xformOpOrder IN THAT LAYER is exactly [xformOp:transform] (the stock UE drag write-back) into
# [translate, orient, scale] in the same layer, then removes the matrix spec. Layers: each cor sequence's master and every shot's
# lay / edits. Never takes, clips, manifests or bb3.
# Only EXACT conversions: a matrix with time samples, a negative determinant (mirror), shear, or a rebuild off by more than
# 1e-5 is left as it is and listed. OFFLINE - editor CLOSED:
#   C:\Python\Python313\python convert_matrix_to_trs.py [--root C:/projects/cor/publish/sequences] [--dry]
import argparse
import glob
import os

from pxr import Gf, Sdf

T, O, S, M = "xformOp:translate", "xformOp:orient", "xformOp:scale", "xformOp:transform"


def layers(root):
    for seq in sorted(glob.glob(os.path.join(root, "*", ""))):
        yield from glob.glob(os.path.join(seq, "master", "*_master.usda"))
        yield from sorted(glob.glob(os.path.join(seq, "*", "lay", "*", "*", "*_lay_*.usda")))


def trs_of(m):
    """(translate, quatf, scale) that rebuild m exactly, else (None, why)."""
    t = m.ExtractTranslation()
    rows = [Gf.Vec3d(m[i][0], m[i][1], m[i][2]) for i in range(3)]
    s = Gf.Vec3d(*[r.GetLength() for r in rows])
    if min(s) < 1e-12:
        return None, "zero scale"
    if m.GetDeterminant3() < 0:
        return None, "mirrored (negative scale)"
    # never r[i][j] = v: element assignment on a Gf.Matrix4d is a silent no-op in Python
    r = Gf.Matrix4d(*[rows[i][j] / s[i] for i in range(3) for j in range(3)][0:3], 0.0,
                    *[rows[1][j] / s[1] for j in range(3)], 0.0,
                    *[rows[2][j] / s[2] for j in range(3)], 0.0,
                    0.0, 0.0, 0.0, 1.0)
    q = r.ExtractRotationQuat().GetNormalized()
    qf = Gf.Quatf(q.GetReal(), Gf.Vec3f(q.GetImaginary()))
    rebuilt = Gf.Matrix4d(1.0).SetScale(s) * Gf.Matrix4d(1.0).SetRotate(Gf.Quatd(qf.GetReal(), Gf.Vec3d(qf.GetImaginary())))
    rebuilt.SetTranslateOnly(t)
    worst = max(abs(rebuilt[i][j] - m[i][j]) for i in range(4) for j in range(4))
    if worst > 1e-5 * max(1.0, max(s)):
        return None, "not a pure translate / rotate / scale (off by %.3g - shear?)" % worst
    return (t, qf, s), None


def set_attr(spec, name, value, default_type):
    a = spec.attributes.get(name)
    if a is None:
        a = Sdf.AttributeSpec(spec, name, default_type)
    tn = a.typeName
    if name == O:
        a.default = Gf.Quatd(value.GetReal(), Gf.Vec3d(value.GetImaginary())) if tn == Sdf.ValueTypeNames.Quatd else value
    else:
        a.default = Gf.Vec3f(value) if tn == Sdf.ValueTypeNames.Float3 else Gf.Vec3d(value)


def animated_matrices(layer_path):
    """Prim paths whose xformOp:transform the sequence's scene manifest declares (animated by a take / clip somewhere): the
    master's order must keep the matrix or the scene view would drop that animation."""
    seq = os.path.dirname(os.path.dirname(layer_path)) if os.path.basename(os.path.dirname(layer_path)) == "master" else         os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(layer_path)))))
    out = set()
    for mf in glob.glob(os.path.join(seq, "*_scene_manifest.usda")):
        man = Sdf.Layer.FindOrOpen(mf)
        # ANY attribute in the manifest, not only the matrix: a prim the clips animate composes its scene view from MASTER's
        # order over per-shot clip values, and a shot whose own order is a matrix leaves stale translate / orient values in
        # its clip - listing them in master's order would bring those back (seen: cor sc_01 cam_01_establish, 41 cm).
        man.Traverse(Sdf.Path.absoluteRootPath,
                     lambda p: out.add(str(p.GetPrimPath())) if p.IsPropertyPath() else None)
    # ... and any prim whose matrix is time-sampled in ANY layer of any shot (an older camera take can sample the matrix and
    # rely on master's order without the manifest listing it - seen on cor sc_01 cam_01_establish / cam_04_corner_start)
    from pxr import Usd, UsdGeom
    for shot_root in glob.glob(os.path.join(seq, "*", "*_sh*.usda")):
        stage = _SHOT_STAGES.get(shot_root) or _SHOT_STAGES.setdefault(shot_root, Usd.Stage.Open(shot_root))
        for prim in stage.Traverse():
            attr = prim.GetAttribute(M)
            if attr and (attr.GetNumTimeSamples() > 0 or attr.ValueMightBeTimeVarying()):
                out.add(str(prim.GetPath()))
    return out


_SHOT_STAGES = {}


def convert_layer(layer, dry, animated=frozenset()):
    done, left = [], []

    def visit(path):
        spec = layer.GetPrimAtPath(path)
        if spec is None:
            return
        order = spec.attributes.get("xformOpOrder")
        if order is not None and list(order.default or []) == [M]:
            mat = spec.attributes.get(M)
            if mat is None or mat.default is None:
                left.append((str(path), "no matrix value in this layer"))
            elif layer.GetNumTimeSamplesForPath(mat.path) or str(path) in animated:
                left.append((str(path), "animated in a take or clip - kept as a matrix"))
            else:
                trs, why = trs_of(Gf.Matrix4d(mat.default))
                if trs is None:
                    left.append((str(path), why))
                else:
                    if not dry:
                        set_attr(spec, T, trs[0], Sdf.ValueTypeNames.Double3)
                        set_attr(spec, O, trs[1], Sdf.ValueTypeNames.Quatf)
                        set_attr(spec, S, trs[2], Sdf.ValueTypeNames.Float3)
                        order.default = [T, O, S]
                        spec.RemoveProperty(mat)
                    done.append(str(path))
        for child in list(spec.nameChildren):
            visit(child.path)

    for root_spec in list(layer.rootPrims):
        visit(root_spec.path)
    return done, left


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default="C:/projects/cor/publish/sequences")
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    for path in layers(a.root):
        layer = Sdf.Layer.FindOrOpen(path)
        done, left = convert_layer(layer, a.dry, animated_matrices(path))
        if done and not a.dry:
            layer.Save()
        if done or left:
            print("%s: converted %d%s" % (os.path.relpath(path, a.root), len(done), " [dry]" if a.dry else ""))
            for p, why in left:
                print("    LEFT AS MATRIX %s - %s" % (p, why))
