# B3 neighbour-shot clip-window check (2026-10-12). UE console:
#   py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/b3_clip_snapshot.py"
# First run (BEFORE the extended-range bake): writes a snapshot. Second run (AFTER the bake + Exit Shot): compares and
# prints PASS/FAIL per check. Delete the snapshot file to start over. Read-only on every USD file.
import glob, hashlib, json, os
from pxr import Sdf

SEQ = "C:/projects/cor/publish/sequences/sc_01"
BAKED_SHOT = "sh003"          # the shot whose take is baked with the extended range
SHOT_WINDOW = None            # (start, end) of BAKED_SHOT; None = read it from the shot root layer
SNAP = os.path.join(os.path.dirname(__file__), "b3_clip_snapshot.json")


def md5(p):
    return hashlib.md5(open(p, "rb").read()).hexdigest()[:8]


def clip_range(p):
    lay = Sdf.Layer.OpenAsAnonymous(p)
    ts = []
    lay.Traverse(Sdf.Path.absoluteRootPath, lambda path: ts.extend(lay.ListTimeSamplesForPath(path)) if path.IsPropertyPath() else None)
    return [min(ts), max(ts)] if ts else None


def snapshot():
    out = {"files": {}, "clips": {}, "clip_ranges": {}}
    files = sorted(glob.glob(SEQ + "/*_scene_clips.usda") + glob.glob(SEQ + "/*_scene_manifest.usda") + glob.glob(SEQ + "/*/clip/*_clip.usda"))
    for p in files:
        out["files"][os.path.relpath(p, SEQ).replace("\\", "/")] = md5(p)
    for p in sorted(glob.glob(SEQ + "/*/clip/*_clip.usda")):
        out["clip_ranges"][os.path.relpath(p, SEQ).replace("\\", "/")] = clip_range(p)
    for p in glob.glob(SEQ + "/*_scene_clips.usda"):
        lay = Sdf.Layer.OpenAsAnonymous(p)
        prim = lay.GetPrimAtPath("/world")
        out["clips"][os.path.relpath(p, SEQ)] = repr(prim.GetInfo("clips")) if prim else None
    return out


now = snapshot()
if not os.path.exists(SNAP):
    json.dump(now, open(SNAP, "w"), indent=1)
    print("B3 SNAPSHOT written:", SNAP, "|", len(now["files"]), "files")
    for k, v in now["clip_ranges"].items():
        print("  CLIP", k, "range", v)
else:
    before = json.load(open(SNAP))
    ok_clips = before["clips"] == now["clips"]
    print("B3 CHECK (i) scene clips times/active unchanged:", "PASS" if ok_clips else "FAIL")
    for k in sorted(set(before["files"]) | set(now["files"])):
        b, a = before["files"].get(k), now["files"].get(k)
        mine = ("/" + BAKED_SHOT + "/") in ("/" + k)
        tag = "baked shot (may change)" if mine else ("PASS unchanged" if a == b else "FAIL CHANGED")
        print("  FILE", k, b, "->", a, "|", tag)
    for k, r in now["clip_ranges"].items():
        if ("/" + BAKED_SHOT + "/") in ("/" + k):
            win = SHOT_WINDOW
            if win is None:
                root = Sdf.Layer.OpenAsAnonymous(glob.glob(SEQ + "/" + BAKED_SHOT + "/*_" + BAKED_SHOT + ".usda")[0])
                win = (root.startTimeCode, root.endTimeCode)
            inside = r is not None and r[0] >= win[0] and r[1] <= win[1]
            print("B3 CHECK (ii) baked clip", k, "samples", r, "vs shot window", win, "->", "PASS" if inside else "FAIL (samples outside the shot)")
