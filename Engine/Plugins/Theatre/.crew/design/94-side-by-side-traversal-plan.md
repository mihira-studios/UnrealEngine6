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

---

## 12. S1/S2 as built (python-engineer, 2026-10-24; theatre_py only, no C++ touched)

Built to sections 4-6 with the attribute names and types of 4.1 exactly (`theatre:route:sync:leaderTakeId` string,
`theatre:route:sync:leaderMark` token, `theatre:route:sync:offsetSeconds` double; schema version unchanged). Where it differs
from the text above, and why:

1. **The "not bakeable yet" refusal is live today, through Python.** Every synced take carries the problem
   `SYNC_NOT_BAKED_YET`, so `get_route_take` reads `bakeable: false` and the EXISTING C++ Route bake check refuses it
   ("take state ... is not bakeable: SYNC_NOT_BAKED_YET: ..."). The plan had the refusal arrive with a C++ change; until then a
   follower could have been Recorded un-retimed with a hash that already contained the sync token, i.e. it would have read
   FRESH while ignoring the sync. `_route_bakeable.MARK_RULES` gained the matching `sync` row. S6 drops the problem, flips the
   row and adds its explicit C++ handling in one change.
2. **Hash token carries the follower mark first:** `{"sync": [followerMark, leaderTakeId, leaderMark, arrive | null]}`, one
   per synced mark, appended after the existing dep tokens, in mark order. A take with no sync appends nothing (byte-identical:
   pinned against hashes captured from the pre-S1 code in `tests/test_route_sync.py`, and the existing golden in
   `tests/test_route_kinematic.py` still passes). The arrival is read only from the leader's record while it is the PLAYING one
   (`is_active`); otherwise null.
3. **LEADER_CHANGED needs a stored basis.** The input hash alone cannot say what moved, so the split reads a new bake-namespace
   attribute on the follower's synced mark, `theatre:route:bake:sync:leaderArriveSeconds` (double, outside the hash). The
   reader and the split are built (the hash is recomputed with the stored basis: if that matches the record, INPUT_CHANGED --
   and ISLAND_CHANGED, if it moved only through this take -- is replaced by LEADER_CHANGED). **S6 must write it** from the same
   snapshot as the input hash (`marks[i].sync.leader_recorded_arrive_seconds`) and clear it on every re-bake. Until then a
   moved leader reads plain INPUT_CHANGED.
4. **The leader mark must exist when the sync is SET** (refused otherwise, like an unknown follower mark), and the leader take
   must be a readable take of this shot. Later breakage (the leader mark or take deleted) is validity, `SYNC_BROKEN`.
5. **Dependency edge rule:** one `syncMark` edge whenever the named leader take exists, is another prim and sits in another
   island -- even if the sync also has a problem (broken mark, START, non-character), so the loop check and the picker see
   every authored link. Edge target = the leader mark's composed path `<leader take path>/<mark>`.
6. An offset of 0 is never authored (one spelling of "arrive together"). `SYNC_TWICE` is not emitted (impossible by
   construction). `SYNC_ON_START` is reachable only by setting it there: START can never move.
7. Read views as 4.3, plus: take summaries (`get_shot_direction` / `list_route_takes`) carry `syncs` and `followed_by`;
   `get_route_take` adds `leader_character` (the prim name the tray shows) and `leader_prim_path` to each mark's `sync`.

---

## 13. Lead rulings 2026-10-24 (verbatim where quoted)

**Early follower on auto:** lead, answering "early followers that walk on auto usually end amber ... Yes, or a different choice?":
*"yep let them be amber"*. No automatic wait, no below-walk pace: an early follower that cannot slow enough reads amber naming the
shortfall ("0.80 s early at m005 even at a walk - nowhere to wait"); the director adds an elastic beat or slows a leg. (S3 already
does this.)

**The authoring UX is multi-character, not per-mark-only.** Lead: *"that's not what we ideated, right? the ux calls for just
selecting n mannys and building their marks out ... i want that ux implemented"*. (Correction for the record: section 4.4 planned
only a per-mark "Arrive with" pill; the multi-select build was not in this doc. The pill stays as the per-mark edit/clear.) The lead's
answers to the main agent's four questions (2026-10-24, AskUserQuestion):

1. **Placement - side by side** (the recommended option): selecting N characters and clicking a spot puts one mark per character in a
   row ACROSS the direction of travel, centred on the click; spacing a setting, default 100 cm between centres (main agent's number,
   above the 68 cm clearance warning); order left to right as they stand.
2. **Leader - "Pick in the tray"**: a leader choice in the tray while several characters are selected (not first-selected).
3. **Linking - "Move together while selected"** (recommended): no lasting group/link. While the same characters are selected,
   dragging one row mark moves the row; one character selected = its marks are its own. The only stored tie is "arrive with" on
   the followers' marks.
4. **What syncs - "both 1 and 2; this is the director's choice"**: a tray choice between syncing EVERY row mark and syncing only
   STOPs and the GOAL (pass-through marks run loosely). Default "every mark" is the MAIN AGENT's call (two-way).

Built ON the section 4 storage (no new file format): building a row = N ordinary marks + `set_route_mark_sync` on each follower's mark
(or only on its stops / goal), all as ONE undo step. Never a group (a group joins an island, which does not bake).

**Beta scope (lead, 2026-10-24, verbatim):** *"the entire point of the choreoGRAPH was to enable multiple things editing and solving
as a group. if we cannot build this feature, choreoGRAPH is just a slightly more advanced version of genAnim. so shipping the next
beta without this is out of the question. if you have to, go back to the drawing board with UI/UX of the choreoGRAPH and ideate on
what mods we need there."* Group editing + coordinated solving is a beta blocker; the tray UI/UX may be redesigned for it.

---

## 14. S4 as built ("Arrive with" preview wiring; unreal-engineer, 2026-10-24; UNBUILT - the lead builds)

Every choice below not quoted from sections 1, 9 or 13 is MINE.

**Split.** theatre_py resolves the leader's NUMBER, C++ re-times. `querylib/_route_sync_preview.py` (new, non-dispatchable) builds each
synced mark's payload `marks[i].sync` before `_route_solve_preview.solve_marks` calls the C++ preview; `TheatreRouteSyncPreview`
(new, pure, `Theatre/Private/Blocking`) runs the re-time with the planner injected; `TheatreRouteSolvePreview::Run` wires it. The C++
never reads another take. (Leader orchestration in Python, not C++: Python already reads every take, so preview_route_take_solve, the
tray, the agent's preview_route_solve and proposal previews share one path, and no C++ -> Python -> C++ re-entry is needed.)

**The leader's number** (payload `sync.leader_arrive_seconds` + `basis`), per 5.4:
1. a SYNC_* problem (get_route_take's resolved `sync.problems`) -> `problem_code` / `problem`, no number, no re-time;
2. the leader is a take of the SAME open proposal (K8) -> that take's proposed marks, solved first (memoised per take in
   `_blocking_proposal.preview`), basis `plan`. A leader the proposal does not touch resolves as below against the shot on disk;
3. the leader take is PLAYING, state FRESH and its record reached the leader mark -> that recorded arrival, basis `recorded`;
4. else the leader take's own preview, basis `plan`. A leader that follows someone is re-timed in its own preview first, so a chain
   C -> B -> A follows B's RE-TIMED times. Cache: module LRU (32), key = (stage, shot, leader take path, leader input hash, the
   leader's OWN sync payloads as JSON). The input hash alone would miss a chain (its token holds only a RECORDED arrival), hence the
   second half. Known gap: geometry is not in the key (a moved obstacle leaves a cached plan stale until the leader is edited or
   `_route_sync_preview.clear_leader_cache()` runs) - the follower's own preview has the same blind spot (it re-runs on edits).
5. `leader_not_playing` (5.5) = ANOTHER take of the leader's character is the active one. A leader with nothing playing (never
   recorded) is NOT "not playing" - there is no other take to point at, and calling every unrecorded leader amber would be noise.
   S2's `leader_playing` is false for an unrecorded take, so it cannot be used for this on its own.

**The budget is per TAKE, not per mark** (stricter than 5.2's "3 per synced mark"): plain SolveRouteTake (the caller's) -> ONE
`RetimeForSyncs` over every synced mark on its path / pieces -> ONE verify SolveRouteTake with the in-memory travel / gait /
elastic slack -> only if the verify lands a synced mark more than a frame from where the PURE search put it (K1 - a clip switched;
NOT "more than a frame from the target": a gait shortfall already shows in the pure result and re-planning cannot fix it), ONE
correction `RetimeForSyncs` with the AUTHORED marks on the verify's path and ONE more verify, skipped when it reproduces the first
verify's knobs. A pure re-time that changes nothing makes no planner call. Hard cap in the wiring: a third call is refused.

