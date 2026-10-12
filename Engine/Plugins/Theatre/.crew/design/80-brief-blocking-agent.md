# 80 — Brief: the agent in Blocking mode (v1)

Status: BRIEF, 2026-10-12. Rulings below are the lead's, verbatim; everything else is a proposal.

## Lead rulings (2026-10-12)

> "ghost marks, single character first, no bakes, characters only"

| # | Ruling | Meaning for v1 |
|---|---|---|
| R1 | ghost marks | Agent edits are a PROPOSAL rendered as ghost marks + ghost path in the viewport, with a change list in the tray. The user accepts or rejects the proposal as a whole; accepted marks are ordinary marks (hand-tweakable). |
| R2 | ~~single character first~~ SUPERSEDED same day: **"actually, include multi characters in v1 of the agent"** | Several characters' blocks per agent turn, coordinated through the existing direction model (moments, groups, derived islands). See "Multi-character v1" for the limits. |
| R3 | no bakes | The agent never starts a bake, not even behind a confirm. Baking stays a user action. |
| R4 | characters only | Character Route takes only. Camera / prop Route takes are out of agent scope in v1. |

## Goal

In Blocking mode a user types e.g. "Bro walks to the door, waits two seconds facing Paler, then runs to the car" and gets
the same Route-take marks they could have placed by hand — then edits them by hand.

## What already exists (verified 2026-10-12)

