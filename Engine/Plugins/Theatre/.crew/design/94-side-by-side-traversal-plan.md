# 94 - Side-by-side traversal: syncing characters at named marks (plan)

Status: PLAN, 2026-10-23. Read-only research pass; nothing built. Author: architect agent (main agent's brief).
Nothing below is a lead ruling unless it is quoted with its file. The three decisions in section 1 are the lead's approval of
the main agent's recommendations (2026-10-23), recorded as such; every other call here is MINE (architect) and says so.

---

## 0. Summary for the lead (plain language)

**What this is.** Two or more characters running, vaulting, mantling and jumping alongside each other. They never touch, so
each one stays in its own simulation exactly as today. The new parts: the director says "B arrives at its m005 when A arrives
at its m004 (optionally 0.5 s later)", B's legs are re-timed to make that true, and the tool warns when two characters come too
close.

**The big finding: most of the plumbing already exists, and it is NOT the "islands" path.**
- The Python shot model already has a **dependency** graph between takes, separate from islands: "dependents DEPEND, they never
  join" (`_route_islands.py:6-17`, lead ruling quoted in section 2.2). It already orders takes target-first (`topo_order`,
  `_route_islands.py:228-248`), already refuses loops naming every link (`:251-288`), and already marks a dependent take out of
  date when what it depends on is re-recorded (`_route_shot.py:25-30`). A sync is one more kind of dependency. Both characters
  stay **solo takes**, so the baker, which only bakes solo takes today (`TheatreGenAnimBaker.cpp:2349-2363`), can bake them
  without the multi-character island simulation (F1).
- **Moments and groups are the wrong tool.** Both join characters into one island, and an island does not bake. A group in
  particular is a trap: an agent that puts two runners in a "group" makes both unbakeable.
- The solver already has every knob a re-time needs: a leg's travel time (solved exactly, ramps included), gait staging
  walk -> run -> sprint for an auto leg, and an "infeasible" flag when the time cannot be met (`TheatreGenAnimSolver.h:22-29`,
  `:160-176`). The re-time feeds it different numbers from outside; the solver itself does not change, so **GenAnim is untouched**.
- The route file's beat schema already anticipated this: elastic beats "Absorb slack (moment waits, synced arrivals)"
  (`69-ADR-route-marks-beats-leg-events-schema.md:87`); the timing code says slack "comes only from moments / synced arrivals"
  (`TheatreRouteTiming.h:33-35`).
- A close-approach warning already exists for GenAnim takes (one warning per close stretch, closest point named:
  `TheatreGenAnimProximity.cpp:31-106`), and Route takes already have a baked root-path reader (`querylib.get_route_trajectory`).

**Where I push back on the brief.**
1. "Out of date through the ONE fingerprint rule" is the wrong mechanism for "the leader changed". The fingerprint is for code and
   settings; showing "SOLVER CHANGED" because A was re-recorded would put the wrong words on the card. A leader change goes through
   the take's input hash, the same way a look-at target already does (section 5.3). The fingerprint only gets a key for the sync
   code's own version, present only on synced takes (bumping the Route code version instead would mark **every** Route take out of date).
2. "Leader dirty means follower dirty" is too strong. B depends on ONE number from A: A's arrival time at A's m004. If A is edited
   after m004, B is still right. The follower is made dirty only when that number changes (section 6).
3. "Cycles refused": the house rule is "validity, not edit blocks" (CLAUDE.md, lead 2026-10-13). So the tray simply never offers a
   leader that would make a loop, the agent's batch check already refuses new loops, and anything that slips through shows the
   existing "loop" problem and does not bake.

**Decisions I need from you (section 9):** where a sync is stored (a file-format change - a one-way door, recommended: on the
follower's mark); what an early follower does (recommended: wait in an elastic beat if you authored one, else slow down but never
below a natural walk, else wait at its last stop); the clearance distance ("two body widths" read literally is 136 cm, the existing
GenAnim default is 68 cm "capsules touching"); and whether the gait B speeds up to carries on past a synced pass-through mark.

**Size:** 9 slices, each about a day or less (section 10). Clearance can ship first, on its own. No slice changes GenAnim's bake;
the gate (sh001, md5 `a0384c7a`) is re-run after every C++ slice anyway.

---

## 1. The lead's decisions (approved recommendations, 2026-10-23, as relayed in the main agent's brief)

These are recorded as the lead's approval of the main agent's recommendations. The words below are the brief's, not verbatim lead
quotes.

