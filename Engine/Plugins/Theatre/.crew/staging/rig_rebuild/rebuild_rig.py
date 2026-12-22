"""rebuild_rig.py -- rebuild an Advanced Skeleton character rig into a clean,
export-ready skeleton + skinned meshes, validate it against the original rig,
and export a clean .ma plus a UsdSkel .usda shaped like Theatre's kit Manny.

    mayapy rebuild_rig.py <input.ma|mb> <out_dir> [--name NAME] [--no-bake]
                          [--save-localized]

The input is opened READ-ONLY: nothing is ever saved next to it. Every file
written goes under <out_dir>, and the script refuses an <out_dir> that is the
input's own folder or on the P: drive.

Pipeline
  0. Open the input, import every file reference (so a shell file that only
     references the rig is localized in memory). --save-localized writes that
     localized copy to <out_dir>/<stem>_localized.ma.
  1. Discover render meshes (= VISIBLE meshes with a skinCluster; hidden
     proxy/dummy meshes are dropped and listed) and their influences.
  2. Build a NEW joint hierarchy (namespace RB: while the original is alive)
     from the deform joints' world matrices at the rig's zero pose (proven to
     be the bind pose via geomMatrix*bindPreMatrix*world being one common
     matrix): scale 1 everywhere (the rig's 93x scale is dropped),
     segmentScaleCompensate off, rest rotation in jointOrient, rotate 0, no
     constraints / connections / offsetParentMatrix. A ground-level 'root'
     joint is added above Root_M.
  3. Per mesh: copy the skin's input mesh (topology, UVs, normals) with the
     points the rig SHOWS at its zero pose, and build variants on the clean
     skeleton:
        teacher  = original (uncapped) weights + a deltaMush with the
                   original's settings/weights -- reproduces the rig
        linear   = original weights capped to 8 + normalised
        baked    = least-squares fit of <=8 non-negative weights per vertex
                   to the teacher over random poses (Maya's bakeDeformer was
                   tried and changed nothing in mayapy 2026)
  4. Validation: drive the ORIGINAL rig's controls through test poses, copy
     the deform joints' world matrices onto the clean skeleton (scale-
     corrected, same recipe as a 1:1 animation bake), and measure per-vertex
     world error in cm against the original deformed meshes. Picks, per mesh,
     whichever of linear/baked has the lower error.
  5. Strip the original rig and every non-exportable node, save
     <out_dir>/<name>_clean.ma, export <out_dir>/<name>_arg.usda via mayaUSD,
     then post-process it into the kit-Manny shape (SkelRoot defaultPrim,
     metersPerUnit 1 + 0.01 scale on the SkelRoot, Skeleton 'root' bound to
     its own 'Animation'), and re-check the USD skinning against Maya.

Outputs: <name>_clean.ma, <name>_arg.usda, validation.json, rebuild_log.txt
"""
import json
import math
import os
import re
import sys
import time

import maya.standalone

maya.standalone.initialize(name="python")

from maya import cmds, mel  # noqa: E402
import maya.api.OpenMaya as om  # noqa: E402
import maya.api.OpenMayaAnim as oma  # noqa: E402
import numpy as np  # noqa: E402

NS = "RB"
MAX_INFLUENCES = 8
PRUNE_BELOW = 0.001
ROOT_JOINT = "root"

LOG_LINES = []
RIG_PREFIX = ""  # import-rename prefix of the ORIGINAL rig's nodes (e.g. 'rudra_arg_v002_')


def C(name):
    """Original-rig node name, with the import prefix if the rig carries one."""
    if RIG_PREFIX and cmds.objExists(RIG_PREFIX + name):
        return RIG_PREFIX + name
    return name


def log(*args):
    line = " ".join(str(a) for a in args)
    LOG_LINES.append(line)
    print(line, flush=True)


# --------------------------------------------------------------------------
# small OpenMaya helpers
# --------------------------------------------------------------------------
def dag_path(name):
    sel = om.MSelectionList()
    sel.add(name)
    return sel.getDagPath(0)


def depend_node(name):
    sel = om.MSelectionList()
    sel.add(name)
    return sel.getDependNode(0)


def world_matrix(name):
    return dag_path(name).inclusiveMatrix()


def mpos(m):
    return om.MVector(m[12], m[13], m[14])


def mmatrix(flat):
    return om.MMatrix(list(flat))


def strip_scale(m):
    """Return m with scale/shear removed (rotation + translation kept)."""
    tm = om.MTransformationMatrix(m)
    out = om.MTransformationMatrix()
    out.setRotation(tm.rotation(asQuaternion=True))
    out.setTranslation(tm.translation(om.MSpace.kWorld), om.MSpace.kWorld)
    return out.asMatrix()


def shear_of(m):
    return max(abs(v) for v in om.MTransformationMatrix(m).shear(om.MSpace.kWorld))


def mesh_points_world(shape):
    pts = om.MFnMesh(dag_path(shape)).getPoints(om.MSpace.kWorld)
    return np.array([(p.x, p.y, p.z) for p in pts], dtype=np.float64)


def full_vertex_component(n):
    fn = om.MFnSingleIndexedComponent()
    comp = fn.create(om.MFn.kMeshVertComponent)
    fn.setCompleteData(n)
    return comp


def history_of_type(node, node_type):
    return cmds.ls(cmds.listHistory(node, pruneDagObjects=True) or [], type=node_type) or []


# --------------------------------------------------------------------------
# step 0: open + localize
# --------------------------------------------------------------------------
def import_all_references():
    """Load and import every file reference, repeatedly (nested refs)."""
    imported = []
    for _ in range(20):
        refs = cmds.file(q=True, reference=True) or []
        if not refs:
            break
        for ref in refs:
            try:
                node = cmds.referenceQuery(ref, referenceNode=True)
                if not cmds.referenceQuery(node, isLoaded=True):
                    cmds.file(loadReference=node)
                cmds.file(ref, importReference=True)
                imported.append(ref)
            except RuntimeError as exc:
                log("WARN could not import reference", ref, exc)
    return imported


def open_input(path):
    cmds.file(path, open=True, force=True, ignoreVersion=True, loadReferenceDepth="all")
    top_refs = [r.split("{")[0] for r in (cmds.file(q=True, reference=True) or [])]
    ui_unit = cmds.currentUnit(q=True, linear=True)
    imported = import_all_references()
    # All math below is in centimetres (Maya's internal unit); the rig's UI
    # unit (ft for these rigs) only affects what cmds reports, never the data.
    cmds.currentUnit(linear="cm")
    cmds.evaluationManager(mode="off")  # plain DG pull: deterministic in batch
    return top_refs, imported, ui_unit


# --------------------------------------------------------------------------
# step 1: discovery
# --------------------------------------------------------------------------
def hidden_reason(shape):
    """Why a mesh is not shown at the rig's defaults (proxy/dummy switches), or None."""
    parts = shape.split("|")
    for i in range(2, len(parts) + 1):
        node = "|".join(parts[:i])
        if not cmds.getAttr(node + ".visibility") or not cmds.getAttr(node + ".lodVisibility"):
            return "hidden by %s" % parts[i - 1]
        layer = cmds.listConnections(node + ".drawOverride", s=True, d=False, type="displayLayer")
        if layer and not cmds.getAttr(layer[0] + ".visibility"):
            return "hidden display layer %s" % layer[0]
    return None


