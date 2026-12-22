# Shared helpers for the Route-bake test scripts (rb_*.py), 2026-10-12. Not run on its own.
# Stage: cor sc_02 <test_target.SHOT> (fair game). Character: paler_1. Never bb3 sq01.
import base64, glob, json, os, re  # noqa: F401 - re is used by the scripts that star-import this
import unreal
from scripts.theatre_dispatch import theatre_dispatch

S = "C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda"
import sys as _sys, importlib as _il  # noqa: E401
_sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import test_target as _tt  # noqa: E402
_il.reload(_tt)
SH = _tt.SHOT  # the test shot: set it in test_target.py
P = "/world/sc_02/chr/paler_1"
SHOT_DIR = os.path.join(os.path.dirname(S), SH)


def _require_entered_shot():
    """Refuse up front when the editor has a different shot entered than test_target.SHOT (2026-10-13: running the sh002
    scripts with sh001 still entered made create_route_take read the take slot through BOTH shots' lay layers and refuse
    it as ORPHANED - confusing, though nothing was written)."""
    try:
        import theatre_py.python.utils.ue_bridge as _ueb
        entered = _ueb.get_current_shot_context().get("shot")
    except Exception as exc:  # no shot entered at all
        # RuntimeError, never SystemExit: SystemExit inside the editor's embedded Python can take the editor down.
        raise RuntimeError("test scripts: enter cor sc_02 %s first (%s)" % (SH, exc))
    if entered != SH:
        raise RuntimeError("test scripts: the editor has shot %r entered but these scripts target %r (test_target.py) - "
                         "enter sc_02 %s first, then run this again. Nothing was done." % (entered, SH, SH))


_require_entered_shot()
FRAME = 1.0 / 24.0


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


def console(cmd):
    unreal.SystemLibrary.execute_console_command(None, cmd)


def kinds(mark):
    return [b.get("kind") for b in mark.get("beats", [])]


def find_take(signature):
    """The character take on paler_1 whose marks' beat kinds equal `signature` (a list per mark), or None."""
    for t in call("querylib.list_route_takes", stage_path=S, shot=SH)["takes"]:
        if t.get("prim_path") != P or t.get("body") != "character":
            continue
        try:
            view = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=t["take_path"])
        except Exception:
            continue  # a take in a hard state is not ours
        if [kinds(m) for m in view.get("marks", [])] == signature:
            return view
    return None


def make_take(stops):
    """A new take on paler_1: START at the character, then one mark per entry of `stops` = (dx, dy, [beat kwargs...])."""
    t = call("animlib.create_route_take", stage_path=S, shot=SH, prim_path=P, save=True)
    tp = t["take_path"]
    x, y, z = t["marks"][0]["location"]
    for dx, dy, beats in stops:
        m = call("animlib.add_route_mark", stage_path=S, shot=SH, take_path=tp, location=[x + dx, y + dy, z])["mark_name"]
        for b in beats:
            call("animlib.add_route_beat", stage_path=S, shot=SH, take_path=tp, mark_name=m, **b)
    return call("querylib.get_route_take", stage_path=S, shot=SH, take_path=tp)


def snapshot_files():
    """{path: (mtime_ns, size)} for every file under the shot folder - what a bake could write."""
    out = {}
    for root, _dirs, files in os.walk(SHOT_DIR):
        for f in files:
            p = os.path.join(root, f).replace("\\", "/")
            st = os.stat(p)
            out[p] = (st.st_mtime_ns, st.st_size)
    return out


def diff_files(before, after):
    added = sorted(set(after) - set(before))
    changed = sorted(p for p in set(after) & set(before) if after[p] != before[p])
    return added, changed


def artifact_dirs():
    """Every Route artifact version folder under the shot (route_<8hex>_vNNN), files or not."""
    return sorted(d.replace("\\", "/") for d in glob.glob(os.path.join(SHOT_DIR, "takes", "*", "route_*", "route_*_v*")))


def log_lines():
    """The editor log's lines (flushed first). The newest *.log in the project's log folder."""
    console("FLUSHLOG")
    logs = glob.glob(os.path.join(unreal.Paths.project_log_dir(), "*.log"))
    path = max(logs, key=os.path.getmtime)
    with open(path, encoding="utf-8", errors="replace") as fh:
        return fh.read().splitlines()


def bake_section(lines, take_path):
    """The lines of the LAST Route bake of take_path: from its BEGIN (or REFUSED) line to its END line (inclusive)."""
    start = None
    # Only the baker's own lines count as BEGIN/END: rb_playback_bake.py's hint ("When '=== Route.Bake END' appears...") is
    # echoed into the log by LogPython and used to end the section early.
    for i, line in enumerate(lines):
        if "LogTheatreGenAnimBake" in line and ("=== Route.Bake BEGIN " + take_path + " ") in line:
            start = i
    if start is None:
        return []
    out = []
    for line in lines[start:]:
        out.append(line)
        if "LogTheatreGenAnimBake" in line and "=== Route.Bake END" in line:
            break
    return out


def delta_deg(a, b):
    return ((b - a + 180.0) % 360.0) - 180.0


def verdict(label, ok, detail=""):
    print(("  PASS  " if ok else "  FAIL  ") + label + (("  | " + detail) if detail else ""))
    return ok
