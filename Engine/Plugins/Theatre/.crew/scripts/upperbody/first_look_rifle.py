"""First look at the rifle upper body (doc 108): tag a held prop as a weapon and give a character hip stance + looped fire.

STOPGAP, NOT PRODUCT: nothing in Theatre can mark a prop as a weapon yet, and the tray has no upper-body lane (stream E). This
script does both for ONE test, so the lead can see the result before that UI exists. It never bakes, records or accepts.

Run in the editor console, with the shot ENTERED (Shot Design / choreoGRAPH open on it):
    py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/upperbody/first_look_rifle.py" <seq> <shot> <character> <prop> [weapon] [reset]
e.g.
    py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/upperbody/first_look_rifle.py" sc_05 sh001 hero_1 rifle_1

  character / prop  the prim NAMES under /world/<seq>/chr and /world/<seq>/prp (their active Route takes are used)
  weapon            rifle (default) | pistol | shotgun
  reset             remove the character take's existing upper-body items first (otherwise a take that has any is refused)

What it writes:
  1. `theatre:hold:weapon` on the PROP prim, in the stage's CURRENT EDIT TARGET only (the entered shot's edits layer), in
     memory. Refused when the edit target is not an `_edits` layer (never master). Save the shot to keep it.
  2. Two items on the CHARACTER's active Route take (animlib.add_route_upper_item, which saves the take's route file):
       u: stance hip   from the shot start, no duration (runs to the shot end), aimed straight ahead
       u: action fire  1.0 s after the shot start, looped for 3.0 s
No foregrip is set: the support hand is not IK-placed (the take warns); the Lyra hip clip already holds a rifle two-handed.
The prop must already be HELD by the character in the right hand (tray: the prop tab's "Held by" pill).
"""
import sys

import unreal  # noqa: F401  (editor only)
from pxr import Sdf

from theatre_py.python.utils.usd_utils import get_stage
from theatre_py.python.querylib.list_route_takes import list_route_takes
from theatre_py.python.querylib.get_route_take import get_route_take
from theatre_py.python.animlib.add_route_upper_item import add_route_upper_item
from theatre_py.python.animlib.remove_route_upper_item import remove_route_upper_item

WEAPONS = ("rifle", "pistol", "shotgun")
A_HOLD_WEAPON = "theatre:hold:weapon"


def log(msg):
    unreal.log("[first_look_rifle] " + msg)


def fail(msg):
    unreal.log_error("[first_look_rifle] FAIL  " + msg)
    raise SystemExit(1)


def active_take(takes, prim_path, body):
    rows = [t for t in takes if t.get("prim_path") == prim_path and t.get("body") == body]
    if not rows:
        fail(f"no Route take for {body} {prim_path} in this shot")
    active = [t for t in rows if t.get("is_active")]
    if len(active) != 1:
        fail(f"{prim_path}: expected exactly one ACTIVE {body} take, found {len(active)} of {len(rows)}")
    return active[0]


def main(argv):
    args = [a for a in argv if a.lower() != "reset"]
    reset = len(args) != len(argv)
    if len(args) not in (4, 5):
        fail("usage: <seq> <shot> <character> <prop> [rifle|pistol|shotgun] [reset]")
    seq, shot, character, prop = args[:4]
    weapon = args[4].lower() if len(args) == 5 else "rifle"
    if weapon not in WEAPONS:
        fail(f"weapon '{weapon}' is not one of {WEAPONS}")
    stage_path = f"C:/projects/cor/publish/sequences/{seq}/{seq}_scene.usda"
    chr_path = f"/world/{seq}/chr/{character}"
    prp_path = f"/world/{seq}/prp/{prop}"

    stage = get_stage(stage_path)
    if not stage.GetPrimAtPath(prp_path):
        fail(f"no prim {prp_path} on the stage")
    takes = list_route_takes(stage_path, shot)["takes"]
    chr_take = active_take(takes, chr_path, "character")
    prp_take = active_take(takes, prp_path, "prop")
    log(f"character take {chr_take['take_path']} ({chr_take['state']}), prop take {prp_take['take_path']} ({prp_take['state']})")

    # 1. the weapon tag - shot edits layer only, in memory
    target = stage.GetEditTarget().GetLayer()
    if not target or not target.identifier.replace("\\", "/").lower().endswith("_edits.usda"):
        fail(f"the edit target is {target.identifier if target else None}, not a shot edits layer - enter the shot first")
    spec = Sdf.CreatePrimInLayer(target, prp_path)
    attr = spec.attributes.get(A_HOLD_WEAPON)
    if attr is None:
        attr = Sdf.AttributeSpec(spec, A_HOLD_WEAPON, Sdf.ValueTypeNames.Token, Sdf.VariabilityUniform)
        attr.custom = True
    attr.default = weapon
    log(f"tagged {prp_path} {A_HOLD_WEAPON} = {weapon} in {target.identifier} (in memory: save the shot to keep it)")

    # 2. the upper-body items
    view = get_route_take(stage_path, shot, chr_take["take_path"])
    existing = view.get("upper") or []
    if existing and not reset:
        fail(f"the character take already has {len(existing)} upper-body item(s) {[u['name'] for u in existing]}; add 'reset' to replace them")
    for u in existing:
        remove_route_upper_item(stage_path, shot, chr_take["take_path"], u["name"])
        log(f"removed {u['name']} ({u['kind']})")
    a = add_route_upper_item(stage_path, shot, chr_take["take_path"], "stance", stance="hip")
    b = add_route_upper_item(stage_path, shot, chr_take["take_path"], "action", clip="fire", offset_seconds=1.0,
                             duration_seconds=3.0, loop=True)
    log(f"added {a['item_name']} stance hip (shot start -> shot end), {b['item_name']} action fire (1.0 s, looped 3.0 s)")

    # report: what the bake will see
    view = get_route_take(stage_path, shot, chr_take["take_path"])
    for w in view.get("upper_weapon") or []:
        log(f"held weapon: prop {w.get('prop')} joint {w.get('joint')} weapon {w.get('weapon')} foregrip {w.get('foregrip')}")
    if not view.get("upper_weapon"):
        log("held weapon: NONE - the prop is not held in a hand by this character (tray: prop tab -> Held by)")
    for p in view.get("problems") or []:
        log(f"problem {p.get('severity', '')} {p.get('code')}: {p.get('detail') or p.get('reason') or ''}")
    log(f"state {view.get('state')}, bakeable {view.get('bakeable')}")
    log("DONE - nothing baked. Next: choreoGRAPH Play.")


main(sys.argv[1:])
