# Brief: Theatre Shot Simulation (co-simulated takes, pre/post-roll, Route take)

Status: brief (ideation converged 2026-10-01). Next: 65-architecture. **Nothing built. Lead instruction
during ideation: "DONT MAKE EDITS YET, this is just ideation"; this brief and the memory record are the
only writes, made on the lead's explicit "save these rulings to memory and write the design brief".**

Provenance rule for this document: a line marked **RULED** carries the lead's verbatim words. Everything
else is a proposal by the main agent and is labelled as such. Do not promote a proposal to a ruling
without asking.

## Problem

Every take type records or bakes **in isolation**. Each one runs its own clock, starts at the shot's first
frame and ends at its last, and knows nothing about any other take on the stage:

- Characters spawn at the first frame, start moving abruptly and stop abruptly at the end of the sim.
- Nothing can react to anything else: a car cannot stop for (or hit) a pedestrian, and a walker cannot
  make room for someone cutting between two people.
- The capture code is duplicated across take types and **has already drifted**. Bugs fixed in one
  copy were never carried to the others (see "Findings carried in").

## Goals

1. **Pre-roll / post-roll.** Every simulated actor is live before the shot's first frame and still in
   motion after its last, so no start or stop shows on screen unless one was authored.
2. **Co-simulation.** All actor takes in a shot advance on **one** fixed-step clock and can see each
   other's state, so they can interact.
3. **Directed interactions.** Interactions between actors are **events**: visible and movable data the
   director controls, not something that just emerges. Examples:
   - **Car vs pedestrian.** The car brakes to a stop and the pedestrian plays a death animation.
   - **"Lady in red".** Two people walk abreast on a footpath and a third cuts between them. The walker
     nearest the third makes room.
4. **One Route take.** Waypoint and GenAnim takes merge into a single take type. The card selects how
   the move is solved.
5. **Camera after the sim.** Camera takes (controller, VCam) record against the baked sim result, with
   pre-roll.

## Non-goals (v1)

- **Physics solvers.** No Chaos contact, ragdoll or vehicle dynamics.
- **The camera influencing the sim.** For example, no crowd reacting to the lens.
- **Reactive background crowds and traffic.** These come later, but the architecture must not exclude them.
- **Real-time determinism** for a human-operated pass. The camera pass is live and not part of the sim.

## Rulings (lead, 2026-10-01)

- **R1 — Camera is outside the sim.** RULED: "agree, camera doesn't need to be part of the sim. it can
  simply record the whole thing post sim."
  Consequence (proposal): the pipeline has two passes. Pass 1: the shot sim runs deterministically and
  is baked. Pass 2: the camera records live against that bake. The camera pass rewinds to
  `first − preroll`, so the operator is already in the move at the first frame.

- **R2 — Per-actor authoring; any divergence means a re-sim.** The lead objected to a single
  multi-prim "simulation take". RULED: "currently it's easy for me to setup GenAnim/Waypoint takes
  for actors individually which need to move around. how would i do that with one single take type?
  that said, yes, one single divergence, and we will have to re-sim the shot, thats a price i'm
  willing to live with."
  Resulting model: the main agent listed it in its ruling summary, and the lead replied "save these
  rulings".
  - **What you author stays per-actor**: one Route take per car or pedestrian, as today.
  - **What the sim produces is per-shot and derived.** It is not something the user authors. It
    carries a fingerprint over every participating input, and any input change marks the whole shot
    result stale.

- **R3 — No physics.** RULED: "ok let's keep physics solvers out of the question. how about we stop
  the car, and trigger the appropriate death animation?"

- **R4 — Event-driven hero interactions; reactive avoidance only for background, later.** RULED:
  "agree" to the recommendation that the sim detects space-time conflicts and proposes events, and the
  director accepts or moves them.

- **R5 — Pre/post-roll targets.** RULED: "let's assume a shot starts at 1001. currently all characters
  spawn there, and then start moving and then stop abruptly at the end of the sim. i want them to spawn
  5 seconds before 1001 and start their action a little before 1001. the same applies to reaching the
  stop point; they need to reach the stop point at least 5 seconds post the last frame."

