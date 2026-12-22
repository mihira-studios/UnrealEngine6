# CHECKPOINT 2026-09-22 — Authored marks, brake-to-mark, and the locomotion route unblocked

Built, driven and measured on a live bb3 sq02 stage in one session. **Lead granted build-and-run
authority for this session only** — not a standing change to "lead owns builds and visual QA".

Everything below was measured, not reasoned. Six builds, three end-to-end runs.

---

## 1. What was built

### Authored marks — holds and standing turns as DIRECTION, not geometry

The lead's ruling shaped the whole design:

> *"this should be an authored property on the waypoint. for example, i can tell the character to wait
> x seconds on a waypoint and then turn in a particular direction"*

and, separately:

> directors DO place backtracking / inverting marks intentionally, and those marks appear as actors in
> the scene.

That killed the alternative I had proposed — deriving standing turns from path curvature. On this
stage the sharpest corner surviving the D4 hairpin guard is **64°**, so any threshold high enough not
to fire on a walked arc never fires at all, and any threshold low enough makes three characters stop
at three different corners at three different times, shearing the formation the D2/D4 work exists to
hold.

**New:** `FTheatreNavAction` (`Blocking/TheatreNavAction.h`) — `HoldSeconds`, `Facing`
(`KeepTravelDirection` / `UseMarkArrow` / `RelativeDelta`), `TurnDeltaDeg`, `bTurnBeforeHold`,
`FacingYawDeg` (resolved at roster build), `bAuthored`.

**`bAuthored` is load-bearing, not bookkeeping.** Two passes destroy an authored action silently
without it: D4's `MergeJunkWaypoints` drops waypoints on distance AND angle tests, and the formation
pass offsets every character off a centroid reference. A via mark 20cm from a solver waypoint is a
near-duplicate by every hygiene test.

**Via routing.** `ETheatreNavMarkRole::Via` + explicit `SequenceIndex`. The solve runs **leg by leg**
(`Private::SolveAgentRoute`) and stitches. A via mark is a routing constraint, not an annotation:
string-pulling start→goal and attaching the instruction to the nearest invented waypoint reads
correctly on a straight corridor and puts the turn metres away the moment the corridor bends — which
is the only case a via mark is placed in.

**Alignment is by value, never by index.** `FTheatreNavPath` carries `WaypointActions` exactly
parallel to `WaypointsUE`, mutated only through paired helpers. This is the 2026-09-21 F6 defect
written down.

### Brake-to-mark

`Theatre.Nav.Group.MarkApproachDecelCmS2` (default **400**) shapes a `v = sqrt(2·a·s)` ramp that caps
`VelocityParams.MaxSpeed` each tick. **Not** the driver's `DecelerationCmS2`: at 4000 the braking
distance from 200 cm/s is **5 cm / 25 ms**, which is the same snap wearing a ramp's clothing. The
integrator only TRACKS the cap; the cap is the smooth curve.

### Pairwise inversion detection (replaced the sign test)

Old test: `StartCross * GoalCross < 0` on one character. Wrong twice over — it fired on a 22cm wobble
in **thirteen consecutive runs**, and it could not have been fixed with a threshold because the
quantity was wrong: `StartCross` is measured against `N0` and `GoalCross` against `N1`, two DIFFERENT
frames. On a doubling-back route `N1 ≈ −N0`, so a character holding the same world side and the same
path-local lane reads as inverted purely because the frame rotated.

Now: rank by pairwise order change. **A uniform global reversal of every pair IS the frame artifact**
and is reported as `formation order: MIRRORED` at Log level. Partial swaps are named with their pair
and crossing `u` — which is exactly what the interpenetration timed-yield work consumes. Fires zero
times on bb3 with no threshold anywhere.

The old message told operators to *"Reverse the goal assignment"* — actively wrong under the lead's
ruling, and contradicted by a comment four lines above it. Deleted.

### `ATheatreCharacterProxy : public APawn` — the locomotion unblock

See §3.

### `STakeRow.cpp:291` null-deref guard

Any scene-load failure took the whole editor down. Found by launching `Theatre.exe` bare (no MVL
context → `LoadScene()` bails at `Systems/TheatreTimeline.cpp:434` → null scene → access violation
reading 0x48 from inside a widget constructor). Both `Construct` and `RefreshRow` now guard.

---

## 2. Measured results

