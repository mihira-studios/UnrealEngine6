"""B5 retarget probe (2026-12-14): can the stock UEFN -> UE5 Manny retargeter drive a CONVERTED DCC character (Manny's 161
joints + x_* extras, USD rest = Manny's rest rotations, USD bind = the character's own Blender pose) with hands and feet
landing where the simulation's land? Read-only measurement; decides how the Route bake retargets converted characters.

    UE console, sc04 open (any shot), choreoGRAPH not needed:
        py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/b5_retarget_probe.py" prim=/world/sc04/chr/Rudra
    options: crate=<path to the character's published or pack .usdc> (default: found from the stage's payload),
             keep [look=<variant>] (default own: leave our own retarget's vault clip on the character + Manny's, in
             memory only; look=<UE variant> leaves that retargeter for the IK Retarget editor instead)
Run 10 adds `own_fk` / `own` / `own_clip`: our own retarget (OwnRetarget: world-delta FK from an aim-aligned start pose,
two-bone IK onto the source's planted hands / balls, every other bone rebuilt from its parent) = the C++ bake plan;
own_clip = the same written into a clip on the character's skeleton and read back.

For each traversal clip of the simulation mannequin (SKM_UEFN_Mannequin) it batch-retargets onto:
    manny      SKM_Manny with the stock RTG_UEFN_to_UE5_Mannequin            = what the bake records today (the bar)
    stock      the character's mesh, stock retargeter, untouched             = expected WRONG arms (bind != Manny pose)
    rest       copy of the stock retargeter, target pose = USD rest (Manny's rotations) + the stock target offsets
    autoalign  copy, target pose = Epic's auto-align chain to chain
    rest_b2s   `rest` + hands and feet blended to the source position (Blend to Source op, arms + legs 1.0)
and measures, against the source clip (component space, all frames):
    hand_cm    hand position error on frames the source hand is planted (speed < 20 cm/s)    <- vault / mantle plants
    foot_cm    ball position error on frames the source ball is planted (speed < 10 cm/s)
    arm_deg    direction error of upperarm->lowerarm and lowerarm->hand (pose shape; ~bind gap if the pose is wrong)
    leg_deg    same for thigh->calf, calf->foot
Writes nothing to disk except the JSON report. Scratch assets live in /TheatreLocomotion/_TheatreB5Probe, are never saved
and are deleted at the end (unless `keep`).
Report: .crew/scripts/out/b5_retarget_probe.json, log lines prefixed [b5rt].
"""
import json
import math
import os
import sys
import traceback

import numpy as np
import unreal

TAG = "[b5rt]"
TL = "/TheatreLocomotion/Characters"
UEFN_MESH = TL + "/UEFN_Mannequin/Meshes/SKM_UEFN_Mannequin.SKM_UEFN_Mannequin"
MANNY_MESH = TL + "/UE5_Mannequins/Meshes/SKM_Manny.SKM_Manny"
RTG_STOCK = TL + "/UE5_Mannequins/Rigs/RTG_UEFN_to_UE5_Mannequin.RTG_UEFN_to_UE5_Mannequin"
SCRATCH = "/TheatreLocomotion/_TheatreB5Probe"
TRAV = TL + "/UEFN_Mannequin/Animations/Traversal"
CLIPS = [
    "Vault/M_Neutral_Traversal_Vault_1_0_walk_F_Rfoot",
    "Vault/M_Neutral_Traversal_Vault_1_0_run_F_Lfoot",
    "Vault/M_Neutral_Traversal_Vault_1_0_stand_F_Lfoot",
    "Mantle/M_Neutral_Traversal_Mantle_1_0_walk_F_Rfoot",
    "Mantle/M_Neutral_Traversal_Mantle_1_0_stand_F_Lfoot",
    "Hurdle/M_Neutral_Traversal_Hurdle_1_0_walk_F_Rfoot",
    "Climb/M_Neutral_Traversal_Climb_Start_2_5_stand_F_Lfoot",
]
HANDS = ("hand_l", "hand_r")
BALLS = ("ball_l", "ball_r")
ARM_SEGS = (("upperarm_l", "lowerarm_l"), ("lowerarm_l", "hand_l"), ("upperarm_r", "lowerarm_r"), ("lowerarm_r", "hand_r"))
LEG_SEGS = (("thigh_l", "calf_l"), ("calf_l", "foot_l"), ("thigh_r", "calf_r"), ("calf_r", "foot_r"))
FRAME_SEGS = (("pelvis", "spine_05"), ("spine_05", "head"), ("pelvis", "thigh_l"), ("pelvis", "thigh_r"))
B2S_CHAINS = ("LeftArm", "RightArm", "LeftLeg", "RightLeg")
OUT = "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/out/b5_retarget_probe.json"

SRC, TGT = unreal.RetargetSourceOrTarget.SOURCE, unreal.RetargetSourceOrTarget.TARGET
_report = {"notes": [], "warnings": []}


def say(msg):
    unreal.log(f"{TAG} {msg}")


def warn(msg):
    _report["warnings"].append(msg)
    unreal.log_warning(f"{TAG} WARN {msg}")


def load(path):
    return unreal.EditorAssetLibrary.load_asset(path)


def as_dict(m):
    try:
        return dict(m)
    except Exception:  # noqa: BLE001
        return {k: m[k] for k in m.keys()}


# ---------------------------------------------------------------------------------------------------------------------
# quaternion / matrix helpers (Hamilton product, column-vector matrices: q_a * q_b == M_a @ M_b, as FQuat A*B)
# ---------------------------------------------------------------------------------------------------------------------

def qmat(x, y, z, w):
    n = math.sqrt(x * x + y * y + z * z + w * w) or 1.0
    x, y, z, w = x / n, y / n, z / n, w / n
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def mat_q(m):
    """3x3 rotation -> (x, y, z, w)."""
    t = np.trace(m)
    if t > 0:
        s = math.sqrt(t + 1.0) * 2
        return ((m[2, 1] - m[1, 2]) / s, (m[0, 2] - m[2, 0]) / s, (m[1, 0] - m[0, 1]) / s, 0.25 * s)
    i = int(np.argmax(np.diag(m)))
    j, k = (i + 1) % 3, (i + 2) % 3
    s = math.sqrt(1.0 + m[i, i] - m[j, j] - m[k, k]) * 2
    q = [0.0, 0.0, 0.0, 0.0]
    q[i] = 0.25 * s
    q[j] = (m[j, i] + m[i, j]) / s
    q[k] = (m[k, i] + m[i, k]) / s
    q[3] = (m[k, j] - m[j, k]) / s
    return tuple(q)


def uq_mat(q):
    return qmat(q.x, q.y, q.z, q.w)


def angle_deg(a, b):
    c = (np.trace(a.T @ b) - 1.0) / 2.0
    return math.degrees(math.acos(max(-1.0, min(1.0, c))))


def signed_perms():
    import itertools
    for p in itertools.permutations(range(3)):
        for s in itertools.product((1, -1), repeat=3):
            k = np.zeros((3, 3))
            for r in range(3):
                k[r, p[r]] = s[r]
            yield k


# ---------------------------------------------------------------------------------------------------------------------
# finding the character
# ---------------------------------------------------------------------------------------------------------------------

def stage_actor():
    sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    actors = [a for a in sub.get_all_level_actors() if isinstance(a, unreal.UsdStageActor)]
    if not actors:
        raise RuntimeError("no UsdStageActor in the level - open sc04 first")
    return actors[0]


def mesh_of(comp):
    for getter in ("get_skeletal_mesh_asset", "get_editor_property"):
        try:
            return comp.get_skeletal_mesh_asset() if getter == "get_skeletal_mesh_asset" else comp.get_editor_property("skeletal_mesh_asset")
        except Exception:  # noqa: BLE001
            continue
    return None


