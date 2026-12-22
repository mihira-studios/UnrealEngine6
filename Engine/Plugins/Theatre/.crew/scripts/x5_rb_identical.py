# X5 regression (doc 89a 3.6): a Route take with NO traversal must bake identically before and after X5. Read-only.
#   1. (already on disk if rb_playback_bake.py ran before this build) the pre-X5 CSV of the beat-playback take;
#   2. run rb_playback_bake.py on the X5 build and wait for "=== Route.Bake END";
#   3. UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/x5_rb_identical.py"
#
# WHICH TAKE A CSV BELONGS TO comes from the editor logs (Saved/Logs/TheatreEditor*.log, the current log and its backups): every bake
# logs "=== Route.Bake BEGIN <take path> |" and then "per-step trajectory csv -> .../bake-<stamp>.csv". The CSV itself carries no take
# path. (2026-10-13: this used to match "the same take" by the CSV's step-0 row, which a look-around take and the playback take share
# when they start from the same slot - it compared two different takes.)
#
# WHAT IS COMPARED: the NEWEST bake CSV against the most recent OLDER CSV of the SAME take path, row by row on the steps BOTH have. A
# shot whose length changed between the two bakes records a different number of steps (sh002 ended at 1361 for the newer bake): the
# extra rows are reported, not failed. PASS = same header, at least one common step, and every common step's row byte-identical.
#
# Pure functions above main() - pytest: python -m pytest -q ".../.crew/scripts/test_x5_rb_identical.py"
from __future__ import annotations

import glob
import hashlib
import os
import re
import sys
import time

BEGIN_RE = re.compile(r"LogTheatreGenAnimBake: (?:Error: |Warning: )?=== (Route|GenAnim)\.Bake BEGIN (\S+) \|")
CSV_RE = re.compile(r"LogTheatreGenAnimBake:\s+per-step trajectory csv -> .*?(bake-\d{8}-\d{6}\.csv)")


def map_csvs_to_takes(lines):
    """{csv basename: (kind, take path)} from log lines, in order. Only the baker's own lines count (a check script that echoes a bake
    section logs it under LogPython, and must not re-attribute anything)."""
    out = {}
    current = None
    for line in lines:
        m = BEGIN_RE.search(line)
        if m and "LogPython" not in line[: m.start()]:
            current = (m.group(1), m.group(2))
            continue
        m = CSV_RE.search(line)
        if m and current is not None and "LogPython" not in line[: m.start()]:
            out[m.group(1)] = current
    return out


def split_rows(text):
    """(header, {step: row line}) of a per-step CSV; the step is the first column."""
    lines = [ln for ln in text.splitlines() if ln.strip()]
    if not lines:
        return None, {}
    rows = {}
    for ln in lines[1:]:
        rows[ln.split(",", 1)[0]] = ln
    return lines[0], rows


def compare(newer_text, older_text):
    """Row-by-row on the common steps. Returns a dict: ok, why, common, differing (first few steps), only_newer, only_older."""
    h_new, r_new = split_rows(newer_text)
    h_old, r_old = split_rows(older_text)
    if h_new != h_old:
        return {"ok": False, "why": f"headers differ: {h_new!r} vs {h_old!r}", "common": 0, "differing": [], "only_newer": 0, "only_older": 0}
    common = [s for s in r_new if s in r_old]
    differing = [s for s in common if r_new[s] != r_old[s]]
    res = {"common": len(common), "differing": differing[:5], "n_differing": len(differing),
           "only_newer": len(r_new) - len(common), "only_older": len(r_old) - len(common)}
    if not common:
        res.update(ok=False, why="no step in common")
    elif differing:
        res.update(ok=False, why=f"{len(differing)} of {len(common)} common rows differ (first steps {', '.join(differing[:5])})")
    else:
        res.update(ok=True, why=f"all {len(common)} common rows identical")
    return res


def _md5(path):
    with open(path, "rb") as fh:
        return hashlib.md5(fh.read()).hexdigest()


def _read(path):
    with open(path, "r", encoding="utf-8", errors="replace") as fh:
        return fh.read()


def main():
    import unreal

    saved = unreal.Paths.project_saved_dir()
    folder = os.path.join(saved, "TheatreGenAnim", "bake")
    csvs = sorted(glob.glob(os.path.join(folder, "bake-*.csv")), key=os.path.getmtime, reverse=True)
    if not csvs:
        raise SystemExit("no bake CSV in " + folder)
    logs = sorted(glob.glob(os.path.join(saved, "Logs", "TheatreEditor*.log")), key=os.path.getmtime)
    owners = {}
    for log in logs:  # oldest first: a later log's attribution of the same name wins (it cannot repeat in practice - the name is a stamp)
        owners.update(map_csvs_to_takes(_read(log).splitlines()))

    newest = csvs[0]
    name = os.path.basename(newest)
    owner = owners.get(name)
    print("newest:", name, _md5(newest)[:8], time.ctime(os.path.getmtime(newest)), "|", f"{owner[0]} {owner[1]}" if owner else "take UNKNOWN")
    if owner is None:
        print(f"  FAIL  {name} is not in any TheatreEditor*.log under {os.path.join(saved, 'Logs')} - cannot tell which take it is")
        return
    same = [p for p in csvs[1:] if owners.get(os.path.basename(p)) == owner]
    for p in same:
        print("same take:", os.path.basename(p), _md5(p)[:8], time.ctime(os.path.getmtime(p)))
    # Explicit override: py ".../x5_rb_identical.py" bake-<stamp>.csv compares against that CSV whatever take it was (e.g. the playback
    # take re-created by rb_playback_bake.py in another shot - a DIFFERENT take path). Said so on the verdict line.
    forced = None
    if len(sys.argv) > 1 and sys.argv[1].strip():
        forced = os.path.join(folder, os.path.basename(sys.argv[1].strip()))
        if not os.path.isfile(forced):
            print(f"  FAIL  {forced} does not exist")
            return
    if not same and forced is None:
        print(f"  FAIL  no older CSV of {owner[1]} - bake rb_playback_bake.py on the PRE-X5 build first (or keep its CSV and log), then compare")
        first = _read(newest).splitlines()[1:2]
        lookalikes = [p for p in csvs[1:] if _read(p).splitlines()[1:2] == first][:5]
        for p in lookalikes:
            o = owners.get(os.path.basename(p))
            print("  (not compared - a DIFFERENT take from the same start:", os.path.basename(p), f"{o[0]} {o[1]}" if o else "take unknown",
                  "- pass its name as the argument to compare it anyway)")
        return
    ref = forced or same[0]
    if forced is not None and owners.get(os.path.basename(forced)) != owner:
        o = owners.get(os.path.basename(forced))
        print(f"  NOTE  forced reference {os.path.basename(forced)} is {'take ' + o[1] if o else 'an unknown take'}, NOT {owner[1]}")
    res = compare(_read(newest), _read(ref))
    extra = ""
    if res.get("only_newer") or res.get("only_older"):
        extra = f" | rows only in the newer {res['only_newer']}, only in the older {res['only_older']} (the shot length differs - not compared)"
    print(("  PASS  " if res["ok"] else "  FAIL  ") + f"{name} vs {'the FORCED reference' if forced else 'the previous bake of the same take'} ({os.path.basename(ref)}): {res['why']}{extra}"
          " - make sure that previous one was baked BEFORE the X5 build (its time is above)")


if __name__ == "__main__":
    main()
