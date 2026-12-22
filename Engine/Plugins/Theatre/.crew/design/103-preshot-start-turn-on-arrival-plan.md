# 103 - Pre-shot start + turn on arrival (+ honest infeasible-leg refusal)

Status: plan + as built 2026-11-03 (unbuilt by the lead at the time of writing). Lead UAT 2026-11-03: a 1.375 s shot, B walks
around A and must settle facing A. Natural walk = 1.353 s to the GOAL + a 139.6 deg standing turn (1.164 s) = 2.52 s. The TURN
is the main cost. Lead approved (1) pre-shot start, (2) turn while arriving, (3) an honest refusal for an impossible set time.

## 1. Pre-shot start

- **Storage** (MAIN-AGENT default): START mark attribute `theatre:route:startSeconds` (Double, shot seconds, < 0, >= -2.0;
  0 is never authored = today). Character takes only. View key `start_seconds`. Writer: `animlib.set_route_mark(start_seconds=)`,
  `clear=["start_seconds"]`. Unauthored = byte-identical take, input hash, payload, solve and bake.
- **Meaning**: START is LEFT at that shot time, standing start, natural ramps - so the character is in stride at frame 1001.
  Snapped to the bake's sim step (1/72 s at 24 fps) in preview and bake alike (`TheatreRouteInStride::SnapStartSeconds`).
- **Solver**: unchanged maths; the whole solved schedule is shifted (`TheatreGenAnimSolver::ShiftSolveTimes`, applied by the
  Route planner `SolveRouteTake` and the bake's determinism re-run). Every mark / piece time is then SHOT-relative as before.
- **Bake**: the move is issued at record step `round(start/dt)` inside the STORED pre-roll (5 s); the pre-roll frames record
  the walk-in (the "symmetric" pre-shot keys). The session order is unchanged: `SimPreRollStep` runs the same `SimStep` body from
  the departure step on. START measures arrive = leave = the departure step.
- **Validity / refusals** (validity-not-edit-blocks: Python reads INVALID; preview + bake refuse with the code):
  `PRESHOT_START_BEATS` (START has beats), `PRESHOT_WITH_SYNC` (an Arrive-with mark), `PRESHOT_WITH_PAIR` (a paired beat),
  `PRESHOT_PAST_MARK` (preview/bake: mark 1 or a traversal take-off would come before frame 1001 - the pre-roll has no root
  owner for clips and no measurement for marks before 0). MAIN-AGENT default: these combinations are refused, not solved.

## 2. Turn on arrival

- **Storage**: beat attribute `theatre:route:beat:onArrival` (Bool, authored only as true) on a `turn` beat (turnDegrees,
  faceDirection or target). Valid only as the FIRST beat of a mark after START (`TURN_ON_ARRIVAL_PLACE`, validity).
- **Model** (pure, `TheatreRouteTiming` + `TheatreRouteInStride`): T = |turn| / standing rate (unchanged 120 deg/s). The overlap
  `lead = min(T, the leg's solved travel)` is turned WHILE ARRIVING; the beat keeps `max(authored, T) - lead`; the solver is fed
  the remaining angle, so the departure / hold math is unchanged. The lead is known in pass 2 (needs the leg time - pass 1 plays
  it as a standing turn and says so).
- **Bake**: from `arrival - lead` the driver faces `travel heading + offset`, offset = turn x (t - start) / T, clamped at the lead
  share (`UTheatreNavDriverComponent::SetFacingOffsetFromTravelDeg`); at the arrival the offset is cleared and the rest is the
  existing standing turn from the LIVE yaw onto the same absolute facing (it absorbs any drift). Driven by the plan's clock, not
  by distance: deterministic, and a late arrival just leaves more for the standing turn.
- **Strafe (investigated)**: GASP's strafe is the ABP's `E_RotationMode` (OrientToMovement / Strafe / Aim; the AimOffset is gated
  on Strafe/Aim) fed from Blueprint (`BP_TheatreCharacter` -> `S_CharacterPropertiesForAnimation.RotationMode`) - not reachable from
  C++ and its source is UNVERIFIED. Theatre's driver already OWNS facing (`UpdateOrientation`), so the ROOT path and yaw are exact
  regardless; the trajectory predictor now carries the offset so motion matching sees facing != travel in the trajectory. Whether
  the OrientToMovement database has good side-step poses for it is the lead's visual check. Hook if not: `IsArrivalTurning()`
  (BlueprintPure) to switch RotationMode to Strafe while it is true - a BP edit, not done here.

## 3. Infeasible authored time (preview only)

An EXPLICIT gait (walk / run / sprint) whose solved cruise is above `1.5 x` its band top (walk: RunFrom, run: SprintFrom, sprint:
1.4 x its nominal) is refused in the preview: `refusals[]` + leg `infeasible_reason`: "leg 2 (m001 -> m002) needs ~2.8 m/s; a walk
tops out at ~1.9 m/s - add a pre-shot start, turn on arrival, or change the gait". MAIN-AGENT default: preview only - the bake is
NOT changed (a take baked today must bake identically). Auto legs keep staging.

## 4. Out of date

New CODE key `stride=<GRouteStrideCodeVersion>` only on takes that bake a pre-shot start or an on-arrival turn (like sync / pair /
getup). GRouteCodeVersion untouched; every other take keeps its exact fingerprint.

## 5. Not done / risks

- Feet during the overlap (motion-matching pose choice) - visual, lead.
- A pre-shot START with sync / pairs / a pre-shot traversal is refused, not solved.
- Tray: the START card gets a "Leaves" pill (at 0 / 0.25 / 0.5 / 0.75 / 1.0 s before), a turn beat card an "on arrival" toggle.
