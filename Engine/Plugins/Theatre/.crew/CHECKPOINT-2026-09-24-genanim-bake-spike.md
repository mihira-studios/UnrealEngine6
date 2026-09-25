# CHECKPOINT 2026-09-24 — GenAnimTake bake spike (doc 51 kill shot)

**RESUME HERE for TheatreGenAnimTake.** Brief: `.crew/design/51-brief-gen-anim-take.md` (Risks #1 = this).
Full run-by-run history: `.crew/CHECKPOINT-2026-09-24-run-review.md` § "GenAnimTake spikes".

## Status in one line
Straight-line bake **PASSES**: world-ticked proxy at a forced fixed dt → 6/6 runs identical, including the first run
after launch. **Not yet proven:** corners, gait change, several characters at once, fixed spike across two sessions.

## What was decided (and why) — don't re-litigate
1. **Hand-stepped bake is DEAD** (`Theatre.GenAnim.BakeSpike`, runs 1–8). Hand-ticking PathFollowing → Driver → Actor → Mesh
   inside one console command never lets the GASP ABP read the pawn: `HasMover=false` and `CharacterProperties` all zero
   (even `CurrentMaxAcceleration`, which the pawn returns as 548.5 on the same log line) from setup onward, in both mesh-tick
   modes. Spawn order matches the group drive, so it isn't init order. The stop rule was agreed in advance and applied:
   no ninth partition.
2. **Pivot = realtime record with a fixed timestep** (`Theatre.GenAnim.RecordSpike`). The proxy keeps all its ticks, and the
   editor world ticks it over real frames. `FApp::SetUseFixedTimeStep(true)` + `SetFixedDeltaTime(dt)` makes
   `UEngine::UpdateTimeAndHandleMaxTickRate` (UnrealEngine.cpp:3015) set frame delta = dt and **not sleep**; the editor world
   ticks with `FApp::GetDeltaTime()` (EditorEngine.cpp:1967). So the sim advances exactly dt per frame regardless of wall
   clock, running at whatever rate frames come (measured 1.6× realtime, 1 character). The setting is global to the process;
   it's restored on finish, abort and timeout.
3. **The bake must feed realistic motion.** Without the group drive's goal approach, the driver stops at 4000 cm/s²
   (brakeDist 2.8cm, 150→0 in 3 frames). That instant stop made pose search diverge **11–67cm** between runs, starting on
   exactly the stop frame after 247 bit-identical walking steps. With the measured stop decel (73 cm/s² walk, ~2.5s ramp)
   → 0.0000cm. **Motion matching is deterministic under realistic input and amplifies degenerate input.**

## Evidence (TheatreEditor Saved/TheatreNav/*.csv; log timestamps are UTC, local = +5:30)
| Run (local) | Config | Result |
|---|---|---|
| 19:37, 19:39 | BakeSpike mode 0 (mesh TickComponent) | HasMover=false throughout, non-walking pose (7.1/41.6/68.9cm), "deterministic" but meaningless |
| 20:24 | RecordSpike, 6s, NO goal approach | real walk (22.1/81.1/83.8), A=B 0.0000 |
| 20:36 fresh session | same | walk steps 0–247 identical across both sessions; **diverges from step 248 (the stop)**: 11.4cm moving / 67.5cm standing; first run in the process was the odd one out (7.9cm) |
| 20:50 fresh session ×3 | RecordSpike, 8s, goal approach IN | **6/6 identical**: A/B 3D delta 0.0000cm; cross-run bone z 0.0000cm, root ≤0.001cm (CSV rounding); off-dt 0/480; poses 24.1/78.1/47.3 |

Caveat: cross-run comparison is z-only (the CSV stores only each bone's height); full 3D is compared only between A and B
within a run.

## Code state (`Source/Theatre/Private/Blocking/TheatreGenAnimBakeSpike.cpp`, untracked, throwaway)
- `Theatre.GenAnim.RecordSpike x0 y0 z0 x1 y1 z1 [seconds=6] [hz=60] [speedCmS=150]` + `.Abort`. BUILT and verified.
  - `SpawnProxy()` = group-drive spawn sequence (MakeCharacter → agent size → BeginPlay → PathFollowing init → RequestMove).
  - `ApplyGoalApproach()` = group drive's goal case (NavGroup.cpp ~1391–1405): `SetApproachStop(goal, gaitStopDecel, 0, 10)`
    + `SetApproachSpeedLimitCmS(GetApproachStopSpeedCap(dist))`, at spawn and after every world tick.
  - Sampling on `FWorldDelegates::OnWorldPostActorTick` (after EndFrame, LevelTick.cpp:1906); spawn/destroy on the core ticker.
  - Reports off-dt frames (must be 0), per-second ABP state (HasMover must be true), A/B determinism split into MOVING/STANDING, CSV.
- `Theatre.GenAnim.BakeSpike` + `ProbeLive`: kept as-is for the record; dead path.
- Test command (stage with hero1_1 open; `ground trace ignores 6` confirms):
  `Theatre.GenAnim.RecordSpike 4109.77 229.93 -0.5 4662.1 464.4 -0.5 8 60 150`
- No Test A needed first. If Test A ran this session, `Theatre.Nav.DriverAccelCmS2 0` first (its script sets 400).

## Open, in order
1. **Harder path: corners + gait change + N characters** (one variant, one build): waypoint list, per-leg speeds, optional
   N simultaneous proxies. Include a sharp corner, because the TurningBoost snap (55° in one 4cm step, 18:20 run) is exactly
   the kind of degenerate input lesson 3 warns about. More characters also means more worker-thread overlap in the ABP's
   multithreaded update (GASP DDCVar ThreadSafe=True) — a race would show up there.
2. **Cross-session check of the fixed spike**: rerun the command above in any later session, then compare CSVs (z columns)
   with `recordspike-20260924-205027.csv`.
3. **Settle glide never finishes** (seen in the 20:24/20:36 runs): throttle decays asymptotically (0.001 at frame 360), feet
   overshoot 0.15cm and creep back, one `RAMPING` log line per frame. Memory had the glide-crawl fix as verified; either it
   doesn't cover this last cm or it has come back. Recheck with the goal approach in place. A baker's "done" test needs an
   explicit settle threshold regardless.

## Architecture consequences (for the architect, when the spikes close)
- The baker is **world-ticked over real frames at FApp fixed dt**, not hand-stepped. Throughput is bounded by editor frame
  rate (1.6× realtime at one character; unmeasured at N).
- The baker owns the process-global time step while it runs, and must restore it on every exit path.
- The baker must reproduce the group drive's per-frame approach shaping (goal/via-mark stops, speed caps) **exactly** —
  a missing piece doesn't just look wrong, it breaks determinism.
- Treat every motion discontinuity (instant stops, corner snaps, gait pops) as a determinism defect, not a cosmetic one.
- Spike 1 (gait profile) and Spike 3 (Manny skeleton identity, SKM_Manny on the proxy) are DONE — see the run-review checkpoint.