1. **Sync at named marks only.** "B arrives at its m005 when A arrives at its m004", optionally with an offset ("B 0.5 s behind A
   at m005"). No continuous formation / spacing following in v1.
2. **A named leader.** The director names who leads; only the follower's timing adapts, within what its gaits and clips allow
   (running clips need their entry speed, run-ups need distance). Never mutual adjustment. When the follower cannot make it: amber
   on the card naming the shortfall (e.g. "B is 0.4 s late at m005 even at sprint"), never faked timing.
3. **Clearance is a warning.** Compare the characters' solved / baked root paths over time; any frame closer than about two body
   widths (agent radius 34 cm in settings) is an amber warning naming marks / times; the take still records. Not a block.

Grounding already in force:
- CLAUDE.md "choreoGRAPH": grouped solves are DIRECTED - lead 2026-10-14: *"will have to directed. the director's word is gospel."*
- Route-baker/11 auto-gait carry, lead 2026-10-23 as quoted in `TheatreGenAnimSolver.h:443-444`: *"don't slow down unless the
  director tells it explicitly ... if the transition is on auto, then let it run along and get to the final mark faster"*.
- Doc 64 R4 (`64-brief-shot-simulation.md:68-70`): *RULED: "agree" to the recommendation that the sim detects space-time conflicts
  and proposes events, and the director accepts or moves them.* Clearance-as-warning is the detect half; proposing fixes stays later.

---

## 2. What exists today (and what this builds on, replaces or must not use)

### 2.1 Multi-character data in the files

| What | Where | Use here |
|---|---|---|
| Moments (participants, exchanges, place) in the direction file; a `moment` chip beat in each participant's route file | `animlib/create_moment.py`, `_direction_moments.py`, ADR 68 | **Not used.** A moment joins an island; its sync rule is mutual: *"Sync rule: a moment starts when every participant is in its slot. Early arrivers wait (fillable)."* (`65-brief-directed-blocking-and-route-take.md:37`). That is the opposite of decision 2 and belongs to fights later. |
| Groups ("a crowd, a squad ... share a formation") | `animlib/create_group.py:1`, `_route_shot.py:437-438` | **Not used, and a trap**: a group joins its members into one island (`_route_islands.py:6-9`), which does not bake. The agent skill must say so (slice S9). |
| Islands = union of moment participants and group members | `_route_islands.py:107-128`, `_route_shot.py:436-443` | **Not used.** Syncs never join islands. |
| Dependency graph between islands: "solved after, staled by, never co-simulated with the target" | `_route_islands.py:12-19`, kinds `beatTarget`, `placeAnchor`, `cameraAim`, `cameraFocus` (`:36-41`) | **Reused.** A sync is a fifth kind, `syncMark`. |
| Ordering targets before dependents | `topo_order`, `_route_islands.py:228-248`; exposed as `bake_order` (`_route_shot.py:586`, `:756`) | **Reused** for preview and batch order. |
| Loops refused with every link named | `dependency_cycles` / `assert_plannable`, `_route_islands.py:251-288`; problems put on the island, which makes it not bakeable (`_route_shot.py:567-572`, `:715`) | **Reused** as is. |
| A dependent's input hash holds the identity of its target's ACTIVE bake, not the target's authored data | `_route_shot.py:25-30`, `_dep_edges_and_tokens` `:354-380` | **Reused, with a sharper token** for syncs (section 5.3). |
| Per-mark baked arrival / leave seconds, from the shot's first frame | `_route_bake_records.py:10`, `:46-54`, attribute `theatre:route:bake:arriveSeconds` (`:103`) | **The leader's number the follower syncs to** in a bake. |
| Generic input-hash walk: every authored attribute of the take spec is hashed, "so a field added later is hashed without a code change" | `_route_shot.py:7-8` | New sync attributes stale the follower automatically. |
| Route schema reader does not reject unknown attributes (`SCHEMA_VERSION = 1`, `_route_take.py:45`, checked only at `:1165`) | | Sync is additive; no schema version bump (my call; see 9.1). |

Lead ruling behind the dependency rule, `73-addendum-lead-rulings-round5.md:112-113`: *"Q4 RULED: a look-at prop (and, by the same
rule, a moving-socket sitter or camera aim) DEPENDS on the other actor's island; it does not join it."* Lead: *"q4 agree depend"*.
A follower syncing to a leader's mark is the same shape: it depends, it does not join. (Applying Q4 to syncs is MY extension; it is
not a separate lead ruling.)

### 2.2 Moments / islands design: what is reusable

- Reusable: the dependency edge type (`DepEdge`, `_route_islands.py:54-78`), cycle finding, topo order, the dependency token idea,
  the "problems make the take not bakeable" path, `get_shot_direction`'s `dependency_edges` / `bake_order` views, the proposal
  integrity gate's "new dependency cycle" check (`_blocking_proposal.py:919`).
- Reusable as a principle: ADR 69's slack rule - "Slack is split across elastic beats in proportion to their authored durations;
  none elastic => an implicit idle 'waiting' segment is solved and shown, never hidden" (`69-ADR...:87`).
- Not reusable: moment chips, the moment precedence / deadlock check (`_route_islands.py:21-24`, `:260-272`), island records with
  several members, F1's co-simulation (doc 88).

### 2.3 Solver, timing, preview, bake

| What | Where | Note |
|---|---|---|
| Blank travel = the gait's natural pace; authored travel = solve the cruise so the whole ramped profile takes exactly that long | `TheatreGenAnimSolver.h:22-25`, `FMarkInput::TravelSeconds` `:116-117` | The re-time's main knob. |
| Auto gait + authored travel stages walk -> run -> sprint by the implied speed | `:26-27` | "Gait choice" comes for free from travel. |
| Explicit gait "hit the time, warn": an explicit gait can be driven OFF its own speed band (`bOutsideGaitBand`) | `:168-176` | **Must not be used by sync** - that is faked timing. Sync caps an explicit gait at its own band. |
| Authored time with a clip on the leg: walks + clip time = the authored seconds; "a walk cruise above 1.4x ... sprint's natural cruise" warns and falls back | `:432-438` | Sync caps at sprint's natural cruise, never 1.4x (decision 2: "even at sprint"). |
| Route-baker/11 auto-gait carry over a PASS - only for a leg with BLANK travel | `AutoGaitCarriesThroughPass`, `:452-463`; on for Route only `TheatreGenAnimSolveWorld.cpp:657` | A sync-shortened leg is no longer blank, so it stages by speed; the leg after it carries that gait (section 5.4). |
| "No arrive-together pacing. This solver has no notion of a formation" | `TheatreGenAnimSolver.h:37` | Stays true: pacing lives outside the solver. |
| One beat-schedule function; elastic idle with no duration = 0 s unless a moment / sync supplies slack | `TheatreRouteTiming.h:33-35`, moment "not timed" `:46` | Sync supplies that slack. |
| One planner for preview and bake: `TheatreRouteTraversal::SolveRouteTake` (navmesh builds, clip selection by gait, re-selection, run-ups) | `TheatreRouteTraversal.h:33-56`, `:394-455` | Expensive (navmesh builds). The re-time must not call it in a loop (section 5.2). |
| Preview is per character: "a moment chip does not synchronise participants here" | `TheatreRouteSolvePreview.cpp:41-47` | The follower's preview needs the leader's arrival first. |
| Baker: solo takes only | `TheatreGenAnimBaker.cpp:2349-2363` | Unchanged: leader and follower are both solo. |
| Kept-result reuse key includes the take's input hash | `TheatreGenAnimBaker.cpp:6657-6726` | Issue for Record after Play (section 6.3). |
| Out-of-date rule: code keys `code`, `route`, `engine` -> BAKE CODE CHANGED; other keys -> SOLVER CHANGED; a key absent on both sides is no change | `TheatreShotSimCommon.cpp:339-423` (`:355`, `:361`) | A per-take `sync` code key changes nothing for unsynced takes. |

