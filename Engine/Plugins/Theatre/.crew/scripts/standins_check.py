"""LEAD-RUN, inside Theatre: link stand-in characters (manny) to catalog characters, without the agent (doc 115 s.30).

No mapping = list the tags, suggestions and the catalog's characters. With tag=key pairs = plan, then the Yes / No
dialog (link_character_standins). No = nothing changed. Theatre must be started by the launcher (catalog access).

  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/standins_check.py" "<scene usda path>"
  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/standins_check.py" "<scene usda path>" goon=characters/tertiary/henchman hero=characters/primary/hero
"""
import sys

from theatre_py.python.primlib.link_character_standins import link_character_standins
from theatre_py.python.querylib.plan_character_standins import plan_character_standins

stage = sys.argv[1]
mapping = dict(a.split("=", 1) for a in sys.argv[2:])
plan = plan_character_standins(stage, mapping or None)
for line in plan["summary"]:
    print(f"[standins] {line}")
for t in plan["tags"]:
    print(f"[standins] {t['tag']}: suggested {t['suggested']}")
print("[standins] catalog characters: " + ", ".join(c["key"] for c in plan["catalog_characters"]))
if mapping:
    result = link_character_standins(stage, mapping, plan["plan_token"])
    print(f"[standins] {result['status']}: {result['message']}")