- **R6 — Start-mark meaning is option (b).** The start mark is where the character **is at the shot's
  first frame**. The solver works out the run-up behind it. RULED: "let's take option b, as even if we
  say we want to hold at the start for n seconds, this would play out decently."
  The hold argument was checked. With a hold of n > 0, the character stands on the mark at the first
  frame, there is no run-up, and (b) falls back to (a) by itself.

- **R7 — Waypoint + GenAnim merge into one Route take.** RULED: "i am completely fine combining the
  waypoint take and genanim takes into one kind of a take", and on the conflict with the 2026-09-22
  ruling ("build a separate TheatreCharacterTake; do NOT migrate TheatreWaypointTake"): "that was then,
  because it was being worked on by two different people, but now, they share a lot of things, just
  not how they finally solve the move, which can be easily configured via the card."
  **The 2026-09-22 separate-take ruling is SUPERSEDED.**

## Proposed shape (main agent; for 65-architecture to validate)

```
 Per-actor Route takes (authored)        Shot Sim Session (one per shot)                 Outputs
 ┌──────────────────────────┐   inputs   ┌───────────────────────────────────┐  bake   ┌────────────────────┐
 │ marks + timing + holds   │──────────▶ │ one fixed-step clock               │───────▶ │ per-prim caches    │
 │ solver: Kinematic |      │            │ range [first−pre, last+post]       │         │ (xform / skel)     │
 │   CharacterLocomotion    │            │ plan → detect conflicts → events   │         │ + shot fingerprint │
 │ (card-selected)          │            │ → re-plan → step all drivers       │         └─────────┬──────────┘
 └──────────────────────────┘            │ recorders OBSERVE, never drive     │                   │
 Interaction events (data) ◀──proposes── └───────────────────────────────────┘                   ▼
 director accepts / moves ──────────────────────▲                                   Camera pass (live, post-sim)
```

- **The seed is `UTheatreGenAnimBaker`, not the camera workers.** It already has most of the pieces:
  - It owns the clock with a fixed step (`Clock.Engage`) and restores it on every exit path.
  - Pre-roll and settle steps.
  - An asserted check that each sample lines up with its step (`TheatreGenAnimBaker.cpp:1504`).
  - An optional determinism re-run.
  - Cancel bindings for map change, PIE and world cleanup.
  - Aborts deferred to the core ticker, and a commit guard.

  Proposal: lift these from per-take scope to a shot-level session.
- **Drivers are pluggable per Route take.** `Kinematic` is the Waypoint curve, retimed after events.
  `CharacterLocomotion` is the GenAnim solver + proxy + locomotion ABP. Room is left for later drivers
  (e.g. `Vehicle`).
- **Event pipeline (R4).** Solve every route → detect conflicts in space and time (geometric capsule /
  oriented-box proximity per step, no physics) → classify → apply a resolution policy → re-solve →
  repeat until the result is stable.
  - Car-vs-pedestrian: the car gets a stop at the contact point, retimed on its curve; the pedestrian
    gets a `death` event at frame N.
  - Lady in red: the nearer walker gets a sideways offset over a time window. This reuses the
    formation-pathing cross-track offset, which already exists.
- **Recording is observation.** The session samples every participant at fixed steps. Recorders never
  move actors.
- **Run-up / run-out (R6).**
  - The solver routes the run-up on the navmesh behind the start mark.
  - If there's no room (e.g. the shot opens on a doorway into an unbuilt room), it shortens the run-up
    as far as needed, down to starting from rest on the mark, **and reports this on the card**. It
    never silently spawns inside geometry or off the navmesh.
  - The approach heading defaults to the route's first segment extended backwards. A card override
    ("enter from the left") is expected.
  - Run-ups are part of the sim and go through conflict detection, because two run-ups can cross
    before the first frame.
- **Storage range.** The cache covers `[first − pre, last + post]`, i.e. 881..last+120 at 24 fps for the
  R5 example. The shot's playback and render range is unchanged. Per-shot value-clip windows already
  show only the shot's own frames; this needs confirming against `scene_clips` (see Risks).

## Open questions (blocking 65-architecture unless marked)

