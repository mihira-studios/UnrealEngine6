# Beat clip list -> Route take out of date (lead ruling 2026-10-13: editing Content/Direction/beat_clips.json makes Route takes
# that baked a clip read out of date). Needs the build with the clip-list fingerprint AND a look-around take baked BY that build
# (run lb_lookaround_bake.py + lb_lookaround_check.py first, on the test shot - test_target.SHOT; enter that shot).
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lb_clips_drift_check.py"
# What it does: Theatre.Route.Take.Refresh + .List (the look-around take must NOT be out of date), then a TEMPORARY edit of
# beat_clips.json (swaps the first two lookAround clips - the default clip changes, a real list change), Refresh + List (the take
# must read SOLVER_DRIFT naming beat_clips.json, NOT "bake code changed"), then restores the file BYTE FOR BYTE (checked by md5)
# and Refresh + List again (back to not out of date). Writes nothing else. A copy of the original is kept next to this script
# while the edit is live (_beat_clips_backup.json) and deleted after the restore; if it is ever left behind, copy it back over
# Content/Direction/beat_clips.json.
import hashlib
import os
import shutil
import sys

sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import importlib  # noqa: E402

import lb_lib  # noqa: E402

importlib.reload(lb_lib)
from lb_lib import *  # noqa: E402,F401,F403

BACKUP = "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/_beat_clips_backup.json"


def take_line(tp):
    """The take's state as Theatre.Route.Take.List prints it now (Refresh first): the text after ' | state '."""
    before = len(log_lines())  # noqa: F405
    console("Theatre.Route.Take.Refresh")  # noqa: F405
    console("Theatre.Route.Take.List")  # noqa: F405
    new = log_lines()[before:]  # noqa: F405
    hits = [line for line in new if "LogTheatreRouteTake" in line and (" " + tp + " | ") in line and " | state " in line]
    return hits[-1].split(" | state ", 1)[1].split(" | active ", 1)[0] if hits else None


def md5(path):
    with open(path, "rb") as fh:
        return hashlib.md5(fh.read()).hexdigest()


def main():
    if os.path.exists(BACKUP):
        print("STOP: %s exists - a previous run did not restore. Copy it over %s, delete it, then re-run." % (BACKUP, CLIPS_JSON))  # noqa: F405
        return
    view = find_take(SIGNATURE)  # noqa: F405
    if not view:
        print("STOP: no look-around take on paler_1 in %s - run lb_lookaround_bake.py first" % SH)  # noqa: F405
        return
    tp = view["take_path"]
    clips = [r.get("clip") for r in (view.get("bake") or {}).get("timings", []) if r.get("clip")]
    fp = (view.get("bake") or {}).get("solver_fingerprint") or ""
    print("take", tp, "| python state", view["state"], "| baked clip", clips[:1], "| record carries the list:", ";beat_clips.json=" in fp)
    ok = verdict("the take baked a clip and is FRESH in Python", bool(clips) and view["state"] == "FRESH")  # noqa: F405
    ok &= verdict("its record carries the clip list (baked by the new build)", ";beat_clips.json=" in fp,  # noqa: F405
                  "re-bake it with lb_lookaround_bake.py on the new build" if ";beat_clips.json=" not in fp else "")
    if not ok:
        print("=== OVERALL FAIL (preconditions)")
        return

    s0 = take_line(tp)
    ok &= verdict("before the edit: not out of date", s0 is not None and not s0.startswith("SOLVER_DRIFT"), str(s0))  # noqa: F405

    original = md5(CLIPS_JSON)  # noqa: F405
    shutil.copyfile(CLIPS_JSON, BACKUP)  # noqa: F405
    try:
        with open(CLIPS_JSON, encoding="utf-8") as fh:  # noqa: F405
            text = fh.read()
        first, second = listed_clips()[:2]  # noqa: F405
        edited = text.replace(first, "\0").replace(second, first).replace("\0", second)
        with open(CLIPS_JSON, "w", encoding="utf-8", newline="") as fh:  # noqa: F405
            fh.write(edited)
        print("  TEMPORARY edit: swapped the first two lookAround clips (%s <-> %s)" % (asset_name(first), asset_name(second)))  # noqa: F405
        s1 = take_line(tp)
        ok &= verdict("after the edit: SOLVER_DRIFT", s1 is not None and s1.startswith("SOLVER_DRIFT"), str(s1))  # noqa: F405
        ok &= verdict("the reason names beat_clips.json as a settings change, not the bake code",  # noqa: F405
                      s1 is not None and "beat_clips.json" in s1 and "bake code changed" not in s1, str(s1))
    finally:
        shutil.copyfile(BACKUP, CLIPS_JSON)  # noqa: F405
        restored = md5(CLIPS_JSON) == original  # noqa: F405
        if restored:
            os.remove(BACKUP)
        ok &= verdict("beat_clips.json restored byte for byte", restored,  # noqa: F405
                      "" if restored else "NOT restored - copy %s over %s" % (BACKUP, CLIPS_JSON))  # noqa: F405
    s2 = take_line(tp)
    ok &= verdict("after the restore: not out of date again", s2 is not None and not s2.startswith("SOLVER_DRIFT"), str(s2))  # noqa: F405
    print("=== OVERALL", "PASS" if ok else "FAIL")


# Never `raise SystemExit` here: in the editor's embedded Python that can take the whole editor down.
main()
