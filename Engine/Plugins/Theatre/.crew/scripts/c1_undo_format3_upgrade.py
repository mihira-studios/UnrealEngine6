"""Roll a sequence that was upgraded to scene format 3 (slices C1 / C2) back to format 2. Run it with the editor CLOSED:
the editor keeps master open in memory and would not see the change.

What it does (prints the plan; changes nothing without --apply):
  * master/{seq}_master.usda: its stamp `"theatre:sceneFormat" = 3` becomes `= 2` IN PLACE. Nothing else in master
    changes, so work saved into master after the upgrade (assets, the light rig, transforms) is kept. (Before
    2026-11-19 this script copied the pre-upgrade master back from the backup, which lost that work and, for a
    sequence upgraded 1 -> 2 -> 3 in one go, put back a format-1 master over format-2 shots.)
  * {seq}_theatre.usda (the scene data): MOVED, never deleted, to {seq}/.theatre_backup/<UTC>_rollback/, so every
    timeline save made at format 3 stays on disk. If the upgrade found a sidecar already there (its backup holds one),
    that copy is put back.
Take files are never touched. The timeline at format 2 comes from this machine's scene uasset, which every format-3
save refreshed after writing USD (slice C2) - except while a save reported "uasset refresh held" (this machine held
older-Theatre data it never imported) or "not refreshed": those saves exist only in the moved sidecar.

Pair it with `c1_enable_format3.py --revert` (theatre_py back to format 2), or the scene opens READ-ONLY as newer.

    C:\\Python\\Python313\\python C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/c1_undo_format3_upgrade.py C:/projects/cor/publish/sequences/sc_02
    ... same line + --apply
"""
from __future__ import annotations

import argparse
import datetime
import re
import shutil
import sys
from pathlib import Path

STAMP = re.compile(r'"theatre:sceneFormat"\s*=\s*(\d+)')
STAMP_3 = re.compile(r'("theatre:sceneFormat"\s*=\s*)3\b')


def stamp_of(usda: Path) -> int:
    """master's scene-format stamp read from the .usda text; 1 when absent (legacy)."""
    match = STAMP.search(usda.read_text(encoding="utf-8", errors="replace"))
    return int(match.group(1)) if match else 1


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("sequence_dir")
    parser.add_argument("--apply", action="store_true", help="do it (default: print the plan only)")
    args = parser.parse_args(argv)

    seq = Path(args.sequence_dir).resolve()
    master = seq / "master" / f"{seq.name}_master.usda"
    sidecar = seq / f"{seq.name}_theatre.usda"
    if not master.is_file():
        sys.exit(f"REFUSED: {seq} is not a sequence directory (no {master.name} under master/).")
    raw = master.read_bytes()
    text = raw.decode("utf-8", errors="strict")
    if stamp_of(master) != 3 or len(STAMP_3.findall(text)) != 1:
        sys.exit(f"REFUSED: {master} is stamped {stamp_of(master)}, not exactly once 3. Nothing to undo; nothing changed.")

    # The upgrade's own backup (the newest holding a master stamped below 3) tells whether a sidecar existed before it.
    saved_sidecar = None
    for backup in sorted((seq / ".theatre_backup").glob("*"), reverse=True):
        saved = backup / "master" / master.name
        if saved.is_file() and stamp_of(saved) < 3:
            saved_sidecar = backup / sidecar.name if (backup / sidecar.name).is_file() else None
            break
    stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    keep_dir = seq / ".theatre_backup" / f"{stamp}_rollback"

    print(f"master:  {master}: scene format 3 -> 2 (stamp only; its content is kept)")
    if sidecar.is_file():
        print(f"sidecar: {sidecar}  ->  moved to {keep_dir / sidecar.name} (kept, not deleted)")
    if saved_sidecar is not None:
        print(f"sidecar: {saved_sidecar}  ->  {sidecar} (it existed before the upgrade)")
    if not args.apply:
        print("Plan only. Re-run with --apply (editor closed).")
        return 0

    newline_text = STAMP_3.sub(r"\g<1>2", text, count=1)
    master.write_bytes(newline_text.encode("utf-8"))
    if stamp_of(master) != 2:
        sys.exit(f"FAILED: {master} does not read as format 2 after the edit; check it by hand.")
    if sidecar.is_file():
        keep_dir.mkdir(parents=True, exist_ok=True)
        shutil.move(str(sidecar), str(keep_dir / sidecar.name))
    if saved_sidecar is not None:
        shutil.copy2(saved_sidecar, sidecar)
    print(f"done: {master.name} is stamped {stamp_of(master)}; the format-3 scene data is kept in {keep_dir}.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
