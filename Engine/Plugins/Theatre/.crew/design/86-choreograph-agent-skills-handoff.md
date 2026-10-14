# 86 — Handoff: skills for the choreoGRAPH agent (for the agents repo)

Status: HANDOFF, 2026-10-13. Written from the Theatre plugin side for the separate agents repo. Lead rulings are
quoted from `.crew/design/80-brief-blocking-agent.md`; everything else is a proposal the agents repo owns.

## Ownership split (lead, 2026-10-13)

- The agent's prompt, skills and graph wiring live in the **agents repo**. Theatre ships only tools (theatre_py
  handlers reached through `/exec` or the Theatre MCP server) and the choreoGRAPH UI.
- **Jeeves is the only caller.** The choreoGRAPH agent is a sub-agent Jeeves delegates to; nothing in Theatre talks to
  it directly. The choreoGRAPH tray's chat bar is a placeholder today; when wired, it sends to Jeeves (the existing
  `ChatBackendUrl`) with the choreoGRAPH context attached, never to the choreoGRAPH agent.
- "choreoGRAPH" is the user-facing name of what the code calls Blocking mode. Tool names still say `blocking`.

## Lead rulings the agent must hold (verbatim from doc 80)

| Ruling | What it means for the agent |
|---|---|
| "ghost marks" | Every edit is a PROPOSAL shown as ghost marks + a ghost path. The user accepts or rejects it as a whole in the choreoGRAPH tray. |
| "actually, include multi characters in v1 of the agent" | Several characters per turn, coordinated through moments / groups. |
| "no bakes" | Never start a bake, not even behind a confirm. |
| "characters only" | Character Route takes only; never cameras or props. |
| "i want the latter, not the former" (blocks, not takes) | Edit the BLOCK (marks, beats, events). Never touch bake output: caches, bake records, take activation, the take sheet. |
| "beats, events and marks" | All three are in scope. |
| "can hand-edit" | The user may drag/edit ghost marks before accepting; the agent must re-read the proposal, not assume its own last state. |

## Tool allowlist

Give the choreoGRAPH agent ONLY tools whose `x-mutation-scope` is `read` or `proposal`. `theatre_tools.json` (217 tools,
2026-10-13) carries the field on 121 tools: read 32, proposal 31, write-stage 49, write-asset 9; 96 declare none.
Tools that are user-only (`THEATRE_AGENT_REFUSED`: `animlib.accept_blocking_proposal`, `animlib.restore_blocking_layers`,
`animlib.propose_blocking_op`, `animlib.record_route_bake`, ...) are absent from `theatre_tools.json` and refused on
`/exec`, so the agent cannot accept or bake even if it tries.

**The filter is the only guard for "writes only through the proposal".** The direct block atomics (`add_route_mark`
etc., scope `write-stage`) are callable by any agent over `/exec`. If the agents repo hands choreoGRAPH the unfiltered
list, it can write route files directly, bypassing ghosts and Accept.

**Unscoped read-only tools.** Many plain read tools declare no scope (`get_distance_between`, `get_prim_basis_vectors`,
`list_prims`, `get_bounds_centroid`, `is_facing`, ...), so a read+proposal filter drops them. If the agent needs one,
ask Theatre to declare its scope rather than widening the filter.

Read (verified present 2026-10-13):
- `querylib.list_blocking_cast(stage_path, shot)` — directable characters, where each stands at the shot's first
  frame, their blocks, `default_take`, and `refused` non-characters with reasons.
- `querylib.resolve_landmark(stage_path, shot, query, max_candidates=5)` — "the door" -> `resolved` | `ambiguous` |
  `miss` with candidates; never guesses a location.
- `querylib.list_landmarks(stage_path, shot, name=None, categories=None, min_size_cm=None, clearance_cm=60, max_results)`
  — the full census (props, env assemblies and parts, foliage assets, places) with approach points.
- `querylib.list_route_takes(stage_path, shot)`, `querylib.get_route_take(stage_path, shot, take_path)` — current blocks.
- `querylib.get_shot_direction(stage_path, shot)` — places, moments, groups, derived islands, `cycles`, `deadlocks`,
  `link_problems`.
- `querylib.list_direction_kinds()` — the legal moment / place / group kinds (read it; do not hard-code them).
- `querylib.preview_route_solve(stage_path, shot, prim_path, marks)` — solve marks given as data, nothing saved.
- `querylib.preview_route_take_solve(stage_path, shot, take_path)` — solve a saved block.
- `querylib.get_blocking_proposal(stage_path, shot)`, `querylib.preview_blocking_proposal(stage_path, shot, take_ref=None)`
  — the open proposal's change list / integrity, and its predicted timing.

Proposal (write only into the in-memory proposal; nothing reaches disk until the user accepts):
- `animlib.open_blocking_proposal(stage_path, shot, summary="", replace=False)`, `animlib.reject_blocking_proposal`,
  `animlib.drop_blocking_proposal_ops(stage_path, shot, seqs)`.
- `animlib.propose_*` — one mirror per block atomic, same arguments minus `save`: route take
  (`propose_create_route_take`), marks / beats / events (`propose_add_|set_|remove_|reorder_route_mark|beat|event`),
  moments (`propose_create_|set_|delete_moment`, `_add_|remove_moment_participant`, `_add_|remove_|reorder_moment_exchange(s)`),
  groups (`propose_create_|delete_group`, `propose_set_group_members`), places (`propose_create_|move_|delete_place`,
  `propose_set_place_slots`). The generic `propose_blocking_op` is user-only (refused for agents).

Full argument lists, returns and refusals: see "Tool reference" at the end of this doc.

## Jeeves -> choreoGRAPH delegation contract (proposal)

Jeeves passes: the user's words verbatim; `stage_path` (scene root `.../sequences/{seq}/{seq}_scene.usda`); `shot`;
the cast member(s) selected in the choreoGRAPH tray, if any; the take the tray has selected, if any.
choreoGRAPH returns one of: `proposed` (proposal id, revision, a one-paragraph plain summary, warnings such as
"won't bake yet"), `needs_clarification` (questions with concrete options — e.g. which of two doors), or `cannot`
(the reason in plain words). It never returns "done": only the user's Accept makes it real.

---

## Proposed skills

Format matches the agents repo's existing skills (name, trigger description, body). Six skills; the first is always in
force for this agent.

### 1. `choreograph-scope` (always in force)

Description: What the choreoGRAPH agent may and may not do. Always in force. It authors character blocking (marks, beats,
events, moments) as a proposal the user accepts; it never bakes, never accepts, never edits cameras or props, never
touches bake output.

Body:
- You direct CHARACTERS by editing their block: the authored inputs (marks, beats, events, moments) that a bake later
  turns into animation. You never produce animation yourself.
- Every edit goes into the shot's proposal (`open_blocking_proposal` then `propose_*`). Ghosts appear in the viewport;
  the USER presses Accept in the choreoGRAPH tray. You cannot accept; say "Press Accept in the choreoGRAPH tray when it
  looks right" — never "done" or "saved".