### 2.4 Play / Record batch

- Dirty = NeverBaked, MissingArtifact, Stale, SolverDrift (`TheatreRouteButtons.cpp:18-22`).
- Order today: selected tab's character first, then cast order (`TheatreRouteButtons.cpp:53-68`; doc 92 `:165-168`). **Must change**:
  a leader has to be simulated before its follower.

### 2.5 Clearance

| What | Where |
|---|---|
| GenAnim close-approach warnings: one warning per close stretch, closest frame and both positions, 2D centre distance | `TheatreGenAnimEditor/Private/TheatreGenAnimProximity.cpp:31-106`, used `TheatreGenAnimEditorSubsystem.cpp:999-1048` |
| Threshold setting `ProximityWarnCm` (-1 = 2 x agent radius, "capsules touching") | `TheatreGenAnimSettings.h:60-61`, `:180-181`; agent radius 34 cm `:75-77` |
| Viewport alert line style | `TheatreMarkStyle.h:24`, `:53` |
| Route baked root path reader (character root joint in world, UE cm, stored range incl. pre-roll) | `querylib/get_route_trajectory.py:7-32` |
| Doc 88's earlier proposal: closest approach per pair, "two-way default: 2 x Theatre.Nav.AgentRadiusCm = 68 cm; a warning only" | `88-F1-island-simulation-research.md:177` |
| Old live group drive (`TheatreNavGroup`): formation offsets and "arrive together" pacing that rescales speeds on a wall clock | doc 88 `:163-167`: "None of it should be lifted into the baker" | **Not reused.** |

There is **no** time-sampled path for a Route PREVIEW today (no position-at-time function anywhere in `Source/`); the preview has
mark times and a driven polyline only. Preview clearance needs a small new sampler (slice S8).

### 2.6 Existing statements that this plan supersedes (quoted)

- `80-brief-blocking-agent.md:91-94`: *"No arrival cue primitive. ... A real cue primitive is a route-file schema change = ONE-WAY
  DOOR, a separate lead decision, never introduced through the agent."* (main agent's assessment, which the lead ruled with on the
  table). The lead's 2026-10-23 decisions are that separate decision for ARRIVAL syncs; the storage itself (9.1) is still the one-way
  door to ratify. Not introduced through the agent: the agent only gets the proposal tool after the manual one exists.
- `86-choreograph-agent-skills-handoff.md:196-197` and `:216`, and `theatre_py/skills/choreograph-multi-character/SKILL.md:41-46`:
  "There is NO 'when A reaches X, B does Y' primitive ... Never fake a cue with tuned idles." Rewritten in slice S9. (The "never fake
  it with tuned idles" rule stays: the sync IS the primitive, so the agent never needs to fake one.)
- `65-brief-directed-blocking-and-route-take.md:95` lists "Cross-character cues other than the moment sync rule" as out of scope,
  with "wait for cue" belonging to doc 64 events. A mark sync is an arrival cue, narrower than doc 64 events; it does not build
  events.

No existing ruling conflicts with the three decisions. The closest tension is decision 3's threshold vs the existing 68 cm default
(9.3).

---

## 3. Words

- **Sync** (UI: "Arrive with"): on a follower's mark - "this mark is reached `offset` seconds after the leader reaches the leader's mark".
- **Leader / follower**: the take named in the sync / the take that owns it. UI says the character's name, never "leader".
- **Sync window**: the follower's legs the re-time may change for one sync: from the **anchor** (the follower's previous STOP, previous
  synced mark, or START - whichever is latest) up to the synced mark.
- **Target time**: leader's arrival at the leader mark + offset, seconds from the shot's first frame.

---

## 4. Data model

### 4.1 Where a sync lives - on the follower's mark (MY recommendation; one-way door, 9.1)

Three new optional attributes on a route mark spec (`m###`), in the follower's route file:

| Attribute | Type | Meaning |
|---|---|---|
| `theatre:route:sync:leaderTakeId` | string (GUID) | the leader TAKE (`theatre:route:takeId`, `_route_take.py:50`) |
| `theatre:route:sync:leaderMark` | token | the leader take's mark spec name, e.g. `m004` |
| `theatre:route:sync:offsetSeconds` | double | follower arrival minus leader arrival; + = follower later. Unauthored = 0 |

Why on the follower's mark, not a shot-level link in the direction file (the moment pattern, ADR 68):
- It has ONE owner. Decision 2 makes the relationship one-sided; the follower owns its own timing. Moments needed two stores (direction
  file + a chip per participant) and a link-repair tool because they are symmetric.
- It is hashed for free (generic spec walk, `_route_shot.py:7-8`), edited through the existing manual-edit / undo path, carried by
  proposals and restores unchanged (the block snapshot is the route file).
