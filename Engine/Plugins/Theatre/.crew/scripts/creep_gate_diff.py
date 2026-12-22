# Stop-creep fix, GenAnim gate regression guard (2026-10-13). Read-only. Run AFTER the gate bake (RUNSHEET block 1 + LegacyRange 1).
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/creep_gate_diff.py"
#
# Compares the newest per-step bake CSV (Saved/TheatreGenAnim/bake/bake-*.csv) with the pre-fix gate CSV (md5 5ec6733d, bake of
# 2026-10-12 16:54, scaler_1 genAnim_9d16accf) and reads the gate bake's lines from the editor log.
#
# EXPECTED: every CSV row up to step 703 is byte-identical. The first difference is step 704 (t=9.778 s) - the first step where the
# OLD stop ramp into m004 (the take's first STOP) limited the speed below the 200 cm/s cruise (199.67 cm/s); the new ramp ends on the
# mark, so it binds a step later. Accepted range for the first difference: steps 704..894 (894 = where the old run fired m004 by
# STALL). Earlier than 704 = something before the first STOP's approach changed (the m002 / m003 PASS legs) -> FAIL. Later than 894 or
# no difference = the fix is not in this build -> FAIL.
# Log expectations: m002 / m003 PASS arrive exactly as before (4.361 s / 9.569 s); m004 STOP and the m005 GOAL within 2 frames of their
# predictions (they were +43.34 / +42.99); no "reached by STALL" line; determinism PASS; READBACK PASS; END OK.
import csv, glob, hashlib, io, os, re
import unreal

TAKE = "/world/sc_02/takes/scaler_1/genAnim_9d16accf"
REF_MD5 = "5ec6733d"
REFS = [
    r"C:\Users\MUKUND~2.MVL\AppData\Local\Temp\claude\C--dev-UnrealEngine-Engine-Plugins-Theatre\cfe50343-28cd-4380-a2dd-675e2edcb4ef\scratchpad\creep_base\gate_reference.csv",
    "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/creep_gate_reference.csv",
]
FIRST_EXPECTED, FIRST_MIN, FIRST_MAX = 704, 704, 894
PASS_ARRIVE = {"m002": 4.361, "m003": 9.569}
FRAME = 1.0 / 24.0
ok = True


def verdict(label, good, detail=""):
    global ok
    ok &= bool(good)
    print(("  PASS  " if good else "  FAIL  ") + label + (("  | " + detail) if detail else ""))


def read(path):
    with open(path, "rb") as fh:
        data = fh.read()
    return data, hashlib.md5(data).hexdigest()


ref_path = next((p for p in REFS if os.path.exists(p)), None)
if not ref_path:
    raise SystemExit("no reference CSV found at " + " or ".join(REFS))
ref_bytes, ref_md5 = read(ref_path)
print("reference", ref_path, ref_md5[:8])
if not ref_md5.startswith(REF_MD5):
    raise SystemExit("the reference CSV is not the 5ec6733d gate bake - refusing to compare")

folder = os.path.join(unreal.Paths.project_saved_dir(), "TheatreGenAnim", "bake")
csvs = sorted(glob.glob(os.path.join(folder, "bake-*.csv")), key=os.path.getmtime)
if not csvs:
    raise SystemExit("no bake CSV in " + folder)
new_path = csvs[-1]
new_bytes, new_md5 = read(new_path)
print("newest  ", os.path.basename(new_path), new_md5[:8])

print("=== CSV (root per step)")
ref_rows = list(csv.reader(io.StringIO(ref_bytes.decode())))
new_rows = list(csv.reader(io.StringIO(new_bytes.decode())))
verdict("same header", ref_rows[0] == new_rows[0])
first = None
for i in range(1, min(len(ref_rows), len(new_rows))):
    if ref_rows[i] != new_rows[i]:
        first = i
        break
if first is None and len(ref_rows) != len(new_rows):
    first = min(len(ref_rows), len(new_rows))
if first is None:
    verdict("the newest CSV differs from the gate reference", False, "IDENTICAL (md5 %s) - the fix is not in this build, or the newest CSV is not the gate bake" % new_md5[:8])