def character_mesh(prim_paths):
    """The skeletal mesh UE generated for the character's SkelRoot / Skeleton prim (the stage actor's generated component,
    or a SkeletalMeshComponent attached below it) - the one with the converted rig's x_* joints."""
    actor = stage_actor()
    for path in prim_paths:
        comp = actor.get_generated_component(path)
        if comp is None:
            continue
        cands = [comp] if isinstance(comp, unreal.SkeletalMeshComponent) else []
        owner = comp.get_owner()
        if owner is not None:
            cands += list(owner.get_components_by_class(unreal.SkeletalMeshComponent))
        for c in comp.get_children_components(True) if hasattr(comp, "get_children_components") else []:
            if isinstance(c, unreal.SkeletalMeshComponent):
                cands.append(c)
        for c in cands:
            mesh = mesh_of(c)
            if mesh is None:
                continue
            names = [str(n) for n in unreal.AnimPoseExtensions.get_bone_names(ref_pose(mesh))]
            if any(n.startswith("x_") for n in names):
                return mesh, names
    raise RuntimeError(f"no generated skeletal mesh with x_* joints for {prim_paths} - is the character's payload loaded?")


def ref_pose(mesh):
    skel = mesh.get_editor_property("skeleton")
    try:
        return unreal.AnimPoseExtensions.get_reference_pose(skel)
    except TypeError:
        pose = unreal.AnimPose()
        unreal.AnimPoseExtensions.get_reference_pose(skel, pose)
        return pose


def locate(prim, given_crate):
    """(SkelRoot path, Skeleton path, crate file) under the slot, read with pxr from the stage actor's root layer file
    (only that prim's payload is loaded; nothing is authored)."""
    from pxr import Usd, UsdSkel
    root = stage_actor().get_editor_property("root_layer")
    root = getattr(root, "file_path", None) or root.get_editor_property("file_path")
    stage = Usd.Stage.Open(root, Usd.Stage.LoadNone)
    if not stage.GetPrimAtPath(prim):
        raise RuntimeError(f"{prim} is not on {root}")
    stage.Load(prim)
    skel_root = skel = crate = None
    for p in Usd.PrimRange(stage.GetPrimAtPath(prim)):
        if skel_root is None and p.IsA(UsdSkel.Root):
            skel_root = str(p.GetPath())
        if p.IsA(UsdSkel.Skeleton):
            skel = str(p.GetPath())
            for spec in p.GetPrimStack():
                if spec.layer.realPath.lower().endswith(".usdc"):
                    crate = spec.layer.realPath
                    break
            break
    if skel is None:
        raise RuntimeError(f"no Skeleton under {prim}")
    crate = given_crate or crate
    if not crate:
        raise RuntimeError(f"cannot find the character crate under {prim}; pass crate=<path>")
    return skel_root, skel, crate


def usd_rest_and_bind(crate):
    """{joint leaf: (rest local 3x3, bind local 3x3)} from the crate's Skeleton (joint space)."""
    from pxr import Gf, Usd, UsdSkel
    stage = Usd.Stage.Open(crate)
    skel = next(UsdSkel.Skeleton(p) for p in stage.Traverse() if p.IsA(UsdSkel.Skeleton))
    joints = [str(j) for j in skel.GetJointsAttr().Get()]
    rest = skel.GetRestTransformsAttr().Get()
    bind = skel.GetBindTransformsAttr().Get()
    idx = {j: i for i, j in enumerate(joints)}
    out = {}
    for i, j in enumerate(joints):
        p = idx.get(j.rpartition("/")[0])
        bl = bind[i] * (bind[p].GetInverse() if p is not None else Gf.Matrix4d(1))
        rq, bq = rest[i].ExtractRotationQuat(), bl.ExtractRotationQuat()
        conv = lambda q: qmat(q.GetImaginary()[0], q.GetImaginary()[1], q.GetImaginary()[2], q.GetReal())  # noqa: E731
        out[j.rsplit("/", 1)[-1]] = (conv(rq), conv(bq))
    return out


# ---------------------------------------------------------------------------------------------------------------------
# retargeter variants
# ---------------------------------------------------------------------------------------------------------------------

def dup_rtg(name):
    path = f"{SCRATCH}/{name}"
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        unreal.EditorAssetLibrary.delete_asset(path)
    rtg = unreal.EditorAssetLibrary.duplicate_asset(RTG_STOCK, path)
    if rtg is None:
        raise RuntimeError(f"could not duplicate {RTG_STOCK} to {path}")
    return rtg


def stock_target_pose(ctrl):
    name = ctrl.get_current_retarget_pose_name(TGT)
    poses = as_dict(ctrl.get_retarget_poses(TGT))
    pose = poses.get(name)
    if pose is None:
        return str(name), {}, unreal.Vector()
    offs = {str(k): v for k, v in as_dict(pose.get_editor_property("bone_rotation_offsets")).items()}
    return str(name), offs, pose.get_editor_property("root_translation_offset")


def make_rest_variant(char_ref_local, usd, stock_offsets, stock_root, left=False, name="RTG_B5_rest"):
    """Target pose = (char ref)^-1 * (USD rest in UE frames) * stock offset, per Manny joint. The USD -> UE frame map K
    (a signed permutation) is MEASURED from bind locals vs the generated mesh's reference locals (the importer built the
    reference pose from bind)."""
    names = [n for n in char_ref_local if n in usd and not n.startswith("x_") and n != "root"]   # root: kit basis
    best = None
    for k in signed_perms():
        errs = [angle_deg(k @ usd[n][1] @ k.T, char_ref_local[n]) for n in names]
        score = float(np.median(errs))
        if best is None or score < best[0]:
            best = (score, k, max(errs))
    score, k, worst = best
    _report["frame_map"] = {"K": k.tolist(), "bind_vs_ref_median_deg": score, "bind_vs_ref_max_deg": worst}
    say(f"USD->UE frame map: median {score:.3f} deg, worst {worst:.3f} deg between converted bind and the mesh reference pose")
    if score > 0.5:
        warn("the USD->UE frame map does not reproduce the reference pose (median > 0.5 deg): the `rest` variant is unreliable")
    rtg = dup_rtg(name)
    ctrl = unreal.IKRetargeterController.get_controller(rtg)
    pose_name = ctrl.create_retarget_pose(unreal.Name("B5_MannyRest"), TGT)
    ctrl.set_current_retarget_pose(pose_name, TGT)
    gap = []
    for n in names:
        rest_ue = k @ usd[n][0] @ k.T
        s = stock_offsets.get(n)
        s_m = uq_mat(s) if s is not None else np.eye(3)
        # right: ref @ delta = rest (offset applied after the ref local); left: delta @ ref = rest
        delta = (rest_ue @ s_m @ char_ref_local[n].T) if left else (char_ref_local[n].T @ rest_ue @ s_m)
        x, y, z, w = mat_q(delta)
        ctrl.set_rotation_offset_for_retarget_pose_bone(unreal.Name(n), unreal.Quat(x, y, z, w), TGT)
        gap.append(angle_deg(char_ref_local[n], rest_ue))
    if stock_root.length() > 1e-6:
        ctrl.set_root_offset_in_retarget_pose(stock_root, TGT)
    _report["bind_to_rest_gap_deg"] = {"median": float(np.median(gap)), "max": float(max(gap))}
    say(f"rest variant: {len(names)} bone offsets; bind->rest gap median {np.median(gap):.1f} deg, max {max(gap):.1f} deg")
    return rtg


def usd_joint_order(crate):
    """[(leaf, parent leaf or None)] in the crate Skeleton's joint order (parents first)."""
    from pxr import Usd, UsdSkel
    stage = Usd.Stage.Open(crate)
    skel = next(UsdSkel.Skeleton(p) for p in stage.Traverse() if p.IsA(UsdSkel.Skeleton))
    out = []
    for j in (str(j) for j in skel.GetJointsAttr().Get()):
        par = j.rpartition("/")[0]
        out.append((j.rsplit("/", 1)[-1], par.rsplit("/", 1)[-1] if par else None))
    return out


