"""Slice D1 run sheet, setup and restore (editor CLOSED; plain Python 3.13, no pxr).

    python d1_setup.py setup     copy cor sc_02 to the scratch tree and back up its uasset folder
    python d1_setup.py restore   delete the scratch copy, put the uasset folder back, verify byte-identical

The copy lives at C:/scratch/d1/cor/publish/sequences/sc_02 so its show-sync unit derives as cor/scene/sc_02 (the
{root}/{proj}/publish/sequences/{seq} layout). The real sequence C:/projects/cor/publish/sequences/sc_02 is only READ.

Why the uasset backup: Theatre keys a scene's timeline uasset by sequence NAME only (/Game/sequences/sc_02 in the cor
project), so the copy and the real sc_02 share it. The read-only blocks refuse every uasset write; the backup makes
the "checked out by you" block safe too. Nothing here writes to T:.
"""
from __future__ import annotations

import filecmp
import os
import shutil
import sys
from pathlib import Path

SOURCE = Path("C:/projects/cor/publish/sequences/sc_02")
SCRATCH = Path("C:/scratch/d1")
COPY = SCRATCH / "cor" / "publish" / "sequences" / "sc_02"
UASSETS = Path("C:/deployments/packages/TheatreProjects/cor/Content/sequences/sc_02")
UASSET_BACKUP = SCRATCH / "uasset_backup" / "sc_02"
EXCLUDE = (".theatre_backup", ".theatre_sync", ".orphaned")


def _same_tree(a: Path, b: Path) -> list:
    """Relative paths that differ between two trees (missing on either side or different bytes)."""
    diffs = []
    cmp = filecmp.dircmp(a, b)
    diffs += [str(Path(a, n).relative_to(a)) for n in cmp.left_only + cmp.right_only]
    _, mismatch, errors = filecmp.cmpfiles(a, b, cmp.common_files, shallow=False)
    diffs += mismatch + errors
    for sub in cmp.common_dirs:
        diffs += [f"{sub}/{d}" for d in _same_tree(a / sub, b / sub)]
    return diffs


def setup() -> None:
    if COPY.exists():
        sys.exit(f"{COPY} exists: run 'restore' first (or delete it by hand).")
    if not (SOURCE / "master" / "sc_02_master.usda").is_file():
        sys.exit(f"{SOURCE} is not a sequence.")
    if not UASSETS.is_dir():
        sys.exit(f"{UASSETS} not found: is the cor project at C:/deployments/packages/TheatreProjects/cor?")
    print(f"copying {SOURCE} -> {COPY} (skipping {', '.join(EXCLUDE)}) ...")
    shutil.copytree(SOURCE, COPY, ignore=shutil.ignore_patterns(*EXCLUDE))
    if UASSET_BACKUP.exists():
        sys.exit(f"{UASSET_BACKUP} already exists: an earlier run did not restore. Restore it by hand first.")
    shutil.copytree(UASSETS, UASSET_BACKUP)
    print(f"uasset backup: {UASSETS} -> {UASSET_BACKUP}")
    print("SETUP OK")


def restore() -> None:
    if COPY.exists():
        # The copy holds no junctions or links (copytree copied files), so rmtree stays inside C:/scratch/d1.
        shutil.rmtree(COPY.parents[2])
        print(f"deleted {COPY.parents[2]}")
    if UASSET_BACKUP.is_dir():
        diffs = _same_tree(UASSET_BACKUP, UASSETS) if UASSETS.is_dir() else ["(folder missing)"]
        if diffs:
            print(f"uasset folder changed during the run ({len(diffs)} file(s): {diffs[:5]}): restoring the backup")
            if UASSETS.is_dir():
                shutil.rmtree(UASSETS)
            shutil.copytree(UASSET_BACKUP, UASSETS)
        left = _same_tree(UASSET_BACKUP, UASSETS)
        if left:
            sys.exit(f"RESTORE FAILED: {UASSETS} still differs from the backup: {left[:10]}. Backup kept at {UASSET_BACKUP}.")
        shutil.rmtree(UASSET_BACKUP.parent)
        print("uasset folder identical to the backup; backup removed")
    for leftover in (SOURCE / ".theatre_sync",):
        if leftover.exists():
            print(f"WARNING: {leftover} exists on the REAL sequence - this run sheet never creates it; investigate before deleting.")
    if SCRATCH.exists() and not any(SCRATCH.iterdir()):
        os.rmdir(SCRATCH)
    print("RESTORE OK")


if __name__ == "__main__":
    {"setup": setup, "restore": restore}.get(sys.argv[1] if len(sys.argv) > 1 else "", lambda: sys.exit(__doc__))()
