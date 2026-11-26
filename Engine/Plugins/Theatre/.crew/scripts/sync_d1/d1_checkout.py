"""Slice D1 run sheet: fake the launcher's {seq}/.theatre_sync/checkout.json on the SCRATCH copy (Python 3.13).

    python d1_checkout.py other     held by another user (Ada Lovelace on WS-OTHER)
    python d1_checkout.py mine      held by the run sheet's test identity (d1_launch.ps1 -AsMe)
    python d1_checkout.py broken    your lock, broken by an admin
    python d1_checkout.py readonly  a read-only fetch
    python d1_checkout.py clear     remove .theatre_sync/ entirely (unmanaged again)

Writes the canonical bytes the launcher writes (showsync Checkout.to_bytes: sorted keys, no whitespace). Refuses any
directory outside C:/scratch/d1, so it can never touch a real sequence.
"""
from __future__ import annotations

import json
import shutil
import sys
from pathlib import Path

COPY = Path("C:/scratch/d1/cor/publish/sequences/sc_02")
ME = {"sub": "d1-test-user-0001", "machine_id": "D1-TEST-MACHINE", "name": "D1 Tester", "os_user": "d1tester",
      "machine": "D1-WS"}
OTHER = {"sub": "d1-other-user-0002", "machine_id": "D1-OTHER-MACHINE", "name": "Ada Lovelace", "os_user": "ada",
         "machine": "WS-OTHER"}


def record(kind: str) -> dict:
    base = {"format": 1, "unit": "cor/scene/sc_02", "base_version": 7, "acquired_utc": "2026-11-20T09:15:00Z",
            "broken": None}
    if kind == "other":
        return dict(base, state="held", lock_gen=3, holder=OTHER)
    if kind == "mine":
        return dict(base, state="held", lock_gen=4, holder=ME)
    if kind == "broken":
        return dict(base, state="broken", lock_gen=4, holder=ME,
                    broken={"by": "Ada Admin", "reason": "d1 run sheet test", "utc": "2026-11-20T12:00:00Z"})
    if kind == "readonly":
        return dict(base, state="readonly", lock_gen=None, holder=OTHER)
    raise SystemExit(__doc__)


def main() -> None:
    kind = sys.argv[1] if len(sys.argv) > 1 else ""
    if not (COPY / "master" / "sc_02_master.usda").is_file():
        raise SystemExit(f"{COPY} is not there: run d1_setup.py setup first.")
    sync = COPY / ".theatre_sync"
    if kind == "clear":
        if sync.exists():
            shutil.rmtree(sync)
        print(f"removed {sync}: the copy is UNMANAGED")
        return
    rec = record(kind)
    sync.mkdir(exist_ok=True)
    data = json.dumps(rec, sort_keys=True, separators=(",", ":"), ensure_ascii=True).encode("ascii")
    tmp = sync / "checkout.json.tmp"
    tmp.write_bytes(data)
    tmp.replace(sync / "checkout.json")
    print(f"{sync / 'checkout.json'}: {kind} ({rec['state']}, holder {rec['holder']['name'] if rec['holder'] else None})")


if __name__ == "__main__":
    main()