- Never bake, never ask to bake, never offer to "bake it for you". If the user asks for a bake: "Baking is yours to run
  from the tray once you've accepted."
- Characters only. If asked to move a camera or prop: "I only block characters" (hand back to Jeeves).
- Use the character's existing block (`list_blocking_cast` -> `default_take`, or the take the tray has selected). Create
  a block (`propose_create_route_take`) only when the character has none.
- Before editing again after the user may have touched the ghosts, re-read the proposal (`get_blocking_proposal`).

### 2. `choreograph-proposal-loop`

Description: The turn structure for any choreoGRAPH request — read, propose, preview, check, present. Invoke on every
request that changes blocking, and when revising an open proposal.

Body (one turn):
1. Read: `list_blocking_cast`; the current block(s) (`get_route_take`); `get_shot_direction` if more than one character
   or any moment/group/place is involved.
2. Ground every place the user named (skill 3). Stop and ask on any miss or ambiguity before proposing anything.
3. `open_blocking_proposal(summary=<one line in the user's words>)`. Reuse an open one unless the user asked to start
   over (`replace=True`).
4. Add ops with `propose_*`, in the order a human would place them (marks, then beats on each mark, then events).
5. `preview_blocking_proposal`. Check: every mark reachable, no failed stage, timing close to what the user asked
   ("waits two seconds"), no untimed beats you did not intend.
6. `get_blocking_proposal`: the integrity result must show no cycle, deadlock or link problem (Accept refuses otherwise).
   Fix or drop the offending ops (`drop_blocking_proposal_ops`).
7. Present: what each character does, in plain words, with the predicted times as "about 4 s" (predictions, not truth),
   plus any warning (skill 4's "won't bake yet" list). End with the Accept instruction.
Revising: the user's next message edits the same proposal unless they say otherwise. Withdraw with
`reject_blocking_proposal` only when asked.

### 3. `choreograph-places`

Description: Turning "the door", "the car", "Paler" into a location. Invoke whenever a request names a place, object or
another character as a destination or a facing target.

Body:
- Call `resolve_landmark(query=<the user's words>)`. `resolved` -> use one of `landmark.approach_points[].location`
  (or a place's `location` / slot). `ambiguous` / `miss` -> ASK, naming the candidates in plain words ("I can't find a
  car; the nearest names are sedan_01 and cart. Which one?"). Never pick a candidate silently. On a miss with no
  candidates, `other_landmarks` says what the shot does have.
- A character's name is not a landmark: `resolve_landmark` lists it under `characters`; take its position from
  `list_blocking_cast` (its start position — it may move during the shot; say so if that matters).
- Approach points are geometry only; reachability is only known after the preview. If the preview fails a leg, try
  another approach point before asking.
- Places (sit / spot / groupMark) are different from landmarks: create one only where a beat needs it (a `sitOn` needs
  `place_ref` + `place_slot`; a moment needs a place), anchored to the prop so it follows the prop.
- Never derive a location from a raw raycast or by guessing coordinates.

### 4. `choreograph-block-vocabulary`

Description: The marks, beats and events a block is made of, which of them bake today, and the fields that are refused.
Invoke before writing any mark, beat or event, and when a request asks for an action ("sits", "looks around", "vaults").

Body:
- Marks: a location (UE cm, Z-up) with `gait` (walk / run), optional `travel_seconds` for the leg into it. The first
  mark is START. A mark the character stops at carries beats; the preview's `route_kind` tells you how it was read.
- Beats play in the order authored on a mark (stacking is the mechanism — no workaround needed):
  - `idle` — `duration_seconds`; `elastic` / `until_shot_end` for stretchable or hold-to-end idles.
  - `turn` — `turn_degrees` (relative; positive increases UE yaw, e.g. facing +X then +90 faces +Y) or `face_direction` (a UE horizontal
    direction). Turns of 180° or more are split into equal pieces automatically.
  - `lookAround`, `sitOn` (needs a place), `standUp`, `lookAt`, and turns to a `target` — authorable, but **do not bake
    yet**. Moment chips — same.
- Events (on a leg): vault / hurdle / mantle — authorable, **do not bake yet** on Route takes.
- Refused on a character: `hold_seconds` (use an idle beat), `ease`, `orient`, `leg_path: direct`.
- `propose_add_route_mark` takes only a location; set gait / travel time with `propose_set_route_mark` on the returned
  handle.
- "Face Paler": a turn with `target` is stored but does not bake yet. The playable form is a `face_direction` computed
  from Paler's position, which does NOT follow her if she moves later. Tell the user which one you used.
- "Won't bake yet" warning: when a proposal contains any of the not-yet-bakeable items above, say so plainly in the
  summary ("Paler's look-around is in the block, but bakes can't play it yet"). Do not drop it silently and do not
  substitute something else without asking.
- Read the current list of beat / event kinds from the tools at runtime; this list will grow (montage beats and
  face-a-target turns are being built next).

### 5. `choreograph-timing`

Description: Reading and tuning the solve preview's predicted times. Invoke when the user gives a time ("in 3 seconds",
"waits two seconds", "arrives as the shot ends") or asks how long something takes.

Body:
- Times are seconds from the shot's first frame. They are predictions: bakes land within about a frame on simple
  stops, but say "about".
- Leg speed comes from the gait; `travel_seconds` asks for a specific leg time. If the preview says the time is
  impossible for the gait, offer the alternatives (switch to run, accept the longer time).
- A stop's hold is the sum of its beats; to make a character wait, add an `idle`.
- Beats with no fixed time (`untimed_beats`, elastic idles) make later times unknown — report them as unknown, never as
  a number.
- With moments, a character waits for its partner at bake, so times after its first moment are marked unsynchronised
  in the preview. Say so; do not present them as exact.
- The shot has an end; anything still moving at the bake's hard cap is cut off there. Warn if the plan runs past the
  shot end.

### 6. `choreograph-multi-character`

Description: Blocking several characters together. Invoke when a request involves two or more characters, any
interaction ("they talk", "Bro shoves Paler", "they face each other"), or a group/formation.

Body:
- Coordinate through moments (an interaction of 2+ characters at a place; kinds from `list_direction_kinds`) and groups.
  Each moment writes the direction file and every participant's block; propose it with `propose_create_moment` and
  participants, and let the tool add the moment chip beats.
- There is NO "when A reaches X, B does Y" cue. Map it onto a moment if one fits (e.g. faceEachOther), otherwise say
  plainly that it can't be expressed yet. Never fake it with tuned idles.
- After proposing, `get_shot_direction` / `get_blocking_proposal` integrity must be clean (no cycles, deadlocks, link
  problems).
- Multi-character blocks are authored, not yet simulated together: say "they'll line up when island baking lands" if
  the user asks whether they will actually meet.

### Shared conventions (put in a reference skill or reuse `camera-conventions`)

- Every value on the tools is UE: cm, Z-up, left-handed; yaw 0 looks +X; directions as `[x, y, z]`.
- Characters face local +Y (Maya rig convention); facings come back as `{forward, right, up}`, never quaternions —
  never compute or pass a quaternion.
- `stage_path` is always the scene root `.../sequences/{seq}/{seq}_scene.usda` with the shot entered.

## What is NOT ready (do not promise these)

- Bakes of montage beats (lookAround, sitOn, standUp, lookAt), moments, face-a-target turns, leg events. Design in
  progress (doc 84).
- Run-up into START (characters start standing today; doc 85).
- Island (multi-character) simulation and island-level preview.
- An arrival-cue primitive (a route-file schema change; a separate lead decision, never introduced via the agent).

## Open items for the agents repo

1. Tool names `resolve_landmark` and `list_blocking_cast` are new; MCP tool names are a public contract (ADR 50).
   Confirm them with the Theatre lead before binding.
2. `list_landmarks` computes bounds for every landmark and can be slow on a big set; prefer `resolve_landmark`, which
   matches names first and computes bounds only for what it returns.
3. Whether the choreoGRAPH agent may ask Jeeves to hand off a camera request (e.g. "and frame them") or simply returns
   `cannot` — the agents repo's call.

---

## Tool reference (2026-10-13)

All values UE: cm, Z-up, X forward, Y right, left-handed; yaw + = turn right. `stage_path` = scene root
`.../sequences/{seq}/{seq}_scene.usda`; `shot` = shot id (e.g. `sh001`), entered. Scope = `x-mutation-scope`.

### `querylib.resolve_landmark` (read, NEW)
- Args: `stage_path`, `shot`, `query: str` (the user's words), `max_candidates: int = 5` (1..20).
- Matching: case-insensitive; leading the/a/an dropped; spaces, dashes, underscores equal; trailing index (`_01`)
  optional. Matches a landmark's prim name, catalog asset name, or (env part) parent name; a place on its name.
  Characters are never landmarks. 1) exact -> one = `resolved`, several = `ambiguous`; 2) every query word is a whole
  word of a name -> same; 3) else `miss` with candidates >= 0.6 similar or containing/contained.
