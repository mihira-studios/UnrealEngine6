# Step 2 of 6 - create the IK Retargeter RTG_UE5_to_UEFN_Mannequin (doc 108 stream A).
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra/lyra_02_make_retargeter.py"
#   Rebuild from scratch:  py "...lyra_02_make_retargeter.py" force
#
# Source IK rig = IK_UE5_Mannequin_Retarget (our UE5 Manny rig), target = IK_UEFN_Mannequin. Written to
# /TheatreLocomotion/Characters/UE5_Mannequins/Rigs/ beside the existing RTG_UEFN_to_UE5_Mannequin. Writes only that one asset.
#
# Recipe = Epic's own "auto retarget" (SRetargetAnimAssetsWindow.cpp): default op stack, EXACT chain names only (fuzzy maps toes to
# fingers), Run-IK op OFF. Then ONE addition of ours: the retarget poses are COPIED from the live retargeter
# RTG_UEFN_to_UE5_Mannequin with source and target swapped (its target pose belongs to the UE5 rig = our new source, and the other
# way round), so the offline UE5 -> UEFN trip and the live UEFN -> UE5 trip use the same aligned stance. That is what keeps the
# double-retarget drift (doc 108 risk 1) small; lyra_04 measures it.
# Idempotent: if the asset exists it is only re-checked (and the chain table printed); `force` deletes and rebuilds it.
import sys

sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra")
import importlib  # noqa: E402

import lyra_lib as L  # noqa: E402

importlib.reload(L)
import unreal  # noqa: E402

# Chain names present on IK_UEFN_Mannequin (read from its name table). Listed because the Python API has no "list chains" call.
UEFN_CHAINS = [
    "Spine", "Neck", "Head", "LeftClavicle", "LeftArm", "RightClavicle", "RightArm", "LeftLeg", "RightLeg", "LeftToe", "RightToe",
    "LeftThumb", "LeftIndexMetacarpal", "LeftIndex", "LeftMiddleMetacarpal", "LeftMiddle", "LeftRingMetacarpal", "LeftRing",
    "LeftPinkyMetacarpal", "LeftPinky", "RightThumb", "RightIndexMetacarpal", "RightIndex", "RightMiddleMetacarpal", "RightMiddle",
    "RightRingMetacarpal", "RightRing", "RightPinkyMetacarpal", "RightPinky",
]
MUST_MAP = [c for c in UEFN_CHAINS if c not in ("Head", "LeftToe", "RightToe")]  # a missing one of these makes the clip wrong


def copy_pose(run, old_ctrl, new_ctrl, old_side, new_side, label):
    """Copy the CURRENT retarget pose of the old retargeter's `old_side` rig onto the new retargeter's `new_side` rig."""
    name = old_ctrl.get_current_retarget_pose_name(old_side)
    try:
        poses = L.as_dict(old_ctrl.get_retarget_poses(old_side))
        pose = poses.get(name)
        offsets = L.as_dict(pose.get_editor_property("bone_rotation_offsets")) if pose is not None else {}
        root = pose.get_editor_property("root_translation_offset") if pose is not None else unreal.Vector()
    except Exception as exc:  # noqa: BLE001 - private struct members not reachable from Python in this build
        run.warn("%s: cannot read the old retargeter's pose from Python (%s)" % (label, exc))
        return 0
    if pose is None:
        run.warn("%s: old retargeter has no pose named %s - left at default" % (label, name))
        return 0
    default_name = unreal.Name("Default Pose")
    if str(name) != str(default_name):
        name = new_ctrl.create_retarget_pose(name, new_side)  # becomes current; the name may get a numeric suffix
    for bone, quat in offsets.items():
        new_ctrl.set_rotation_offset_for_retarget_pose_bone(bone, quat, new_side)
    if root.length() > 1e-6:
        new_ctrl.set_root_offset_in_retarget_pose(root, new_side)
    run.log("%s: copied pose '%s' (%d bone rotation offsets, root offset %s)" % (label, name, len(offsets), root))
    return len(offsets)


