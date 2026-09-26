# Brief: TheatreGenAnimTake — directed, timed character blocking baked to USD

Ideation 2026-09-24, lead + Claude. Every decision below was made by the lead in that session unless marked
*(Claude's recommendation, accepted)*. Nothing here is built.

## Problem
A director can place nav marks, add holds/turns, set speeds and watch characters walk them live under the
full locomotion ABP (verified 2026-09-24) — but nothing survives the run. Marks are transient editor actors
replayed by pasting console commands; the performance is not on the timeline, cannot be scrubbed, and never
reaches USD. And the authoring language is wrong for a director: they set cm/s, when what they mean is
"get to mark 2 in 2.5 seconds, hold a beat, then go".

## Goals
- The director authors **marks with times**, not speeds: "arrive at mark N T seconds after leaving mark N-1".
- The system derives speed and **gait** per leg: accelerate through gaits to the top gait the timing needs,
  cruise, decelerate only if the mark is a stop. Short legs may never reach the top gait — correct behaviour.
- Every mark is hit **on time, by construction** (C++ owns the transform; root motion off; animation is cosmetic
  — ruling 2026-09-22). The cost of an unachievable timing is foot slide, never a missed mark.
- The performance is **baked** to a `SkelAnimation` on the Manny prim, scrubbable on the timeline.
- Marks and take data persist in **USD**, editable by agents through `theatre_dispatch`.

## Non-goals (v1)
- **Actions** (pick up, kick, contextual interactions, motion warping to targets) — v2. Gaits first.
- **Any skeleton other than Manny.** No retargeting, no Mixamo, no bb3 heroes (baahu is Mixamo body + Rigify
  face + custom Ctrl/sleeve joints, verified). The transfer/ingestion pipeline is its own future ideation.
- **Automatic inter-character avoidance.** Each take is solved independently; proximity is flagged, not fixed.
- **Formation spreading / arrive-together pacing** across takes (group-drive features; per-leg authored time
  makes arrive-together redundant).
- A generative motion model. The name anticipates one (see Risks); v1 is path solve + motion matching.

## Users & key scenarios
- **Director / layout artist** blocking a shot:
  1. Adds a GenAnimTake to a character → a small **marks panel** opens.
  2. Adds/removes/moves marks; per mark sets leg time, hold, turn, optional gait override.
  3. Presses **Record** → fixed-step bake → scrubbable result.
  4. Deselects → panel closes. Re-selects → edit and re-record. An edited take shows **stale** until re-recorded.
- **Two characters crossing**: the selected take is editable; every other take in the shot draws **ghosted,
  read-only** marks + path with arrival times at each mark, so timing can be aligned by eye. A toggle hides ghosts.
  *(Claude's recommendation, accepted.)*
- **Enters running / exits running**: a flying start is a property of the **start mark** (initial gait/speed); a
  flying exit is a pass-through mark (no stop) or a gait override.
- **Agent-directed blocking** ("have her reach the door by 2.5s") — enabled by marks-in-USD, not built in v1.

## Constraints
- Skeleton: Manny only (`SKM_UEFN_Mannequin` proxy ↔ the Manny prim on stage; same skeleton, no retarget).
- Runtime: Theatre.exe editor world (non-PIE); `ATheatreCharacterProxy` + `BP_TheatreCharacter` +
  `SandboxCharacter_Mover_ABP`; thread-safe anim update on (DDCVar).
- USD layer rules are hard: master = static skel binding; lay = payload only; scene_clips = pure ClipsAPI.
  Interactive edits go to `..._lay_{ver}_edits.usda` (ratified 2026-09-11).
- Stage 24 fps, Y-up, metres; agent surface is UE conventions (CLAUDE.md contract).
- Lead owns builds and visual QA.

## Key decisions & rationale
| # | Decision | Door |
|---|---|---|
| D1 | **Name: `TheatreGenAnimTake`.** Distinct from `TheatreAnimTake` (DCC/mocap import). Decide before the USD schema records a take-type token — after that a rename is a migration. | one-way once schema ships |
| D2 | **Marks, take identity, target character, per-mark params and the bake's staleness hash live in USD**, in the shot's `edits` layer. **USD is the source of truth; the take UObject is a projection rebuilt from it** and holds nothing USD doesn't. First step of the lead's stated direction to move all sequence/shot uasset data to USD. | **one-way** (schema) |
| D3 | **Timing is relative: leg time counts from DEPARTURE of the previous mark** (after its hold). First leg counts from take t=0. The panel shows the running **absolute** arrival time per mark — display only, never a constraint. | two-way |
| D4 | **Infeasible timing: warn, solve anyway.** Stylistic over/under-speed is legitimate. Warning is informational (e.g. "leg 2: 1200 cm/s, 2× sprint — feet will slide"). Too slow ⇒ slow walk. | two-way |
| D5 | **Gait override on mark N applies to the leg INTO N** ("arrive at mark 2 running"). | two-way |
| D6 | **Bake, don't re-simulate.** Motion matching is history- and frame-timing-dependent; scrub must play a recorded result. Plan + result both stored; editing the plan marks the result stale. *(Claude, accepted.)* | two-way |
| D7 | **Fixed-timestep bake** sampled exactly on stage frames — never the editor's wall clock (the 09-24 ensure hitch cost 3s of wall time in a live drive). *(Claude, accepted.)* | two-way |
| D8 | **One activation path.** The bake's output is the artifact `TheatreAnimTake` already consumes (`SkelAnimation` via `load_skel_anim_to_layer`); GenAnimTake hands off to that machinery rather than growing a second one. *(Claude, accepted.)* | two-way |
| D9 | **Gait parameters are MEASURED from Manny's animation data**, not tuned by eye — per gait: nominal/min/max speed, accel time+distance from standing, stop distance. Stored in a per-skeleton gait-profile asset the solver reads. Also fixes the known mismatch: one 400 cm/s² approach decel for every gait vs gait-specific stop clips. | two-way |
| D10 | **Independent per-character solve.** Pathing for N=1 is free from the group drive; time-driven legs, gait staging and the fixed-step bake are new. Proximity between takes is warned ("A and B within 30cm at 2.4s") and visible in ghosts. | two-way |
| D11 | **Rebake scope: editing a character's marks re-solves THAT character only — never the others in the shot** (lead, 2026-09-25: *"this should definitely never happen"*). Inter-character interaction (leaning away when too close) is deferred until it exists as a feature. Consequences: (a) the baker runs **one proxy per solve** — a shot's first bake of N characters is N sequential solves, so no coupling is possible by construction; (b) the group drive's **arrive-together pacing must not run in the baker** — it derives one character's speed from the others, so an edit to A would silently change B's solve; per-character approach shaping (goal/via-mark stops, speed caps) stays; (c) other characters' baked samples are frozen, so D10's proximity warning is the only guard against walking into them. | two-way (v1 scope) |
| D13 | **Two mark kinds, two trajectories** (lead, 2026-09-25: *"missing the mark if the run is continuous to the next point is fine; that's how humans run. if the director asks the character to stop at the turn waypoint, wait a bit, and then move, then we can't miss the mark"*). **Pass-through mark** (no action) = a route hint: the corner is ROUNDED at a speed-derived radius and the character may miss the vertex (≈0.41r at 90°). **Stop mark** (hold > 0 or an authored turn) = exact: the path splits into separate legs there, velocity reaches 0 on the mark (5.0cm), any heading change is a standing turn — no rounding. Same stop/no-op definition as the group drive's pump (`IsNoOp`). A pass-through mark's timing is measured at CLOSEST APPROACH. Not expressible in v1 (Claude): "hit this mark exactly while running". | two-way |
| D14 | **Chooser randomness is ACCEPTED in bakes** (lead, 2026-09-25, on the options seeded-stream / randomization-off / accept: *"do nothing"*). Idle-break and equal-cost tie-break picks may differ between bakes of the same take; no engine-fork Chooser patch, no content change. Consequence (Claude): the determinism diagnostic moves from bones to the ROOT — two solves of the same input in one process must produce an identical root/capsule trajectory (held at ≤0.0001cm in every 09-25 run, even with the chooser diverging); bone deltas are not checked. | two-way |
| D15 | **v1 interaction model** (lead, 2026-09-25). Selecting the take opens a viewport overlay card (waypoint-take pattern) where marks are added/removed; no GenAnimTake selected → no card. Marks in the scene are templated/non-selectable EXCEPT while their take's card is open, when they are draggable handles (lead: *"obviously 1"*). No live path preview: dragging a mark only marks the take dirty; the path is drawn after the next navmesh solve (*"yes, i'll live with this for v1"*). Play/Record: dirty or never baked → solve + bake; baked → play/scrub; scrubbing a dirty take does nothing. Leg time is OPTIONAL (blank = gait's natural cruise speed); gait **auto = walk** (*"optional leg time, auto = walk"*). Mark kind (pass-through vs stop) is derived from hold/turn per D13, shown in the row, not chosen. Improvements (previews, background bakes) deferred until the pipeline ships. Card vocabulary (lead-approved 2026-09-25): columns grouped **GETTING HERE** (Travel, Gait — the leg INTO the mark) and **AT THIS MARK** (Hold, Turn); "Leg" renamed **Travel** (tooltip: *time to get here from the previous mark, counted from when it sets off; blank = natural pace for the gait*); the START row has editable Hold and Turn (hold-then-go), and a mark with a hold shows *arrives X · leaves Y*. **Add Marks APPENDS** (new mark becomes the goal; the old goal becomes a pass-through), rows **drag to reorder** (START row fixed); card docks bottom-right of the viewport with its **bottom edge aligned to the transport (play) widget's bottom edge** (lead: *"append for v1, with drag to reorder rows… we're mostly golden here"*). Mock: https://claude.ai/artifact/EF6Yqt9fnwAnRQsL4SwoXM | two-way |
| D16 | **Doc 53 review resolutions** (lead, 2026-09-25: *"you're good"* — accepting Claude's recommendations as listed, wholesale). (1) Root motion in the root joint of the baked SkelAnimation: accepted PROVISIONALLY; the first phase-2 task is a read-back test (stub cache with real Manny joints, root walking tens of metres, loaded through the TheatreAnimTake path, visible + correctly placed for the whole path) and nothing builds on the door until it passes. (2) Gait **auto = walk when Travel is blank; when Travel is set, auto picks the gait the implied speed needs** (amends D15; explicit gaits still get the D4 warning). (3) START facing = slot's placed yaw, START turn relative to it. (4) Dirty take: per D15 scrub does nothing; the old cache stays on disk until re-Record. (5) Standing turn happens INSIDE the hold (hold = total time at the mark; a turn longer than the hold extends it + warns). (6) Solver/code/profile change since bake → soft badge, still plays. (7) Set/navmesh changes not detected in v1. (8) Keep all cache versions for now. (9) Hide `/world/{scope}/takes` in the outliner. (10) Flying start: later. (11) Bake rate 72 Hz, after the spike re-validates determinism at 72 Hz. (12) Layout-version edits-by-filename hazard: separate ticket, out of scope. (13) Scene mode refreshes only on exit_shot: accepted for v1. (14) GenAnimTakes kept out of the shot uasset, pending an unreal-engineer feasibility read as phase 2's first step. | mixed — (1) one-way, provisional |
| D17 | **Take + mark data live in their own per-character file, REFERENCED into edits** (lead, 2026-09-25: *"it would be better if it's written into it's own file … otherwise this really will explode the edits file up bigly, not to mention may cause write errors down the road"*; on reference vs payload and the name: *"yes, reference not payload, name's fine for now"*). File: `{shot}/takes/{slot}/{seq}_{shot}_{slot}_genanim.usda` (defaultPrim holds all of that character's GenAnimTakes + marks), next to its bake caches. Edits gains ONE arc per character, authored once: `def Scope "takes" { def "{slot}" ( prepend references = @…_genanim.usda@ ) }` *(corrected by Claude 2026-09-25: the originally written `over "takes"` hides every take — Traverse skips prims under an undefined `over`; found by the architect's composition check)*. All later authoring (add/drag/reorder marks, param edits, Record's bake record) writes ONLY that file via Sdf — never the stage edit target (edits is UE's viewport-drag target and often dirty). Reference, not payload: payloads unload (SetPayloadLoaded / load-none) and takes would vanish. Consequence (Claude): a layout version copy carries the arc, so takes are shared across layout versions. Name is provisional ("for now"). | one-way (file layout) |
| D18 | **Fix the dprim skel binding before any GenAnimTake build** (lead, 2026-09-25: *"YES"*, in reply to Claude's proposal). Finding (verified with pxr on the real stages): bhalla (sq01) binds `skel:animationSource` on the **Skeleton** `…/bhalla/root` → `…/root/Animation` and works; the Manny dprim (sq02) was bound on the **SkelRoot** `…/manny` → `…/manny/Animation`, so the asset's own Skeleton binding (`manny/root/Animation`) wins and lay payloads drive nothing, silently. Both assets have identical structure. *(Cause corrected 2026-09-25 by the phase-2b python-engineer: the divergence is the GENERIC `add_asset` path — `find_skel_root_in_asset` returns the SkelRoot — not a dprim-only path; sq01 is correct only because older code wrote it, and sq03's real heroes baahu1/bhalla1/kattap1 are also misbound (dry run on a copy). Fixed in theatre_py `utils/skel_binding.py` + `_skel_authoring.py` + `bind_skel_topology_to_master.py`; repair tool `stagelib/_repair_skel_binding.py`.)* **SECOND FINDING (verified): the Manny dprim mesh is NOT SKINNED in USD** (1 mesh, 0 joint influences; bhalla 17/17) — a baked SkelAnimation on hero1_1 moves the skeleton but no mesh deforms. Manny is the only v1 character (brief), so the skinned Manny kit item is a v1 PREREQUISITE, not just a test concern. Fix in theatre_py: bind on the prim UsdSkel actually binds (the Skeleton), found by binding query not naming; cache that suffix (`manny/root`) so `load_skel_anim_to_layer` targets `…/root/Animation`; repair sq02 master for hero1_1–3 via unbind + rebind with a backup. | two-way (data repair reversible) |
| D19 | **D17 follow-ups, accepted as Claude recommended** (lead's *"YES"* to the same message; Claude's reading, flagged to the lead as such). File name `{seq}_{shot}_{slot}_genanim.usda` is FINAL (it is written into every edits arc). Character link = `string theatre:genAnim:characterPath` checked on every load (loud ORPHANED error) — a `rel` out of a referenced file is silently dropped. The genanim file is saved on every write (sole writer; a deliberate exception to the house no-save rule, for this file only). The one edits arc is authored IN MEMORY and saved with the artist's normal save — never force-saved; the shot loader re-adds a missing arc from the genanim files it finds under `takes/`. SHADOWED guard: read take data from the genanim layer itself and error loudly if edits holds an override. A bake made in another layout version shows a "baked in another layout version" badge. | one-way (name) |
| D20 | **Phase C inputs, lead answers 2026-09-25 (multiple-choice, options as Claude worded them).** (1) Gait gap: when no gait's band can hit an authored travel time, lead chose *"Hit the time, warn"* - use the gait whose band is nearest the needed speed, run it outside its band if needed, warn on the card; the authored time is honoured (consistent with D4). (2) Deleting an ACTIVE take saves the whole lay layer (inherited from `remove_payload`), including unsaved artist edits: lead chose *"Accept for v1"* after Claude recommended making it in-memory. Recorded objection: a delete can silently persist unrelated unsaved lay edits; revisit after v1. | two-way |
| D21 | **PF8 ratified** (lead, 2026-09-26, verbatim: *"PF8 is fine, keep it"*). The group drive, nav harness and NavProbe read agent dimensions from the persistent Phase F settings (defaults 34 / 180 / 35 / 44 cm/deg, bMeasured=false) and no longer refuse when no agent CVars are typed. This supersedes ADR 33 D3's refuse-when-unset rule FOR THOSE TOOLS: a settings value is an explicit, recorded configuration, not a silent default. FTheatreNavAgentParams itself still refuses invalid values. | two-way |
| D12 | **Reproducible rebakes are NOT a product requirement.** A bake happens once; its USD samples are the truth; a re-record is a new result, not a reproduction (lead, 2026-09-25). **Determinism is kept as an ENGINEERING DIAGNOSTIC:** identical input in the same process must produce identical output, and a divergence is a defect to investigate (thread race, off-dt frame, missing approach shaping), never "motion matching varies". Rationale (Claude): pose search is a deterministic best-match over a fixed database — 247 walking steps bit-identical across two sessions, 6/6 identical in the 09-24 20:50 session. Its apparent randomness is chaotic amplification of input differences at near-ties (the 11–67cm stop divergence), which makes divergence the only race detector we have. | two-way |

## Risks & open questions
- **KILL SHOT — can the locomotion ABP be baked at a fixed step in Theatre's editor world, deterministically?**
  Everything verified so far ran live on the editor tick. A bake needs to step the driver, PathFollowing and the
  ABP (thread-safe update + pose search) manually at fixed dt — faster than realtime ideally, at minimum
  independent of frame rate — and read bones on frame boundaries. Unproven. Spike this before architecture
  commits to it. Fallback: realtime record with a fixed-dt accumulator (slower, still frame-rate independent).
- **Does motion matching read a mid-move gait change well?** Walk→run→sprint staging within one leg has never
  been run; today gait is constant per move. Measure after D9.
- **Stop-clip vs ramp length**: approach deceleration must match the gait's measured stop distance (D9), or the
  stop animation finishes before the capsule does.
- **Manny prim ↔ proxy skeleton identity**: assumed identical (same joint names, order, rest pose). Verify the
  stage Manny's UsdSkel joints against `SKM_UEFN_Mannequin` before writing the baker — joint order in USD is
  authoritative, not UE's bone index order.
- **Schema shape (D2)** — prim type vs typeless `def` + `theatre:` custom attrs, mark ordering, stable IDs,
  where the stale hash lives. Architect's call; it's the one-way door, so review it hard.
- **Naming honesty (D1)** — "Gen" reads as generative AI. Defensible as forward naming (ARDY / NVIDIA motion
  generation could slot behind the same take); do not market v1 as more than it is.
- Carried: interpenetration on inverting paths (18.7cm vs 68cm agent) now surfaces as a D10 warning, not a fix.

## Acceptance criteria
- A director can create a GenAnimTake on the Manny prim, add ≥3 marks with leg times/holds/turns/overrides in
  the panel, Record, scrub the result, deselect/reselect and re-record — without touching the console.
- Every stop mark hit within **5.0cm** at its **authored time ±1 frame** (24 fps). Pass-through marks: closest approach
  on time (D13); the corner is visibly rounded, never a one-frame pivot.
- Gait visibly stages up and down per D9's measured bands; no walk cycle above the walk band's measured max
  (the 550 cm/s slide-walk of 2026-09-24 does not recur).
- Infeasible legs produce the D4 warning and still solve.
- Marks and take survive an editor restart (loaded from USD); an agent can move a mark via `theatre_dispatch`
  and the take shows stale.
- Baked `SkelAnimation` activates through the `TheatreAnimTake` path and composes per the layer rules
  (lay payload only; no skel topology outside master).
- Two takes in one shot: ghosts drawn, proximity warning fires when authored.
- Editing one character's marks re-solves only that character; every other take's baked samples are byte-unchanged (D11).
- Determinism diagnostic (D12/D14): two solves of the same input in the same process produce an identical ROOT trajectory
  (≤0.001cm). Bones are not compared — Chooser random picks are accepted (D14). Not required across sessions or machines.

## Suggested next step
1. **Pre-architecture spikes (before any design commits):**
   - **Gait measurement** — editor Python script (Claude writes, lead runs) extracting root-motion speed,
     start/stop distances and durations from Manny's walk/run/sprint loops, starts and stops → gait-profile data.
   - **Fixed-step bake spike** — step one proxy + ABP manually at fixed dt in the editor world, read bones per
     frame, compare two runs for determinism. Answers the kill shot.
   - **Manny skeleton identity check** — stage Manny UsdSkel joints vs `SKM_UEFN_Mannequin`.
2. Hand to **orchestrator → architect** for the design (USD mark schema — D2's one-way door; time-driven gait
   solver; bake pipeline; panel + ghost UX; TheatreAnimTake hand-off). Disciplines: **Unreal** (take, panel,
   solver, bake), **Python / USD** (schema, dispatch atomics, SkelAnimation write).

## Addendum 2026-09-24 — spike results so far
- **Spike 3 (skeleton): CLOSED.** Stage Manny = 161-joint SK_Mannequin; proxy moved from SKM_UEFN_Mannequin (87) to
  **SKM_Manny** — lead-verified to animate under the locomotion ABP in Theatre. Joint ORDER / rest-pose identity vs the USD
  `restTransforms` still to check in the baker.
- **Spike 1 (gait profile): MEASURED** from 30 forward loop/start/stop clips — `Saved/TheatreGaitProfile.json`.

  | style.gait | loop cm/s | start → 90% | stop | stop decel cm/s² |
  |---|---|---|---|---|
  | Neutral.Walk | 200 | 0.3s / 30cm | 273cm / 1.4s | ~73 |
  | Neutral.Run | 500 | 0.6s / 144cm | 420cm / 1.0s | ~298 |
  | Neutral.Sprint | 700 | 1.1s / 435cm | 487cm / 0.9s | ~503 |
  | Relaxed.Walk | 165 | 0.3s / 28cm | 242cm / 1.6s | ~56 |
  | Relaxed.Run | 375 | 0.5s / 82cm | 401cm / 1.3s | ~175 |
  | Relaxed.Sprint | 585 | 0.8s / 253cm | 594cm / 1.4s | ~288 |

  Consequence: the shipped single approach decel (400 cm/s²) is ~5× too hard for a walk stop and too soft for a sprint stop.
  The solver's decel must be per gait. OPEN: which style (Neutral vs Relaxed) the ABP's chooser actually runs.
- **NEW SOLVER REQUIREMENT — corner speed limits.** Found 2026-09-24 (orbit bug): turning authority is now instant
  (`TurningBoost` 8 ⇒ direction snaps each tick at 60 Hz), so corners are taken at full speed with no radius. Realistic
  cornering must come from the solver capping speed into a corner, v ≤ √(a_lat · r), per gait — not from the integrator.
- **Spike 2 (fixed-step bake): SUPERSEDED — see update below.** 26× realtime; root and bones bit-identical
  across two seeded runs — but the ABP produced a standing pose while the capsule slid 6m (foot range 0.7cm). Determinism is
  therefore unproven for locomotion. Probe added (ABP decision vars by reflection); next run answers why.
- **Spike 2 update (2026-09-24 evening): hand-stepping is DEAD; world-ticked record at fixed dt PASSES the straight line.**
  The ABP never reads the pawn outside the live world tick (8 runs). Pivot = `Theatre.GenAnim.RecordSpike`: the editor world
  ticks the proxy under `FApp` fixed time step (sim advances exactly dt/frame, ~1.6× realtime at one character). With the
  group drive's goal approach in place → 6/6 identical. Without it, the instant stop diverged 11–67cm: degenerate input
  (instant stops, corner snaps) is a determinism defect. Detail: `.crew/CHECKPOINT-2026-09-24-genanim-bake-spike.md`.
- **FINDING 2026-09-25 (Test A, 1 char @450): the corner cap is defeated by path subdivision.** Recast string-pulls a
  hairpin around an eroded obstacle end into four ~45° vertices (`[0][2..5]`: (5332,750)→(5362,780)→(5362,910)→(5332,940)).
  `ComputeCornerSpeedCap` judges each vertex alone; 45° allows 500 cm/s > cruise, so it never bound (no "corner ... braking"
  line) and the character went through a ~180° turn inside ~190cm at 450 cm/s (≈3g lateral). The solver's corner limit
  must use accumulated heading change over a window (≈ turn radius from the polyline), not per-vertex angle.
- **FINDING 2026-09-25 (Test A, clean 90° L, 3 runs): every corner is a ZERO-RADIUS pivot, cap on or off, walk or run.**
  Lead, viewport: cap on @450 (braked to 250, logged) → "hard 90 degree turn by stopping and starting at the turn. very
  unnatural"; cap off @450 → "pivoted big time on the corner on one leg"; walk @150 (cap never binds) → "same exact 90
  degree pivot". Cause: stock `FollowPathSegment` steers at the next VERTEX and TurningBoost snaps velocity to the new
  segment in one tick, so the path has no radius at any speed. A speed cap cannot fix a zero-radius turn (lateral accel
  v²/r is unbounded for r=0 at any v>0) — it only chooses which clip motion matching uses to hide the snap. **The solver
  must round corners geometrically** (a turn radius / look-ahead that starts the turn before the vertex), and the speed
  limit must come from that radius (v ≤ √(a_lat·r)) — which also fixes the hairpin finding above. OPEN (lead): how close
  must a character pass a pass-through mark? A rounded 90° corner of radius r misses the vertex by ≈0.41r.
- **CORNER ROUNDING IS A v1 PROTOTYPE — RE-ARCHITECT AFTER v1** (lead, 2026-09-25: *"for v1, i'm ok with the prototype
  as described"* / *"make a note of this though; we need to architect it better for sure once the v1 is built"*).
  Prototype = `Private/Blocking/TheatreNavCornerRounding.*`: pass-through vertices become sampled fillets inserted into the
  FNavigationPath (one curve for steering, corner cap and predictor), r = max(MinRadius, v²/a_lat) clamped to half-legs and
  to a solve-time walkable radius; driver cap gains a curvature (circumradius) term. Known debts for the architect:
  (1) obstacle-wrapping corners cannot be rounded inward — needs outward leg offset ("swing wide"); (2) walkable-radius
  search assumes a smaller fillet is walkable if a larger one is; (3) radius from CRUISE speed, not the solved speed at
  the corner; (4) rounding lives at drive time in the group drive, not in a solver that owns timing (D3/D5 legs).
- **FINDING 2026-09-25 (clean-world partition) — THE NON-DETERMINISM IS AN EXPLICIT RANDOM TIE-BREAK, NOT CHAOS.
  D12's Claude-written rationale ("pose search is a deterministic best-match; apparent randomness is chaotic amplification")
  is WRONG in its mechanism.** `Chooser/Private/RandomizeColumn.cpp:111,163` picks among rows within `EqualCostThreshold` of
  the lowest cost (and among idle-break rows) with `Context.RandomStream ? … : FMath::FRandRange(…)`; nothing in Chooser or
  PoseSearch sets `RandomStream`, so it is always the global `FMath` RNG = CRT `rand()` (`GenericPlatformMath.h:603`), whose
  state MSVC keeps PER THREAD. With the ABP updating thread-safe on pool workers, our game-thread `FMath::RandInit` never
  reaches the draw. The Mover ABP uses `CHT_MoverCharacterAnimations_PoseMatch`, which has a `RandomizeColumn` and 20+
  `*_Idle_Break_v0N` rows. Evidence: clean world — control straight line MOVING 0.0000cm but STANDING 61.9cm (idle break
  picked in B, not A: hand_r range 78.0 vs 53.5); L walk→run MOVING 0.003cm, STANDING 39.0cm; L run→walk MOVING 0.37cm at
  the arc, STANDING 0.0000. With two leftover Test A proxies animating (more pool-thread draws): 2.5/7.5cm MOVING blips from
  t=0.27s on straight legs. D12's PRODUCT ruling (no reproducible rebakes) stands; its DIAGNOSTIC needs the randomness
  controlled before identity can be expected. Also: the lead's 09-24 window-drag hypothesis for the 20:36 divergence is now
  PLAUSIBLE (editor activity perturbs RNG state), contrary to Claude's earlier dispute. OPEN (lead): seeded stream per take
  (engine-fork Chooser patch; reroll-able idle variety) vs. randomization off for bakes (content) vs. accept.
- **2026-09-25: BAKE SPIKES CLOSED.** Kill shot answered: world-ticked fixed-dt bake works; rounded corners + per-leg gait change
  work (gait switches after the arc); settle threshold works; root trajectory deterministic. Carried into architecture as a
  verification item, not a spike: USD `Animation` joint ORDER vs SKM_Manny bone order (Spike 3 remainder).
- **2026-09-25:** cross-session check dropped (D12). Next spike = corners + gait change, **one character** (D11 removes
  the simultaneous-N case); arrive-together pacing excluded.