def log_stock_offsets(offs):
    rows = sorted(((n, angle_deg(np.eye(3), uq_mat(q))) for n, q in offs.items()), key=lambda r: -r[1])
    _report["stock_offsets_deg"] = {n: a for n, a in rows}
    say("stock target pose offsets (deg, in SK_Mannequin bone frames): " + ", ".join(f"{n} {a:.1f}" for n, a in rows))


def make_manny_ref_variant(name="RTG_B5_manny_ref"):
    """Control: stock retargeter, IK ops off, target pose = SK_Mannequin's bare reference pose (no stock offsets).
    If its arms read ~24 deg, the stock offsets are what put Manny's arms right, and the character lost them."""
    rtg = dup_rtg(name)
    ctrl = unreal.IKRetargeterController.get_controller(rtg)
    pose = ctrl.create_retarget_pose(unreal.Name("B5_Ref"), TGT)
    ctrl.set_current_retarget_pose(pose, TGT)
    return make_ops_off_variant(name, IK_OPS, rtg)


def make_rest_global_variant(manny, char_ref_local, usd, order, offs, stock_root, name="RTG_B5_rest_global",
                             skip=(), ik_off=True):
    """Target pose = the stock target pose's WORLD-space effect carried onto the character's USD rest.
    Run 7: the USD rest equals SK_Mannequin's reference pose in position but NOT in bone frames (upperarm 64 deg,
    pelvis 120 deg local), so make_rest_variant's `rest @ stock offset` rotated each offset about the wrong axes.
    Here, per joint: D = G_skm_posed * G_skm_ref^-1 (what the stock offsets do in component space), target global
    T = D * G_char_rest, then local offset = char_ref_local^-1 * (T_parent^-1 * T).
    `skip`: joints whose stock offset is dropped (identity) - run 9 A/B for the legs' constant ~7 deg.
    `ik_off`: False keeps the stock IK ops (the caller then scales the source to the character's units)."""
    k = np.array(_report["frame_map"]["K"])
    rp = ref_pose(manny)
    skm_l = {}
    for n, _ in order:
        if n.startswith("x_"):
            continue
        try:
            skm_l[n] = uq_mat(unreal.AnimPoseExtensions.get_bone_pose(rp, unreal.Name(n), unreal.AnimPoseSpaces.LOCAL).rotation)
        except Exception:  # noqa: BLE001 - bone not on SK_Mannequin
            pass
    g_ref, g_pose, g_cr, t = {}, {}, {}, {}
    for n, par in order:
        rest_ue = char_ref_local["root"] if n == "root" else k @ usd[n][0] @ k.T
        g_cr[n] = (g_cr[par] if par else np.eye(3)) @ rest_ue
        if n in skm_l and (par is None or par in g_ref):
            s_m = uq_mat(offs[n]) if (n in offs and n not in skip) else np.eye(3)
            g_ref[n] = (g_ref[par] if par else np.eye(3)) @ skm_l[n]
            g_pose[n] = (g_pose[par] if par else np.eye(3)) @ skm_l[n] @ s_m
            d = g_pose[n] @ g_ref[n].T
        else:   # x_ extras and anything SK_Mannequin lacks follow their parent's delta
            d = t[par] @ g_cr[par].T if par else np.eye(3)
        t[n] = d @ g_cr[n]
    rtg = dup_rtg(name)
    ctrl = unreal.IKRetargeterController.get_controller(rtg)
    pose_name = ctrl.create_retarget_pose(unreal.Name("B5_RestGlobal"), TGT)
    ctrl.set_current_retarget_pose(pose_name, TGT)
    n_set, moved = 0, []
    for n, par in order:
        if n == "root" or n.startswith("x_") or n not in char_ref_local:
            continue
        local = (t[par].T if par else np.eye(3)) @ t[n]
        delta = char_ref_local[n].T @ local
        x, y, z, w = mat_q(delta)
        ctrl.set_rotation_offset_for_retarget_pose_bone(unreal.Name(n), unreal.Quat(x, y, z, w), TGT)
        n_set += 1
        if n in offs or n in REST_DIAG:
            moved.append((n, angle_deg(t[n], g_cr[n])))
    if stock_root.length() > 1e-6:
        ctrl.set_root_offset_in_retarget_pose(stock_root, TGT)
    say(f"{name}: {n_set} bone offsets; stock pose carried in world space, per joint (deg moved off the USD rest): "
        + ", ".join(f"{n} {a:.1f}" for n, a in moved))
    _report.setdefault("rest_global", {})[name] = {n: a for n, a in moved}
    return make_ops_off_variant(name, IK_OPS, rtg) if ik_off else rtg


LEG_OFFSET_JOINTS = ("thigh_l", "thigh_r", "calf_l", "calf_r", "foot_l", "foot_r", "ball_l", "ball_r")


def add_scale_source(rtg, factor, name):
    """Scale Source op (factor = the character mesh's units, 100): the source pose and every IK goal are scaled into
    the 100x skeleton's space, so the IK ops run in one consistent unit (run 3 ran them life-size source vs 100x
    target). Speed Plant's threshold is a speed in target units, so it is scaled by the same factor."""
    ctrl = unreal.IKRetargeterController.get_controller(rtg)
    idx = ctrl.add_retarget_op("/Script/IKRig.IKRetargetScaleSourceOp")
    oc = ctrl.get_op_controller(idx)
    st = oc.get_settings()
    st.set_editor_property("source_scale_factor", float(factor))
    oc.set_settings(st)
    ctrl.move_retarget_op_in_stack(idx, 0)
    notes = [f"scale source x{factor:g}"]
    for i in range(ctrl.get_num_retarget_ops()):
        c = ctrl.get_op_controller(i)
        if c and "SpeedPlanting" in c.get_class().get_name():
            st = c.get_settings()
            v = st.get_editor_property("speed_threshold")
            st.set_editor_property("speed_threshold", v * factor)
            c.set_settings(st)
            notes.append(f"speed plant threshold {v:g} -> {v * factor:g}")
    say(f"{name}: " + ", ".join(notes) + "; ops now " + ", ".join(
        f"{r['kind'].replace('IKRetarget', '').replace('Controller', '')}{'' if r['enabled'] else '(off)'}" for r in dump_ops(rtg)))
    return rtg


REST_DIAG = ("pelvis", "spine_01", "spine_03", "spine_05", "neck_01", "head", "clavicle_l", "upperarm_l", "lowerarm_l",
             "hand_l", "clavicle_r", "upperarm_r", "thigh_l", "calf_l", "foot_l")