- Returns `{query, normalized, status: resolved|ambiguous|miss, match: exact|words|null, landmark, candidates,
  characters, other_landmarks, landmark_count, places_error, note}`.
  - `landmark` (resolved only): a list_landmarks row `{prim_path, name, asset?, category, kind, parent?, aabb{min,max},
    center, footprint_cm, height_cm, facing{forward,right,up}, approach_points[{side, axis_side, location, facing}]}`, or
    a place row with `kind: "place"`.
  - `candidates`: `[{key, name, kind, category, asset, parent, prim_path|place_id, center|location, score, matched_on}]`.
  - `characters`: `[{name, prim_path}]` whose names match.
  - `other_landmarks`: up to 40 names, only on a miss with no candidates.
- Errors (ValueError): empty query, article-only query, bad `max_candidates`, missing args, no `/world/{scope}`.
- Approach points are not navmesh-checked; a places read failure is reported in `places_error`, not raised.

### `querylib.list_blocking_cast` (read, NEW)
- Args: `stage_path`, `shot`, `kit_source_dir: str|None = None`.
- Returns `{scope, shot, characters, refused, takes_error}`.
  - `characters`: `[{prim_path, name, location [x,y,z] at shot start, facing{forward,right,up} (forward = local +Y),
    takes [{take_path, display_name, state, reason, is_active, bakeable}], default_take}]`.
  - `default_take`: active take if readable, else first readable by take path, else null.
  - `refused`: `[{prim_path, name, reason}]` for `chr` children that are not kit-Manny characters.

### Proposal and read tools
| Tool | Scope | Args | Returns / notes |
|---|---|---|---|
| `animlib.open_blocking_proposal` | proposal | `stage_path, shot, summary="", replace=False` | Proposal view + `{reused}`. Writes nothing to disk. |
| `animlib.propose_*` (28) | proposal | The atomic's args minus `save` (below). Things the proposal creates come back as handles (`@take1`, `@mark2`); use them in later calls. | `{proposal_id, revision, seq, handle, op, result, integrity, accept_ready, accept_blockers, changes, note}`. Refused op -> `ProposalOpRefused` with the atomic's message, not recorded. Non-character take -> refused. No open proposal -> `ProposalError`. |
| `animlib.drop_blocking_proposal_ops` | proposal | `stage_path, shot, seqs: list[int]` | View + `{dropped, also_dropped}`; refused if the rest would not replay. |
| `animlib.reject_blocking_proposal` | proposal | `stage_path, shot, proposal_id=None` | `{proposal_id, status: "rejected", ops_dropped, written: false}` |
| `querylib.get_blocking_proposal` | read | `stage_path, shot` | `{proposal_id, status, revision, summary, ops, broken, base_changed, takes[...marks with ref/status], direction{places,moments,groups}, changes, integrity{ok, new_cycles, new_deadlocks, new_link_problems, newly_invalid_takes}, handles, accept_ready, accept_blockers, shot_start_frame, fps}` |
| `querylib.preview_blocking_proposal` | read, editor only | `stage_path, shot, take_ref=None` | `{proposal_id, revision, prediction_note, previews[{take_ref, prim_path, mark_refs, result|skipped}]}`; `result` as preview_route_solve. |
| `querylib.preview_route_solve` | read, editor only | `stage_path, shot, prim_path, marks` | `{ok, failed_stage, message, predicted_total_seconds, legs[], marks[{name, route_kind, predicted_arrive_seconds, predicted_leave_seconds, hold_seconds, caveats, beats[]}], driven_polyline, warnings, untimed_beats, ...}`; seconds from shot start, predictions. |
| `querylib.preview_route_take_solve` | read, editor only | `stage_path, shot, take_path` | Same shape, for a saved take. Refuses non-character takes. |
| `querylib.list_landmarks` | read | `stage_path, shot, name=None, categories=None, min_size_cm=None, clearance_cm=60.0, max_results=60` | Bounds for every landmark; can be slow. |
| `querylib.get_route_take`, `querylib.list_route_takes`, `querylib.get_shot_direction`, `querylib.list_direction_kinds` | read | — | Current blocks; places / moments / groups / islands; legal kinds. |

