# Step 5 of 6 - check the proposed beat_clips.json additions against the real retargeted clips (doc 108 stream A, deliverable 5).
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra/lyra_05_verify_proposal.py"
#
# For every clip the proposal lists (and all the other top-level clips) it loads the step-3 result and MEASURES: additive or full
# pose, length, and how far the root travels (the Route bake refuses a perform / lookAround clip whose root moves > 2 cm). Then it
# rewrites the proposal from those facts into beat_clips_proposal.verified.json (clips that travel move to perform.laterRootMotion,
# the additive flags are the measured ones). Content/Direction/beat_clips.json is NOT touched; the static proposal
# (beat_clips_proposal.json) is left as it is. Read-only on all assets.
import json
import os
import sys

sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra")
import importlib  # noqa: E402

import lyra_lib as L  # noqa: E402
import lyra_proposal as P  # noqa: E402

importlib.reload(L)
importlib.reload(P)
import unreal  # noqa: E402

OUT = P.HERE + "/beat_clips_proposal.verified.json"
STEP = 4  # sample every 4th key, plus the last


def root_travel_cm(seq, mesh):
    opts = unreal.AnimPoseEvaluationOptions()
    opts.set_editor_property("optional_skeletal_mesh", mesh)
    opts.set_editor_property("extract_root_motion", False)
    opts.set_editor_property("incorporate_root_motion_into_pose", True)
    keys = unreal.AnimationLibrary.get_num_keys(seq)
    idx = sorted(set(list(range(0, keys, STEP)) + [keys - 1]))
    first = None
    far = 0.0
    for i in idx:
        try:
            pose = unreal.AnimPoseExtensions.get_anim_pose_at_frame(seq, i, opts)
        except TypeError:
            pose = unreal.AnimPose()
            unreal.AnimPoseExtensions.get_anim_pose_at_frame(seq, i, opts, pose)
        t = unreal.AnimPoseExtensions.get_bone_pose(pose, unreal.Name("root"), unreal.AnimPoseSpaces.WORLD).translation
        if first is None:
            first = t
        far = max(far, (t - first).length())
    return far


def main(run):
    mesh = L.load(L.UEFN_MESH)
    if mesh is None:
        run.fail("SKM_UEFN_Mannequin does not load")
        return
    facts = {}
    for n in L.top_level_assets(True):
        if n.startswith("AO_") or not L.exists(L.dest_object(n)):
            continue
        seq = L.load(L.dest_object(n))
        add = L.is_additive(seq)
        facts[n] = {"additive": add, "rootCm": round(root_travel_cm(seq, mesh), 2), "seconds": round(unreal.AnimationLibrary.get_sequence_length(seq), 3)}
        run.log("%-34s additive=%-5s root travel %7.1f cm  length %6.2f s" % (n, add, facts[n]["rootCm"], facts[n]["seconds"]))
    wanted = P.build()["beats"]["perform"]["clips"]
    missing = [p for p in wanted if p.rsplit(".", 1)[-1] not in facts]
    if missing:
        run.fail("proposed perform clips with no retargeted result (run step 3, or step 3 with `twins`): %s" % missing[:3])
    if not facts:
        run.fail("no retargeted clips found under " + L.DEST)
        return
    doc = P.build(facts)
    P.write(OUT, doc)
    run.log("wrote " + OUT)
    perf = doc["beats"]["perform"]
    run.log("perform.clips %d (additive among them: %d), laterRootMotion %d" % (len(perf["clips"]), len(perf["additiveClips"]), len(perf["laterRootMotion"])))
    moving_idles = [n for n in ("MM_Rifle_IdleBreak_Fidget", "MM_Rifle_IdleBreak_Scan") if facts.get(n, {}).get("rootCm", 0) > 2.0]
    if moving_idles:
        run.warn("these idle breaks move the root > 2 cm and were moved out of perform.clips: %s" % moving_idles)


L.guarded("lyra_05_verify_proposal", main)
