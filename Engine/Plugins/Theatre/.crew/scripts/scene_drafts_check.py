"""LEAD-RUN, inside Theatre: the agent path of publishing a scene's drafts, without the agent (doc 115 sections 29, 31).

Plans, prints the plan, then calls publish_scene_drafts, which shows the Yes / No dialog. No = nothing published.
A draft whose name already has a version here with other geometry reads "needs a choice": add <asset>=use (the
existing version replaces the draft) or <asset>=publish (the draft becomes the next number).

  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/scene_drafts_check.py" "<scene usda path>" plan
  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/scene_drafts_check.py" "<scene usda path>"
  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/scene_drafts_check.py" "<scene usda path>" suv_fullsize_yfwd=use plan
"""
import json
import sys

from theatre_py.python.assetlib.publish_scene_drafts import publish_scene_drafts
from theatre_py.python.querylib.plan_scene_drafts import plan_scene_drafts

stage = sys.argv[1]
rest = sys.argv[2:]
choices = dict(a.split("=", 1) for a in rest if "=" in a) or None
plan_only = "plan" in rest
plan = plan_scene_drafts(stage, choices)
print("[scene_drafts] " + "\n[scene_drafts] ".join(plan["summary"]))
if plan.get("drafts") and any(d.get("outside_master") for d in plan["drafts"]):
    print("[scene_drafts] outside master (not moved): "
          + json.dumps({d["asset_name"]: d["outside_master"] for d in plan["drafts"] if d.get("outside_master")}))
if not plan_only:
    result = publish_scene_drafts(stage, plan["plan_token"], choices)
    print(f"[scene_drafts] {result['status']}: {result['message']}")