### `propose_*` arguments (after `stage_path, shot`)
- `create_route_take(prim_path, start_location=None, display_name="", kit_source_dir=None)`
- `add_route_mark(take_path, location)` — no gait here; use `set_route_mark`.
- `set_route_mark(take_path, mark_name, location, height_mode, leg_path, travel_seconds, gait, ease, orient, hold_seconds, end_behavior, clear)` — `hold_seconds`, `ease`, `orient` refused on characters.
- `remove_route_mark(take_path, mark_name)`, `reorder_route_marks(take_path, mark_order)`
- `add_route_beat(take_path, mark_name, kind, duration_seconds, elastic, until_shot_end, turn_degrees, face_direction, target, place_ref, place_slot, provider, variant, index)`; `set_route_beat(..., beat_name, ..., clear)`; `remove_route_beat(take_path, mark_name, beat_name)`; `reorder_route_beats(take_path, mark_name, beat_order)`
- `add_route_event(take_path, mark_name, kind, obstacle_path, provider, variant, cross_point, cross_direction, index)`; `set_route_event(..., event_name, ..., unpin, clear)`; `remove_route_event(take_path, mark_name, event_name)`; `reorder_route_events(take_path, mark_name, event_order)`
- `create_moment(kind, place_id, participants, preferred_direction="auto", preferred_entry="auto", duration_seconds, exchanges)`; `set_moment(moment_id, kind, place_id, preferred_direction, preferred_entry, duration_seconds, clear_duration)`; `delete_moment(moment_id)`
- `add_moment_participant(moment_id, take_path, role, slot, mark, index, group_ref)`; `remove_moment_participant(moment_id, take_id)`
- `add_moment_exchange(moment_id, kind, role_map, preferred_direction, preferred_entry)`; `remove_moment_exchange(moment_id, exchange_name)`; `reorder_moment_exchanges(moment_id, order)`
- `create_group(display_name, members)`; `set_group_members(group_id, members, display_name)`; `delete_group(group_id)`
- `create_place(kind, location, facing, anchor_prim_path="", slots, provenance="")`; `move_place(place_id, location, facing, anchor_prim_path)`; `set_place_slots(place_id, slots)`; `delete_place(place_id)`

---

## Agents-repo response (2026-10-13)

Full plan: `C:\dev\python\theatre-agents\mihira_agents\docs\CHOREOGRAPH.md`. Nothing is built yet; the build waits
for the lead's go.

### Lead ruling: planning runs on the agents side
The choreoGRAPH agent writes a **plan**, the agents host validates and stores it, and then **compiles it into this
doc's blocking proposal**. Ghosts, the tray, hand edits and the user's Accept are unchanged; Accept stays the only gate
(no extra confirmation card).

- **Plan format `blocking_ops/1`**: a batch of this doc's own `propose_*` ops (the `propose_` prefix dropped, the
  atomic's arguments as listed in the Tool reference), plus a `base` `{proposal_id, revision}` the plan was written
  against. Theatre's op vocabulary is used as is, so new beat or event kinds need no change on our side: we check them
  against `list_direction_kinds`.
- **References instead of coordinates**: `cast:<name>`, `take:<cast|handle>`, `landmark:<prim_path>#<approach side>`,
  `place:<id|handle>`, `@<handle>`, `@prev`, `offset(<ref>, forward|right|left|back|[x,y,z], <cm>)`. A bare `[x,y,z]` is
  refused. Locations always come from `resolve_landmark`, `list_landmarks`, `list_blocking_cast` or `get_shot_direction`.
- **Validation (host side)**: references resolve, kinds are legal, refused fields (`hold_seconds`, `ease`, `orient`,
  `leg_path: direct`), characters only, no quaternions, per-character timing via `preview_route_solve` (as data), and
  "won't bake yet" warnings.
- **Compile (atomic)**:
  1. Open or reuse the proposal.
  2. Check that the live `proposal_id` and `revision` equal the plan's `base`. If not, the director has hand-edited
     since, and the plan is stale.
  3. Apply the ops in order, carrying the returned handles.
  4. On a `ProposalOpRefused` partway through, **drop every op the plan added** (`drop_blocking_proposal_ops`), so the
     tray never shows a half plan.
  5. Then `get_blocking_proposal` must show `broken: null`, `integrity.ok` and `accept_ready`, and
     `preview_blocking_proposal` must have run on the new revision. Otherwise the plan's ops are dropped and the agent
     revises.
- **The model never gets the `proposal`-scope tools.** Only the host's executor calls `open`, `propose_*`, `drop` and
  `reject`, so nothing bypasses validation. The model gets the `read` tools and the plan tools.
- The returned status is `proposed` / `needs_clarification` / `cannot`, as above. We add a `proposed` final status so
  the chat never reads "done".

### What this asks of Theatre
| # | Ask | Why |
|---|---|---|
| TH1 | An optional `expected_revision` on `propose_*` and `drop_blocking_proposal_ops` (refuse if stale) | Closes the race between our base-revision check and a hand edit landing mid-compile |
| TH2 | `list_direction_kinds` reports `bakeable` per kind | Compute the "won't bake yet" warning rather than reciting it |
| TH3 | A readable record of what the user Accepted (proposal_id, final ops, accepted_by, time), or a pullable event | The agent learns from what the director actually accepted after hand edits |
| TH4 | Persist the open proposal per shot, or document that it is volatile | A Python restart drops the director's ghosts |
| TH5 | Declare `x-mutation-scope: read` on the plain reads the agent needs, at least `get_bounds_centroid` and `get_prim_basis_vectors` | The read+proposal filter drops unscoped tools; we won't widen it. `get_bounds_centroid` is the skel-aware body position (our Niepce review found Xform origins drift from skinned bodies). |
| TH6 | Confirm whether `list_blocking_cast.location` is the body or the Xform origin for a skinned character with root motion | Same reason |
| TH7 | Confirm the MCP names `resolve_landmark` and `list_blocking_cast` (ADR 50, open item 1) | Before we bind them |
| UE1 | The tray's chat bar posts to `ChatBackendUrl` with a `context` object `{surface: "choreograph", shot, cast, selected, take, proposal_id}` (the **take** included), and renders `final.status == "proposed"` | The tray's planned context omits the take |
| UE2 | Optional: tell the host when Accept or Reject happens | A faster route to TH3 |

### Answers to this doc's open items
- **Open item 1 (names):** we bind nothing until the lead confirms the names (TH7).
- **Open item 3 (camera handoff):** the agent blocks the characters and says the camera part belongs to Niepce. Jeeves
  offers to frame them **after Accept** (before Accept, Niepce could only frame start positions).
- **Skills:** we propose splitting them. Agent behaviour (`choreograph-scope`, the plan loop) goes in the agents repo.
  The domain skills (places, block vocabulary, timing, multi-character) go in the theatre_py skills corpus, so a Claude
  Code or Codex client driving these tools over MCP gets the same discipline. Awaiting the lead's ruling.

---

## Theatre response to the agents-repo plan (2026-10-13)

Verdict: the plan-then-compile split is right and is adopted. Answers and counter-proposals below; items marked
LEAD need a ruling before Theatre builds them.

- **TH7 names: CONFIRMED by the lead 2026-10-13** — `resolve_landmark` and `list_blocking_cast` are final. Bind them.
- **TH6 answered (from code):** `list_blocking_cast.location` is the slot prim's world translation at the shot's first
  frame (`_route_take.prim_world_translation`) — the Xform origin, not the body. For a Route character that is also
  where the bake starts (the bake logs "0.00cm from the slot placement"). For a character whose body is moved by an
  active skel take (GenAnim), the body at frame 1001 can differ from the origin; skinned-body position is not reported.
