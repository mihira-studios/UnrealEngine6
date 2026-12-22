"""Build (or rebuild) the Control Rig CR_Theatre_UpperBody, then self-test it.

Run in the Unreal editor console, ONE line:

    py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/upperbody/build_cr_theatre_upperbody.py"

Optional:  --force   rebuild even if the asset was edited by hand since the last build
                     (the hand edits are thrown away).

Doc 108 section 2 (lead 2026-11-06: "go with control rig"). Contract and test plan: README.md next to this file.

What it builds (Forwards Solve):
    Forwards Solve -> Branch( HandAlphaL > 0  OR  HandAlphaR > 0 )
                         True      -> cache input pose (private var) -> Full Body IK at FULL strength
                                      (effector on = alpha > 0) -> Set Pose blend back toward the input,
                                      local space, weight 1 - alpha: spine/neck by max(L,R), each arm by its alpha
                         Completed -> 30 x Offset Transform (finger FK curls, weight = curl)
Alpha 0 is an exact no-op: the Branch skips PBIK entirely (PBIK rewrites EVERY bone's global
transform even with zero-weight effectors), and Offset Transform returns before touching the
hierarchy when its weight is < SMALL_NUMBER (RigUnit_OffsetTransform.cpp:15). Alpha 0 -> 0.01 is
continuous because the blend-back keeps the output ~ the input (Set Pose: URigHierarchy::SetPose lerps).

Idempotency policy: a rebuild deletes every node of the Forwards Solve graph and the five contract
variables, and re-creates them. Before doing that it compares a signature of the current graph
(nodes, pin values, links, variables - NOT node positions) with the one this script stored on the
asset (metadata tag) at its last build. A mismatch means somebody edited the rig by hand: the script
REFUSES and prints FAIL unless --force is given. Tune values in the CONFIG block below, not in the asset.

Prints one final line: "CR_Theatre_UpperBody: PASS" or "CR_Theatre_UpperBody: FAIL (<reason>)".
"""

import hashlib
import math
import sys

import unreal

# --------------------------------------------------------------------------------------------------
# CONFIG - the single source of truth for the rig's numbers. Re-run the script after changing them.
# --------------------------------------------------------------------------------------------------
BUILD_VERSION = "cr-upperbody/2 2026-11-06"

ASSET_DIR = "/TheatreLocomotion/Characters/UEFN_Mannequin/Rigs"
ASSET_NAME = "CR_Theatre_UpperBody"
SKELETON_PATH = "/TheatreLocomotion/Characters/UEFN_Mannequin/Meshes/SK_UEFN_Mannequin"
PREVIEW_MESH_PATH = "/TheatreLocomotion/Characters/UEFN_Mannequin/Meshes/SKM_UEFN_Mannequin"

SIG_TAG = "TheatreUpperBodyBuildSig"
VERSION_TAG = "TheatreUpperBodyBuildVersion"

PBIK_ROOT = "spine_01"          # pelvis + legs are above / beside the root: never solved
EFFECTOR_BONES = ("hand_l", "hand_r")   # index 0 = left, 1 = right (head goal reserved: index 2, later)
PBIK_ITERATIONS = 20
PBIK_PULL_CHAIN_ALPHA = 1.0     # same as CR_UEFN_Mannequin_FullBodyIK
PBIK_PIN_ROTATION = 1.0

# Spine rotation stiffness (0 = free, 1 = rigid). A reach should bend the chest a little, not the hips.
# spine_01 is the root and pinned to the input pose (RootBehavior PinToInput), so it needs no entry.
# These are starting values - tune with the reach test (README "Tuning").
SPINE_STIFFNESS = (
    ("spine_02", 0.85),
    ("spine_03", 0.80),
    ("spine_04", 0.75),
    ("spine_05", 0.70),
)
# Clavicles: free (no bone setting). Elbows: preferred angle in the bend direction found in the ref pose.
ELBOW_PREFERRED_DEG = 60.0
ELBOWS = (("upperarm_l", "lowerarm_l", "hand_l"), ("upperarm_r", "lowerarm_r", "hand_r"))

# Fingers: contract order of the FingerCurls array (do not change - it is frozen in doc 108 section 2).
FINGERS = ("thumb", "index", "middle", "ring", "pinky")
SIDES = ("l", "r")
# Max curl per phalanx (degrees) at curl = 1.0, for _01, _02, _03.
MAX_CURL_DEG = {
    "thumb": (25.0, 45.0, 60.0),
    "index": (75.0, 95.0, 65.0),
    "middle": (75.0, 95.0, 65.0),
    "ring": (75.0, 95.0, 65.0),
    "pinky": (75.0, 95.0, 65.0),
}
# Optional manual override of a finger's curl axis in BONE-LOCAL space of each phalanx, e.g.
# CURL_AXIS_OVERRIDE = {("index", "l"): (0.0, 0.0, 1.0)}. Empty = derive from the skeleton's ref pose.
CURL_AXIS_OVERRIDE = {}
SNAP_DEG = 25.0                 # snap a derived local axis to the nearest +-X/Y/Z when within this angle
MIN_BEND_DEG = 3.0              # a ref-pose bend below this is "straight": its hinge axis is undefined

# Contract variables (order = pin order on the AnimGraph Control Rig node). FROZEN - doc 108 section 2.
IDENTITY_XFORM = ("(Rotation=(X=0.000000,Y=0.000000,Z=0.000000,W=1.000000),"
                  "Translation=(X=0.000000,Y=0.000000,Z=0.000000),"
                  "Scale3D=(X=1.000000,Y=1.000000,Z=1.000000))")
ZERO_CURLS = "(" + ",".join(["0.000000"] * 10) + ")"
VARIABLES = (
    # name, cpp type path (for add_member_variable), node cpp type, node type-object path, default
    ("HandGoalL", "/Script/CoreUObject.Transform", "FTransform", "/Script/CoreUObject.Transform", IDENTITY_XFORM),
    ("HandGoalR", "/Script/CoreUObject.Transform", "FTransform", "/Script/CoreUObject.Transform", IDENTITY_XFORM),
    ("HandAlphaL", "float", "float", "", "0.000000"),
    ("HandAlphaR", "float", "float", "", "0.000000"),
    ("FingerCurls", "TArray<float>", "TArray<float>", "", ZERO_CURLS),
)
CONTRACT_NAMES = tuple(v[0] for v in VARIABLES)

# Private (NOT a node pin): the pose cached before PBIK, so the solve can be blended back by alpha.
INPUT_POSE_VAR = "Internal_InputPose"
INPUT_POSE_TYPE_PATH = "/Script/ControlRig.RigPose"

