# 104 - Walk stop deceleration (73.2 cm/s^2): findings

Status: findings + recommendation, 2026-11-03. Read-only investigation. Nothing edited, built or run.
Trigger: the doc 103 UAT shot (B walks around A, settles facing A within ~1.4 s). A walk at the Neutral 200 cm/s cruise
needs 2.73 s and 273 cm to stop at 73.2 cm/s^2.

## TL;DR

- **Source.** 73.2 is the Neutral/Walk `StopDecelCmS2` in the compiled gait table,
  `TheatreGaitProfile::GRows[0][0]` (`Source/Theatre/Private/Components/TheatreNavDriverComponent.cpp:45-49`). It was
  produced on 2026-09-24 by `Content/Python/scripts/tools/measure_gait_profile.py`. It is the mean of
  `M_Neutral_Walk_Stop_F_Lfoot` (74.5) and `_Rfoot` (71.8). The raw data is in
  `Engine/Source/Programs/TheatreEditor/Saved/TheatreGaitProfile.json`.
- **It is not a CharacterMovement value and not a CVar.** The driver's integrator brakes at `DecelerationCmS2 = 4000`
  (`TheatreNavDriverComponent.h:143`, used at `.cpp:607`). The slow stop is the approach speed CAP
  `v = sqrt(2 * 73.2 * d)` (`ComputeApproachSpeedCap`), and the trajectory predictor is given the same ramp. The bake
  refuses `Theatre.Nav.Group.MarkApproachDecelCmS2 > 0` (`TheatreGenAnimBaker.cpp:1912`, `:2827`), so a bake always uses
  the table value. The GASP CMC braking settings (BrakingDecelerationWalking, GroundFriction, ...) never touch the proxy.
- **The capsule really does stop that slowly.** The CSV shows a straight-line 73.7 cm/s^2 ramp.
- **The clip does not.** 73.2 is an artefact of how the stop clip was measured. The stop window starts at the clip's
  first frame and so includes the clip's walk lead-in at cruise. The start measurement does not have this problem: it
  stops at 90 % of cruise. The two windows are inconsistent.
- **No lead ruling chose 73.** The number was "measured, not chosen" by an agent's method. The lead never reviewed the
  method or judged the stop visually.
- **Recommendation.** Fix the measurement, not the number. Re-window the stop clips from the frame where braking starts,
  dump v(t), re-measure all six rows, and land the result as one deliberate table change. Blast radius: every GenAnim
  and Route take in every shot reads SOLVER CHANGED, the GenAnim gate md5 a0384c7a moves for certain, and every
  blank-travel walk STOP/GOAL arrives about 1 s earlier.

## 1. Where 73.2 comes from, and whether it is real

### The measurement (`measure_gait_profile.py:97-107`)

```
cruising = mean speed over [0, 0.15 s]                                   # clip HEAD
t_rest   = last time speed > 5 cm/s
stop_cm  = path length from t = 0 to t_rest
effective_decel = cruising^2 / (2 * stop_cm)
```

Compare the start metric at `:85-95`. It measures only from rest up to 90 % of the settled speed, so the cruise tail is
excluded. The stop metric includes the cruise head. If the clip walks at cruise before it starts braking, the stop
distance comes out too long and the deceleration too low.

### The clip's own numbers rule out uniform deceleration (TheatreGaitProfile.json, Neutral)

| clip | v0 | stop time T | stop dist d | "decel" v0^2/2d | time uniform decel would need (v0/a) | mean speed d/T as % of v0 (uniform decel = 50 %) |
|---|---|---|---|---|---|---|
| Walk_Stop_F_Lfoot | 200 | 1.392 s | 268.3 | 74.5 | 2.68 s | **96 %** |
| Walk_Stop_F_Rfoot | 200 | 1.425 s | 278.4 | 71.8 | 2.79 s | **98 %** |
| Run (avg of 2) | 500 | 1.0 s | 420.2 | 297.5 | 1.68 s | 84 % |
| Sprint (avg of 2) | 700 | 0.9 s | 487.4 | 502.8 | 1.39 s | 77 % |

- The walk stop clip reaches rest in **1.39 s**. Its "measured" deceleration would need **2.7 s**. A clip that averages
  96-98 % of cruise over its stop window is almost entirely cruise followed by a short, hard brake.