def rest_vs_skm(manny, char_ref_local, usd):
    """Per Manny joint: local rotation gap between SK_Mannequin's reference pose and (a) the USD rest in UE frames,
    (b) the character mesh reference pose (= its bind). Also the same gap measured relative to the root (world)."""
    fm = _report.get("frame_map")
    if not fm:   # make_rest_variant measures K; recompute here if it has not run yet
        names = [n for n in char_ref_local if n in usd and not n.startswith("x_") and n != "root"]
        k = min(signed_perms(), key=lambda k: float(np.median([angle_deg(k @ usd[n][1] @ k.T, char_ref_local[n]) for n in names])))
    else:
        k = np.array(fm["K"])
    rp = ref_pose(manny)
    skm = {}
    for n in char_ref_local:
        if n.startswith("x_"):
            continue
        try:
            skm[n] = uq_mat(unreal.AnimPoseExtensions.get_bone_pose(rp, unreal.Name(n), unreal.AnimPoseSpaces.LOCAL).rotation)
        except Exception:  # noqa: BLE001 - bone not on SK_Mannequin
            pass
    rows = []
    for n, m in skm.items():
        if n not in usd or n == "root":
            continue
        rows.append((n, angle_deg(m, k @ usd[n][0] @ k.T), angle_deg(m, char_ref_local[n])))
    rest_gaps = sorted(rows, key=lambda r: -r[1])
    _report["rest_vs_skm"] = {"rows": [{"joint": n, "usd_rest_deg": a, "char_ref_deg": b} for n, a, b in rows],
                              "median_usd_rest_deg": float(np.median([r[1] for r in rows])) if rows else None}
    say(f"USD rest vs SK_Mannequin ref (local rot): {len(rows)} joints, median {np.median([r[1] for r in rows]):.2f} deg; "
        f"worst " + ", ".join(f"{n} {a:.1f}" for n, a, _ in rest_gaps[:10]))
    by = {n: (a, b) for n, a, b in rows}
    say("  joint        usd_rest  char_ref(bind)   (deg vs SK_Mannequin ref, local)")
    for n in REST_DIAG:
        if n in by:
            say(f"  {n:12s} {by[n][0]:7.1f}  {by[n][1]:7.1f}")


def make_autoalign_variant():
    rtg = dup_rtg("RTG_B5_autoalign")
    ctrl = unreal.IKRetargeterController.get_controller(rtg)
    pose_name = ctrl.create_retarget_pose(unreal.Name("B5_AutoAlign"), TGT)
    ctrl.set_current_retarget_pose(pose_name, TGT)
    ctrl.auto_align_all_bones(TGT, unreal.RetargetAutoAlignMethod.CHAIN_TO_CHAIN)
    return rtg


def add_blend_to_source(rtg):
    """Blend to Source = 1 on arms + legs, if the stack has that op. Returns a note."""
    ctrl = unreal.IKRetargeterController.get_controller(rtg)
    for i in range(ctrl.get_num_retarget_ops()):
        oc = ctrl.get_op_controller(i)
        kind = oc.get_class().get_name() if oc else ""
        if "BlendToSource" not in kind:
            continue
        ctrl.set_retarget_op_enabled(i, True)
        s = oc.get_settings()
        chains = list(s.get_editor_property("chains"))
        done = []
        for c in chains:
            if str(c.get_editor_property("target_chain_name")) in B2S_CHAINS:
                c.set_editor_property("blend_to_source", 1.0)
                c.set_editor_property("translation_alpha", 1.0)
                done.append(str(c.get_editor_property("target_chain_name")))
        s.set_editor_property("chains", chains)
        s.set_editor_property("alpha", 1.0)
        oc.set_settings(s)
        if not done:
            warn(f"Blend to Source op {i} has none of {B2S_CHAINS} in its chains: rest_b2s = rest")
        return f"op {i} {kind}: blend_to_source 1.0 on {done}"
    warn("the stock retargeter has no Blend to Source op: rest_b2s = rest (no change)")
    return "no Blend to Source op"


IK_OPS = ("BlendToSource", "OffsetGoals", "SpeedPlanting", "RunIKRig", "AlignPoleVector")


def make_ops_off_variant(name, kinds, rtg=None):
    """Stock retargeter (or `rtg`) with every op whose class name contains one of `kinds` disabled."""
    rtg = rtg or dup_rtg(name)
    ctrl = unreal.IKRetargeterController.get_controller(rtg)
    off = []
    for i in range(ctrl.get_num_retarget_ops()):
        oc = ctrl.get_op_controller(i)
        kind = oc.get_class().get_name() if oc else ""
        if any(k in kind for k in kinds):
            ctrl.set_retarget_op_enabled(i, False)
            off.append(kind)
    say(f"{name}: disabled {off}")
    return rtg


def set_fk_one_to_one(rtg, name):
    """Every FK chain -> RotationMode OneToOne. Interpolated (the stock default) samples the source chain at the target
    bone's normalised length param (FKChainsOp.cpp GetTransformAtChainParam), so a character whose upperarm : forearm
    ratio differs from Manny's copies part of the source upper arm's rotation onto its forearm. A converted character
    has Manny's exact chain, so index-for-index is the honest mapping."""
    ctrl = unreal.IKRetargeterController.get_controller(rtg)
    for i in range(ctrl.get_num_retarget_ops()):
        oc = ctrl.get_op_controller(i)
        if not oc or "FKChains" not in oc.get_class().get_name():
            continue
        s = oc.get_settings()
        chains = []
        for c in s.get_editor_property("chains_to_retarget"):
            c.set_editor_property("rotation_mode", unreal.FKChainRotationMode.ONE_TO_ONE)
            chains.append(c)
        s.set_editor_property("chains_to_retarget", chains)
        oc.set_settings(s)
        modes = {str(c.get_editor_property("rotation_mode")) for c in oc.get_settings().get_editor_property("chains_to_retarget")}
        say(f"{name}: FK chains rotation mode now {sorted(modes)}")
    return rtg


def dump_ops(rtg):
    ctrl = unreal.IKRetargeterController.get_controller(rtg)
    rows = []
    for i in range(ctrl.get_num_retarget_ops()):
        oc = ctrl.get_op_controller(i)
        rows.append({"index": i, "kind": oc.get_class().get_name() if oc else None, "name": str(ctrl.get_op_name(i)),
                     "enabled": bool(ctrl.get_retarget_op_enabled(i)),
                     "settings": str(oc.get_settings()) if oc and hasattr(oc, "get_settings") else None})
    return rows


# ---------------------------------------------------------------------------------------------------------------------
# retarget + sample + measure
# ---------------------------------------------------------------------------------------------------------------------

def retarget(clip_path, src_mesh, tgt_mesh, rtg, label):
    folder = f"{SCRATCH}/{label}"
    inputs = unreal.IKRetargetBatchOperationInputs()
    inputs.set_editor_property("assets_to_retarget", [unreal.EditorAssetLibrary.find_asset_data(clip_path)])
    inputs.set_editor_property("source_mesh", src_mesh)
    inputs.set_editor_property("target_mesh", tgt_mesh)
    inputs.set_editor_property("ik_retarget_asset", rtg)
    inputs.set_editor_property("target_path", folder)
    inputs.set_editor_property("use_source_path", False)
    inputs.set_editor_property("include_referenced_assets", False)
    inputs.set_editor_property("overwrite_existing_files", True)
    out = unreal.IKRetargetBatchOperation.run_batch_retarget(inputs)
    if not out:
        raise RuntimeError(f"{label}: batch retarget produced nothing for {clip_path}")
    return out[0].get_asset()


def pose_at(seq, frame, opts):
    try:
        return unreal.AnimPoseExtensions.get_anim_pose_at_frame(seq, frame, opts)
    except TypeError:
        pose = unreal.AnimPose()
        unreal.AnimPoseExtensions.get_anim_pose_at_frame(seq, frame, opts, pose)
        return pose


BONES = sorted({b for seg in ARM_SEGS + LEG_SEGS + FRAME_SEGS for b in seg} | set(HANDS) | set(BALLS) | {"pelvis"})


def sample(seq, mesh):
    opts = unreal.AnimPoseEvaluationOptions()
    opts.set_editor_property("optional_skeletal_mesh", mesh)
    opts.set_editor_property("extract_root_motion", False)
    opts.set_editor_property("incorporate_root_motion_into_pose", True)
    n = unreal.AnimationLibrary.get_num_keys(seq)
    rows = np.zeros((n, len(BONES), 3))
    for f in range(n):
        pose = pose_at(seq, f, opts)
        for i, b in enumerate(BONES):
            t = unreal.AnimPoseExtensions.get_bone_pose(pose, unreal.Name(b), unreal.AnimPoseSpaces.WORLD).translation
            rows[f, i] = (t.x, t.y, t.z)
    return rows


