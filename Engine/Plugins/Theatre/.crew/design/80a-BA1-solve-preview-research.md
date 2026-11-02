# 80a - BA1 research: solve preview for a CHARACTER Route take

Status: RESEARCH + decisions, 2026-10-12. Written before code. Sources read: `TheatreGenAnimSolver.h/.cpp`,
`TheatreGenAnimSolveWorld.h/.cpp`, `TheatreGenAnimBaker.cpp` StartBake (:850-1245, ReadMarks :537),
theatre_py `animlib/_route_take.py`, `_route_beats.py`, `add_route_mark.py`, `querylib/get_route_take.py`,
`utils/ue_bridge.py`, ADR 69, doc 66 s5.

## 1. Headline finding: no Route planner exists, so there is no authoritative Route -> solver mapping

Today ONLY `UTheatreGenAnimBaker` bakes, and it reads GenAnim marks (`hold_seconds`, `turn_degrees` per mark). The Route
take (ADR 69/70) removed both: **a Character mark with `holdSeconds` is refused; time at a mark = the sum of its beats**
(ADR 69: "Character time-at-mark = sum of beats"). The "beat schedule" that would turn beats into solver holds is
doc 66 s5 step 6 and is unbuilt (grep: no beat/elastic code in Source/). So this preview defines the beat -> (hold, turn)
mapping for the first time. It follows the ADR text where the ADR is specific, and where the ADR leaves a value to a
runtime provider (clip length, elastic slack, moments) it does NOT guess: it says so per beat, per mark.
The "within ~0.3 frames" figure is the baker's measured agreement with the solver on a GenAnim gate take; a Route take
cannot be baked at all yet, so for beats other than idle / relative turn the prediction is unverifiable by construction.

## 2. Solver input (TheatreGenAnimSolver::FMarkInput, cm / deg / s, UE world)

| Field | Meaning |
|---|---|
| `LocationUE` | mark position; navmesh-snapped by FindPath (snap extents from CVars) |
| `HoldSeconds` | stand time on arrival. interior hold>0 or turn!=0 => STOP (velocity 0, sharp corner); else PASS (rounded, carries speed). START/GOAL positional. |
| `TravelSeconds` | <0 blank = natural cruise of the leg's gait; >=0 = leg INTO this mark must take exactly this long (solves cruise via the trapezoid, never length/travel). START: ignored (baker forces -1). |
| `GaitName` | "" / "auto" staged (blank travel -> Walk; authored travel -> smallest gait whose band fits); walk/run/sprint explicit |
| `TurnDeltaDeg` | signed, + = right. Only its magnitude drives timing: turn time = abs(delta)/TurnRateDegS, happens INSIDE the hold: departure = arrival + max(hold, turnTime) |

Also: `FSolveParams.StartYawDeg` (output-only: it only fills `Marks[0].FacingYaw*`, never timing), `TurnRateDegS`.
World half (`SolveOnWorldNavmesh`): ONE recast/detour bake over the union of marks, per-leg FindPath, then the pure solve.
It writes nothing (the OBJ dumps are in TheatreNavGroup/Harness, not here), spawns nothing, touches no clock.
Outputs: `Marks[]` (kind, arrive/depart seconds shot-relative, hold, turn, turn duration), `Legs[]` (gait, cruise, rounded
length, travel solved, authored?, infeasible, outside-band, warnings), `DrivenPoints` (corner-rounded polyline),
`DrivenLegSpeedCmS`, `DrivenLegGaitIndex`, `Warnings` (also carries per-corner info lines "corner N: ... rounded r=" /
"kept sharp (D13)" - the baker filters these out of warnings; so does the preview).
Failure: `FWorldSolveOutput.FailedStage` in {input, agent, gather, recast, detour, route, solve} + `Message`.

## 3. How the baker derives start position, start yaw, turn rate

- START position = `Marks[0].Location` (the snapshot's START mark); frame 0 places the character there.
- START yaw = `Calibrate()`'s MEASURED slot facing (proxy rest vs USD rest, needs the stage actor's skeletal component) -
  NOT the snapshot yaw (cross-checked, warned at >2 deg). Per the solver it is output-only, so **the preview passes 0 and
  reports `start_yaw_deg_assumed: 0`; timing is unaffected**. It matters only for the driver's real turn angle on an
  absolute turn (see gaps).
- Turn rate = `CdoDriver->StandingTurnRateDegS` of `UTheatreStageSettings::SimulationProxyClass`'s CDO (read from the
  CDO - no spawn). The baker also refuses when the CDO driver has `bUseMeasuredGaitProfile` off. The preview does the same.
  (The spike uses the bare C++ CDO's rate instead; the preview uses the baker's source, which is what the bake will use.)
- Shot-relative seconds; t=0 = shot start frame.

## 4. Route mark schema (UE world cm, as `get_route_take` returns it) and the field-by-field mapping