- **Q1 — Stop-mark meaning. OPEN, blocking.** The main agent assumes the stop side mirrors R6: the stop
  mark is the framed position at the last frame, still moving, and the solver adds ≥ 5 s of walk-out
  past it. That reads R5's "reach the stop point at least 5 seconds post the last frame" as the
  solver's walk-out endpoint. The other reading is that the authored stop mark itself is reached at
  +5 s, i.e. the stop side is option (a). The two put the character in different places on the last
  frame.
- **Q2 — Where the Route take's data lives. OPEN, blocking, one-way door.**
  - GenAnim lives in USD, and USD wins when the two disagree (doc 51 D16(14), doc 54).
  - Waypoint lives in the shot uasset (`Sections`, `bWaypointsDirtySinceBake`).
  - Proposal: USD. It matches GenAnim and the agent-surface contract. It requires migrating existing
    waypoint takes.
- **Q3 — A mark format both solvers understand. OPEN, blocking.** Waypoint points are curve control
  points with timing. GenAnim marks are route constraints that go through the nav solve. If the card
  can switch a take's solver, one mark format must mean the same thing to both, or switching solvers
  silently changes what the marks mean.
- **Q4 — How the per-shot result activates. OPEN, one-way door.** One per-shot artifact activated as a
  unit, or per-prim cache files tied together by the shot fingerprint? Either way, this changes the USD
  layout under the layout layer and the `ActivateTakeForPrim` model.
- **Q5 — Switching the ABP mid-bake for death and hit-react. OPEN, needs a spike.** The pedestrian has
  to leave the motion-matching `SandboxCharacter_Mover_ABP` for a montage or sequence partway through
  the bake. Capture reads the skeletal pose (`CaptureSourceFrame`), so whatever plays is baked; the
  ABP-side switch is the unknown.
- **Q6 — Pre/post-roll lengths and lead-in.** Proposal: shot-level defaults (pre 5 s, post 5 s, action
  lead-in configurable) with a per-take override on the card. Not blocking.
- **Q7 — Avoidance source. Not blocking for v1.** "GAS" in the ideation is taken to mean the Game
  Animation Sample (motion-matching locomotion). To the main agent's knowledge it has no crowd
  avoidance, though this hasn't been verified against the sample's pawn. Engine avoidance options don't
  fit Theatre's stack:
  - CMC RVO needs a CharacterMovementComponent.
  - Detour Crowd needs `UNavigationSystemV1`, which ADR-30 bypassed.
  - Mass avoidance means adopting Mass.

  So v1 avoidance is Theatre's own, event-driven (R4).

## Findings carried in (verified by reading source, 2026-10-01; none built)

Most are independent of the redesign and can be fixed first.

1. **Controller takes drop zoom and lens shift.** `FCameraCaptureWorker` never calls
   `UTheatreStatics::CaptureCineIntrinsics`: `FCameraSample` has no intrinsic fields and
   `ResampleOntoFrames` leaves them 0. `BuildCameraIntrinsicTracks` therefore emits flat zero tracks,
   and Python drops them as constant. The comment at `TheatreStatics.h:406-410` says both workers share
   the helper; that isn't true.
2. **VCam's ManualFocusDistance fix is overwritten.** `TheatreVCamTake.cpp:124-126` sets it, then
   `CaptureCineIntrinsics` overwrites it with `CurrentFocusDistance` (`TheatreStatics.cpp:532`).
3. **VCam crashes if the spawn fails.** The constructor returns before setting `TheatreTimeline` (no
   initializer, `:63`). `AddSection:267` stores the worker anyway, and the destructor at `:100`
   dereferences garbage.
4. **VCam reads `Keys[0]` out of bounds (`:150`)** when stopped with zero samples. `StopCapture` also
   does not cancel a countdown that's still running.
5. **VCam samples on `OnTheatreTimeChanged` and subscribes before the rewind.** Camera fixed both of
   these jitter / stale-first-key bugs; see `TheatreCameraTake.cpp:173-175` and `:288-303`.
6. **VCam caches a raw `FStructView` to its section**, which reallocation can invalidate. When
   interrupted, it removes the section but still writes to USD.
7. **Likely, not traced: VCam doesn't re-run `SetTakeActiveState` after `SetTakeFilePath`.** This is
   the Camera bug fixed at `:258-272`.
