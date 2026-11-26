"""Slice D1 run sheet: what Theatre wrote into the scratch copy's .theatre_sync/, read the way the launcher (E1) will
read it - through showsync's reference readers (Python 3.13, showsync checked out at C:/dev/python/showsync).

    python d1_inspect.py
"""
from __future__ import annotations

import json
import sys
from pathlib import Path

sys.path.insert(0, "C:/dev/python/showsync/src")

from showsync.worktree.deps import read_deps, stale_files  # noqa: E402
from showsync.worktree.session import session_open, session_state  # noqa: E402

COPY = Path("C:/scratch/d1/cor/publish/sequences/sc_02")
sync = COPY / ".theatre_sync"
if not sync.is_dir():
    raise SystemExit(f"{sync} does not exist: the copy is unmanaged.")

for name in ("checkout.json", "session.json"):
    p = sync / name
    print(f"--- {name}: {p.read_text('utf-8') if p.is_file() else '(none)'}")
decision = session_state(COPY)
print(f"--- launcher view: state={decision.state} ({decision.detail}); session_open={session_open(COPY)}")
sessions = sync / "sessions"
for p in sorted(sessions.glob("*")) if sessions.is_dir() else []:
    print(f"--- sessions/{p.name}: {p.read_text('utf-8')}")
report = read_deps(COPY)
if report is None:
    print("--- deps.json: (none)")
else:
    raw = json.loads((sync / "deps.json").read_text("utf-8"))
    print(f"--- deps.json: unit={report.unit} complete={report.complete} files={len(report.files)} deps={len(report.deps)} "
          f"problems={len(report.problems)} unsaved={list(report.unsaved_layers)} refuses_checkin={report.refuses_checkin}")
    for problem in report.problems[:20]:
        print(f"      problem {problem.get('code')}: {problem.get('path')} - {problem.get('message')}")
    print(f"      generated {raw.get('utc')}; stale files now: {stale_files(COPY, report) or 'none'}")
