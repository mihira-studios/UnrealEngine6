# choreoGRAPH agent recipe check (wave 10, 2026-10-25): drive the skill's recipe "<attacker> walks to <victim> and <strikes>"
# (theatre_py skills/choreograph-multi-character/SKILL.md, section 2 "Recipe") through the agent's own tools, in the recipe's
# order, with no LLM - the way ba4_two_char.py drives the two-character proposal.
#
# Run with cor sc_02 <test_target.SHOT> ENTERED (editor; the solve previews need it):
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/pair_agent_recipe.py"
#
# Sentence: "paler_1 walks to Bro_1 and punches him in the face" (victim scaler_1 instead if Bro_1 already holds a takedown).
# Writes NOTHING to disk: every call goes through theatre_dispatch_agent (the /exec entry) and is checked against
# theatre_tools.json first - only `read` and `proposal` tools are called; anything else raises before it is dispatched.
# The proposal is opened with replace=True (an open proposal on this shot is replaced, not accepted). Never raises
# SystemExit: a hard stop is a RuntimeError, and any FAIL line raises one at the very end, after the summary.
#
# MY call: both takes are NEW in the proposal (like ba4), never the characters' default takes. That is the blank-shot case
# the recipe's timing step has to handle today (proposal previews resolve an attacker against the victim as saved on
# disk, so the attacker's timing is unreadable until Accept), and it keeps the check off blocks earlier scripts baked
# (paler_1's C4a victim take already ends in a takedown, which the recipe would have to ask about).
import base64
import importlib
import json
import math
import sys

from scripts.theatre_dispatch import REFUSED_PREFIX, theatre_dispatch_agent

sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import test_target as _tt  # noqa: E402

importlib.reload(_tt)
S, SH = _tt.STAGE, _tt.SHOT

TOOLS_JSON = "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/Content/Python/scripts/theatre_tools.json"
ALLOWED_SCOPES = ("read", "proposal")
WALK_CM_S = 150.0        # the recipe's planning guess for a natural walk (an ESTIMATE, said so in the output)
MARGIN_S = 0.5
CONTACT_TOL_CM = 2.0     # doc 95 2.2: PAIR_MARK_STALE beyond 2 cm

with open(TOOLS_JSON, encoding="utf-8") as _f:
    _SCOPE = {f"{t.get('x-lib')}.{t['name']}": t.get("x-mutation-scope") for t in json.load(_f)["tools"]}