| Route field | Solver | Status |
|---|---|---|
| `location` | `LocationUE` | direct. A `place_ref` mark has `location: null` (derived from the place slot, ADR 67) -> the preview REFUSES unless the caller supplies the resolved `location` too (place resolution is not its job). |
| `height_mode` | - | Character is `ground` only; the solver ground-snaps anyway. No-op. |
| `leg_path` `navmesh` | the navmesh solve | direct |
| `leg_path` `direct` | - | **NOT EXPRESSIBLE**: `SolveOnWorldNavmesh` navmesh-routes every leg and the pure solve needs a pre-stitched path. A direct leg would get the wrong polyline and a silently wrong time. Preview REFUSES (stage `input`). Two-way door. |
| `travel_seconds` | `TravelSeconds` (START forced -1) | direct; null -> -1 |
| `gait` | `GaitName` (START forced "") | direct; null/auto -> "auto" |
| `ease`, `orient`, `hold_seconds` | - | Prop/Camera-only; Route validation refuses them on a Character. The brief listed hold/ease/orient; they cannot exist on a character mark. |
| `end_behavior` `stop` / null | GOAL | direct |
| `end_behavior` `walkOn` (last mark) | - | **NOT EXPRESSIBLE**: solver's last mark is always a full stop. Preview solves it as a stop and reports `ignored: end_behavior_walkOn`; last-mark arrival is then wrong in kind (pass-through vs stop), earlier marks unaffected except via the last leg. |
| `place_ref` / `place_slot` | - | see location |
| `beats[]` | `HoldSeconds`, `TurnDeltaDeg` | see section 5 |
| `events[]` (vault/hurdle/mantle) | - | **NOT EXPRESSIBLE**: a montage replaces part of the leg. Ignored, reported per event, the leg's timing flagged `leg_event_unmodeled`. |

Solver inputs Route does not supply: `StartYawDeg` (derived; see s3), `TurnRateDegS` (project setting), the gait table /
corner CVars (read from the driver + `Theatre.Nav.*`, as in the baker). Nothing else is missing.

## 5. Beats: what is modelled, what is ignored (hold = sum of beat times, ADR 69)

| Beat | Preview |
|---|---|
| `idle` + `duration_seconds` | MODELLED: + duration to hold. (`elastic` with a duration: the authored duration is used; slack from moments / arrival sync is not modelled - noted.) |
| `idle` elastic, no duration | IGNORED (0 s): its length is slack that only moments / sync arrivals produce. Reported; later times `lower_bound`. |
| `idle` `until_shot_end` | IGNORED for timing (runs to the end of the sim range); mark flagged `held_until_shot_end`. Only legal on the GOAL's last beat, so no later time is affected. |
| `turn` + `turn_degrees` | MODELLED: time = max(duration or 0, abs(deg)/rate) added to hold (ADR 69: "total at this beat = max(duration, turn time)"); degrees summed into `TurnDeltaDeg`. |
| `turn` + `face_direction` / `target` | PARTIAL: the angle needs the arrival heading (travel direction) which the solver only has after solving; counted at the authored duration only (0 if none). Reported; `lower_bound`. |
| `lookAround`, `sitOn`, `standUp` | PARTIAL when `duration_seconds` authored (used as the time); IGNORED (0 s) otherwise - their natural length is the provider's clip length, unknown to the preview (providers are unbuilt, ADR 69). Reported; `lower_bound`. |
| `lookAt` | IGNORED: disabled until spike S4. |
| `moment` chip | IGNORED, zero time: the preview is per-character (brief limit 2). The mark's ARRIVAL is unaffected; its DEPARTURE and every later time are flagged `unsynchronised`. |
| unknown kind | IGNORED, reported. |

A Route STOP (>=1 beat) whose beats contribute no time would solve as a PASS (velocity carries through) - a different
velocity profile, not just a different time. To keep the mark a STOP the preview gives it a 0.001 s hold and reports
`hold_is_epsilon: true`. (My call, two-way; the alternative - refusing such takes - makes lookAround-only takes unpreviewable.)
Multiple turn beats on one mark: the solver has ONE turn per mark, so degrees are summed; hold carries the real total
(sum of per-beat times >= the summed-angle turn time), so departure is right and the solver's "turn longer than hold"
warning cannot fire spuriously.

Per-mark caveat codes (`arrive_caveats` / `leave_caveats`, accumulate forward): `lower_bound`, `unsynchronised`,
`leg_event_unmodeled`.

## 6. C++ <-> Python precedent

- Python -> C++: `utils/ue_bridge.py` helper -> `unreal.<UBlueprintFunctionLibrary>` static (`TheatreCameraTakeLibrary::
  AdoptCameraTake`, `GetCurrentShotContext`). `FString&` out-params come back as `(ret, out1, out2...)`. Game thread only.
- C++ -> Python: `TheatreGenAnim::CallPython(cmd, kwargs, OutResult, OutError)` (TheatreGenAnimDispatch.h) over
  `UTheatreStatics::TheatreExecutePythonCmdJson`; handles the repr-wrapping of the return value.
- BA1 uses both: `querylib.preview_route_solve` -> `ue_bridge.preview_route_solve` ->
  `UTheatreRouteSolvePreviewLibrary::PreviewRouteSolve(json) -> json`; the console command
  `Theatre.Route.PreviewSolve <take_path>` calls the saved-take handler via CallPython, so one command exercises the whole chain.

## 7. Verdict on "stop for a ruling"

No gap blocks the plumbing, and every gap degrades to an explicit, per-beat/per-mark report rather than a guess. But two
items ARE rulings the lead should own before BA3/BA4 lean on the numbers (listed in the report): (1) the beat -> hold
mapping above becomes the de-facto Route timing semantic until the real beat schedule is built - it must be the same
function; (2) whether `direct` legs / `walkOn` should be refused (current: direct refused, walkOn solved-as-stop + flagged).