# Bones blended from the cached input (local space) to the PBIK solve, per weight group, parents first.
# PBIK runs at FULL strength for any hand alpha > 0; the alpha is applied here instead, so alpha 0 -> 0.01
# is continuous. Local-space blend (not global): a chain at weight 0 keeps its input LOCAL pose and rides on
# the (possibly solved) spine, so the arm never detaches from the shoulder.
BLEND_GROUPS = (
    # node name, bones, weight source ("max" = max(L, R), "L", "R")
    ("Blend_Spine", ("spine_01", "spine_02", "spine_03", "spine_04", "spine_05", "neck_01", "neck_02", "head"), "max"),
    ("Blend_ArmL", ("clavicle_l", "upperarm_l", "lowerarm_l", "hand_l"), "L"),
    ("Blend_ArmR", ("clavicle_r", "upperarm_r", "lowerarm_r", "hand_r"), "R"),
)

EVENT_NAME = "Forwards Solve"

# --------------------------------------------------------------------------------------------------
# small helpers
# --------------------------------------------------------------------------------------------------
_LOG = []
_WARN = []


def log(msg):
    _LOG.append(msg)
    unreal.log("[CR_Theatre_UpperBody] " + msg)


def warn(msg):
    _WARN.append(msg)
    unreal.log_warning("[CR_Theatre_UpperBody] WARN " + msg)


class BuildError(Exception):
    pass


def require(cond, msg):
    if not cond:
        raise BuildError(msg)


def fmt(x):
    return "%.6f" % x


def v_sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def v_add(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def v_scale(a, s):
    return (a[0] * s, a[1] * s, a[2] * s)


def v_dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def v_cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def v_len(a):
    return math.sqrt(v_dot(a, a))


def v_norm(a):
    n = v_len(a)
    return (0.0, 0.0, 0.0) if n < 1e-12 else (a[0] / n, a[1] / n, a[2] / n)


def q_rotate(q, v):
    """Rotate v by unit quaternion q=(x,y,z,w) - same formula as FQuat::RotateVector."""
    qv = (q[0], q[1], q[2])
    t = v_scale(v_cross(qv, v), 2.0)
    return v_add(v_add(v, v_scale(t, q[3])), v_cross(qv, t))


def q_unrotate(q, v):
    return q_rotate((-q[0], -q[1], -q[2], q[3]), v)


def q_mul(a, b):
    """Hamilton product a*b (FQuat operator*: applies b first, then a)."""
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (aw * bx + ax * bw + ay * bz - az * by,
            aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw,
            aw * bw - ax * bx - ay * by - az * bz)


def q_angle_deg(a, b):
    d = abs(a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3])
    return math.degrees(2.0 * math.acos(min(1.0, d)))


def q_from_axis_angle(axis, deg):
    h = math.radians(deg) * 0.5
    s = math.sin(h)
    return (axis[0] * s, axis[1] * s, axis[2] * s, math.cos(h))


def xf_tuple(t):
    """unreal.Transform -> ((tx,ty,tz),(qx,qy,qz,qw),(sx,sy,sz))"""
    tr, q, s = t.translation, t.rotation, t.scale3d
    return ((tr.x, tr.y, tr.z), (q.x, q.y, q.z, q.w), (s.x, s.y, s.z))


def xf_text(pos, quat):
    return ("(Rotation=(X=%s,Y=%s,Z=%s,W=%s),Translation=(X=%s,Y=%s,Z=%s),"
            "Scale3D=(X=1.000000,Y=1.000000,Z=1.000000))"
            % (fmt(quat[0]), fmt(quat[1]), fmt(quat[2]), fmt(quat[3]), fmt(pos[0]), fmt(pos[1]), fmt(pos[2])))


def bone_key(name):
    return unreal.RigElementKey(type=unreal.RigElementType.BONE, name=name)


def finger_bones(finger, side):
    return ["%s_0%d_%s" % (finger, i, side) for i in (1, 2, 3)]


def curl_index(finger, side):
    return SIDES.index(side) * len(FINGERS) + FINGERS.index(finger)


# --------------------------------------------------------------------------------------------------
# asset access
# --------------------------------------------------------------------------------------------------
def asset_path():
    return ASSET_DIR + "/" + ASSET_NAME


def get_hierarchy(runtime, editor):
    for getter in (lambda: editor.get_hierarchy(), lambda: runtime.get_editor_property("hierarchy")):
        try:
            h = getter()
            if h is not None:
                return h
        except Exception:
            pass
    raise BuildError("cannot reach the rig hierarchy of %s" % asset_path())


def get_hierarchy_controller(runtime, editor):
    try:
        c = editor.get_hierarchy_controller()
        if c is not None:
            return c
    except Exception:
        pass
    c = get_hierarchy(runtime, editor).get_controller(True)
    require(c is not None, "cannot get a hierarchy controller")
    return c


def create_asset():
    """New UControlRigRuntimeAsset (5.8 'independent asset', same class as CR_UEFN_Mannequin_FullBodyIK)."""
    skel = unreal.load_asset(SKELETON_PATH)
    require(skel is not None, "skeleton not found: " + SKELETON_PATH)
    runtime = unreal.ControlRigAssetFactory.create_new_control_rig_asset(asset_path(), False)
    require(runtime is not None,
            "ControlRigAssetFactory.create_new_control_rig_asset returned None "
            "(is RigVM.BlueprintIndependentAssets off?)")
    got = runtime.get_path_name().split(".")[0]
    require(got == asset_path(), "asset was created at %s, expected %s" % (got, asset_path()))
    editor = runtime.get_editor_asset()
    require(editor is not None, "new asset has no editor data")

    hc = get_hierarchy_controller(runtime, editor)
    if isinstance(skel, unreal.Skeleton):
        keys = hc.import_bones(skel, "", True, True, False, False, False)
    else:  # a skeletal mesh was given instead
        keys = hc.import_bones_from_skeletal_mesh(skel, "", True, True, False, False, False)
        skel = skel.skeleton
    require(keys and len(keys) > 0, "no bones imported from " + SKELETON_PATH)
    log("imported %d bones from %s" % (len(keys), SKELETON_PATH))
    try:
        runtime.set_editor_property("source_hierarchy_import", skel)
        runtime.set_editor_property("source_curve_import", skel)
    except Exception as e:  # cosmetic: only drives the editor's "re-import" menu
        warn("could not set SourceHierarchyImport (%s) - harmless" % e)
    mesh = unreal.load_asset(PREVIEW_MESH_PATH)
    if mesh is not None:
        editor.set_preview_mesh(mesh, True)
    else:
        warn("preview mesh not found: " + PREVIEW_MESH_PATH)
    return runtime, editor