- The Route-take tool surface (theatre_py animlib, C1): `create_route_take`; `add_/set_/remove_/reorder_route_mark`,
  `_beat`, `_event`. Mark fields: `location`, `height_mode`, `leg_path`, `travel_seconds`, `gait`, `ease`, `orient`,
  `hold_seconds`, `end_behavior`, `place_ref`, `place_slot`, beats, events. The agent writes through these — no
  agent-only storage, no new file format (the route file is C1's one-way door, already decided).
- The Blocking shell (C4: top bar / tray / dock, cast picker) and the in-editor agent chat panel.
- The navmesh solver (`TheatreGenAnimSolveWorld::SolveOnWorldNavmesh`) the baker runs BEFORE any simulation: driven
  polyline, per-leg gait/speed, predicted arrive/leave per mark.

## Gaps (what v1 must build)

1. **Solve preview (blocking finding).** `querylib.get_route_trajectory` reads only a BAKED artifact — it returns
   `baked: false` until a bake record exists ("nothing is ever simulated or guessed here"). With R3 the agent can never
   see timing or the path. Proposed: an editor-only, read-only handler (e.g. `querylib.preview_route_solve`) that runs
   the solver on the take's marks — no proxy, no fixed-step clock, no write — and returns the driven polyline, per-leg
   gait/speed and predicted arrive/leave per mark, in UE coords. The same polyline draws the ghost path (R1).
   Prediction, not truth: the baker's measured arrivals differ by ~0.2-0.3 frames on the gate take; the tool must say so.
2. **Places (grounding).** "the door" must resolve to a location. The 09-14 previz run showed raycast missing the ground,
   so the agent should not derive positions from raw rays. Proposed: a read-only census of named anchors in the shot
   (prop prims with a name/kind, existing `place_ref` targets, the character's current position, nav reachability) the
   agent picks from. Open: whether `place_ref` resolution already covers this (read `_route_take` before designing).
3. **Proposal layer (R1).** Where the ghost lives before accept. Options: (a) in-memory only (C++ holds a mark list,
   Accept replays it through the atomics); (b) a scratch route take the Accept promotes; (c) the real take, with Accept =
   keep and Reject = restore a snapshot. Recommendation: (a) — nothing touches disk or the take sheet until Accept, so
   Reject is free and there is no orphan file to clean up. Cost: the agent's tool calls during a proposal go to a
   proposal API, not straight to the animlib atomics; Accept is one undo step.
4. **The agent.** A "blocking" agent in the host graph next to Jeeves / Niepce (its own system prompt + the tools
   above), delegated to from Jeeves or addressed directly from the Blocking prompt bar.

## UI sketch

- Prompt bar in the Blocking top bar, selection-aware: the cast member picked in Blocking is the subject ("make him
  run" = that character's take). The full chat as a dock tab for back-and-forth.
- While a proposal is open: ghost marks + ghost path in the viewport, change list in the tray (mark added / moved /
  gait changed, predicted times), Accept / Reject. Hand edits to a ghost mark before Accept — open question.

## Flow (one turn)

prompt → agent reads places + the take's current marks → writes a proposal (mark ops) → calls the solve preview →
adjusts (unreachable mark, travel time impossible for the gait, ...) → presents → user Accept (one undo step, marks
written through the atomics) or Reject (nothing written).

## Out of scope (v1)

A cross-character arrival-cue primitive (schema change, separate decision); island-level preview (BA1b); bakes (R3); camera / prop takes (R4); renaming prims (lead 2026-10-12:
too complex across shots); bake output of any kind (artifacts, records, activation, take sheet).

## Lead answers (2026-10-12)

1. Hand-edit before Accept: **"can hand-edit"**. Ghost marks are draggable/editable in the proposal; the solve preview
   re-runs on each edit; Accept writes the edited proposal.
2. **"is the agent editing takes, or is the agent editing the blocks that will generate the final sim of the take? i want
   the latter, not the former."** The agent edits the BLOCK — the Route take's authored inputs (marks, beats, events)
   that the bake turns into the simulation. It never touches bake output: artifacts / caches, bake records, take
   activation, the take sheet. Default (mine, two-way door): it edits the selected character's current block in the
   shot, and creates one (`create_route_take`) only when the character has none.
3. **"beats, events and marks"** — all three in v1 (`add_/set_/remove_/reorder_route_beat` / `_event` / `_mark`).
4. Lead: "i believe we don't have the place references currently; please check in any case." Checked — see below.

## Multi-character v1 (verified against theatre_py 2026-10-12)

What exists: **moments** (`create_moment` / `set_moment` / `add_moment_participant` / `add_moment_exchange` / ...):
an interaction of 2+ Character takes at a spot place (talk, faceEachOther, shove, takedown, tackle, fight). INTENT ONLY:
kind, place, preferred direction/entry, participants {take, role, slot, mark, index}; asset, alignment and timing are
bake output and refused as input. It inserts a `moment` chip beat into each participant's route file. **Groups**
(formations, groupMark places). **Islands**: `querylib.get_shot_direction` derives them (union-find over moment
participants and group members) with a dependency DAG, and reports `cycles` / `deadlocks` as non-bakeable islands.

Limits, stated (main agent's assessment; the lead ruled with these on the table):
1. **No arrival cue primitive.** "When Bro reaches the door, Paler turns" is not expressible: beats are idle / turn /
   lookAround / sitOn / standUp / lookAt (disabled until spike S4) / moment chips; events are vault / hurdle / mantle.
   The agent maps a cue onto a moment (e.g. faceEachOther + duration) or says it cannot. A real cue primitive is a
   route-file schema change = ONE-WAY DOOR, a separate lead decision, never introduced through the agent.
2. **Preview is per character.** BA1 solves each take alone; a moment makes its participants wait / align at bake, so
   predicted times after a character's first moment are not true. v1 ghosts show paths + the moment chip at its place
   and label post-moment times "unsynchronised". Island-level preview = BA1b (follow-on).
3. **Not simulable together yet.** The baker is N = 1 (LiveProxies == 1, ISLAND TODOs; B3 then island bakes). v1
   multi-character blocks are authored, not proven, until island baking lands.
4. **Integrity gate.** After every proposal (and before Accept) the agent reads `get_shot_direction` and must not leave a
   cycle, deadlock or `link_problems`; Accept refuses if the proposal would create one.
5. **Multi-file proposal.** A moment writes the direction file + every participant's route file. BA3's Accept replays
   all characters' ops as ONE undo step, in `create_moment`'s write order (direction first, then route files by takeId);
   a mid-write failure surfaces as LINK_BROKEN (`repair_moment_links`), never a silent half-proposal.

## Places: what exists (verified 2026-10-12)

- **The data model and atoms exist, Python only** (ADR 67, slice A4): `stagelib.create_place / move_place /
  set_place_slots / delete_place`, read via `querylib.get_shot_direction` (`places`, `moments`, `groups`). A place is
  `{kind: sit | spot | groupMark, location, facing, slots[{location, facing, role}], anchor_prim_path}` in the shot's
  direction file (`{shot}/takes/_direction/...`), stored in its anchor prim's frame (follows the anchor; a deleted or
  renamed anchor = ORPHANED). Beats reference them (`sitOn` needs `place_ref` + `place_slot`); moments require one.
- **Not there:** no C++ / UI anywhere in the plugin (no PlaceRef in Source), and no place is authored in any cor
  sequence. So for users they effectively do not exist yet — the lead's impression is right in practice.
- **They are not landmarks.** The three kinds are sit sockets, moment spots and group marks ("a location characters go
  TO" with slots). "Walk to the door" does not need a place: a mark takes a plain `location`.
- **So BA2 is a landmark census, not places:** resolve "the door" from the stage's named prims (name / kind under
  `/world/{scope}/prp|env`, bounds, nearest nav-reachable point in front of it), plus the existing places from
  `get_shot_direction` for sit / moment use. The agent creates a place only where the beat needs one (a `sitOn`), anchored
  to the prop prim so it follows the prop.

## Proposed slices

- BA1 solve preview handler (C++ solver exposed read-only through the UE bridge) + its Python wrapper.
- BA2 landmark census (read-only: named stage prims -> reachable approach points; existing places via get_shot_direction).
- BA3 proposal layer (in-memory ops across several takes + the direction file; Accept = atomics in one undo step in
  create_moment's write order, gated on get_shot_direction integrity; Reject = drop) + ghost rendering (paths, marks,
  moment chips, "unsynchronised" times).
- BA1b (follow-on) island-level solve preview.
- BA4 blocking agent (host side: prompt, tool list) + Blocking prompt bar / dock tab.
BA1 and BA2 are independent; BA3 needs BA1's polyline for the ghost path; BA4 needs all three.
