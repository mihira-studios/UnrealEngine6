"""Slice D1 run sheet, block 9: does VIEWING a read-only scene write any file into its tree?

Run from the editor console (Theatre's Python) or any Python 3:
    py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_tree_hash.py" snapshot
    py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/sync_d1/d1_tree_hash.py" compare
and, editor CLOSED, from PowerShell:
    C:\\Python\\Python313\\python .../d1_tree_hash.py stamp-newer     master stamped scene format 99 (newer than any build)
    C:\\Python\\Python313\\python .../d1_tree_hash.py stamp-restore   master put back byte for byte

snapshot: sha256 + size of every file under the SCRATCH copy of sc_02 -> C:/scratch/d1/cor/d1_tree_before.json.
compare:  the same listing now, against the snapshot: prints `[d1] TREE UNCHANGED (N files)` or `[d1] TREE CHANGED`
          with every added / removed / modified file. `.theatre_sync/` is left out: Theatre's own session files live
          there (session.json, sessions/*.clean, deps.json) and show sync's scan excludes it too (doc 111 section 9.3).
          Everything else counts, `.theatre_backup/` included (a viewer must not write a backup either).

Refuses any directory outside C:/scratch/d1, so it can never touch a real sequence.
"""
from __future__ import annotations

import hashlib
import json
import shutil
import sys
from pathlib import Path

SCRATCH = Path("C:/scratch/d1")
COPY = SCRATCH / "cor" / "publish" / "sequences" / "sc_02"
# Beside the copy (C:/scratch/d1/cor/), outside the sequence folder; `d1_setup.py restore` deletes both with the copy.
SNAPSHOT = SCRATCH / "cor" / "d1_tree_before.json"
MASTER = COPY / "master" / "sc_02_master.usda"
MASTER_BACKUP = SCRATCH / "cor" / "d1_master_before_stamp.usda"
EXCLUDED_TOP = (".theatre_sync",)
NEWER_STAMP = 99


def _inside_scratch(path: Path) -> None:
    resolved = path.resolve()
    if SCRATCH.resolve() not in resolved.parents and resolved != SCRATCH.resolve():
        raise SystemExit(f"[d1] refusing {resolved}: not under {SCRATCH}")


def listing() -> dict:
    _inside_scratch(COPY)
    if not COPY.is_dir():
        raise SystemExit(f"[d1] no scratch copy at {COPY}: run d1_setup.py setup first")
    out = {}
    for path in sorted(COPY.rglob("*")):
        if not path.is_file():
            continue
        rel = path.relative_to(COPY).as_posix()
        if rel.split("/", 1)[0] in EXCLUDED_TOP:
            continue
        data = path.read_bytes()
        out[rel] = {"size": len(data), "sha256": hashlib.sha256(data).hexdigest()}
    return out


def snapshot() -> None:
    files = listing()
    SNAPSHOT.write_text(json.dumps(files, indent=1, sort_keys=True), encoding="utf-8")
    print(f"[d1] snapshot: {len(files)} files under {COPY} -> {SNAPSHOT}")


def compare() -> None:
    if not SNAPSHOT.is_file():
        raise SystemExit(f"[d1] no snapshot at {SNAPSHOT}: run `snapshot` first")
    before = json.loads(SNAPSHOT.read_text(encoding="utf-8"))
    now = listing()
    added = sorted(set(now) - set(before))
    removed = sorted(set(before) - set(now))
    modified = sorted(k for k in set(now) & set(before) if now[k] != before[k])
    if not (added or removed or modified):
        print(f"[d1] TREE UNCHANGED ({len(now)} files)")
        return
    print(f"[d1] TREE CHANGED: {len(added)} added, {len(removed)} removed, {len(modified)} modified")
    for label, names in (("ADDED", added), ("REMOVED", removed), ("MODIFIED", modified)):
        for name in names:
            print(f"[d1]   {label} {name}")


def stamp_newer() -> None:
    _inside_scratch(MASTER)
    from pxr import Sdf  # Theatre's or rez's USD; only this subcommand needs it

    if not MASTER_BACKUP.exists():
        shutil.copy2(MASTER, MASTER_BACKUP)
    layer = Sdf.Layer.FindOrOpen(str(MASTER))
    data = dict(layer.customLayerData)
    data["theatre:sceneFormat"] = NEWER_STAMP
    layer.customLayerData = data
    layer.Save()
    print(f"[d1] {MASTER.name} stamped scene format {NEWER_STAMP} (backup {MASTER_BACKUP})")


def stamp_restore() -> None:
    _inside_scratch(MASTER)
    if not MASTER_BACKUP.exists():
        print("[d1] nothing to restore (no backup: master was never stamped)")
        return
    shutil.copy2(MASTER_BACKUP, MASTER)
    MASTER_BACKUP.unlink()
    print(f"[d1] {MASTER.name} restored byte for byte")


if __name__ == "__main__":
    command = sys.argv[1] if len(sys.argv) > 1 else ""
    actions = {"snapshot": snapshot, "compare": compare, "stamp-newer": stamp_newer, "stamp-restore": stamp_restore}
    if command not in actions:
        raise SystemExit(__doc__)
    actions[command]()