| | before | after |
|---|---|---|
| via mark honoured to | 23 cm, at 188 cm/s, stop in ONE frame | **5.0 cm, at 12.8 cm/s, ~55 cm ramp over ~0.6 s** |
| authored turn angle | −48.2° (authored −90) | **−93.2°** (correct — lands on the authored yaw; the 3.2° is rate-limiter lag absorbed into the turn) |
| goal-mark accuracy | — | **0.9 / 4.3 / 4.3 cm** vs 5.0 acceptance |
| formation (no via marks) | 74% cross-track | **74%, unregressed** |
| inversion false positive | fired every run | **zero** |

Brake ramp verified against the formula: `speed=161.2` logged at 34.7 cm out, prediction
`sqrt(2·400·29.7)` = 154 cm/s.

---

## 3. THE LOCOMOTION ROUTE — decision and the real blocker

**I misread the scope twice and built an unnecessary fallback.** "Playing animations for now" meant
*live in the editor rather than baked to USD*, **not** a simplified animation system. The lead wants
the full locomotion system. The minimal two-float ABP I specced was never built; no code was wasted,
but the C3 "route around" framing was wrong.

### The blocker was never the BP wrapper — it was the base class

`SandboxCharacter_Mover_ABP` calls **`TryGetPawnOwner()`** (`AnimInstance.h:465`), which returns
`APawn*`. `ATheatreActor` is `public AActor`. So it returns **null** → `HasMover` is false → and
`HasMover` **gates BOTH `BlueprintUpdateAnimation` AND `BlueprintThreadSafeUpdateAnimation`**.

**On an AActor the ABP does not degrade. It does nothing at all**, silently, with a valid mesh in its
reference pose and no error anywhere.

This contradicts rev 8's recommended C3 shape ("a BP child of `ATheatreActor`"), which predates or
missed the D7/APawn finding. The disk wins: `class APawn : public AActor, public INavAgentInterface`
(`Pawn.h:43`).

### Options presented, and the ruling

- **A** — re-parent `ATheatreActor` onto `APawn`. One line; all ~20 consumers compile unchanged.
- **B** — new `ATheatreCharacterProxy : public APawn`, spawned only by the nav drive. **LEAD RULED B,
  2026-09-22.**
- C — edit the ABP off `TryGetPawnOwner`. Argued against: breaks "zero ABP edits for state" and fights
  the `/MIR` deploy.

I recommended A and the objection is recorded; the lead ruled B and it is built. **The cost of B,
measured afterwards at the lead's request:** the `TheatreWaypointTake` call site is a near drop-in
(every API it uses exists on the proxy), but `Systems/TheatreTimeline.cpp:391`'s
`TActorIterator<ATheatreActor>` goes **silently blind** to a proxy (sibling class, not subclass), the
`SetIsCamera` path diverges, and the `GetNavAgentLocation` ⟷ `GetFeetLocation` invariant plus the
component graph and the (already-wrong) agent literals now live in **two files**.

---

## 4. ★ PRIORITY, once animation is verified: build `TheatreCharacterTake`

Lead ruling 2026-09-22: **do not migrate `TheatreWaypointTake` onto `ATheatreCharacterProxy`. Build a
separate `TheatreCharacterTake` for the character path at a later point.** Gated on the animation
being confirmed working first.

When that is picked up, the issues catalogued above are the scope — in particular
`TheatreTimeline.cpp:391` must not be left able to go blind on either class.

---

## 5. What is left before a Manny animates

**C++ — one build, small:**
- `UFUNCTION(BlueprintPure, BlueprintThreadSafe)` markup on getters that already exist:
  `GetPlanarVelocity`, `GetGroundLocation` (`:262`), `GetGroundNormal` (`:265`), `HasGround` (`:268`),
  `GetEffectiveAccelerationCmS2` (`:243`), `GetEffectiveDecelerationCmS2` (`:246`).
- Two new getters: `InputAcceleration` (direction × effective accel) and `OrientationIntent` (the
  desired facing `UpdateOrientation` computes but does not keep).
- DR-2 makes thread-safe mandatory here, not optional.

**Content — lead:**
1. **BP child of `ATheatreCharacterProxy`** implementing `BPI_SandboxCharacter_Pawn`.
   `Get_PropertiesForAnimation` assembles `S_CharacterPropertiesForAnimation`; a predictor getter
   returns `NavDriver->GetTrajectoryPredictor()` (already `BlueprintCallable`; the ABP's consuming pin
   is interface-typed so it binds with no cast).
2. Point `SimulationProxyClass` **and** `SimulationSkeletalMesh` (both currently unset — the drive
   warns when a mesh is set without the class).