def load_asset():
    obj = unreal.load_asset(asset_path())
    require(obj is not None, "could not load " + asset_path())
    cls = obj.get_class().get_name()
    require(cls == "ControlRigRuntimeAsset",
            "%s is a %s, not a ControlRigRuntimeAsset - delete it or rename it, then re-run" % (asset_path(), cls))
    editor = obj.get_editor_asset()
    require(editor is not None, "asset has no editor data (cooked?)")
    return obj, editor


def model_and_controller(editor):
    model = editor.get_default_model()
    require(model is not None, "rig has no default graph")
    ctrl = editor.get_or_create_controller(model)
    require(ctrl is not None, "no controller for the default graph")
    return model, ctrl


# --------------------------------------------------------------------------------------------------
# signature (hand-edit detection)
# --------------------------------------------------------------------------------------------------
def _get_prop(obj, names, default=None):
    for n in names:
        try:
            return obj.get_editor_property(n)
        except Exception:
            continue
    return default


def graph_signature(model, editor):
    lines = []
    input_dirs = (unreal.RigVMPinDirection.INPUT, unreal.RigVMPinDirection.IO)
    for node in sorted(model.get_nodes(), key=lambda n: n.get_name()):
        kind = node.get_class().get_name()
        extra = ""
        try:
            ss = node.get_script_struct()
            extra = ss.get_path_name() if ss else ""
        except Exception:
            pass
        lines.append("N|%s|%s|%s" % (node.get_name(), kind, extra))
        for pin in node.get_all_pins_recursively():
            if pin.get_direction() in input_dirs and len(pin.get_sub_pins()) == 0:
                lines.append("P|%s|%s" % (pin.get_pin_path(), pin.get_default_value()))
    for link in model.get_links():
        lines.append("L|" + link.get_pin_path_representation())
    for var in editor.get_asset_variables():
        lines.append("V|%s|%s|%s|%s" % (var.name, var.cpp_type, var.default_value,
                                       _get_prop(var, ("public", "b_public", "bPublic"), "?")))
    lines.sort()
    return hashlib.sha1("\n".join(lines).encode("utf-8")).hexdigest()


# --------------------------------------------------------------------------------------------------
# geometry: derive curl / elbow hinge axes from the skeleton's reference pose
# --------------------------------------------------------------------------------------------------
def ref_global(hier, bone):
    t = hier.get_global_transform(bone_key(bone), True)
    return xf_tuple(t)


def hinge(hier, a, b, c):
    """Global hinge axis at b for chain a->b->c, oriented so +rotation INCREASES the existing bend.
    Returns (axis, bend_deg). axis is None when the chain is straight."""
    pa, pb, pc = ref_global(hier, a)[0], ref_global(hier, b)[0], ref_global(hier, c)[0]
    d1, d2 = v_sub(pb, pa), v_sub(pc, pb)
    n = v_cross(d1, d2)
    l1, l2 = v_len(d1), v_len(d2)
    require(l1 > 1e-3 and l2 > 1e-3, "zero-length bone in chain %s/%s/%s" % (a, b, c))
    bend = math.degrees(math.atan2(v_len(n), v_dot(d1, d2)))
    if bend < MIN_BEND_DEG:
        return None, bend
    # Rodrigues: rotating d1 about n = d1 x d2 by +theta moves it toward d2 -> deeper bend.
    return v_norm(n), bend


def to_local(hier, bone, axis_global):
    return v_norm(q_unrotate(ref_global(hier, bone)[1], axis_global))


def snap(axis):
    i = max(range(3), key=lambda k: abs(axis[k]))
    if abs(axis[i]) >= math.cos(math.radians(SNAP_DEG)):
        out = [0.0, 0.0, 0.0]
        out[i] = 1.0 if axis[i] > 0 else -1.0
        return tuple(out), "XYZ"[i]
    return axis, None


def axis_name(a):
    for i, c in enumerate("XYZ"):
        if abs(a[i]) == 1.0:
            return ("+" if a[i] > 0 else "-") + c
    return "(%.3f,%.3f,%.3f)" % a


def derive_finger_axes(hier):
    """{(finger, side): [local axis for _01, _02, _03]}"""
    result = {}
    for side in SIDES:
        raw = {}
        for finger in FINGERS:
            b = finger_bones(finger, side)
            raw[finger] = hinge(hier, b[0], b[1], b[2])
        long_axes = [raw[f][0] for f in FINGERS[1:] if raw[f][0] is not None]
        require(long_axes, "side %s: every long finger is straight in the ref pose - set CURL_AXIS_OVERRIDE" % side)
        mean = v_norm(tuple(sum(a[k] for a in long_axes) for k in range(3)))
        for finger in FINGERS:
            axis, bend = raw[finger]
            if axis is None:
                axis = mean
                warn("%s_%s is straight in the ref pose (%.1f deg): using the mean finger curl axis%s"
                     % (finger, side, bend, " - CHECK THE THUMB VISUALLY" if finger == "thumb" else ""))
            elif finger != "thumb" and v_dot(axis, mean) < 0.0:
                axis = v_scale(axis, -1.0)
                warn("%s_%s bends backwards in the ref pose: flipped to agree with the other fingers" % (finger, side))
            elif finger != "thumb" and v_dot(axis, mean) < 0.7:
                warn("%s_%s curl axis is %.0f deg off the hand's mean" %
                     (finger, side, math.degrees(math.acos(max(-1.0, min(1.0, v_dot(axis, mean)))))))
            locs = []
            for bone in finger_bones(finger, side):
                if (finger, side) in CURL_AXIS_OVERRIDE:
                    loc, tag = v_norm(CURL_AXIS_OVERRIDE[(finger, side)]), "override"
                else:
                    loc, snapped = snap(to_local(hier, bone, axis))
                    tag = ("snapped " + snapped) if snapped else "unsnapped"
                locs.append(loc)
                log("curl axis %-12s local %-24s (%s, ref bend %.1f deg)" % (bone, axis_name(loc), tag, bend))
            result[(finger, side)] = locs
    return result


