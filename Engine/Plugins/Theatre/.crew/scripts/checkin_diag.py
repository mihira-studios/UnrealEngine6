"""READ-ONLY, inside Theatre on the machine that holds the scene: why a check-in is refused, grouped (doc 115 s.31).

Writes nothing. Prints one block per problem kind instead of 600 lines:
  * every draft still placed: WHICH LAYER places it (master = publish_scene_drafts can move it; a shot layer = it cannot)
    and what plan_scene_drafts says about it;
  * every "missing" file, grouped by the file that names it and by shot folder, and whether the same take exists
    under ANOTHER shot folder (a renamed shot) or nowhere (deleted / never synced);
  * whether master / any layer has unsaved edits (the check reads the files on disk, not the editor's memory).

  py "<path to this file>" "<scene usda path>"
"""
import collections
import os
import sys

from pxr import Sdf

from theatre_py.python.utils import sync_deps
from theatre_py.python.utils.scene_format import find_sequence_dir

stage = sys.argv[1]
seq_dir = str(find_sequence_dir(stage)).replace("\\", "/")
seq = os.path.basename(seq_dir)
P = "[checkin_diag]"

print(f"{P} sequence {seq_dir}")
shots = sorted(e for e in os.listdir(seq_dir) if os.path.isdir(os.path.join(seq_dir, e)) and not e.startswith("."))
print(f"{P} folders: {shots}")

dirty = [lay.identifier for lay in Sdf.Layer.GetLoadedLayers()
         if lay.dirty and not lay.anonymous and lay.realPath.replace("\\", "/").startswith(seq_dir)]
print(f"{P} UNSAVED layers in this sequence ({len(dirty)}): {dirty[:10]}")

report = sync_deps.compute(stage)
problems = report.get("problems", [])
by_code = collections.Counter(p.get("code") for p in problems)
print(f"{P} problems by kind: {dict(by_code)}  complete={report.get('complete')}")

# --- drafts
for p in problems:
    if p.get("code") == "draft":
        print(f"{P} DRAFT {p.get('path')}\n{P}     placed in layers: {sorted(p.get('layers') or [])}\n"
              f"{P}     prims: {sorted(p.get('prims') or [])[:6]}{' ...' if len(p.get('prims') or []) > 6 else ''}")
try:
    from theatre_py.python.querylib.plan_scene_drafts import plan_scene_drafts

    plan = plan_scene_drafts(stage)
    for line in plan["summary"]:
        print(f"{P} plan: {line}")
    for d in plan["drafts"]:
        if d.get("outside_master"):
            print(f"{P} plan: {d['asset_name']} ALSO placed outside master: {d['outside_master']}")
except Exception as exc:  # noqa: BLE001
    print(f"{P} plan_scene_drafts failed: {type(exc).__name__}: {exc}")

# --- missing
missing = [p for p in problems if p.get("code") == "missing"]
by_origin = collections.Counter()
by_shot = collections.Counter()
elsewhere = collections.Counter()
nowhere = []
for p in missing:
    for o in p.get("from") or []:
        by_origin[o] += 1
    path = str(p.get("path")).replace("\\", "/")
    rel = path[len(seq_dir):].lstrip("/") if path.startswith(seq_dir) else path
    head, _, tail = rel.partition("/")
    by_shot[head] += 1
    found = [s for s in shots if s != head and tail and os.path.exists(os.path.join(seq_dir, s, tail))]
    if found:
        elsewhere[f"{head} -> {found[0]}"] += 1
    else:
        nowhere.append(rel)
print(f"{P} MISSING: {len(missing)}")
print(f"{P}   named by (file: count): {dict(by_origin.most_common())}")
stale_shots = sorted({o.split("/")[0] for o in by_origin if "/clip/" in o})
print(f"{P}   SHOTS WITH A STALE CLIP ({len(stale_shots)}; enter each, then go back to the scene view): {stale_shots}")
other = sorted(o for o in by_origin if "/clip/" not in o)
if other:
    print(f"{P}   NOT a clip (entering / leaving a shot will NOT fix these): {other}")
print(f"{P}   under folder (count): {dict(by_shot)}")
print(f"{P}   same file exists under another shot folder: {dict(elsewhere)}")
print(f"{P}   exists nowhere ({len(nowhere)}), first 8: {nowhere[:8]}")

for code in sorted(set(by_code) - {"draft", "missing"}):
    rows = [p for p in problems if p.get("code") == code]
    print(f"{P} {code.upper()} ({len(rows)}), first 5:")
    for p in rows[:5]:
        print(f"{P}     {p.get('path')} - {p.get('message')}")
