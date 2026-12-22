# X1 (montage player lift, 2026-10-13): compares the newest spike CSVs with the pre-lift references. Read-only.
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/x1_spike_md5.py"
# References = md5 of the per-step CSVs the passing pre-lift runs wrote (identical across two launches on 2026-10-12):
#   climb  (RUNSHEET 2026-10-12 block 3a, run A)             1dec78cd  montagespike-live-warped-climb_walk_approach-dual-A-*.csv
#   get-up (RUNSHEET 2026-10-12 block 5, G1)                 f96095f2  ragdollspike-probe-manual-*.csv (the newest, ~136 KB)
#   vault  (10-10 15:14, the last vault run before the lift)  bd88776a  montagespike-live-warped-vault_walk_approach-dual-A-*.csv
# A MATCH is byte equality of every recorded number. The vault reference predates later edits to the spike; a MISMATCH there is
# only meaningful against a vault run made on the pre-lift build (see the X1 test list).
#
# player columns (added 2026-10-13, fix 3): the md5 of ONLY the columns the montage player owns or drives - phase, montage position and
# weights, extracted / pre-warp / applied root motion, world delta, actor + root transform, speed (LIFT_COLS). The other columns are the
# ABP's POSE read off the mesh (bones, hands, attach, foley events, pose-vs-clip). Evidence that the pose columns are not a regression
# signal for the lift: on ONE build (2026-10-10) the first vault run of a session (31f90a5b) and the later ones (bd88776a) already
# differ in them by up to 50 cm. The vault's player-columns reference 717e82d5 is the 10-10 15:14 run's; the 10-13 post-lift run (dbc4e139)
# has the same player-columns md5 - every lift-owned number byte-identical over all 366 steps - while its pose columns drift from step 5 (PATH,
# before the montage) by 1e-5 cm, growing after.
import csv, glob, hashlib, os
import unreal

folder = os.path.join(unreal.Paths.project_saved_dir(), "TheatreGenAnim", "spike")
LIFT_COLS = ("run step t phase driver_tick montage pos inst_weight slot_weight slot_active live_src live_prev live_cur ext_x ext_y ext_z "
             "ext_yaw applied_src applied_prev applied_cur prewarp_x prewarp_y prewarp_z prewarp_yaw app_x app_y app_z app_yaw wd_x wd_y wd_z "
             "wd_yaw actor_x actor_y actor_z actor_yaw root_x root_y root_z speed").split()


def path_md5(p):
    with open(p, newline="") as fh:
        rows = list(csv.reader(fh))
    if not rows:
        return None
    header = rows[0]
    missing = [c for c in LIFT_COLS if c not in header]
    if missing:
        return None
    idx = [header.index(c) for c in LIFT_COLS]
    m = hashlib.md5()
    for r in rows[1:]:
        m.update((",".join(r[i] if i < len(r) else "" for i in idx) + "\n").encode())
    return m.hexdigest()


# (label, pattern, full-file reference, player-columns reference or None)
checks = [
    ("climb 3a  ", "montagespike-live-warped-climb_walk_approach-dual-A-*.csv", "1dec78cd", "fc9d4da9"),
    ("get-up G1 ", "ragdollspike-probe-manual-*.csv", "f96095f2", None),
    ("vault     ", "montagespike-live-warped-vault_walk_approach-dual-A-*.csv", "bd88776a", "717e82d5"),
]
for label, pattern, ref, path_ref in checks:
    files = sorted(glob.glob(os.path.join(folder, pattern)), key=os.path.getmtime)
    if not files:
        print(label, "no CSV matching", pattern)
        continue
    p = files[-1]
    with open(p, "rb") as fh:
        md5 = hashlib.md5(fh.read()).hexdigest()
    line = "%s %s %s" % (label, md5[:8], "MATCH" if md5.startswith(ref) else "DIFFERS from " + ref)
    if path_ref:
        pm = path_md5(p)
        if pm is None:
            line += " | player columns: not all present"
        else:
            line += " | player columns %s %s" % (pm[:8], "MATCH" if pm.startswith(path_ref) else "DIFFERS from " + path_ref)
    print(line, os.path.basename(p))