- **Cruise-then-brake model.** If the clip holds cruise and then brakes uniformly, the brake is
  a = v0^2 / (2 (v0 T - d)):
  - walk: about 1400-3000 cm/s^2. This is very sensitive to v0: 200 vs the 203-205 peak.
  - run: about 1570.
  - sprint: about 1720.
- The run and sprint rows are underestimated in the same way, only less so. This is a bound from three summary numbers,
  not a measurement. The per-frame v(t) was never written out, and the uasset curves are not readable offline. Treat
  "the clip brakes much harder than 73" as established, and the exact value as unknown.

### What the bake does: `Saved/TheatreGenAnim/bake/bake-20261103-214932.csv` (721 rows, 72 Hz)

- Step 0: 144.3 cm/s. Speed falls in a straight line, 6.14 cm/s per 1/12 s, which is **73.7 cm/s^2**.
  - 1.0 s: 82.4 cm/s
  - 2.0 s: 7.7 cm/s
  - 2.083 s: 0
- That is the commanded ramp, exactly. The capsule does what the driver tells it.
- The `b_feet_*` (bone) columns are **empty in every row**. The CSV records the capsule only, so it cannot show what the
  animation did. Foot slide against the capsule is unmeasured.
- The gate reference CSV shows the same thing: `.crew/scripts/runup_gate_reference_a0384c7a.csv`, walk legs 1-3 going
  from 184.3 to 3.5 cm/s over 10.0-12.5 s.

### Verdict

- The capsule genuinely decelerates at 73 cm/s^2. That is the character's behaviour in every bake.
- The value itself is a measurement artefact. It does not describe the clip motion matching (MM) will play.
- The mismatch the table was meant to fix (`.cpp:38-40`: "so the stop animation and the capsule could never finish
  together") is still there. It has moved from too hard to too soft.
- With a 2.7 s linear ramp in the predicted trajectory, no stop clip matches until late. MM most likely plays a slowing
  walk loop and then the stop clip. That is a likely source of slide, but it has not been verified (see "no bone
  columns" above).

## 2. Ruling history

- **No lead ruling chose a walk stop deceleration or a stop distance.** I searched `.crew/design`, `CHECKPOINT-*`,
  `RUN-STATE-*`, `RUNSHEET-*` and CLAUDE.md for 73.2, stop decel, walk stop, StopDecel and effective_decel.
- Doc 51 addendum 2026-09-24 (`design/51-brief-gen-anim-take.md:129-141`) has the table, plus:
  *"Consequence: the shipped single approach decel (400 cm/s^2) is ~5x too hard for a walk stop and too soft for a
  sprint stop. The solver's decel must be per gait."*
  - This is an agent's conclusion from the flawed metric. The 400 it replaced was in fact the closer value for a walk.
- `CHECKPOINT-2026-09-24-run-review.md:129`: *"18:20 run - gaits VERIFIED (Walk 130 / Run 450 / Sprint 650 resolved with
  measured accel 548/702/457 + stop decel 73/298/503; 31.48s, MARK 0.1cm x3)"*.
  - This verified that the drive lands on its marks. It did not check that the stop looks right.
- `CHECKPOINT-2026-09-24-genanim-bake-spike.md:22-25`: going from a 4000 instant stop to *"the measured stop decel (73
  cm/s^2 walk, ~2.5s ramp) -> 0.0000cm. Motion matching is deterministic under realistic input and amplifies degenerate
  input."*
  - This is the only evidence that ever leaned on 73.
  - It shows that 73 beats an instant stop for determinism. It says nothing about 73 versus about 300.
  - Any new value must re-pass this determinism check (D12 keeps determinism as a diagnostic).
- Doc 53:574 and doc 85:75 inherit the table without question ("measured", per doc 51).
- **Contrast with the lead's real rulings on speed.** The sprint stop decel (502.8) and sprint start accel (456.6) are
  used by lead rulings: run-up, *"Run it off"* 2026-10-23, and the ~3.4 m run-off from 615 cm/s. The lead accepted
  behaviour built on those rows, so re-measuring the sprint row changes behaviour the lead has seen.

## 3. Cost of changing it

### Fingerprint

- `ComputeSolverFingerprint` prints every row of both styles as `gait.<style>.<gait>=cruise/accel/decel`
  (`TheatreShotSimCommon.cpp:83-89`). The Route fingerprint is built on top of it (`:227-232`).
- `gait.*` is **not a code key** (`CodeKeys`, `:427-429`). Any change reads **SOLVER CHANGED** (the soft badge, and the
  take still plays) on **every GenAnim and every Route take in every shot**, including run-only takes, because the whole
  table is hashed.