**Elastic slack goes to the timing plan, never a hold** (as the S3 header asked): `TheatreRouteTiming::FMarkInput::ElasticSlackSeconds`
(new, default 0 = the plan exactly as before), split over the mark's elastic idles (not untilShotEnd) in proportion to their
authored durations per ADR 69; when none has a duration, evenly (MY rule - ADR 69 leaves it open). The re-time's view of holds is
rebuilt slack-free (`FollowerFromRoute`: the final plan re-planned with the solve's arrival headings and zero slack).
`FWorldSolveOutput::MaxWalkableRadiusCm` (new) keeps the radii the solve used, so the pure re-time rounds the same corners.

**Preview JSON** (additive; a take with no synced mark gets none of it, byte for byte):
- `marks[i].sync` = `{status: met|late|early|refused|not_playing|broken, retime_status: met|late|early|null, message,
  target_seconds|null, basis: recorded|plan|null, late_seconds, early_seconds, arrive_seconds|null, own_pace_arrive_seconds|null,
  elastic_wait_seconds, leader_character, leader_take_path, leader_mark, offset_seconds, leader_arrive_seconds|null,
  problem_code|null}`; theatre_py adds `target_frame`. `late_seconds` / `early_seconds` are both always present (0 unless amber),
  MY simplification of "late_seconds | early_seconds".
- `refused` = no leader number (its plan failed) or the re-timed take could not be planned; `not_playing` keeps the re-time's
  verdict in `retime_status` and its message after the 5.5 sentence ("follows Manny1's take rt_1a2b3c4d, which is not the one
  playing - its times are from that take; keeps up with Manny1: arrives 3.20 s").
- A residual the correction did not remove, where the pure search had met it: "arrives 0.15 s late at m005: a traversal clip
  changes at this pace (re-checked once)" (the preview does not know WHICH clip switched, so it does not name one).
- Legs / times / path / traversals of the whole result are the RE-TIMED take. A flexed leg: `travel_source "sync"`,
  `sync_retimed true` (only on synced takes), `gait_auto` = what is authored (the solver saw an explicit gait).
- Top level: `sync` = `{synced_marks, planner_calls (0-2 after the plain one), pure_solve_calls, corrected, retime_ms,
  leader_preview_ms, leader_previews, leader_cache_hits, leader_resolve_ms (shot model read + leader previews), notes}` and
  `sync_note`. One log line per follower preview
  (`LogTheatreRoutePreview`, "arrive-with: N synced mark(s) [...]: K planner call(s) ..., X ms re-timing; leaders: ...") - the sh002
  cost measurement; leader preview ms count the outermost leader only (a chain's inner previews are inside it).

**Edit service view** (`TheatreRouteEdit.h`, for S5): `FTheatreRouteMarkView::Sync` (`FTheatreRouteSyncView`: bSet, LeaderCharacter,
LeaderTakePath, LeaderTakeId, LeaderMark, OffsetSeconds, Problems; preview: bHasPreview, Status, RetimeStatus, Message,
TargetSeconds, Basis, LateSeconds, EarlySeconds) and `FollowedBy` (`FTheatreRouteFollowerView`: Character, TakePath, DisplayName,
FollowerMark). An edit's returned view has only the three stored fields and no `followed_by`; the resolved names are carried from
the previous view until the projection refresh's get_route_take (`RteCarrySyncAuthored`). The preview status is carried stale like
the arrive times; a changed status / message asks the tab to rebuild.

**Not changed:** GenAnim (every new field defaults to the old behaviour; the gate never reaches the Route preview), the Route bake,
`GRouteCodeVersion`, `SYNC_NOT_BAKED_YET` (Record of a synced take stays refused). Tests: `Theatre.Route.Sync.PreviewJson`,
`Theatre.Route.Sync.VerifyOnce` (C++, unbuilt); `tests/test_route_sync_preview.py` (9, pass under Python313).

---

## 15. Multi-character authoring - design (research pass)

Status: DESIGN, 2026-10-24. Read-only research by unreal-engineer; no source edited. Every decision below is MINE unless it is
quoted from section 13 (the lead's four rulings and the beta-scope line). Questions that are genuinely the lead's are in 15.11.

### 15.1 What the code does today (findings, file:line)

**Selection is one character at a time, everywhere.**
- The mode's UI state holds ONE selected tab: `FTheatreBlockingShellState::SelectedTab` (`TheatreEditor/Public/Blocking/TheatreBlockingMode.h:50`),
  set by `SetSelectedTab` (`TheatreBlockingMode.cpp:556-567`). The tray draws a Scene chip + one chip per cast member and builds ONE body
  for the selected tab (`STheatreBlockingTray.cpp:239-298`); the Scene tab is still a placeholder ("moments ... arrive in a later slice",
  `:277-285`).
- The chip's click is `SetSelectedTab` (`STheatreBlockingTray.cpp:411`). The same single tab feeds the chat context (`STheatreBlockingChatLine.cpp:205`),
  the Play / Record order (`TheatreBlockingBakeController.cpp:138`, `OrderCast(..., SelectedTab)`) and the bar's selected row (`:508`).
- The route edit service is single-take by construction: `ObservedPrim` = the MOST RECENT observer (`TheatreRouteEdit.h:350-354`), one
  `View`, one `SelectedTakePath`, one `SelectedMark`, one `Handles` array (`:542-566`). The actor tab observes its prim on construction
  (`STheatreBlockingActorTab.cpp:405-410`). Handles exist only for the observed take (`TheatreRouteEdit.cpp:2698-2707`).
- The cast picker (`ProcessPendingPick`, `TheatreBlockingMode.cpp:844-934`) ADDS clicked actors to the cast; it never selects. It is
  one-shot (`:927-932`) and yields to a click on a mark handle (`:899-905`). Nothing in Blocking mode reads the editor's actor selection as
  "which characters I am directing".
- **Answer: no, more than one character cannot be selected or active at once today.** The bar already shows one row per cast member
  (`TheatreBlockingBakeController.cpp:489-518`) and proposal ghosts are already multi-take (`FTheatreProposalView::Takes`,
  `TheatreBlockingProposal.h:102`) - those are the only multi-character surfaces.

**Placement and dragging.**
- Click-to-place: `FRteMarkPlacementInput` (`TheatreRouteEdit.cpp:1006-1073`) consumes a left click over the viewport before Slate,
  deprojects it (`TheatreViewportClick::ResolveWorldLocation`) and calls `PlaceMarkAt` (`:1110-1158`): the stage-ground trace straight down
  through the hit (`RteGroundQuery` -> `TheatreGround::TraceStageGround`, `:1118-1122`), no ground = refused with a toast (`:1123-1130`),
  a click on a box top makes a mark ON the box (automatic climb rules apply). Props / cameras keep the last mark's height above ground
  (`:1135-1150`). Then ONE `animlib.add_route_mark` (`:1153-1157`).
- **Insertion is always APPEND.** `add_route_mark` makes the new mark the last one (`theatre_py animlib/add_route_mark.py:10-19`); the only
  mid-route insert is the vault Accept, which appends then `reorder_route_marks` in the same batch (`TheatreRouteEdit.cpp:3031-3051`).
  Mark names are `m%03d` from the take's `nextSerial`, monotonic, never reused (`add_route_mark.py:44-59`); undo keeps the counter at
  max(target, current) (`_proposal_layers.py:20-21`), so a name can be PREDICTED from a fresh `next_serial` (`FTheatreRouteTakeView::NextSerial`,
  `TheatreRouteEdit.h:254-256`) but not from a stale one.
- Handles: one `ATheatreGhostActor` per mark, transient + non-transactional (`TheatreRouteEdit.cpp:2767-2772`, PF5 reasoning). Drag end is
  POLLED: a handle off its expected spot with no mouse button down and no open transaction commits (`:2641-2660`) via `CommitHandleDrag`
  (`:2857-2917`): `set_route_mark` + re-pins of the moved mark's and the next mark's traversal, ONE batch. Latent today: if the user
  multi-selects two handles and drags them with one gizmo, the poll commits them as TWO edits (TWO Ctrl+Z) (`:2656-2659`).
- A dragged location is NOT re-snapped to the ground (the gizmo's Z is written as-is, `:2867-2873`); only placement snaps.

**Write path and undo.**
- `SubmitSteps` (`TheatreRouteEdit.cpp:2349-2571`) sends ONE `animlib.apply_manual_route_edit` with `steps`, records ONE `FCommandChange`
  holding every changed layer's before/after text (`:2467-2505`), restored by `restore_blocking_layers` (`:219-365`).
- `take_path` is filled per step ONLY WHEN ABSENT (`:2377-2385`).
- Python captures EVERY route file of the shot plus the direction file (`_proposal_layers.py:69-81`, `capture` `:108-114`), runs all
  steps in memory, rolls ALL back on any failure, saves once and diffs every changed layer (`apply_manual_route_edit.py:122-192`). Validity
  is judged after the whole batch, never between steps (`:42-45`). `set_route_mark_sync` is already in `_MANUAL_CMDS` (`:16`).
- **Answer to "can one undo step span several characters' route files": YES, today, with no change to the write path** - a batch whose
  steps each carry an explicit `take_path` already produces one capture, one all-or-nothing write and one Ctrl+Z over N files (it is the
  same row shape Accept uses for multi-take proposals). What is single-take is the READ side: after the edit only the selected take's view
  is applied from the response (`TheatreRouteEdit.cpp:2531-2535`); other takes refresh only through the projection
  (`TheatreRoute::RefreshProjection`, `:2545`), and `HandleRestored` after an undo re-reads only the observed take.
- Two ordering facts a row batch must respect: the leader's `add_route_mark` must come BEFORE any follower's `set_route_mark_sync` naming
  it (the leader mark must exist when the sync is set, section 12 point 4; the steps run in order in memory); and a predicted mark name
  that is stale makes the sync step refuse, rolling back the whole batch - loud, never half-written.

**Proposals.** A manual edit while a proposal is open marks it "may be refused at Accept" (`TheatreRouteEdit.cpp:2549-2558`) and the
proposal reports `BaseChanged` layers (`TheatreBlockingProposal.h:99-100`). A row build is a manual edit like any other: same rule, no new
mechanism. The agent can already build a row inside a proposal with `propose_ops` (handles `@mark1`..., `propose_ops.py:20-24`) plus the
per-mark `propose_set_route_mark_sync` mirror (section 4.3); its ghosts solve leaders from the proposal (K8, the S4 requirement).

### 15.2 Is the one-tab-per-character tray enough? No - and what changes

It cannot carry group editing: it shows one character's marks, observes one take, owns one character's handles, and its selection is one
string. Patching N tabs side by side does not fix the service, which is single-take throughout. MY design keeps the per-character tab
exactly as it is (it is the detail editor: beats stack, traversal pill, Arrive-with pill, prop / camera pills) and adds ONE new view.

**The Cast view** replaces the Scene tab's placeholder (the chip row keeps "Cast" first, then one chip per member):
- **Lanes:** one lane per cast character, stacked. Each lane is a strip of compact mark cells: kind, predicted arrive, gait, a sync badge
  ("with Manny1" / amber "0.4 s late").
- **Columns are ROWS, not seconds.** A row (15.4) is one column; every member's mark in that row sits in it, so a row reads straight down.
  A mark that belongs to no row gets its own column with blank cells for the others. MY reason for columns over a time axis: the time
  view already exists - the bar under the tray draws one row per cast member on the shot's time (`TheatreBlockingBakeController.cpp:489-518`)
  - and a column grid is how the director authors ("these four are one row"). Arrival times are printed in the cells; misalignment is
  the amber badge, not geometry.
- **Group selection:** a checkbox on each lane header, Ctrl / Shift-click on lane headers, and (15.10 slice 9) Shift-click on a character
  in the viewport. One lane selected = clicking it opens that character's own tab (today's editor, unchanged). Two or more = group mode.
- **Group header (only in group mode):** "Together: Manny1 (leader), Manny2, Manny3" with the leader picked from a drop-down (ruling 2),
  "Sync: every mark | stops and goal" (ruling 4), "Spacing 100 cm", and the row tools: **+ Row** (click to place), **Re-lay row**,
  **Delete row**, and per selected column the row pills (gait, travel time, + Beat, Accept vault).
- **Words:** never "group" in the UI (a group is an island, and islands do not bake - K6). The header says "Together", the pill says
  "Arrive with".

What stays: the chips, the per-character tab, the Arrive-with pill on every card (section 4.4, the per-mark edit / clear), the bar,
Play / Record buttons, proposal strip and ghosts, the chat window. What changes: the Scene placeholder becomes the Cast view; the shell
state grows a multi-selection; a new group service owns reading, handles and the row writes while two or more are selected.

### 15.3 The interaction, step by step

1. **Select.** The director opens Cast, ticks Manny1, Manny2, Manny3 (or Shift-clicks them in the viewport). The header appears with
   Manny1 as leader (the first ticked, MY default, shown, changeable at once - ruling 2 says the leader is picked in the tray; a default
   is still needed so the header is never blank). Each lane shows its marks; their handles show in the viewport in each character's
   colour.
2. **+ Row.** The director presses + Row. Moving over the viewport shows a dotted preview row: N dots across the direction of travel,
   centred on the cursor, 100 cm apart, each already dropped to the ground; a dot that lands on an obstacle top is labelled "climbs"; a
   dot with no ground under it is red.
3. **Click.** One click = one undo step: each character gets one new mark at its dot (appended to its route, 15.5), and the followers'
   new marks "arrive with" the leader's new mark (offset 0), or not, per the sync choice (15.6). The cells appear in a new column; after
   the preview re-runs, followers' badges read "keeps up with Manny1" or amber. + Row stays armed for the next row; Esc stops.
4. **Refusals.** Any dot with no ground, any member without a readable Route take, or the edit lock (bake / Play / Record) refuses the
   WHOLE row with one message naming who and why - never a partial row.
5. **Drag.** With the same characters still selected, dragging any handle that belongs to a row moves the whole row by the same offset
   (each mark re-dropped to the ground under its new spot); one undo step. Deselect down to one character: its handles move alone.
6. **Row edits** (select a column): gait, travel time, + Beat, Delete row, Re-lay row, Accept vault - 15.7.
7. **Play / Record** behave as ruled for the bar: every dirty take of the shot, leaders first (section 6.3); the group only sets the
   tie-break order (selected first). Nothing about Play / Record becomes "group only" (question 15.11 Q2).

### 15.4 What "the row" is with no stored link (MY design)

Row membership is DERIVED each time, from the files, restricted to the currently selected characters:
1. **Synced rows:** a leader mark L plus every selected follower mark whose sync names (L's take, L). This is the only thing stored and
   it survives reloads, undo, sessions.
2. **Pass-through marks between synced rows ("stops and goal" mode):** ORDINAL matching. Between two consecutive synced rows (or START
   and the first synced row, or the last synced row and the end), the k-th unsynced mark of each selected character is in row k - but
   only if every selected character has the SAME number of unsynced marks in that interval. Otherwise those marks are in no row, the drag
   moves only the dragged mark, and the tray says once "these pass-through marks are no longer a row (Manny2 has an extra mark)".
3. **Partial selection:** if the selection is a subset of a row's characters, the row is the selected members' marks only; unselected
   members' marks never move. A superset: the extra characters simply have no mark in that row.
4. A mark that matches no rule is its own column, and drags alone.

Rejected: a stored row id (ruled out: "no lasting link"); geometric matching by nearness (breaks the moment two rows cross or two
characters swap sides; silent wrong membership). Ordinal matching can only be wrong when counts match by coincidence after per-character
edits - acceptable because the dragged result is visible immediately and is one Ctrl+Z.

### 15.5 Where each character's new mark goes (MY design)

- **+ Row appends** to every member, whatever their mark counts: each character's next mark is the next place it goes. Different counts
  do not matter for appending.
- **Insert after a row** (a selected column + Alt-click, or + Row while a column is selected): each member's new mark goes right after its
  mark in that column (`add_route_mark` + `reorder_route_marks`, the vault Accept's own pattern). A member with no mark in that column ->
  refused, naming it.
- **Direction of travel:** from the centroid of the members' anchor marks (their current last marks, or their marks in the selected
  column) to the click. Degenerate (click within 10 cm of the centroid): the previous row's across axis; with none, the camera's right
  vector.
- **Left to right "as they stand":** members are ordered by their anchor mark's offset along the across axis, right = (-dir.Y, dir.X)
  in UE (Z-up, +X forward, +Y right: forward (1,0) -> right (0,1)). Sorting by where they stand NOW keeps everyone in their own lane on a
  turn; it never crosses lines. Slot i at centre + (i - (N-1)/2) x spacing x right.
- **Ground:** each slot is dropped with the same stage-ground trace as `PlaceMarkAt`, independently. Heights differ when the ground
  differs; a slot on a box top is a mark on top and climbs (automatic, per character). Characters only: props / cameras are not row members
  in v1 (`SYNC_NOT_CHARACTER`).
- **A GOAL that carries an endBehavior / untilShotEnd beat** on a member: appending makes that take INVALID by the existing rule
  (`add_route_mark.py:14-17`); the preview row labels that dot "Manny2's current goal ends the take" before the click. Not refused (validity,
  not edit blocks).

### 15.6 The sync choice - and the trap in "stops and goal"

Mark KINDS are derived and change as a route grows: the newest mark is the GOAL; when the next row is added, the old GOAL becomes a PASS
(unless it has a hold or a beat); adding a beat makes a PASS a STOP. So "sync only stops and the goal" cannot be decided once at build time.
MY design: the choice is tray UI state, and EVERY group edit re-applies it to the rows it touches, including rows whose kind the edit
changed (adding row k re-evaluates row k-1). Per follower mark: sync if the choice is "every mark", or if the follower's own mark is
STOP / GOAL after the batch; otherwise clear it. Edits made with ONE character selected never re-apply it (the per-mark pill shows the
truth and is the override).

Because kinds are derived in Python after earlier steps of the same batch, this is ONE new small Python atomic run as the batch's last step:
`animlib.apply_route_row_sync(stage_path, shot, leader_take_path, rows=[{leader_mark, followers: [{take_path, mark_name, offset_seconds}]}],
policy="every"|"stops", save)` - for each follower mark it calls the existing `set_route_mark_sync` logic (set or clear) from the kinds as
they stand. Added to `_MANUAL_CMDS`; `write-stage`; no proposal mirror (the agent uses the per-mark mirror; policy is a UI notion). Re-application keeps
a follower's existing non-zero offset; only a new row gets offset 0.

### 15.7 Group edits beyond placement

All of these are ONE `SubmitSteps` batch with explicit `take_path` per step (one Ctrl+Z), ending with `apply_route_row_sync` when rows
change, plus the traversal re-pins each changed take needs.

| Edit | What is written | Notes (MY calls) |
|---|---|---|
| **Move row** (drag) | `set_route_mark` per member (same XY offset, each re-dropped to ground) + re-pins of each member's moved mark and its next mark | re-pin is today's `AppendRepinSteps` logic, which is private and reads only the observed view: it must become a pure function over any view (seam S-B, 15.8) |
| **Delete row** | `remove_route_mark` per member + re-pins of each member's next mark + row sync re-applied | followers' marks are removed in the same batch, so nothing is left pointing at the deleted leader mark (no `SYNC_BROKEN`) |
| **Gait for the row** | `set_route_mark` gait on every member's row mark (leg into it) | |
| **Travel time for the row** | the LEADER's leg only; followers stay blank | a follower leg with an authored time is never re-timed (5.2.2), so writing it on all members would switch the sync off silently and turn them amber. The cell says "Manny2 keeps pace". Question Q1. |
| **+ Beat for the row** | `add_route_beat` per member, same kind / duration / elastic; a target-based beat copies the target as-is | a beat on a PASS row makes it a STOP row -> in "stops and goal" mode it becomes synced (15.6). An elastic beat on a follower's previous mark is the director's "wait here" (5.2.4a) - the row tool offers "elastic on followers". |
| **Accept vault for the row** | for each member whose leg into the row mark carries a suggestion over the SAME obstacle: its own pass mark via `TheatreRouteTraversal::ComputeSuggestedPassAccept` (the one shared function), inserted before its row mark, pinned | the obstacle may be narrower than the row: members whose line misses it keep walking around, listed "Manny3's line misses wall_02 - walks around". The new pass marks form a (possibly partial) row; synced per the choice; a follower that vaults behind a leader that walks around has no leader mark to sync to and runs loose. |
| **Re-lay row** | `set_route_mark` per member: re-space the selected column across the current travel direction at the current spacing, centred on its centroid | the fix for "I dragged one with a single selection and the row is ragged" |
| **Change leader** | for every row among the selected characters: clear the new leader's syncs, set syncs on the old leader's and the other followers' marks to the new leader's marks | offsets re-expressed exactly: off(C->B) = off(C->A) - off(B->A); 0 stays 0. Refused (with the reason, the button greyed) when the selection's links are not a star to one leader (a chain or mixed leaders authored with the pill): "these characters follow different leaders - change them per mark". Links to characters outside the selection are untouched. No loop can result from re-pointing a star. |

### 15.8 What "solving as a group" means in this beta (plain)

- It is **coordinated solo simulation**: each character is simulated alone, exactly as today; leaders first; each follower's legs are
  re-timed so it arrives at its synced marks when its leader does (section 5). Both stay solo takes, so both bake.
- It is **not** a shared simulation. There is no contact, no pushing, no avoidance between them: if two lines cross, the characters pass
  through each other and the clearance check (section 7) says so in amber. Islands (moments, groups, fights) remain unbaked (F1).
- Between marks they are not locked side by side: navmesh paths can differ (one goes left of a pillar, one right), and on a turn the outer
  runner travels further (about spacing x turn angle). Syncing every mark (the default) keeps that drift short; the clearance warning
  catches overlap.
- Bake tolerance: one frame per synced mark (K2). At a sprint (700 cm/s) one frame is ~29 cm along the track - visible as one runner a
  shoulder ahead. Accepted for previz; measured on sh002 before anything more.
- **Does anything in this UX imply what the solver cannot do?** Two risks, both answered: the word "group" (never used - "Together");
  and a row drag making the characters LOOK tied - the header says "Moves together while selected" and the cells show each character's
  own arrival. Nothing here authors contact, hand-offs, or interactions.
- **Beta dependency stated plainly:** today every synced take is refused at bake (`SYNC_NOT_BAKED_YET`, section 12 point 1). Without
  section 10's S4 (preview), S6 (bake) and the batch half of S9 (leaders first, Record reuse), rows can be built and previewed only partly
  and NOT recorded. Those slices are on the beta's critical path alongside this section's.

### 15.9 Risks / kill shots

| # | Risk | Answer |
|---|---|---|
| R1 | The route edit service is single-take, and another agent is editing `TheatreRouteEdit.*` now. A refactor to multi-take collides. | A NEW `UTheatreRouteGroupService` (new files) owns group reading, handles, placement and row writes; it writes through the existing public `SubmitSteps` with explicit `take_path` (no write-path change). Only three small public seams are needed in `TheatreRouteEdit.*`, scheduled after the other agent lands: S-A the placement ground drop as a public static; S-B the re-pin as a pure function over any `FTheatreRouteTakeView`; S-C "suppress own handles while a group owns them". |
| R2 | Two handle owners (edit service + group service) would double-commit drags. | S-C: in group mode the edit service draws no handles; the group service owns ALL handles of the selected members. One owner at a time. |
| R3 | Predicted mark names go stale (the serial counter survives undo as max). | Names come from a fresh `get_route_take` `next_serial` per member, read when + Row is armed and after each edit; a stale name makes the sync step refuse and the whole batch roll back - loud, nothing written. |
| R4 | Multi-handle gizmo drag commits as several undo steps (existing poll, `TheatreRouteEdit.cpp:2656-2659`). | The group service's poll gathers every moved handle in one pass and sends one batch; a row drag is one step. The edit service's latent multi-drag issue is noted for its owner, not fixed here. |
| R5 | "Stops and goal" desynchronises as kinds change. | 15.6: the policy is re-applied by every group edit, in Python, after the batch's other steps. |
| R6 | Row travel time silently disables the followers' sync. | Leader only (15.7); question Q1. |
| R7 | N previews per edit (followers need leaders first) are slow. | Group service previews members in `bake_order`, debounced like today; leaders' previews cached per input hash (S4 design). Lanes show "predicting..." per cell, never block editing. |
| R8 | Row membership guessed wrong. | Derived only from sync links + an ordinal rule that refuses on mismatched counts (15.4); never by distance. |
| R9 | A row build while a proposal is open. | Allowed, flagged exactly like any manual edit ("may be refused at Accept"). Ghost rows built by the agent are dragged one ghost at a time in v1. |
| R10 | Selection fights with picks / placement: a viewport Shift-click that adds to the group must not be read as a cast pick or a mark placement. | Group selection from the viewport is OFF while any pick or placement is armed (one click tool at a time, the rule at `TheatreBlockingMode.cpp:775-780`). |
| R11 | Chat context and Play order read one `SelectedTab`. | Shell state keeps `SelectedTab` (focused character) AND adds `SelectedGroup`; chat context gains the list (the host's `selected` field already exists; a list needs the host to accept one - flagged to the agents repo); Play order uses group members first, then `bake_order`. |

### 15.10 Slices, in beta order

Each about a day or less of agent work. Agents never build; each C++ slice ends with a full pasteable block for the lead including the
GenAnim gate (sh002 for features, sh001 md5 `a0384c7a` for the gate). Python tests: `C:\Python\Python313\python -m pytest` in
`C:\dev\python\theatre_py\tests`. C++ tests: `Automation RunTests <name>`.

| # | Slice (plain words) | Changes | Tests | Lead checks | Size |
|---|---|---|---|---|---|
| 1 | **Several characters selected** | `FTheatreBlockingShellState` gains `SelectedGroup`, `GroupLeader`, `SyncPolicy`, `RowSpacingCm` (UI state, persisted per user per shot like the cast); rules: leader always a member, removing the leader picks the next, one member = not a group. No UI yet. | `Theatre.Blocking.Group.SelectionRules` (pure) | build only | 0.5 d |
| 2 | **Row geometry** (pure) | New `TheatreRouteRow` (Theatre/Private/Blocking): travel direction, across axis, left-to-right order, slots, degenerate fallbacks; row membership (15.4) and leader re-pointing with offsets (15.7) as pure functions. | `Theatre.Route.Row.Slots` (N=1..4, centred, spacing), `.RightIsUePlusY`, `.OrderAsTheyStand`, `.DegenerateDirection`, `.MembershipSynced`, `.MembershipOrdinalMismatch`, `.ReLeaderOffsets`, `.ReLeaderRefusesChain` | build; tests block | 0.75 d |
| 3 | **Row sync atomic** (Python) | `animlib.apply_route_row_sync` (15.6) in `_MANUAL_CMDS`; regenerate `theatre_tools.json` deliberately. | pytest: every / stops policy; GOAL->PASS re-evaluation clears; existing offset kept; a 3-take `steps` batch gives ONE call with 3 `layers` rows; any failing step rolls back all three files byte-for-byte; leader add before follower sync required (reversed order refuses). | pytest | 0.5 d |
| 4 | **Group service: read + build a row** | New `UTheatreRouteGroupService`: one view per selected member (`get_route_take`), refreshed on projection change and after undo; `+ Row` placement input with the dotted preview; build batch via `SubmitSteps`. Needs seam S-A (after the other agent). | `Theatre.Route.Row.BuildSteps` (pure: step list order, explicit take paths, names from serials, whole-row refusal) | sh002: 3 characters, + Row twice; one Ctrl+Z removes a whole row from all three files; Ctrl+Y restores; a dot in the void refuses the row. | 1 d |
| 5 | **Cast view (grid)** | TheatreEditor: Cast tab replaces the Scene placeholder; lanes, row columns, lane checkboxes, group header (leader, sync choice, spacing, + Row). Reads the group service. | `Theatre.Blocking.Cast.ColumnLayout` (pure: marks -> columns incl. unmatched marks) | visual: columns line up per row; ticking two lanes shows the header; one lane opens the old tab. | 1 d |
| 6 | **Row handles + drag** | Group service owns handles of all members (seam S-C), one-batch drag commit with ground re-drop and re-pins (seam S-B), policy re-applied. | `Theatre.Route.Row.DragSteps` (pure) | drag a row mark with 3 selected: all move, one Ctrl+Z; deselect to one: moves alone; ragged ordinal row moves alone with the note. | 1 d |
| 7 | **Row edits** | Delete row, gait, travel (leader only), + Beat, Re-lay row, change leader - all from the selected column. | `Theatre.Route.Row.EditSteps` (pure, one case per edit) | each edit = one Ctrl+Z; change leader flips the badges; a chain selection greys the leader drop-down with the reason. | 1 d |
| 8 | **Row vault accept** | Per-member `ComputeSuggestedPassAccept`, one batch, misses listed. | `Theatre.Route.Row.VaultAcceptPartial` | sh002 wall: two vault, one walks around and is listed. | 0.75 d |
| 9 | **Viewport group selection** | Shift-click a character = toggle in the group (off while any pick / placement is armed). | `Theatre.Blocking.Group.ViewportToggleRules` (pure) | Shift-click three Mannys; the header follows. | 0.5 d |
| 10 | **Agent skill + docs** | `choreograph-multi-character` skill: rows through `propose_ops` (+ per-mark sync mirror), never groups; CLAUDE.md choreoGRAPH section. | none (docs) | read-through | 0.5 d |

**Order:** 1, 2, 3 in parallel (pure, no conflict with the other agent) -> 4 (the first thing the lead can see: rows built, syncs visible
on today's per-character pills) -> 5 -> 6 -> 7 -> 8 -> 9 -> 10. **Total: about 7.5 agent-days** for this section, ON TOP OF section 10's
remaining S4, S6 and the batch half of S9, which the beta also needs (followers must preview and record). Slices 4 and 6 wait for the
other agent's `TheatreRouteEdit.*` work to land (seams S-A..S-C are a few public lines, but they are in its files).

### 15.11 Questions for the lead (short; each with MY recommendation)

- **Q1. Row travel time: leader only?** Recommend yes - the followers keep pace through "arrive with"; writing the time on all of them
  would switch their sync off. Alternative: write it on all and accept amber when they cannot match.
- **Q2. Play / Record with several characters selected: still every dirty take in the shot?** Recommend yes (the 2026-10-14 ruling
  stands); the selection only puts those characters first. Alternative: only the selected characters and their leaders.
- **Q3. The Cast view takes over the Scene tab's slot** (the empty placeholder) as the place for group work, per-character tabs unchanged.
  Recommend yes. Alternative: a separate "Together" tab next to it.

### 15.12 Decisions recorded (MINE, two-way unless noted)

- No write-path change: multi-take undo already works through explicit `take_path` steps (finding, not a choice).
- New group service in new files rather than refactoring the edit service (conflict avoidance; revisit when the other agent is done).
- Rows are columns (author's structure); time stays on the bar.
- Default leader = first member ticked; default sync = every mark (section 13); spacing 100 cm (section 13).
- Membership = sync links + ordinal pass rule; never distance.
- Whole-row refusal; never a partial row.
- "Stops and goal" re-applied by every group edit, in Python (new atomic `apply_route_row_sync`).
- Leader change re-points a star only, with exact offset arithmetic; refused otherwise.
- Row drag translates rigidly and re-drops each mark to the ground; no rotation (Re-lay row covers it).
- Characters only as row members in v1.

### 15.13 Beta scope check (lead 2026-10-24, verbatim: *"side by side plus group editing, fights after"*)

This section already designs exactly that: side by side = coordinated solo sims through "arrive with"; group editing = the Cast view,
group selection, rows and row edits. Nothing here authors contact or a shared simulation. Checked against "does not block fights later":
- **No word is spent:** the UI says "Together" and "Arrive with"; "group", "moment" and "interaction" stay free for the island / fight
  feature, which already owns them in the data (moments, groups, ADR 68).
- **No data is spent:** the only stored tie is the section 4 sync attribute on a follower's mark; rows, the leader and the sync choice are
  UI state. A later fight is authored as moments / islands in the direction file, a different store - nothing here has to be migrated.
- **The Cast view is the natural home for fights later:** a column across several lanes is already "these characters at one beat of the
  scene"; a later slice can let a column hold a moment (contact) instead of syncs, rendered differently, without reshaping the grid.
- **The selection model is reusable:** `SelectedGroup` (slice 1) is what a later "make these a moment" action needs as its input.
- **The one guard kept:** `SYNC_IN_ISLAND` (section 4.2) still stops a sync and an island on the same pair from silently mixing.
**Beta contents (lead, 2026-10-24, verbatim):** *"side by side plus group editing, fights after"*. Contact (shared simulation,
islands, fights) is NOT in this beta.
**Revised (lead, 2026-10-24, verbatim, same day):** *"however, i would strongly prefer to have the fights in the beta too; i'll have
to do some cataloging of the takedowns there; so lets split the difference. you ensure we get the side by side plus group editing
done today, and i'll get the fight catalogs to you first thing tomorrow. either way, we complete this by tomorrow"*.

---

## 16. Row sync atomic + sync_basis as built (python-engineer, 2026-10-24; theatre_py only, no C++ touched)

**Slice 3 (15.6 / 15.10).** `animlib.apply_route_row_sync(stage_path, shot, leader_take_path, rows=[{leader_mark, followers:
[{take_path, mark_name, offset_seconds?}]}], policy="every"|"stops", save=True)`, `write-stage`, in `_MANUAL_CMDS`, no proposal
mirror, not agent-refused. Per follower mark it calls `set_route_mark_sync` itself (set or clear; same refusals, same validity),
from the kind as the earlier steps of the batch left it. As built, where the text above left room:

1. **"stops" = the literal kinds `STOP` and `GOAL`.** `GOAL_PASS` (a walkOn last mark) is NOT synced under "stops" - it passes
   through. MY reading of 15.6's "STOP / GOAL", not a lead ruling; one tuple (`apply_route_row_sync.STOPS_KINDS`) to change if
   the lead counts the walk-on goal as "the goal".
2. **Offset kept** only when the follower mark already arrives with THE SAME leader take + mark at a non-zero offset; a sync to a
   different leader mark is re-pointed with the row's `offset_seconds` (default 0) - that is what change-leader's re-expressed
   offsets (15.7) need. A non-qualifying mark under "stops" is cleared whatever leader it named.
3. **Bare-call atomicity:** one refused follower mark rolls every follower back (the proposal layers' exact rollback); files are
   saved only after every mark is authored. Never writes the leader's file.
4. **Returns** `{leader_take_path, policy, rows: [{leader_mark, followers: [{take_path, mark_name, kind, synced,
   offset_seconds|null, offset_kept}]}], takes: [follower take views]}` - deliberately no top-level `take_path`, so the edit
   service's single-take `ApplyTakeView` ignores it.
5. **For slice 4's C++:** `SubmitSteps` fills `take_path` into a step's kwargs when absent (`TheatreRouteEdit.cpp:2377-2385`);
   this atomic has no `take_path` parameter, so an injected one is a TypeError (loud, whole batch rolled back). The group service
   must not inject it for `animlib.apply_route_row_sync`.

**15.12's multi-take undo claim, proven** (`tests/test_route_row_sync.py`): a `steps` batch adding a row to 3 takes + this atomic
returns ONE result with 3 `layers` rows (all saved, kind `route`); restoring their `before_text` puts all three blocks back and
`after_text` redoes it. The serial counter stays at max after undo (by design, `_proposal_layers`), so "byte-for-byte" holds for
the ROLLBACK: any failing step (a later bad step, or this atomic refusing) leaves all three files identical on disk and in
memory, counters included. Leader `add_route_mark` after the follower sync refuses the whole batch.

**S9 6.3 point 3.** `querylib.get_route_take(..., sync_basis={leaderTakeId: {mark: seconds}})` (also `_route_shot.build(...,
sync_basis=)`): every sync token naming that leader mark hashes the given number instead of the playing record's, so
`input_hash` AND `island.island_hash` (both are in the C++ reuse key) are the would-be hashes after the leader is recorded with
that arrival; `state` / `stale_reasons` are judged against them. Proven equal to the hashes after `record_route_bake` +
activation with that arrival (leader never recorded before, and re-recorded over an older arrival); a chain follower of the
basis take moves, everyone else does not. Touched sync rows carry `leader_arrive_source: "sync_basis"`; the key is absent on a
plain read, which is byte-identical (default None, no code path change). Refused (ValueError), MY call: a basis takeId that is
not a readable take of the shot, or a mark not in it - silently ignoring a typo would make the would-be hash equal the real
one and play a recording that no longer matches its leader.

`theatre_tools.json` regenerated deliberately (`THEATRE_PY_API=C:/dev/python`): 226 -> 227 (+`apply_route_row_sync`).
`get_route_take`'s entry changed (sync_basis); `preview_blocking_proposal` and `preview_route_solve` entries also changed -
other agents' concurrent docstring edits, picked up by the regeneration, not mine.
Tests: `tests/test_route_row_sync.py` 35 new; full suite 2514 passed, 1 failed (the known kit-item test). Adding them exposed a
GC race in `tests/test_scene_composition_fallthrough.py::_reload_layers_under` (it read `.realPath` off a weak layer handle that had
expired mid-loop); fixed there by skipping expired handles. The same pattern sits in `test_camera_anim_take.py`,
`test_content_revision.py` and `test_import_camera_animation.py`, untouched (not failing).

## 17a. Cast view, "Arrive with" pill, viewport Shift-click as built (slices 5, S5, 9; unreal-engineer, 2026-10-25; UNBUILT - the main agent builds)

Every choice below not quoted from sections 13 / 15.13 is MINE.

**Cast view (slice 5)** - `TheatreEditor/Private/Blocking/STheatreBlockingCastView.*`; the tray's first chip is now "Cast" and its body is
this view (the Scene placeholder is gone; an empty cast still shows the one-line hint).
- Lanes = cast CHARACTERS only (prims under `chr`); props / cameras are edited on their own tabs (rows are characters only, 15.5).
- Selection: lane checkbox; Ctrl-click a name = toggle; Shift-click a name = tick every lane from the last one clicked (never unticks);
  a PLAIN click on a name opens that character's tab and never changes the selection (a stray click must not drop a 4-character
  selection). All through the mode's existing setters (no new setters were needed).
- Header (two or more ticked only): "Together: Manny1 (leader), Manny2", a "Leader: X" drop-down, "Sync: every mark | stops and goal",
  "Spacing <n> cm", "+ Row" (toggle, `SetRowPlacementArmed`), "Moves together while selected", then the service's `GetLastRefusal()`
  (red), `GetLastNote()` (amber), members with no take / unreadable, ordinal mismatches and crossed rows.
- Leader drop-down: with any synced row among the selected, choosing X calls `ChangeLeader(X)` then the mode's `SetGroupLeader(X)`; each
  item is enabled by `CanChangeLeader` (its reason is the item's tooltip) and the whole pill greys, its tooltip carrying the reason, when
  no member can lead. With no synced rows, it only sets who leads the next rows. Known gap: if `ChangeLeader` is refused, the UI leader
  has already moved (the refusal shows; the badges show the truth).
- Columns: `TheatreBlockingCast::ComputeColumns` (pure, `TheatreBlockingCastLayout.*`): column 0 = START; then a k-way merge along every
  member's route order - a mark in no row is placed as soon as it is its member's next mark (= right after its predecessor's column,
  before the next row), a row once it is the next mark of every member present; ties: leader first, then member order. Crossed rows: the
  first member's next mark is laid out alone, flagged "out of row order", the rest of its row placed when reached. Every mark appears once.
- Row tools (click a "Row k" header; click again to deselect; remembered by one of its marks so it survives index shifts): gait
  (auto / walk / run / sprint - no jog), time (the leader's leg only; disabled when the leader has no mark in the row), + Beat = idle 1 s
  only (the row call takes one duration for all; turn / sitOn / lookAt need fields it does not carry), "elastic on followers" (off by
  default), Accept vault, Re-lay row, Delete row. Each is the contract call, one Ctrl+Z.
- Cells: name + kind, gait, the badge ("with Manny1 +0.5 s", amber "0.4 s late" / "0.4 s early", red "broken"), or "N arrive with it"
  on a leader mark. **Gap:** the group service reads authored views only, so predicted arrive and late / early badges appear only where a
  solve preview exists (the edit service's observed take - none while the Cast tab is up). Needs per-member previews in the service.
- Rebuilds next tick on the mode's `OnStateChanged` / the service's `OnChanged`, and waits while its spacing / time field has focus.

**"Arrive with" pill (S5)** - on every non-START character mark card: the pill (`SyncPillLabel`), the preview's status line (bound,
toned: met neutral, late / early / not playing amber, refused / broken / stored problem red), the basis line, and on any mark others
follow the leader-side note ("Manny2 and Manny3 arrive with this mark"). The pill opens an inline picker (the draft-form pattern, not a
popup): the other cast characters (no take = disabled); characters that already follow this one, directly or through others (the
projection's `depends_on` of each prim's CHOSEN take, transitively), are left out with "X is not listed: it already follows Y"; then that
character's marks (START excluded), offset seconds + after / before, Set / Clear / Cancel. Set = `animlib.set_route_mark_sync` with
`leader_take_path` = the leader's chosen take, Clear = the same atomic with no leader; each one `SubmitEdit` = one Ctrl+Z.
- The leader's marks are read by a NEW read-only helper `TheatreRouteTakeReader::ReadTakeView` (`Theatre/Public|Private/Blocking/
  TheatreRouteTakeReader.*`: `querylib.get_route_take` + `ParseTakeView`, run through `RunOutsideTransaction`), re-read each time the
  picker opens. Neither service can read an arbitrary take, and both are owned by other tracks. The picker shows mark name + kind, not a
  predicted arrive (nothing previews the leader there).

**Viewport Shift-click (slice 9)** - `FTheatreBlockingMode` listens to the editor selection while the mode is up; a selection change with
Shift held (read at the event, the work a tick later) toggles each newly selected actor's cast slot through
`FTheatreBlockingShellState::DecideViewportToggle` (pure): off without Shift, while any pick / Add Marks / + Row is armed, and for a
non-stage actor (a mark handle); a prop / camera = "not a character"; a character outside the cast = "add it with + Add first" (Shift-click
never adds to the cast). A toggle puts the editor selection back and toasts "Together: ...". **Unverified:** that Theatre.exe's viewport
selection reacts to Shift-click by ADDING the clicked actor (the stock level editor does); if it does not, nothing happens.

Tests (unbuilt): `Theatre.Blocking.Cast.ColumnLayout`, `Theatre.Route.Edit.SyncPillText`, `Theatre.Blocking.Group.ViewportToggleRules`
(`TheatreEditor/Private/Blocking/Tests/TheatreBlockingCastViewTest.cpp`).

## 17b. Section 15 slices 6-8 as built (row handles + drag, row edits, row vault; unreal-engineer, 2026-10-25; UNBUILT - the main agent builds)

C++ only, all in `UTheatreRouteGroupService` (`TheatreRouteGroup.h/.cpp`); theatre_py, TheatreEditor and `TheatreRouteEdit.*` untouched.
The step building is pure (`namespace TheatreRouteGroup`, declared AFTER the class so the frozen CONTRACT block is untouched):
`PlanRowMove`, `PlanDeleteRow`, `PlanReLayRow`, `PlanRowGait`, `PlanRowTravel`, `PlanRowBeat`, `PlanChangeLeader`, `PlanRowVault`,
`ReadSuggestionObstacle`, `MembershipInputs`, `MemberColour`. The CONTRACT bodies are thin: check, plan, ONE `SubmitSteps`.

- **Membership** is recomputed after every read, every member change and every take change (`GetMembership()` was never filled in slice 4).
- **Handles (slice 6).** Seam S-C is ON: `ApplyGroupMode` calls `SetHandlesSuppressed(IsGroupMode())`. The group service spawns one
  `ATheatreGhostActor` per mark of every read CHARACTER member (transient, non-transactional, selectable, coloured per member;
  `Theatre.Blocking.RouteHandles 0` hides them too). Drag end is polled like the edit service's (off its mark, no button down, no open
  transaction, nothing in flight); EVERY moved handle of one pass is ONE commit. A moved mark in a row moves the row's selected marks by
  the same 3D offset, each re-dropped (`DropToStageGround` from 200 cm above old + offset); a mark in no row moves alone; a ragged
  pass-through interval adds the one-time note. Steps: `set_route_mark` per mark, then per member the re-pins (moved mark + next,
  `AppendRepinStepsForView` with the member's take), then the row sync. A refusal (no ground under any new spot) snaps every handle back.
  After every row edit the re-read snaps every handle to USD. Deselecting to one character destroys them and un-suppresses the edit service's.
- **Row edits (slice 7).** Delete (followers removed first, leader last; re-pin of each next mark; notes any follower OUTSIDE the deleted
  marks whose link breaks, from `followed_by`); Re-lay (direction = previous marks' centroid -> row centroid, LayoutRow's fallbacks;
  left-to-right by where the row marks stand NOW; probe from each mark's own height); Gait (`auto|walk|run|sprint` - the contract comment
  said "jog", which set_route_mark refuses: comment fixed, signature unchanged); Travel (leader's leg only; clear = `clear:
  ["travel_seconds"]`; notes a follower with its own authored time); Beat (leader first; `duration_seconds` only when > 0; `elastic: true`
  on followers when asked); Change leader (`ReLeader` -> `set_route_mark_sync`; a clear sends no leader and no offset).
- **Row sync rule (MY call, PlanRow's kept for every edit):** an EXISTING row is re-sent to `apply_route_row_sync` only under "stops"
  (drag / re-lay: the moved rows; delete: the rows holding each member's previous mark; beat: the row); never for gait / travel / change
  leader. A NEW row (the vault's pass marks) is sent under both. A re-sent row carries only followers that are unsynced or already arrive
  with that very leader mark - a link to anyone else is never re-pointed.
- **Row vault (slice 8).** The suggestion is the solve PREVIEW's; the group reads `get_route_take`, which has none - so `AcceptRowVault`
  runs `querylib.preview_route_take_solve` for each row member (synchronously, once), reads `marks[name].traversal.suggestion.obstacle_path`,
  picks the obstacle offered most (ties: leader first), and per member offered THAT obstacle calls `ComputeSuggestedPassAccept` (the one
  shared function): add / reorder before the row mark / pinned `add_route_event` "vault" / re-pin of the row mark. Misses (no offer, a
  different obstacle, the line no longer crosses, unreadable, no prediction) are listed in the note; refused only when nobody vaults.
- **Console** (Theatre module): `Theatre.Route.Row.Delete <row>`, `.ReLay <row>`, `.Gait <row> <auto|walk|run|sprint>`,
  `.Travel <row> <seconds|clear>`, `.Beat <row> <kind> <dur> [elastic]`, `.Vault <row>`, `.Move <row> <dx> <dy>` (the drag commit),
  `.Leader.Change <prim-or-name>` (writes only; follow with `Theatre.Blocking.Group.Leader <name>`); `.Dump` now prints every row with its
  index and each member's mark (name, kind, sync), ragged intervals and ambiguous marks. New `GetLastNote()` (non-refusal notes).
- **Tests (pure):** `Theatre.Route.Row.DragSteps`, `Theatre.Route.Row.EditSteps.{Delete,ReLay,Gait,Travel,Beat,ChangeLeader}`,
  `Theatre.Route.Row.VaultAcceptPartial` (in `Tests/TheatreRouteGroupTest.cpp`).
- **MY calls:** whole-drag refusal when any new spot has no ground; group handles for characters only (a prop / camera member has no
  handle in group mode); handles suppressed for a focused character OUTSIDE the group too (literal "the edit service draws none");
  re-lay keeps sides; beat duration <= 0 = unauthored; vault kind "vault" (the suggestion's own); the vault's previews run synchronously
  (correct over cheap); the member palette (member 0 = the edit service's handle blue).

## 17c. S9 batch half as built (6.3 rules 2-5; unreal-engineer, 2026-10-25; UNBUILT - the main agent builds)

C++ only; theatre_py untouched (it already had `get_route_take(sync_basis=)`, section 16).

- **Closure (rule 2).** `TheatreRouteButtons::FollowersToRecheck(Ordered, Queued, Pullable, LeadersOf)`: every FRESH cast take that waits
  (transitively, through prims already pulled) for a queued one, in OrderCast order. The controller (`GatherCast`) queues them after their
  leaders and passes them to `StartRouteBatch(..., RecheckTakePaths)`; the item carries `bRecheck`. Never counted as dirty.
- **The per-follower step (baker `TickRouteBatch`).** Only for a CHARACTER take with `GetDependsOnPrims()` non-empty (every other take
  takes no extra step): one `querylib.get_route_take` - in Play with `sync_basis` = `BuildKeptSyncBasis` (the leaders' KEPT results,
  PLAYBACK GO only, their mark rows' `arrive_seconds` - the exact doubles `CommitKept` would record). From it: rule 5
  (`TheatreRouteButtons::BlockedByLeader`: a leader take of THIS batch that is not Simulated / Reused (Play) / Written (Record) / UpToDate
  skips the follower: "waits for Manny1, which was not simulated"), then rule 2 (a re-check that reads FRESH -> new item state
  `UpToDate`; else it runs as dirty).
- **Play (rule 3).** The reuse check (`IsRoutePreviewReusableWithBasis`) and the simulation get the same basis. `StartRouteBake` takes it
  as `FTheatreGenAnimBakeOptions::SyncBasis` (refused unless `bSimulateOnly` - 5.4: a write reads recordings only), sends it as
  `sync_basis`, so `R->InputHash` / island hash are the WOULD-BE hashes, and `BakeSyncsFromSnapshot(..., KeptLeaderArrivals)` takes the
  leader number from the basis map (the caller's double, never the echoed one; basis "simulated"), refusing if Python did not apply it
  (`leader_arrive_source` absent). The kept result stores `ProjectedInputHash` (the projection's hash without the basis): the
  "take was edited" drop accepts either hash, so a projection refresh during Play does not drop a follower simulated against a kept leader.
- **Record (rule 4).** No basis. The leader commits first; the follower's reuse check queries the REAL hash, which equals the kept would-be
  hash exactly when the leader was recorded as watched - the unchanged `EvaluateReuse` then reuses it. Log: `Route.Batch: reused Play
  result for <prim>`.
- **Lossless seconds (point 5): no change needed.** `TheatreExecutePythonCmdJson` serialises kwargs with `FJsonSerializer` ->
  `TJsonPrintPolicy::WriteDouble` = `%.17g` through the CRT `snprintf` (`GenericPlatformString.cpp` `FormatV`), which round-trips every
  finite double; Python's `float()` is correctly rounded. Inbound, `FJsonSerializer` parses with `wcstod`. Test
  `Theatre.Route.Buttons.LosslessLeaderSeconds` proves the C++ round trip; the Play path additionally never re-sends an echoed number.
- **MY calls:** (1) closure pulls on ALL dependency edges (sync and look-at - the projection does not split them; the hash decides);
  (2) only CHARACTER takes are pulled (a prop / camera has no re-check step and would be re-recorded unasked); (3) rule 5 covers leaders
  that are items of the batch; a leader skipped before the batch started leaves the follower to the S6 bake refusal (it names the leader);
  (4) Record's wording "which was not recorded" / "which was recorded but not activated" (Play keeps the brief's "was not simulated");
  (5) a kept leader result counts as a basis only when its PLAYBACK line was GO; (6) a follower whose leader check query fails is skipped
  "could not be checked against its leaders: <error>".
- **Tests (pure):** `Theatre.Route.Buttons.LeaderPullsFollowerForCheck`, `.SkippedLeaderSkipsFollower`, `.ReuseKeyAfterLeaderCommit`,
  `.KeptLeaderNumber`, `.LosslessLeaderSeconds`.
- **Log keys:** controller `re-checked after their leaders (not dirty): <names>`; baker `Route.Batch BEGIN ... (re-check after its leader)`,
  `Route.Batch: re-checked <prim> after its leader(s): up to date (would-be input hash X == recorded X)`, `... : STALE (...) - it runs`,
  `Route.Batch: <take> skipped - waits for <leader>, which was not simulated`, `Route.Bake <take>: snapshot with sync_basis (kept leader
  simulations): <id8> m004=...`, `SYNC m00x: arrive with <leader>'s m00y (simulated 3.208s, ...`, `Route.Batch: reused kept simulation
  for <prim>` (Play), `Route.Batch: reused Play result for <prim>` (Record), `Route.Batch END ... re-checked, up to date`.

## 17d. Follow-ups to 17a-17c as built (Cast view predictions, take choice, change leader carries travel; unreal-engineer, 2026-10-25; UNBUILT - the main agent builds)

C++ (Theatre, TheatreEditor) + one theatre_py change set. The baker and the bake controller are untouched.

**1. Predicted arrive in the Cast view cells.** `UTheatreRouteGroupService` now previews each selected member itself.
- Entry point: the SAME `querylib.preview_route_take_solve` the tray and `AcceptRowVault` call. The leader's number (its recording if
  it plays and is FRESH, else its own plan, "plan, not recorded") is resolved INSIDE that call by theatre_py
  (`querylib/_route_sync_preview.py`, 5.4). Nothing in C++ duplicates it.
- The merge is the tray's own code. `UTheatreRouteEditService::MergePreview` is now a thin call to the new public static
  `MergeSolvePreview(Root, AnyView)`, with `ClearSolvePreview` / `CarrySolvePreview` beside it. The member function's behaviour is
  unchanged. The preview lands in the member's `View` (arrive / leave, legs, traversals, "Arrive with" status).
- Order: a round runs the members leaders first (`TheatreRouteButtons::OrderCast` over each member take's `GetDependsOnPrims`, with the
  UI leader breaking ties). It runs ONE Python call per tick, so editing is never held up for the whole group, and a preview is not one
  of `CanEditNow`'s conditions. A round waits while a read / write / drag / transaction / bake lock is on.
- Debounce: `Theatre.Blocking.RoutePreviewDebounceSeconds` (the tray's). It is pushed back by every read, member / take change and
  projection refresh. `Theatre.Blocking.RoutePreview 0` turns these previews off too.
- Cost: a member is re-solved only when its KEY moved (`TheatreRouteGroup::PreviewInputKey`): its own take's input hash / state /
  active, plus every take of every prim it waits for, transitively. The key covers leaders because the follower's own hash carries only
  the leader's RECORDED arrival (section 16), so a leader's edit has to move the follower's key. A member is also re-solved when a
  leader's numbers moved (`PreviewSignature`: ok + every mark's arrive + each sync's status / target). In that case every member waiting
  for it (`MembersWaitingFor`, transitive) is forced in the same round.
- A re-read keeps the last numbers (carried by mark name, stale). The cell says **"predicting..."** while a member is pending, and its
  badge shows only the stored link, never a stale late / early. Done: "arrive 3.2s" plus the 17a badge ("with Manny1" / amber
  "0.4 s late" / "0.3 s early"). The tooltip adds the basis line ("predicted from Manny1's plan (not recorded yet)") and a failed
  prediction's reason. Without a group preview (switched off, not a character take) the cell falls back to the edit service's preview
  as before.
- **Log, one line per round:** `together: preview round[ SUPERSEDED ...]: N solved [Manny2 412 ms; Manny3 388 ms -> re-solves ...;
  ... (numbers unchanged)], M up to date, T ms total (P ms in Python; leader plans inside: L solved, C cached)`.
- **Console:** `Theatre.Route.Row.Preview` re-solves every member (forced).
- MY calls:
  - (a) Only character takes with 2 or more marks are solved; a prop / camera keeps its own tab's kinematic preview.
  - (b) The key over-includes: it uses every take of a leader prim, not just the named take. That can cost one extra solve; it can
    never leave a stale number.
  - (c) A round superseded by an edit is re-planned from the start; up-to-date members are skipped by key.
  - (d) Known cost: the leader is solved twice, once by its own call and once inside its follower's call. theatre_py caches the
    leader's plan per input hash, so later rounds hit that cache. The round line prints both counts.

**2. Which take a character uses when it has several unrecorded takes.** Agreed by the lead on 2026-10-25: *"agree on newest unrecorded
take wins, go"*.
- `TheatreRouteChoice::Pick` (tray, + Row, the group service, Play / Record): the remembered pick, else active + not hard (unchanged),
  else **the newest not-hard take with no bake record**, else the first not-hard take, else the first take.
- The signal: a take carries NO creation time and NO serial. `takeId` is a random uuid4, the take name is `rt_<8hex>` of it, and
  `nextSerial` is per take and starts at 2 for every take. The one real signal is the route file's order: `create_route_take` appends
  the take spec to its slot (`new_take_spec`), and every later rewrite is a whole-text round trip (`ImportFromString`), so the order is
  kept. MY call: expose that order rather than invent a timestamp.
  - New take-summary keys (`_route_shot.take_summary`, so both `list_route_takes` and `get_shot_direction` return them):
    `recorded` (a bake record exists, whatever the state) and `authored_order` (the position among the slot's takes, 0 = first). Both
    are additive.
  - `UTheatreRouteTake::HasBakeRecordSummary` / `GetAuthoredOrder` parse them.
  - With an older summary (no keys), every take reads unrecorded with no order. Pick then returns the first readable take, exactly the
    old fallback.
  - Caveat: a hand edit that reorders take prims in a route file would reorder "newest". Nothing in theatre_py does that.
- theatre_py mirror: `querylib/list_blocking_cast.default_take` now uses the same steps, and `takes[]` carries `recorded` /
  `authored_order`. "Sound" now matches C++ `IsHardState`: a READABLE INVALID take is sound.
  - This changed one existing assertion. `test_route_posture.py::test_list_blocking_cast_falls_back_to_a_fixable_invalid_take`
    asserted that a NEVER_BAKED take beat an ACTIVE readable INVALID one, with the comment "mirrors the editor". The editor never
    picked that take. It now asserts the editor's answer, plus the inactive case.
  - Still different on purpose: with no sound take at all, C++ returns a hard take ("whatever exists") and Python returns None.

**3. Change leader carries the row travel time.** `PlanChangeLeader` keeps the same batch (one Ctrl+Z).
- After ReLeader's re-points, for every re-pointed row (an edit on the OLD leader's mark L that now arrives with the new leader's mark
  B): if L has an authored `travel_seconds`, it is written to B with `set_route_mark` and cleared on L with `clear: ["travel_seconds"]`.
- No other mark is touched: not a follower's own time, and not a row that is not re-pointed.
- MY call: when B already had its own (follower) time, the row's time replaces it, with a note naming both numbers.
- The label says "... N row travel time(s) moved".

**Tests (pure):**
- `Theatre.Route.Buttons.ChoiceNewestUnrecorded`.
- `Theatre.Route.Row.EditSteps.ChangeLeader`, extended with the move, the replace note and the no-time case.
- `Theatre.Route.Row.PreviewKeys`.
- pytest `tests/test_take_choice_newest_unrecorded.py` (9: the C++ cases, plus a real route file with three takes whose
  `authored_order` is 0/1/2 and whose cast default is the third).

**Generated:** `theatre_tools.json` was regenerated on purpose. It still has 231 tools; only the `list_blocking_cast` and
`list_route_takes` descriptions changed.

**Unverified without a compile / run:**
- The whole C++ side.
- That a round's per-tick Python call feels smooth with 4+ members (each call is about 300-400 ms on the game thread, the same as the
  tray's preview).
- That `GetDependsOnPrims` lists every leader the preview reads.

## As built (ties + cast on open) - 2026-10-25, unreal-engineer (written, NOT built or run; the main agent builds)

The lead (2026-10-25, verbatim): *"when we open the choreoGRAPH, I would like all the items, which are already animated using this to be
loaded into the graph. currently it appears blank, or just loads in the first selection, which may not always be relevant. second, the UX
to make them move as groups is convoluted. for the life of me, i couldn't figure out which two mannys are animated together ... what if i
pick up paler and scaler? we need to represent this better somehow."* The design is the main agent's; every refinement below not quoted
is MINE and says so. Backups: `scratchpad\wave10_base\ties\` (relative paths kept). theatre_py untouched.

**Cast on open** (`FTheatreBlockingMode::SeedCast`, pure rule `TheatreBlockingTies::SeedCast`). Supersedes Q12's "selection, else the
last cast". Cast = every CHARACTER (`/chr/`, body Character, prim on the stage, not the scene camera) with at least one Route take in the
projection (`UTheatreShots::RouteTakes`, any state - MY call: an INVALID / never-recorded take is still "animated using this") + the
remembered cast + the selection at Enter, de-duplicated. Order: characters with takes in remembered order, then new ones by name, then the
rest (remembered, then selected). Props / cameras join only as before (remembered or selected). The selection only FOCUSES: the first
selected character. Persisted as before.
- New shell field `FTheatreBlockingShellState::FocusedPrim` (not persisted, MY call). Set at Enter, by opening a character tab, by a plain
  viewport click on a cast character or one of its mark handles (no Shift, no pick / placement armed), by a takedown row of the Ties list.
- **MY call (deviates from the brief's letter):** a selected character at Enter opens its own tab (`SelectedTab`); with NO selection the
  tray opens on the Cast view with the first character with a take only FOCUSED - opening a character tab by default would hide the Ties
  list, i.e. exactly what the lead could not find. Two-way: one line in `SeedCast`.
- MY call: the cast is seeded once at Enter (no auto-add on later projection changes - a character removed with its chip X must stay out).
- Log at Enter: `[blocking] cast on Enter: N (characters with a Route take a, remembered b, selected c); focus X; tab Y` + one line per
  member with why. Console twin `Theatre.Blocking.Cast.Dump`; `Theatre.Blocking.Focus <name|none>`.

**Ties** (pure `TheatreEditor/Private/Blocking/TheatreBlockingTies.*`; data + viewport `TheatreBlockingTieService.*`, owned by the mode
Enter .. Exit). A tie = an "Arrive with" (follower mark -> leader take + mark) or a takedown (attacker paired beat -> victim beat).
- **Data, no new query:** the projection's `GetDependsOnPrims` says which chosen takes take part in any edge; only those (and the leader
  takes their links name) are read with the existing `TheatreRouteTakeReader::ReadTakeView` (= `querylib.get_route_take`), ONE read per
  tick, cached per take by its projected input hash, borrowed from the group service when it already holds a fresh read. An untied crowd
  extra is never read. MY call over a new `list_route_takes` read per refresh (that would be one full shot build per edit).
- **Groups** = connected components; members ordered root first, leaders before followers, ties by cast order. Root leader = follows nobody;
  several = the one most others wait for; a loop = first in cast order. A link to a take the tray does not show for its character is KEPT and
  flagged "(names X's other take)" (MY call: hiding a stored link is the lead's complaint). Self links are dropped.
- **Colours:** 8-colour palette (MY values), stable: a set keeps its root's (else a member's) previous colour; new sets take the lowest free.
- **Cast view:** (a) a "TIES" list at the top (max ~110 px, scrolls): one row per set with its swatch - "scaler_1 leads Bro_1, paler_1 -
  arrive with (2 marks each)", "trailer_1 attacks paler_1 - takedown (Rear punch and knee)", both kinds joined with "; "; then "No ties:
  ...", unreadable takes, "reading ties...". Click (`FTheatreBlockingMode::ApplyTieRow`): a set with an "Arrive with" = exactly that set
  Together, its root leading and focused; a takedown-only pair = focus its ATTACKER (MY call: its tab holds the tie, side and Re-place).
  (b) Lanes ordered by set (the Ties order), untied after in cast order; a colour stripe and a label under the name ("leads Bro_1, paler_1"
  / "arrives with scaler_1" / "attacks paler_1" / "taken down by trailer_1", several joined with ", "); the focused lane is outlined.
  (c) The Together header always says what the selection means: amber "paler_1 and scaler_1 are not tied: + Row will tie them (scaler_1
  leads)" (several: "... are not tied to scaler_1: ..."), "Bro_1 already arrives with Manny3", "paler_1 is already in trailer_1's takedown -
  rows can still be added" / "trailer_1 already attacks paler_1 - rows can still be added", or "Already tied: <row>". Never says "group".
- **Viewport lines:** one `ULineBatchComponent` + `UTextRenderComponent` labels on a transient holder ("choreoGRAPH tie lines"). Arrive
  with = solid leader mark -> follower mark, label "with"; takedown = dashed victim's takedown mark -> attacker contact mark, label
  "takedown". Bright (4 px, opaque, labelled) for the focused character's set and every set a Together member is in; faint (1.5 px, alpha
  0.3, no label - MY call) for the rest. `Theatre.Blocking.Ties.ShowFaint 0` hides faint ones, `Theatre.Blocking.Ties.Show 0` all. Rebuilt
  only when the graph / focus / Together / those CVars change (inputs compared each tick); labels face the camera as it was at the rebuild.
- **Hooks added (my files):** `UTheatreRouteGroupService::FindHandleOwner` (row handle -> prim / mark) for viewport focus;
  `UTheatreRouteEditService::FindHandleMark` (the tray's handle) - part of the minimal TheatreRouteEdit hook the tray task was given.
- **Console:** `Theatre.Blocking.Ties.Dump` (sets, root, colour index + hex, row text, every lane label, every link with marks, untied, the
  Together note), `Theatre.Blocking.Ties.Select <row>` (what a click does), `Theatre.Blocking.Ties.Reread`, `Theatre.Blocking.Cast.Dump`,
  `Theatre.Blocking.Focus <name|none>`. Log category `LogTheatreBlockingTies`.
- **Tests (pure, unbuilt):** `Theatre.Blocking.Ties.Components` (star, chain A->B->C, two separate sets, untied, takedown + arrive with in
  one set, duplicates / self links, two roots, a loop, row actions), `.Colours` (stable across a set vanishing / appearing), `.Wording`
  (row text incl. differing counts and the other-take flag, chain clauses, lane labels with two roles, untied line, every Together note),
  `.CastOnEnter` (the blank-open case, remembered order, the selection only focuses, a selected prop never focuses).

**Needs the lead's eyes:** whether opening on the Cast view (no selection) is right; the palette on the dark viewport; whether faint lines
help or clutter a crowd (CVar); the label orientation after orbiting (rebuilt on change only); that a plain click on a character in the
viewport focusing it (and following it with the tab when a character tab is open) does not fight the details panel.

**Unverified without a build:** all of it. Read in headers: `UTextRenderComponent` setters, `FSlateFontMeasure::Measure`, `STextBlock::
OverflowPolicy`, `SBox::MaxDesiredHeight`. The per-read cost is the tray's (~0.3 s each, one per tick) - a crowd with many ties spreads its
first reads over that many ticks.
