"""LEAD-RUN, inside Theatre, scene view (not inside a shot): rebuild every shot clip that names files which no longer
exist (doc 115 section 32). The same work as entering a shot and going back to the scene view, for every such shot
at once: per shot stagelib.add_shot_clip(update_playlist=False) (re-flatten from the shot's lay, bake its active camera,
key its overrides), then ONE stagelib.rebuild_scene_clips over the playlist as it is (same shots, same order).

Values, as Theatre itself uses them at scene format 3: each shot's window = its shot root's start/endTimeCode; its
camera = the scene data's active camera ("" when none: add_shot_clip then picks the first camera, as Theatre does).
Every clip it rewrites, the clips layer and the manifest are copied to {seq}/.theatre_backup/<UTC>/ first.

Refuses: the scene is not checked out to this machine; MVL_PROJECT / MVL_SCOPE do not name this scene (add_shot_clip
resolves the sequence from them); a clip that is not in the playlist. Without `apply` it only lists what it would do.

  py "C:/temp/refresh_stale_clips.py" "<scene usda path>"
  py "C:/temp/refresh_stale_clips.py" "<scene usda path>" apply
"""
import os
import shutil
import sys

from pxr import Sdf

from theatre_py.python.stagelib._manifest_utils import scene_manifest_paths
from theatre_py.python.stagelib._previz_scene import new_backup_dir, scene_lock_state
from theatre_py.python.stagelib.add_shot_clip import add_shot_clip
from theatre_py.python.stagelib.rebuild_scene_clips import rebuild_scene_clips
from theatre_py.python.utils import sync_deps
from theatre_py.python.utils.scene_data import read_sidecar
from theatre_py.python.utils.scene_format import find_sequence_dir

P = "[refresh_clips]"
stage = sys.argv[1].replace("\\", "/")
apply = "apply" in sys.argv[2:]
seq_dir = str(find_sequence_dir(stage)).replace("\\", "/")
seq = os.path.basename(seq_dir)
proj = os.path.basename(os.path.normpath(os.path.join(seq_dir, "..", "..", "..")))
scene_root = f"{seq_dir}/{seq}_scene.usda"

if os.environ.get("MVL_SCOPE") != seq or os.environ.get("MVL_PROJECT") != proj:
    raise SystemExit(f"{P} REFUSED: Theatre was started for {os.environ.get('MVL_PROJECT')}/{os.environ.get('MVL_SCOPE')}, "
                     f"not {proj}/{seq}. Open {seq} from the launcher. Nothing was changed.")

# The playlist as it is: shot names in order, from the clips layer.
clips_path = f"{seq_dir}/{seq}_scene_clips.usda"
clips = Sdf.Layer.FindOrOpen(clips_path)
info = clips.GetPrimAtPath("/world").GetInfo("clips") if clips else None
asset_paths = [a.path for a in (info or {}).get("set1", {}).get("assetPaths", [])]
order = [p.lstrip("./").split("/")[0] for p in asset_paths]
print(f"{P} playlist: {len(order)} shots")

report = sync_deps.compute(stage)
stale = sorted({o.split("/")[0] for p in report["problems"] if p.get("code") == "missing"
                for o in p.get("from") or [] if "/clip/" in o})
not_listed = [s for s in stale if s not in order]
if not_listed:
    raise SystemExit(f"{P} REFUSED: {not_listed} have stale clips but are not in the playlist; tell the main agent. "
                     "Nothing was changed.")

sidecar = read_sidecar(seq_dir) or {"shots": {}}
plan = []
for shot in stale:
    root = Sdf.Layer.FindOrOpen(f"{seq_dir}/{shot}/{seq}_{shot}.usda")
    if not root or not (root.HasStartTimeCode() and root.HasEndTimeCode()):
        raise SystemExit(f"{P} REFUSED: {shot}'s shot root has no time range. Nothing was changed.")
    cam = (sidecar["shots"].get(shot) or {}).get("active_camera") or ""
    plan.append((shot, float(root.startTimeCode), float(root.endTimeCode), cam))
    print(f"{P} {shot}: frames {root.startTimeCode:g}-{root.endTimeCode:g}, camera {cam or '(first found)'}")
print(f"{P} {len(plan)} stale clip(s) to rebuild")
if not apply:
    print(f"{P} dry run: nothing changed. Add `apply` to rebuild them.")
    raise SystemExit(0)

lock = scene_lock_state(seq_dir)
if lock["access"] != "writable":
    raise SystemExit(f"{P} REFUSED: {seq} is not checked out to this machine ({lock.get('access')}). Nothing was changed.")
backup = new_backup_dir(seq_dir)
for path in [clips_path, *(str(p) for p in scene_manifest_paths(seq_dir))] + \
        [f"{seq_dir}/{s}/clip/{seq}_{s}_clip.usda" for s, *_ in plan]:
    if os.path.isfile(path):
        dest = os.path.join(backup, os.path.relpath(path, seq_dir))
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        shutil.copy2(path, dest)
print(f"{P} backed up to {backup}")

done = []
for shot, start, end, cam in plan:
    try:
        add_shot_clip(scene_root, shot, 0.0, start, end, cam, update_playlist=False)
        done.append(shot)
    except Exception as exc:  # noqa: BLE001 - report and stop: the playlist is rebuilt only over finished clips
        print(f"{P} FAILED on {shot}: {type(exc).__name__}: {exc}")
        break
print(f"{P} rebuilt {len(done)} of {len(plan)} clip(s)")
rebuild_scene_clips(scene_root, order, regenerate_manifest=True)
print(f"{P} playlist + manifest rebuilt ({len(order)} shots, same order)")

after = sync_deps.compute(stage)
left = {}
for p in after["problems"]:
    left[p.get("code")] = left.get(p.get("code"), 0) + 1
print(f"{P} problems now: {left or 'none'}")
