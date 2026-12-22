# 102 — Follow camera (P4): a camera that keeps an offset in a vehicle's frame

Status: BUILT 2026-11-03 (Python + 2 C++ lines, NOT compiled, nothing committed). The lead's ruling: "Camera following a prop: IN
scope" ("please build that in"; memory `project_gen63_sc01_desert_plan.md:20`). Everything below marked **MAIN-AGENT default** is
my call, not a lead ruling.

## 1. What it is

A camera Route take whose every frame is placed by a vehicle's RECORDING: position = the vehicle's pivot + an offset
`{forward, right, up}` cm in the vehicle's UE frame, optional positional lag, and it looks at the vehicle (or a point offset on it).
Recording it writes the EXISTING camera take type: `author_camera_move_take` -> `register_camera_take`
(`UTheatreCameraTakeLibrary::AdoptCameraTake`), the Niepce path, through the unchanged `record_route_kinematic_take` camera branch.
A take, never the edit target. cam_<scope> is never written (create_route_take and build_follow_camera both refuse it).

## 2. Decisions (MAIN-AGENT default unless quoted)

| # | Decision | Why |
|---|---|---|
| F1 | Stored as a **camera Route take**, evaluated by the kinematic evaluator (`_route_kinematic.plan` branches to `animlib/_route_camfollow.py`) | rides the existing Play / Record / batch / out-of-date machinery; no second baker, no new take type |
| F2 | The vehicle is stored ONCE, as the START mark's aim target (`aimMode target`, `aimTarget` = vehicle prim) | the existing `cameraAim` dependency then gives, for free: the edge (`depends_on` -> doc 99 H5 pulls the camera in behind the vehicle), the active-bake token (vehicle RE-RECORDED -> camera STALE; vehicle only edited -> FRESH, doc 66 rule), and ordering. No `_route_shot` / `_route_islands` change |
| F3 | Follow parameters on the TAKE spec: `theatre:route:camFollow:offsetCm` (Double3, its presence makes a follow take), `aimOffsetCm` (Double3), `lagSeconds` (Double), `frame` (Token `yaw` / `full`). Defaults never authored. Additive, no schema bump | hashed by the input hash's generic spec walk: editing the follow stales the camera; a take without them hashes byte-identically. Namespace `camFollow` is distinct from the convoy's `theatre:route:follow:*` |
| F4 | A follow take has ONLY its START mark (more marks = won't-bake sentence, like HOLD_WITH_MARKS) | the vehicle places the camera all shot; marks would be a second, ignored source |
| F5 | Vehicle frame = Maya rig convention (fwd +Y, right -X, up +Z), read from the recording's world matrix with scale stripped. Default `yaw`: heading only, so terrain pitch / roll never shakes the camera; `full` rides pitch / roll. The camera never rolls (author_camera_move_take biases up to +Z; doc 93 D3) | brief; Follow Ground (doc 100) tilts the vehicle every bump |
| F6 | Lag = critically damped spring, w = 2 / lagSeconds, integrated in CLOSED FORM per frame (goal linear between frames): at steady speed v the camera trails by exactly v * lagSeconds; it starts ON the first goal moving with it; no overshoot (tested) | "lag seconds" means what it says; deterministic, step-size-free |
| F7 | Vehicle must be a Route PROP take with an active recording; a character / static prim / unrecorded prop is refused with a sentence | brief ("a choreoGRAPH prop take, read from its RECORDING"); read through `_Targets._recorded_stage` (session layer excluded, so a Play preview of the vehicle is not followed — the same known gap as every camera aimed at a prop, doc 99 s7) |
| F8 | Lens = the camera's static lens (doc 93 D6). `build_follow_camera` authors it on a NEW camera (focal default 35 mm, focus = distance to the aim point) | no animated lens in choreoGRAPH v1 |
| F9 | Fingerprint `;camfollow=route-camfollow/1 2026-11-03` on follow takes only; C++ `CodeKeys += camfollow` | a bump reads exactly the follow cameras BAKE CODE CHANGED; every other take's fingerprint is unchanged |
| F10 | `build_follow_camera` (write-stage, agent-facing): add_camera (new camera) -> create_route_take (REUSES this camera's follow take in the shot) -> `set_route_camera_follow` -> Record (default `record=True`; `record=False` stores only). An unrecorded vehicle returns `recorded: False` + the reason, not an error | Niepce parity: the agent gets a registered take in one call |

**Open for the lead (flagged, not blocking):** F10 records from an agent-callable tool, while `record_route_kinematic_take` itself is
`THEATRE_AGENT_REFUSED` ("agents never bake", doc 80 R3). My reading: a kinematic camera record is not a simulation bake and is what
Niepce's `build_camera_move` already does; the choreoGRAPH agent cannot reach it anyway (it gets only `read` + `proposal` tools). If
the lead rules otherwise, flip the default to `record=False` (one line); nothing else changes.

## 3. Files

- New: `animlib/_route_camfollow.py` (schema read / check / write, frame axes, lag, vehicle reader, evaluation),
  `animlib/set_route_camera_follow.py` (atomic), `animlib/build_follow_camera.py` (one call), `tests/test_route_camfollow.py` (22).
- Edited (small, local): `animlib/_route_kinematic.py` (`fingerprint(..., follow)`, `take_fingerprint`, `structural_problem(...,
  follow)`, one `plan` branch + `"follow"` report key), `animlib/record_route_kinematic_take.py` (fingerprint gets the follow),
  `querylib/get_route_take.py` (fingerprint / reason get the follow; new `follow` view key on prop / camera takes),
  `Source/Theatre/Private/Blocking/TheatreShotSimCommon.cpp` (`camfollow` code key),
  `Tests/TheatreRouteKinematicTest.cpp` (`camfollow` in `FingerprintCodeKeys`). `theatre_tools.json` regenerated.

## 4. Proof

- Byte-identity: a golden collector (character + beats, free prop, faceTravel prop, camera aimed at the recorded prop: every
  input / island hash and state before and after recording, plan sample digests, recorded take FILES, bake fingerprints, query
  views, the re-record stale) run against a snapshot of the pre-change package and against the live one, same fixed temp root:
  identical. `tests/test_build_camera_move.py` green.
- Unattended: `.crew/scripts/unattended/plans/plan_p4.json` (cor sc_05 sh001 desert): a ground-mode 4 m box drives 200 m, a follow
  camera 800 cm behind / 250 cm up (lag 0) made by `build_follow_camera(record=False)`; the bar's Record; verifies both FRESH,
  vehicle Written before the camera, the camera take registered and the only one sublayered, RENDERED camera = vehicle yaw-frame
  offset within 1 cm at 3 frames, aim at the vehicle pivot within 0.5 deg.

## 5. Known limits

- Play: the camera follows the vehicle's RECORDING, not its in-memory Play result (same as every camera aimed at a prop).
- No tray UI for the follow (the tray is another agent's; `get_route_take` exposes `follow` for it). The START card of a follow
  camera still shows its stored position, which the follow ignores.
- Follow problems that need the stage (vehicle missing / not a prop / unrecorded) surface at Play / Record as the skip sentence,
  not as a tray validity code.

## As built (clearance) — 2026-11-04

Lead 2026-11-04: *"follow camera feels nice, that said, it went under the ground in quite a few places, so we need to be careful
about that when we sim cameras. any ideas?"* MAIN-AGENT call (two-way door): **terrain clearance on every camera kinematic take,
ON by default, opt-out per take.**

- **What.** Every CAMERA Route take (a follow camera AND a camera moving through marks) is kept at least `clearanceCm` (default
  **50**) above the env ground under it, every frame. Ground = the TOP surface on the vertical line through the camera, from the
  Follow Ground sampler (`_route_ground.GroundSampler`, env meshes only, same ground set). No ground there = no change.
- **Filter (`_route_clearance.smooth_lift`).** required(f) = max(0, ground + clearance − z); lift = running MAX over ±2k frames,
  then two box means of 2k+1 frames (triangular kernel, support ±2k), k = round(0.5 s × fps / 2) (6 at 24 fps). Every value the
  kernel averages lies within 2k frames of f, so **lift ≥ required by construction** (a final `max` only absorbs rounding). The camera
  starts rising up to ~1 s before the first frame that needs it and settles ~1 s after. Smoothness: piecewise quadratic,
  |Δ²lift| ≤ 2·maxLift / N² per frame² (N = 13 at 24 fps): an 84 cm lift is < 0.6 g, never a pop. XY never moves, so the ground
  under the camera is unchanged by the lift (one pass, no iteration).
- **Aim.** The lift runs after the follow's lag (or the marks' schedule) and BEFORE the aim: target / point / vehicle aims are
  derived from the lifted position; an authored rotation (`aimMode direction`) keeps its rotation. The vertical-cone refusal runs
  after the lift.
- **Stored.** `theatre:route:camera:clearanceCm` (double) on the TAKE spec; unauthored = 50 (never authored: writing 50 clears it);
  0 = off; 0..5000. Atomic `animlib.set_route_camera_clearance` (write-stage, in `_MANUAL_CMDS`). `rt.take_view` reports
  `clearance_cm` (effective) on camera takes; `get_route_take` adds `clearance` = {clearance_cm, authored}.
- **Reported.** plan / `preview_route_kinematic` carry `clearance` = {clearance_cm, lifted_frames [[first,last]], max_lift_cm,
  max_lift_frame, below_frames, skipped (why the ground was not read), summary}; the tray shows `summary` as an amber line
  ("Kept 50 cm above the ground over 1040-1092 (max lift 84 cm)") and `skipped` as "Ground clearance not checked: …". A camera
  between two surfaces (under a bridge) is a take warning: it is lifted ABOVE the top one.
- **Fingerprint.** `;clear=route-clear/1 2026-11-04` on every camera take with clearance on — **i.e. every existing camera take
  reads BAKE CODE CHANGED once** (intended). `clear` is a C++ CODE key (`TheatreShotSimCommon.cpp`), in `FingerprintCodeKeys`.
  A take set to 0 fingerprints exactly as before.
- **Input hash.** While on, the camera's env block carries `clearance` (the EFFECTIVE cm) + `ground` (the env ground set, as a
  ground prop's, doc 100 G4): a terrain edit stales camera takes. Every existing camera take therefore also reads STALE once
  (INPUT_CHANGED) — it is dirty either way. Golden harnesses compare camera blobs with that block stripped (`pre_clearance` in
  tests/test_route_hold.py), proving nothing else moved.
- **Tray / console.** Camera row: "Ground clearance: 50 cm" / "off" pill (toggle, one Ctrl+Z) + a "cm above ground" field;
  `Theatre.Blocking.CamClearance <camera> <cm|off>`.
- **Not done.** One probe under the lens, not a volume (on a 45° face the perpendicular clearance is ~0.7× the vertical); a camera
  under an overhang is lifted above it (warned); a shot whose ground cannot be read is not lifted (reported, still records). A
  deliberately low camera (worm's-eye) must be set to 0 or a smaller value — the default WILL lift it.
- **Follow camera on a banked bike** (doc 100 "As built (banking)"): with `follow_pitch_roll=True` (frame 'full') the offset rolls
  with the bike's lean; the default heading-only frame is unaffected (a roll about the forward axis does not change the heading).
- Tests: `tests/test_route_clearance.py` (13).
