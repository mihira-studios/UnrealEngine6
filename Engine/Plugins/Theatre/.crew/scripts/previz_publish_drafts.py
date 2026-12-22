"""LEAD-RUN. Publish the previz drafts an approvals file approves (flatten_assembly -> publish_assembly, next numbered
version). DRY RUN unless --apply. Changes no scene. Logic: theatre_py utils.previz_golive.publish_approved_drafts.

Refuses (with --apply): an Unreal editor / Theatre process running; the versioned previz layout off; per draft: a
draft edited since approval (content hash), a managed assembly (.theatre_sync), the un-adopted legacy v000 trap.
A draft already published from the same content is skipped ("already").

  set THEATRE_PY_API=C:\\dev\\python
  C:\\Python\\Python313\\python.exe previz_publish_drafts.py --approvals C:/scratch/previz_golive/approvals.json
        [--projects-root C:/projects] [--only cor/props/street_seg ...] [--out C:/scratch/previz_golive] [--apply]
"""
from __future__ import annotations

import argparse
import datetime
import json
import os
import sys


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--approvals", required=True)
    ap.add_argument("--projects-root", default="C:/projects")
    ap.add_argument("--only", nargs="*", default=None, help="restrict to these draft keys ({proj}/{type}/{asset})")
    ap.add_argument("--out", default="C:/scratch/previz_golive")
    ap.add_argument("--apply", action="store_true", help="write; without it nothing is written anywhere but --out")
    args = ap.parse_args()
    api = os.environ.setdefault("THEATRE_PY_API", r"C:\dev\python")
    if api not in sys.path:
        sys.path.append(api)
    from theatre_py.python.utils import previz_golive

    with open(args.approvals, encoding="utf-8") as fh:
        approvals = json.load(fh)
    try:
        result = previz_golive.publish_approved_drafts(args.projects_root, approvals, apply=args.apply,
                                                       only=set(args.only) if args.only else None)
    except previz_golive.GoLiveRefused as exc:
        print(f"REFUSED: {exc}", file=sys.stderr)
        return 3
    stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    os.makedirs(args.out, exist_ok=True)
    path = os.path.join(args.out, f"publish_{'apply' if args.apply else 'dryrun'}_{stamp}.json")
    with open(path, "w", encoding="utf-8", newline="\n") as fh:
        json.dump(result, fh, indent=2, default=str)
    for line in result["blocked"]:
        print(f"BLOCKED: {line}")
    counts: dict = {}
    for row in result["drafts"]:
        counts[row["status"]] = counts.get(row["status"], 0) + 1
        if row["status"] in ("refused", "failed"):
            print(f"{row['status'].upper()} {row['draft']}: {row['reason']}")
    print(f"{'APPLIED' if args.apply else 'DRY RUN'}: {counts}; not approved but named by --only: "
          f"{result['not_approved']}; report {path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