else:
    r = ref_rows[first] if first < len(ref_rows) else None
    n = new_rows[first] if first < len(new_rows) else None
    step = first - 1  # data row i is step i - 1 (row 0 is the header)
    print("  first differing row: step %d t=%.5fs" % (step, step / 72.0))
    print("    reference:", ",".join(r) if r else "(ended)")
    print("    newest:   ", ",".join(n) if n else "(ended)")
    verdict("rows 0..%d byte-identical, first difference in the approach to the first STOP (steps %d..%d, expected exactly %d)"
            % (step - 1, FIRST_MIN, FIRST_MAX, FIRST_EXPECTED), FIRST_MIN <= step <= FIRST_MAX,
            "step %d%s" % (step, " (exactly as expected)" if step == FIRST_EXPECTED else ""))
print("  rows: reference %d, newest %d (the run is shorter now: the stop no longer creeps)" % (len(ref_rows) - 1, len(new_rows) - 1))

print("=== log (the last gate bake)")
unreal.SystemLibrary.execute_console_command(None, "FLUSHLOG")
logs = glob.glob(os.path.join(unreal.Paths.project_log_dir(), "*.log"))
with open(max(logs, key=os.path.getmtime), encoding="utf-8", errors="replace") as fh:
    lines = fh.read().splitlines()
start = None
for i, line in enumerate(lines):
    if "LogTheatreGenAnimBake" in line and ("=== GenAnim.Bake BEGIN " + TAKE + " ") in line:
        start = i
if start is None:
    verdict("found the gate's '=== GenAnim.Bake BEGIN' in the log", False)
else:
    sec = []
    for line in lines[start:]:
        sec.append(line)
        if "LogTheatreGenAnimBake" in line and "=== GenAnim.Bake END" in line:
            break
    marks = {}
    for line in sec:
        body = line.split("LogTheatreGenAnimBake: ")[-1].strip()
        if "[creep-probe]" in line or "reached by STALL" in line or "GOALTIMING" in line or "root determinism" in line or "=== READBACK" in line:
            print("   ", body[:220])
        m = re.search(r"mark (m\d+) (START|PASS|STOP|GOAL): arrive ([\d.]+)s \(predicted ([\d.]+)s, ([-+\d.]+) frames\) leave ([\d.]+)s \(predicted ([\d.]+)s, ([-+\d.]+) frames\)", line)
        if m:
            marks[m.group(1)] = dict(kind=m.group(2), arrive=float(m.group(3)), pred=float(m.group(4)), d=float(m.group(5)),
                                     leave=float(m.group(6)), lpred=float(m.group(7)), ld=float(m.group(8)))
    print("  arrive per mark:")
    for name in sorted(marks):
        k = marks[name]
        print("    %s %-5s arrive %.3fs (predicted %.3fs, %+.2f frames)  leave %.3fs (predicted %.3fs, %+.2f frames)"
              % (name, k["kind"], k["arrive"], k["pred"], k["d"], k["leave"], k["lpred"], k["ld"]))
    for name, want in PASS_ARRIVE.items():
        got = marks.get(name, {}).get("arrive")
        verdict("%s PASS arrive unchanged (%.3fs)" % (name, want), got is not None and abs(got - want) < 1e-6, "got %s" % got)
    for name in ("m004", "m005"):
        k = marks.get(name)
        verdict("%s arrive within 2 frames of its prediction" % name, k is not None and abs(k["d"]) <= 2.0, "%+.2f frames" % k["d"] if k else "no line")
    k = marks.get("m004")
    if k:
        verdict("m004 held its planned 1.0 s (leave - arrive within one frame)", abs((k["leave"] - k["arrive"]) - (k["lpred"] - k["pred"])) <= FRAME + 1e-6,
                "held %.3fs, planned %.3fs" % (k["leave"] - k["arrive"], k["lpred"] - k["pred"]))
    verdict("no mark reached by STALL", not any("reached by STALL" in line for line in sec))
    verdict("root determinism PASS", any("root determinism PASS" in line for line in sec))
    verdict("READBACK PASS", any("=== READBACK PASS" in line for line in sec))
    verdict("=== GenAnim.Bake END OK", any("=== GenAnim.Bake END OK" in line for line in sec))
print("=== OVERALL", "PASS" if ok else "FAIL")
print("new gate md5 (record it if the lead accepts):", new_md5[:8])
