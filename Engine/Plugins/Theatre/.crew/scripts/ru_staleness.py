# Run-up groundwork (2026-10-13): the "out of date when the bake code changes" check. Read-only (lists, never writes).
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/ru_staleness.py"
# Run it TWICE: once after the CVar block and BEFORE any bake ("before"), once after the Route bake ("after"). It decides which by
# whether this log already holds a Route.Bake BEGIN for the beat-playback take on paler_1 (the take rb_playback_bake.py bakes).
#
# It refreshes the Route take projection, prints Theatre.GenAnim.Take.List and Theatre.Route.Take.List as one table (state + reason).
# Expected BEFORE: the Route take reads SOLVER_DRIFT, reason "the bake code changed since this take was baked (route
#   'route-baker/2 2026-10-13' -> 'route-baker/3 2026-10-13')"; the GenAnim gate take reads FRESH (its GenAnim fingerprint did not change).
# Expected AFTER the Route bake: that Route.Bake BEGIN said "state SOLVER_DRIFT" with the same "out of date" line under it; the take
#   now reads FRESH. Run the CVar block first: a CVar that differs from the bake's shows as "solver settings changed", not code.
import sys
sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts")
import importlib, re, time, rb_lib
importlib.reload(rb_lib)
from rb_lib import console, find_take, log_lines, verdict, S, SH
import unreal

GATE = "/world/sc_02/takes/scaler_1/genAnim_9d16accf"
view = find_take([[], ["turn", "idle", "turn"], ["turn"]])
route_take = view["take_path"] if view else None
print("route take under test:", route_take or "(none - run rb_playback_bake.py once to make it)")

marker = "=== ru_staleness listing %.6f ===" % time.time()
unreal.log(marker)
console("Theatre.Route.Take.Refresh")
console("Theatre.GenAnim.Take.List")
console("Theatre.Route.Take.List")
lines = log_lines()
marks = [i for i, l in enumerate(lines) if marker in l]
if not marks:
    raise SystemExit("the listing marker did not reach the log - run the script again")
start = marks[-1]
listing = lines[start:]

rows = []  # (kind, take, state, reason)
for i, line in enumerate(listing):
    if "LogTheatreGenAnimTake:" in line and " guid=" in line and " state=" in line:
        take = line.split("LogTheatreGenAnimTake:")[-1].split()[0]
        state = re.search(r" state=(\S+)", line).group(1)
        reason = ""
        if i + 1 < len(listing) and "LogTheatreGenAnimTake:" in listing[i + 1] and "out of date:" in listing[i + 1]:
            reason = listing[i + 1].split("LogTheatreGenAnimTake:")[-1].strip()
        rows.append(("GenAnim", take, state, reason))
    elif "LogTheatreRouteTake:" in line and " | state " in line:
        body = line.split("LogTheatreRouteTake:")[-1].strip()
        take = body.split(" | ")[0]
        m = re.search(r"\| state (\S+)(?: \((.*?)\))? \| active", body)
        rows.append(("Route", take, m.group(1) if m else "?", (m.group(2) or "") if m else ""))
    elif "route refresh:" in line:
        print("  ", line.split("LogTheatreRouteTake:")[-1].strip())
print("=== takes on %s %s (C++ projection state - what the badges show)" % (S.split("/")[-1], SH))
for kind, take, state, reason in rows:
    print("  %-7s %-24s %s%s" % (kind, state, take, ("\n            " + reason) if reason else ""))

state_of = {take: (state, reason) for _k, take, state, reason in rows}
all_lines = lines
route_begins = [i for i, l in enumerate(all_lines) if route_take and "LogTheatreGenAnimBake" in l and ("=== Route.Bake BEGIN " + route_take + " ") in l]
mode = "after" if route_begins else "before"
print("=== checks (%s)" % mode)
ok = True
g = state_of.get(GATE)
# GenAnim's projection reports its enum display name ('Fresh'), Route's its record state ('FRESH'): compare case-blind.
ok &= verdict("GenAnim gate take FRESH (its fingerprint did not change)", g is not None and g[0].upper() == "FRESH", str(g))
if route_take:
    r = state_of.get(route_take)
    if mode == "before":
        ok &= verdict("Route take SOLVER_DRIFT", r is not None and r[0] == "SOLVER_DRIFT", str(r))
        ok &= verdict("  ... and the reason is the bake code (route-baker/2 -> /3), not a setting",
                r is not None and "the bake code changed" in r[1] and "route-baker/2" in r[1] and "route-baker/3" in r[1], r[1] if r else "")
    else:
        b = route_begins[-1]
        begin = all_lines[b].split("LogTheatreGenAnimBake: ")[-1]
        nxt = all_lines[b + 1].split("LogTheatreGenAnimBake: ")[-1].strip() if b + 1 < len(all_lines) else ""
        print("   ", begin[:200])
        print("   ", nxt[:240])
        ok &= verdict("Route.Bake BEGIN said state SOLVER_DRIFT", "| state SOLVER_DRIFT |" in begin)
        ok &= verdict("  ... with the 'out of date: the bake code changed' line under it", nxt.startswith("out of date: the bake code changed"), nxt[:120])
        ok &= verdict("Route take FRESH after its re-bake", r is not None and r[0].upper() == "FRESH", str(r))
else:
    ok &= verdict("found the Route take under test", False)
print("=== OVERALL", "PASS" if ok else "FAIL")