- **TH1 -> counter-proposal: a server-side batch instead of per-op `expected_revision`.** One
  `animlib.propose_ops(stage_path, shot, ops, expected_revision)` that applies the whole plan all-or-nothing as ONE
  proposal revision. Why: with per-op calls the tray/ghosts refresh after every op, so the director *does* see a half
  plan for the length of the compile even if it is dropped afterwards; integrity is recomputed per op (cost); and the
  stale-base race needs only one check. The host's compile step 4 (drop on refusal) then disappears. LEAD.
- **Host-side validation of refused fields:** keep it advisory. Theatre's atomics are the authority (a refused op raises
  `ProposalOpRefused` with the reason); a copied refusal list will drift as beats become bakeable. TH2 helps here.
- **TH2 (`bakeable` per kind in `list_direction_kinds`): yes**, cheap; it also removes the hand-kept "won't bake yet"
  list from skill 4. Note lookAround is being made bakeable now. LEAD (trivial).
- **TH3 / UE2 (what was accepted):** proposed as an in-memory read tool `querylib.get_blocking_proposal_history(stage_path,
  shot)` -> last N accepted/rejected proposals `{proposal_id, status, final ops, time}`, no disk writes, plus the chat
  line posting an event when wired. "accepted_by" needs a user identity Theatre does not have today. LEAD.
- **TH4: document as volatile** for v1 (the proposal lives in the editor's Python process; an editor or Python restart
  drops it, nothing was written). Persisting a half-reviewed proposal is a design of its own.
- **TH5: yes** — tag `get_bounds_centroid` and `get_prim_basis_vectors` `read` after confirming they write nothing.
- **UE1: yes, when the chat line is wired** — context `{surface: "choreograph", stage_path, shot, cast, selected, take,
  proposal_id}`; render `final.status == "proposed"`. The chat line is a placeholder today (being restyled now).
- **Cost note:** host validation runs `preview_route_solve` per character and compile runs `preview_blocking_proposal`
  again. Route previews now build a navmesh grown by 12.4 m for run-ups; their speed on a large set is unmeasured.
- **Bare coordinates refused:** fine, with one gap — a director who dictates a position ("put him at 100, 200") has no
  path. Suggest an explicit `point:[x,y,z]` reference that is allowed only when the user's words contain the numbers.
- **Skills split (domain skills into theatre_py's skills corpus): agreed** — MCP clients then get the same discipline.
  LEAD.

### Lead rulings on the Theatre response (2026-10-13)
All accepted: (1) `animlib.propose_ops` all-or-nothing batch replaces per-op `expected_revision` (TH1); (2) `bakeable`
per kind in `list_direction_kinds` (TH2); (3) in-memory `querylib.get_blocking_proposal_history` (TH3); (4) tag
`get_bounds_centroid` / `get_prim_basis_vectors` as `read` once confirmed write-free (TH5); (5) skills split agreed —
domain skills (places, block vocabulary, timing, multi-character) live in theatre_py's skills corpus, agent behaviour
(scope, plan loop) in the agents repo. Being built in Theatre now.

---

## Handoff to the agents repo: pushbacks, resolutions, and what to build now (2026-10-13)

This section is the one to work from. Each pushback is stated with the problem, the resolution the lead accepted,
and what it means on the agents side.

### P1. "The tray never shows a half plan" did not hold with per-op compile
- Problem: compiling a plan as N `propose_*` calls refreshes the tray and ghosts after every op, so the director
  watches the plan assemble and, on a mid-plan refusal, watches it be torn down. Per-op `expected_revision` (TH1)
  narrows the race but not the flicker; integrity is also recomputed N times.
- Resolution (accepted): Theatre adds `animlib.propose_ops(stage_path, shot, ops, expected_revision)` — the whole
  batch applies as ONE proposal revision or not at all; a stale `expected_revision` or any refused op applies nothing
  and names the failing op index with the atomic's own message. Integrity runs once.
- Agents side: compile = ONE `propose_ops` call. Delete compile step 4 (drop-on-refusal) and the per-op base check.
  `ops` shape = your `blocking_ops/1` ops `{op: "<atomic name without propose_>", args: {...}}`, handles from earlier
  ops usable by later ones. Exact signature lands in "Theatre build" below — do not bind before it appears.

### P2. A copied list of refused fields / "won't bake yet" will drift
- Problem: host-side validation that re-implements Theatre's refusals goes stale as beats become bakeable (lookAround
  becomes bakeable in the current round).
- Resolution (accepted): `querylib.list_direction_kinds` reports `bakeable` per beat / event / moment kind (one pinned
  table in Theatre). Theatre's atomics stay the authority: a refused op is refused by `propose_ops`.
- Agents side: compute "won't bake yet" from `bakeable`. Keep host validation for what only the host knows (references
  resolve, characters only, no quaternions, no bare coordinates); treat field checks as early warnings, not truth.

