# propose_ops / proposal history / bakeable kinds - live check (2026-10-13) on cor sc_02 <test_target.SHOT> (enter the shot first).
# Opens ONE proposal, runs a good batch, a stale batch, a refused batch and (needs 2 characters) a deadlock batch -
# refused under require_integrity=True (default), recorded under False - against it, then REJECTS it - only if the
# open proposal is still the one this script opened. If a proposal is already open when it starts, it touches nothing
# and stops. Nothing is accepted, nothing is written to disk.
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/pc_propose_ops_check.py"
# Watch the Blocking tray while it runs: the good batch should appear as ONE change (one revision), then vanish on reject.
import base64, json
from scripts.theatre_dispatch import theatre_dispatch

S = "C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda"
import sys as _sys, importlib as _il  # noqa: E401
_sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import test_target as _tt  # noqa: E402
_il.reload(_tt)
SH = _tt.SHOT  # the test shot: set it in test_target.py
RESULTS = []


def call(cmd, **kw):
    r = theatre_dispatch(base64.b64encode(json.dumps({"cmd": cmd, "kwargs": kw}).encode()).decode())
    return json.loads(r) if r else None


def check(name, ok, detail=""):
    RESULTS.append((name, bool(ok)))
    print("%s  %s  %s" % ("PASS" if ok else "FAIL", name, detail))


def last_line(exc):
    return str(exc).strip().splitlines()[-1][:300]