- A shot-level link would stale nothing by itself and need its own hash entry, its own undo, its own proposal mirror.

Why name the leader TAKE (takeId), not the leader character: mark names are per take; "m004" of an alternate take is a different
mark. If the leader's playing take is switched, the sync must read broken, never silently re-aim at another take's m004.

Why mark spec names: they are serial and stable (`_route_take.py:54`, one counter), not display labels; reordering marks does not
rename them.

Additive; no schema version bump (MY call, two-way: readers ignore unknown attributes today).

### 4.2 Rules (validity, never edit blocks - CLAUDE.md lead 2026-10-13)

Edits always go through. A take with any of these reads with a plain problem and is not bakeable until fixed (problems on the take
already make it not bakeable, `_route_shot.py:715`):

| Code | Plain sentence |
|---|---|
| `SYNC_BROKEN` | "m005 arrives with Manny1's m004, but that mark (or take) no longer exists." |
| `SYNC_SAME_CHARACTER` | "m005 arrives with a mark of this same character." |
| `SYNC_NOT_CHARACTER` | v1: leader and follower must both be characters. |
| `SYNC_ON_START` | START is at the shot's first frame; sync a later mark (a delayed start is "sync the first mark + let B wait at START"). |
| `SYNC_IN_ISLAND` | leader and follower are in one moment / group: that is the multi-character simulation, not built. |
| `SYNC_TWICE` | two syncs on one follower mark are impossible (one attribute set per mark - cannot happen by construction; listed for the reader). |
| `DEPENDENCY_CYCLE` | existing (`_route_islands.py:283-284`), now naming sync links too. |

A sync whose leader take is not the one PLAYING for that character is not a validity problem (it can be fixed by switching takes);
the preview and bake report it (5.5).

### 4.3 Atomics and agent surface

- `animlib.set_route_mark_sync(stage_path, shot, take_path, mark_name, leader_take_path | None, leader_mark | None,
  offset_seconds = 0.0, save = True)` - `None` leader clears. `THEATRE_MUTATION_SCOPE = "write-stage"`. Refuses only malformed input
  (not a GUID-resolvable take path, not a mark of this take); everything in 4.2 is validity. A separate atomic, not more kwargs on
  `set_route_mark` (atomic-first; it validates against another take).
- Added to `_MANUAL_CMDS` (`apply_manual_route_edit.py:10-16`) so the tray writes through the one manual path with one undo step.
- `animlib.propose_set_route_mark_sync` = `make_mirror("animlib.set_route_mark_sync", ...)` exactly like
  `propose_set_route_mark.py:8`; scope `proposal`. The choreoGRAPH agent gets only this (scope filter, CLAUDE.md "x-mutation-scope").
  It works inside `propose_ops` batches; handles (`@take1`, `@mark2`) cover a sync to a take / mark the same batch creates.