def seg_dirs(rows, segs):
    ix = {b: i for i, b in enumerate(BONES)}
    d = np.stack([rows[:, ix[b]] - rows[:, ix[a]] for a, b in segs], axis=1)
    return d / np.maximum(np.linalg.norm(d, axis=2, keepdims=True), 1e-9)


def kabsch(a, b):
    """Rotation R with R @ a_i ~ b_i (a, b: (N, 3) unit vectors)."""
    h = a.T @ b
    u, _, vt = np.linalg.svd(h)
    d = np.sign(np.linalg.det(vt.T @ u.T))
    return vt.T @ np.diag([1, 1, d]) @ u.T


def measure(src, tgt, fps, units=1.0):
    ix = {b: i for i, b in enumerate(BONES)}
    n = min(len(src), len(tgt))
    src, tgt = src[:n], tgt[:n] / units
    r = kabsch(seg_dirs(tgt, FRAME_SEGS).reshape(-1, 3), seg_dirs(src, FRAME_SEGS).reshape(-1, 3))
    res = _measure_in(src, tgt @ r.T, fps, ix)
    res["frame_rot_deg"] = angle_deg(np.eye(3), r)
    # run 11: the best-fit frame above is fitted on pelvis->thigh / pelvis->spine_05, which differ by PROPORTION, and
    # rotates the whole clip about the origin (hundreds of cm away by the clip end). Both FK variants read ~6 deg on
    # every leg segment = frame_rot_deg exactly. Same component frame by construction (frame map 0.000 deg), so also
    # report the error with no fitted frame.
    res["noalign"] = _measure_in(src, tgt, fps, ix)
    return res


def _measure_in(src, tgt_al, fps, ix):
    res = {}

    def planted(bone, thresh):
        p = src[:, ix[bone]]
        v = np.r_[np.inf, np.linalg.norm(np.diff(p, axis=0), axis=1) * fps]
        return v < thresh

    for key, bones, thresh in (("hand_cm", HANDS, 20.0), ("foot_cm", BALLS, 10.0)):
        errs = []
        for b in bones:
            m = planted(b, thresh)
            errs += list(np.linalg.norm(tgt_al[m, ix[b]] - src[m, ix[b]], axis=1))
        res[key] = {"n": len(errs), "median": float(np.median(errs)) if errs else None, "max": float(max(errs)) if errs else None}
    for key, segs in (("arm_deg", ARM_SEGS), ("leg_deg", LEG_SEGS)):
        a = seg_dirs(tgt_al, segs)
        b = seg_dirs(src, segs)
        ang = np.degrees(np.arccos(np.clip(np.sum(a * b, axis=2), -1, 1))).ravel()
        res[key] = {"median": float(np.median(ang)), "max": float(ang.max())}
        per = np.degrees(np.arccos(np.clip(np.sum(a * b, axis=2), -1, 1)))   # (frames, segs)
        res[key + "_seg"] = {f"{s0}>{s1}": [float(np.median(per[:, j])), float(np.std(per[:, j]))]
                             for j, (s0, s1) in enumerate(segs)}
    return res


DIAG_BONES = ("root", "pelvis", "head", "hand_l", "ball_l")


def ref_positions(mesh):
    rp = ref_pose(mesh)
    out = {}
    for b in DIAG_BONES:
        t = unreal.AnimPoseExtensions.get_bone_pose(rp, unreal.Name(b), unreal.AnimPoseSpaces.WORLD).translation
        out[b] = [round(t.x, 2), round(t.y, 2), round(t.z, 2)]
    return out