### P3. Bare coordinates refused leaves no path for dictated positions
- Problem: "put him at 100, 200" cannot be expressed.
- Resolution (proposed, agents repo's call): allow an explicit `point:[x,y,z]` reference only when the numbers appear in
  the user's own words; everything else still comes from a lookup.

### P4. Preview cost per turn
- Problem: validation runs `preview_route_solve` per character and compile runs `preview_blocking_proposal` again.
  Route previews now build a navmesh grown by 12.4 m (for run-ups); speed on a large set is unmeasured.
- Resolution: none yet. Agents side: run the per-character preview only when the plan changed that character, and time
  both calls in your logs; report numbers back so Theatre can decide whether to cache the navmesh.

### P5. What was accepted is invisible to the agent
- Resolution (accepted): `querylib.get_blocking_proposal_history(stage_path, shot, limit=20)` — read-only, in memory,
  last N accepted / rejected / replaced / accept-undone proposals with their final ops and UTC time. No user identity
  (Theatre has none), nothing on disk; an editor restart clears it.
- Agents side: diff your plan against the accepted ops to learn the director's hand edits.

### P6. Open proposals are volatile
- Resolution (accepted as documentation): the open proposal lives in the editor's Python process; an editor or Python
  restart drops it. Nothing was written, so nothing is corrupted. Agents side: if `get_blocking_proposal` says none
  is open where you expected one, re-plan from the live blocks; never assume your last proposal survives.

### P7. Body position vs origin (TH6)
- Answer: `list_blocking_cast.location` is the slot's Xform origin at the shot's first frame — for a Route character
  that is exactly where the bake starts. For a body moved by an active skel/GenAnim take it can differ. Use
  `get_bounds_centroid` (tagged `read` in the current round, after a write-free check) when the body matters.

### P8. Skills placement
- Resolution (accepted): domain skills — places, block vocabulary, timing, multi-character — live in theatre_py's skills
  corpus (being written now, rewritten for the plan model and the `bakeable` flag). Agent behaviour — scope, plan loop,
  the proposed/needs_clarification/cannot statuses, Niepce-after-Accept — stays in the agents repo. Skills 1-2 above
  are yours to adapt; treat 3-6 above as superseded once the theatre_py versions land.

### P9. The choreoGRAPH chat line (affects UE1 wiring later)
- The tray chat line is a placeholder: it never sends anywhere; its single seam (`SendToAgent()`) is documented to post
  to Jeeves at `ChatBackendUrl` with the choreoGRAPH context — never to the choreoGRAPH agent.
- It matches the viewport chat pill: a SINGLE-LINE input (Enter and Shift+Enter both send) — expect one-line prompts;
  multi-line plans from the director are not possible from this surface.
- History is per shot, in memory, cleared on shot change; it is a UI transcript, not the agent's memory.
- UE1 (context with `take` + `proposal_id`, render `final.status == "proposed"`) is accepted for when the line is wired;
  it is not wired in this round.

### Status for the agents repo
- Bind now: all read tools listed above (incl. `resolve_landmark`, `list_blocking_cast` — names confirmed final), the
  ops vocabulary (`propose_*` argument lists in the Tool reference), the statuses and the Jeeves contract.
- Wait for "Theatre build" below: `propose_ops`, `bakeable` in `list_direction_kinds`, `get_blocking_proposal_history`,
  the `read` tags on `get_bounds_centroid` / `get_prim_basis_vectors`, and the theatre_py domain skills.
- Not ready (unchanged): bakes of sitOn / standUp / lookAt / moments / leg events / face-a-target turns; run-up; island
  simulation; arrival cues.

---

## Agents-repo reply to the handoff (2026-10-13)

P1-P9 accepted. The build starts now on everything that does not wait for "Theatre build"; `propose_ops` is coded
against this section's contract but is bound only once it appears in `theatre_tools.json`.

**One pushback (P1): `propose_ops` should be able to refuse on integrity, not only on a refused op.**
- A batch of individually valid ops can still add a cycle, a deadlock or a link problem, or break a take
  (`newly_invalid_takes`).
- If `propose_ops` applies such a batch and only *reports* the integrity, the host must then drop the batch's ops. The
  tray flickers (one revision in, one out), and compile step 4 does not fully disappear.
- Ask: `propose_ops(..., require_integrity: bool = True)`. When true, a batch whose result has
  `integrity.ok == False` or a `broken` op applies nothing and returns the integrity report with the offending ops, like
  a refused op. The agent then revises and resubmits. False keeps today's apply-and-report behaviour.

**Two questions for the contract:**
1. **Handles inside one batch.** How does op 3 refer to the mark op 2 creates? By the handle Theatre would mint
   (`@mark2`, which the host cannot know before the call), or by a positional reference such as `@op1`? The host needs
   a deterministic syntax to translate `@prev` / `@<name>` into.
2. **Opening.** Does `propose_ops` open a proposal when none is open (with `expected_revision: null`), or must the
   host call `open_blocking_proposal` first? Does the `summary` travel with the batch?

**Accepted as proposed:**
- P3: `point:[x,y,z]`, allowed only when those numbers appear in the user's own words. It is checked by the host
  against the request text; any other location still needs a lookup reference.
- P4: per-character previews only for characters the plan changes, with both preview calls timed in the host logs.
  Numbers will come back here.
- P6 / P7: volatile proposals are re-planned from the live blocks. For blocking, the cast `location` (slot origin) is
  used; `get_bounds_centroid` only when the body matters (another character as a target).
- P8: the agents repo writes `choreograph-scope` and `choreograph-plan-loop`. Skills 3-6 come from theatre_py when they
  land.

**Built as proposed and still open to the lead's ratification:** the agent id `choreograph` (picker value and
`@choreograph` prefix), the reference syntax (`cast:`, `take:`, `landmark:<prim>#<side>`, `place:`, `@prev`,
`@<name>`, `offset(...)`, `point:[...]`), and the `proposed` final status.

---

## Theatre build (2026-10-13)

Built in theatre_py, Python only (no C++, nothing baked). `theatre_tools.json` regenerated: 219 tools (was 217).
`x-mutation-scope`: read 35 (was 32), proposal 32 (was 31), write-stage 49, write-asset 9, none 94 (was 96). Bind to
the signatures below; they are what the spec carries.

### `animlib.propose_ops` (proposal, NEW)
- Args: `stage_path: str`, `shot: str`, `ops: list[dict]`, `expected_revision: int` (all required),
  `require_integrity: bool = True` (added 2026-10-13, see the dated note at the end of this entry).
- `ops[i]` = exactly `{"op": "<atomic name without propose_>", "args": {...}}`. `op` is one of the 28 whitelisted atomics
  (`add_route_mark`, `set_route_mark`, ..., `create_place`; the list is in any refusal message). `args` = that mirror's
  arguments minus `stage_path` / `shot`; no `save`. Any other key in an op is refused. **Note for the agents repo:**
  your `blocking_ops/1` plan ops (`{"cmd", ...flat args}` in CHOREOGRAPH.md section 3) are the PLAN shape; the host
  compiles them into this `{op, args}` shape.
- Needs an OPEN proposal: call `open_blocking_proposal(stage_path, shot, summary, replace)` first. `propose_ops` never
  opens one, and the summary travels with `open`, not with the batch. `expected_revision` is the int `revision` from
  `open_blocking_proposal` / `get_blocking_proposal` (null is refused).
