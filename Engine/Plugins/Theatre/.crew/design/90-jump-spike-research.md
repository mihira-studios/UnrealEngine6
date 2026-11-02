# 90 - Jump spike: research (GASP jump selection, the in-air seam, a ballistic arc in the driver, the mark model, a SHORT spike)

Status: RESEARCH ONLY (ue5-rd-expert, 2026-10-13). Nothing edited, built or run; no git. Line numbers read 2026-10-13.
Evidence rule: every engine claim is engine source `file:line`; every GASP claim is a `.uasset` name table (strings extracted
from the binary; ROT-1-shifted editor strings decoded); everything else is marked **UNVERIFIED**. A name table proves a name
exists in an asset, never which wire feeds which pin.

Lead ask (doc 89, JUMPS entry, 2026-10-13): a SHORT spike after the vault bake - one jump in the fixed-step sim (ballistic arc in
the driver, in-air pawn state fed to the ABP): does the ABP pick start / loop / land, is the arc deterministic? Only then a
`jump` kind (one-way door). Fallback: play the pieces as a montage chain ourselves.

---

## Summary for the lead (plain language)

- **Correction to the brief first.** `PSD_Dense_Jumps`, `PSD_Dense_Jumps_Far`, `PSD_Extreme_Sparse_Jumps` and `PSS_Jump` are
  **not what our character uses.** They belong to GASP's *CMC* animation blueprint. Our blueprint (`SandboxCharacter_Mover_ABP`)
  references exactly one motion-matching chooser, `CHT_PoseSearchDatabases_Relaxed`, whose jump databases are
  `PSD_Relaxed_Stand_Jump` / `_WalkAndRun_Jump` / `_Sprint_Jump` / `_Jumps_FromTraversal` and whose landings are
  `PSD_Relaxed_Stand_{Idle,Walk,Run,Sprint}_Lands_{Light,Heavy}`, all on schema `PSS_Relaxed_Jump` - i.e. the **Relaxed** clips,
  not the Neutral ones. The fallback montage chain must use `M_Relaxed_Jump_*`.