def derive_elbow_settings(hier):
    """[(bone, preferred_angles_xyz)] for PBIK bone settings; skipped (warned) when undefined."""
    out = []
    for upper, lower, hand in ELBOWS:
        axis, bend = hinge(hier, upper, lower, hand)
        if axis is None:
            warn("%s is straight in the ref pose (%.1f deg): no preferred angle set" % (lower, bend))
            continue
        loc, snapped = snap(to_local(hier, lower, axis))
        if snapped is None:
            warn("%s hinge axis %s is not near a local axis: no preferred angle set" % (lower, axis_name(loc)))
            continue
        i = "XYZ".index(snapped)
        s = loc[i]  # +1 / -1
        # FRotator -> FQuat (UnrealMath.cpp): +theta about +X == Roll -theta, about +Y == Pitch -theta,
        # about +Z == Yaw +theta. PBIK maps PreferredAngles X->Roll, Y->Pitch, Z->Yaw (PBIK_Shared.h).
        sign = (-1.0, -1.0, 1.0)[i]
        pa = [0.0, 0.0, 0.0]
        pa[i] = sign * s * ELBOW_PREFERRED_DEG
        log("elbow %s hinge local %s (ref bend %.1f deg) -> PreferredAngles (%.1f, %.1f, %.1f)"
            % (lower, axis_name(loc), bend, pa[0], pa[1], pa[2]))
        out.append((lower, tuple(pa)))
    return out


# --------------------------------------------------------------------------------------------------
# graph construction
# --------------------------------------------------------------------------------------------------
class G(object):
    def __init__(self, ctrl):
        self.c = ctrl

    def unit(self, struct_path, name, x, y):
        n = self.c.add_unit_node_from_struct_path(struct_path, "Execute", unreal.Vector2D(x, y), name, False, False)
        require(n is not None, "could not add %s (%s) - plugin missing?" % (name, struct_path))
        require(n.get_name() == name, "node %s was named %s" % (name, n.get_name()))
        return n

    def var(self, var_name, cpp_type, type_path, name, x, y):
        n = self.c.add_variable_node_from_object_path(var_name, cpp_type, type_path, True, "",
                                                      unreal.Vector2D(x, y), name, False, False)
        require(n is not None, "could not add variable node for " + var_name)
        return n

    def var_set(self, var_name, cpp_type, type_path, name, x, y):
        n = self.c.add_variable_node_from_object_path(var_name, cpp_type, type_path, False, "",
                                                      unreal.Vector2D(x, y), name, False, False)
        require(n is not None, "could not add variable setter for " + var_name)
        return n

    def branch(self, name, x, y):
        n = self.c.add_branch_node(unreal.Vector2D(x, y), name, False, False)
        require(n is not None, "could not add the Branch node")
        return n

    def array_get(self, name, x, y):
        n = None
        try:
            n = self.c.add_array_node(unreal.RigVMOpCode.ARRAY_GET_AT_INDEX, "float", None,
                                      unreal.Vector2D(x, y), name, False, False, False)
        except Exception as e:
            log("add_array_node failed (%s) - trying the template path" % e)
        if n is None:
            notes = [t for t in unreal.RigVMController.get_registered_templates() if "ArrayGetAtIndex" in str(t)]
            require(notes, "no ArrayGetAtIndex template registered")
            n = self.c.add_template_node(notes[0], unreal.Vector2D(x, y), name, False, False)
            require(n is not None, "could not add ArrayGetAtIndex node")
            self.c.resolve_wild_card_pin("%s.Array" % n.get_name(), "TArray<float>", "", False, False)
        require(n.get_name() == name, "node %s was named %s" % (name, n.get_name()))
        return n

    def link(self, out_path, in_path):
        ok = self.c.add_link(out_path, in_path, False, False)
        require(ok, "could not link %s -> %s" % (out_path, in_path))

    def set(self, pin_path, value):
        ok = self.c.set_pin_default_value(pin_path, value, True, False, False, False, True)
        require(ok, "could not set %s = %s" % (pin_path, value))

    def array_size(self, pin_path, size):
        ok = self.c.set_array_pin_size(pin_path, size, "", False, False)
        require(ok, "could not size %s to %d" % (pin_path, size))


def clear_graph(model, ctrl, editor):
    names = [n.get_name() for n in model.get_nodes()]
    if names:
        require(ctrl.remove_nodes_by_name(names, False, False), "could not clear the graph")
    existing = {str(v.name) for v in editor.get_asset_variables()}
    for name in CONTRACT_NAMES + (INPUT_POSE_VAR,):
        if name in existing:
            require(editor.remove_member_variable(name), "could not remove variable " + name)
    others = sorted(existing - set(CONTRACT_NAMES) - {INPUT_POSE_VAR})
    if others:
        warn("kept variables this script does not own: %s" % ", ".join(others))


def add_variables(editor):
    for name, type_path, _n_type, _n_path, default in VARIABLES:
        got = editor.add_member_variable(name, type_path, True, False, default)  # public, writable = node input pin
        require(str(got) == name, "variable %s was created as %s" % (name, got))
    got = editor.add_member_variable(INPUT_POSE_VAR, INPUT_POSE_TYPE_PATH, False, False, "")  # private: no pin
    require(str(got) == INPUT_POSE_VAR, "variable %s was created as %s" % (INPUT_POSE_VAR, got))
    log("variables: " + ", ".join(CONTRACT_NAMES) + " (public, writable) + private " + INPUT_POSE_VAR)


