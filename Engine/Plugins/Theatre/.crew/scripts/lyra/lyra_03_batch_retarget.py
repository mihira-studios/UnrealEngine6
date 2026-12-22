# Step 3 of 6 - batch retarget the Lyra rifle / action / hit-react / death clips and aim offsets onto SK_UEFN_Mannequin (doc 108 A).
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra/lyra_03_batch_retarget.py"
#   Options (after the path, space separated):  force   = overwrite results that already exist (default: refuse a partial set)
#                                               twins   = also retarget the 5 *_Additive twins (default: no - README says why)
#
# Needs steps 1 and 2 done. Source = the staged Lyra assets (/Game/Characters/Heroes/Mannequin/...), source mesh = Lyra's SKM_Manny
# (the mesh whose skeleton the clips are bound to), target mesh = SKM_UEFN_Mannequin, retargeter = RTG_UE5_to_UEFN_Mannequin.
# Results go FLAT into /TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Lyra/ with the SAME names (no prefix / suffix).
#
# Uses UIKRetargetBatchOperation::RunBatchRetarget (the supported, non-deprecated 5.8 entry; verified in IKRetargetBatchOperation.h)
# with bIncludeReferencedAssets = true. That is what makes each aim offset duplicate AND remap its 15 pose sequences (and every
# additive clip's RefPoseSeq): a retargeted aim offset points at the retargeted poses, not the Lyra originals. This script then
# PROVES that (reads every aim-offset sample's animation) instead of assuming it. bRetainAdditiveFlags = true: UE stores an additive
# clip as ordinary full-pose keys plus an "additive vs this base frame" flag; the batch retargets the full pose and restores the
# flag, with the base clip retargeted the same way, so the delta survives.
# Not touched: the Lyra originals, anything outside the Lyra/ folder (+ the retargeter is only read).
import sys

sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra")
import importlib  # noqa: E402

import lyra_lib as L  # noqa: E402

importlib.reload(L)
import unreal  # noqa: E402

LOG_BAD = ("Unable to initialize the IK Retargeter", "Batch retarget aborted", "missing a required bone", "is missing a required bone")


def describe_source(run, names):
    """One line per source clip: what the lead needs to know before they are used (additive? base pose? root motion?)."""
    run.log("source clips (additive type / base pose / root motion on):")
    additive = []
    for n in names:
        a = L.load(L.source_object(n))
        if not isinstance(a, unreal.AnimSequence):
            run.fail("%s did not load as an AnimSequence (got %s) - did step 1 succeed?" % (n, a))
            continue
        add_type = str(a.get_editor_property("additive_anim_type"))
        ref_seq = a.get_editor_property("ref_pose_seq")
        flag = "  <-- ADDITIVE" if L.is_additive(a) else ""
        if flag:
            additive.append(n)
        run.log("  %-34s %-44s base=%-22s rootmotion=%s%s" % (
            n, add_type, ref_seq.get_name() if ref_seq else str(a.get_editor_property("ref_pose_type")).split(".")[-1],
            a.get_editor_property("enable_root_motion"), flag))
    return additive