- **How GASP picks the jump pieces: a chooser, then motion matching.** The chooser picks *which database* from the pawn's
  movement mode (InAir vs OnGround), last frame's mode, gait, speed and two "just landed (heavy / light)" flags. Inside a jump
  database, motion matching picks start vs fall-loop by matching the pose and the predicted trajectory. Landings are picked on
  the ground, from the "just landed" flags, heavy vs light by landing speed against a threshold in the blueprint. There is no
  state machine in the path we run (GASP's experimental one is switched off in our config).
- **What we feed today cannot produce a jump.** Our character only ever reports "on the ground", "traversing" or "ragdoll";
  it never reports "in the air", never "just landed", never a landing speed, and the velocity it reports on the ground has no
  vertical part. The path predictor also forecasts a flat walk. **Three C++ additions and one Blueprint edit (yours, like the
  P1 edit) are needed** before the spike can even ask the question.
- **The arc itself is easy and can be exact.** Plan the flight time as a whole number of 1/72 s steps, solve the launch
  velocity so the arc lands exactly on the planned point at that step, and place the body from a formula per step (no running
  sum). Two runs give identical numbers; the landing error is zero by construction.
- **Jump cases for a director:** *jump down* off a ledge (today this fails with "no climb-down" - this is the most valuable case
  because it un-blocks every mark after a mantle/climb top), *jump across* a gap. *Jump up onto something low* is **not a jump** -
  your ruled automatic mantle already covers 45-150 cm, and below 45 cm is a step.
- **Recommendation on the one-way door:** do **not** add the word `jump` yet. Jump-down can ship as an automatic, derived
  traversal exactly like your "climb is automatic" ruling - nothing stored, no new vocabulary. The word is only needed when a
  director must *accept* a gap jump where a walk-around exists. Decide the word then, with a passing spike in hand.

---

## 1. How GASP's ABP selects jump start / in-air loop / land

### 1.1 Which machinery runs for our proxy: chooser + motion matching, not a state machine

| Fact | Evidence |
|---|---|
| Our sim mesh runs `SandboxCharacter_Mover_ABP` | `TheatreCharacterProxy.h:10-14` (header comment), doc 77a |
| That ABP references **one** database chooser: `CHT_PoseSearchDatabases_Relaxed` (plus the experimental `CHT_MoverCharacterAnimations_PoseMatch`) | name table of `TheatreLocomotion/Content/Blueprints/SandboxCharacter_Mover_ABP.uasset` (no `_Dense`, `_Sparse`, `_ExtremeSparse` chooser import) |
| `CHT_PoseSearchDatabases_Relaxed`'s context class is `SandboxCharacter_Mover_ABP_C`; `CHT_PoseSearchDatabases_Dense`'s is `SandboxCharacter_CMC_ABP_C` | the two choosers' name tables |
| The experimental state machine ("In Air States", "In Air Loop", "OnStateEntry_InAirLoop", "Transition: to In Air") exists in the ABP but is behind `DDCVar.ExperimentalStateMachine.Enable`, which is **False** in our config | ABP name table; `Engine/Source/Programs/TheatreEditor/Config/DefaultEngine.ini:62` |
| `DDCvar.LocomotionSetupMover = 1`, `DDCVar.DefaultAnimSet = 0` | `DefaultEngine.ini:67-68`. What value 1 selects is **UNVERIFIED** (no tooltip). The spike logs the chosen database, which settles it. |

So the in-air path we must satisfy is **chooser row -> database -> motion-matching search**. The ABP's in-air states are not
on our path (UNVERIFIED only in the sense that the CVar-to-branch wiring is not readable from a name table; the spike's
database read-back proves it).

### 1.2 The chooser's inputs (CHT_PoseSearchDatabases_Relaxed)

Columns (name table): `MovementMode`, `Movement Mode Last Frame` (`MovementMode_LastFrame`), `Stance`, `MovementState`, `Gait`,
`Gait Last Frame`, `Speed 2D`, `Movement Direction` / `_Recent`, `IsStarting`, `IsPivoting`, `ShouldTurnInPlace`,
`ShouldSpinTransition`, **`JustLanded_Heavy`, `JustLanded_Light`**, `JustTraversed`. Enum values present: `E_MovementMode::
NewEnumerator4` (OnGround), **`NewEnumerator5` (InAir)**, `NewEnumerator6` (Sliding) - the numeric mapping is from doc 77a
(`OnGround(0) InAir(1) Sliding(2) Traversing(3) Ragdoll(4) Flying(5)`, measured on the S1-V log).

**There is no time-to-land / trajectory-collision column in the Relaxed chooser.** (The CMC chooser `_Dense` has a
`Time to Land` FloatRangeColumn and `TrajectoryCollision`; ours does not.) The Mover ABP declares a
`PoseSearchTrajectory_WorldCollisionResults` variable and the names `TimeToLand` / `LandSpeed`, but **imports no
`HandleTransformTrajectoryWorldCollisions*` call** - so land *prediction* is not on our path. Even if it were: the engine's
non-gravity-arg variant takes gravity only from an `ACharacter`'s CMC (`PoseSearchTrajectoryLibrary.cpp:857-869`), so on our
`APawn` it would apply no gravity and report `TimeToLand` = the last sample time (`:900`); the function is flagged
`UE_EXPERIMENTAL(5.6, "Solution for CMC based workflow not Mover.")` (`PoseSearchTrajectoryLibrary.h:205,213`).

How the ABP derives the two land flags (ABP name table, Blueprint comments, verbatim):
- "If the character has just landed and the land velocity was greater than the heavy land speed threshold, play heavy land
  animations." / "... less than ... play light land animations." Names: `JustLanded`, `Get_LandVelocity`,
  `Character Properties.LandVelocity.Z`, `HeavyLandSpeedThreshold`.
- "If the movement mode is in the air and the character is moving quickly upward, the character must've just jumped, therefore
  set a very short blend time for the jump animations."
- "If the movement mode is on the ground but the mode last frame was in the air, the character must've just landed, therefore
  set a shorter blend time for the land animations."

So the inputs are **`CharacterProperties.MovementMode`, `.JustLanded`, `.LandVelocity` (its Z), `.Velocity` (its Z, for the
blend time), plus the ABP's own last-frame cache.** All four come from the pawn through `BPI_SandboxCharacter_Pawn::
Get_PropertiesForAnimation` (struct `S_CharacterPropertiesForAnimation`, 19 fields incl. `JustLanded`, `LandVelocity` - doc
77a §1). The threshold's value is **UNVERIFIED** (a CDO default; the spike logs it). Which rows map InAir to which jump DB
(e.g. `MovementMode=InAir & LastFrame=OnGround` -> a start DB vs `InAir & LastFrame=InAir` -> a loop) is **UNVERIFIED** - row
data is not readable from the name table.

GASP's own pawn computes these from its movement mode: `SandboxCharacter_Mover` name table has `Movement Mode Last Frame`,
`JustLanded`, `LandVelocity`, `BP_MovementMode_Falling`, `Foley.Event.Land`. How long `JustLanded` stays true (one frame?
latched?) is **UNVERIFIED** - the spike makes it a parameter.

### 1.3 What sits inside the databases (start vs loop vs land is per DATABASE + per MM search)

| Database (Relaxed, our path) | Clips (name table) |
|---|---|
| `PSD_Relaxed_Stand_Jump` | `M_Relaxed_Jump_F_Start_Stand_{L,R}foot`, `M_Relaxed_Jump_Loop_Fall` |
| `PSD_Relaxed_Stand_WalkAndRun_Jump` | `F_Start_{Walk,Run}_{L,R}foot`, `B_Start_*`, `LL_Start_*`, `RL_Start_*`, **`F_Off_{Walk,Run}_{L,R}foot`** (stepping off a ledge, no take-off), `Loop_Fall` |
| `PSD_Relaxed_Stand_Sprint_Jump` | `F_Start_Sprint_{L,R}foot`, `Loop_Fall` |
| `PSD_Relaxed_Stand_{Idle,Walk,Run,Sprint}_Lands_{Light,Heavy}` | e.g. Walk_Lands_Light: `F_Land_Walk_Light_{L,R}foot`, `B_/LL_/RL_Land_Walk_Light` |

Start and fall-loop share a database, so **start vs loop is decided by the motion-matching cost**, not by a flag. Schema
`PSS_Relaxed_Jump` has channels `PoseSearchFeatureChannel_Trajectory`, `_Position`, `_Velocity` on `foot_l`/`foot_r` with a
`FeetVelZ` normalization group (name table). The engine's default trajectory samples are XY-only
(`PoseSearchFeatureChannel_Trajectory.cpp:24-42`), but this asset's serialized per-sample flags (XY vs full 3D) are **UNVERIFIED**.
Consequence either way: **the predicted trajectory is an input to the start/loop choice**, and our predictor today forecasts
a flat path (section 2.3).

Brief vs reality, for the record: `PSD_Dense_Jumps` (Neutral starts + `F_Land_Run_*` + `Loop_Fall`), `PSD_Dense_Jumps_Far`
(sprint starts), `PSD_Dense_Jumps_FromTraversal` (two vault clips), `PSD_Extreme_Sparse_Jumps`, `PSS_Jump` - all real, all on the
CMC chooser. Not our path.

---

## 2. What the proxy feeds the ABP today, and what is missing for in-air

### 2.1 The seam today

| S_CharacterPropertiesForAnimation pin | Source today | Evidence |
|---|---|---|
| MovementMode | `IsTraversing()` -> Select(OnGround / Traversing); `IsRagdoll()` -> Ragdoll | doc 77a §1 A; `BP_TheatreCharacter` name table has `IsTraversing`, `IsRagdoll`, no in-air getter; `TheatreCharacterProxy.h:58-70` |
| Velocity | `GetAnimVelocity()`: override set -> `AnimOverride.Velocity` (3D); **unset -> `NavDriver->GetPlanarVelocity()` (Z = 0)** | `TheatreCharacterProxy.cpp:1781-1790`; driver zeroes Z: `TheatreNavDriverComponent.cpp:617` |
| GroundLocation | `GetAnimGroundLocation()` | doc 77a §1 C |
| **JustLanded, LandVelocity** | pins exist on the Make-struct (name table: `Just Landed`, `Land Velocity`); **not wired to any getter** (no `CallFunc_*Land*` in the table). Default values UNVERIFIED (presumably false / zero). | `BP_TheatreCharacter` name table |

The driver itself is honest about it: `IsFalling()` returns false and `IsMovingOnGround()` true "BY DESIGN - the ground query snaps
rather than falls" (`TheatreNavDriverComponent.h:277-283`). Its ground probe looks down only `max(AgentHeight, 50)` = 180 cm
(`TheatreNavDriverComponent.cpp:639-646`, `Theatre.Nav.AgentHeightCm` default 180, `TheatreGenAnimBakeCommon.cpp:121`), holds Z
on a miss (`:742-764`), and descends at a fixed 900 cm/s (`Theatre.Nav.GroundSnapDownRateCmS`, `:143-147`, `:773-777`) - a
**glide**, not a fall.

### 2.2 Missing for in-air (the minimum)

1. **C++ seam: an `InAir` override mode** - append `ETheatrePawnModeOverride::InAir` (append, as Ragdoll/GetUp were;
   `TheatreCharacterProxy.h:63-70`) and a `bool IsInAir() const` BlueprintPure getter mirroring `IsTraversing` / `IsRagdoll`
   (game-thread, NOT BlueprintThreadSafe - same reasoning as `:320-345`).
2. **C++ seam: landing facts** - `GetAnimJustLanded()` and `GetAnimLandVelocity()` getters backed by two new fields on
   `FTheatrePawnAnimOverride` (or a small latched landing record), written by the jump owner on touchdown, cleared after
   `landpulse` steps. Unset = false / zero = today's values, so every existing bake is unchanged.
3. **Lead BP edit (content, doc-77a style):** in `Get_PropertiesForAnimation`, Movement Mode gains the InAir branch
   (`IsInAir` -> InAir, chosen BY NAME), `Just Landed` <- `GetAnimJustLanded`, `Land Velocity` <- `GetAnimLandVelocity`. Without
   this edit nothing in section 1 can fire - **the spike's first gate checks the ABP read-back, not the pose.**
4. **C++ trajectory: an arc forecast.** `UTheatreTrajectoryPredictor` forecasts the nav polyline with Z lerped along it
   (`TheatreTrajectoryPredictor.cpp:446`), velocity Z zeroed (`:413`), gravity reported as zero (`:133-147`, `bReportGravity=false`
   `.h:112`), current velocity from `GetVelocityForNavMovement()` (`:180,186`) - which is stale while a root owner has the driver
   ticked off. During a jump it would tell motion matching "walking flat along the old path". Needs a third branch beside the
   standing-action branch (`:226-259`): while a jump owner is active, write the arc's own future samples P(t + i*dt_pred), then
   flat ground past the landing; velocity = the arc's dP/dt. C++ only, no content.
5. **Not needed:** flipping `INavMovementInterface::IsFalling()`. The jump owns the root exactly like the montage consumer
   (driver released, `TheatreRouteMontage.h` `ReleaseDriver` / `HandRootToDriver`); the seam, not the nav interface, is what the ABP
   reads. Changing `IsFalling` would also change `UPathFollowingComponent`'s behaviour for every walk - do not touch it.

---

## 3. A ballistic arc in the driver

### 3.1 What exists (and why it is not the jump)

`TheatreRouteMontage.cpp:744-790` - the P4 BALLISTIC branch: starts only inside a montage HOLD once the clip's track runs out,
takes vz/vh from the last applied step, then per step `T = vh*dt + (vz*dt - 0.5*g*dt^2)` and `vz -= g*dt` with
`GDescentGravityCmS2 = 980` (`TheatreRouteMontage.h:107-108`). It lands **wherever the fall ends** - correct for a clip running
out over a ledge, wrong for a jump that must land on a planned point.

**Reuse verbatim:** `GDescentGravityCmS2`, `GDescentGroundCm` (2 cm grounded threshold), `TraceGroundUnder` (`.cpp:551-574`),
`ClampDescentStep` (contact clamp, `.cpp:885-897`), `UpdateDescentGround` (`.cpp:868-883`), `WriteRootOwnerSeam` (`.cpp:578-590`,
with the new mode), `MoveActorByRootMotion` (`.cpp:597-602`). **Do not reuse** the incremental integrator for the jump.

Two traps in the reused code, both found reading it:
- `TraceGroundUnder` looks down only `max(AgentHeight, 50)` = 180 cm. `UpdateDescentGround` treats a miss as "unknown, not
  airborne" (`.cpp:877-879`). A jump whose feet pass more than 180 cm over the ground (any real drop over 180 cm, or the apex over a
  deep gap) silently reads **not airborne**. The jump owner must trace with its own window (to the planned landing Z minus a
  margin) or not depend on that flag.
- Never hand the root back to the driver before touchdown: the driver would glide the body down at 900 cm/s and report
  OnGround (section 2.1).

### 3.2 The arc (targeted, closed form, step-quantised)

Inputs from the planner: take-off feet point `A` (navmesh / edge), landing feet point `L` (ground Z traced at plan time with
`TheatreGround::TraceStageGround`, the same predicate the driver uses), entry speed `v_in` (the leg's gait speed at take-off),
`g = 980`, `dt = 1/72` (`TheatreMontageSpike.cpp:238`, `GHz = 72.0`).

1. Horizontal distance `d = |L - A|_xy`, drop `dz = L.z - A.z`.
2. Flight time from momentum continuity (no speed pop at take-off): `T0 = d / v_in`. Gap jump: use `T0` and solve the vertical.
   Drop-down (step off, `F_Off_*` clips): vertical launch 0, `T0 = sqrt(-2*dz/g)`, and **L is derived** = `A + dir * v_in * T0`
   (the director's mark is further on; the character walks on from L, like a vault landing).
3. **Quantise:** `N = max(1, round(T0 / dt))`, `T = N*dt`. Then solve exactly:
   `v_h = (L - A)_xy / T`, `v_z = (dz + 0.5*g*T^2) / T`.
4. Per step `k = 1..N`, place the body ABSOLUTELY (no running sum):
   `P_k = A + v_h*(k*dt) + Z*(v_z*(k*dt) - 0.5*g*(k*dt)^2)`; at `k = N` this is `L` to floating-point residue (~1e-12 cm on
   doubles - `FVector` is double in UE5). Apply `P_k - P_{k-1}` through `MoveActorByRootMotion`, or better `SetActorLocation(P_k)`
   so nothing accumulates.
5. Seam each step: `InAir`, `Velocity = (P_k - P_{k-1}) / dt` (3D - the ABP's "moving quickly upward" test reads its Z),
   `GroundLocation` = trace under P_k (fallback: L). On step N: mode cleared (OnGround), `JustLanded = true`,
   `LandVelocity = (P_N - P_{N-1}) / dt`, then hand the root back to the driver at L (`HandRootToDriver`), which finds the ground
   within its +step / -180 cm window and corrects by ~0.
6. **Validity (planner, before any bake):** apex `h = v_z^2 / (2g)` above A (if `v_z > 0`) within a guideline band (UNVERIFIED
   numbers - GASP's clips were authored for Mover's default `JumpUpwardsSpeed = 500` cm/s,
   `CommonLegacyMovementSettings.h:133`, apex ~128 cm, ~1.02 s flat; CMC's default is 420, `CharacterMovementComponent.cpp:679`;
   GASP's asset value is UNVERIFIED); a capsule sweep along a handful of arc samples against stage collision (the driver never
   sweeps - `TheatreNavDriverComponent.h` header "no horizontal collision"); `v_h` within the gait's band. Fail = INVALID with the
   reason, never a silent clamp.
7. **Ground clamp at landing:** keep `ClampDescentStep` as a GUARD only. A clamp > 0 means the plan's ground Z and the live trace
   disagree (a lip, a moved prop); it is logged and counted, and the spike's landing gate requires 0 clamp steps.

**Determinism.** Every quantity is a closed-form function of the plan and the step index; no physics, no Chaos, no ABP feedback
into the root. Two runs execute the same IEEE operations in the same order -> bit-identical root. (The pose is not bit-stable even
without montages, <= 0.063 deg - doc 89 §3; the gate is root-only, as for the vault.)

**Where it plugs in.** Planner side, a jump is a traversal piece like the existing ones in `TheatreGenAnimSolveWorld.cpp`
(`TakeOffUE`, `LandingUE`, `SecondsToHandBack`, `EntrySpeedCmS`, `ExitSpeedCmS` - `:216-230`): fixed duration `T`, fixed
displacement, known exit speed (`|v_h|`). Bake side, a root owner beside `FRootMotionConsumer`: release driver -> N arc steps ->
landing pulse -> hand back. Production placement (a `TheatreRouteJump.{h,cpp}` next to `TheatreRouteMontage`) is a later slice.

---

## 4. The jump cases a director would author, mapped to the mark model

Doc 89 rulings in force: walking is the default; DETECT AND SUGGEST for vault/hurdle (stored = override); CLIMB IS AUTOMATIC for a
mark on top (derived at preview and bake, nothing stored, bake record stores the decision); storage = today's leg event with a
pinned crossing; validity, not edit blocks.

| Case | What the director does | Detection | Mark-model mapping | Today |
|---|---|---|---|---|
| **Jump down** off a ledge (incl. leaving a mantle/climb top) | places the next mark on the ground below | leg's start mark stands >= 45 cm (`GStepUpCm`, `TheatreRouteDetect.h:34`) above the ground the leg must reach, and the navmesh has no walkable way down within the leg | **AUTOMATIC, derived, nothing stored** - same reasoning as the climb ruling: there is no walk-around, the placement is the intent. Card: "Leave by: drop (auto, <h> cm)". Take-off = the edge point on the straight line; landing derived (3.2 step 2); the character walks on to the mark. | **INVALID** "leaving a top is not offered (no climb-down)" - `TheatreGenAnimSolveWorld.cpp:185-197`, tested `TheatreRouteTraversalPlanTest.cpp:297-306` |
| **Jump across** a gap | places the next mark on the far side | straight line between marks crosses ground that drops away (> some depth) and resumes; landing = first walkable point past the gap | No walkable path at all -> **AUTOMATIC** (same reasoning). A walk-around exists -> **SUGGEST** "jump available (<w> cm gap)", walk around until accepted; accepted = a stored leg event (this is the only case that needs a stored word) | path query fails, or the take walks around |
| **Jump up** onto something low | places a mark on top | rise 45-150 cm | **Not a jump.** Ruled automatic mantle (doc 89 "CLIMB IS AUTOMATIC", D4). < 45 cm = a step. A "hop up" variant would compete with the ruled mantle for the same marks - do not add it. | mantle (auto) |

Drop height guideline (two-way default, mine): warn above 275 cm (the climb guideline max, `TheatreRouteDetect.h:37`) - land
speed `sqrt(2*980*275)` ~ 734 cm/s is "heavy" by any reading; never INVALID on height alone. Gap width guideline: derived from
the apex band (3.2 step 6), not a separate number.

---

## 5. The SHORT spike

### 5.1 Shape (mirrors `Theatre.GenAnim.MontageSpike`, `TheatreMontageSpike.cpp:9-12, 33-62, 5643-5660`)

```
Theatre.GenAnim.JumpSpike x0 y0 z0 x1 y1 z1 [gait=walk|run] [gap=150] [plath=60] [platd=300] [platw=150]
     [runs=2] [landpulse=1] [traj=arc|path] [chain=abp|montage] [away=150]
Theatre.GenAnim.JumpSpike.Cancel
```
- ONE jump: a gap jump (it exercises all three pieces - start, loop, land; a step-off would skip the start). Two transient
  platform boxes `plath` high, `gap` apart along x0->x1, attached to the stage actor so they are stage ground (the climb spike's
  `AttachClimbBoxToStage` path); the ground under the gap is 60 cm below - inside every probe window (section 3.1 trap).
- Sequence: spawn on platform A at x0, pre-roll 0.5 s, walk straight at the gait's speed (as the vault spike walks), take off at
  A's edge, N arc steps, land on B at the planned point, walk `away` cm, settle 0.5 s. Writes nothing to USD; CSVs under
  `Saved/TheatreGenAnim/spike/` as the other spikes.
- `traj=path` reproduces today's predictor (diagnostic: does the start/loop choice depend on the forecast?).
- `chain=montage` runs the fallback (5.3) with the identical arc.
- Logs at start: `HeavyLandSpeedThreshold` and `DDCvar.LocomotionSetupMover` read off the live ABP / CVar.

### 5.2 PASS criteria

| Gate | Pass line |
|---|---|
| J-P0 prerequisites | `BP_TheatreCharacter` carries the InAir branch + JustLanded / LandVelocity wires (the lead edit) - checked by J-P1, the run aborts on the first mismatch |
| J-P1 seam | ABP read-back (the S1-V `PAWN-STATE ... ABP READ-BACK` pattern): `CharacterProperties.MovementMode` = InAir on every airborne step and OnGround otherwise, `JustLanded` true on the landing step(s), `LandVelocity.Z` = the written value; **0 mismatches** |
| J-P2 selection | Read `FAnimNode_MotionMatching::GetMotionMatchingState()` (`AnimNode_MotionMatching.h:35`) -> `SearchResult.SelectedAnim` (`PoseSearchResult.h:199`) every step. Sequence must be: an `M_Relaxed_Jump_*_Start_*` within 3 steps of take-off -> (`*_Loop_Fall`, if the flight outlasts the start clip) -> an `M_Relaxed_Jump_*_Land_*` within 3 steps of touchdown -> locomotion. Log the database each pick came from. |
| J-P3 arc determinism | per-step root position, run 1 vs run 2 in one launch AND vs a second launch: max diff <= **0.001 cm** |
| J-P4 landing | feet at step N vs the planned L: <= **1 cm** (expected ~0); **0** contact-clamp steps |
| J-P5 no regression | GenAnim gate md5 a0384c7a byte-identical; vault spike S1V numbers unchanged (only if shared code was touched) |

Recommended order inside the spike: J-P1 first. **If J-P1 fails, the spike says nothing about the ABP** - fix the seam/BP.
If J-P1 passes and J-P2 fails, rerun with `traj=arc` vs `traj=path` before declaring the ABP unusable: the forecast is the
likeliest culprit (section 1.3).

### 5.3 Fallback: play the pieces ourselves (`chain=montage`)

If J-P1 passes and J-P2 still fails with `traj=arc`:
- Build three dynamic montages with `UAnimMontage::CreateSlotAnimationAsDynamicMontage` (`AnimMontage.h:978`) on the slot the
  traversal montages already play through (slot name UNVERIFIED - read it off a traversal montage at runtime):
  start = `M_Relaxed_Jump_F_Start_<Gait>_<foot>`, loop = `M_Relaxed_Jump_Loop_Fall` (looping until the land cue), land =
  `M_Relaxed_Jump_F_Land_<Gait>_<Light|Heavy>_<foot>` (Heavy when `|LandVelocity.Z|` > the ABP's own threshold, read at start).
  Foot = the planted foot at take-off (two-way default: from the locomotion foot phase curve; fixed `Lfoot` for the spike).
- **Root stays on the arc** (consume mode Discard - the clips' root motion is ignored); seam = Traversing (foot placement / WorldZ
  damper off, as for the vault - doc 77a §4) instead of InAir.
- Same J-P3/J-P4 gates; J-P2 becomes "the chain played the three named clips at the planned steps".
- Cost: we own clip choice (gait x foot x heavy/light) and lose motion matching's pose continuity into and out of the jump; it
  is deterministic and independent of the BP edit.

---

## 6. The one-way decision: adding `jump` to the route vocabulary

The door: route files would carry the word `jump` (an event kind beside vault / hurdle / mantle in
`Content/Direction/direction_kinds.json`), and every later reader must accept it forever.

| Option | What | Door |
|---|---|---|
| **A. Derived only, no word (RECOMMENDED now)** | jump-down and no-alternative gap jumps are automatic, derived at preview and bake by the shared detector, nothing stored; the bake record stores the decision (kind "jump", heights, take-off/landing, N) - exactly the climb pattern | two-way: the bake-record field is additive (D3 accepted the pattern) |
| B. `jump` as an event kind | A, plus accept/override storage for gap jumps where a walk-around exists | one-way |
| C. `jump` as a beat | a standing "jump" on a mark | one-way, and contradicts your ruling "never a standing 'vault' beat" - reject |

**Recommendation: A now; B only when you want a director to choose a gap jump over an available walk-around, and only after the
spike passes.** A unblocks the case that is broken today (every mark after a mantle/climb top - the `no climb-down` refusal)
without committing the word. Option C should not be on the table.

Pressure-tested: is A really two-way? Yes - nothing in route files changes; if B is chosen later, A's derived jumps keep working
and B only adds the override path. Is "automatic" safe for drops? It is the same argument you accepted for climbs: a mark placed
below a ledge with no walk-down IS the instruction; the alternative today is INVALID.

---

## Open items (not decided here)

- Lead content edit to `BP_TheatreCharacter::Get_PropertiesForAnimation` (InAir branch, JustLanded, LandVelocity) - precondition
  of the spike. Write a 77a-style pin sheet when the C++ getters exist.
- UNVERIFIED and settled only by the spike: the InAir chooser rows; start vs loop by MM cost; JustLanded latch length;
  `HeavyLandSpeedThreshold` value; what `LocomotionSetupMover = 1` selects; the jump schema's trajectory flags.
- Not in the spike: jump in Route bakes (planner piece + bake owner + record rows), the gap/drop detectors, the tray card text.
