# Builds the PROPOSED beat_clips.json additions (doc 108 section 3.1 `beats.perform`, section 3.2 `upper` lists). Pure Python, no
# editor needed: run it directly for the static proposal (beat_clips_proposal.json), lyra_05 calls it with measured facts.
# It never reads or writes Content/Direction/beat_clips.json - the lead merges the proposal by hand.
import json
import os
import sys

sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra")
import lyra_lib as L  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__)).replace("\\", "/")
STATIC_OUT = HERE + "/beat_clips_proposal.json"

# What the Lyra files themselves say (read offline from their name tables, 2026-11-06): additive vs full pose. lyra_05 re-measures it.
ADDITIVE_BY_NAME = set(["MM_Rifle_Fire", "MM_Pistol_Fire", "MM_Shotgun_Fire"] + L.ADDITIVE_TWINS + L.HITREACTS)


def _obj(name):
    return L.dest_object(name)


_ACTION_KEYS = {"Fire": "fire", "Reload": "reload", "DryFire": "dryFire", "Equip": "equip", "GrenadeToss": "toss", "Melee": "melee"}


def _clips(*names):
    return {"clips": [_obj(n) for n in names]}


def _actions(suffixes, weapon, additive):
    """{action: {clips, additive}} for MM_<weapon>_<suffix> (additive: the files' own flag, measured by lyra_05 when it ran)."""
    out = {}
    for suffix in suffixes:
        name = "MM_%s_%s" % (weapon, suffix)
        out[_ACTION_KEYS[suffix]] = {"clips": [_obj(name)], "additive": additive(name)}
    return out


def build(facts=None):
    """facts: {clip name: {"additive": bool, "rootCm": float}} from lyra_05, or None for the offline heuristic."""
    def additive(n):
        return facts[n]["additive"] if facts and n in facts else n in ADDITIVE_BY_NAME

    def travels(n):
        return bool(facts and n in facts and facts[n].get("rootCm", 0.0) > 2.0)  # the resolver refuses > 2 cm of root travel

    perform_clips = ["MM_Rifle_IdleBreak_Fidget", "MM_Rifle_IdleBreak_Scan", "MM_Pistol_IdleBreak_Scan"] + L.HITREACTS
    in_place = [n for n in perform_clips if not travels(n)]
    moved = [n for n in perform_clips if travels(n)]
    add_in_perform = [n for n in in_place if additive(n)]

    doc = {
        "_proposal": {
            "status": "PROPOSAL - not merged. Content/Direction/beat_clips.json is untouched; merge `beats.perform` and `upper` by hand.",
            "basis": "static (heuristic from the Lyra files' name tables)" if not facts else "measured by lyra_05 on the retargeted clips",
            "decisions_for_streams_C_D": [
                "perform.clips[0] is the default clip (list order matters, as for lookAround). It is a NON-additive clip on purpose.",
                "ADDITIVE clips (13 hit reacts in perform.additiveClips, upper.fire): Lyra authored them as deltas on a base pose. The retarget "
                "keeps that (flag + retargeted base pose). A bake that plays them must play them ADDITIVELY on the pose entering the slot; if "
                "the dynamic-montage path cannot, drop them from perform.clips and the fire list - a full-pose player would show garbage.",
                "Fidget / Scan are rifle-holding idles: without a rifle prop in hand the arms mime a rifle (perform has no rifle precondition today).",
                "Deaths end on the ground and move the root: not perform clips (doc 108 F2). Listed only as perform.laterRootMotion.",
                "2026-11-06 (stream C, lead: 'build for all three weapon types'): `upper` is PER WEAPON - upper.<rifle|pistol|shotgun>.<action> "
                "= {clips, additive} and upper.<weapon>.stance.<hip|ads|crouch> = {clips} (the first clip loops while that stance is on; carry "
                "has no pose). The weapon comes from the HELD PROP's theatre:hold:weapon. 'additive' is informational (the asset's own flag "
                "decides how it plays; a mismatch is a take warning). A slot node plays an additive montage additively by itself "
                "(FAnimInstanceProxy::SlotEvaluatePose), so additive clips need no separate slot. '_' keys are notes at every level.",
                "MM_Pistol_IdleBreak_Scan is a perform clip (an idle break like the rifle's Fidget / Scan), not a stance pose.",
            ],
        },
        "beats": {
            "perform": {
                "clips": [_obj(n) for n in in_place],
                "additiveClips": [_obj(n) for n in add_in_perform],
                "laterRootMotion": [_obj(n) for n in L.DEATHS] + [_obj(n) for n in moved],
            }
        },
        # 2026-11-06 (stream C, lead: "build for all three weapon types"): PER WEAPON - upper.<weapon>.<action> + upper.<weapon>.stance.<pose>
        # (TheatreUpperBody::ParseUpperCatalogue's shape). Pistol / shotgun clips: migrated under the same folder, names unchanged.
        "upper": {
            "rifle": dict(_actions(["Fire", "Reload", "DryFire", "Equip", "GrenadeToss", "Melee"], "Rifle", additive),
                          stance={"hip": _clips("MM_Rifle_Idle_Hipfire", "MM_Rifle_Hipfire_OverridePose"),
                                  "ads": _clips("MM_Rifle_Idle_ADS"),
                                  "crouch": _clips("MM_Rifle_Crouch_Idle", "MM_Rifle_Crouch_OverridePose")}),
            "pistol": dict(_actions(["Fire", "Reload", "DryFire", "Equip", "Melee"], "Pistol", additive),
                           stance={"hip": _clips("MM_Pistol_Idle_Hipfire"), "ads": _clips("MM_Pistol_Idle_ADS"),
                                   "crouch": _clips("MM_Pistol_Crouch_Idle", "MM_Pistol_Crouch_OverridePose")}),
            "shotgun": dict(_actions(["Fire", "Reload", "Melee"], "Shotgun", additive),
                            stance={"hip": _clips("MM_Shotgun_Idle_Hipfire"), "ads": _clips("MM_Shotgun_Idle_ADS")}),
            "_aim_offsets": {"_note": "ABP Blend Poses by Int (GetAimOffsetIndex): 1 rifle hip, 2 rifle ADS, 3 rifle crouch, 4 pistol ADS",
                             "1": _obj("AO_MM_Rifle_Idle_Hipfire"), "2": _obj("AO_MM_Rifle_Idle_ADS"),
                             "3": _obj("AO_MM_Rifle_Crouch_Idle"), "4": _obj("AO_MM_Pistol_Idle_ADS")},
        },
    }
    return doc


def write(path, doc):
    with open(path, "w", encoding="utf-8", newline="\n") as fh:
        json.dump(doc, fh, indent=2)
        fh.write("\n")


if __name__ == "__main__":
    write(STATIC_OUT, build())
    print("wrote " + STATIC_OUT)
