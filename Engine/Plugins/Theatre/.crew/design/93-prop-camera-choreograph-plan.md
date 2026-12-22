# 93 — Prop and camera animation in choreoGRAPH (BUILT 2026-10-23 - K1-K9, lead build passed; header below is the original plan's)

Status: PLAN, 2026-10-23. Nothing was built, compiled or run. No source file was edited. Every claim about existing code has
a `file:line`. `theatre_py` paths are relative to `C:\dev\python\theatre_py\python\`. Plugin paths are relative to the plugin
root. **Rulings** are only the lead's, quoted from where they are recorded. Everything else here is a proposal and is labelled
as one. Section 9 lists the decisions.

## 0. Rulings this plan builds on (not re-opened)

| Ruling | Where it is recorded |
|---|---|
| choreoGRAPH is the EDITOR for props and cameras. The bake writes the EXISTING take types: a registered camera take for cameras (the Niepce path, `UTheatreCameraTakeLibrary`), a prop animation take through `save_animation` for props. Never a second animation source on the same prim. A camera's aim is set per mark by EITHER a look-at target (character / prim / point) OR an authored rotation. | lead 2026-10-23, `CLAUDE.md:210-214` |
| The scene camera `cam_<scope>` is never edited. | `CLAUDE.md` + enforced at `_route_take.py:1010-1011`, `TheatreCameraTakeLibrary.cpp:114-119`, `TheatreBlockingMode.cpp:508` |
| ADR 70 is RATIFIED. It already defines the camera channels: `aimMode` (`point`/`target`), `aimPoint`, `aimTarget` (+ `aimJoint`, default `head`), `rollDegrees`/`rollEase`, `focalMm`/`focalEase`, `focus*`. It also fixes the artifact for each body: a prop gets a `save_animation` take with prefix `route`, a camera gets `author_camera_move_take` + `AdoptCameraTake`. | `.crew/design/70-ADR-…md:3, 80-103` |
| RULED 64-R1: a camera is solved after the sim, against baked trajectories, and never joins an island. | `70-ADR:27, 85`; enforced as `CAMERA_COUPLED` at `_route_shot.py:494-500` |
| R3 "no bakes" and R4 "characters only" for the agent (lead 2026-10-12). | `80-brief-blocking-agent.md:13-14` |
| RULED 65-R11: the lead implements the `build_camera_move` roll / up-vector changes (doc 72) himself. | `72-spec…md:3` |
| Dirty = never recorded, missing, STALE, or out of date, including a bake-code change ("Treat it as dirty"). | `CLAUDE.md:196-197` |

## 1. What exists (verified)

- **Format.** `BODIES = ("character","prop","camera")` (`_route_take.py:93`). Props and cameras already have their mark fields:
  `heightMode` (default `free` for them, `set_route_mark.py:31`), `legPath` (`direct` only, `_route_take.py:680-681`),
  `travelSeconds` (`:682-683`; "cleared = natural pace", `set_route_mark.py:33`), `ease` (`EASES`, `:97`, `:690-694`), `orient`
  (props only, `ORIENTS`, `:695-699`), `holdSeconds` (`:700-705`), and `endBehavior` (characters and props only, `:720-728`).
  Beats and leg events are refused on props and cameras (`:708-714`). The body is derived from the prim and never chosen
  (`derive_body`, `:987-1036`). `mark_kind` treats a prop or camera mark as a STOP when its hold is > 0 (`:772-779`).
- **Camera channels are half-wired.** `theatre:route:cam:aimTarget` / `focusTarget` are already read for dependency edges
  (`_route_shot.py:55-56, 272-279`) and rewritten when a prim is renamed (`_route_rename_rewrite.py:37-38, 91`). Nothing writes
  them, and `validate_marks` / `MARK_FIELDS` do not know them (`_route_take.py:145-150`).
- **State and activation per body already exist in Python.** A prop or camera artifact counts as active when it is one of the
  stage's used layers (`_route_shot.py:407-428`). The input hash takes the parent's frame for a non-character
  (`_route_shot.py:229-234`). States come from the shared `_derive_states` (`:563-618`). `get_route_trajectory` already reads a
  prop's or camera's trajectory from its active xform take (`get_route_trajectory.py:93-99`).
- **Refusals that gate this feature (each is one place):** the baker at `TheatreGenAnimBaker.cpp:2279-2283`; Play / Record
  classification at `TheatreRouteButtons.cpp:33-37`; Route activation at `TheatreRouteTake.cpp:781-786`; the tray at
  `STheatreBlockingActorTab.cpp:863, 873-880` (decides "character" from the path containing `/chr/`); the path preview at
  `TheatreRouteEdit.cpp:1745-1749`; viewport handles at `TheatreRouteEdit.cpp:2299`; agent proposals (R4) at
  `_blocking_proposal.py:401-403, 426-428`; the solve preview at `_route_solve_preview.py:161-162`.
- **The Niepce path.** `build_camera_move` = `add_camera` → `author_camera_move_take` → `register_camera_take`, and it
  deactivates the take if registration fails (`build_camera_move.py:114-125`). It refuses an existing camera (`:102-103`).
  Samples are `{frame, position, aim, focal_mm, focus_distance_cm}`: aim points only, no roll, at most 2401 of them, all inside
  the shot (`_camera_move_samples.py:27, 51-89, 102-121`). Orientation comes from `ue_cam_quat_from_lookat` with up biased to +Z
  (`:124-126`). `AdoptCameraTake` requires frames inside the shot and not the scene camera. It goes through `AddTakeForPrim`,
  which deactivates the prim's previously active take, and it names the section `"Niepce"` hard-coded
  (`TheatreCameraTakeLibrary.cpp:105-112, 146-148`; `TheatreShots.cpp:246-282`).
- **`save_animation`** works out the rotation convention and the xform shape from the composed prim (`save_animation.py:225,
  249-250`). It writes `takes/<prim leaf>/<prefix>/<prefix>_vNNN/…` (`:253-259`) and prepends the offset op as a valueless
  declaration (`:297-313`). It CLEARS the prim's per-shot offset in `edits`, in memory (`:342-346`). It sublayers the take at
  index 0 of `lay` and re-flattens the clip (`:347-350`). It does NOT deactivate the prim's earlier takes. A focal track is
  written only when it varies; focusDistance is always written (`:322-337`).
- **Bake records.** `record_island_bake` needs a single-member island id, an existing artifact, `substeps >= 1`, a non-empty
  fingerprint, and a range that covers the shot (`_route_bake_records.py:683-706, 719-724`). Out-of-date is ONE C++ rule,
  `CompareSolverFingerprints`. Its code keys are `code` / `route` / `engine` (`TheatreShotSimCommon.cpp:339-365`). The projection
  compares against the CHARACTER Route fingerprint (`TheatreRouteTake.cpp:575-599`).
- **Existing kinematic geometry.** `FTheatreWaypointCurve` builds a centripetal Catmull-Rom spline through PASS points. It uses
  arc-length tables so authored times are hit exactly, and parallel transport for facing (`TheatreWaypointCurve.h:8-20, 50-59`).
  Doc 66 §7.2 proposed exactly this for the Route prop driver (`66-architecture…md:336-341`; Architect proposal, not ruled).
- **Viewport style** is defined once in `TheatreMarkStyle.h:7-60` (flat ground rings, violet palette), shared by GenAnim and
  choreoGRAPH.

## 2. Camera aim schema (Q1). ONE-WAY DOOR: amends ratified ADR 70

**Steelman of "store a rotation".** The lead said "authored rotation". The obvious storage is a quaternion or yaw/pitch/roll.
**Why not:** a quaternion is a raw quat on the agent surface (house rule: no raw quats to agents). Yaw/pitch in the file are
basis-dependent Euler angles on a Y-up stage. Neither blends with a look-at mark without converting to a direction first.
**Proposal: an authored rotation = an authored forward direction + ADR 70's existing `rollDegrees`.** That is a full 3-DOF
rotation. It converts with the existing `ue_dir_to_usd` / `usd_dir_to_ue`. It goes through the one orientation routine ADR 70
names (`_camera_move_samples`, `70-ADR:94-96`).

Additive attributes on camera-body marks, all under ADR 70's `theatre:route:cam:` namespace:

| Attribute | Type | Rule (proposal) |
|---|---|---|
| `aimMode` | token | `point` \| `target` \| **`direction` (NEW)**. Point and target are "look at". Direction is "authored rotation". |
| `aimPoint` | double3 | (ADR 70) USD world, stage units. Authored iff `aimMode = point`. |
| `aimTarget` | string | (ADR 70) prim path or `place:<id>`. Authored iff `target`. Refused if it is the camera itself, or an ancestor or descendant of it. |
| `aimJoint` | token | (ADR 70) character targets only. Unauthored = `head`. |
| **`aimDirection`** | **Vector3d** | **NEW.** Unit forward in the USD world basis, normalised on write. The same type and basis as `beat:faceDirection` (`_route_take.py:128`). Authored iff `direction`. Agent and tray see it as a UE `[x,y,z]` plus derived yaw / pitch for display. |
| `rollDegrees` | double | (ADR 70) unchanged. **Not offered in v1** (see D3). |

Rules (proposals):
- **Structural (refuses the edit):** the payload field must match `aimMode` (exactly one of point / target / direction); a
  field on a non-camera body; a zero or non-finite direction. These go in `validate_marks`. `MARK_FIELDS` and `_TYPES` gain
  `aim_mode, aim_point, aim_target, aim_joint, aim_direction` (`_route_take.py:101-150`).
- **Validity (the take reads INVALID, the edit still goes through, per the lead's rule at `CLAUDE.md:227-228`):** the START
  mark has no `aimMode` (ADR 70: "first mark must key aim", `70-ADR:92`).
- **Hold.** An unauthored aim at a later mark keeps the previous keyed aim (ADR 70 `:92`). A held `target` keeps TRACKING the
  target. It is not frozen.
- **START mark.** From frame 0 through START's `holdSeconds`, the camera is at START with START's aim, evaluated live each
  frame.
- **Blending (proposal, a two-way evaluation choice behind the fingerprint).** Each frame of leg i-1→i evaluates both marks'
  aims as directions from the camera's position at that frame. Mark i-1 gives `d0(t)` (the live target, the point, or the
  stored direction) and mark i gives `d1(t)`. The result is `slerp(d0, d1, u)`, where `u` is the leg's position ease. ADR 70
  gives aim no ease of its own, unlike roll / focal / focus. Blending in direction space makes target↔point↔direction transitions
  all one rule. The cost: a pan of more than 180° inside one leg takes the short way. Add a mark for a deliberate long pan, and
  have the card show the swing angle.
- **A target that moves.** Do NOT sample "its composed transform". Two kill shots:
  1. A Route character's motion is root motion inside its SkelAnimation cache. The prim's composed xform is the static slot
     (`get_route_trajectory.py:12-14, 71-92`), so the camera would aim at where the character started.
  2. The editor's scene root composes the static master without clips (`CLAUDE.md`, Sequence Layer Layout), so composed
     reads in Python miss shot animation.

  **Proposal:** read each target from its recorded artifact, as `get_route_trajectory` does. A character gives the world
  position of the `aimJoint` from the cache, through the Skeleton. A prop's Route take gives its artifact's world translation.
  `place:` gives the anchor. A static prim (no take of any kind) gives its world translation at shot start. A target animated
  by a take choreoGRAPH does not own is **refused** in v1 with a plain reason (D7).
- **Lens / focal: out of v1 editing** (recommendation). ADR 70's `focalMm` / `focus*` stay ratified and unbuilt. The bake still
  has to pass `focal_mm` and `focus_distance_cm` (`_camera_move_samples.py:85-87`), so it reads the camera's static values at
  `Usd.TimeCode.Default()`. Take samples are not consulted at Default time, so a re-bake cannot feed back on itself. Those two
  values go into the camera's input hash (§4), so changing the lens reads STALE, never a silent FRESH.

## 3. Timing (Q2): a small kinematic timer, not the character solver

Recommendation: **a new pure Python timer.** Reasons, each verifiable:
- `TheatreGenAnimSolver` is a gait model. A blank travel means gait cruise. An authored travel solves a trapezoid over measured
  accelerations. PASS marks are rounded by a speed-dependent radius (`TheatreGenAnimSolver.h:19-34`). None of that applies to a
  prop or camera leg, and the solver has no ease curves at all.
- `TheatreRouteTiming` is the CHARACTER beat schedule (`TheatreRouteTiming.h:5-47`). Props and cameras have no beats.
- ADR 70 puts camera orientation math in one place, theatre_py (`70-ADR:94-96`). The character solver and baker are being edited
  concurrently by another agent. Staying out of them is a requirement, not a preference.

The schedule (exact, closed form). START arrives at 0 s and departs at `hold0`. Mark i arrives at
`depart(i-1) + travel(i)` and departs at `arrive(i) + hold(i)`. After the last mark the take holds there until shot end. All
times are seconds from the shot's first frame, the Route time base (`_route_bake_records.py:46-48`). A leg with no
`travelSeconds` is **not bakeable** for a prop or camera ("set a travel time"). No speed is invented (D5).

Eases (proposal, pinned so nothing is "close enough"), applied to the leg's arc-length fraction `s`:
`none` = s; `easeIn` = s²; `easeOut` = 1-(1-s)²; `easeInOut` = 2s² for s < .5, else 1-2(1-s)². That is UE's
`InterpEaseInOut` with exponent 2. A change bumps the kinematic code version (§4), so every such take reads out of date.

Geometry (D4, recommendation): **doc 66 §7.2.** Centripetal Catmull-Rom through PASS marks, split at STOP marks (a hold > 0).
A leg with no PASS mark is a straight segment. Ported to Python and golden-tested against `FTheatreWaypointCurve`'s output. The
argument: a straight polyline kinks direction AND velocity at every PASS mark, and on a camera that is a visible jolt. "Direct"
still means "through the air, not on the navmesh". The alternative is straight segments: simpler, but every PASS mark becomes a
corner.

## 4. The kinematic bake (Q3)

**Range.** Every whole frame of `[shot start, shot end]` at the stage's timeCodesPerSecond. **No pre/post roll** (proposal):
- A camera take must sit inside the shot (`_camera_move_samples.py:116-121`, `TheatreCameraTakeLibrary.cpp:107-112`).
- A kinematic prop needs no warm-up.
- `record_island_bake` accepts a range equal to the shot (`_route_bake_records.py:704-706`).

The sample cap of 2401 (`_camera_move_samples.py:27`) refuses a camera shot longer than 100 s at 24 fps. The bake reports that
as not bakeable rather than thinning the samples.

**Per frame.**
- Position = the curve at the eased fraction.
- Prop rotation: `fixed` = the rest rotation. `faceTravel` = yaw-only to the tangent, with forward = the rig's +Y
  (`_gen_anim.py:706-720`, D10), keeping rest pitch and roll. At a STOP whose next leg turns, the yaw turns during the hold.
- Camera rotation = the blended aim direction (§2), through `ue_quats` (`_camera_move_samples.py:124-126`). A faceTravel turn
  at a mark with hold 0 is a one-frame snap. It is recorded as a take warning naming the mark, never smoothed by a hidden
  constant.

**Writers. Existing paths only:**
- **Camera:** `author_camera_move_take(prefix="route")` (ADR 70 `:94`) → `register_camera_take` → `AdoptCameraTake`, the exact
  Niepce order, with Niepce's roll-back on a registration failure (`build_camera_move.py:121-125`). One change:
  `AdoptCameraTake` gets an optional section name. The default stays `"Niepce"`, so the Niepce path does not change by a byte.
  The new take names its section `"choreoGRAPH"`. `AddTakeForPrim` deactivates the camera's previously active take (the lead's
  one-active model).
- **Prop:** `save_animation(prefix="route")`. That brings the offset-op contract: `plan_take_xform`, the valueless declaration,
  and the manifest markers (`save_animation.py:249-313`).
- **Then:** `record_island_bake` with a single-member island, `substeps=1`, `sim_start/end` = the shot, exact per-mark
  `arrive`/`leave`, outcome `complete`, or `cutOff` when the schedule runs past the shot end (its existing meaning,
  `_route_bake_records.py:50-55`).

**What happens to earlier takes (D8, recommendation):**
- Camera: after the new take is adopted, REMOVE this take's previous route camera take from the shot's list (`RemoveTake`,
  `TheatreShots.cpp:284-312`). The file stays on disk in `bake:authoredArtifacts`. Without this, every Record adds a take row,
  forever. Controller / VCam / Niepce takes stay in the list, deactivated.
- Prop: `deactivate_take` each earlier route version listed in this take's trail (`deactivate_take.py:11-50`). Use the trail,
  never a scan of `takes/<leaf>/route/`, because two props with the same leaf name share that folder (`save_animation.py:254-255`).
- If ANY other lay sublayer animates the prop (a Waypoint take, a controller take), Record is **refused** and names that take.
  Silently deactivating someone's take is the "second source" problem in a different coat.

**Offset op.** `save_animation` clears the director's per-shot nudge on every recording (`save_animation.py:342-346`, the lead's
2026-10-08 rule). Recommendation: keep it, and have Record's result name each prim whose nudge it cleared (D12).

**Where the code lives (D1, recommendation):**
- NEW `animlib/_route_kinematic.py` (non-dispatchable, pure): schedule, ease, curve, orient, aim, samples, and the constant
  `KINEMATIC_CODE_VERSION`.
- NEW `animlib/_route_trajectory.py`: the artifact readers, extracted from `get_route_trajectory`. The handler keeps an
  identical output.
- NEW `querylib/preview_route_kinematic.py` (`read`): samples, schedule, polyline, warnings.
- NEW `animlib/record_route_kinematic_take.py` (`write-stage`, `THEATRE_AGENT_REFUSED`: agents never bake, R3).
- NEW C++ `Source/Theatre/Private/Blocking/TheatreRouteKinematic.{h,cpp}`: the console command
  `Theatre.Route.Kinematic.Record <take_path>`, the guards, and the Play preview.

**Push back on "entered from the baker's refusal":** the refusal sits INSIDE `StartRouteBake`. It runs after the kept
character preview has been discarded and after nav-driver CVar checks that mean nothing to a prop
(`TheatreGenAnimBaker.cpp:2202-2214, 2279`), and that file is the concurrent agent's territory. Dispatch by body at the CALLERS
instead: `TheatreRouteButtons::Classify` and the bake controller, plus the new console command. Leave the refusal untouched as
the backstop. If the lead still wants the single entry, the minimal form is a 3-line hand-off at `:2279-2283`, merged by that
agent.

**Guards.** The kinematic Record is synchronous (one game-thread call), so it does not take the baker's lock. It is REFUSED
while that baker runs (read-only `GetActiveTakePath()`, already used at `TheatreRouteTake.cpp:761-762`), while the timeline
plays, and anywhere under sq01. "Never add a second baker" (`CLAUDE.md:218-220`) holds: there is no second sim session.

**Determinism.** Pure float math. No clock, no world, no ABP. The same inputs give byte-identical samples. Tested by running
the evaluation twice and comparing the digests.

**Dirty / out of date (the existing machinery, three holes plugged):**
- STALE comes from the input hash (marks + `cam:` fields are already hashed through `spec_tree`, `_route_shot.py:447-452`).
- Target re-recorded → STALE, through the dependency tokens (`_route_shot.py:334-352`).
- Shot length changed → STALE (`:597-603`).
- **Hole 1:** a prop's rest rotation and scale (they feed `fixed` and `plan_take_xform`'s K) are not hashed.
- **Hole 2:** the camera's static lens is not hashed.
- **Hole 3:** a static non-Route aim target makes no token (`_route_shot.py:338-340` skips it), so moving it reads FRESH.

  **Fix:** add the rest local xform at Default time (offset excluded), the lens, and the static target's world xform at shot
  start, to the NON-character branch of `_env` and the tokens only. Test that every character input hash stays byte-identical.
- **Out of date:** the kinematic fingerprint is `code=route-kinematic/1 <date>`. It reuses the existing `code` key, so
  `CompareSolverFingerprints` reports "BAKE CODE CHANGED" with no change to `TheatreShotSimCommon`. `get_route_take` returns
  the current kinematic fingerprint for prop / camera takes. The projection compares against that instead of the character
  fingerprint (a body branch at `TheatreRouteTake.cpp:575-599`). SOLVER_DRIFT is already dirty (`TheatreRouteButtons.cpp:18-22`).
- A camera take the director switches off (eye icon on another take) is not dirty. It reads inactive (`_route_shot.py:428`).

## 5. Tray, viewport, Play / Record (Q4)

**Tab (proposal).**
- Decide "character / prop / camera" from the take's or prim's derived body, not from a `/chr/` path
  (`STheatreBlockingActorTab.cpp:863`).
- Prop and camera tabs show the same row of mark cards with kinds START / PASS / STOP / GOAL (`mark_kind`). The arrive / leave
  times are exact, not "predicted".
- Pills between cards: **travel** (red "set a time" when missing) and **ease**. On each card: **hold** and **height**
  (free / ground). Props also get **orient** on non-START cards and **end** (stop / walk on) on the last card. Cameras get an
  **Aim** pill: "Look at ‹name›", "Look at point", or "Rotation". The target picker reuses the obstacle picker's click flow
  (`STheatreBlockingActorTab.cpp:2360-2361`). "Rotation" captures the camera's current forward.
- No beats, no traversal pills, no gait.
- New-take creation for a prop or camera uses the existing `create_route_take`, which already derives the body
  (`create_route_take.py:65`).

**Viewport (proposal).**
- Same palette and constants (`TheatreMarkStyle.h`).
- New header routines (additive; existing routines are not changed): for a `free`-height mark, the ring at its height plus a
  thin drop line to the ground; for a camera mark, a small frustum pointing along its aim at its arrive time.
- The path line is the Python preview polyline: solid when FRESH, templated when dirty.
- Handles: lift `TheatreRouteEdit.cpp:2299` for these bodies. A drag moves the mark in its own horizontal plane. Height is a
  number on the card.

**Play / Record (proposal; doc 92's batch).**
- `Classify` (`TheatreRouteButtons.cpp:33-37`) returns new kinematic actions instead of Skip.
- Order: characters first, then props, then cameras (the shot model's topological order, `_route_shot.py:548`). A camera aimed
  at a character that was re-recorded in the same batch is evaluated after it.
- **Record** = the §4 writer.
- **Play** writes nothing. It authors the samples, with `plan_take_xform`'s op order, as time-sampled `over`s in the stage's
  session layer, the way the character preview works (`TheatreRoutePreviewLayer.h:5-13`). Cameras aimed at a character that
  was only Played read that character's kept scratch cache.
- That session-layer playback is **UNPROVEN until the lead's build**, like doc 92 P2. Log one GO / NO-GO line.
- Record, Discard, leaving the shot, and leaving the mode MUST clear those session specs. A left-over spec outranks the real
  take and would show the preview forever with no error.

## 6. Agent surface and the Niepce boundary (Q5)

- **Today no proposal tool takes a prop or camera mark.** R4 is enforced in `_blocking_proposal.py:401-403` (edits) and
  `:426-428` (create), and in the preview at `:1290-1291`. The direct atomics (`set_route_mark`, `create_route_take`) do accept
  prop / camera fields. They are `write-stage`, which the choreoGRAPH agent's `read` + `proposal` filter keeps it off
  (`CLAUDE.md`, x-mutation-scope). The new `set_route_camera_aim` atomic gets a proposal mirror ONLY when R4 is lifted.
- **Recommendation (D9):** keep R4 for this feature's v1, so the director edits props and cameras by hand. Lifting it is the
  lead's call (`80-brief:14`). R3 stands regardless: the record handler is `THEATRE_AGENT_REFUSED`.
- **Who owns what (proposal):**
  - **Niepce** creates cameras and authors agent-planned moves from a shot plan (`build_camera_move`, new cameras only,
    `build_camera_move.py:102-103`).
  - **choreoGRAPH** owns director-marked moves on existing cameras.
  - One camera has one owner of its active animation. `author_camera_move_take` should REFUSE a camera that already has a Route
    slot (one `slots_for_prim` lookup, `_route_take.py:931-937`). Otherwise an agent call deactivates the director's route take
    through `AddTakeForPrim`.
  - The convergence path, later: Niepce proposes camera Route marks instead of raw samples, once R4 is lifted.

## 7. Slices, in build order

Each slice is small and self-contained. "Lead check" = buttons only, on the test shot cor `sc_02` sh002 (`CLAUDE.md`). Python
tests run headless (`tests/`). C++ tests are `IMPLEMENT_SIMPLE_AUTOMATION_TEST`.

| # | Slice | Files | Tests | Lead check |
|---|---|---|---|---|
| K1 | Aim schema (after D2): fields, structural and validity rules, `set_route_camera_aim` atomic | `_route_take.py`, new `animlib/set_route_camera_aim.py` | pytest: each mode round-trips UE↔USD; mismatched field refused; START without aim reads INVALID; character / prop refuse `cam:` fields; held target keeps tracking (view) | none (no UI) |
| K2 | Kinematic evaluator + preview query | new `_route_kinematic.py`, `_route_trajectory.py`, `querylib/preview_route_kinematic.py`; `get_route_trajectory.py` (thin wrapper) | pytest: schedule closed form; each ease at s = 0, .5, 1; Catmull-Rom golden vs `FTheatreWaypointCurve` vectors; missing travel → not bakeable; determinism (two runs, same digest); trajectory handler output byte-identical | none |
| K3 | Input-hash holes + kinematic fingerprint + bakeable table | `_route_shot.py` (non-character branch), `_route_bakeable.py`, `querylib/get_route_take.py` | pytest: rest-xform / lens / static-target change → STALE; **every character input hash unchanged** (fixture) | none |
| K4 | Prop Record | new `animlib/record_route_kinematic_take.py`; new `TheatreRouteKinematic.{h,cpp}` (console + guards) | pytest: writes take + record, deactivates previous route version, refuses a foreign take; C++: guard refusals | console `Theatre.Route.Kinematic.Record <prop take>` → prop moves on Play; the Route row reads FRESH; edit a mark → dirty |
| K5 | Camera Record | same handler; `TheatreCameraTakeLibrary.{h,cpp}` (section name), `register_camera_take.py` / `ue_bridge` | pytest: Niepce path unchanged (existing `tests/test_build_camera_move.py` green); previous route take removed | console Record on a camera aimed at a recorded character → the take list shows one "choreoGRAPH" take; piloting the camera follows the character's head |
| K6 | Activation + out-of-date badge for prop / camera | `TheatreRouteTake.cpp` (`:575-599`, `:781-786`) | C++: the body-branch fingerprint pick (pure helper) | eye icon on the Route row switches the take; bump the version → "BAKE CODE CHANGED" |
| K7 | Tray tabs + viewport drawing + handles | `STheatreBlockingActorTab.cpp`, `TheatreRouteEdit.cpp`, `TheatreMarkStyle.h` | C++: free-height / frustum emit routines (pure) | add a prop and a camera to the cast; place marks, set travel / ease / hold / aim with buttons; path and frustums draw |
| K8 | Play / Record batch | `TheatreRouteButtons.cpp`, `TheatreBlockingBakeController.cpp`, `TheatreRouteKinematic.cpp` (session preview) | C++: `Classify` table incl. order (`TheatreRouteButtonsTest.cpp`); session-spec path builder | bar Play with a dirty character + camera: the character simulates, then both play; Record writes both; Esc / leave clears the preview |
| K9 | Niepce guard | `author_camera_move_take.py` | pytest: refuses a camera with a Route slot | none |

Not touched by any slice: `TheatreGenAnimBaker.cpp`, `TheatreGenAnimSolver.*`, `TheatreRouteTiming.*`, `TheatreShotSimCommon.*`.
The GenAnim gate (md5 `a0384c7a`) cannot move. Re-run it after K3 and K6 anyway, because they touch shared readers.

## 8. Risks I could not close here

- The session-layer xform preview over value clips is unproven (K8). The fallback is Play skipping props and cameras with a
  reason.
- Reading `aimJoint` from the character cache assumes the cache stores the head chain. GenAnim's cache format says root motion
  is in `root`; whether every joint is sampled was not verified here. K2's first test settles it.
- Near-vertical aims flip the image by up to 180° in one frame until doc 72 §3 lands (`72-spec:28-31`). v1 refuses any frame
  aimed within 10° of vertical. 10° is doc 72's own proposed constant, not mine.
- Each prop Record re-flattens the shot clip (`save_animation.py:350`, `deactivate_take.py:50`). A batch of N props means N
  flattens. That is slow and correct. Measure it before optimising.

## 9. Lead decisions (recommendation first)

1. **D1 Entry point.** Dispatch by body at the callers (Classify, the controller, a new console command) and leave the
   baker's refusal as the backstop. The alternative is a 3-line hand-off inside `StartRouteBake`, merged by the agent who owns
   that file.
2. **D2 Aim schema (one-way door, amends ADR 70).** `aimMode` gains `direction`, plus new `aimDirection` (Vector3d, USD world,
   unit). "Authored rotation" = forward + `rollDegrees`. Blend in direction space on the position ease.
3. **D3 Roll and near-vertical.** Doc 72 is yours to implement (65-R11). Until it lands, v1 offers no roll and refuses aims
   within 10° of vertical. So v1's "rotation" is pan / tilt only. Alternatively, authorise an agent to implement doc 72 first.
4. **D4 Path shape.** Catmull-Rom through PASS marks (doc 66 §7.2), or straight segments.
5. **D5 Missing travel time.** Not bakeable, no default speed.
6. **D6 Lens.** Out of v1 editing. The static lens is used and hashed. ADR 70's lens channels come in a later slice.
7. **D7 Aim targets.** Route characters (at `aimJoint`, default `head`, read from the record), Route props, places, points,
   and static prims are allowed. A target animated by a non-Route take is refused in v1.
8. **D8 Earlier takes on Record.** Camera: remove the previous route camera take from the list (keep the file); others stay
   deactivated. Prop: deactivate earlier route versions; refuse when a foreign take animates the prop.
9. **D9 Agent.** Keep R4 for this v1. Niepce = new cameras + plan-derived moves. choreoGRAPH = marked moves. Niepce's atomic
   refuses a camera with a Route slot.
10. **D10 Prop faceTravel.** Yaw-only, forward = rig +Y (`_gen_anim.py:707-708`), turns inside a STOP's hold, warns on a
    zero-hold snap.
11. **D11 Prop `walkOn`.** Not bakeable in v1 (with an ease-out the end speed is 0, so "walk on" is undefined).
12. **D12 Nudge cleared by Record.** Keep the 2026-10-08 rule, and name the cleared prims in Record's result.
13. **D13 Range.** Shot range only, no pre / post roll, for both bodies.
14. **D14 Play for props / cameras.** A session-layer preview, unproven until your build (GO / NO-GO line), falling back to
    skip-with-reason.

## Resolved 2026-10-23
- LEAD: D2 add `aimMode = direction` + `aimDirection` (amends ADR 70); D3 pan/tilt only in v1, aims within 10 deg of vertical
  refused, doc 72 later; D4 smooth Catmull-Rom through pass-through marks; D12 Record clears the per-shot nudge and names the prims.
- MAIN-AGENT defaults (lead did not object): D1 route by body at the callers, baker refusal stays as backstop; D5 no travel time =
  not bakeable; D6 lens not editable in v1; D7 targets as recommended (non-Route-animated target refused); D8 as recommended;
  D9 keep R4, Niepce/choreoGRAPH split as recommended; D10 face-travel yaw only, zero-hold snap = warning; D11 walkOn not bakeable;
  D13 shot range only; D14 session-layer Play with go/no-go, fallback skip with reason.