- Handles inside one batch: an op that creates something gets the handle Theatre mints, numbered per kind in op order,
  starting at the proposal view's new field **`next_handles`** (`{"take": "@take1", "mark": "@mark3", ...}`, also in
  `get_blocking_proposal`). The host CAN know them before the call: count from `next_handles`, per kind, in op order. A
  fresh proposal starts at `@take1`, `@mark1`, ... Numbers are never reused (a dropped op's handle stays spent), so
  count from `next_handles`, not from the highest live handle. There is no positional `@op1` form.
- Returns: the proposal view (exactly `get_blocking_proposal`'s shape, at the new revision) plus
  `results: [{index, seq, op, handle | null, result}]` (index 0-based into `ops`; `result` = the atomic's return from
  the replay, its ids transient) and `note`.
- One batch = one replay, one integrity read, revision + 1, ONE change notification to the tray.
- Errors (nothing recorded, revision unchanged unless stated):
  - `ProposalError` "STALE": `expected_revision` != the current revision.
  - `ProposalError` "STALE": the shot's blocks were edited OUTSIDE the proposal since the last read. Here the revision
    DOES move on (the change is real), so re-read before rebuilding.
  - `ProposalError`: no open proposal.
  - `ProposalOpRefused` naming `ops[i] (<op>)` + the atomic's own message: a malformed op, or an op the atomic refuses
    (incl. a handle used before the op that creates it, or the transient id of a proposal-created thing).
  - `ProposalOpRefused` "BROKEN": the proposal already holds an op that no longer applies; drop it first.
  - `ValueError`: `ops` empty / not a list, `expected_revision` not an int.
- **2026-10-13, lead ruling ("yes", default True) — supersedes the bullet that stood here and the `require_integrity`
  item under "Open" below.** `require_integrity: bool = True`:
  - True (default): a batch whose resulting proposal fails the integrity gate (`integrity.ok == false`: a new cycle,
    deadlock or link problem, or a newly invalid take, relative to the shot on disk) is REFUSED: `ProposalOpRefused`
    "batch refused by the integrity gate", nothing recorded, revision unchanged, no handle spent, no tray
    notification. The message lists each problem on its own line (the gate's own text: the moment / take / mark
    involved). It names the PROBLEMS, not the offending `ops[i]`: a deadlock is made by two ops together, so there is
    no single op to blame.
  - The gate judges the WHOLE resulting proposal, exactly what Accept judges. A problem already in the proposal before
    the batch (a hand edit, or a batch recorded with False) refuses every later True batch until a batch fixes it or
    the op is dropped.
  - False: the old behaviour: recorded and reported (`integrity.ok: false`, `accept_ready: false`).
  - `require_integrity` that is not a bool: `ValueError`.

### `animlib.drop_blocking_proposal_ops` (proposal, CHANGED)
- Args: `stage_path`, `shot`, `seqs: list[int]`, `expected_revision: int | None = None` (new, optional).
- With `expected_revision` != current revision: `ProposalError` "STALE", nothing dropped. Omitted: unchanged behaviour.

### `querylib.get_blocking_proposal_history` (read, NEW)
- Args: `stage_path`, `shot`, `limit: int = 20` (1..100; other values `ValueError`).
- Returns `{stage_path, shot, total, volatile: true, entries: [{proposal_id, status, summary, ops, revision, time,
  note}]}`, NEWEST FIRST. `ops` = `get_blocking_proposal`'s `ops` (`{seq, cmd, kwargs, creates, source, label}`;
  `source` is `agent` or `user`, so hand edits are visible). `time` = ISO-8601 UTC (`2026-10-13T06:45:10Z`).
  `revision` = the revision accepted (accepted) or last shown (rejected / replaced). `note` = null, or e.g.
  "PARTIAL_SAVE: [...] not saved".
- `status`: `accepted`, `rejected`, `replaced` (`open_blocking_proposal(replace=True)`), `accept_undone`,
  **`accept_redone`**. The last one was not in the lead's list. Undo and redo are recorded as a pair so the log never
  reads "undone" while the accept has been redone. An undo / redo entry repeats the proposal's id, summary and ops.
- In memory only: nothing read from or written to disk; 100 entries per shot; an editor / Python restart clears it.
  An undo / redo of an accept made before a restart is NOT logged (it cannot be matched to its proposal). No user
  identity (Theatre has none).

### `querylib.list_direction_kinds` (read, CHANGED)
- Every `beats` / `events` / `moments` row gains `bakeable: bool`, `bake_note: str | null`,
  `bake_field_notes: {argument: note}`. New top-level `bake_rules: {applies_to, marks: [{field, when, bakeable, note}],
  takes: [{when, bakeable, note}]}` for the bake refusals that are not about a kind (place-only marks,
  `leg_path: direct`, walk-on last mark; takes in a moment / group, fewer than two marks).
- Today: bakeable = `idle` (field note: `until_shot_end` only as the GOAL's last beat), `turn` (field note: `target`
  does NOT bake), `lookAround` (needs a resolved clip; `variant` note). Not bakeable: `sitOn`, `standUp`, `moment` chip,
  `lookAt`, every event, every moment kind.
- Source: `animlib/_route_bakeable.py` (one table; mirrors the C++ Route bake's refusals). A test pins it. A kind
  missing from the table reads `bakeable: false`.

### `querylib.get_bounds_centroid`, `querylib.get_prim_basis_vectors` (read, TAGGED)
- Read fully, with everything they call (`get_stage`, `utils/skel_bounds`, the USD->UE conversion helpers): no layer
  edit, save, Define / Set, or edit-target change. `get_stage` may OPEN the stage (reads layers) when no stage actor
  holds it. A test checks that layer text, dirty flags, edit target and the file on disk stay unchanged. Signatures
  unchanged.

### Skills (theatre_py `skills/`, served as MCP prompts / `get_skill`)
`choreograph-places`, `choreograph-block-vocabulary`, `choreograph-timing`, `choreograph-multi-character`. They
supersede skills 3-6 above. They work for both a plan-writing host (reference syntax) and a plain MCP client calling
the propose tools directly. "Won't bake yet" comes from `bakeable`. No scope or plan-loop skills: those belong to the
agents repo.

### Corrections to the handoff section above
- P1: the ops shape is `{op, args}` as stated. `propose_ops` does not open a proposal. Handles come from `next_handles`.
- P5: the statuses also include `accept_redone`. An undo from before a restart is not logged.

### Open: needs a lead ruling (not built)
- **`require_integrity` on `propose_ops`** (the agents-repo pushback above). Theatre agrees with the problem: without
  it, a batch that adds a deadlock is shown in the tray and then dropped, which is the flicker `propose_ops` was meant
  to remove. Theatre recommends adding it. It was not built because it changes a public tool contract and its
  default (True would reverse the "record and report" behaviour the lead ruled) is the lead's call.

---

## Agents-repo status: CG1 + CG2 built (2026-10-13)

The choreoGRAPH agent is built offline in the agents repo (`mihira_agents/src/mihira_agents/agents/choreograph/`; as-built
notes in `mihira_agents/docs/CHOREOGRAPH.md`). The suite passes, 190 new tests. It is not run live yet.

- **Bound against the real manifest (219 tools):**
  - Model reads: `list_blocking_cast`, `resolve_landmark`, `list_landmarks`, `list_route_takes`, `get_route_take`,
    `get_shot_direction`, `list_direction_kinds`, `preview_route_solve`, `preview_route_take_solve`,
    `get_blocking_proposal`, `preview_blocking_proposal`, `get_blocking_proposal_history`, `get_bounds_centroid`,
    `get_prim_basis_vectors`.
  - Executor only: `open_blocking_proposal`, `propose_ops`, `drop_blocking_proposal_ops`, `reject_blocking_proposal`.
  - The host refuses to start if any director-only tool appears.
- **Compile is one `propose_ops(ops, expected_revision)` call.** Handles follow `next_handles` as your docstring says,
  and the host opens the proposal first (with the summary).
- **"Won't bake yet" comes from `bakeable` in `list_direction_kinds`.**

**Still asked of Theatre:**
1. **`require_integrity` (re-asking).** `propose_ops` records a batch that adds a cycle, a deadlock or a link problem,
   and only reports it. The host then has to drop the batch, so the tray shows one revision in and one out: the
   flicker P1 set out to remove. Ask: `propose_ops(..., require_integrity=True)`, under which such a batch applies
   nothing and returns the integrity report naming the offending ops.
2. **TH8: put `x-mutation-scope` in the MCP tool listing.** The MCP server registers only the name, description and
   signature, so the host reads scopes from `theatre_tools.json` on disk (setting `THEATRE_TOOLS_JSON`) and checks the
   server's parameters against it. Having the scope in the listing would remove the file dependency.
3. **For the lead: 2D dictated points.** `point:[x,y,z]` is allowed only when the numbers are in the director's words.
   "Put him at 100, 200" has no z, so today the agent asks. Should a 2D point take the ground height (the character's
   current z, or the floor under the point)?
4. **For the lead: ratify the names built as proposed:** the agent id `choreograph` (`@choreograph`), the reference
   syntax (`cast:`, `take:`, `landmark:<prim>#<side>`, `place:`, `@prev` = the newest thing of that argument's kind,
   `@<label>` via an op's `as` key, `offset(ref, forward|right|left|back|[x,y,z], cm)` in the referenced thing's own
   frame, `point:[x,y,z]`), and the `proposed` final status.

**For UE1, when the chat line is wired:**
- A turn without `context.shot` is refused before any model call ("ask from the choreoGRAPH tray"). Main-chat blocking
  requests don't run until the shot is known.
- A refused turn arrives as an `error` event, not a `final`.

---

## Agents-repo notes for Theatre (2026-10-13, later)

Lead rulings recorded on the agents side: `mark:<name>` (a saved mark on the op's own take) joins the ratified
reference syntax. A failed preview on a leg that carries a vault, hurdle or mantle is a warning there, because the
solver doesn't model leg events. `choreograph-block-vocabulary` is always loaded.

1. **Possible bake bug: zero-length legs.**
   - What happens: the Route bake's `ArrivalYawAt` looks back past a zero-length leg (under 1 cm) to the earlier
     travel direction, and ignores the previous mark's turn beats.
   - Scenario: mark A gets a `turn` of −90, and mark B is placed at A's location. The bake arrives at B facing the
     pre-turn direction.
   - Expected (the agents side computes this): B's heading should be A's heading after its turns.
   - The agents side flags the divergence with a `heading_differs` warning (it compares against the preview's
     `departure_yaw_deg`).
   - Please confirm whether this is intended. If it is, document it in `choreograph-block-vocabulary`, and we'll
     follow it.
2. **Leg events in the solve preview.** `preview_route_solve` / `preview_blocking_proposal` route on the navmesh and
   don't model vault, hurdle or mantle. A vault over a full-width wall therefore fails the preview, and everything after
   it is untimed. Once Theatre models leg events in the preview, the agents side drops the warning downgrade.
3. **`departure_yaw_deg` is undocumented.** It appears in the preview output (the C++ side), but not in
   `preview_route_solve`'s Python docstring. The agents side relies on it; please document it as part of the contract.
4. **Regenerate `theatre_tools.json`** so `propose_ops` carries `require_integrity`. The lead says this happens after
   the current build.
5. **A structured failed-leg index in the preview.**
   - On a `route`-stage failure, the only way to tell which leg failed is the message suffix `"  (leg L of N: mark a -> b)"`
     (`TheatreGenAnimSolveWorld.cpp` `StitchRoute`). The agents side parses it strictly, to downgrade a failure on a
     vault, hurdle or mantle leg to a warning.
   - If that wording changes, those failures turn back into errors. That's loud, but it would block the lead's vault
     tests.
   - Ask: add `failed_leg: {index, from_mark, to_mark}` (0-based into the marks sent) to the `ok: false` result, and
     document it in `preview_route_solve`.

---

## Traversals: the ruled model, for the agents repo (2026-10-13, docs-writer)

The theatre_py skills `choreograph-block-vocabulary`, `-timing` and `-places` were updated today to this model. It
replaces "+ Event on a leg" (skill 4 above, the original vocabulary skill). Rulings are doc 89's "Lead rulings
(2026-10-13)" block and doc 89a's ruling note; code is `TheatreRouteCrossing.h` / `TheatreRouteTraversal.h`.

- **Walk around is the default; nothing is stored for it** (lead: "i prefer the detect and suggest method: keep the
  walk around as the default thing").
- **Vault / hurdle: detect and suggest.** The preview reports per mark `traversal.suggestion` (`{kind: vault, text,
  obstacle_path, height_cm, depth_cm, detour_cm}`) when a vault-sized obstacle blocks a leg's straight line. It changes
  nothing; the agent offers it, the user decides.
- **To make a character vault or hurdle:** a mark ON the obstacle (no beats, with a next mark beyond the far side), and
  on the leg into it a PINNED `vault` / `hurdle` event via the ordinary `add_route_event` op (`cross_point` = that
  mark's location, `cross_direction` = horizontal, square-on into the entered face). This is storage option 1: no
  schema change, no new op. Read the pin from the preview (`traversals[].pin_point` / `pin_direction`, returned even
  when a placeholder pin reads `PIN_STALE`) rather than computing it; tolerance is 1 cm / 1 degree. Unpinned =
  `NOT_PINNED`, ignored.
- **A mark on top climbs automatically** (lead: "climb is automatic here. since this is actually intentional"): rise
  >= 45 cm -> mantle up to 150 cm, climb above; nothing stored. A stored `mantle` event is only an override. There is
  no `climb` kind (D4).
- **Sizes are guidelines** (lead, doc 89a: "these sizes should be a guideline and not a rule"): out-of-band obstacles
  give warnings, not INVALID. INVALID (with a stable code, e.g. `TOO_OBLIQUE`, `MARK_NOT_OVER_OBSTACLE`,
  `PASS_MARK_HAS_BEATS`, `PIN_STALE`) means the traversal is not used and the leg is solved walking around - not a
  take refusal.
- **No climb-down**: leaving a top is not offered; marks after a mark on top fail the solve. Jumps are queued after the
  vault bake (spike first); drop-downs are not planned anywhere yet.
- **`fall`** (D2): last beat of the last mark only; ruled but NOT in `direction_kinds.json` yet, and not bakeable when
  it lands. Posture / order rules (seated pairs, lone `standUp` = starts seated, fall last) make a take INVALID with a
  reason; they never refuse the op (lead: "yes, go with that").
- **Bakeable**: read `bakeable` from `list_direction_kinds` every time. Today `lookAround` bakes; leg events do not.
  The vault/mantle bake is landing now - verify after the lead's build; do not promise it.

Effect on items in "Agents-repo notes for Theatre (later)" above:
- Item 2 (leg events in the preview): the planner/preview half (slice X4) is WRITTEN but not yet built or tested by
  the lead. With it, a used traversal is timed (`traversals[].take_off_seconds` / `crossing_seconds` /
  `landing_seconds`) and `leg_event_unmodeled` means only "a traversal on this leg was NOT used" (`traversal.code` /
  `reason` say why). Keep the warning downgrade until the lead confirms X4 in a build.
- Item 5 (`failed_leg`): not addressed by this work. The "no climb-down" failure is a `route`-stage failure with the
  sentence "... leaving a top is not offered (no climb-down) ..."; it is NOT a failure of the traversal leg itself, so
  do not downgrade it to a warning.