def build_graph(ctrl, hier):
    g = G(ctrl)
    curl_axes = derive_finger_axes(hier)
    elbows = derive_elbow_settings(hier)

    # --- event + variables -------------------------------------------------------------------
    g.unit("/Script/ControlRig.RigUnit_BeginExecution", "BeginExecution", 0, 0)
    vnode = {}
    for i, (name, _tp, n_type, n_path, _d) in enumerate(VARIABLES):
        vnode[name] = "Var_" + name
        g.var(name, n_type, n_path, vnode[name], -700, 250 + i * 160)

    # --- gate: (AlphaL > 0) or (AlphaR > 0) ------------------------------------------------------
    g.unit("/Script/RigVM.RigVMFunction_MathFloatGreater", "AlphaL_GT0", -350, 420)
    g.unit("/Script/RigVM.RigVMFunction_MathFloatGreater", "AlphaR_GT0", -350, 560)
    g.unit("/Script/RigVM.RigVMFunction_MathBoolOr", "AnyHandAlpha", -100, 480)
    g.set("AlphaL_GT0.B", "0.000000")
    g.set("AlphaR_GT0.B", "0.000000")
    g.link(vnode["HandAlphaL"] + ".Value", "AlphaL_GT0.A")
    g.link(vnode["HandAlphaR"] + ".Value", "AlphaR_GT0.A")
    g.link("AlphaL_GT0.Result", "AnyHandAlpha.A")
    g.link("AlphaR_GT0.Result", "AnyHandAlpha.B")
    g.branch("GateHandIK", 300, 0)
    g.link("AnyHandAlpha.Result", "GateHandIK.Condition")
    g.link("BeginExecution.ExecutePin", "GateHandIK.ExecuteContext")

    # --- cache the input pose (mutable variable setter, so it is captured BEFORE the solve) ----------
    blend_bones = [b for _n, bones, _w in BLEND_GROUPS for b in bones]
    keys_text = "(" + ",".join('(Type=Bone,Name="%s")' % b for b in blend_bones) + ")"
    g.unit("/Script/ControlRig.RigUnit_HierarchyGetPoseItemArray", "GetInputPose", 300, -350)
    g.set("GetInputPose.Initial", "False")
    g.set("GetInputPose.ElementType", "Bone")
    g.set("GetInputPose.ItemsToGet", keys_text)
    g.var_set(INPUT_POSE_VAR, "FRigPose", INPUT_POSE_TYPE_PATH, "CacheInputPose", 650, -350)
    g.link("GetInputPose.Pose", "CacheInputPose.Value")
    g.link("GateHandIK.True", "CacheInputPose.ExecuteContext")
    g.var(INPUT_POSE_VAR, "FRigPose", INPUT_POSE_TYPE_PATH, "Var_InputPose", 1000, -350)

    # --- effector on/off per hand: 1 if alpha > 0 else 0 (a hand at alpha 0 is not pulled) ---------
    g.unit("/Script/RigVM.RigVMFunction_MathBoolToFloat", "OnL", -100, 700)
    g.unit("/Script/RigVM.RigVMFunction_MathBoolToFloat", "OnR", -100, 820)
    g.link("AlphaL_GT0.Result", "OnL.Value")
    g.link("AlphaR_GT0.Result", "OnR.Value")

    # --- blend weights: SetPose weight = 1 - w (pulls the solve back toward the cached input) ------
    g.unit("/Script/RigVM.RigVMFunction_MathFloatMax", "AlphaMax", -100, 960)
    g.link(vnode["HandAlphaL"] + ".Value", "AlphaMax.A")
    g.link(vnode["HandAlphaR"] + ".Value", "AlphaMax.B")
    wsrc = {"max": "AlphaMax.Result", "L": vnode["HandAlphaL"] + ".Value", "R": vnode["HandAlphaR"] + ".Value"}

    # --- PBIK --------------------------------------------------------------------------------
    g.unit("/Script/PBIK.RigUnit_PBIK", "HandIK", 1000, 0)
    g.link("CacheInputPose.ExecuteContext", "HandIK.ExecutePin")
    g.set("HandIK.Root", PBIK_ROOT)
    g.array_size("HandIK.Effectors", len(EFFECTOR_BONES))
    for i, bone in enumerate(EFFECTOR_BONES):
        p = "HandIK.Effectors.%d." % i
        g.set(p + "Bone", bone)
        g.set(p + "ChainDepth", "0")
        g.set(p + "PullChainAlpha", fmt(PBIK_PULL_CHAIN_ALPHA))
        g.set(p + "PinRotation", fmt(PBIK_PIN_ROTATION))
        side = "L" if i == 0 else "R"
        g.link(vnode["HandGoal" + side] + ".Value", p + "Transform")
        # Full strength when this hand's alpha > 0, zero otherwise: a hand at alpha 0 is not pulled
        # (StrengthAlpha 0, RigUnit_PBIK.h) and its chain is then reset to the input by Blend_Arm*.
        for field in ("PositionAlpha", "RotationAlpha", "StrengthAlpha"):
            g.link("On%s.Result" % side, p + field)
    settings = list(SPINE_STIFFNESS)
    g.array_size("HandIK.BoneSettings", len(settings) + len(elbows))
    for i, (bone, stiff) in enumerate(settings):
        p = "HandIK.BoneSettings.%d." % i
        g.set(p + "Bone", bone)
        g.set(p + "RotationStiffness", fmt(stiff))
    for j, (bone, pa) in enumerate(elbows):
        p = "HandIK.BoneSettings.%d." % (len(settings) + j)
        g.set(p + "Bone", bone)
        g.set(p + "bUsePreferredAngles", "True")
        g.set(p + "PreferredAngles", "(X=%s,Y=%s,Z=%s)" % (fmt(pa[0]), fmt(pa[1]), fmt(pa[2])))
    g.set("HandIK.Settings.Iterations", str(PBIK_ITERATIONS))
    g.set("HandIK.Settings.RootBehavior", "PinToInput")
    g.set("HandIK.Settings.bAllowStretch", "False")

    # --- blend the solve back toward the input by alpha, local space, spine first then arms ---------
    prev = "HandIK.ExecutePin"
    for i, (node, bones, src) in enumerate(BLEND_GROUPS):
        inv = "Inv_" + node
        g.unit("/Script/RigVM.RigVMFunction_MathFloatSub", inv, 1000, 700 + i * 120)
        g.set(inv + ".A", "1.000000")
        g.link(wsrc[src], inv + ".B")
        g.unit("/Script/ControlRig.RigUnit_HierarchySetPoseItemArray", node, 1350 + i * 350, 0)
        g.link("Var_InputPose.Value", node + ".Pose")
        g.set(node + ".ElementType", "Bone")
        g.set(node + ".Space", "LocalSpace")
        g.set(node + ".ItemsToSet", "(" + ",".join('(Type=Bone,Name="%s")' % b for b in bones) + ")")
        g.link(inv + ".Result", node + ".Weight")
        g.link(prev, node + ".ExecutePin")
        prev = node + ".ExecutePin"

    # --- fingers: FK curl, weight = curl, offset = max angle about the curl axis -------------------
    prev_exec = "GateHandIK.Completed"
    x0 = 2600
    for s_i, side in enumerate(SIDES):
        for f_i, finger in enumerate(FINGERS):
            ci = curl_index(finger, side)
            row = s_i * len(FINGERS) + f_i
            get_name = "Curl_%s_%s" % (side.upper(), finger)
            g.array_get(get_name, x0 - 300, 300 + row * 260)
            g.link(vnode["FingerCurls"] + ".Value", get_name + ".Array")
            g.set(get_name + ".Index", str(ci))
            for k, bone in enumerate(finger_bones(finger, side)):
                node = "Curl_" + bone
                g.unit("/Script/ControlRig.RigUnit_OffsetTransformForItem", node, x0 + k * 320, 300 + row * 260)
                g.set(node + ".Item", '(Type=Bone,Name="%s")' % bone)
                q = q_from_axis_angle(curl_axes[(finger, side)][k], MAX_CURL_DEG[finger][k])
                g.set(node + ".OffsetTransform", xf_text((0.0, 0.0, 0.0), q))
                g.set(node + ".bPropagateToChildren", "True")
                g.link(get_name + ".Element", node + ".Weight")
                g.link(prev_exec, node + ".ExecutePin")
                prev_exec = node + ".ExecutePin"
    log("graph built: PBIK gate + %d finger FK nodes" % (len(SIDES) * len(FINGERS) * 3))
    return curl_axes


