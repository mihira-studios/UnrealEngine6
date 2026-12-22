# 98 - choreoGRAPH as a graph: lanes of mark nodes, ties as specialist nodes (plan)

Status: G0 + G1 BUILT and verified 2026-11-02 (unattended run `plans/plan_graph_g1.json`: 225 Theatre.Route + Theatre.Blocking tests,
the 5 Theatre.Blocking.Graph.* pass, 1 pre-existing failure Theatre.Route.Edit.PairAfterPill untouched by this work; on sh003 four
characters observed, selected / cleared / unobserved with reads kept and no re-read on a selection change). G2 next. Started 2026-10-28. Mock: canvas "GenAnim Mark Actions - options", page 6 "Node graph (2026-10-28)"
(https://claude.ai/artifact/QfXiZYyK2uw6VmdYE4jp3z). Decisions not quoted from the lead are MINE.

## 0. Lead, 2026-10-28 (verbatim)

- The idea: *"all four start off as four nodes, who can transition to the next mark, and so on. when we want them to act with someone,
  or react to something, we could put in a specialist node which allows for this collab to happen. this way, we still maintain the
  backend we have, while improving the UX by a mile ... then expand this to cover cameras and other prims too"*.
- On the pain points (tab switching, ties invisible, card density): *"all the things you mention hurt big time; which makes the ux
  confusing and obfuscated"*.
- Replace the Cast view AND the per-character tabs: *"yes, both, absolutely"*.
- Cameras: *"i think the camera bake has landed. i tested it out myself. so go through with everything please"*. Verified in code:
  `TheatreRouteKinematic.{h,cpp}`, `animlib/record_route_kinematic_take.py`, `set_route_camera_aim.py`,
  `querylib/preview_route_kinematic_session.py`. Doc 93's header still says "PLAN, not built" - stale.

## 1. The model (nothing new stored for the graph)

| Graph | Stored as (unchanged) |
|---|---|
| Lane | one cast member's take - the one the tray shows (`TheatreRouteChoice`) |
| Node | a mark (`FTheatreRouteMarkView`), its beats inside it in order |
| Edge | the leg INTO the next mark: gait / travel / leg event (vault, hurdle, mantle, jump) |
| Together | "Arrive with" on each follower mark (`theatre:route:sync:*`) |
| Takedown | the paired beat + `set_route_beat_pair` |
| React | NOT STORED YET - see D1 |
| Camera aim line | `aimMode = target` + `aimTarget` (doc 93) |

Ties are already modelled purely in `TheatreBlockingTies` (links, groups, colours, leaders-first). The graph draws that model.

**Layout (MINE, the one design decision that matters): x is time, y is the lane. Never free-form.** Nodes sit at their predicted
arrival (`ArriveSeconds`, the solve preview). A mark with no prediction yet sits right after its predecessor at a minimum gap and is
drawn "predicting". Dragging a node along x is NOT an edit in v1 (travel time is edited in the inspector); places are edited in the
viewport only. Selection is two-way between the graph and the viewport.

## 2. Slices (build order; each is small and stands alone)

| # | Slice | Where | Tests |
|---|---|---|---|
| G0 | Pure layout: lanes, node rects (x = time, fallback spacing), edges, tie bands, collapse to strips | new `TheatreBlockingGraphLayout.{h,cpp}` (TheatreEditor) | `Theatre.Blocking.Graph.Layout.*` |
| G1 | Whole-cast reads: the graph needs every cast member's take view + solve preview, not just the selected ones | `UTheatreRouteGroupService` (a separate observe set; selection-driven group tools unchanged) | pure: which members re-read |
| G2 | `STheatreBlockingGraph` replaces the Cast tab: lanes, nodes, edges, bands; click = select mark (viewport too) | TheatreEditor | layout already tested in G0 |
| G3 | Inspector: the actor tab in single-card mode (toolbar + the selected mark's card, `MakeMarkCard` / `MakeKinematicCard`) docked right of the graph; the per-character chips leave the tray header (`+ Add` stays) | `STheatreBlockingActorTab`, `STheatreBlockingTray` | none new |
| G4 | Ties from the graph: Shift-select marks across lanes -> Together / Takedown; a tie that makes a loop is refused at drop | `TheatreBlockingTies` (pure "would loop" check) + existing writers | pure: loop check |
| G5 | States: late / early with the two fixes on the node, INVALID lane, followers skipped, >6 lanes collapse to strips | widget + G0 | G0 collapse rule |
| G6 | Camera / prop lanes (kinematic takes), aim lines, Show chips | G1 reads kinematic takes; widget | layout: aim line ends |
| G7 | React + non-character ties | blocked on D1 / D2 | - |

Not touched: the bakers, the solver, `TheatreRouteTiming`, `TheatreShotSimCommon`. The GenAnim gate (md5 `a0384c7a`) cannot move.

## 3. Lead decisions

**Resolved 2026-11-02.** Lead: *"agree with your rulings on G7"* - D1 (React = doc 96's react beat + its pair tie, source = an event
of the leader's take + offset; reactions limited to bakeable beats) and D2 (cameras / props may only FOLLOW a character in v1; a prop
leading a character is deferred) are RULED as recommended below.

- **D1 React storage (ONE-WAY: route schema).** Recommendation: do not invent a cue store. Doc 96 already plans a `react` beat tied with
  the takedown's `pair*` fields and a `reactBeat` dependency edge (the leader records first). Generalise it: `reactKind` gains
  timing-only reactions whose source is an EVENT of the leader's take (arrives at mark / beat starts / goes limp) plus an offset. What a
  reactor can DO today is limited to bakeable beats (turn - including toward the leader - lookAround, idle end); the pack has no
  flinch / jump-back clips. Ruling needed before G7.
- **D2 Non-character ties.** Recommendation: v1 allows cameras and props as FOLLOWERS of characters only (a camera arrives with Manny1;
  a camera is post-sim anyway, 64-R1). A prop LEADING a character (car -> pedestrian) needs props recorded before characters, which
  reverses doc 93's order (characters, props, cameras); defer it. Ruling needed before G7.
- **D4 G1 extends `UTheatreRouteGroupService`, not a second reader** (MINE, two-way). The service already owns leaders-first preview
  ordering, the sync basis and per-member caching by input hash; a second reader would copy that rule and drift (the same reason
  `TheatreBlockingTies` is one rule). It gains an OBSERVE set (the whole cast) separate from the SELECTION: observed members are read
  and previewed; only selected members get handles, rows and the group tools, exactly as today. Cost to watch: previews are
  synchronous Python (~0.6 s each), so a 6-character cast re-previews in ~3.6 s after an edit to a leader. Measure before optimising.
- **D3 The actor tab survives as the inspector** (MINE, two-way): the card UI is ~4,800 lines and carries every field (traversal,
  aim, takedown side, beats). Re-hosting it in single-card mode costs a fraction of a rewrite and keeps one editor.