- Read side: `querylib.get_route_take` gains per-mark `sync: {leader_take_path, leader_display_name, leader_mark, offset_seconds,
  leader_state, leader_playing, leader_recorded_arrive_seconds | null, problems}` and, on the leader's marks, `followed_by: [{take_path,
  display_name, mark}]`. `get_shot_direction` shows sync links in `dependency_edges` (kind `syncMark`) and in `bake_order`.
- `theatre_tools.json` regenerated deliberately (CLAUDE.md: the mtime check cannot be trusted).

### 4.4 Tray (plain words)

- Every non-START mark card gets an **"Arrive with"** pill. Empty: "Arrive with: (on its own)". Set: "Arrive with Manny1 at m004" /
  "... 0.5 s after Manny1 at m004" / "... 0.3 s before ...".
- Click: a small picker - character (the shot's other cast characters; ones that would make a loop are not listed, with a one-line
  "Manny2 is not listed: it already follows this character"), that character's marks (name + predicted arrive time), an offset field
  ("after" / "before", seconds), "Clear". One edit, one Ctrl+Z.
- Status line under the pill, from the preview: "keeps up with Manny1: arrives 3.20 s" (green-neutral), or amber "0.4 s late at m005
  even at a sprint", "0.6 s early at m005 even at a walk - nowhere to wait", "can't adjust: every leg into m005 has a set travel time",
  "follows Manny1's take rt_1a2b..., which is not the one playing".
- On the leader's card: a quiet note on m004, "Manny2 arrives with this mark" - so the director sees it before deleting the mark.
- Times on a follower card are labelled "predicted from Manny1's recording" or "predicted from Manny1's plan (not recorded yet)".

---

## 5. Solve

### 5.1 Order

Followers are solved after their leaders, in `bake_order` (`_route_islands.py:228-248`). Chains A -> B -> C work: C syncs to B's
re-timed times. A loop never reaches the solver (problem + not bakeable). One follower may sync several of its marks, to the same or
different leaders; the windows are solved in mark order, each synced mark becoming the next window's anchor.

### 5.2 Re-timing one window (MY design; the knobs, in order)

Given the follower's plain solve (as today) and the target time T* for the synced mark:

1. **Delta** = T* - the follower's plain arrival. Within one frame (1/24 s): nothing changes - the take solves exactly as today.
2. **Which legs flex:** legs in the window whose travel is BLANK. A leg with an authored travel time is the director's word and is
   never re-timed. No blank leg in the window -> amber "can't adjust: every leg into m005 has a set travel time".
3. **Late (Delta < 0) - speed up.** One pace factor `k` over the flexing legs' WALK time (clip time is fixed: a leg's
   `TravelSecondsSolved = ApproachSec + PieceSec + ExitSec`, `TheatreGenAnimSolver.h:189-198`): each flexing leg is fed, in memory,
   `travel = clip time + k x walk time`. Limits: an auto leg may stage up to sprint but no faster than sprint's NATURAL cruise; an
   explicit gait stays inside its own band (no `bOutsideGaitBand`, no 1.4x rule). If the limit is hit: the best feasible `k`, and amber
   "B is 0.4 s late at m005 even at a sprint" (or "... even at a run" for an explicit run).
4. **Early (Delta > 0) - absorb, in this order (9.2):**
   a. an **elastic beat** on the anchor mark absorbs it first (ADR 69's rule, the director's explicit "wait here");
   b. else **slow** the flexing legs (`k > 1`), an auto leg no slower than a natural WALK (walk's nominal cruise), an explicit gait
      no slower than its band's floor;
   c. else the rest is an **implicit wait** at the anchor (START or a STOP), shown on the card as "waits 1.2 s for Manny1" (ADR 69:
      "solved and shown, never hidden");
   d. a PASS anchor cannot wait (a wait would turn it into a STOP - a different motion, `TheatreRouteTiming.h:57-59`), nor can a START
      with a moving start (doc 85 run-up, `FSolveParams::Leg1StartSpeedCmS`, `TheatreGenAnimSolver.h:410-422`): amber "0.6 s early at
      m005 even at a walk - nowhere to wait".
5. **Search cheaply, verify once.** `k` is found by bisection on the PURE `TheatreGenAnimSolver::Solve` with the plain solve's
   traversal pieces and path held fixed (no navmesh, milliseconds). Then ONE `SolveRouteTake` with the in-memory travel overrides
   (the real planner: clip re-selection by gait, run-ups). If its arrival misses T* by more than a frame (a clip switched - see K1),
   ONE correction pass with the measured miss, then stop: the residual is reported ("arrives 0.15 s early at m005: the vault switches
   to its running clip at this pace"). At most 3 planner calls per synced mark; never a loop.

Nothing is written: overrides are in memory, recomputed by preview and bake from the same inputs by the same function.

### 5.3 How each existing rule interacts

| Rule | Interaction |
|---|---|
| Running-clip entry speed / standing-clip fallback (route-baker/9, `GRunClipEntryToleranceFrac`) | Handled inside `SolveRouteTake` at the verify step. A faster approach can make a running clip valid; a slower one can switch to the standing clip (longer) - the correction pass absorbs it or the residual is reported. |
| Jump run-up / run-off (route-baker/10) | Fixed pieces inside the leg's time; the run-up's speed-up section is planned by the planner from the leg's cruise. A faster cruise needs less run-up; "even sprint can't reach it within the run-up" stays the jump's own amber. |
| Auto-gait carry (route-baker/11) | A flexed leg is no longer blank, so it stages by speed (the solver's existing authored-time rule). The leg AFTER a synced PASS mark, if blank + auto, carries the gait the sync produced (one rule, `AutoGaitCarriesThroughPass`). Consequence: B, sped to a sprint to catch A at m005, keeps sprinting after m005 and may pull ahead. Recommended answer: keep the one rule; the director adds the next sync or a gait (9.4). Unflexed legs (k = 1) stay blank, so a take whose sync is already met is solved byte-for-byte as today. |
| STOP holds / beats | A STOP's own hold never shrinks to make time (authored). A wait is added only per 5.2(4). |
| Sync times inside a vault's pass-through mark | That mark's arrive = leave = hand on the ledge (`TheatreGenAnimSolver.h:268-270`); usable as a leader mark or a synced mark like any other. |
| Moment chips | A take with a moment chip is already an island member -> `SYNC_IN_ISLAND`. |

### 5.4 Preview vs bake

| | Leader's number | Follower |
|---|---|---|
| **Preview** (tray / `preview_route_solve` / agent) | If the leader take is PLAYING and FRESH: its recorded `bake:arriveSeconds` (what will play). Else: the leader's own preview arrival, labelled "plan, not recorded". Leader previews cached per leader input hash. | Re-timed per 5.2. Per-mark preview JSON gains `sync: {target_seconds, basis: "recorded" \| "plan", status, late_seconds \| early_seconds, message}`. |
| **Bake** (Route.Bake / Record) | The leader's recorded arrival from its PLAYING recording - nothing else. No playing recording: refuse, "Manny2 arrives with Manny1 at m004, but Manny1 has no recording playing - record Manny1 first (Record does both)". | Same 5.2 function, same overrides. After the sim: measured arrival (`FSimRun::MarkArriveStep`) vs target; more than one frame off is a take warning "arrived 0.08 s late at m005 (aimed for 3.20 s)". The record stores per synced mark `bake:syncTargetSeconds` and the leader's island bake id used. |
| **Play batch** | The leader's kept (in-memory) result's arrival - the number Record would write. | Section 6. |

No closed-loop correction inside the sim in v1 (a second sim per follower to remove the solver-vs-sim gap): measure the gap on
sh002 first (house rule: instrument before hypothesising), then decide.

### 5.5 Leader not playing / switched

The follower names a take. If that take is not the one playing for its character: preview amber "follows Manny1's take rt_..., which
is not the one playing - its times are from that take"; the bake refuses with the same sentence. Never re-aimed silently.

---

## 6. Out of date, Play and Record

### 6.1 The follower's input hash (not the fingerprint)

A sync adds a dependency edge `syncMark` from the follower to the NAMED leader take (not to every take of the leader's prim, as the
look-at rule does, `_route_shot.py:338-342` - a sync names one take). Its token in the follower's input hash is NOT the leader's
artifact identity but exactly what the follower consumes:

`{"sync": [leaderTakeId, leaderMark, <leader's recorded arriveSeconds at that mark, from its PLAYING record, enc_float> | null]}`

Effects, all through the existing STALE path (`_route_shot.py:629-656`):
- Leader re-recorded and its m004 arrival changed -> follower STALE.
- Leader re-recorded with m004 unchanged (an edit after m004) -> follower stays FRESH. (Artifact-identity tokens would re-bake B for
  nothing.)
- Leader edited but not re-recorded -> follower stays FRESH (doc 66 s6.3's rule for dependents, `_route_shot.py:26-28`); the tray
  shows on the follower "Manny1 has changes not recorded yet" (soft note, not a state).
- Sync added / changed / cleared -> follower STALE (its own attributes).
- A stale reason `LEADER_CHANGED` is split out of `INPUT_CHANGED` by comparing the record's stored leader basis with the current one,
  so the card says "Manny1's m004 moved (3.20 s -> 3.45 s)" instead of a generic "edited".

### 6.2 The fingerprint (code only)

The re-time is new bake semantics, so it needs a code version - but bumping `GRouteCodeVersion` would read EVERY recorded Route take
"BAKE CODE CHANGED". Instead: `sync=<GRouteSyncCodeVersion>` is appended only to synced takes' fingerprints (the precedent:
`beat_clips.json` only on takes that played a clip, CLAUDE.md "Out of date"), and `sync` joins the code keys in
`CompareSolverFingerprints` (`TheatreShotSimCommon.cpp:355`). A key absent on both sides is no change (`:361`), so unsynced Route
takes and every GenAnim take are untouched.

### 6.3 Batch rules (Play / Record)

1. **Order**: `bake_order` from Python, leaders first; ties keep today's rule (selected tab first, then cast order).
   `TheatreRouteButtons::OrderCast` gains the dependency order as an input.
2. **Closure**: a leader in the batch pulls in its followers (transitively) for re-check - not as "dirty", as "decide after the leader".
3. **Play**: after the leader simulates, the follower's would-be input hash is computed with the leader's in-memory arrival
   (`get_route_take(..., sync_basis={leaderTakeId: {mark: seconds}})`, same hash function, token source swapped). Equal to the
   follower's recorded hash -> it plays its recording; else it simulates against the in-memory leader.
4. **Record**: commit the leader, re-query the follower (now its real hash includes the leader's new recording). Its kept Play
   result is reusable when that hash equals the would-be hash computed in Play - the key matches by construction, so Record does not
   re-simulate (fixes the reuse key problem: `TheatreGenAnimBaker.cpp:6697-6701` would otherwise refuse every follower).
5. **A leader that is skipped or fails** (invalid, cancelled): its followers are skipped with "waits for Manny1, which was not
   simulated" - never simulated against a stale leader in the same batch.
6. **Cancel (Esc)**: unchanged; followers after the cancel point simply do not run.

---

## 7. Clearance check

- **Rule** (pure, new `TheatreRouteClearance` in `Theatre/Private/Blocking`): for every pair of character takes that will PLAY in the
  shot, sample both root paths at every frame of the SHOT range (first..last frame; pre/post-roll is not on screen), 2D centre distance;
  each stretch of frames below the threshold is ONE warning at its closest frame: "Manny1 and Manny2 come within 52 cm at 3.4 s
  (Manny1 m004 -> m005, Manny2 m005)". Same episode logic as `TheatreGenAnimProximity.cpp:43-103`, re-stated for Route (the GenAnim
  card is left alone in v1 so nothing GenAnim moves).
- **Threshold**: a setting, default per 9.3.
- **Baked**: after a Play / Record batch and on tray open, from `querylib.get_route_trajectory` (kept results: from the in-memory
  root track). Cost: pairs x frames - 3 characters x 10 s is 3 pairs x 240 samples, nothing; the Python reads (one per take, cached by
  artifact path as the GenAnim cache does) dominate.
- **Preview**: from a new pure sampler over a solve result (mark arrive / leave, take-off / landing / run-up times, trapezoid within plain
  walks, linear inside clips). Labelled "predicted". Recomputed when any cast card's preview changes.
- **Shown**: amber row on BOTH characters' cards, an alert line between the two closest points in the viewport (reuse
  `TheatreMarkStyle::ProximityColour`), and a line in the batch summary. Recording is never refused.
- Independent of syncs: clearance can ship first (slice S7).

---

## 8. Risks / kill shots

| # | Risk | Answer in this plan |
|---|---|---|
| K1 | **Arrival is not smooth in pace.** A faster leg switches a vault from its walking to its running clip (different length and entry speed) or to the standing clip; arrival can jump, so bisection lands on the jump. | Search on the fixed-piece pure solve, verify on the real planner, one correction, then report the residual in plain words (5.2.5). Never loop, never fake. |
| K2 | **Follower's own sim drifts from its solve.** The bake's arrival rule is normally one step after the old rest measurement (CLAUDE.md "Arrival rule"); a follower can miss by a frame even when the plan is exact. | Measured after every bake, warning above one frame (5.4). No in-sim correction until sh002 numbers say it is needed. |
| K3 | **Record re-simulates every follower** because the kept result's input hash predates the leader's recording. | Would-be hash with the in-memory leader basis (6.3.3-4). |
| K4 | **Alarm fatigue.** Two characters deliberately running shoulder to shoulder are always closer than 136 cm. | One warning per stretch, not per frame; threshold is a setting; ask the lead (9.3). |
| K5 | **Bumping the Route code version** for sync would mark every Route take out of date. | Per-take `sync` key (6.2). |
| K6 | **Groups look like the answer** ("they run as a group") and silently make both runners unbakeable. | Skill rule in S9; `SYNC_IN_ISLAND` says why. |
| K7 | **Leader take switched** by the director; follower keeps aiming at the old take. | Named take, loud amber / refusal (5.5). |
| K8 | **Proposals**: the agent re-blocks A and B in one proposal; B's ghost must sync to A's GHOST, not A's file. | Preview of a proposal solves leaders from the same proposal state (S3 requirement; the proposal already feeds ghost takes to the preview, doc 80b). |
| K9 | Early follower behaviour is a creative choice (walk slower vs wait then go). | Lead decision 9.2. |

---

## 9. Open questions for the lead (each with my recommendation)

**9.1 (ONE-WAY DOOR) Where is a sync stored?** Recommend: on the follower's mark - three attributes naming the leader TAKE, the
leader's mark and the offset (4.1). Alternative: a shot-level link in the direction file like moments (two stores, link repair, no
free hashing / undo). Once route files carry syncs, moving them is a migration.