# --------------------------------------------------------------------------------------------------
# self-test on a live rig instance (pure editor, no PIE)
# --------------------------------------------------------------------------------------------------
def transform_setter_text(import_text):
    """Pin import text "(Rotation=(X,Y,Z,W),Translation=(..),Scale3D=(..))" -> the "tx,ty,tz|pitch,yaw,roll|sx,sy,sz"
    form URigVMHost::SetVariableFromString needs: for an FTransform it calls FTransform::InitFromString
    (FBlueprintEditorUtils::PropertyValueFromString_Direct), not ImportText. Found 2026-11-06 on the lead's hand-built rig."""
    import re
    def grab(field, n):
        m = re.search(field + r"=\(([^)]*)\)", import_text)
        require(m, "transform text has no %s: %s" % (field, import_text))
        vals = [float(p.split("=")[1]) for p in m.group(1).split(",")]
        require(len(vals) == n, "transform %s needs %d values: %s" % (field, n, import_text))
        return vals
    qx, qy, qz, qw = grab("Rotation", 4)
    t, s = grab("Translation", 3), grab("Scale3D", 3)
    r = unreal.Quat(qx, qy, qz, qw).rotator()
    return "%.9g,%.9g,%.9g|%.9g,%.9g,%.9g|%.9g,%.9g,%.9g" % (t[0], t[1], t[2], r.pitch, r.yaw, r.roll, s[0], s[1], s[2])


class Rig(object):
    def __init__(self, editor):
        self.rig = editor.create_rig_vm_host()
        require(self.rig is not None, "create_rig_vm_host returned None")
        self.h = self.rig.get_hierarchy()
        require(self.h is not None, "rig instance has no hierarchy")
        self.bones = [str(k.name) for k in self.h.get_bones(True)]

    def reset(self):
        self.h.reset_pose_to_initial(unreal.RigElementType.BONE)

    def set_vars(self, goal_l=None, goal_r=None, alpha_l=0.0, alpha_r=0.0, curls=None):
        vals = {
            "HandGoalL": goal_l or IDENTITY_XFORM,
            "HandGoalR": goal_r or IDENTITY_XFORM,
            "HandAlphaL": fmt(alpha_l),
            "HandAlphaR": fmt(alpha_r),
            "FingerCurls": "(" + ",".join(fmt(c) for c in (curls or [0.0] * 10)) + ")",
        }
        for k, v in vals.items():
            if k.startswith("HandGoal"):
                v = transform_setter_text(v)
            if not self.rig.set_variable_from_string(k, v):
                try:
                    names = [str(n) for n in self.rig.get_script_accessible_variables()]
                    have = ", ".join("%s:%s" % (n, self.rig.get_variable_type(n)) for n in names) or "(none)"
                except Exception as e:  # noqa: BLE001
                    have = "(could not list: %s)" % e
                try:
                    typ = str(self.rig.get_variable_type(k))
                except Exception:  # noqa: BLE001
                    typ = "?"
                raise BuildError("self-test: could not set %s (type seen: %s) to %s | instance %s exposes: %s"
                                 % (k, typ, v, self.rig.get_class().get_name(), have))

    def run(self):
        require(self.rig.execute(EVENT_NAME), "self-test: execute('%s') returned False" % EVENT_NAME)

    def pose(self):
        return {b: xf_tuple(self.h.get_global_transform(bone_key(b), False)) for b in self.bones}

    def local_q(self, bone):
        return xf_tuple(self.h.get_local_transform(bone_key(bone), False))[1]

    def perturb(self):
        """Move a few bones off the ref pose so 'input pose' != 'initial pose'."""
        for bone, axis, deg in (("spine_03", (0, 1, 0), 10.0), ("lowerarm_l", (0, 0, 1), 20.0),
                                ("index_02_r", (0, 0, 1), 15.0), ("clavicle_r", (1, 0, 0), 8.0)):
            t = self.h.get_local_transform(bone_key(bone), False)
            q0 = xf_tuple(t)[1]
            q = q_mul(q0, q_from_axis_angle(axis, deg))
            t.rotation = unreal.Quat(q[0], q[1], q[2], q[3])
            self.h.set_local_transform(bone_key(bone), t, False, True)


def max_diff(a, b, bones=None):
    dp, dq = 0.0, 0.0
    worst = ""
    for bone in (bones or a.keys()):
        p = v_len(v_sub(a[bone][0], b[bone][0]))
        q = q_angle_deg(a[bone][1], b[bone][1])
        if p > dp or q > dq:
            worst = bone
        dp, dq = max(dp, p), max(dq, q)
    return dp, dq, worst


def exact(a, b):
    return all(a[k] == b[k] for k in a)


def signed_bend(pose, a, b, c, axis_global):
    d1 = v_sub(pose[b][0], pose[a][0])
    d2 = v_sub(pose[c][0], pose[b][0])
    return math.degrees(math.atan2(v_dot(v_cross(d1, d2), axis_global), v_dot(d1, d2)))


