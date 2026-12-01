"""LEAD-RUN test setup for the previz "vNNN is available" notice (TheatrePrevizPins, doc 113 section 4).

Makes the draft of ONE published assembly different from its newest version (stamps the draft layer's `documentation`
with a test note: no geometry changes) and writes an approvals file that approves exactly that draft at its new
content hash. Publishing it with previz_publish_drafts.py then makes the next version (e.g. v002) on this machine
only, so a scene pinned at v001 offers "... v002 is available" when it opens. DRY RUN unless --apply.

  C:\\Python\\Python313\\python.exe previz_pins_notice_setup.py gen63/props/suv_fullsize_yfwd [--apply]
        [--projects-root C:/projects] [--out C:/scratch/previz_golive]
"""
from __future__ import annotations

import argparse
import datetime
import json
import os
import sys


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("draft", help="{proj}/{type}/{asset}, e.g. gen63/props/suv_fullsize_yfwd")
    ap.add_argument("--projects-root", default="C:/projects")
    ap.add_argument("--out", default="C:/scratch/previz_golive")
    ap.add_argument("--apply", action="store_true", help="stamp the draft and write the approvals file")
    args = ap.parse_args()
    api = os.environ.setdefault("THEATRE_PY_API", r"C:\dev\python")
    if api not in sys.path:
        sys.path.append(api)
    from pxr import Sdf

    from theatre_py.python.utils.sync_readiness import draft_content_digest, draft_paths

    paths = draft_paths(args.projects_root, args.draft)
    draft = paths["draft"]
    if not os.path.isfile(draft):
        print(f"REFUSED: no draft at {draft}", file=sys.stderr)
        return 2
    stamp = f"previz pins notice test {datetime.datetime.now(datetime.timezone.utc):%Y-%m-%dT%H:%M:%SZ}"
    approvals_path = os.path.join(args.out, "approvals_pins_notice.json")
    if not args.apply:
        print(f"DRY RUN: would stamp {draft} documentation = {stamp!r} and write {approvals_path}")
        return 0
    layer = Sdf.Layer.FindOrOpen(draft)
    layer.documentation = stamp
    if not layer.Save():
        print(f"FAILED: could not save {draft}", file=sys.stderr)
        return 1
    digest = draft_content_digest(draft)
    os.makedirs(args.out, exist_ok=True)
    approvals = {"format": 1, "how": "previz_pins_notice_setup.py: one draft, approved at its stamped content",
                 "scenes": [], "drafts": [{"draft": args.draft, "approve": True, "content_hash": digest}]}
    with open(approvals_path, "w", encoding="utf-8") as fh:
        json.dump(approvals, fh, indent=2)
        fh.write("\n")
    print(f"stamped {draft}; approved {args.draft} at {digest[:16]}; approvals: {approvals_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