**9.2 What does an early follower do?** Recommend, in order: wait in an elastic beat you authored on its previous mark; else walk
slower, never slower than a natural walk; else wait at its previous stop (or START); a pass-through mark or a moving start cannot wait
-> amber. Alternative: always wait first (a "hold then go" look) - simpler, but a side-by-side run that should flow becomes stop-start.

**9.3 Clearance distance.** "About two body widths" with a 34 cm radius reads as 4 x 34 = **136 cm** between centres. The existing
GenAnim setting defaults to 2 x 34 = **68 cm** ("capsules touching", `TheatreGenAnimSettings.h:180`), which is one body width. I have
NOT picked silently: recommend 136 cm as you worded it, one warning per close stretch, overridable in Project Settings - and if tight
side-by-side work warns constantly, lower it there. Please confirm 136 vs 68.

**9.4 After a synced pass-through mark, does the sped-up gait carry on?** Recommend yes - one carry rule (route-baker/11); if you want
them alongside past m005, sync the next mark too or set that leg's gait. Alternative: the leg after a synced mark falls back to its
own choice (a second rule, and the "let it run along" ruling would no longer hold there).

(Not questions - MY decisions, two-way doors: v1 syncs arrival only, not departure; characters only, no cameras / props as leader or
follower; offset may be negative; tolerance one frame.)