def raw_positions(rows):
    ix = {b: i for i, b in enumerate(BONES)}
    n = len(rows)
    return {f"f{f}": {b: [round(float(v), 2) for v in rows[f, ix[b]]] for b in ("pelvis", "hand_l", "ball_l")}
            for f in (0, n // 2, n - 1)}


def keep_for_look(variants, char_mesh, label):
    """`keep`: leave ONE retargeter for a look (target preview mesh = the character), plus its retargeted vault clip and
    the manny_fk vault clip as the reference; delete every other scratch asset. Nothing is saved."""
    clip = CLIPS[0].rsplit("/", 1)[-1]
    if label == "own":
        keep_paths = {f"{SCRATCH}/own/{clip}", f"{SCRATCH}/manny_fk/{clip}"}
        for a in unreal.EditorAssetLibrary.list_assets(SCRATCH, recursive=True, include_folder=False):
            if a.split(".")[0] not in keep_paths:
                unreal.EditorAssetLibrary.delete_asset(a)
        say(f"LOOK: our retarget on the character {SCRATCH}/own/{clip} (double-click: plays on the character's mesh); "
            f"Manny reference {SCRATCH}/manny_fk/{clip}")
        say("LOOK: in-memory only. Do NOT save /TheatreLocomotion/_TheatreB5Probe when the editor asks; the next probe run "
            "replaces it")
        return
    if label not in variants:
        warn(f"look={label}: no such variant ({', '.join(variants)}); keeping nothing")
        unreal.EditorAssetLibrary.delete_directory(SCRATCH)
        return
    mesh, rtg = variants[label]
    ctrl = unreal.IKRetargeterController.get_controller(rtg)
    ctrl.set_preview_mesh(TGT, mesh)
    clip = CLIPS[0].rsplit("/", 1)[-1]
    keep_paths = {rtg.get_path_name().split(".")[0], f"{SCRATCH}/{label}/{clip}", f"{SCRATCH}/manny_fk/{clip}"}
    for a in unreal.EditorAssetLibrary.list_assets(SCRATCH, recursive=True, include_folder=False):
        if a.split(".")[0] not in keep_paths:
            unreal.EditorAssetLibrary.delete_asset(a)
    say(f"LOOK: open {rtg.get_path_name().split('.')[0]} (IK Retarget editor: source = UEFN, target = "
        f"{'the character' if mesh is char_mesh else 'Manny'}; pick any traversal clip in its Asset Browser tab)")
    say(f"LOOK: retargeted vault clip {SCRATCH}/{label}/{clip}; Manny reference {SCRATCH}/manny_fk/{clip}")
    say("LOOK: in-memory only. Do NOT save /TheatreLocomotion/_TheatreB5Probe when the editor asks; the next probe run "
        "replaces it")


# ---------------------------------------------------------------------------------------------------------------------
# run 10: our own retarget (no IK Retargeter) = the plan for the C++ bake, proved here in numpy first
#   1. FK: every driven bone (on both skeletons, not ik_* / twist) copies the source bone's WORLD rotation delta from
#      the source reference pose: G_t = (R_src(f) R_src_ref^-1) G_t_aligned. G_t_aligned = the character's reference
#      pose with each driven bone swung so its aim child points where the source reference's does (no constant bias).
#      Root copied 1:1; pelvis horizontal 1:1, height scaled by the pelvis-height ratio.
#   2. Contacts: two-bone IK (thigh/calf/foot, upperarm/lowerarm/hand) toward the source hand / ball world position on
#      frames the source plants them, blended over RAMP frames; the effector keeps its FK world rotation.
#   3. Rebuild: every other bone (x_*, twist, ik_*, correctives) = parent global x its reference local.
# ---------------------------------------------------------------------------------------------------------------------

RAMP = 4
AIM_NEXT = {"pelvis": ("spine_01",), "spine_01": ("spine_02",), "spine_02": ("spine_03",), "spine_03": ("spine_04",),
            "spine_04": ("spine_05",), "spine_05": ("neck_01",), "neck_01": ("neck_02", "head"), "neck_02": ("head",)}
for _s in "lr":
    AIM_NEXT.update({f"clavicle_{_s}": (f"upperarm_{_s}",), f"upperarm_{_s}": (f"lowerarm_{_s}",),
                     f"lowerarm_{_s}": (f"hand_{_s}",), f"hand_{_s}": (f"middle_metacarpal_{_s}", f"middle_01_{_s}"),
                     f"thigh_{_s}": (f"calf_{_s}",), f"calf_{_s}": (f"foot_{_s}",), f"foot_{_s}": (f"ball_{_s}",)})
LIMBS = (("thigh_l", "calf_l", "foot_l", "ball_l", 10.0), ("thigh_r", "calf_r", "foot_r", "ball_r", 10.0),
         ("upperarm_l", "lowerarm_l", "hand_l", "hand_l", 20.0), ("upperarm_r", "lowerarm_r", "hand_r", "hand_r", 20.0))


def pose_rt(pose, b, space):
    tr = unreal.AnimPoseExtensions.get_bone_pose(pose, unreal.Name(b), space)
    t = tr.translation
    return uq_mat(tr.rotation), np.array([t.x, t.y, t.z])


def sample_full(seq, mesh, bones):
    """{bone: ((F,3,3) world rot, (F,3) world pos)} of the clip on `mesh`, root motion in the pose (as sample())."""
    opts = unreal.AnimPoseEvaluationOptions()
    opts.set_editor_property("optional_skeletal_mesh", mesh)
    opts.set_editor_property("extract_root_motion", False)
    opts.set_editor_property("incorporate_root_motion_into_pose", True)
    n = unreal.AnimationLibrary.get_num_keys(seq)
    rot = {b: np.zeros((n, 3, 3)) for b in bones}
    pos = {b: np.zeros((n, 3)) for b in bones}
    for f in range(n):
        pose = pose_at(seq, f, opts)
        for b in bones:
            rot[b][f], pos[b][f] = pose_rt(pose, b, unreal.AnimPoseSpaces.WORLD)
    return rot, pos


def rot_between(u, v):
    """(F,3,3) minimal rotations taking u -> v (rows of (F,3))."""
    u = u / np.maximum(np.linalg.norm(u, axis=-1, keepdims=True), 1e-12)
    v = v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-12)
    c = np.sum(u * v, axis=-1)
    w = np.cross(u, v)
    k = np.zeros(u.shape[:-1] + (3, 3))
    k[..., 0, 1], k[..., 0, 2], k[..., 1, 2] = -w[..., 2], w[..., 1], -w[..., 0]
    k[..., 1, 0], k[..., 2, 0], k[..., 2, 1] = w[..., 2], -w[..., 1], w[..., 0]
    return np.eye(3) + k + (k @ k) / np.maximum(1.0 + c, 1e-6)[..., None, None]


class OwnRetarget:
    """Set up once per character: reference locals, the aligned correspondence pose, the driven set."""

    def __init__(self, uefn, char_mesh, char_bones, order, units):
        self.units = units
        names = set(char_bones)
        self.order = [(b, p) for b, p in order if b in names]
        self.parent = dict(self.order)
        crp, srp = ref_pose(char_mesh), ref_pose(uefn)
        src_bones = {str(n) for n in unreal.AnimPoseExtensions.get_bone_names(srp)}
        self.l_rot, self.t_ref, c_g, c_p = {}, {}, {}, {}
        for b, _ in self.order:
            self.l_rot[b], t = pose_rt(crp, b, unreal.AnimPoseSpaces.LOCAL)
            self.t_ref[b] = t / units
            c_g[b], p = pose_rt(crp, b, unreal.AnimPoseSpaces.WORLD)
            c_p[b] = p / units
        self.driven = [b for b, _ in self.order if b in src_bones and not b.startswith(("ik_", "x_")) and "twist" not in b]
        dset = set(self.driven)
        self.s_ref = {b: pose_rt(srp, b, unreal.AnimPoseSpaces.WORLD) for b in self.driven}
        kids = {}
        for b, p in self.order:
            if p in dset and b in dset:
                kids.setdefault(p, []).append(b)
        self.aim = {}
        for b in self.driven:
            # body chains by name (the aim may be a grandchild: hand -> middle_01 when the metacarpal is not driven);
            # anything else (fingers) at its one driven child. A hand never aims at a lone thumb (twists the palm).
            if b in AIM_NEXT:
                pick = next((k for k in AIM_NEXT[b] if k in dset), None)
            else:
                ks = kids.get(b, [])
                pick = ks[0] if len(ks) == 1 else None
            if pick:
                self.aim[b] = pick
        # aligned correspondence pose (rotations only). Aim offset in b's frame from the character's reference pose,
        # so an aim two bones down works (the bone between is rigid at its reference local).
        al_g, swing = {}, {}
        for b, p in self.order:
            al_g[b] = (al_g[p] if p else np.eye(3)) @ self.l_rot[b]
            a = self.aim.get(b)
            if a:
                d_t = al_g[b] @ (c_g[b].T @ (c_p[a] - c_p[b]))
                d_s = self.s_ref[a][1] - self.s_ref[b][1]
                s = rot_between(d_t[None], d_s[None])[0]
                swing[b] = angle_deg(np.eye(3), s)
                al_g[b] = s @ al_g[b]
        self.al_g = al_g
        self.pelvis_scale = c_p["pelvis"][2] / max(self.s_ref["pelvis"][1][2], 1e-6)
        top = sorted(swing.items(), key=lambda r: -r[1])[:12]
        _report["own_setup"] = {"driven": len(self.driven), "rebuilt": len(self.order) - len(self.driven),
                                "pelvis_scale": self.pelvis_scale, "swing_deg": swing}
        say(f"own retarget: {len(self.driven)} driven, {len(self.order) - len(self.driven)} rebuilt (parent x reference "
            f"local), pelvis height scale {self.pelvis_scale:.3f}; aim swings (deg) " + ", ".join(f"{b} {a:.1f}" for b, a in top))

    def src_bones(self):
        return sorted(set(self.driven) | {h for limb in LIMBS for h in limb[2:4]})

    def fk(self, drv, root_p, pelvis_p, over=None):
        over = over or {}
        g, p = {}, {}
        for b, par in self.order:
            if b in over:
                g[b] = over[b]
            elif b in drv:
                g[b] = drv[b]
            else:
                g[b] = (g[par] if par else np.eye(3)) @ self.l_rot[b]
            if par is None:
                p[b] = root_p
            elif b == "pelvis":
                p[b] = pelvis_p
            else:
                p[b] = p[par] + np.einsum("fij,j->fi", g[par], self.t_ref[b])
        return g, p

    def run(self, s_rot, s_pos, fps, ik=True):
        n = len(next(iter(s_pos.values())))
        drv = {b: s_rot[b] @ self.s_ref[b][0].T @ self.al_g[b] for b in self.driven}
        sp = s_pos["pelvis"]
        pelvis_p = np.c_[sp[:, 0], sp[:, 1], sp[:, 2] * self.pelvis_scale]
        g, p = self.fk(drv, s_pos["root"], pelvis_p)
        if not ik:
            return g, p
        over = {}
        for a_b, m_b, e_b, c_b, thresh in LIMBS:
            if c_b not in s_pos or not all(x in p for x in (a_b, m_b, e_b, c_b)):
                warn(f"own retarget: limb {a_b}..{c_b} missing a bone, no IK")
                continue
            v = np.r_[np.inf, np.linalg.norm(np.diff(s_pos[c_b], axis=0), axis=1) * fps]
            idx = np.flatnonzero(v < thresh)
            if not len(idx):
                continue
            dist = np.min(np.abs(np.arange(n)[:, None] - idx[None, :]), axis=1)
            w = np.clip(1.0 - dist / RAMP, 0.0, 1.0)
            a, b, c = p[a_b], p[m_b], p[e_b]
            goal = c + w[:, None] * (s_pos[c_b] - p[c_b])           # ball / hand onto the source's
            l1, l2 = np.linalg.norm(b - a, axis=1), np.linalg.norm(c - b, axis=1)
            vg = goal - a
            d = np.clip(np.linalg.norm(vg, axis=1), np.abs(l1 - l2) + 1e-3, (l1 + l2) * 0.9999)
            nrm = vg / np.maximum(np.linalg.norm(vg, axis=1, keepdims=True), 1e-9)
            pole = (b - a) - np.sum((b - a) * nrm, axis=1, keepdims=True) * nrm
            pole /= np.maximum(np.linalg.norm(pole, axis=1, keepdims=True), 1e-9)
            cos_a = np.clip((l1 ** 2 + d ** 2 - l2 ** 2) / (2 * l1 * d), -1, 1)
            b2 = a + l1[:, None] * (cos_a[:, None] * nrm + np.sqrt(1 - cos_a ** 2)[:, None] * pole)
            c2 = a + d[:, None] * nrm
            r1 = rot_between(b - a, b2 - a)
            r2 = rot_between(np.einsum("fij,fj->fi", r1, c - b), c2 - b2)
            on = (w > 0)[:, None, None]
            over[a_b] = np.where(on, r1 @ g[a_b], g[a_b])
            over[m_b] = np.where(on, r2 @ r1 @ g[m_b], g[m_b])
        return self.fk(drv, s_pos["root"], pelvis_p, over)

    def rows(self, p):
        return np.stack([p[b] for b in BONES], axis=1)

    def write(self, seq, g, p):
        """Overwrite every bone track of `seq` (a clip on the character's skeleton) with our pose, mesh units."""
        ctrl = seq.get_editor_property("controller")
        ctrl.open_bracket(unreal.Text("B5 own retarget"), False)
        n, failed = len(next(iter(p.values()))), []
        for b, par in self.order:
            if par is None:
                loc_r, loc_t = g[b], p[b]
            else:
                loc_r = np.transpose(g[par], (0, 2, 1)) @ g[b]
                loc_t = np.einsum("fji,fj->fi", g[par], p[b] - p[par])
            pk = [unreal.Vector(*(loc_t[f] * self.units)) for f in range(n)]
            rk = [unreal.Quat(*mat_q(loc_r[f])) for f in range(n)]
            sk = [unreal.Vector(1.0, 1.0, 1.0)] * n
            if not ctrl.set_bone_track_keys(unreal.Name(b), pk, rk, sk, False):
                ctrl.add_bone_curve(unreal.Name(b), False)
                if not ctrl.set_bone_track_keys(unreal.Name(b), pk, rk, sk, False):
                    failed.append(b)
        ctrl.close_bracket(False)
        if failed:
            warn(f"own clip: could not key {len(failed)} bones: {failed[:8]}")


def main(argv):
    args = dict(a.split("=", 1) for a in argv if "=" in a)
    keep = "keep" in argv
    prim = args.get("prim", "/world/sc04/chr/Rudra")
    uefn, manny = load(UEFN_MESH), load(MANNY_MESH)
    stock = load(RTG_STOCK)
    if not (uefn and manny and stock):
        raise RuntimeError("cannot load the UEFN mesh, SKM_Manny or the stock retargeter")
    skel_root, skel_path, crate = locate(prim, args.get("crate"))
    char_mesh, char_bones = character_mesh([p for p in (skel_root, skel_path) if p])
    say(f"character {prim}: SkelRoot {skel_root}, mesh {char_mesh.get_path_name()} ({len(char_bones)} bones)")
    say(f"crate {crate}")
    usd = usd_rest_and_bind(crate)
    rp = ref_pose(char_mesh)
    char_ref_local = {n: uq_mat(unreal.AnimPoseExtensions.get_bone_pose(rp, unreal.Name(n), unreal.AnimPoseSpaces.LOCAL).rotation)
                      for n in char_bones}
    sctrl = unreal.IKRetargeterController.get_controller(stock)
    pose_name, offs, root = stock_target_pose(sctrl)
    _report.update({"prim": prim, "mesh": char_mesh.get_path_name(), "crate": crate,
                    "stock_target_pose": {"name": pose_name, "bone_offsets": len(offs), "root_offset": [root.x, root.y, root.z]},
                    "stock_ops": dump_ops(stock)})
    say(f"stock target pose '{pose_name}': {len(offs)} bone offsets, root {root}")

    # The character's generated mesh is built in USD units x100 (the SkelRoot's scale 0.01 lands on the component),
    # so every op that works in absolute cm / world positions is suspect: compare stock with those ops switched off.
    # Run 3 (2026-12-14) proved the IK ops break on the 100x mesh: fk_only legs 5 deg, feet <= 11.5 cm, but arms
    # ~27 deg off = a retarget-pose mismatch. With the IK ops off, compare ways of fixing the target pose.
    # Run 5: fk_rest_l (delta @ ref) was worse everywhere, as UE's own GenerateRetargetPose says (ref * delta), so it
    # is dropped. bind and rest child translations match exactly (offline, 2026-12-14), so fk_rest IS the USD rest
    # pose. Missing control: Manny itself with the IK ops off. If manny_fk arms ~= fk_rest arms (~24 deg), the arm
    # residual is the FK-only stack, not the character, and the IK ops (needing a life-size skeleton) close it.
    # Run 6 (2026-12-14): manny_fk arms 1.4-2.0 deg median, so FK alone is fine on Manny; fk_rest (target pose = USD
    # rest) still 24 deg. Suspect: the USD rest (the kit Manny's rest rotations) is NOT SK_Mannequin's reference pose,
    # so the stock target pose's offsets (made for SK_Mannequin) do not fit it. Measure per joint, in UE frames.
    rest_vs_skm(manny, char_ref_local, usd)
    # Run 7 (2026-12-14): One to One left Rudra's arms at 23.5-24.2 deg (Manny 1.0-1.3), so proportions are not it.
    # The arm error is near-CONSTANT across five clips (median 22-24, worst 28) = a static retarget-pose mismatch.
    # rest_vs_skm: the USD rest equals SK_Mannequin's ref in POSITION but its bone frames differ (upperarm 64 deg),
    # so fk_rest applied the stock offsets (authored in SK_Mannequin frames) about the wrong axes. Run 8 tests that.
    log_stock_offsets(offs)
    order = usd_joint_order(crate)
    # Run 8 (2026-12-14): world-space stock pose fixed the arms (glob_1to1 4-7 deg median, 8.1 worst; Manny 1.4-2.0 /
    # 7.6) but legs sit at a CONSTANT ~7 deg (Manny 1.8). x_* joints are left behind by UE's retargeter itself
    # (GetCachedEndOfBranchIndex assumes depth-first joint order; ours appends the x_* at 161+) - the bake rebuilds
    # them, the batch op cannot, so ignore them here. Run 9: legs A/B (stock leg offsets dropped), the real bar
    # (stock retargeter, IK on, Manny), and the first IK-on character variant with the source scaled to its units.
    rp_c = ref_positions(char_mesh)
    char_units = 10.0 ** round(np.log10(rp_c["pelvis"][2] / ref_positions(uefn)["pelvis"][2]))
    mk = lambda nm, **kw: make_rest_global_variant(manny, char_ref_local, usd, order, offs, root, name=nm, **kw)  # noqa: E731
    make_rest_variant(char_ref_local, usd, offs, root)        # measures the USD -> UE frame map the variants need
    # Run 9 (2026-12-14): glob_noleg = glob_1to1 (legs 7.1 deg either way: not the stock leg offsets); glob_ik (IK at
    # x100 via Scale Source) broke (arms 34-41 deg, jitter). Run 10: drop UE's retargeter for the character; our own
    # FK + two-bone IK + rebuild (OwnRetarget), measured against the same bars, written to one clip for a look.
    variants = {"manny": (manny, stock),
                "manny_fk": (manny, make_ops_off_variant("RTG_B5_manny_fk", IK_OPS)),
                "glob_1to1": (char_mesh, set_fk_one_to_one(mk("RTG_B5_glob_1to1"), "RTG_B5_glob_1to1"))}
    own = OwnRetarget(uefn, char_mesh, char_bones, order, char_units)

    diag = {"ref": {"uefn": ref_positions(uefn), "manny": ref_positions(manny), "character": ref_positions(char_mesh)}}
    ratio = diag["ref"]["character"]["pelvis"][2] / diag["ref"]["uefn"]["pelvis"][2]
    char_units = 10.0 ** round(np.log10(ratio)) if ratio > 0 else 1.0
    _report["character_units"] = char_units
    say(f"character mesh units: pelvis height ratio {ratio:.2f} -> positions divided by {char_units:g} before comparing")
    for who, pos in diag["ref"].items():
        say(f"REF {who:9s} " + "  ".join(f"{b} {v}" for b, v in pos.items()))
    _report["diag"] = diag
    results = {}
    for clip in CLIPS:
        path = f"{TRAV}/{clip}"
        seq = load(path)
        if seq is None:
            warn(f"missing clip {path}")
            continue
        keys = unreal.AnimationLibrary.get_num_keys(seq)
        length = unreal.AnimationLibrary.get_sequence_length(seq)
        fps = (keys - 1) / length if length > 0 and keys > 1 else 30.0
        src = sample(seq, uefn)
        name = clip.rsplit("/", 1)[-1]
        if clip == CLIPS[0]:
            say(f"POS source    keys {keys} len {length:.3f}  " + "  ".join(
                f"{f}: " + " ".join(f"{b}{v}" for b, v in bones.items()) for f, bones in raw_positions(src).items()))
        results[name] = {}
        for label, (mesh, rtg) in variants.items():
            try:
                out = retarget(path, uefn, mesh, rtg, label)
                rows = sample(out, mesh)
                results[name][label] = measure(src, rows, fps, 1.0 if mesh is manny else char_units)
                if clip == CLIPS[0]:
                    okeys = unreal.AnimationLibrary.get_num_keys(out)
                    olen = unreal.AnimationLibrary.get_sequence_length(out)
                    sk = out.get_editor_property("skeleton")
                    d = {"keys": okeys, "length": olen, "skeleton": sk.get_path_name() if sk else None,
                         "pos": raw_positions(rows)}
                    diag.setdefault("clip0", {"source": {"keys": keys, "length": length, "pos": raw_positions(src)}})[label] = d
                    say(f"POS {label:9s} keys {okeys} len {olen:.3f} skel {d['skeleton']}  " +
                        "  ".join(f"{f}: " + " ".join(f"{b}{v}" for b, v in bones.items()) for f, bones in d["pos"].items()))
            except Exception as exc:  # noqa: BLE001
                results[name][label] = {"error": str(exc)}
                warn(f"{name} {label}: {exc}")
        try:
            s_rot, s_pos = sample_full(seq, uefn, own.src_bones())
            _, p_fk = own.run(s_rot, s_pos, fps, ik=False)
            results[name]["own_fk"] = measure(src, own.rows(p_fk), fps, 1.0)
            g, p = own.run(s_rot, s_pos, fps, ik=True)
            rows = own.rows(p)
            results[name]["own"] = measure(src, rows, fps, 1.0)
            # write it into a copy of the glob_1to1 clip (same skeleton, frame rate, length), read it back
            base = f"{SCRATCH}/glob_1to1/{name}"
            dst = f"{SCRATCH}/own/{name}"
            if unreal.EditorAssetLibrary.does_asset_exist(dst):
                unreal.EditorAssetLibrary.delete_asset(dst)
            clip = unreal.EditorAssetLibrary.duplicate_asset(base, dst)
            if clip is None:
                raise RuntimeError(f"could not copy {base}")
            own.write(clip, g, p)
            back = sample(clip, char_mesh) / char_units
            nn = min(len(back), len(rows))
            err = float(np.max(np.linalg.norm(back[:nn] - rows[:nn], axis=2)))
            results[name]["own_clip"] = measure(src, back, fps, 1.0)
            results[name]["own_clip"]["readback_max_cm"] = err
            say(f"{name}: own clip written to {dst}; read back vs computed max {err:.3f} cm ({len(back)} vs {len(rows)} keys)")
        except Exception:  # noqa: BLE001
            results[name]["own"] = {"error": traceback.format_exc()}
            warn(f"{name} own: {traceback.format_exc()}")
        for label, m in results[name].items():
            if "error" in m:
                continue
            say(f"{name:52s} {label:9s} hand {m['hand_cm']['median'] or 0:6.2f}/{m['hand_cm']['max'] or 0:6.2f} cm  "
                f"foot {m['foot_cm']['median'] or 0:6.2f}/{m['foot_cm']['max'] or 0:6.2f} cm  "
                f"arm {m['arm_deg']['median']:5.1f}/{m['arm_deg']['max']:5.1f} deg  leg {m['leg_deg']['median']:5.1f}/{m['leg_deg']['max']:5.1f} deg")
            say(f"{'':52s} {label:9s} legs " + "  ".join(f"{k} {v[0]:4.1f}+-{v[1]:3.1f}" for k, v in m["leg_deg_seg"].items()))
            u = m.get("noalign")
            if u:
                say(f"{'':52s} {label:9s} NOALIGN hand {u['hand_cm']['median'] or 0:6.2f}/{u['hand_cm']['max'] or 0:6.2f} cm  "
                    f"foot {u['foot_cm']['median'] or 0:6.2f}/{u['foot_cm']['max'] or 0:6.2f} cm  "
                    f"arm {u['arm_deg']['median']:5.1f}/{u['arm_deg']['max']:5.1f} deg  leg {u['leg_deg']['median']:5.1f}/{u['leg_deg']['max']:5.1f} deg  "
                    f"(fitted frame was {m['frame_rot_deg']:.2f} deg)")
    _report["results"] = results
    summary = {}
    for label in list(variants) + ["own_fk", "own", "own_clip"]:
        rows = [r[label] for r in results.values() if label in r and "error" not in r[label]]
        if rows:
            summary[label] = {k: max((r[k]["max"] or 0.0) for r in rows) for k in ("hand_cm", "foot_cm", "arm_deg", "leg_deg")}
            say(f"SUMMARY {label:9s} worst: hand {summary[label]['hand_cm']:.2f} cm, foot {summary[label]['foot_cm']:.2f} cm, "
                f"arm {summary[label]['arm_deg']:.1f} deg, leg {summary[label]['leg_deg']:.1f} deg")
            nrows = [r["noalign"] for r in rows if "noalign" in r]
            if nrows:
                nw = {k: max((r[k]["max"] or 0.0) for r in nrows) for k in ("hand_cm", "foot_cm", "arm_deg", "leg_deg")}
                nm = {k: float(np.median([r[k]["median"] or 0.0 for r in nrows])) for k in ("hand_cm", "foot_cm")}
                summary[label]["noalign"] = nw
                say(f"SUMMARY {label:9s} NOALIGN worst: hand {nw['hand_cm']:.2f} cm, foot {nw['foot_cm']:.2f} cm, "
                    f"arm {nw['arm_deg']:.1f} deg, leg {nw['leg_deg']:.1f} deg; median-of-clips hand {nm['hand_cm']:.2f} cm, foot {nm['foot_cm']:.2f} cm")
    _report["summary"] = summary
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", encoding="utf-8") as fh:
        json.dump(_report, fh, indent=1, default=str)
    say(f"report -> {OUT}")
    if not keep:
        unreal.EditorAssetLibrary.delete_directory(SCRATCH)
        say(f"scratch {SCRATCH} deleted (never saved)")
    else:
        keep_for_look(variants, char_mesh, args.get("look", "own"))


try:
    main(sys.argv[1:])
except Exception:  # noqa: BLE001
    unreal.log_error(f"{TAG} FAILED\n{traceback.format_exc()}")
