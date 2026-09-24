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
- Every stop mark hit within **5.0cm** at its **authored time ±1 frame** (24 fps). Pass-through marks crossed on time.
- Gait visibly stages up and down per D9's measured bands; no walk cycle above the walk band's measured max
  (the 550 cm/s slide-walk of 2026-09-24 does not recur).
- Infeasible legs produce the D4 warning and still solve.
- Marks and take survive an editor restart (loaded from USD); an agent can move a mark via `theatre_dispatch`
  and the take shows stale.
- Baked `SkelAnimation` activates through the `TheatreAnimTake` path and composes per the layer rules
  (lay payload only; no skel topology outside master).
- Two takes in one shot: ghosts drawn, proximity warning fires when authored.
- Re-recording an unchanged take produces the same joint values (fixed-step determinism; tolerance to be set by the spike).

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
- **Spike 2 (fixed-step bake): mechanically PROVEN, animation NOT yet.** 26× realtime; root and bones bit-identical
  across two seeded runs — but the ABP produced a standing pose while the capsule slid 6m (foot range 0.7cm). Determinism is
  therefore unproven for locomotion. Probe added (ABP decision vars by reflection); next run answers why.
