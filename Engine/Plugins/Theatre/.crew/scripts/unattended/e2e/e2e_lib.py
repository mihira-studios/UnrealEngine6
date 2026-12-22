# End-to-end synced-bake check on cor sc_02 sh003 (main agent, 2026-10-25). Shared helpers; never raises SystemExit.
import base64, glob, json, os
import unreal
from scripts.theatre_dispatch import theatre_dispatch

S = "C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda"
SH = "sh003"
NAMES = ["scaler_1", "paler_1", "Bro_1"]  # first = leader
HERE = os.path.dirname(os.path.abspath(__file__))
STATE = os.path.join(HERE, "e2e_state.json")


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


def console(cmd):
    unreal.log("[e2e] console: " + cmd)
    unreal.SystemLibrary.execute_console_command(None, cmd)


def say(msg):
    unreal.log("[e2e] " + msg)


def verdict(label, ok, detail=""):
    unreal.log("[e2e] %s  %s%s" % ("PASS" if ok else "FAIL", label, ("  | " + detail) if detail else ""))
    return ok


def load():
    with open(STATE, encoding="utf-8") as f:
        return json.load(f)


def save(st):
    with open(STATE, "w", encoding="utf-8") as f:
        json.dump(st, f, indent=1)


def take(tp):
    return call("querylib.get_route_take", stage_path=S, shot=SH, take_path=tp)


def log_lines():
    console("FLUSHLOG")
    logs = glob.glob(os.path.join(unreal.Paths.project_log_dir(), "*.log"))
    path = max(logs, key=os.path.getmtime)
    with open(path, encoding="utf-8", errors="replace") as fh:
        return fh.read().splitlines()


def last_bake_section(take_path):
    lines = log_lines()
    start = None
    for i, line in enumerate(lines):
        if "LogTheatreGenAnimBake" in line and ("=== Route.Bake BEGIN " + take_path) in line:
            start = i
    if start is None:
        return []
    out = []
    for line in lines[start:]:
        out.append(line)
        if "LogTheatreGenAnimBake" in line and "=== Route.Bake END" in line:
            break
    return out
