"""READ-ONLY: which local Theatre scenes are ready to check in to show sync, and what blocks the rest.

Runs theatre_py's own classifier (utils.sync_deps.compute, what Theatre.Sync.Prepare reports) over every sequence of
every project under --projects-root and writes, to --out (never inside the projects root or the store):
  readiness.json   the full census (utils.sync_readiness.census)
  readiness.md     a short summary
  approvals.json   the lead's approval list for the draft publish batch, every row unapproved -- written only when
                   absent or with --new-approvals (an approvals file the lead has edited is never overwritten)

A Python audit hook refuses every write-mode open, mkdir, rename, replace, remove or copy under --projects-root or the
store for the whole run (pxr's C++ writes are not seen by it; this tool calls no Save / Export).

  set THEATRE_PY_API=C:\\dev\\python
  set PROJECTS_ROOT_DIR=T:
  C:\\Python\\Python313\\python.exe sync_readiness.py [--projects-root C:/projects] [--projects cor gen63]
                                                    [--out C:/scratch/previz_golive] [--new-approvals]
"""
from __future__ import annotations

import argparse
import json
import os
import sys

_PROTECTED: list = []


def _protected(path) -> bool:
    try:
        p = os.path.normcase(os.path.abspath(os.fspath(path)))
    except TypeError:
        return False
    return any(p == r or p.startswith(r.rstrip(os.sep) + os.sep) for r in _PROTECTED)


def _audit(event, args):
    if event == "open":
        path, mode = args[0], args[1]
        if isinstance(path, (str, os.PathLike)) and isinstance(mode, str) and any(c in mode for c in "wax+") \
                and _protected(path):
            raise PermissionError(f"sync_readiness is read-only: refused writing {path}")
    elif event in ("os.mkdir", "os.rename", "os.replace", "os.remove", "os.rmdir", "os.unlink", "shutil.copyfile",
                   "shutil.copytree", "shutil.rmtree", "shutil.move", "os.truncate", "os.utime", "os.chmod"):
        for a in args:
            if isinstance(a, (str, os.PathLike)) and _protected(a):
                raise PermissionError(f"sync_readiness is read-only: refused {event} {a}")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--projects-root", default="C:/projects")
    ap.add_argument("--projects", nargs="*", default=None, help="default: every project with publish/sequences")
    ap.add_argument("--out", default="C:/scratch/previz_golive")
    ap.add_argument("--new-approvals", action="store_true", help="overwrite an existing approvals.json")
    args = ap.parse_args()

    store = os.environ.get("PROJECTS_ROOT_DIR")
    if not store:
        print("PROJECTS_ROOT_DIR is not set (the launcher injects it); this script has no default site root.",
              file=sys.stderr)
        return 2
    _PROTECTED.extend(os.path.normcase(os.path.abspath(p)) for p in (args.projects_root, store + os.sep))
    if _protected(args.out):
        print(f"--out must not be inside {args.projects_root} or the store {store}", file=sys.stderr)
        return 2
    sys.addaudithook(_audit)
    api = os.environ.setdefault("THEATRE_PY_API", r"C:\dev\python")
    if api not in sys.path:
        sys.path.append(api)
    from theatre_py.python.utils import sync_readiness

    result = sync_readiness.census(args.projects_root, args.projects, progress=lambda s: print(f"[readiness] {s}"))
    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(args.out, "readiness.json"), "w", encoding="utf-8", newline="\n") as fh:
        json.dump(result, fh, indent=2, sort_keys=True, default=str)
    with open(os.path.join(args.out, "readiness.md"), "w", encoding="utf-8", newline="\n") as fh:
        fh.write(sync_readiness.markdown(result))
    approvals = os.path.join(args.out, "approvals.json")
    if args.new_approvals or not os.path.exists(approvals):
        with open(approvals, "w", encoding="utf-8", newline="\n") as fh:
            json.dump(sync_readiness.approvals_template(result), fh, indent=2)
        print(f"[readiness] wrote {approvals} (nothing approved)")
    else:
        print(f"[readiness] kept the existing {approvals} (--new-approvals replaces it)")
    ready = [s["scene"] for s in result["sequences"] if s.get("ready")]
    print(f"[readiness] {len(ready)} ready / {len(result['sequences'])} sequences; {len(result['drafts'])} drafts "
          f"referenced; report in {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