- Under the "out of date = dirty" ruling (lead: "Treat it as dirty"), the next Play in each shot re-simulates every
  take. No code bump is needed, and none would be correct.

### GenAnim gate (cor sc_02 sh001, CSV md5 a0384c7a)

- The md5 **will move**. The reference CSV's legs 1-3 are walk (gait 0) and end in a walk stop at a slope of about 73.
  Leg 4 is a run stop at about 300 (slopes measured from the reference CSV).
- This change cannot "prove itself on the gate". It needs a deliberate new reference that the lead accepts, the same way
  `5ec6733d` was replaced by `a0384c7a`.

### Timing

- Take a blank-travel walk leg into a STOP or GOAL, with the deceleration going from 73.2 to about 300 (illustrative).
  The stop shrinks from 2.73 s / 273 cm to 0.67 s / 67 cm. The leg arrives about **1.0 s earlier** for every stop.
- Authored-travel legs keep their time. The trapezoid solve lowers their cruise instead.
- Every "Arrive with" follower re-times against new leader arrivals, so those takes read LEADER_CHANGED once the leaders
  re-record.
- The paired-takedown arrival trim reads the stop decel (`TheatreGenAnimBaker.cpp:4853-4858`, `TheatreFightMath.cpp`), so
  paired takes shift too.
- Corner caps brake at the stop decel. They seldom bind for a walk.
- The carry into a STOP after a traversal hand-back (`WalkAfterHandBackIntoStopCmS`) also changes.

### Tests

- `TheatreRouteInStrideTest.cpp:270-329` and `TheatreRouteTraversalPlanTest.cpp:528-557` hard-code 73.2 as literals.
- They will still pass, but they will encode the old value. Update them in the same change.

### What a realistic value is

- Not determinable offline. The script never wrote out v(t), and the clip curves are not readable outside the editor.
- The bound in section 1 says the clips brake at hundreds to thousands of cm/s^2.
- For human biomechanics, a planned walk stop takes 1-2 steps: about 0.4-0.8 s and 40-80 cm from 2 m/s, which is about
  250-500 cm/s^2.
- **Do not hand-pick a number in that range.** The table's whole premise ("measured, not chosen") is right. The method
  was wrong. A hand-picked 300 that disagrees with what the clip does at its braking frames simply moves the mismatch.

## Recommendation

1. **Fix the measurement.**
   - Window each stop clip from the last frame at or above 90 % of cruise to rest. This mirrors the start metric.
   - Record both `brake_cm` and `brake_s`, and dump the per-frame v(t) into the JSON so the shape can be read.
   - Also check that path length equals straight-line displacement, so that root sway does not inflate d.
   - The lead runs the script (editor Python, read-only, about a minute). Only the script changes; the product is
     untouched.
2. **Before any rebuild, preview the animation's response with no build.**
   - `Theatre.GenAnim.BakeSpike` honours `Theatre.Nav.Group.MarkApproachDecelCmS2` (`TheatreGenAnimBakeSpike.cpp:682-729`).
   - Run the UAT walk-stop at 73 and at the re-measured value, with bone capture on, and watch for foot slide at the stop.
   - Re-check determinism: 2 runs, 0.0000 cm. The solver ignores this CVar, so the spike shows the animation's response
     only, not solver timing.
3. **Land the table change as ONE deliberate change.**
   - Re-measure all six rows. Run and sprint have the same flaw.
   - Announce that every take will read SOLVER CHANGED, and get the lead to accept a new gate md5.
   - **Lead decision needed:** the sprint row feeds the lead-approved run-off and run-up. Changing it shortens the run-off
     the lead watched. The alternatives (re-measure walk only, or all rows) are a lead call. Re-measuring walk only
     leaves known-wrong run and sprint rows in place.
4. **Do not paper over it per shot.** For doc 103, the honest workaround until then is an authored travel time on the
   leg or an accepted amber. Do not add a per-take deceleration override: that would be a second source of truth for a
   measured constant.

## Re-measure method (2026-11-04, script written, not yet run)

- **Script:** `Content/Python/scripts/tools/measure_gait_profile_remeasure.py`, a sibling of `measure_gait_profile.py`. The
  original script is unchanged. Same clips (`CLIP_RE` under `/TheatreLocomotion/Characters/UEFN_Mannequin/Animations`), same
  sampling (root bone via `AnimationLibrary.get_bone_pose_for_time(..., "root", t, False)`, 60 Hz, planar xy), same
  5 cm/s standing threshold and 0.15 s edge window for the cruise reference.