def build(run, flag_force):
    asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
    ik_ue5 = L.load(L.IK_UE5)
    ik_uefn = L.load(L.IK_UEFN)
    mesh_ue5 = L.load(L.UE5_THEATRE_MESH)
    mesh_uefn = L.load(L.UEFN_MESH)
    old = L.load(L.RTG_OLD)
    for what, obj in (("IK_UE5_Mannequin_Retarget", ik_ue5), ("IK_UEFN_Mannequin", ik_uefn), ("SKM_Manny", mesh_ue5),
                      ("SKM_UEFN_Mannequin", mesh_uefn), ("RTG_UEFN_to_UE5_Mannequin", old)):
        if obj is None:
            run.fail("cannot load " + what)
    if run.fails:
        return
    SRC, TGT = L.src_or_tgt()

    # precondition: the live retargeter really is UEFN -> UE5 (the pose swap below assumes it)
    old_ctrl = unreal.IKRetargeterController.get_controller(old)
    s, t = old_ctrl.get_ik_rig(SRC), old_ctrl.get_ik_rig(TGT)
    run.log("existing RTG_UEFN_to_UE5_Mannequin: source rig %s, target rig %s" % (s.get_name() if s else None, t.get_name() if t else None))
    if s is None or t is None or s.get_path_name() != ik_uefn.get_path_name() or t.get_path_name() != ik_ue5.get_path_name():
        run.fail("RTG_UEFN_to_UE5_Mannequin is not (source IK_UEFN_Mannequin -> target IK_UE5_Mannequin_Retarget); refusing to swap its poses")
        return

    if L.exists(L.RTG_NEW):
        if not flag_force:
            run.log("%s already exists - re-checking only (use `force` to rebuild)" % L.RTG_NEW_NAME)
            report(run, unreal.IKRetargeterController.get_controller(L.load(L.RTG_NEW)), ik_ue5, ik_uefn)
            return
        run.log("force: deleting the existing %s" % L.RTG_NEW_NAME)
        if not unreal.EditorAssetLibrary.delete_asset(L.RTG_NEW):
            run.fail("could not delete the existing " + L.RTG_NEW)
            return

    rtg = asset_tools.create_asset(L.RTG_NEW_NAME, L.RTG_OLD_DIR, unreal.IKRetargeter, unreal.IKRetargetFactory())
    if rtg is None:
        run.fail("create_asset returned None (name clash or a locked package)")
        return
    ctrl = unreal.IKRetargeterController.get_controller(rtg)
    ctrl.set_ik_rig(SRC, ik_ue5)
    ctrl.set_ik_rig(TGT, ik_uefn)
    ctrl.set_preview_mesh(SRC, mesh_ue5)
    ctrl.set_preview_mesh(TGT, mesh_uefn)

    # Epic's auto-retarget recipe: fresh default ops, exact chain names only
    ctrl.remove_all_ops()
    ctrl.add_default_ops()
    ctrl.auto_map_chains(unreal.AutoMapChainType.EXACT, True)

    # Run-IK op off (Epic's auto-retarget does the same: "auto-IK is not yet robust enough")
    for i in range(ctrl.get_num_retarget_ops()):
        op_name = str(ctrl.get_op_name(i))
        run.log("op %d: %s" % (i, op_name))
        if "run ik" in op_name.lower() or op_name.lower().replace(" ", "") in ("ikrig", "runikrig"):
            ctrl.set_retarget_op_enabled(i, False)
            run.log("  -> disabled")

    # retarget poses: old TARGET (UE5) -> new SOURCE (UE5); old SOURCE (UEFN) -> new TARGET (UEFN)
    n = copy_pose(run, old_ctrl, ctrl, TGT, SRC, "UE5 pose")
    n += copy_pose(run, old_ctrl, ctrl, SRC, TGT, "UEFN pose")
    if n == 0:
        run.warn("no pose offsets copied - falling back to Epic's auto-align of the UEFN (target) pose; the drift check (step 4) decides if that is good enough")
        try:
            ctrl.auto_align_all_bones(TGT, unreal.RetargetAutoAlignMethod.CHAIN_TO_CHAIN)
        except Exception as exc:  # noqa: BLE001
            run.warn("auto_align_all_bones failed too (%s): default poses kept" % exc)

    report(run, ctrl, ik_ue5, ik_uefn)
    unreal.EditorAssetLibrary.save_asset(L.RTG_NEW, only_if_is_dirty=False)
    run.log("saved " + L.RTG_NEW)


def report(run, ctrl, ik_ue5, ik_uefn):
    """Print the target chain -> source chain table and fail on a required chain with no source."""
    unmapped = []
    for chain in UEFN_CHAINS:
        src = ctrl.get_source_chain(unreal.Name(chain), unreal.Name("None"))  # op name None = the first op that maps chains
        src = str(src)
        run.log("  target %-22s <- source %s" % (chain, src))
        if src in ("None", ""):
            unmapped.append(chain)
    must = [c for c in unmapped if c in MUST_MAP]
    if must:
        run.fail("required chains with no UE5 source chain: %s - fix the mapping in the retargeter editor, or the clips will have frozen limbs" % must)
    soft = [c for c in unmapped if c not in MUST_MAP]
    if soft:
        run.warn("chains left unmapped (they hold their retarget pose): %s. 'Head' unmapped = the head will not follow idle-break / scan "
                 "head turns unless IK_UE5's Neck chain already reaches the head bone; lyra_04 prints a head angle error to tell." % soft)


def main(run):
    build(run, "force" in L.flags())


L.guarded("lyra_02_make_retargeter", main)
