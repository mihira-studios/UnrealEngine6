# Prints the md5 of the newest per-step bake CSVs (Saved/TheatreGenAnim/bake/bake-*.csv). Read-only.
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/rb_csv_md5.py"
# The GenAnim gate (scaler_1 genAnim_9d16accf, Theatre.GenAnim.Bake.LegacyRange 1) must print 5ec6733d... for its bake.
import glob, hashlib, os
import unreal

folder = os.path.join(unreal.Paths.project_saved_dir(), "TheatreGenAnim", "bake")
csvs = sorted(glob.glob(os.path.join(folder, "bake-*.csv")), key=os.path.getmtime)[-3:]
for p in csvs:
    with open(p, "rb") as fh:
        print(hashlib.md5(fh.read()).hexdigest(), os.path.basename(p))
if not csvs:
    print("no bake CSV in", folder)