def main(run):
    flg = L.flags()
    force, twins = "force" in flg, "twins" in flg
    names = L.top_level_assets(twins)
    pose_names = L.ao_pose_names()
    expected = set(names) | set(pose_names)

    src_mesh, tgt_mesh = L.load(L.LYRA_SRC_MESH), L.load(L.UEFN_MESH)
    rtg = L.load(L.RTG_NEW)
    if src_mesh is None:
        run.fail("Lyra SKM_Manny does not load at %s - Migrate it into TheatreLocomotion (select it with the animations)" % L.LYRA_SRC_MESH)
    if tgt_mesh is None:
        run.fail("SKM_UEFN_Mannequin does not load")
    if rtg is None:
        run.fail("%s does not exist - run lyra_02 first" % L.RTG_NEW_NAME)
    if run.fails:
        return
    ctrl = unreal.IKRetargeterController.get_controller(rtg)
    if ctrl.get_num_retarget_ops() == 0:
        run.fail("the retargeter has no ops - re-run lyra_02 with `force`")
        return

    describe_source(run, [n for n in names if not n.startswith("AO_")])
    if run.fails:
        return

    present = {n for n in expected if L.exists(L.dest_object(n))}
    if present == expected and not force:
        run.log("all %d expected results already exist - skipping the batch (use `force` to redo); verifying them" % len(expected))
    elif present and not force:
        run.fail("%d of %d results already exist in %s - a partial set would get numeric-suffixed duplicates. Re-run with `force` "
                 "(overwrites in place) or delete the folder." % (len(present), len(expected), L.DEST))
        return
    else:
        log_before = len(L.log_lines())
        inputs = unreal.IKRetargetBatchOperationInputs()
        inputs.set_editor_property("assets_to_retarget", [unreal.EditorAssetLibrary.find_asset_data(L.source_object(n)) for n in names])
        inputs.set_editor_property("source_mesh", src_mesh)
        inputs.set_editor_property("target_mesh", tgt_mesh)
        inputs.set_editor_property("ik_retarget_asset", rtg)
        inputs.set_editor_property("target_path", L.DEST)  # no trailing slash: the engine appends "/<name>"
        inputs.set_editor_property("use_source_path", False)
        inputs.set_editor_property("include_referenced_assets", True)
        inputs.set_editor_property("overwrite_existing_files", force)
        inputs.set_editor_property("retain_additive_flags", True)
        run.log("retargeting %d top-level assets (+ their referenced pose sequences) -> %s ..." % (len(names), L.DEST))
        results = unreal.IKRetargetBatchOperation.run_batch_retarget(inputs)
        run.log("batch returned %d asset(s)" % len(results))
        new_lines = L.log_lines()[log_before:]
        for line in new_lines:
            if any(bad in line for bad in LOG_BAD):
                run.fail("retarget log: " + line.strip())
        if run.fails:
            run.fail("the retargeter did not initialise on these meshes (skeleton / hierarchy mismatch?); nothing usable was written")
            return

    # ---- verify every expected result
    src_skel = L.skeleton_of(tgt_mesh)
    bad_skel = bad_len = bad_add = 0
    for n in sorted(expected):
        out = L.load(L.dest_object(n))
        if out is None:
            run.fail("missing result " + L.dest_object(n))
            continue
        if n.startswith("AO_"):
            continue
        out_skel = L.skeleton_of(out)
        if out_skel is None or out_skel.get_path_name() != src_skel.get_path_name():
            bad_skel += 1
            run.fail("%s is on skeleton %s, expected %s" % (n, out_skel.get_path_name() if out_skel else None, src_skel.get_path_name()))
        src = L.load(L.source_object(n))
        if src is not None:
            la, lb = unreal.AnimationLibrary.get_sequence_length(src), unreal.AnimationLibrary.get_sequence_length(out)
            if abs(la - lb) > 1e-3:
                bad_len += 1
                run.fail("%s length %.4f s != source %.4f s" % (n, lb, la))
            ta, tb = src.get_editor_property("additive_anim_type"), out.get_editor_property("additive_anim_type")
            if ta != tb:
                bad_add += 1
                run.warn("%s additive type changed %s -> %s" % (n, ta, tb))
    run.log("results checked: skeleton mismatches %d, length mismatches %d, additive-type changes %d" % (bad_skel, bad_len, bad_add))

    # ---- aim offsets must reference the RETARGETED pose sequences
    for ao_name in L.AIM_OFFSETS:
        ao = L.load(L.dest_object(ao_name))
        if ao is None:
            continue
        try:
            samples = ao.get_editor_property("sample_data")
        except Exception as exc:  # noqa: BLE001
            run.warn("%s: cannot read sample_data from Python (%s) - the dependency check below covers it" % (ao_name, exc))
            continue
        paths = [s.get_editor_property("animation").get_path_name() if s.get_editor_property("animation") else "None" for s in samples]
        outside = [p for p in paths if not p.startswith(L.DEST + "/")]
        run.log("%s: %d samples, %d pointing into %s" % (ao_name, len(paths), len(paths) - len(outside), L.DEST))
        src_ao = L.load(L.source_object(ao_name))
        try:
            n_src = len(src_ao.get_editor_property("sample_data")) if src_ao is not None else len(L.AO_POSE_SUFFIXES)
        except Exception:  # noqa: BLE001
            n_src = len(L.AO_POSE_SUFFIXES)
        if len(paths) != n_src:
            run.fail("%s has %d samples, its source has %d" % (ao_name, len(paths), n_src))
        if outside:
            run.fail("%s still references non-retargeted animation: %s" % (ao_name, outside[:3]))
        if any("/Game/" in p for p in paths):
            run.fail("%s references /Game (Lyra original) samples" % ao_name)

    # ---- nothing else should have landed in the folder
    in_folder = unreal.EditorAssetLibrary.list_assets(L.DEST, recursive=True, include_folder=False)
    extra = sorted({str(p).split(".")[0].rsplit("/", 1)[-1] for p in in_folder} - expected)
    if extra:
        run.warn("%d unexpected asset(s) in %s (referenced assets the batch pulled in, or numeric-suffixed duplicates): %s"
                 % (len(extra), L.DEST, extra[:10]))

    # ---- save, then check no result still depends on anything under /Game (the staged Lyra copy goes away in step 6)
    unreal.EditorAssetLibrary.save_directory(L.DEST, only_if_is_dirty=True, recursive=True)
    ar = unreal.AssetRegistryHelpers.get_asset_registry()
    leaks = {}
    try:
        opts = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True, include_hard_package_references=True,
                                                     include_searchable_names=False, include_soft_management_references=False,
                                                     include_hard_management_references=False)
        for p in unreal.EditorAssetLibrary.list_assets(L.DEST, recursive=True, include_folder=False):
            pkg = str(p).split(".")[0]
            for dep in ar.get_dependencies(unreal.Name(pkg), opts) or []:
                if str(dep).startswith(L.LYRA_MANNEQUIN + "/Animations/AnimModifiers/"):
                    # Lyra's FootFX modifier rides along as editor-only asset user data on the idles. Not a runtime
                    # reference; it only matters if the migrated Heroes/Mannequin folder is ever deleted.
                    run.warn("%s carries the Lyra anim modifier %s (editor-only; keep Heroes/Mannequin/Animations/AnimModifiers)"
                             % (pkg.rsplit("/", 1)[-1], str(dep).rsplit("/", 1)[-1]))
                    continue
                if str(dep).startswith("/Game/") or str(dep).startswith(L.LYRA_MANNEQUIN + "/"):
                    leaks.setdefault(pkg.rsplit("/", 1)[-1], []).append(str(dep))
        deps_checked = True
    except Exception as exc:  # noqa: BLE001
        deps_checked = False
        run.warn("asset-registry dependency query unavailable from Python (%s): step 6 repeats the check, and refuses to delete if unsure" % exc)
    if leaks:
        for k, v in sorted(leaks.items()):
            run.fail("%s still depends on %s (a Lyra original) - the results must stand alone" % (k, v))
    elif deps_checked:
        run.log("no result depends on /Game or the migrated Lyra originals: the results stand alone")

    # ---- risk 4: notifies / classes that fail to load (clip notify events are listed; log lines are the real tell)
    odd = 0
    for n in sorted(set(names)):
        out = L.load(L.dest_object(n))
        if out is None or n.startswith("AO_"):
            continue
        try:
            events = unreal.AnimationLibrary.get_animation_notify_events(out)
            for ev in events:
                cls = ev.get_editor_property("notify")
                st = ev.get_editor_property("notify_state_class")
                ref = (cls.get_class().get_path_name() if cls else None) or (st.get_class().get_path_name() if st else None)
                if ref and not ref.startswith("/Script/"):
                    odd += 1
                    run.warn("%s notify '%s' uses non-native class %s" % (n, ev.get_editor_property("notify_name"), ref))
        except Exception as exc:  # noqa: BLE001
            run.warn("%s: cannot list notify events from Python (%s)" % (n, exc))
            break
    run.log("notify events with a non-native class: %d (0 expected; the Lyra clips carry no BP notifies - checked offline)" % odd)
    log_hits = [ln.strip() for ln in L.log_lines() if ("Lyra" in ln or "FootFX" in ln) and ("Warning" in ln or "Error" in ln)]
    for ln in log_hits[-10:]:
        run.warn("log: " + ln)
    if run.fails:
        return
    run.log("DONE. %d assets in %s. Next: lyra_04_drift_check.py" % (len(in_folder), L.DEST))


L.guarded("lyra_03_batch_retarget", main)