3. **ABP edits in GAS, NOT the deployed copy.** Retype `Predictor` to
   `Pose Search Trajectory Predictor Interface`; replace the Mover chain (`Construct Mover Trajectory
   Predictor`, `Setup(InMoverComponent)`, `SET Mover Sampling Frame Rate 60/1` — that last is a
   property set to its own default, pure deletion) with *get predictor from pawn → Is Valid → SET
   Predictor*. Cut `0.9.1`, bump `Theatre_Tools/locomotion.version`. Editing under
   `Engine/Plugins/TheatreLocomotion/` is silently reverted by `Theatre_Setup.bat`'s `/MIR`.
4. **Find every `Has Mover` read in the ABP.** Edit 1 made it TRUE while `Predictor` was NULL.

### The 20-field struct, mapped
- **Free from the pawn:** `ActorTransform`, `AimingRotation`, `BasedMovementDelta` (zero).
- **Exists in C++, needs markup:** `Velocity`, `GroundLocation`, `GroundNormal`,
  `CurrentMaxAcceleration`, `CurrentMaxDeceleration`.
- **Missing, two getters:** `InputAcceleration`, `OrientationIntent`.
- **Constants for a walking previz proxy:** `Gait`, `MovementMode`, `RotationMode`, `Stance`,
  `MovementDirection`, `SteeringTime`, `InputState`, `JustLanded`, `LandVelocity`.

---

## 6. Five defects that only RUNNING found

1. **Duplicate junction waypoint → wrong turn angle.** A via mark on an existing corner made Detour
   emit two waypoints **0.0014 cm apart**. Above `GetSafeNormal2D`'s tolerance, so the RelativeDelta
   turn normalised floating-point noise into a direction: **−48.2° where −90 was authored.** Fixed
   twice — dedupe at leg stitch (REPLACE, so the survivor is the authored mark, not the corner), and
   travel direction now walks back to the first segment ≥1 cm.
2. **Sub-threshold turn discarded silently.** `arrow 180` on a character already facing 178.8° fell
   under the 1° floor and returned *before* the trace log — while the drive still printed "goal action
   complete". Now logs `authored turn DISCARDED: 0.97deg is below the 1.0deg floor`.
3. **Stopped 23 cm short, in one frame, from 188 cm/s.** Fixed by braking into the mark.
4. **Spawn facing was `FRotator::ZeroRotator`** — every proxy started facing world +X and was whipped
   round at 500°/s *while already translating*. Now spawns along the first segment.
5. **`UMovementUtils::ComputeAngularVelocity` (FRotator) is `UE_DEPRECATED(5.7)`** — hard error next
   release. Swapped to `ComputeAngularVelocityDegrees`. Safe ONLY because rotation is yaw-only here:
   the deprecated one clamps per Euler component, the replacement on vector magnitude.

---

## 7. Design rulings worth not re-deriving

- **Formation and via marks are two authorities over one polyline — REFUSE, don't merge.**
  `BuildFormationPaths` returns false with a loud message when any character carries via marks.
  Pinning authored nodes as fixed stations is the real answer; it changes what the reference route
  means and the 74% result was measured without it, so it was not guessed at.
- **`PaceToSlowest` is deliberately unchanged.** It scales by path LENGTH, so an authored 3 s wait
  lands as a 3 s later arrival — which is what the director asked for. Compensating would undo the
  direction. (I claimed the opposite earlier in the session and was wrong.)
- **C++ owns the transform; animation is cosmetic. No exceptions.** Root motion stays off even for
  standing turns — the path follower must resume from an exact heading and the 5 cm mark contract
  depends on it.
- **C++ owns turn duration; the ABP matches it.** Deriving the rate from the AnimSequence would put an
  asset on the critical path of a component that must work with no mesh attached.
- **Use `turnfirst` for any mid-route turn**, or `UpdateOrientation` yaws the character back to travel
  direction within a few frames and the turn is gone. At a goal mark it does not matter.

---

## 8. Still open

1. **Nothing animates yet** — §5.
2. **`TheatreCharacterTake`** — §4, priority once animation is verified.
3. **Absolute cross-track profile still lies** on doubling-back routes (775.6 cm against ~316 cm
   authored), unguarded. Trust the NORMALISED profile only.
4. **Interpenetration on inverting formations** — 18.7 cm closest approach vs a 68 cm agent. The
   pairwise detector now emits the pair and the crossing arc the timed-yield fix needs.
5. **`NavMarkList` replays actions** but there is no console syntax gap left — `Theatre.NavMarkAction`
   covers it. Positions replay first, then actions.