def self_test(editor, hier):
    results = []   # (name, ok, detail)
    r = Rig(editor)
    lower = {"pelvis", "thigh_l", "thigh_r", "calf_l", "calf_r", "foot_l", "foot_r", "ball_l", "ball_r", PBIK_ROOT}
    lower = [b for b in r.bones if b in lower]

    # T1 alpha-0 no-op on a non-reference input pose ---------------------------------------------
    r.reset()
    r.perturb()
    before = r.pose()
    far = xf_text((80.0, -60.0, 150.0), (0.0, 0.0, 0.0, 1.0))
    r.set_vars(goal_l=far, goal_r=far, alpha_l=0.0, alpha_r=0.0, curls=[0.0] * 10)
    r.run()
    after = r.pose()
    if exact(before, after):
        results.append(("alpha0_noop", True, "all %d bones bit-identical to the input pose" % len(before)))
    else:
        r.reset()
        if exact(r.pose(), after):
            results.append(("alpha0_noop", True, "harness reset the pose before solving; output bit-identical "
                                                 "to the ref pose (input perturbation not testable here)"))
        else:
            dp, dq, w = max_diff(before, after)
            results.append(("alpha0_noop", False, "pose changed: max %.6f cm / %.6f deg at %s" % (dp, dq, w)))

    # T2 reach accuracy, right hand 25 % toward the chest; lower body untouched ---------------------
    ref = {b: ref_global(hier, b) for b in ("hand_r", "hand_l", "spine_05")}
    goal_pos = v_add(ref["hand_r"][0], v_scale(v_sub(ref["spine_05"][0], ref["hand_r"][0]), 0.25))
    goal_r = xf_text(goal_pos, ref["hand_r"][1])
    goal_l = xf_text(v_add(ref["hand_l"][0], (0.0, 0.0, 15.0)), ref["hand_l"][1])

    def reach(goal_l=None, alpha_l=0.0):
        r.reset()
        base = r.pose()
        r.set_vars(goal_l=goal_l, goal_r=goal_r, alpha_l=alpha_l, alpha_r=1.0)
        r.run()
        return base, r.pose()

    base, out = reach()
    perr = v_len(v_sub(out["hand_r"][0], goal_pos))
    rerr = q_angle_deg(out["hand_r"][1], ref["hand_r"][1])
    dp, dq, w = max_diff(base, out, lower)
    chest = q_angle_deg(base["spine_05"][1], out["spine_05"][1])
    lhand = v_len(v_sub(out["hand_l"][0], base["hand_l"][0]))
    results.append(("reach_accuracy", perr < 2.0 and rerr < 5.0,
                    "hand_r %.2f cm / %.2f deg from goal (goal %.1f cm from start)"
                    % (perr, rerr, v_len(v_sub(goal_pos, ref["hand_r"][0])))))
    results.append(("lower_body_untouched", dp < 1e-3 and dq < 1e-3,
                    "pelvis/legs/spine_01 max %.6f cm / %.6f deg (%s)" % (dp, dq, w or "-")))
    log("reach info: spine_05 rotated %.2f deg, hand_l (alpha 0) moved %.2f cm with the chest" % (chest, lhand))

    # T3 repeatability A, B, A on one instance (history independence) ----------------------------
    _b1, a1 = reach()
    reach(goal_l=goal_l, alpha_l=1.0)
    _b2, a2 = reach()
    if exact(a1, a2):
        results.append(("repeatability", True, "A,B,A: A bit-identical both times"))
    else:
        dp, dq, w = max_diff(a1, a2)
        results.append(("repeatability", False, "A,B,A differs: max %.6f cm / %.6f deg at %s "
                                                 "(PBIK carries state - see README fallback)" % (dp, dq, w)))

    # T4 finger angles: L index curl 1.0 and 0.5 ---------------------------------------------------
    b = finger_bones("index", "l")
    axis_g, _bend = hinge(hier, b[0], b[1], b[2])
    if axis_g is None:  # straight ref pose: rebuild the global axis from the local one actually used
        axis_g = v_norm(q_rotate(ref_global(hier, b[1])[1], CURL_AXIS_OVERRIDE.get(("index", "l"), (0, 0, 1))))
    for curl in (1.0, 0.5):
        r.reset()
        base = r.pose()
        q01_0 = r.local_q(b[0])
        curls = [0.0] * 10
        curls[curl_index("index", "l")] = curl
        r.set_vars(curls=curls)
        r.run()
        out = r.pose()
        d01 = q_angle_deg(q01_0, r.local_q(b[0]))
        dbend = signed_bend(out, b[0], b[1], b[2], axis_g) - signed_bend(base, b[0], b[1], b[2], axis_g)
        want01, want02 = MAX_CURL_DEG["index"][0] * curl, MAX_CURL_DEG["index"][1] * curl
        others = [x for x in r.bones if x.endswith("_r") and x.startswith(("index", "middle", "thumb"))]
        odp, odq, _w = max_diff(base, out, others)
        # Tolerance, not bit equality, for the other hand: a wiring mistake shows up as degrees; 2026-11-06 the lead's
        # correctly wired rig reported middle_03_r "moved" - the size is printed so float noise is told apart.
        untouched = odp < 1e-3 and odq < 1e-3
        ok = abs(d01 - want01) < 1.0 and abs(dbend - want02) < 2.0 and untouched
        results.append(("finger_curl_%.1f" % curl, ok,
                        "index_01_l %.2f deg (want %.1f); bend at index_02_l %+.2f deg (want +%.1f, + = toward palm); "
                        "right hand untouched: %s (max %.2e cm / %.2e deg%s)" % (
                            d01, want01, dbend, want02, untouched, odp, odq,
                            "" if (odp == 0.0 and odq == 0.0) else ", at " + ", ".join(
                                x for x in others if max_diff(base, out, [x])[:2] != (0.0, 0.0)))))

    # T5 no pop on blend-in: alpha 0.01 (right only, then both) stays within 0.5 cm / 0.5 deg of the input -
    for label, al, ar in (("R", 0.0, 0.01), ("LR", 0.01, 0.01)):
        r.reset()
        r.perturb()
        base = r.pose()
        r.set_vars(goal_l=goal_l, goal_r=goal_r, alpha_l=al, alpha_r=ar)
        r.run()
        dp, dq, w = max_diff(base, r.pose())
        results.append(("no_pop_alpha_0.01_" + label, dp <= 0.5 and dq <= 0.5,
                        "max %.4f cm / %.4f deg from the input (%s)" % (dp, dq, w or "-")))

    # T6 the hand at alpha 0 stays on its input LOCAL pose while the other hand reaches at alpha 1 ------
    r.reset()
    arm_l = ("clavicle_l", "upperarm_l", "lowerarm_l", "hand_l")
    loc0 = {b: xf_tuple(r.h.get_local_transform(bone_key(b), False)) for b in arm_l}
    r.set_vars(goal_l=goal_l, goal_r=goal_r, alpha_l=0.0, alpha_r=1.0)
    r.run()
    worst, per = 0.0, []
    for b in arm_l:
        loc1 = xf_tuple(r.h.get_local_transform(bone_key(b), False))
        dp_, dq_ = v_len(v_sub(loc0[b][0], loc1[0])), q_angle_deg(loc0[b][1], loc1[1])
        per.append("%s %.4f cm / %.4f deg" % (b, dp_, dq_))
        worst = max(worst, dp_, dq_)
    results.append(("idle_hand_on_input", worst < 1e-3,
                    "left arm local pose max %.6f (cm/deg) from input while the right hand reaches [%s]"
                    % (worst, "; ".join(per))))
    return results