**Resolved 2026-10-23 (lead's answers to 9.1-9.4, relayed by the main agent):**
- 9.1: lead "sounds logical, but then what happens when we have more than 2 chars in a group?" - storage on the follower's mark
  stands; the 3+ answer below is the MAIN AGENT's design, offered to the lead, not yet confirmed.
- 9.2: lead "agree" - to the main agent's amended version: elastic beat you authored, else slower (never below a natural walk),
  else AMBER naming the shortfall. The "wait at its previous stop" step is DROPPED (lengthening a hold on its own is the solver
  directing).
- 9.3: lead "agree" - to the main agent's recommendation: **68 cm** (capsules touching, the existing default), one warning per
  close stretch, overridable in settings. NOT 136 cm ("two body widths" was the main agent's wording, not the lead's).
- 9.4: lead "agree" - the sped-up gait carries on (one carry rule).
- 3+ characters (MAIN AGENT's design): every sync is one follower mark -> one leader take's mark, so N runners are just more links:
  a star (B and C each arrive with A) or a chain (B with A, C with B), or a different leader per mark. Solve order = leaders first
  (the dependency DAG's topo order); a loop is never offered by the picker and reads as the existing loop problem if it slips in;
  out of date flows down the chain (C re-checks after B, B after A). A follower syncs to its leader's SOLVED / recorded arrival, not
  to the leader's own sync target, so an amber-late B makes C follow B where B actually is. The UI never calls this a "group"
  (an existing group joins an island, which does not bake): the pill is "Arrive with".

---

## 10. Slice plan

Each slice is about a day or less of agent work, ends with a full pasteable command block for the lead (house rule), and lists what
the lead checks after building. Agents never build. Python tests are `pytest` in `C:\dev\python\theatre_py\tests`; C++ automation tests
run via `Automation RunTests <name>` in the lead's block. **GenAnim changes: none in any slice.** Every C++ slice still ends with the
GenAnim gate (`.crew/RUNSHEET-2026-10-12.md` block 1, `Theatre.GenAnim.Bake.LegacyRange 1`, then
`py ".../.crew/scripts/ru_gate_diff.py"`, md5 `a0384c7a`).

| # | Slice | Changes | Tests | Lead checks | Size |
|---|---|---|---|---|---|
| **S1** | Sync attributes + atomic (Python) | `_route_take` constants + read into `read_marks_raw`; `animlib.set_route_mark_sync` (write-stage); `propose_set_route_mark_sync` mirror (proposal); `_MANUAL_CMDS`; `get_route_take` `sync` / `followed_by` views; regenerate `theatre_tools.json`. No solve change. | `tests/test_route_sync.py`: set / clear / offset sign; malformed refusals; proposal mirror records and applies; manual edit gives one undo layer; unsynced take's route file byte-identical. | pytest; one `set_route_mark_sync` call on sc_02 sh002 via `Theatre.TheatreExecutePythonCmd`, then `get_route_take` shows it. | 0.75 d |
| **S2** | Dependency, hash token, problems (Python) | `DEP_SYNC_MARK` edge to the named take; sync token = leader's recorded arrival (6.1); `SYNC_*` problems (4.2); cycles via existing code; `LEADER_CHANGED` stale reason; `_route_bakeable`: synced takes NOT bakeable yet ("arrive-with is not baked yet"), mirrored by the C++ refusal in the same change. | `test_route_sync.py`: leader re-record with changed / unchanged m004 -> STALE / FRESH; leader edit unrecorded -> FRESH; A->B->C bake_order; A<->B cycle named both links; same-character, island, broken refusals as problems; a non-synced take's input hash byte-identical (pin like `test_route_kinematic.py` does). | pytest; `get_shot_direction` on sh002 shows the edge and order. | 1 d |
| **S3** | The re-time function (C++, pure) | New `TheatreRouteSync` (Private/Blocking): window, flexing legs, pace bisection on `TheatreGenAnimSolver::Solve` (black box), limits, elastic / slow / wait order, residual, plain messages. Not wired anywhere. | `Theatre.Route.Sync.Window`, `.LateSpeedsUp`, `.LateEvenAtSprint` (message + seconds), `.ExplicitGaitStaysInBand`, `.EarlyElasticFirst`, `.EarlySlowThenWait`, `.NoWaitAtPassOrMovingStart`, `.AuthoredTravelNeverFlexed`, `.MetWithinFrameIsUntouched`, `.TwoSyncsInMarkOrder`. | Build; run the `Theatre.Route.Sync.*` block; GenAnim gate. | 1 d |
| **S4** | Preview wiring (C++) | `TheatreRouteSolvePreview` / edit service: leaders first in `bake_order`, leader number per 5.4, overrides into `SolveRouteTake`, one verify + one correction, `sync` block in preview JSON, leader preview cache, proposal ghosts solve leaders from the proposal. | `Theatre.Route.Sync.PreviewJson` (pure JSON shape), `Theatre.Route.Sync.VerifyOnce` (planner stub: at most 3 calls). | sh002: two characters, B synced to A's m004 +0.5 s; `preview_route_solve` for B shows target, basis "plan", met / amber; then make it impossible and read the shortfall text; GenAnim gate. | 1 d |
| **S5** | Tray UI (TheatreEditor) | "Arrive with" pill + picker on `STheatreBlockingActorTab` mark cards, status line, leader-side note, loop-making leaders not listed. Writes only via `UTheatreRouteEditService` -> `apply_manual_route_edit`. | `Theatre.Route.Edit.SyncPillText` (pure formatter: on its own / after / before / amber lines). | Visual: set, change offset, clear, Ctrl+Z / Ctrl+Y; leader note appears; impossible sync shows amber. | 1 d |
| **S6** | Bake (C++) | Route bake reads the snapshot `sync` block; refuses with no playing leader recording; same overrides as S4; records `bake:syncTargetSeconds` + leader basis; measured-vs-target warning; `sync=` fingerprint key on synced takes only; `sync` added to code keys; lift the S2 refusal and `_route_bakeable` row in the same change. | `Theatre.Route.Sync.FingerprintKeyOnlyWhenSynced`, `Theatre.ShotSim.CompareFingerprints.SyncIsCodeKey` (unsynced and GenAnim strings unchanged); pytest record round-trip of the new attributes. | `Theatre.Route.Bake` A, then B: B's record shows target and arrival within a frame (or the warning); re-bake A changing m004 -> B reads out of date "Manny1's m004 moved"; GenAnim gate. | 1 d |
| **S7** | Clearance, baked (C++ + editor) | `TheatreRouteClearance` episodes over baked / kept root tracks, shot range only, threshold setting (9.3); amber rows on both cards, viewport line, batch summary line. Independent of S1-S6 - can go first. | `Theatre.Route.Clearance.Episodes` (one warning per stretch, closest frame), `.ShotRangeOnly`, `.ThresholdSetting`, `.SameCharacterNeverPaired`. | Bake two crossing characters on sh002; card and viewport show one warning with time and marks. | 0.75 d |
| **S8** | Clearance, preview | Pure sampler over a solve result (5 parts: holds, trapezoid walks, run-up / run-off, clips linear, jumps linear); preview clearance on cast preview change, labelled "predicted". | `Theatre.Route.Clearance.SampleSolve` (sampled time at each mark = solver arrival; position at each mark = mark), `.PreviewMatchesBakedRoughly` (fixture tolerance). | Same scene before baking: predicted warning appears; after Record, the baked one replaces it. | 1 d |
| **S9** | Batch order + agent skill + docs | `OrderCast` takes `bake_order`; closure; Play would-be hash via `get_route_take(sync_basis=...)` (Python); Record reuse; skipped-leader rule. Skills `choreograph-multi-character` ("No cues" rewritten: arrive-with for side by side, never groups) and `choreograph-timing`; doc 86 update; CLAUDE.md section. | `Theatre.Route.Buttons.OrderLeadersFirst`, `.LeaderPullsFollowerForCheck`, `.SkippedLeaderSkipsFollower`; pytest: would-be hash equals the post-commit hash. | Edit A before m004; Play: A then B simulate; Record: no re-simulation of B (log), both FRESH after; edit A after m004: Record writes A only, B stays FRESH. | 1 d |

Order: S1 -> S2 -> S3 -> S4 -> (S5 alongside S4) -> S6 -> S9. S7 any time (recommend first: cheap, useful on its own, and it gives the
lead numbers for 9.3). S8 after S4. The batch half of S9 is the one slice that may run over a day; split it from the skill/docs half if
it does.

Total ~8.5 agent-days.

---

## 11. Assumptions recorded (soft-tier style manifest, MINE)

- Applying ruling 73 Q4 ("depend, not join") to syncs is my extension, not a separate lead ruling.
- Sync token = the leader's recorded arrival number, not its artifact identity (6.1); revisit if a follower ever needs more of the
  leader than one time (e.g. continuous formation in a later version).
- Speed-up ceiling = sprint's natural cruise; slow-down floor = walk's natural cruise (both from the measured gait table, no new magic
  number). Revisit if the director wants "a slow walk" behind someone - that is an explicit gait + travel time, not a sync.
- Tolerance "met" = one frame at the shot's fps.
- Clearance on the shot range only (pre / post-roll not on screen).
- The GenAnim proximity code is not moved or shared in v1, so nothing in GenAnim changes; converge later if wanted.