def discover():
    meshes, dropped = [], []
    for shape in cmds.ls(type="mesh", long=True, noIntermediate=True):
        scs = history_of_type(shape, "skinCluster")
        why = hidden_reason(shape)
        if scs and not why:
            meshes.append((shape, scs[0]))
        else:
            dropped.append("%s (%s)" % (shape, why or "no skinCluster"))
    influences = {}
    for shape, sc in meshes:
        for inf in cmds.skinCluster(sc, q=True, influence=True):
            influences[cmds.ls(inf, long=True)[0]] = True
    non_joint = [i for i in influences if cmds.nodeType(i) != "joint"]
    if non_joint:
        raise RuntimeError("non-joint skin influences are not supported: %s" % non_joint[:10])
    return meshes, dropped, list(influences)


def name_prefix(joints):
    """Detect an import-rename prefix such as 'rudra_arg_v002_' (Root_M anchor)."""
    shorts = [j.split("|")[-1].split(":")[-1] for j in joints]
    if "Root_M" in shorts:
        return ""
    for s in shorts:
        if s.endswith("Root_M"):
            return s[: -len("Root_M")]
    return ""


def clean_name(long_name, prefix):
    s = long_name.split("|")[-1].split(":")[-1]
    if prefix and s.startswith(prefix):
        s = s[len(prefix):]
    return s


# --------------------------------------------------------------------------
# step 2: clean skeleton
# --------------------------------------------------------------------------
def gather_bind_offsets(meshes):
    """Per skinCluster X = geomMatrix * bindPreMatrix_j * world_j (rig at its zero pose).

    For a rig sitting exactly at its bind pose X is identity. These AS rigs
    bound the meshes while they were stored at 1/93 scale, so X is a uniform
    93x scale -- the SAME for every influence, which is what makes the rig's
    zero pose a valid linear-skinning rest pose. Returns {sc: X} and the
    largest per-joint deviation from X (0 = the rig really is at bind).
    """
    offsets, worst = {}, 0.0
    for shape, sc in meshes:
        fn = oma.MFnSkinCluster(depend_node(sc))
        G = mmatrix(cmds.getAttr(sc + ".geomMatrix"))
        X0 = None
        for p in fn.influenceObjects():
            idx = fn.indexForInfluenceObject(p)
            bpm = mmatrix(cmds.getAttr("%s.bindPreMatrix[%d]" % (sc, idx)))
            X = G * bpm * p.inclusiveMatrix()
            if X0 is None:
                X0 = X
            else:
                # compare by where X sends a 2 m probe point (cm of disagreement)
                pr = om.MPoint(100, 200, 100)
                worst = max(worst, (pr * X - pr * X0).length())
        offsets[sc] = X0
    return offsets, worst


def build_joint_set(influences):
    """Influences + unweighted leaf end joints parented directly to an influence."""
    infl = set(influences)
    joints = set(influences)
    for j in influences:
        for c in cmds.listRelatives(j, children=True, type="joint", fullPath=True) or []:
            if c not in infl and not cmds.listRelatives(c, children=True, type="joint"):
                joints.add(c)
    return joints


def deform_parent(j, joint_set):
    p = cmds.listRelatives(j, parent=True, fullPath=True)
    while p:
        if p[0] in joint_set:
            return p[0]
        p = cmds.listRelatives(p[0], parent=True, fullPath=True)
    return None


def topo_order(joint_set, parent_of):
    order, seen = [], set()

    def visit(j):
        if j in seen:
            return
        par = parent_of[j]
        if par is not None:
            visit(par)
        seen.add(j)
        order.append(j)

    for j in sorted(joint_set):
        visit(j)
    return order