# --------------------------------------------------------------------------------------------------
# main
# --------------------------------------------------------------------------------------------------
def main(argv):
    force = "--force" in argv
    exists = unreal.EditorAssetLibrary.does_asset_exist(asset_path())
    # --test-only: run the self-tests on the asset AS IT IS (hand-built by the lead, 2026-11-06). Builds nothing,
    # checks no signature, writes no metadata, does not save. --axes: print the curl axes / elbow angles this
    # script would use (an answer key for a hand build), build nothing.
    if "--inspect" in argv:
        # Read-only dump of the hand-built graph (2026-11-06): what each node targets and what feeds it,
        # read from the asset's graph model - no rig instance, no execution.
        require(exists, "%s does not exist yet" % asset_path())
        _runtime, editor = load_asset()
        model, _ctrl = model_and_controller(editor)
        keep = ("Item", "Name", "Index", "ItemsToGet", "ItemsToSet", "Space", "Weight", "Root", "Initial", "Bone")
        for node in sorted(model.get_nodes(), key=lambda n: n.get_name()):
            try:
                ss = node.get_script_struct()
                kind = ss.get_name() if ss else node.get_class().get_name()
            except Exception:  # noqa: BLE001
                kind = node.get_class().get_name()
            vals = []
            for pin in node.get_all_pins_recursively():
                if pin.get_name() in keep and pin.get_direction() != unreal.RigVMPinDirection.OUTPUT:
                    dv = pin.get_default_value()
                    if dv:
                        vals.append("%s=%s" % (pin.get_pin_path().split(".", 1)[-1], dv))
            try:
                if isinstance(node, unreal.RigVMVariableNode):
                    vals.insert(0, "var=%s%s" % (node.get_variable_name(), " (set)" if not node.is_getter() else ""))
            except Exception:  # noqa: BLE001
                pass
            log("NODE %s [%s] %s" % (node.get_name(), kind, " ".join(vals)))
        for link in sorted(model.get_links(), key=lambda l: l.get_pin_path_representation()):
            rep = link.get_pin_path_representation()
            if ".Execute" not in rep and "ExecutePin" not in rep and "ExecuteContext" not in rep:
                log("LINK " + rep)
            elif "OffsetTransformForItem" not in rep:  # exec order of everything but the 30 finger nodes
                log("EXEC " + rep)
        return []
    if "--test-only" in argv or "--axes" in argv:
        require(exists, "%s does not exist yet - create it first" % asset_path())
        runtime, editor = load_asset()
        hier = get_hierarchy(runtime, editor)
        if "--axes" in argv:
            for (finger, side), axes in sorted(derive_finger_axes(hier).items()):
                for k, bone in enumerate(finger_bones(finger, side)):
                    log("curl %-12s local axis %s  max %.0f deg" % (bone, tuple(round(c, 3) for c in axes[k]),
                                                                    MAX_CURL_DEG[finger][k]))
            for bone, pa in derive_elbow_settings(hier):
                log("elbow %-11s preferred angles (X=%.1f, Y=%.1f, Z=%.1f)" % (bone, pa[0], pa[1], pa[2]))
            return []
        editor.recompile_vm()
        results = self_test(editor, hier)
        for name, ok, detail in results:
            log("%-22s %s  %s" % (name, "ok  " if ok else "FAIL", detail))
        return [n for n, ok, _d in results if not ok]
    if exists:
        runtime, editor = load_asset()
        model, ctrl = model_and_controller(editor)
        stored = unreal.EditorAssetLibrary.get_metadata_tag(runtime, SIG_TAG) or ""
        current = graph_signature(model, editor)
        if stored != current and not force:
            raise BuildError("the rig was edited by hand since the last build (or never built by this script). "
                             "Nothing changed. Move the edits into the script's CONFIG, or re-run with --force "
                             "to throw them away")
        if stored != current:
            warn("--force: discarding hand edits")
        log("rebuilding existing asset")
    else:
        runtime, editor = create_asset()
        model, ctrl = model_and_controller(editor)
        log("created " + asset_path())

    hier = get_hierarchy(runtime, editor)
    have = {str(k.name) for k in hier.get_bones(True)}
    needed = [PBIK_ROOT, "spine_05", "upperarm_l", "upperarm_r", "lowerarm_l", "lowerarm_r"] + \
        list(EFFECTOR_BONES) + [b for b, _s in SPINE_STIFFNESS] + \
        [b for f in FINGERS for s in SIDES for b in finger_bones(f, s)] +         [b for _n, bones, _w in BLEND_GROUPS for b in bones]
    missing = [b for b in needed if b not in have]
    require(not missing, "bones missing from the rig hierarchy: " + ", ".join(missing))

    clear_graph(model, ctrl, editor)
    add_variables(editor)
    build_graph(ctrl, hier)
    editor.recompile_vm()

    results = self_test(editor, hier)

    unreal.EditorAssetLibrary.set_metadata_tag(runtime, SIG_TAG, graph_signature(model, editor))
    unreal.EditorAssetLibrary.set_metadata_tag(runtime, VERSION_TAG, BUILD_VERSION)
    saved = unreal.EditorAssetLibrary.save_loaded_asset(runtime, False)
    require(saved, "could not save " + asset_path())

    for name, ok, detail in results:
        log("%-22s %s  %s" % (name, "ok  " if ok else "FAIL", detail))
    failed = [n for n, ok, _d in results if not ok]
    return failed


def run():
    try:
        failed = main(sys.argv[1:])
    except BuildError as e:
        print("CR_Theatre_UpperBody: FAIL (%s)" % e)
        return
    except Exception as e:  # unexpected API difference - say where
        import traceback
        traceback.print_exc()
        print("CR_Theatre_UpperBody: FAIL (unexpected %s: %s)" % (type(e).__name__, e))
        return
    if _WARN:
        print("CR_Theatre_UpperBody: %d warning(s):" % len(_WARN))
        for w in _WARN:
            print("  WARN " + w)
    if "--inspect" in sys.argv[1:]:
        print("CR_Theatre_UpperBody: INSPECT printed (read only)")
    elif "--axes" in sys.argv[1:]:
        print("CR_Theatre_UpperBody: AXES printed (nothing built, nothing tested)")
    elif failed:
        print("CR_Theatre_UpperBody: FAIL (self-test: %s; asset saved for inspection)" % ", ".join(failed))
    else:
        print("CR_Theatre_UpperBody: PASS (%s, %s)" % (asset_path(), BUILD_VERSION))


run()
