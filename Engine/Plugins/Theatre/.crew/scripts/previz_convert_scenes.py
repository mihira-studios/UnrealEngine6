"""LEAD-RUN. Convert scenes for show sync: the previz layout upgrade (legacy dprims / v000) + moving draft placements
onto their published versions (stagelib.promote_draft_placements), then re-classify. DRY RUN unless --apply.
Logic: theatre_py utils.previz_golive.convert_scenes / repoint_catalog_copies.

Refuses (with --apply): an Unreal editor / Theatre process running; the versioned previz layout off; per scene: a
managed scene (.theatre_sync), a master with unsaved changes. Backs master's file up to
{seq}/.theatre_backup/<UTC>-golive/ before writing (and the two handlers take their own backups too).

--catalog also re-points LOCAL catalog copies (outside_unit under {root}/{proj}/publish/) at the store, only where
every file hashes identical to its store twin (repoint_catalog_copies; its own backup, verified, restored on failure).

  set THEATRE_PY_API=C:\\dev\\python
  set PROJECTS_ROOT_DIR=T:
  C:\\Python\\Python313\\python.exe previz_convert_scenes.py cor/sc_01 gen63/sc02 [--projects-root C:/projects]
        [--catalog] [--out C:/scratch/previz_golive] [--apply]
"""
from __future__ import annotations

import argparse
import datetime
import json
import os
import sys


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("scenes", nargs="+", help="{proj}/{seq}, e.g. cor/sc_01")
    ap.add_argument("--projects-root", default="C:/projects")
    ap.add_argument("--catalog", action="store_true", help="also re-point identical local catalog copies at the store")
    ap.add_argument("--skip-previz", action="store_true", help="only the catalog step (with --catalog)")
    ap.add_argument("--out", default="C:/scratch/previz_golive")
    ap.add_argument("--apply", action="store_true", help="write; without it nothing is written anywhere but --out")
    args = ap.parse_args()
    api = os.environ.setdefault("THEATRE_PY_API", r"C:\dev\python")
    if api not in sys.path:
        sys.path.append(api)
    from theatre_py.python.utils import previz_golive

    seq_dirs = []
    for name in args.scenes:
        proj, _, seq = name.partition("/")
        seq_dir = os.path.join(args.projects_root, proj, "publish", "sequences", seq)
        if not proj or not seq or not os.path.isdir(seq_dir):
            print(f"no sequence {name} under {args.projects_root}", file=sys.stderr)
            return 2
        seq_dirs.append(seq_dir)

    result = {"apply": args.apply}
    try:
        if not args.skip_previz:
            result["convert"] = previz_golive.convert_scenes(seq_dirs, apply=args.apply)
        if args.catalog:
            result["catalog"] = [previz_golive.repoint_catalog_copies(d, args.projects_root, apply=args.apply)
                                 for d in seq_dirs]
    except previz_golive.GoLiveRefused as exc:
        print(f"REFUSED: {exc}", file=sys.stderr)
        return 3
    stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    os.makedirs(args.out, exist_ok=True)
    path = os.path.join(args.out, f"convert_{'apply' if args.apply else 'dryrun'}_{stamp}.json")
    with open(path, "w", encoding="utf-8", newline="\n") as fh:
        json.dump(result, fh, indent=2, default=str)
    for line in result.get("convert", {}).get("blocked", []):
        print(f"BLOCKED: {line}")
    for row in result.get("convert", {}).get("scenes", []):
        drafts = row.get("drafts", {})
        ready = sum(1 for d in drafts.values() if d.get("ready"))
        print(f"{row['scene']}: {row['status']} {row.get('reason') or ''} drafts {ready}/{len(drafts)} promotable; "
              f"remaining {row.get('remaining_by_kind', row.get('problems_by_kind'))}")
    for row in result.get("catalog", []):
        ok = sum(1 for c in row["candidates"] if c["identical"] and not c["reason"])
        print(f"{row['scene']} catalog: {row['status']} {ok}/{len(row['candidates'])} identical copies "
              f"{row.get('reason') or ''}")
    print(f"{'APPLIED' if args.apply else 'DRY RUN'}; report {path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
