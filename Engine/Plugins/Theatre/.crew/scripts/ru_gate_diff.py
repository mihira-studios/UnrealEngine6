# Run-up groundwork (2026-10-13): GenAnim gate regression guard. Read-only. Run AFTER the gate bake (RUNSHEET block + LegacyRange 1).
#   UE console:  py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/ru_gate_diff.py"
#
# This work must not change GenAnim output at all, so the gate's per-step root CSV must be BYTE-IDENTICAL to the reference bake
# (md5 a0384c7a, the post-stop-creep gate of 2026-10-13 10:25, scaler_1 genAnim_9d16accf). The gate CSV is picked as the newest
# bake-*.csv whose step-0 row is the gate's (a Route bake run later writes its own CSV, with another start).
# Log expectations for the gate bake: BEGIN "state FRESH" (the take was baked under this same GenAnim fingerprint - this work changes
# nothing in it), no "out of date" line, root determinism PASS, READBACK PASS, END OK.
import glob, hashlib, os
import unreal

TAKE = "/world/sc_02/takes/scaler_1/genAnim_9d16accf"
REF_MD5 = "a0384c7a"
REFS = [
    r"C:\Users\MUKUND~2.MVL\AppData\Local\Temp\claude\C--dev-UnrealEngine-Engine-Plugins-Theatre\cfe50343-28cd-4380-a2dd-675e2edcb4ef\scratchpad\runup_base\gate_a0384c7a.csv",
    "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/runup_gate_reference_a0384c7a.csv",
]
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
if not ref_md5.startswith(REF_MD5):
    raise SystemExit("the reference CSV is not the a0384c7a gate bake - refusing to compare")
ref_lines = ref_bytes.decode().splitlines()

folder = os.path.join(unreal.Paths.project_saved_dir(), "TheatreGenAnim", "bake")
gate = None
for p in sorted(glob.glob(os.path.join(folder, "bake-*.csv")), key=os.path.getmtime, reverse=True):
    with open(p, "rb") as fh:
        head = fh.read(400).decode(errors="replace").splitlines()
    if len(head) > 1 and len(ref_lines) > 1 and head[1] == ref_lines[1]:
        gate = p
        break
print("=== CSV (root per step)")
if not gate:
    verdict("found a gate bake CSV (step-0 row = the gate's)", False, folder)
else:
    new_bytes, new_md5 = read(gate)
    print("  reference", ref_md5[:8], "| newest gate CSV", os.path.basename(gate), new_md5[:8])
    verdict("gate CSV byte-identical to a0384c7a", new_md5 == ref_md5, "md5 " + new_md5[:8])
    if new_md5 != ref_md5:
        new_lines = new_bytes.decode().splitlines()
        for i in range(min(len(ref_lines), len(new_lines))):
            if ref_lines[i] != new_lines[i]:
                print("  first differing row (step %d):" % (i - 1))
                print("    reference:", ref_lines[i])
                print("    newest:   ", new_lines[i])
                break
        print("  rows: reference %d, newest %d" % (len(ref_lines) - 1, len(new_lines) - 1))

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
    begin = sec[0].split("LogTheatreGenAnimBake: ")[-1]
    print("   ", begin[:200])
    verdict("BEGIN state FRESH (same GenAnim fingerprint as the 10:25 bake)", "| state FRESH |" in begin)
    verdict("no 'out of date' line", not any("out of date:" in line for line in sec[:4]))
    verdict("root determinism PASS", any("root determinism PASS" in line for line in sec))
    verdict("READBACK PASS", any("=== READBACK PASS" in line for line in sec))
    verdict("=== GenAnim.Bake END OK", any("=== GenAnim.Bake END OK" in line for line in sec))
print("=== OVERALL", "PASS" if ok else "FAIL")
