# Step 4 of 6 - double-retarget drift check (doc 108 risk 1, stream A).
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra/lyra_04_drift_check.py"
#   Options:  all          = every non-aim-offset clip from step 3 (slow: ~100 sample frames each, twice)
#             <clip name>  = just that clip, e.g.  MM_Rifle_Reload   (several names allowed)
#   Default clips: MM_Rifle_Fire and MM_Rifle_Idle_Hipfire.
#
# The character is simulated on UEFN (clip retargeted UE5 -> UEFN offline, step 3) and shown on Manny through a LIVE UEFN -> UE5
# retarget. So what the viewer sees is source -> UEFN -> UE5. This script rebuilds exactly that trip offline: it retargets each
# UEFN result back with the live retargeter RTG_UEFN_to_UE5_Mannequin onto Lyra's own Manny mesh (so the result is on the same
# skeleton as the Lyra original), into /Game/TheatreLyraDrift/ (scratch, removed by step 6), then samples every frame of both and
# reports, in cm in COMPONENT space (root-relative, root motion included):
#   * hand_l <-> hand_r distance   (what the two-hand rifle grip depends on)
#   * hand_l and hand_r position   (each hand, original vs round trip)
#   * head orientation error in degrees (informational: shows a Head chain that never got mapped)
# PASS = max error < 1.0 cm on all three position metrics, for every clip checked. Mean is printed too. A FAIL is information, not
# a bug in the script: it means the rifle's left hand will visibly float off the foregrip and the foregrip IK goal (doc 108
# section 2, "Rifle left hand") has to carry more of the load - tune RTG_UE5_to_UEFN_Mannequin / the retarget poses first.
# Writes only /Game/TheatreLyraDrift/ (scratch) and lyra_drift_result.json next to this script. Idempotent.
import json
import math
import os
import sys

sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra")
import importlib  # noqa: E402

import lyra_lib as L  # noqa: E402

importlib.reload(L)
import unreal  # noqa: E402

THRESHOLD_CM = 1.0
HAND_L, HAND_R, HEAD = "hand_l", "hand_r", "head"
RESULT_JSON = "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra/lyra_drift_result.json"


def pose_at(seq, frame, opts):
    """FAnimPose at a frame. The C++ takes the pose as an out-param; Python returns it (older bindings want it passed in)."""
    try:
        return unreal.AnimPoseExtensions.get_anim_pose_at_frame(seq, frame, opts)
    except TypeError:
        pose = unreal.AnimPose()
        unreal.AnimPoseExtensions.get_anim_pose_at_frame(seq, frame, opts, pose)
        return pose


def sample(seq, mesh):
    opts = unreal.AnimPoseEvaluationOptions()
    opts.set_editor_property("optional_skeletal_mesh", mesh)
    opts.set_editor_property("extract_root_motion", False)
    opts.set_editor_property("incorporate_root_motion_into_pose", True)
    keys = unreal.AnimationLibrary.get_num_keys(seq)
    rows = []
    for i in range(keys):
        pose = pose_at(seq, i, opts)
        bones = {}
        for b in (HAND_L, HAND_R, HEAD):
            t = unreal.AnimPoseExtensions.get_bone_pose(pose, unreal.Name(b), unreal.AnimPoseSpaces.WORLD)
            bones[b] = (t.translation, t.rotation)
        rows.append(bones)
    return rows


def quat_deg(a, b):
    d = abs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w)
    return math.degrees(2.0 * math.acos(min(1.0, d)))


def stats(vals):
    return (max(vals), sum(vals) / len(vals)) if vals else (0.0, 0.0)


def compare(src_rows, rt_rows):
    el, er, ed, eh = [], [], [], []
    for s, r in zip(src_rows, rt_rows):
        el.append((s[HAND_L][0] - r[HAND_L][0]).length())
        er.append((s[HAND_R][0] - r[HAND_R][0]).length())
        ed.append(abs((s[HAND_L][0] - s[HAND_R][0]).length() - (r[HAND_L][0] - r[HAND_R][0]).length()))
        eh.append(quat_deg(s[HEAD][1], r[HEAD][1]))
    return {"hand_l_cm": stats(el), "hand_r_cm": stats(er), "hand_gap_cm": stats(ed), "head_deg": stats(eh)}