- **Symmetric window:**
  - START: from the first moving sample (after the last sample <= 5 cm/s) up to the first sample at >= 90 % of the clip's
    own end speed.
  - STOP: from the last sample at >= 90 % of the clip's own head speed down to rest (the last sample > 5 cm/s).
  - Neither side counts the threshold-crossing interval itself.
- **Reported per clip:** duration, path length, straight-line displacement and sway % (the doc's "path = displacement"
  check), the energy rate `(0.9 v)^2 / 2 d`, and the kinematic mean `0.9 v / T`. The energy rate is the table's own
  semantics, because the approach cap is `v = sqrt(2 a d)`. The same numbers are also computed on 0.1 s box-smoothed
  speed. A clip whose raw and smoothed rates differ by more than 15 % is logged `SENSITIVE`, since a walk's per-step speed
  ripple can trip a 90 % threshold.
- **Per row:** the mean of the L/R foot clips for all six style x gait rows. Neutral is the set `Theatre.Nav.Gait.Style 0`
  uses.
- **Output, new files only:**
  - `Saved/TheatreGaitProfile_remeasured_2026-11-03.json`
  - `Saved/TheatreGaitProfile_remeasured_2026-11-03_csv/<clip>.csv` (per-sample v(t), smoothed v, cumulative path, xy,
    in-window flag)
  - The log prints an OLD (compiled `GRows`, cross-checked against the .cpp at run time) vs NEW table.
  - It does not write `TheatreGaitProfile.json` and does not touch any C++.
- **Checked offline only:** run against a mocked `unreal` module with synthetic linear ramps, it recovers the true rate
  (400 / 1000 / 1400 cm/s^2 energy rate). It has not been run on the real clips.
- **Caveat on applying it:** the NEW stop rate covers braking from 90 % of cruise. The 100 -> 90 % part is excluded on
  both sides, as it is for the start. Whether the table should hold this rate, and for which rows, is the lead's call
  (see Recommendation 3).
- **Unattended run:** `.crew/scripts/unattended/plans/plan_gait_remeasure.json` (boot to stage ready, `py` step, wait for
  `[GaitRemeasure] DONE ok|FAILED`, quit). It uses `wait_log_ever`, not `wait_log`, because a `py` step runs synchronously:
  the DONE line is printed before the next step records its log offset, so a `wait_log` would never see it.

## Trial setting (2026-11-04, lead: "agree with your rec" = eyeball a value first; written, NOT built)
- `Theatre.GaitTrial.StopDecelWalkCmS2` / `...RunCmS2` / `...SprintCmS2`, -1 = the table (`TheatreNavDriverComponent.cpp`).
  Read by the two choke points every stop-decel reader goes through: `GetGaitStopDecelCmS2` (the live driver / bake) and
  `GetMeasuredGaitRow` (planner, solve preview, fingerprint `gait.*` line).
- Named outside `Theatre.Nav.*` / `Theatre.GenAnim.*` on purpose: the fingerprint enumerates those, so a new name there would
  stale every take. At -1 the fingerprint is byte-identical; a trial value changes it (takes read SOLVER CHANGED -> Play simulates).
- Play only: `StartBake`, `StartRouteBake` (unless simulate-only) and the Record-reuses-Play commit all refuse while one is set.

## APPLIED 2026-11-04 (lead ruling)
- Lead, after the Theatre.GaitTrial.* eyeball on sc_02 sh003: **"Walk 800; run + sprint 1660"**. Neutral row now 800 / 1660 / 1660
  (`TheatreNavDriverComponent.cpp` GRows); start accels and the Relaxed row unchanged.
- Consequences: the GenAnim gate md5 (a0384c7a) moves - re-capture and present for acceptance; every character take reads SOLVER
  CHANGED (the fingerprint's `gait.*` line) until re-recorded; the jump run-off now uses sprint 1660 (was 502.8): ~1 m instead of ~3.4 m.
- Lead also noted all three trial values "slide like crazy" in trailer_1's short arc: that slide is the turn-on-arrival rotating the
  body over a straight walk-stop clip, not the decel - candidate fix is the ABP strafing while `IsArrivalTurning()` (not done).
- **Removed 2026-11-04 evening** (lead: strip the trial cvars): the three CVars and the Record refusals are gone; the table is the only source.