def main():
    # ---- 1. bakeable table (read) ----
    kinds = call("querylib.list_direction_kinds")
    for section in ("beats", "events", "moments"):
        print("%-8s %s" % (section, ", ".join("%s=%s" % (r["kind"], "bake" if r["bakeable"] else "no-bake")
                                              for r in kinds[section])))
    beats = {r["kind"]: r for r in kinds["beats"]}
    check("list_direction_kinds reports bakeable", beats["idle"]["bakeable"] and not beats["sitOn"]["bakeable"]
          and "target" in beats["turn"]["bake_field_notes"])

    # ---- 2. never touch a proposal this script did not open ----
    try:
        already = call("querylib.get_blocking_proposal", stage_path=S, shot=SH)
    except Exception:
        already = None
    if already:
        print("STOP: a proposal is already open (%s rev %s, %d ops). This script does not touch it; accept or reject it "
              "in the tray first." % (already["proposal_id"], already["revision"], len(already["ops"])))
        return

    hist_before = call("querylib.get_blocking_proposal_history", stage_path=S, shot=SH, limit=5)["total"]

    # ---- 3. pick a character and where to send it ----
    cast = call("querylib.list_blocking_cast", stage_path=S, shot=SH)["characters"]
    if not cast:
        print("STOP: no directable character in %s %s" % (S, SH))
        return
    c = next((x for x in cast if x["default_take"]), cast[0])
    start = c["location"]
    dest = [start[0] + 150.0, start[1], start[2]]          # 1.5 m forward (+X) of where it stands at the shot start
    print("character %s, default take %s, start %s" % (c["name"], c["default_take"], [round(v, 1) for v in start]))

    opened = call("animlib.open_blocking_proposal", stage_path=S, shot=SH, summary="pc check: propose_ops (will be rejected)")
    pid = opened["proposal_id"]
    check("opened a fresh proposal", opened["reused"] is False, "%s rev %d next_handles %s" % (
        pid, opened["revision"], {k: opened["next_handles"][k] for k in ("take", "mark", "beat")}))

    try:
        # ---- 4. good batch: one revision for 3-4 ops, handles across ops ----
        if c["default_take"]:
            take = c["default_take"]
            ops = []
        else:
            take = opened["next_handles"]["take"]
            ops = [{"op": "create_route_take", "args": {"prim_path": c["prim_path"], "start_location": start}}]
        mark = opened["next_handles"]["mark"]
        ops += [
            {"op": "add_route_mark", "args": {"take_path": take, "location": dest}},
            {"op": "set_route_mark", "args": {"take_path": take, "mark_name": mark, "gait": "walk"}},
            {"op": "add_route_beat", "args": {"take_path": take, "mark_name": mark, "kind": "idle",
                                              "duration_seconds": 1.5}},
        ]
        good = call("animlib.propose_ops", stage_path=S, shot=SH, ops=ops, expected_revision=opened["revision"])
        check("good batch = one revision", good["revision"] == opened["revision"] + 1 and len(good["ops"]) == len(ops),
              "rev %d -> %d, %d ops, handles %s, integrity ok=%s, accept_ready=%s" % (
                  opened["revision"], good["revision"], len(good["ops"]), [r["handle"] for r in good["results"]],
                  good["integrity"] and good["integrity"]["ok"], good["accept_ready"]))

        # ---- 5. stale batch: the revision it was built against has moved ----
        try:
            call("animlib.propose_ops", stage_path=S, shot=SH, expected_revision=opened["revision"],
                 ops=[{"op": "add_route_mark", "args": {"take_path": take, "location": dest}}])
            check("stale batch refused", False, "it was APPLIED")
        except Exception as exc:
            now = call("querylib.get_blocking_proposal", stage_path=S, shot=SH)
            check("stale batch refused", "STALE" in str(exc) and now["revision"] == good["revision"]
                  and len(now["ops"]) == len(good["ops"]), last_line(exc))

        # ---- 6. refused batch: op 1 is refused by its atomic -> nothing of the batch recorded ----
        try:
            call("animlib.propose_ops", stage_path=S, shot=SH, expected_revision=good["revision"], ops=[
                {"op": "add_route_mark", "args": {"take_path": take, "location": [dest[0] + 100.0, dest[1], dest[2]]}},
                {"op": "add_route_beat", "args": {"take_path": take, "mark_name": mark, "kind": "idle"}},  # no duration
            ])
            check("refused batch leaves the proposal unchanged", False, "it was APPLIED")
        except Exception as exc:
            now = call("querylib.get_blocking_proposal", stage_path=S, shot=SH)
            check("refused batch leaves the proposal unchanged", "ops[1]" in str(exc) and now["revision"] == good["revision"]
                  and len(now["ops"]) == len(good["ops"]) and now["next_handles"] == good["next_handles"], last_line(exc))

        # ---- 6b. require_integrity (lead 2026-10-13): a DEADLOCK batch is refused by default, recorded with False ----
        # Two shove moments the two characters order in contradictory orders (c: moment A then B; d: B then A).
        others = [x for x in cast if x["prim_path"] != c["prim_path"]]
        if not others:
            print("SKIP require_integrity: needs a second directable character in %s %s" % (S, SH))
        else:
            d = others[0]
            now = call("querylib.get_blocking_proposal", stage_path=S, shot=SH)
            nh = now["next_handles"]
            n_mark = int(nh["mark"][len("@mark"):])
            c3, d2, d3 = "@mark%d" % n_mark, "@mark%d" % (n_mark + 1), "@mark%d" % (n_mark + 2)
            dl_ops = [{"op": "add_route_mark", "args": {"take_path": take, "location": [dest[0] + 150.0, dest[1], dest[2]]}}]
            if d["default_take"]:
                take_d = d["default_take"]
            else:
                take_d = nh["take"]
                dl_ops.append({"op": "create_route_take", "args": {"prim_path": d["prim_path"], "start_location": d["location"]}})
            dl = d["location"]
            dl_ops += [
                {"op": "add_route_mark", "args": {"take_path": take_d, "location": [dl[0] + 150.0, dl[1], dl[2]]}},
                {"op": "add_route_mark", "args": {"take_path": take_d, "location": [dl[0] + 300.0, dl[1], dl[2]]}},
                {"op": "create_place", "args": {"kind": "spot", "location": start, "facing": [1.0, 0.0, 0.0], "slots": [
                    {"location": start, "facing": [1.0, 0.0, 0.0], "role": "attacker"},
                    {"location": [start[0] + 100.0, start[1], start[2]], "facing": [-1.0, 0.0, 0.0], "role": "victim"}]}},
            ]
            place = nh["place"]
            dl_ops += [
                {"op": "create_moment", "args": {"kind": "shove", "place_id": place, "participants": [
                    {"take_path": take, "role": "attacker", "slot": 0, "mark": mark},
                    {"take_path": take_d, "role": "victim", "slot": 1, "mark": d3}]}},
                {"op": "create_moment", "args": {"kind": "shove", "place_id": place, "participants": [
                    {"take_path": take, "role": "attacker", "slot": 0, "mark": c3},
                    {"take_path": take_d, "role": "victim", "slot": 1, "mark": d2}]}},
            ]
            print("deadlock batch: %d ops, characters %s + %s" % (len(dl_ops), c["name"], d["name"]))
            try:
                call("animlib.propose_ops", stage_path=S, shot=SH, ops=dl_ops, expected_revision=now["revision"])
                check("deadlock batch refused by default (require_integrity=True)", False, "it was RECORDED")
            except Exception as exc:
                after = call("querylib.get_blocking_proposal", stage_path=S, shot=SH)
                check("deadlock batch refused by default (require_integrity=True)",
                      "integrity gate" in str(exc) and "deadlock" in str(exc) and after["revision"] == now["revision"]
                      and len(after["ops"]) == len(now["ops"]) and after["next_handles"] == nh,
                      " / ".join(str(exc).strip().splitlines()[-4:])[:400])
            try:
                rec = call("animlib.propose_ops", stage_path=S, shot=SH, ops=dl_ops, expected_revision=now["revision"],
                           require_integrity=False)
                check("deadlock batch recorded with require_integrity=False (Accept blocked)",
                      rec["revision"] == now["revision"] + 1 and len(rec["ops"]) == len(now["ops"]) + len(dl_ops)
                      and rec["integrity"]["new_deadlocks"] and not rec["accept_ready"],
                      "rev %d, deadlocks %d, blockers %s" % (rec["revision"], len(rec["integrity"]["new_deadlocks"]),
                                                             rec["accept_blockers"]))
            except Exception as exc:
                check("deadlock batch recorded with require_integrity=False (Accept blocked)", False, last_line(exc))
    finally:
        # ---- 7. reject ONLY the proposal this script opened ----
        try:
            cur = call("querylib.get_blocking_proposal", stage_path=S, shot=SH)
        except Exception:
            cur = None
        if cur and cur["proposal_id"] == pid:
            out = call("animlib.reject_blocking_proposal", stage_path=S, shot=SH, proposal_id=pid)
            print("rejected %s (%d ops dropped, written=%s)" % (pid, out["ops_dropped"], out["written"]))
        else:
            print("NOT rejecting: the open proposal is %s, not the one this script opened (%s)" % (
                cur and cur["proposal_id"], pid))

    # ---- 8. history (read) ----
    hist = call("querylib.get_blocking_proposal_history", stage_path=S, shot=SH, limit=3)
    top = hist["entries"][0] if hist["entries"] else None
    check("history records the reject", top and top["proposal_id"] == pid and top["status"] == "rejected"
          and hist["total"] == hist_before + 1, top and "%s %s rev %s %d ops at %s" % (
              top["status"], top["proposal_id"], top["revision"], len(top["ops"]), top["time"]))



# Never `raise SystemExit` here: in the editor's embedded Python that can take the whole editor down.
try:
    main()
finally:
    print("== %d/%d passed" % (sum(ok for _, ok in RESULTS), len(RESULTS)))