def main(run):
    args = [a for a in sys.argv[1:]]
    everything = "all" in [a.lower() for a in args]
    named = [a for a in args if a.lower() != "all"]
    if everything:
        clips = [n for n in L.top_level_assets(True) if not n.startswith("AO_") and L.exists(L.dest_object(n))]
    elif named:
        clips = named
    else:
        clips = list(L.DRIFT_CLIPS)

    lyra_mesh, uefn_mesh = L.load(L.LYRA_SRC_MESH), L.load(L.UEFN_MESH)
    live = L.load(L.RTG_OLD)
    if lyra_mesh is None:
        run.fail("staged Lyra SKM_Manny does not load (steps 1-3 first)")
    if live is None or uefn_mesh is None:
        run.fail("cannot load RTG_UEFN_to_UE5_Mannequin / SKM_UEFN_Mannequin")
    for n in clips:
        if not L.exists(L.dest_object(n)) or not L.exists(L.source_object(n)):
            run.fail("%s: missing the source (staged) or the step-3 result" % n)
    if run.fails:
        return

    summary = {}
    for n in clips:
        before = len(L.log_lines())
        inputs = unreal.IKRetargetBatchOperationInputs()
        inputs.set_editor_property("assets_to_retarget", [unreal.EditorAssetLibrary.find_asset_data(L.dest_object(n))])
        inputs.set_editor_property("source_mesh", uefn_mesh)
        inputs.set_editor_property("target_mesh", lyra_mesh)  # Lyra's Manny: same skeleton as the original, so poses compare 1:1
        inputs.set_editor_property("ik_retarget_asset", live)  # the live direction, same ops as the ABP_GenericRetarget path
        inputs.set_editor_property("target_path", L.DRIFT_SCRATCH)
        inputs.set_editor_property("use_source_path", False)
        inputs.set_editor_property("include_referenced_assets", True)
        inputs.set_editor_property("overwrite_existing_files", True)
        inputs.set_editor_property("retain_additive_flags", True)
        unreal.IKRetargetBatchOperation.run_batch_retarget(inputs)
        bad = [ln.strip() for ln in L.log_lines()[before:] if "Unable to initialize the IK Retargeter" in ln or "missing a required bone" in ln]
        if bad:
            run.fail("%s: back-retarget did not initialise: %s" % (n, bad[0]))
            continue
        rt = L.load("%s/%s.%s" % (L.DRIFT_SCRATCH, n, n))
        src = L.load(L.source_object(n))
        if rt is None or src is None:
            run.fail("%s: round-trip clip %s/%s was not produced" % (n, L.DRIFT_SCRATCH, n))
            continue
        if unreal.AnimationLibrary.get_num_keys(src) != unreal.AnimationLibrary.get_num_keys(rt):
            run.fail("%s: key count differs (%d vs %d)" % (n, unreal.AnimationLibrary.get_num_keys(src), unreal.AnimationLibrary.get_num_keys(rt)))
            continue
        res = compare(sample(src, lyra_mesh), sample(rt, lyra_mesh))
        summary[n] = res
        verdict = all(res[k][0] < THRESHOLD_CM for k in ("hand_l_cm", "hand_r_cm", "hand_gap_cm"))
        run.log("%-26s hand_l max %.2f mean %.2f | hand_r max %.2f mean %.2f | hand gap max %.2f mean %.2f | head max %.1f deg  -> %s" % (
            n, res["hand_l_cm"][0], res["hand_l_cm"][1], res["hand_r_cm"][0], res["hand_r_cm"][1],
            res["hand_gap_cm"][0], res["hand_gap_cm"][1], res["head_deg"][0], "ok" if verdict else "OVER %.1f cm" % THRESHOLD_CM))
        if not verdict:
            run.fail("%s drifts more than %.1f cm (see the line above)" % (n, THRESHOLD_CM))
        if res["head_deg"][0] > 5.0:
            run.warn("%s: head orientation differs by up to %.1f deg after the round trip - check that the UEFN Head chain is mapped" % (n, res["head_deg"][0]))

    os.makedirs(os.path.dirname(RESULT_JSON), exist_ok=True)
    with open(RESULT_JSON, "w", encoding="utf-8") as fh:
        json.dump({"threshold_cm": THRESHOLD_CM, "clips": {k: {m: {"max": v[0], "mean": v[1]} for m, v in r.items()} for k, r in summary.items()}},
                  fh, indent=2)
    run.log("wrote " + RESULT_JSON)


L.guarded("lyra_04_drift_check", main)