8. **Mark and waypoint handle spheres are hit by the character ground probe.**
   - `ATheatreGenAnimMarkHandle` / `ATheatreWaypointHandle` are engine spheres (15 cm radius) set to
     `QueryOnly` + `ECR_Ignore` on all channels.
   - The driver's ground probe is `LineTraceSingleByObjectType` (WorldStatic + WorldDynamic, complex),
     at `TheatreNavDriverComponent.cpp:645-681`. Object-type queries don't use channel responses, and
     the ignore lists contain only characters.
   - Likely symptoms: about +15 cm settle onto the start sphere, and a bump at the goal.
   - **Read from source, not observed at runtime.** Confirm by logging `Hit.GetActor()` on the settle
     hit.
9. **Capture-code duplication.**
   - The countdown is copied between Camera and VCam.
   - The write-out sequence (keys → maps → `SaveAnimationForPrim` → `SetTakeFilePath` → `SaveShot`) is
     copied three times.
   - `UTheatreCameraTake` and `UTheatreVCamTake` duplicate their section and activation methods.
   - Proposal: one shared `WriteRecordedTake` helper + one shared countdown. **Do not** build a
     camera-worker base class with its own sampling clock; the shot sim and post-sim camera pass replace
     that.

## Risks

- **Extended cache range vs value clips.** Samples outside the shot must stay invisible to neighbouring
  shots. Check against the per-shot `active`/`times` windows (memory: value-clip times), and against
  Shot Render, which reads windows from `scene_clips`.
- **Range assumptions.** The controller worker derives `StartFrame` / `SectionLength` from `Keys[0]`,
  so with handles its section would quietly grow. GenAnim's verify step asserts
  `samples == Setup.NumFrames`. Both need to know about the extended range.
- **Infeasible run-ups.** These must be reported, not hidden (see the proposed shape).
- **Raw `UObject*` held by the capture workers** (memory: camera-take GC pointer; don't silently
  "fix"). The session should copy the baker's cancel-on-world-teardown pattern. Switching to
  `TStrongObjectPtr` alone only stops the dangling pointer; the take would still be written against a
  stage that's gone.
- **Determinism of the locomotion ABP under the faked clock across multiple agents** is unproven
  beyond the single-take bake. The determinism re-run should be on by default for shot sims until
  measured.

## Suggested order (proposal)

1. Fix findings 1–8, then add `WriteRecordedTake` and the shared countdown. These don't depend on the
   redesign.
2. Lead rulings on Q1–Q4.
3. Spike Q5 (switching the ABP mid-bake).
4. 65-architecture: shot sim session lifted out of `UTheatreGenAnimBaker`, plus the Route take data
   model.
5. Route take with the `Kinematic` and `CharacterLocomotion` drivers, plus pre/post-roll and run-up
   solving.
6. Conflict detection and events: the two R3/R4 scenarios as acceptance tests.
7. Camera pass against the sim bake, with pre-roll.

## Acceptance criteria (proposal)

- **AC1.** No character or Route-take prop visibly starts or stops within `[first, last]` unless a
  hold or stop is authored.
- **AC2.** Each character is on its start mark at `first` (R6) within the existing 5 cm mark tolerance.
- **AC3.** Car-vs-pedestrian: the conflict is detected and the event proposed. Once accepted, the car
  stops at contact and the death animation starts at the event frame. Re-simming with unchanged inputs
  reproduces both to the frame.
- **AC4.** Lady in red: the walker nearest the crossing gets a sideways offset, and the minimum
  capsule separation stays above a threshold for the whole crossing.
- **AC5.** Changing any participating input marks the shot result stale. Re-simming clears it.
- **AC6.** Camera pass: recording starts at `first − preroll`; the take's authored range is unchanged.

## References

- Prior docs: 51 (GenAnim brief), 52 (Waypoint research for GenAnim), 53 (GenAnim architecture),
  54 (GenAnim out of the shot uasset), 55 (Phase F).
- Memory: authored marks (the 2026-09-22 ruling, now superseded by R7), formation paths (cross-track
  offset), D4 Mover-in-editor-world, navmesh bypass ADR-30, GAS ABP contract.