def build_clean_skeleton(joint_set, prefix):
    parent_of = {j: deform_parent(j, joint_set) for j in joint_set}
    orphans = [j for j in joint_set if parent_of[j] is None]
    order = topo_order(joint_set, parent_of)

    names = {j: clean_name(j, prefix) for j in joint_set}
    dup = sorted({n for n in names.values() if list(names.values()).count(n) > 1})
    if dup:
        raise RuntimeError("duplicate joint names after cleaning: %s" % dup[:10])
    bad = [n for n in names.values() if not re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", n)]
    if bad:
        raise RuntimeError("joint names not valid USD identifiers: %s" % bad[:10])
    if ROOT_JOINT in names.values():
        raise RuntimeError("rig already has a joint named %r" % ROOT_JOINT)

    # rest = the original deform joints' world matrices with the rig at its
    # zero pose (the A-pose); gather_bind_offsets proves this is the bind pose.
    orig_rest = {j: world_matrix(j) for j in order}

    max_shear = max(shear_of(m) for m in orig_rest.values())
    clean_rest = {j: strip_scale(orig_rest[j]) for j in order}

    if not cmds.namespace(exists=NS):
        cmds.namespace(add=NS)
    cmds.select(clear=True)
    root = cmds.createNode("joint", name="%s:%s" % (NS, ROOT_JOINT))
    clean = {}
    for j in order:
        par = parent_of[j]
        par_clean = clean[par] if par else root
        par_world = clean_rest[par] if par else om.MMatrix()
        local = clean_rest[j] * par_world.inverse()
        tm = om.MTransformationMatrix(local)
        t = tm.translation(om.MSpace.kTransform)
        e = tm.rotation(asQuaternion=True).asEulerRotation()
        node = cmds.createNode("joint", name="%s:%s" % (NS, names[j]), parent=par_clean)
        cmds.setAttr(node + ".translate", t.x, t.y, t.z)
        cmds.setAttr(node + ".jointOrient", *[math.degrees(a) for a in (e.x, e.y, e.z)])
        cmds.setAttr(node + ".rotate", 0, 0, 0)
        cmds.setAttr(node + ".rotateOrder", cmds.getAttr(j + ".rotateOrder"))
        cmds.setAttr(node + ".segmentScaleCompensate", 0)
        cmds.setAttr(node + ".radius", 0.5)
        clean[j] = cmds.ls(node, long=True)[0]

    # K_j maps the original joint's world matrix onto the clean joint's:
    #   clean_world(pose) = K_j * orig_world(pose),  K_j = clean_rest * orig_rest^-1
    K = {j: clean_rest[j] * orig_rest[j].inverse() for j in order}
    jo_quat = {j: om.MEulerRotation(*[math.radians(a) for a in cmds.getAttr(clean[j] + ".jointOrient")[0]]).asQuaternion()
               for j in order}
    return dict(order=order, parent_of=parent_of, names=names, clean=clean, root=root,
                orig_rest=orig_rest, clean_rest=clean_rest, K=K, jo_quat=jo_quat,
                orphans=orphans, max_shear=max_shear)


def pose_clean_from_original(skel):
    """Copy the original deform joints' current world matrices onto the clean skeleton."""
    worlds = {}
    for j in skel["order"]:
        wc = skel["K"][j] * world_matrix(j)
        worlds[j] = wc
        par = skel["parent_of"][j]
        par_w = worlds[par] if par else om.MMatrix()
        local = wc * par_w.inverse()
        tm = om.MTransformationMatrix(local)
        t = tm.translation(om.MSpace.kTransform)
        s = tm.scale(om.MSpace.kTransform)
        q = tm.rotation(asQuaternion=True) * skel["jo_quat"][j].inverse()
        e = q.asEulerRotation()
        e.reorderIt(cmds.getAttr(skel["clean"][j] + ".rotateOrder"))
        node = skel["clean"][j]
        cmds.setAttr(node + ".translate", t.x, t.y, t.z)
        cmds.setAttr(node + ".rotate", *[math.degrees(a) for a in (e.x, e.y, e.z)])
        cmds.setAttr(node + ".scale", *s)


def reset_clean_to_rest(skel):
    for j in skel["order"]:
        node = skel["clean"][j]
        par = skel["parent_of"][j]
        par_w = skel["clean_rest"][par] if par else om.MMatrix()
        t = om.MTransformationMatrix(skel["clean_rest"][j] * par_w.inverse()).translation(om.MSpace.kTransform)
        cmds.setAttr(node + ".translate", t.x, t.y, t.z)
        cmds.setAttr(node + ".rotate", 0, 0, 0)
        cmds.setAttr(node + ".scale", 1, 1, 1)


# --------------------------------------------------------------------------
# step 3: meshes + weights
# --------------------------------------------------------------------------
def copy_bind_mesh(shape, sc, new_name, parent, X):
    """New mesh from the skinCluster's input geometry (bind shape, UVs, normals),
    points mapped to the rig's zero-pose world space by X (see gather_bind_offsets)."""
    fn_sc = oma.MFnSkinCluster(depend_node(sc))
    idx = fn_sc.indexForOutputShape(depend_node(shape))
    plug = om.MFnDependencyNode(depend_node(sc)).findPlug("input", False)
    in_geo = plug.elementByLogicalIndex(idx).child(0).asMObject()
    xform = cmds.createNode("transform", name=new_name, parent=parent)
    new_shape_obj = om.MFnMesh().copy(in_geo, depend_node(xform))
    fn = om.MFnMesh(new_shape_obj)
    # rest shape = the rig's own deformed output at its zero pose (A-pose):
    # equals input * X except where the deltaMush does not reproduce its rest
    # exactly (border vertices; up to ~0.7 cm on Rudra). What the rig shows
    # is what the clean mesh binds to.
    shown = om.MFnMesh(dag_path(shape)).getPoints(om.MSpace.kWorld)
    pts = fn.getPoints(om.MSpace.kObject)
    for i in range(len(pts)):
        pts[i] = shown[i]
    fn.setPoints(pts, om.MSpace.kObject)
    new_shape = om.MFnDagNode(new_shape_obj).fullPathName()
    new_shape = cmds.rename(new_shape, new_name + "Shape")
    new_shape = cmds.ls(new_shape, long=True)[0]
    copy_shading(shape, new_shape)
    return cmds.ls(xform, long=True)[0], new_shape


def copy_shading(src_shape, dst_shape):
    sgs = sorted(set(cmds.listConnections(src_shape, type="shadingEngine") or []))
    src_t = cmds.listRelatives(src_shape, parent=True, fullPath=True)[0]
    dst_t = cmds.listRelatives(dst_shape, parent=True, fullPath=True)[0]
    assigned = False
    for sg in sgs:
        members = cmds.ls(cmds.sets(sg, q=True) or [], long=True) or []
        faces = []
        for m in members:
            base = m.split(".")[0]
            if base in (src_shape, src_t):
                if "." in m:
                    faces.append(dst_t + "." + m.split(".", 1)[1])
                else:
                    faces = [dst_shape]
                    break
        if faces:
            cmds.sets(faces, e=True, forceElement=sg)
            assigned = True
    if not assigned:
        cmds.sets(dst_shape, e=True, forceElement="initialShadingGroup")


def read_weights(shape, sc):
    fn = oma.MFnSkinCluster(depend_node(sc))
    n = cmds.polyEvaluate(shape, vertex=True)
    w, ninf = fn.getWeights(dag_path(shape), full_vertex_component(n))
    infl = [p.fullPathName() for p in fn.influenceObjects()]
    return np.array(w, dtype=np.float64).reshape(n, ninf), infl


def cap_and_normalize(W, k=MAX_INFLUENCES, prune=PRUNE_BELOW):
    W = W.copy()
    if W.shape[1] > k:
        idx = np.argsort(-W, axis=1)[:, k:]
        np.put_along_axis(W, idx, 0.0, axis=1)
    W[W < prune] = 0.0
    s = W.sum(axis=1, keepdims=True)
    zero = (s[:, 0] == 0)
    s[zero] = 1.0
    return W / s, int(zero.sum())


def bind_with_weights(shape, joints, W, name):
    """skinCluster on shape bound to joints (clean skeleton at rest), weights W [n x len(joints)]."""
    sc = cmds.skinCluster(joints, shape, toSelectedBones=True, bindMethod=0, skinMethod=0,
                          normalizeWeights=1, maximumInfluences=MAX_INFLUENCES,
                          obeyMaxInfluences=False, removeUnusedInfluence=False, name=name)[0]
    set_weights(shape, sc, joints, W)
    return sc


def set_weights(shape, sc, joints, W):
    fn = oma.MFnSkinCluster(depend_node(sc))
    infl_paths = [p.fullPathName() for p in fn.influenceObjects()]
    col = {cmds.ls(j, long=True)[0]: i for i, j in enumerate(joints)}
    order = [col[p] for p in infl_paths]
    Wsc = W[:, order]
    n = Wsc.shape[0]
    fn.setWeights(dag_path(shape), full_vertex_component(n),
                  om.MIntArray(list(range(len(infl_paths)))),
                  om.MDoubleArray(Wsc.ravel().tolist()), False)


def add_teacher_deltamush(shape, src_dm, src_shape):
    dm = cmds.deltaMush(shape, name=shape.split("|")[-1].replace("Shape", "") + "_DM")[0]
    for a in ("smoothingIterations", "smoothingStep", "inwardConstraint", "outwardConstraint",
              "distanceWeight", "displacement", "pinBorderVertices", "envelope"):
        cmds.setAttr("%s.%s" % (dm, a), cmds.getAttr("%s.%s" % (src_dm, a)))
    src_scale = cmds.getAttr(src_dm + ".scale")[0]
    # The original's 'scale' (93) compensates its rig scale; the clean
    # skeleton has scale 1, so the deltas need scale 1.
    cmds.setAttr(dm + ".scale", 1, 1, 1)
    n = cmds.polyEvaluate(src_shape, vertex=True)
    w = cmds.percent(src_dm, src_shape + ".vtx[0:%d]" % (n - 1), q=True, value=True)
    for i, v in enumerate(w or []):
        if abs(v - 1.0) > 1e-6:
            cmds.percent(dm, shape + ".vtx[%d]" % i, value=v)
    return dm, src_scale, sum(1 for v in (w or []) if abs(v - 1.0) > 1e-6)


# ---- deformer -> linear weights (least squares) ---------------------------
# Maya's bakeDeformer was tried first: in mayapy 2026 it returned in a flat
# ~21 s per mesh and left the weights bit-identical to the input, so the fit
# is done here instead: sample random poses of the clean skeleton, record
# the teacher (skin + deltaMush) and solve, per vertex, the non-negative,
# sum-to-one linear-skinning weights that best reproduce it.
BAKE_SAMPLES = int(os.environ.get("RB_SAMPLES", 96))
BAKE_RINGS = int(os.environ.get("RB_RINGS", 4))            # candidates = influences within N edge rings
BAKE_CANDIDATES = int(os.environ.get("RB_CANDS", 16))
BAKE_RIDGE = 0.05         # pull toward the original weights (cm^2 units)
BODY_ROT_DEG = float(os.environ.get("RB_ROT", 70.0))
FACE_ROT_DEG = 15.0
FACE_TRANS_CM = 0.5


def nnls(A, b, tol=1e-10):
    """Lawson-Hanson non-negative least squares (small dense problems)."""
    m, n = A.shape
    P = np.zeros(n, dtype=bool)
    x = np.zeros(n)
    w = A.T @ (b - A @ x)
    for _ in range(3 * n):
        if P.all() or w[~P].max() <= tol:
            break
        j = np.argmax(np.where(P, -np.inf, w))
        P[j] = True
        while True:
            s = np.zeros(n)
            s[P] = np.linalg.lstsq(A[:, P], b, rcond=None)[0]
            if s[P].min() > tol:
                break
            mask = P & (s <= tol)
            alpha = np.min(x[mask] / (x[mask] - s[mask]))
            x = x + alpha * (s - x)
            P &= x > tol
            x[~P] = 0.0
        x = s
        w = A.T @ (b - A @ x)
    return x


def solve_vertex(p4, Mrel_J, target, w0):
    """Weights over candidate joints J for one vertex. Mrel_J: (S, J, 4, 4)."""
    q = np.einsum("k,sjkl->sjl", p4, Mrel_J)[:, :, :3]          # (S, J, 3)
    S, J = q.shape[0], q.shape[1]
    A = q.transpose(0, 2, 1).reshape(S * 3, J)
    b = target.reshape(S * 3)
    scale = max(1.0, float(np.abs(A).max()))
    mu = 100.0 * scale
    lam = math.sqrt(BAKE_RIDGE)
    A_aug = np.vstack([A, mu * np.ones((1, J)), lam * np.eye(J)])
    b_aug = np.concatenate([b, [mu], lam * w0])
    w = nnls(A_aug, b_aug)
    if (w > PRUNE_BELOW).sum() > MAX_INFLUENCES:
        keep = np.argsort(-w)[:MAX_INFLUENCES]
        w2 = nnls(A_aug[:, keep], b_aug)
        w = np.zeros(J)
        w[keep] = w2
    w[w < PRUNE_BELOW] = 0.0
    s = w.sum()
    return w / s if s > 0 else w0


def mesh_edges(shape):
    it = om.MItMeshEdge(dag_path(shape))
    e = []
    while not it.isDone():
        e.append((it.vertexId(0), it.vertexId(1)))
        it.next()
    return np.array(e, dtype=np.int64)


def as_np(m):
    return np.array(list(m), dtype=np.float64).reshape(4, 4)


def bake_deltamush_to_weights(entries, skel, work, seed=7):
    t0 = time.time()
    rng = np.random.default_rng(seed)
    dm_entries = [e for e in entries if "teacher" in e]
    if not dm_entries:
        return {}
    joints = skel["order"]
    face_root = "|" + C("FaceJoint_M")
    is_face = {j: (face_root + "|") in j for j in joints}
    rest_inv = {j: as_np(skel["clean_rest"][j]).copy() for j in joints}
    rest_inv = {j: np.linalg.inv(m) for j, m in rest_inv.items()}
    rest_t = {j: cmds.getAttr(skel["clean"][j] + ".translate")[0] for j in joints}
    jidx = {skel["clean"][j]: i for i, j in enumerate(joints)}

    Mrel = np.zeros((BAKE_SAMPLES, len(joints), 4, 4))
    targets = {e["name"]: [] for e in dm_entries}
    for s in range(BAKE_SAMPLES):
        for j in joints:
            node = skel["clean"][j]
            amp = FACE_ROT_DEG if is_face[j] else BODY_ROT_DEG
            cmds.setAttr(node + ".rotate", *rng.uniform(-amp, amp, 3))
            if is_face[j]:
                t = np.array(rest_t[j]) + rng.uniform(-FACE_TRANS_CM, FACE_TRANS_CM, 3)
                cmds.setAttr(node + ".translate", *t)
        for i, j in enumerate(joints):
            Mrel[s, i] = rest_inv[j] @ as_np(world_matrix(skel["clean"][j]))
        for e in dm_entries:
            targets[e["name"]].append(mesh_points_world(e["teacher"]))
    reset_clean_to_rest(skel)
    t_sample = time.time() - t0

    stats = {}
    for e in dm_entries:
        t1 = time.time()
        P = mesh_points_world(e["linear"])                  # rest (skeleton is at rest)
        T = np.stack(targets[e["name"]])                   # (S, n, 3)
        Wc = e["Wc"]
        n, k = Wc.shape
        cols = np.array([jidx[cmds.ls(j, long=True)[0]] for j in e["jl"]])
        # neighbourhood influence: spread weights over N edge rings
        edges = mesh_edges(e["linear"])
        Wf = e["Wfull"]
        Wn = Wf.copy()
        for _ in range(BAKE_RINGS):
            acc = Wn.copy()
            np.add.at(acc, edges[:, 0], Wn[edges[:, 1]])
            np.add.at(acc, edges[:, 1], Wn[edges[:, 0]])
            Wn = acc
        Wfit = Wc.copy()
        solved = 0
        for v in range(n):
            nz = np.nonzero(Wn[v])[0]
            if len(nz) <= 1:
                continue
            cand = nz[np.argsort(-Wn[v, nz])[:BAKE_CANDIDATES]]
            p4 = np.array([P[v, 0], P[v, 1], P[v, 2], 1.0])
            w0 = Wf[v, cand] / max(Wf[v, cand].sum(), 1e-12)
            w = solve_vertex(p4, Mrel[:, cols[cand]], T[:, v], w0)
            Wfit[v] = 0.0
            Wfit[v, cand] = w
            solved += 1
        Wfit, _ = cap_and_normalize(Wfit)
        _, bak_shape = copy_bind_mesh(e["orig_shape"], e["sc"], "%s:%s_baked" % (NS, e["name"]), work, e["X"])
        bind_with_weights(bak_shape, e["jl"], Wfit, "%s:%s_bakedSkin" % (NS, e["name"]))
        e["baked"] = bak_shape
        e["Wfit"] = Wfit
        stats[e["name"]] = dict(vertices_solved=solved, seconds=round(time.time() - t1, 1),
                                max_infl=int((Wfit > 0).sum(axis=1).max()))
        log("baked", e["name"], stats[e["name"]])
    stats["_sampling_seconds"] = round(t_sample, 1)
    stats["_samples"] = BAKE_SAMPLES
    log("bake total s", round(time.time() - t0, 1))
    return stats


# --------------------------------------------------------------------------
# step 4: validation poses (Advanced Skeleton control names)
# --------------------------------------------------------------------------
def rotate_ctrl_world(ctrl, axis, deg):
    ctrl = C(ctrl)
    if not cmds.objExists(ctrl):
        return False
    W = world_matrix(ctrl)
    p = om.MVector(*cmds.xform(ctrl, q=True, ws=True, rotatePivot=True))
    ax = om.MVector(*axis).normal()
    R = om.MQuaternion(math.radians(deg), ax).asMatrix()
    Tm = om.MTransformationMatrix()
    Tm.setTranslation(-p, om.MSpace.kWorld)
    Tp = om.MTransformationMatrix()
    Tp.setTranslation(p, om.MSpace.kWorld)
    W2 = W * Tm.asMatrix() * R * Tp.asMatrix()
    cmds.xform(ctrl, ws=True, matrix=list(W2))
    return True


def joint_pos(name):
    name = C(name)
    return om.MVector(*cmds.xform(name, q=True, ws=True, t=True))


def set_extreme(plug, which):
    node, attr = plug.split(".", 1)
    node = C(node)
    plug = node + "." + attr
    if not cmds.objExists(node) or not cmds.attributeQuery(attr, node=node, exists=True):
        return False
    val = None
    lim_flag = {"translateX": "tx", "translateY": "ty", "translateZ": "tz"}.get(attr)
    if lim_flag:
        en = cmds.transformLimits(node, q=True, **{"e" + lim_flag: True})
        lim = cmds.transformLimits(node, q=True, **{lim_flag: True})
        i = 0 if which == "min" else 1
        if en[i]:
            val = lim[i]
    else:
        if cmds.attributeQuery(attr, node=node, **{which + "Exists": True}):
            val = cmds.attributeQuery(attr, node=node, **{which: True})[0]
    if val is None:
        val = -1.0 if which == "min" else 1.0
    cmds.setAttr(plug, val)
    return True


FKIK_SWITCHES = ["FKIKArm_L", "FKIKArm_R", "FKIKLeg_L", "FKIKLeg_R", "FKIKSpine_M"]
POSED_CTRLS = ["FKShoulder_L", "FKShoulder_R", "FKElbow_L", "FKElbow_R", "FKWrist_L", "FKWrist_R",
               "FKHip_L", "FKHip_R", "FKKnee_L", "FKKnee_R", "FKAnkle_L", "FKAnkle_R",
               "FKRoot_M", "FKSpine1_M", "FKChest_M", "FKNeck_M", "FKHead_M",
               "FKRootPart1_M", "FKRootPart2_M", "FKSpine1Part1_M", "FKSpine1Part2_M"]
FACE_PLUGS = [("ctrlMouth_M.translateY", "min"), ("ctrlEye_L.blink", "max"), ("ctrlEye_R.blink", "max"),
              ("ctrlMouthCorner_L.translateY", "max"), ("ctrlMouthCorner_R.translateY", "max"),
              ("ctrlBrow_L.translateY", "max"), ("ctrlBrow_R.translateY", "max")]


def reset_controls(default_vals):
    for plug, v in default_vals.items():
        try:
            cmds.setAttr(plug, v)
        except RuntimeError:
            pass


def snapshot_controls():
    vals = {}
    for c in POSED_CTRLS:
        c = C(c)
        if cmds.objExists(c):
            for a in ("rotateX", "rotateY", "rotateZ", "translateX", "translateY", "translateZ"):
                vals["%s.%s" % (c, a)] = cmds.getAttr("%s.%s" % (c, a))
    for plug, _ in FACE_PLUGS:
        node, attr = C(plug.split(".")[0]), plug.split(".")[1]
        if cmds.objExists(node) and cmds.attributeQuery(attr, node=node, exists=True):
            vals[node + "." + attr] = cmds.getAttr(node + "." + attr)
    return vals


def forearm_axis(side):
    try:
        return tuple(joint_pos("Wrist_" + side) - joint_pos("Elbow_" + side))
    except Exception:
        return (1, 0, 0)


def pose_arms_raised():
    rotate_ctrl_world("FKShoulder_L", (0, 0, 1), 100)
    rotate_ctrl_world("FKShoulder_R", (0, 0, 1), -100)
    rotate_ctrl_world("FKElbow_L", (0, 1, 0), -40)
    rotate_ctrl_world("FKElbow_R", (0, 1, 0), 40)


def pose_knee_bend():
    for s in "LR":
        rotate_ctrl_world("FKHip_" + s, (1, 0, 0), -100)
        rotate_ctrl_world("FKKnee_" + s, (1, 0, 0), 130)
        rotate_ctrl_world("FKAnkle_" + s, (1, 0, 0), -30)


def pose_wrist_twist():
    for s, sign in (("L", 1), ("R", -1)):
        rotate_ctrl_world("FKWrist_" + s, forearm_axis(s), 80 * sign)
        rotate_ctrl_world("FKWrist_" + s, (0, 0, 1), 40 * sign)


def pose_spine_bend():
    for c in ("FKRoot_M", "FKSpine1_M", "FKChest_M"):
        rotate_ctrl_world(c, (1, 0, 0), 20)
    rotate_ctrl_world("FKChest_M", (0, 0, 1), 20)


def pose_head_turn():
    rotate_ctrl_world("FKNeck_M", (0, 1, 0), 30)
    rotate_ctrl_world("FKHead_M", (0, 1, 0), 40)
    rotate_ctrl_world("FKHead_M", (1, 0, 0), 20)


def pose_face():
    return [plug for plug, which in FACE_PLUGS if set_extreme(plug, which)]


def pose_combo():
    pose_spine_bend()
    pose_head_turn()
    pose_arms_raised()
    pose_wrist_twist()
    pose_knee_bend()
    pose_face()


POSES = [("arms_raised", pose_arms_raised), ("knee_bend", pose_knee_bend),
         ("wrist_twist", pose_wrist_twist), ("spine_bend", pose_spine_bend),
         ("head_turn", pose_head_turn), ("face", pose_face), ("combo", pose_combo)]


def measure(entries, skel, variants):
    """entries: list of dicts with orig shape + variant shapes; returns per-mesh stats."""
    out = {}
    for e in entries:
        P0 = mesh_points_world(e["orig_shape"])
        stats = {}
        for v in variants:
            if v not in e:
                continue
            d = np.linalg.norm(mesh_points_world(e[v]) - P0, axis=1)
            worst = int(np.argmax(d))
            stats[v] = dict(max_cm=round(float(d.max()), 4), mean_cm=round(float(d.mean()), 5),
                            p99_cm=round(float(np.percentile(d, 99)), 4),
                            worst_vertex=worst, worst_joint=e["dominant"][worst])
        out[e["name"]] = stats
    return out


# --------------------------------------------------------------------------
# step 5: cleanup + export
# --------------------------------------------------------------------------
def strip_scene(keep_top):
    cams = {"persp", "top", "front", "side"}
    for a in cmds.ls(assemblies=True, long=True):
        short = a.split("|")[-1]
        if a != keep_top and short not in cams:
            try:
                cmds.lockNode(a, lock=False)
                cmds.delete(a)
            except RuntimeError as exc:
                log("WARN could not delete", a, exc)
    # object sets / display layers / script nodes the rig shipped
    for n in cmds.ls(type="objectSet"):
        if cmds.objExists(n) and cmds.nodeType(n) == "objectSet" and not cmds.referenceQuery(n, isNodeReferenced=True) \
                and n not in ("defaultLightSet", "defaultObjectSet"):
            try:
                cmds.delete(n)
            except RuntimeError:
                pass
    for n in cmds.ls(type="displayLayer"):
        if n != "defaultLayer" and cmds.objExists(n):
            cmds.delete(n)
    for n in cmds.ls(type="script"):
        if cmds.objExists(n) and n not in ("sceneConfigurationScriptNode", "uiConfigurationScriptNode"):
            cmds.delete(n)
    for n in cmds.ls(type="dagPose"):
        if cmds.objExists(n) and not cmds.listConnections(n + ".members", s=True, d=False):
            cmds.delete(n)
    mel.eval("MLdeleteUnused;")
    # anything left that is not part of an exportable character (orphaned rig
    # utility nodes that MLdeleteUnused keeps, e.g. distanceBetween/animCurveUU)
    keep_types = {"joint", "mesh", "transform", "skinCluster", "dagPose", "shadingEngine", "materialInfo",
                  "lambert", "blinn", "phong", "standardSurface", "openPBRSurface", "file", "place2dTexture",
                  "groupId", "groupParts", "tweak", "camera", "script", "displayLayer", "displayLayerManager",
                  "renderLayer", "renderLayerManager", "lightLinker", "shapeEditorManager",
                  "poseInterpolatorManager", "objectSet", "partition", "nodeGraphEditorInfo"}
    removed = []
    for n in cmds.ls(dag=False) or []:
        if not cmds.objExists(n) or cmds.ls(n, readOnly=True) or cmds.ls(n, defaultNodes=True):
            continue
        t = cmds.nodeType(n)
        if t in keep_types or t.startswith("hyper"):
            continue
        try:
            cmds.lockNode(n, lock=False)
            cmds.delete(n)
            removed.append(t)
        except RuntimeError:
            pass
    if removed:
        log("removed leftover nodes", sorted(set(removed)))
    for p in cmds.unknownPlugin(q=True, list=True) or []:
        try:
            cmds.unknownPlugin(p, remove=True)
        except RuntimeError:
            pass
    for n in cmds.ls(type=["unknown", "unknownDag", "unknownTransform"]) or []:
        try:
            cmds.lockNode(n, lock=False)
            cmds.delete(n)
        except RuntimeError:
            pass
    # leave the build namespace
    if cmds.namespace(exists=NS):
        cmds.namespace(setNamespace=":")
        cmds.namespace(moveNamespace=(NS, ":"), force=True)
        cmds.namespace(removeNamespace=NS)


def export_usd(top, usd_path, char):
    cmds.loadPlugin("mayaUsdPlugin", quiet=True)
    cmds.select(top, replace=True)
    cmds.mayaUSDExport(file=usd_path, selection=True, exportSkels="auto", exportSkin="auto",
                       exportBlendShapes=False, shadingMode="useRegistry",
                       convertMaterialsTo=["UsdPreviewSurface"], defaultMeshScheme="none",
                       exportUVs=True, exportColorSets=False, exportDisplayColor=False,
                       stripNamespaces=True, defaultUSDFormat="usda", defaultPrim=char,
                       unit="cm", upAxis="y", exportInstances=False)


def postprocess_usd(usd_path, char):
    """Shape the export like the kit Manny arg crate and report what it looks like."""
    from pxr import Gf, Sdf, Usd, UsdGeom, UsdSkel, Vt

    stage = Usd.Stage.Open(usd_path)
    report = {}
    roots = [p for p in stage.Traverse() if p.IsA(UsdSkel.Root)]
    skels = [p for p in stage.Traverse() if p.IsA(UsdSkel.Skeleton)]
    report["skel_roots_raw"] = [str(p.GetPath()) for p in roots]
    report["skeletons_raw"] = [str(p.GetPath()) for p in skels]
    if len(skels) != 1:
        raise RuntimeError("expected exactly one Skeleton, got %s" % report["skeletons_raw"])
    top = stage.GetPrimAtPath("/" + char)
    if not top:
        raise RuntimeError("no /%s prim in export" % char)
    # SkelRoot = the defaultPrim, like kit Manny's arg crate (/manny SkelRoot)
    if roots and roots[0].GetPath() != top.GetPath():
        for r in roots:
            r.SetTypeName("Xform")
    top.SetTypeName("SkelRoot")
    stage.SetDefaultPrim(top)
    Usd.ModelAPI(top).SetKind("component")
    # metersPerUnit 1 + 0.01 scale on the SkelRoot (kit Manny convention)
    UsdGeom.SetStageMetersPerUnit(stage, 1.0)
    UsdGeom.SetStageUpAxis(stage, UsdGeom.Tokens.y)
    xf = UsdGeom.Xformable(top)
    xf.ClearXformOpOrder()
    xf.AddScaleOp().Set(Gf.Vec3f(0.01, 0.01, 0.01))

    skel = UsdSkel.Skeleton(skels[0])
    joints = list(skel.GetJointsAttr().Get())
    leafs = [j.split("/")[-1] for j in joints]
    report["skeleton_path"] = str(skels[0].GetPath())
    report["joint_count"] = len(joints)
    report["duplicate_leaf_names"] = sorted({n for n in leafs if leafs.count(n) > 1})
    report["bad_identifier_names"] = [n for n in leafs if not re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", n)]

    # Skeleton owns skel:animationSource -> <skel>/Animation (rest pose),
    # exactly as kit Manny: find_skel_root_in_asset then returns the Skeleton.
    anim_path = skels[0].GetPath().AppendChild("Animation")
    anim = UsdSkel.Animation.Define(stage, anim_path)
    anim.GetJointsAttr().Set(joints)
    rest = skel.GetRestTransformsAttr().Get()
    report["rest_transforms_authored"] = bool(rest)
    if not rest:
        topo = UsdSkel.Topology(joints)
        bind_x = skel.GetBindTransformsAttr().Get()
        rest = UsdSkel.ComputeJointLocalTransforms(topo, bind_x, Vt.Matrix4dArray([x.GetInverse() for x in bind_x]))
        skel.GetRestTransformsAttr().Set(rest)
    # mayaUSD takes bindTransforms from skinCluster bindPreMatrix, so joints no
    # skinCluster uses (HeadEnd_M, Finger4, ToesEnd, ...) get IDENTITY -- UE
    # builds its reference pose from bindTransforms and would put them at the
    # origin. Rest == bind for this rig, so bind = world(rest) for every joint.
    topo = UsdSkel.Topology(joints)
    bind_x = skel.GetBindTransformsAttr().Get()
    world = UsdSkel.ConcatJointTransforms(topo, rest)
    fixed, worst_skinned = [], 0.0
    for i, jn in enumerate(joints):
        d = (bind_x[i].ExtractTranslation() - world[i].ExtractTranslation()).GetLength()
        if bind_x[i] == Gf.Matrix4d(1.0) and d > 1e-3:
            fixed.append(jn.split("/")[-1])
        else:
            worst_skinned = max(worst_skinned, d)
    skel.GetBindTransformsAttr().Set(world)
    report["bind_transforms_fixed_unskinned_joints"] = fixed
    report["bind_vs_rest_max_cm_skinned_joints"] = round(worst_skinned, 6)
    tr, rot, sc = UsdSkel.DecomposeTransforms(rest)
    anim.GetTranslationsAttr().Set(tr)
    anim.GetRotationsAttr().Set(rot)
    anim.GetScalesAttr().Set(sc)
    UsdSkel.BindingAPI.Apply(skels[0]).CreateAnimationSourceRel().SetTargets([anim_path])

    meshes = [p for p in stage.Traverse() if p.IsA(UsdGeom.Mesh)]
    mesh_info = {}
    for m in meshes:
        b = UsdSkel.BindingAPI(m)
        ji = b.GetJointIndicesPrimvar()
        tgt = b.GetSkeletonRel().GetTargets() if b.GetSkeletonRel() else []
        mesh_info[m.GetName()] = dict(path=str(m.GetPath()), influences_per_vertex=ji.GetElementSize() if ji else 0,
                                      skel_rel=[str(t) for t in tgt],
                                      blendshapes=b.GetBlendShapeTargetsRel().HasAuthoredTargets()
                                      if b.GetBlendShapeTargetsRel() else False)
    report["meshes"] = mesh_info
    stage.GetRootLayer().Save()

    # skinning check: USD rest skinning == bind points (catches unit/bind errors)
    cache = UsdSkel.Cache()
    sroot = UsdSkel.Root(top)
    cache.Populate(sroot, Usd.TraverseInstanceProxies())
    skel_q = cache.GetSkelQuery(skel)
    xforms = skel_q.ComputeSkinningTransforms(Usd.TimeCode.Default())
    worst = 0.0
    for b in cache.ComputeSkelBindings(sroot, Usd.TraverseInstanceProxies()):
        for sq in b.GetSkinningTargets():
            prim = sq.GetPrim()
            pts = UsdGeom.Mesh(prim).GetPointsAttr().Get()
            skinned = Vt.Vec3fArray(pts)
            sq.ComputeSkinnedPoints(xforms, skinned, Usd.TimeCode.Default())
            d = max((Gf.Vec3d(a) - Gf.Vec3d(c)).GetLength() for a, c in zip(pts, skinned)) if len(pts) else 0
            worst = max(worst, d)
    report["usd_rest_skinning_max_err_cm"] = round(worst, 5)
    return report


# --------------------------------------------------------------------------
# main
# --------------------------------------------------------------------------
def hard_exit(code):
    """Terminate without teardown: in mayapy 2026, releasing the scene / pxr
    objects after a mayaUSD export crashes and Maya then writes a
    "[Recovered]" scene into %TEMP%."""
    sys.stdout.flush()
    sys.stderr.flush()
    if os.name == "nt":
        import ctypes
        k32 = ctypes.windll.kernel32
        k32.GetCurrentProcess.restype = ctypes.c_void_p
        k32.TerminateProcess.argtypes = [ctypes.c_void_p, ctypes.c_uint]
        k32.TerminateProcess(k32.GetCurrentProcess(), code)
    os._exit(code)


def guard_paths(inp, out_dir):
    inp_dir = os.path.normcase(os.path.realpath(os.path.dirname(inp)))
    out_real = os.path.normcase(os.path.realpath(out_dir))
    if out_real == inp_dir:
        raise SystemExit("refusing: out_dir is the input's folder")
    if out_real.startswith("p:"):
        raise SystemExit("refusing: out_dir is on P:")


def asset_name(inp, top_refs, override):
    if override:
        return override
    stem = os.path.splitext(os.path.basename(top_refs[0] if len(top_refs) == 1 else inp))[0]
    return re.sub(r"(_arg)?(_v\d+)?$", "", stem, flags=re.I) or stem


def main(argv):
    args = [a for a in argv if not a.startswith("--")]
    flags = [a for a in argv if a.startswith("--")]
    if len(args) < 2:
        raise SystemExit(__doc__)
    inp, out_dir = os.path.abspath(args[0]), os.path.abspath(args[1])
    name_override = None
    for f in flags:
        if f.startswith("--name="):
            name_override = f.split("=", 1)[1]
    do_bake = "--no-bake" not in flags
    guard_paths(inp, out_dir)
    os.makedirs(out_dir, exist_ok=True)
    t_start = time.time()
    result = {"input": inp}

    # 0 ----------------------------------------------------------------
    top_refs, imported, ui_unit = open_input(inp)
    char = asset_name(inp, top_refs, name_override)
    result.update(asset=char, imported_references=imported, rig_ui_unit=ui_unit,
                  time_unit=cmds.currentUnit(q=True, time=True), up_axis=cmds.upAxis(q=True, axis=True))
    log("asset", char, "refs imported", imported, "ui unit", ui_unit, "time", result["time_unit"],
        "up", result["up_axis"])
    if "--save-localized" in flags:
        loc = os.path.join(out_dir, os.path.splitext(os.path.basename(inp))[0] + "_localized.ma")
        if os.path.normcase(os.path.realpath(loc)) == os.path.normcase(os.path.realpath(inp)):
            raise SystemExit("refusing to overwrite input")
        cmds.file(rename=loc)
        cmds.file(save=True, type="mayaAscii", force=True)
        result["localized_copy"] = loc
        log("saved localized copy", loc)
        cmds.currentUnit(linear="cm")

    # 1 ----------------------------------------------------------------
    meshes, dropped, influences = discover()
    prefix = name_prefix(influences)
    global RIG_PREFIX
    RIG_PREFIX = prefix
    result.update(render_meshes=[m for m, _ in meshes], dropped_meshes=dropped, influence_count=len(influences),
                  stripped_prefix=prefix)
    methods = {sc: cmds.getAttr(sc + ".skinningMethod") for _, sc in meshes}
    result["skinning_methods"] = sorted(set(methods.values()))
    mesh_bs = {m: history_of_type(m, "blendShape") for m, _ in meshes}
    result["mesh_blendshapes"] = {k: v for k, v in mesh_bs.items() if v}
    result["all_blendshape_nodes"] = {b: cmds.blendShape(b, q=True, geometry=True) for b in cmds.ls(type="blendShape")}
    mesh_dm = {m: history_of_type(m, "deltaMush") for m, _ in meshes}
    other_defs = {}
    for m, sc in meshes:
        defs = [h for h in cmds.listHistory(m, pruneDagObjects=True) or []
                if "geometryFilter" in (cmds.nodeType(h, inherited=True) or [])
                and cmds.nodeType(h) not in ("skinCluster", "deltaMush", "tweak")]
        if defs:
            other_defs[m] = [(d, cmds.nodeType(d)) for d in defs]
    result["unhandled_deformers"] = other_defs
    log("meshes", len(meshes), "dropped (no skin)", len(dropped), "influences", len(influences),
        "prefix", repr(prefix), "unhandled deformers", other_defs)

    # 2 ----------------------------------------------------------------
    offsets, rest_dev = gather_bind_offsets(meshes)
    joint_set = build_joint_set(influences)
    skel = build_clean_skeleton(joint_set, prefix)
    x_scales = sorted({round(om.MTransformationMatrix(X).scale(om.MSpace.kWorld)[0], 4) for X in offsets.values()})
    result.update(joint_count=len(joint_set) + 1, rig_zero_vs_bind_cm=round(rest_dev, 6),
                  skin_input_to_world_scale=x_scales, max_rest_shear=round(skel["max_shear"], 6),
                  orphans=[skel["names"][o] for o in skel["orphans"]])
    log("joints", len(joint_set) + 1, "rig-zero vs bind (cm @2m probe)", rest_dev,
        "skin input->world scale", x_scales, "orphans", result["orphans"], "max shear", skel["max_shear"])
    rest_scales = sorted({round(om.MTransformationMatrix(m).scale(om.MSpace.kWorld)[0], 3) for m in skel["orig_rest"].values()})
    result["original_joint_world_scales"] = rest_scales

    # 3 ----------------------------------------------------------------
    grp = cmds.createNode("transform", name="%s:%s" % (NS, char))
    geo = cmds.createNode("transform", name="%s:geo" % NS, parent=grp)
    work = cmds.createNode("transform", name="%s:work" % NS)
    cmds.parent(skel["root"], grp)
    skel["root"] = cmds.ls("%s:%s" % (NS, ROOT_JOINT), long=True)[0]
    for j in skel["order"]:
        skel["clean"][j] = cmds.ls("%s:%s" % (NS, skel["names"][j]), long=True)[0]

    entries = []
    for shape, sc in meshes:
        tname = cmds.listRelatives(shape, parent=True)[0].split(":")[-1]
        if prefix and tname.startswith(prefix):
            tname = tname[len(prefix):]
        W, infl = read_weights(shape, sc)
        jl = [skel["clean"][i] for i in infl]
        Wc, nzero = cap_and_normalize(W)
        e = dict(name=tname, orig_shape=shape, orig_sc=sc, orig_max_infl=int((W > 0).sum(axis=1).max()),
                 verts_over_8=int(((W > 0).sum(axis=1) > MAX_INFLUENCES).sum()))
        # linear copy
        _, lin_shape = copy_bind_mesh(shape, sc, "%s:%s" % (NS, tname), geo, offsets[sc])
        bind_with_weights(lin_shape, jl, Wc, "%s:%s_skin" % (NS, tname))
        e["linear"] = lin_shape
        e["dominant"] = [skel["names"][infl[k]] for k in np.argmax(Wc, axis=1)]
        # teacher = the ORIGINAL deformation on the clean skeleton: uncapped
        # weights (+ deltaMush when the rig has one). Built when there is
        # something to fit: a deltaMush, or vertices with > 8 influences.
        Wfull = W / np.maximum(W.sum(axis=1, keepdims=True), 1e-12)
        if mesh_dm[shape] or e["verts_over_8"]:
            _, tea_shape = copy_bind_mesh(shape, sc, "%s:%s_teacher" % (NS, tname), work, offsets[sc])
            bind_with_weights(tea_shape, jl, Wfull, "%s:%s_teacherSkin" % (NS, tname))
            e["teacher"] = tea_shape
            if mesh_dm[shape]:
                dm, src_scale, n_dm_w = add_teacher_deltamush(tea_shape, mesh_dm[shape][0], shape)
                e["dm_scale_original"] = list(src_scale)
                e["dm_painted_vertices"] = n_dm_w
        e.update(jl=jl, Wc=Wc, Wfull=Wfull, sc=sc, X=offsets[sc], infl=infl)
        entries.append(e)
        log("mesh", tname, "verts", len(Wc), "orig max infl", e["orig_max_infl"], "verts>8", e["verts_over_8"],
            "zero-weight verts", nzero, "deltaMush", bool(mesh_dm[shape]))
    reset_clean_to_rest(skel)
    if do_bake:
        fit_stats = bake_deltamush_to_weights(entries, skel, work)
        result["bake_fit"] = fit_stats
    reset_clean_to_rest(skel)

    # 4 ----------------------------------------------------------------
    variants = ["linear", "teacher", "baked"]
    for k in ("FKIKArm_L", "FKIKArm_R", "FKIKLeg_L", "FKIKLeg_R", "FKIKSpine_M"):
        if cmds.objExists(C(k) + ".FKIKBlend"):
            cmds.setAttr(C(k) + ".FKIKBlend", 0)
    defaults = snapshot_controls()
    validation = {}
    validation["bind"] = measure(entries, skel, variants)
    fj = "|" + C("FaceJoint_M")
    face_joints = [j for j in skel["order"] if (fj + "|") in j or j.endswith(fj)]
    face_motion = {}
    for pname, fn in POSES:
        reset_controls(defaults)
        rest_face = {j: mpos(world_matrix(j)) for j in face_joints}
        fn()
        pose_clean_from_original(skel)
        validation[pname] = measure(entries, skel, variants)
        if pname == "face" and face_joints:
            moved = [(mpos(world_matrix(j)) - rest_face[j]).length() for j in face_joints]
            face_motion = dict(face_joints=len(face_joints), moved_over_0p1cm=sum(1 for m in moved if m > 0.1),
                               max_move_cm=round(max(moved), 3))
        log("pose", pname, "done")
    reset_controls(defaults)
    reset_clean_to_rest(skel)
    result["face_pose_joint_motion"] = face_motion

    # choose per mesh: lower mean error over the posed set
    choice = {}
    for e in entries:
        def score(v):
            vals = [validation[p][e["name"]][v]["mean_cm"] for p, _ in POSES if v in validation[p][e["name"]]]
            return sum(vals) / len(vals) if vals else float("inf")
        cands = [v for v in ("linear", "baked") if v in e]
        best = min(cands, key=score)
        choice[e["name"]] = dict(chosen=best, **{"score_" + v: round(score(v), 5) for v in cands + (["teacher"] if "teacher" in e else [])})
    result["choice"] = choice
    result["validation"] = validation

    # summary rows: worst over poses for chosen variant
    summary = {}
    for e in entries:
        v = choice[e["name"]]["chosen"]
        rows = [(p, validation[p][e["name"]][v]) for p, _ in POSES]
        worst_p, worst_s = max(rows, key=lambda r: r[1]["max_cm"])
        summary[e["name"]] = dict(variant=v, bind_max_cm=validation["bind"][e["name"]][v]["max_cm"],
                                  pose_max_cm=worst_s["max_cm"], pose_max_at=worst_p, pose_max_joint=worst_s["worst_joint"],
                                  pose_mean_cm=round(sum(r[1]["mean_cm"] for r in rows) / len(rows), 5))
    result["summary"] = summary
    for k, v in summary.items():
        log("SUMMARY", k, v)

    # 5 ----------------------------------------------------------------
    # keep chosen variant under geo, drop the rest
    for e in entries:
        keep = e[choice[e["name"]]["chosen"]]
        keep_t = cmds.listRelatives(keep, parent=True, fullPath=True)[0]
        if choice[e["name"]]["chosen"] != "linear":
            lin_t = cmds.listRelatives(e["linear"], parent=True, fullPath=True)[0]
            cmds.delete(lin_t)
            keep_t = cmds.parent(keep_t, geo)[0]
            keep_t = cmds.rename(keep_t, "%s:%s" % (NS, e["name"]))
            shp = cmds.listRelatives(keep_t, shapes=True, noIntermediate=True, fullPath=True)[0]
            cmds.rename(shp, "%s:%sShape" % (NS, e["name"]))
        # final hard cap + normalise on whatever skin is left
        sc = history_of_type(cmds.ls("%s:%s" % (NS, e["name"]), long=True)[0], "skinCluster")[0]
        shp = cmds.ls("%s:%sShape" % (NS, e["name"]), long=True)[0]
        W, infl = read_weights(shp, sc)
        Wc, _ = cap_and_normalize(W)
        set_weights(shp, sc, infl, Wc)
        cmds.setAttr(sc + ".maxInfluences", MAX_INFLUENCES)
        cmds.setAttr(sc + ".maintainMaxInfluences", 1)
        e["final_max_infl"] = int((Wc > 0).sum(axis=1).max())
        e["final_unique_influences"] = int(((Wc > 0).sum(axis=0) > 0).sum())
    cmds.delete(work)
    result["final_influences"] = {e["name"]: dict(max_per_vertex=e["final_max_infl"],
                                                  joints_used=e["final_unique_influences"]) for e in entries}

    strip_scene(cmds.ls(grp, long=True)[0])
    top = cmds.ls(char, long=True)[0]
    from collections import Counter
    result["output_node_types"] = dict(Counter(cmds.nodeType(n) for n in cmds.ls(dag=False)
                                               if not cmds.ls(n, readOnly=True)))
    result["output_dag_types"] = dict(Counter(cmds.nodeType(n) for n in cmds.ls(dag=True)))
    connected = [j for j in cmds.ls(type="joint") if cmds.listConnections(j, s=True, d=False,
                 exactType=False, type="constraint") or cmds.listConnections(j + ".rotate", s=True, d=False)]
    result["joints_with_input_connections"] = connected

    ma_path = os.path.join(out_dir, "%s_clean.ma" % char)
    cmds.file(rename=ma_path)
    cmds.file(save=True, type="mayaAscii", force=True)
    log("saved", ma_path)

    usd_path = os.path.join(out_dir, "%s_arg.usda" % char)
    export_usd(top, usd_path, char)
    result["usd"] = postprocess_usd(usd_path, char)
    log("usd", json.dumps(result["usd"], indent=1)[:3000])

    result["seconds"] = round(time.time() - t_start, 1)
    with open(os.path.join(out_dir, "validation.json"), "w") as fh:
        json.dump(result, fh, indent=1, default=str)
    with open(os.path.join(out_dir, "rebuild_log.txt"), "w") as fh:
        fh.write("\n".join(LOG_LINES))
    log("DONE in", result["seconds"], "s")
    hard_exit(0)


if __name__ == "__main__":
    code = 0
    try:  # main() ends with hard_exit(0); this path only runs on failure
        main(sys.argv[1:])
    except BaseException:
        import traceback
        traceback.print_exc()
        code = 1
    hard_exit(code)
