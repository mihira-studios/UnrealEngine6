# Ask shot_watcher.ps1 for a screenshot: shots/shot_<n>.req (n counts up per run). Also logs what the tray should show.
import os, unreal
d = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "shots")
os.makedirs(d, exist_ok=True)
n = len([f for f in os.listdir(d) if f.startswith("shot_")]) + 1
open(os.path.join(d, "shot_%02d.req" % n), "w").close()
unreal.log("[e2e] screenshot requested: shot_%02d" % n)
