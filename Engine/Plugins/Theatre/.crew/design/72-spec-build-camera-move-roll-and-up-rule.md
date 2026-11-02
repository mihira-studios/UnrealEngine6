# 72 — Change spec: `animlib.build_camera_move` — roll channel, up-vector rule near vertical, Route camera needs

Status: **SPEC for the lead to implement himself** (RULED 65-R11: *"The lead implements the `build_camera_move`
changes himself after the architecture pass; the architect specifies them, does not make them."*). Architect,
2026-10-06. Nothing in theatre_py was edited. Every constant below is an **Architect proposal** and is named so it
can be changed in one place. Architecture: doc 66 §5 step 10; ADR 70 (camera channels).

**Revision 2 check against doc 73 (2026-10-06): no change to this spec.**
- A1 (sim range `[first−5 s, max(last+5 s, settle)]`) is the character/prop sim; the camera stays outside it (64-R1)
  and its take keeps the shot range — R-e below stands.
- A4 (`save` flag) applies to route/direction-file atomics; `build_camera_move` writes camera take files through
  `save_animation`, which always saves (its own contract), so no flag is added here.
- A7 operator layer: offsets are composited in `FRouteCameraSolver` **before** the samples reach
  `author_camera_move_take` (ADR 70), so the samples it receives already carry the final aim/roll/focal/focus;
  no new parameter. Roll in the operator layer uses the same sign as §2.
- A3, A5, A6, A8: nothing camera-related.

## 1. What exists today (verified)

| Piece | Where | Behaviour |
|---|---|---|
| Composition | `animlib/build_camera_move.py:48-129` | validates → `add_camera` (static first pose, `:115-117`) → `author_camera_move_take` (`:119-120`, prefix `"niepce"`, `:45`) → `register_camera_take` (`:122`), deactivates on failure (`:123-125`). Refuses an existing camera (`:102-103`) and `cam_<scope>` (`:86-88`). |
| Atomic | `animlib/author_camera_move_take.py:37-100` | same validation, `save_animation` with translate, orient, focus distance, focal (`:84-91`) |
| Samples + orientation | `animlib/_camera_move_samples.py` | `check_samples` (`:51-89`): `{frame, position, aim, focal_mm, focus_distance_cm}`, ≥ 2 and ≤ 2401 samples, strictly increasing whole frames, TR1 15 km, aim ≠ position. `ue_quats` (`:124-126`): `ue_cam_quat_from_lookat(direction)` per sample, independently. |
| Look-at | `utils/usd_conversion_utils.py:267-290` | `r = up_hint × f`; if `|r| < 1e-6` substitutes world +Y (if `|f.x| ≥ 0.9`) else +X; `u = f × r`; columns `[f r u]`. **Shared by six other callers** (`animate_prim_lookat.py:94`, `find_camera_placements.py:294`, `set_prim_lookat.py:67`, `get_look_at_angle.py:46`, `get_lookat_quat_sequence.py:64`, `usd_conversion_utils.py:336`). |
| Tests | `tests/test_build_camera_move.py` | incl. `test_the_orient_is_place_cameras_for_the_same_look_at` (`:259`), `test_consecutive_orients_stay_in_one_hemisphere` (`:275`), `test_an_orbit_never_flips_the_orient_sign_between_frames` (`:282`) |

**Correction to doc 65's description** ("singular when aiming straight up or down"): it is not singular — the
substitution always returns a quaternion. The defects are (a) **no roll**, and (b) **discontinuity**: because each
sample is solved alone against world +Z, the image rolls by up to 180° in one frame when the aim passes over or
near the vertical, and exactly at vertical the "up" is an arbitrary world axis.

**Hard constraint on the change:** do **not** modify `ue_cam_quat_from_lookat`. Six other callers depend on its
exact output. All new behaviour lives in `_camera_move_samples.py`.

## 2. Roll channel

**Sample schema (additive):** `roll_degrees: float`, optional, default `0.0`.

**Definition (exact, convention-free).** Let `f, r0, u0` be the unit forward, right and up of the *base* orientation
(§3). Then the rolled basis is
```
u = u0·cos ρ + r0·sin ρ
r = r0·cos ρ − u0·sin ρ          (f unchanged)
```
with `ρ = radians(roll_degrees)`. So `roll_degrees = +90` puts the camera's up where its right was: **clockwise as
seen by the operator looking through the camera** — the UE `FRotator` roll sense (UE documents roll as "+Clockwise";
from UE's rotation-matrix form, `FRotator(0,0,90)` maps +Z to +Y). Build the quaternion from columns `[f r u]`
exactly as `ue_cam_quat_from_lookat` does (`usd_conversion_utils.py:286-290`).

**Sign trap, stated so it is not "simplified" later:** in Gf's right-handed rotation, `Gf.Rotation(f, +ρ)` applied to
`u0` gives `u0·cos ρ + (f × u0)·sin ρ`, and for `f = +X, u0 = +Z` the cross product is `−Y` — i.e. **the opposite
sense**. Implement via the basis formula above, or via `Gf.Rotation(f, −ρ)`, and let test T3 decide; do not reason
about it.

**Unwrapped:** no range clamp. 350 → 370 over two samples is +20°; a 360° barrel roll is expressible only because
roll is unwrapped (ADR 70).

**Validation (added to `check_samples`):**
- finite number if present (ValueError otherwise; `bool` refused, as the other numeric fields).
- **Interval guard** (proposal, `MAX_STEP_ROTATION_DEG = 90.0`): the rotation angle between consecutive *final*
  orientations must be < `MAX_STEP_ROTATION_DEG`. Reason: USD interpolates between samples on the shortest arc
  (GfSlerp — shortest-arc behaviour UNVERIFIED in source, the `.cpp` is not shipped with UE), and save_animation
  already forces consecutive quaternions into one hemisphere (test `:275`); a step near or above 180° is ambiguous
  and silently reverses. Refuse with "add samples between frames F1 and F2". This guard also catches sparse samples
  that swing the aim by > 90° in one interval — a pre-existing hole.

## 3. Up-vector rule near vertical (base orientation, before roll)

Names: `Z` = UE world up `(0,0,1)`; `f_i` = unit forward of sample `i`; `L(f) = normalize(Z − (Z·f) f)` (the level
up; defined iff `|Z·f| < 1`); `T(u, f) = normalize(u − (u·f) f)` (parallel transport of an up onto the plane ⟂ `f`).
Constant (proposal): `VERTICAL_CONE_DEG = 10.0` — sample `i` is *in the cone* iff its elevation magnitude
`|asin(Z·f_i)| > 90° − VERTICAL_CONE_DEG`.

| Case | Base up `u0_i` |
|---|---|
| `i = 0`, outside cone, no `initial_up` | `L(f_0)` — **computed by calling `ue_cam_quat_from_lookat(direction)` with its default hint**, so the result is bit-identical to today |
| `i = 0`, `initial_up` given | `T(initial_up, f_0)`; refuse if `initial_up ∥ f_0` |
| `i = 0`, inside cone, no `initial_up` | **refuse**: "the first sample looks within 10° of vertical; pass initial_up" (an arbitrary axis is exactly today's defect) |
| `i > 0`, inside cone | `T(u0_{i−1}, f_i)`; refuse if degenerate (`|u0_{i−1} × f_i| < 1e-6`: the aim turned ~90° in one sample inside the cone — already caught by §2's guard) |
| `i > 0`, outside cone | `σ_i · L(f_i)`, with `σ_i = +1 if u0_{i−1} · L(f_i) ≥ 0 else −1` |

`σ = −1` (upside-down level horizon) only arises after the aim has passed over the vertical — physically correct
for a tilt through nadir/zenith, and continuous. For a move that never enters the cone and never passes over the
vertical, `σ` stays `+1` and the output is bit-identical to today (call the existing function with the default
hint when `σ = +1` and the sample is outside the cone; pass `up_hint = u0_i` otherwise).

**Exit-snap report.** When sample `i−1` is inside the cone and `i` is outside, compute
`δ = angle(T(u0_{i−1}, f_i), u0_i)`. If `δ > LEVEL_SNAP_WARN_DEG` (proposal `1.0`), append
`{"frame": frame_i, "degrees": δ}` to the result's `orientation_warnings`. **Warn, do not refuse**: a director may
want the re-level; an agent can densify samples or add roll to smooth it.

**New optional argument** on `build_camera_move` and `author_camera_move_take`: `initial_up: list[float] | None =
None` — UE world vector, not necessarily unit.

## 4. What the Route camera body additionally needs (doc 66 §5 step 10, ADR 70)

| # | Change | Why |
|---|---|---|
| R-a | `author_camera_move_take` accepts `roll_degrees` and `initial_up` (same `check_samples` / `ue_quats`) | The Route bake calls the **atomic** from C++ and adopts the take natively (`UTheatreCameraTakeLibrary::AdoptCameraTake`); it does not go through `build_camera_move`. |
| R-b | `prefix` already exists on the atomic (`author_camera_move_take.py:38`); Route passes `"route"` | Keeps Route takes apart from `niepce` and `controller` on disk; no change needed. |
| R-c | `build_camera_move` gains `use_existing_camera: bool = False`. True ⇒ the camera must exist and be a `UsdGeom.Camera` (not `cam_<scope>`), `add_camera` is skipped, and the static pose/intrinsics are **not** rewritten | Agents re-shooting an existing camera; today they must invent a new camera name per attempt (`:102-103`). Default keeps today's behaviour exactly. |
| R-d | Result gains `orientation: {"first": {forward,right,up}, "last": {forward,right,up}}` (UE) and `orientation_warnings` | Agents verify roll and up without raw quaternions (memory rule). |
| R-e | **No change** to `check_shot_frames` | Pre-roll stays outside the authored take (doc 64 AC6: "the take's authored range is unchanged"); samples outside the shot remain refused. |
| R-f | Optional, independent: move the module-level `from pxr import …` in `_camera_move_samples.py:21` and `author_camera_move_take.py:25` inside the functions (CLAUDE.md lazy-pxr rule) | Hygiene; not required by Route. |

Not needed by Route and deliberately not specified: per-sample f-stop, aim-at-prim inside this handler (the Route
solver resolves targets to points against baked trajectories before calling), sub-frame samples.

## 5. Backward compatibility

| Caller input | Output vs today |
|---|---|
| No `roll_degrees`, no `initial_up`, every sample outside the cone, no pass over the vertical | **Bit-identical** quaternions (same function, same default hint) |
| Any sample inside the cone | Different (continuous instead of per-sample level/arbitrary) — intended fix |
| First sample inside the cone, no `initial_up` | Now **refused** (was: arbitrary axis) — a behaviour change; existing callers that relied on it get an actionable error |
| Consecutive orientations ≥ 90° apart | Now **refused** (was: silently reversed interpolation) |
| Existing takes on disk | Untouched (immutable files) |

Tool spec: `samples` item schema and two new kwargs change → regenerate `theatre_tools.json` deliberately
(CLAUDE.md: the mtime check is not reliable).

## 6. Test cases (add to `tests/test_build_camera_move.py`; all existing tests must pass unchanged)

| # | Test | Expectation |
|---|---|---|
| T1 | Regression: the existing `_SAMPLES` move with no new fields | quaternions equal today's to 1e-7 (component-wise, sign-normalised) |
| T2 | `roll_degrees = 0` given explicitly on every sample | identical to T1 |
| T3 | Forward +X, level, `roll_degrees = +90` | camera up = UE +Y, right = UE −Z (± 1e-6) |
| T4 | Same with `−90` | up = −Y, right = +Z |
| T5 | Unwrapped: 37 samples, roll 0 → 360 in 10° steps, fixed aim | every step's rotation angle ≈ 10°; final orientation == initial (mod sign); no refusal |
| T6 | Interval guard: two samples, roll 0 → 120 | ValueError naming both frames |
| T7 | Tilt through nadir: aim elevation −60° → −90° → −60° on the far side, heading fixed, 1° steps | no step rotation > 2°; `σ = −1` on the far side (image upside down, continuous); camera up never flips sign between consecutive samples |
| T8 | Pan around nadir at 2° from vertical, 360° of heading in 5° steps | inside the cone throughout: up transported, roll rate bounded (step rotation ≤ 6°), no 180° flip |
| T9 | First sample straight down, no `initial_up` | ValueError mentioning `initial_up`; nothing written (`test_refusals_write_nothing` pattern, `:316`) |
| T10 | First sample straight down, `initial_up = [1,0,0]` | camera up at frame 0 == UE +X |
| T11 | Exit snap: enter the cone with heading A, leave it with heading A + 90° | `orientation_warnings` contains the exit frame with `degrees > 1` |
| T12 | `roll_degrees` non-finite / bool | ValueError, nothing written |
| T13 | `use_existing_camera=True` on an existing camera | take authored + registered; camera's static default transform and intrinsics unchanged |
| T14 | `use_existing_camera=True` on `cam_<scope>`, a non-camera, or a missing prim | ValueError, nothing written |
| T15 | Result reporting | `orientation.first/last` match the authored orient converted back with `usd_cam_rot_to_ue` within 1e-5 |
| T16 | Atomic parity | `author_camera_move_take` with roll/`initial_up` produces the same orients as `build_camera_move` for the same samples |