def call(cmd, **kw):
    scope = _SCOPE.get(cmd)
    if scope not in ALLOWED_SCOPES:
        raise RuntimeError(f"pair_agent_recipe: {cmd} has scope {scope!r} - the choreoGRAPH agent may call only "
                           f"{ALLOWED_SCOPES} tools; not called")
    r = theatre_dispatch_agent(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    if isinstance(r, str) and r.startswith(REFUSED_PREFIX):
        raise RuntimeError(f"pair_agent_recipe: {cmd} refused for agents: {r}")
    return json.loads(r) if r else None


RESULTS = []


def check(label, ok, detail=""):
    RESULTS.append((label, bool(ok)))
    print(f"{'PASS' if ok else 'FAIL'}  {label}" + (f"  ({detail})" if detail else ""))


def info(text):
    print(f"INFO  {text}")


# 1. Cast ---------------------------------------------------------------------------------------------------------------
cast = call("querylib.list_blocking_cast", stage_path=S, shot=SH)
by_name = {c["name"].lower(): c for c in cast["characters"]}
info(f"cast on {SH}: {sorted(c['name'] for c in cast['characters'])}")


def char(name):
    c = by_name.get(name.lower())
    if c is None:
        raise RuntimeError(f"pair_agent_recipe: no character {name!r} on {SH} (cast: {sorted(by_name)})")
    return c


def holds_takedown(c):
    for t in c.get("takes") or []:
        try:
            view = call("querylib.get_route_take", stage_path=S, shot=SH, take_path=t["take_path"])
        except Exception as exc:  # an unreadable take is reported, never taken as "no takedown"
            info(f"{c['name']}: take {t['take_path']} unreadable ({exc}); counted as holding a takedown")
            return True
        if any(b.get("kind") == "paired" for m in view.get("marks", []) for b in m.get("beats", [])):
            return True
    return False


# Main agent 2026-10-25: scaler_1 -> paler_1 (their slots are ~8 m apart; paler_1 -> Bro_1 is ~90 m, which only tests "runs past the
# shot end"). Both takes are NEW in the proposal, so an existing takedown on paler_1's saved take does not matter here.
attacker = char("scaler_1")
victim = char("paler_1")
if holds_takedown(victim):
    info(f"{victim['name']} already holds a takedown on a saved take - the recipe makes NEW takes, so it is unaffected")
A, V = attacker["name"], victim["name"]
SENTENCE = f"{A} walks to {V} and punches him in the face"
info(f"sentence: {SENTENCE!r}")

# 2. The takedown: words -> catalogue ------------------------------------------------------------------------------------
cat = call("querylib.list_pair_catalogue", words=SENTENCE)
if cat["status"] != "ok":
    raise RuntimeError(f"pair_agent_recipe: the catalogue is not usable: {cat['status']}: {cat['problem']}")
m = cat["match"]
rows = {r["id"]: r for r in cat["pairs"].get("takedown", [])}
entry = rows.get(m.get("pick"))
check("catalogue match unique", entry is not None and entry["direction"] == "front" and entry["entry"] == "stand",
      f"pick {m.get('pick')!r}, strikes {m.get('strikes_named')}, sides {m.get('directions_named')}, "
      f"standing {m.get('standing_candidates')} - {m.get('why')}")
if entry is None:
    raise RuntimeError("pair_agent_recipe: no unique standing entry - the agent would ask here; nothing more to test")

# 3. Proposal ------------------------------------------------------------------------------------------------------------
opened = call("animlib.open_blocking_proposal", stage_path=S, shot=SH, summary=SENTENCE, replace=True)
info(f"proposal {opened['proposal_id']} rev {opened['revision']} (replace=True)")

# 4. The victim's takedown (new one-mark take: START ends in the takedown) -----------------------------------------------
tv_out = call("animlib.propose_create_route_take", stage_path=S, shot=SH, prim_path=victim["prim_path"])
TV = tv_out["handle"]
V_START = tv_out["result"]["marks"][0]["name"]
BV = call("animlib.propose_add_route_beat", stage_path=S, shot=SH, take_path=TV, mark_name=V_START, kind="paired",
          pair_role="victim", pair_kind="takedown", pair_direction=entry["direction"], pair_entry="stand",
          variant=entry["id"])["handle"]
info(f"victim {V}: take {TV}, takedown {BV} on {V_START} ({entry['label']!r}, {entry['id']})")


def proposal_take(view, ref):
    t = next((t for t in view["takes"] if t["take_ref"] == ref), None)
    if t is None:
        raise RuntimeError(f"pair_agent_recipe: the proposal has no take {ref} ({[t['take_ref'] for t in view['takes']]})")
    return t


def victim_pair_row(view):
    """preview_route_solve on the victim's PROPOSED marks; its paired beat row's `pair`."""
    vt = proposal_take(view, TV)
    beat_name = next(b["name"] for b in vt["marks"][-1]["beats"] if b.get("ref") == BV or b["name"] == BV)
    res = call("querylib.preview_route_solve", stage_path=S, shot=SH, prim_path=victim["prim_path"], marks=vt["marks"])
    if not res.get("ok"):
        return None, f"victim preview failed: {res.get('failed_stage')}: {res.get('message')}"
    row = next((b for b in res["marks"][-1].get("beats", []) if b.get("name") == beat_name), None)
    if row is None or not isinstance(row.get("pair"), dict):
        return None, f"the victim preview has no pair row for {beat_name}"
    return row["pair"], None


# 5. The contact pose ----------------------------------------------------------------------------------------------------
vpair, why = victim_pair_row(call("querylib.get_blocking_proposal", stage_path=S, shot=SH))
derived = (vpair or {}).get("derived_attacker")
check("victim beat's clip id", (vpair or {}).get("clip_id") == entry["id"],
      f"preview clip_id {(vpair or {}).get('clip_id')!r}, catalogue pick {entry['id']!r}" + (f"; {why}" if why else ""))
check("derived_attacker present", isinstance(derived, dict) and derived.get("location") is not None,
      f"{derived}" if derived else (why or (vpair or {}).get("message")))
if not derived:
    raise RuntimeError("pair_agent_recipe: no derived attacker pose - the recipe stops here (never make a spot up)")

# 6. The attacker (new take) + Place attacker ----------------------------------------------------------------------------
ta_out = call("animlib.propose_create_route_take", stage_path=S, shot=SH, prim_path=attacker["prim_path"])
TA = ta_out["handle"]
a_start = ta_out["result"]["marks"][0]["location"]
CM = call("animlib.propose_place_route_pair_attacker", stage_path=S, shot=SH, take_path=TA, leader_take_path=TV,
          leader_mark=V_START, leader_beat=BV, location=derived["location"])["handle"]
info(f"attacker {A}: take {TA}, START {[round(c, 1) for c in a_start]} -> contact mark {CM} at "
     f"{[round(c, 1) for c in derived['location']]}")

# 7. Timing (blank-shot case: the attacker's timing is unreadable until Accept -> ESTIMATE) -------------------------------
dist = math.hypot(derived["location"][0] - a_start[0], derived["location"][1] - a_start[1])
walk = dist / WALK_CM_S
solver_arrive = None
apv = call("querylib.preview_blocking_proposal", stage_path=S, shot=SH, take_ref=TA)["previews"][0]
if (apv.get("result") or {}).get("ok"):
    solver_arrive = apv["result"]["marks"][-1].get("predicted_arrive_seconds")
apair = next((b.get("pair") for b in ((apv.get("result") or {}).get("marks") or [{}])[-1].get("beats", [])
              if isinstance(b.get("pair"), dict)), None)
estimate = max(walk, solver_arrive or 0.0)
idle = math.ceil((estimate + MARGIN_S) * 10.0) / 10.0     # victim stands at START: it "reaches" its mark at 0 s
info(f"ESTIMATE: {dist:.0f} cm straight line at {WALK_CM_S:.0f} cm/s = {walk:.2f} s; solver's arrival at the contact "
     f"mark {solver_arrive if solver_arrive is None else round(solver_arrive, 2)} s -> victim idle {idle:.1f} s "
     f"(estimate + {MARGIN_S} s, rounded up)")
if solver_arrive is not None and solver_arrive > walk:
    info(f"the solver's walk ({solver_arrive:.2f} s) is longer than the {WALK_CM_S:.0f} cm/s guess ({walk:.2f} s): the "
         f"recipe's 'larger of the two' rule mattered here")
info(f"attacker pair row in the proposal preview (gap 3, expected unavailable - Python words it 'not tied ... yet' "
     f"although the tie is in the proposal): status {(apair or {}).get('status')!r}, {(apair or {}).get('message')!r}")
info(f"so the takedown starts about {idle:.1f} s into the shot ({A} and {V} start {dist / 100.0:.1f} m apart); a plan that "
     f"runs past the shot end is cut off at the bake's cap")
call("animlib.propose_add_route_beat", stage_path=S, shot=SH, take_path=TV, mark_name=V_START, kind="idle",
     duration_seconds=idle, index=0)

# 8. Check and present ---------------------------------------------------------------------------------------------------
view = call("querylib.get_blocking_proposal", stage_path=S, shot=SH)
check("proposal integrity ok", view["integrity"] and view["integrity"]["ok"], json.dumps(view["integrity"]))
check("accept_ready", view["accept_ready"], f"blockers {view['accept_blockers']}")
contact = proposal_take(view, TA)["marks"][-1]
off = math.dist(contact["location"], derived["location"])
check("attacker contact mark within 2 cm of derived_attacker", off <= CONTACT_TOL_CM,
      f"{off:.3f} cm ({contact.get('ref') or contact['name']} at {[round(c, 2) for c in contact['location']]})")
vpair2, why2 = victim_pair_row(view)
moved = None if not (vpair2 or {}).get("derived_attacker") else math.dist(vpair2["derived_attacker"]["location"],
                                                                           derived["location"])
info(f"derived pose after the idle: {'unreadable: ' + str(why2) if moved is None else f'{moved:.3f} cm from the placed one'}"
     f" (an idle does not turn the victim, so expect 0)")

pv = call("querylib.preview_blocking_proposal", stage_path=S, shot=SH)
for p in pv["previews"]:
    r = p.get("result") or {}
    who = p["prim_path"].rsplit("/", 1)[-1]
    line = f"preview {who} ({p['take_ref']}): " + (f"skipped - {p['skipped']}" if "skipped" in p else
                                                  f"ok={r.get('ok')} {r.get('failed_stage') or ''} {r.get('message') or ''}")
    info(line.strip())
    for mk in r.get("marks") or []:
        for b in mk.get("beats") or []:
            pr = b.get("pair")
            if isinstance(pr, dict):
                info(f"   {mk.get('name')}/{b.get('name')} {pr.get('role')} {pr.get('clip_id')} [{pr.get('status')}] "
                     f"hits {[h.get('seconds') for h in pr.get('hits_real') or []]} wait {pr.get('wait_seconds')} - "
                     f"{pr.get('message')}")

print()
print(f"WHAT THE USER WOULD ACCEPT (proposal {view['proposal_id']} rev {view['revision']}, nothing on disk yet):")
print(f"  - {V} (new take {TV}): stands at START, waits {idle:.1f} s (an ESTIMATE: {dist:.0f} cm at a natural walk "
      f"+ {MARGIN_S} s), then is taken down from the front: '{entry['label']}' ({entry['id']}).")
print(f"  - {A} (new take {TA}): walks from START to the contact mark {CM} the takedown derives, ~{dist:.0f} cm, and "
      f"strikes. Its timing is checked only after Accept (proposal previews read the victim from disk): if it reads late "
      f"then, add the seconds it names to {V}'s wait.")
print("  Press Accept in the choreoGRAPH tray to keep it; Reject drops it. Nothing was baked, recorded or accepted.")
fails = [label for label, ok in RESULTS if not ok]
print(f"pair_agent_recipe: {len(RESULTS) - len(fails)}/{len(RESULTS)} PASS")
if fails:
    raise RuntimeError(f"pair_agent_recipe: FAIL - {fails}")
