"""Undo one wrong token from a hand search-and-replace of a scene folder.

Case: gen63 sc03 copied to sc09 by replacing every "sc03" in file contents and names. "sc03" was also part
of an ASSET name (uh60_blackhawk_sc03, a published previz assembly), so master now pins an asset that does not
exist (uh60_blackhawk_sc09) and the helicopter's route takes no longer match its prim.

Puts <wrong> back to <right> inside text USD / JSON files and in file and folder names, under one scene folder.
Never touches .theatre_sync / .theatre_backup. Binary files (.usdc, .uasset, ...) that contain the token are
listed, never edited. Dry run by default; "apply" copies every changed file to <seq>/.theatre_backup/<UTC>_token_revert/ first.

    python scene_token_revert.py C:/projects/gen63/publish/sequences/sc09 uh60_blackhawk_sc09 uh60_blackhawk_sc03
    python scene_token_revert.py C:/projects/gen63/publish/sequences/sc09 uh60_blackhawk_sc09 uh60_blackhawk_sc03 apply
"""

import os
import shutil
import sys
import time

TEXT = {".usda", ".json", ".txt", ".ini"}
SKIP_DIRS = {".theatre_sync", ".theatre_backup"}


def main(seq, wrong, right, apply):
    seq = os.path.abspath(seq)
    wb, rb = wrong.encode(), right.encode()
    edits, binaries, renames = [], [], []
    for root, dirs, files in os.walk(seq, topdown=True):
        dirs[:] = [d for d in dirs if d not in SKIP_DIRS]
        for d in dirs:
            if wrong in d:
                renames.append(os.path.join(root, d))
        for f in files:
            p = os.path.join(root, f)
            if wrong in f:
                renames.append(p)
            with open(p, "rb") as fh:
                data = fh.read()
            if wb in data:
                (edits if os.path.splitext(f)[1].lower() in TEXT else binaries).append((p, data.count(wb)))

    for p, n in edits:
        print(f"edit   {n:4d}x  {os.path.relpath(p, seq)}")
    for p in renames:
        print(f"rename        {os.path.relpath(p, seq)}")
    for p, n in binaries:
        print(f"BINARY {n:4d}x  {os.path.relpath(p, seq)}  (not edited: tell the lead)")
    print(f"{len(edits)} file(s) to edit, {len(renames)} name(s) to change, {len(binaries)} binary file(s) listed")
    if not apply:
        print("dry run: nothing changed. Add 'apply' to do it (Theatre must be closed).")
        return 0

    backup = os.path.join(seq, ".theatre_backup", time.strftime("%Y%m%dT%H%M%SZ", time.gmtime()) + "_token_revert")
    for p, _ in edits:
        dst = os.path.join(backup, os.path.relpath(p, seq))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copy2(p, dst)
        with open(p, "rb") as fh:
            data = fh.read()
        with open(p, "wb") as fh:
            fh.write(data.replace(wb, rb))
    # deepest first, so a renamed folder never invalidates a path still to rename
    for p in sorted(renames, key=lambda x: x.count(os.sep), reverse=True):
        head, tail = os.path.split(p)
        target = os.path.join(head, tail.replace(wrong, right))
        if os.path.exists(target):
            print(f"REFUSED rename, target exists: {os.path.relpath(target, seq)}")
            continue
        os.rename(p, target)
    print(f"done; edited files backed up under {backup}")
    return 0


if __name__ == "__main__":
    a = sys.argv[1:]
    if len(a) not in (3, 4) or (len(a) == 4 and a[3] != "apply"):
        sys.exit(__doc__)
    sys.exit(main(a[0], a[1], a[2], len(a) == 4))
