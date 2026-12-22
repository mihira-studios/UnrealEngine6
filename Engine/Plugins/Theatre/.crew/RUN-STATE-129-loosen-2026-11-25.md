# Run: 129 Loosen group movement (started 2026-11-20, build run 2026-11-23)

(Previous run's ledger archived verbatim at RUN-STATE-119-maya-previz-export-2026-11-16.md.)

Brief: .crew/design/128-brief-loosen-group-movement.md. Design: .crew/design/129-design-loosen-group-movement.md.
House rules: no git; agents never build / bake / record / accept; anything needing the editor = ONE full pasteable console block
for the lead; do not disturb unbuilt work already in the tree (TheatreUpperBody::HoldOpenStanceEdges + route-upper/6, the tray's
"Walk on (won't record yet)" label, the tray Arms row). GenAnim gate sh001 md5 5bc2920f must stay unchanged.
Workers: edit ONLY your own step line below (Edit tool, targeted replace) when your step finishes; never rewrite this file.

## Lead rulings 2026-11-23 (all of doc 129 section 12)
- RATIFIED attributes exactly as doc 129 s1: `theatre:route:loose:departDelaySeconds` (START/STOP mark spec, double s,
  0 < v <= 3, rounded 0.01), `theatre:route:loose:pacePercent` (take spec, double %, -15..15, != 0, rounded 0.1);
  fingerprint `;loose=route-loose/1 <date>` (CODE key `loose`, only on takes carrying a value).
- RATIFIED cap = biggest delay + 10 s x |pace|, hard clamp.
- Pace below stock walk ALLOWED (ABP has dynamic play rate + stride warping). Spike loose_spike.py and play-rate fallback DROPPED.
  Stride-drift acceptance check with its control run KEPT. Default pace stays +/-5 %.
- Loosen never writes the leader; absolute rule for a leader with values; Clear / less-to-zero keep "stops" sync; ranges
  0-0.5 s / +/-5 % / 10 s horizon.
- Test shot cor sc_02 sh001 (test_target.py SHOT = "sh001", 2026-11-23 evening: lead wiped sc_02 and rebuilds it with ONE shot;
  before that sh008, before that sh002). Run blocks load sh001. The old sc_02 incl. the GenAnim gate take is archived at
  C:/projects/_archive/cor_sc_02_genanim_gate_2026-11-23/ - the gate CANNOT run on the new sc_02 (see step 10).

## Orchestrator decisions (mine)
- View contract: take view key `loose` is OMITTED (not null) when the take has no value, so old views are byte-identical;
  per-mark `depart_delay_seconds` likewise only when stored.
- "Preview re-time allowance" = Python carries values into preview requests and surfaces the fields; the allowance math lives
  only in C++ RetimeForSyncs (one function for preview and bake).

## Steps
1. Design doc 129 - DONE
2. Lead ratification - DONE 2026-11-23 (above)
3. Cadence spike - DROPPED by lead ruling
4. Python - DONE 2026-11-23 (+ review fixes); pytest 3666 passed, 1 pre-existing unrelated failure (test_blockout_style CRLF)
5. Unreal solver/bake + loose sync re-time + fingerprint + automation tests - DONE (unbuilt) 2026-11-23 - Blocking/TheatreRouteTiming.{h,cpp} (ParseLooseJson/ApplyLooseDelays/TakeCarriesLoose), TheatreRouteSync.{h,cpp}, TheatreRouteSyncPlanner.cpp, TheatreRouteSyncPreview.{h,cpp}, TheatreRouteSolvePreview.cpp, TheatreGenAnimBaker.cpp, TheatreShotSimCommon.{h,cpp}, TheatreGenAnimSolveWorld.{h,cpp}, TheatreRouteTraversal.{h,cpp}, Public/Blocking/TheatreGenAnimBaker.h, TimelineObjects/TheatreRouteTake.cpp, Tests/TheatreRouteLooseTest.cpp (new); review fixes applied
6. Unreal editor: group service Loosen, cast-view filter/header, tray fields, console twins, pure tests - DONE (unbuilt) 2026-11-23 - Theatre: TheatreRouteGroup.h/.cpp (PlanLoosen, text helpers, Row.Dump, service CanLoosen/LoosenGroup), TheatreRouteEdit.h/.cpp (loose parse + apply_route_loosen take_path exemption), Tests/TheatreRouteLoosenStepsTest.cpp; TheatreEditor: TheatreBlockingMode.h/.cpp (bCastShowAll, SetCastShowAll, LoosenGroup), STheatreBlockingCastView.h/.cpp, TheatreBlockingCastLayout.cpp, STheatreBlockingActorTab.h (4 decls) + .cpp (2 one-line hooks) + STheatreBlockingActorTabLoose.cpp (new), TheatreBlockingLoosenConsole.cpp (new); review fixes applied (pace sign text, tray refresh, standing START, more-falls-back-to-loosen)
7. Seam review - DONE 2026-11-23: 1 blocker + 5 should-fix + 2 nits fixed; open: jump planner reads stock gait speeds on a paced take (watch on lead's run); loose_check log fallback parses `allowance=` but the C++ line prints `allowance +0.300s` (primary source is the solve preview, fallback only)
8. Check script loose_check.py - DONE 2026-11-23 (unrun); lead block in the hand-over
9. Docs - DONE 2026-11-23 (CLAUDE.md Several characters bullet, doc 129 status, skill note)
10. Lead build + check + GenAnim gate - PENDING (lead)
