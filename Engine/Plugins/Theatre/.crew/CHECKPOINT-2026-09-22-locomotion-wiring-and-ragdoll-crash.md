# CHECKPOINT 2026-09-22 (evening) — Locomotion wiring complete, blocked on a payload asset crash

Continues `CHECKPOINT-2026-09-22-authored-marks-and-locomotion-route.md`. That one covers the nav
side (authored marks, brake-to-mark, pairwise inversion, `ATheatreCharacterProxy`). This one covers
the content wiring and where it stopped.

**Status: every piece is wired and compiles. NOTHING HAS RUN. The first launch with the full config
crashed before reaching the stage.**

---

## ⚠ DO THIS FIRST, BEFORE ANY `Theatre_Setup.bat` RUN

Back up three assets from `Engine/Plugins/TheatreLocomotion/Content/Blueprints/`:

- `BP_TheatreCharacter.uasset` (new)
- `BPI_SandboxCharacter_Pawn.uasset` (modified — `Get_TrajectoryPredictor` added)
- `SandboxCharacter_Mover_ABP.uasset` (modified — predictor chain replaced)

The instinctive response to "a payload asset is broken" is to re-mirror the payload. `/MIR` deletes
local additions **silently**. All three are hours of work and none is in git.

---

## 1. C++ added this session (built, DLL current)

On `UTheatreNavDriverComponent`:
- `UFUNCTION(BlueprintPure, meta=(BlueprintThreadSafe))` markup on existing getters:
  `GetPlanarVelocity`, `GetGroundLocation`, `GetGroundNormal`, `HasGround`,
  `GetEffectiveAccelerationCmS2`, `GetEffectiveDecelerationCmS2`.
- **`GetInputAcceleration()`** — new. Direction × effective accel × throttle. INTENT, not measured
  outcome; the measured figure is already the frame difference of `GetPlanarVelocity`.
- **`GetOrientationIntent()`** — new, returns **`FRotator`** (yaw only). Written by
  `UpdateOrientation` from `DesiredRotation`, and by the standing turn from `StandingTargetYawDeg`.
  **Seeded in `SetUpdatedComponent`** from the component's actual rotation: `FRotator::ZeroRotator`
  is not "no opinion", it is a real facing (+X), and publishing it before the first move request is
  a visible lie for the whole of an authored start hold.
  This is the getter that earns its place — **during a standing turn velocity is zero while facing
  swings up to 180°**, so an animation layer given only velocity cannot tell a turn from standing.

On `ATheatreCharacterProxy`: `GetNavDriver` / `GetSkeletalMesh` gained `meta=(BlueprintThreadSafe)`.

---

## 2. Content wiring (in the payload dir; authored in a Theatre-aware project, not GAS)

**`BP_TheatreCharacter`** — child of `ATheatreCharacterProxy`, implements
`BPI_SandboxCharacter_Pawn`. `Get_PropertiesForAnimation` fully wired:

| source | fields |
|---|---|
| `Get Actor Transform` / `Get Actor Rotation` (self) | `ActorTransform`, `AimingRotation` |
| NavDriver getters | `Velocity`, `InputAcceleration`, `CurrentMaxAcceleration`, `CurrentMaxDeceleration`, `OrientationIntent`, `GroundNormal`, `GroundLocation` |
| literals | `MovementMode`=OnGround, `Stance`=Stand, `RotationMode`=OrientToMovement, `Gait`=Walk, `MovementDirection`=F |
| left default | `InputState`, `JustLanded`, `LandVelocity`, `SteeringTime`, `BasedMovementDelta` |

`Nav Driver` is the **inherited C++ default subobject**, not a BP variable — no initialisation order
to get wrong. (I raised that as a risk; it was wrong.)

**`BPI_SandboxCharacter_Pawn`** — added `Get_TrajectoryPredictor`, returning **Object Reference**.
Implemented in `BP_TheatreCharacter` as `Get Nav Driver → Get Trajectory Predictor`.

**`SandboxCharacter_Mover_ABP`** — `InitializeMoverPredictor` rewritten:
- `Predictor` variable retyped to the **concrete `TheatreTrajectoryPredictor`**.
- DELETED: `Construct Mover Trajectory Predictor`, `Construct Theatre Trajectory Predictor`,
  `Setup(Target is Mover Trajectory Predictor)`, `SET Mover Sampling Frame Rate 60/1`.
- DELETED: the `Get Component by Class(MoverComponent) → Is Valid` gate. **That gate was the real
  blocker** — our proxy has no MoverComponent, so it was permanently false and every node
  downstream, including `SET Predictor`, would never have executed.
- New chain: `Try Get Pawn Owner → Get_TrajectoryPredictor → Cast To TheatreTrajectoryPredictor →
  SET Predictor`, with `Has Mover` set from the cast result so the two stay consistent.

**Consumer surface is one node**, confirmed by Find: `Update_Trajectory → Pose Search Generate
Trajectory (using Predictor) → In Predictor ← Get Predictor`.

**Sampling numbers, previously recorded as lead-only/unknowable:** history **15 @ 0.033s**,
prediction **15 @ 0.1s** → **1.5 s of lookahead**. Size the nav lookahead against that; at 200 cm/s
it is ~3 m.

---

## 3. Config — I had this WRONG, corrected by the lead

The live file is **`Engine/Source/Programs/TheatreEditor/Config/DefaultTheatre.ini`**, NOT
`bb3/Config/DefaultTheatre.ini`.

`-showprojectpath` is Theatre's own launcher argument for which USD project to open — it is not UE's
`-project`, so bb3 never becomes the config root. The proof is on disk: the logs live at
`Engine/Source/Programs/TheatreEditor/Saved/Logs/`, so that directory is the program's project dir.
bb3's copy is stale and partial (no `PackagesRoot`, no autosave keys).

```ini
[/Script/Theatre.TheatreStageSettings]
SimulationProxyClass=/TheatreLocomotion/Blueprints/BP_TheatreCharacter.BP_TheatreCharacter_C
SimulationAnimBlueprintClass=/TheatreLocomotion/Blueprints/SandboxCharacter_Mover_ABP.SandboxCharacter_Mover_ABP_C
SimulationSkeletalMesh=/TheatreLocomotion/Characters/UEFN_Mannequin/Meshes/SKM_UEFN_Mannequin.SKM_UEFN_Mannequin
```
**`_C` on the class entries is mandatory** — without it the path resolves to the Blueprint asset
rather than the generated class, the property is null, and the drive falls back to the bare C++ proxy.

Note also a stale section in bb3's ini: `[/Script/TheatreEditor.TheatreStageSettings]` — that class
lives in the `Theatre` module, so the section is silently ignored.

---

## 4. ★ THE CRASH — where we stopped

First launch with all three settings set:

```
Assertion failed: bRequiresModelPopulation || DataModel != nullptr || DataModelInterface != nullptr
[AnimSequenceBase.cpp:130]
Invalid Animation Sequence base state, no data model found past upgrade object version.
AnimSequenceBase: /TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Ragdoll/
                  M_ragdoll_poses_injured.M_ragdoll_poses_injured
```
Callstack: `UAnimSequenceBase::PostLoad` ← `UAnimSequence::PostLoad` ← `ConditionalPostLoad` ←
async loading. Crash is at **startup**, ~before the stage opens.

**Cause of the trigger, not of the fault:** `SimulationAnimBlueprintClass` is a `TSubclassOf` on a
`UDeveloperSettings`, so it resolves at **config load**. That pulls the ABP's whole hard-reference
graph — including the ragdoll branch — into a load path Theatre.exe had never exercised.

### Ruled out by measurement
- **Not truncated**: the asset is 404 KB, in line with `M_ragdoll_poses_OnGround` (350 KB) and
  `M_ragdoll_poses_rolling` (357 KB). **Zero** `.uasset` files under 2 KB anywhere in the payload.
- **Not a missing compression plugin**: `ACLPlugin` is in `TheatreEditor.Target.cs` `EnablePlugins`.
- **Not an engine version mismatch**: fork is **5.8.2**, GAS `EngineAssociation` is **5.8**.

### Still open
Whether the asset loads in the regular UnrealEditor. Both are the same engine build, so if it opens
there and not in Theatre.exe, the difference is **plugin scope in the TheatreEditor target** and that
is a different fix from a bad asset.

---

## 5. ★ THE TEST TO RUN NEXT — a bisect

**Unset `SimulationAnimBlueprintClass`. Keep `SimulationProxyClass` and `SimulationSkeletalMesh`.
Run Test A.**

Expected: a Manny in reference pose sliding along the path. That is the point — it separates "our
plumbing works" from "the locomotion payload loads", and answers three things that have **never been
tested**:

1. Does the drive spawn `BP_TheatreCharacter` rather than falling back? (Absence of the
   `SimulationProxyClass is NOT` warning is the only positive signal — there is no log line that
   confirms the class resolved. **Worth adding one before guessing.**)
2. Does `MakeCharacter` attach the mesh?
3. **Does everything measured today still hold with an `APawn` proxy instead of `ATheatreActor`?**
   Every measured run so far used `ATheatreActor`. Not one `ATheatreCharacterProxy` has ever existed
   at runtime.

Then, separately: open `M_ragdoll_poses_injured` in the authoring editor. If it opens, **resave** —
that writes a valid data model and is the standard fix for this assert. If it asserts there too, the
asset is bad in the payload and needs re-pulling from the NAS source (after the backup above).

---

## 6. Design decisions taken this stretch

- **`Predictor` is typed to the concrete `TheatreTrajectoryPredictor`, not the interface.**
  `IPoseSearchTrajectoryPredictorInterface` is `UINTERFACE(..., Experimental)`, so the editor hides
  it from pin-type pickers. The concrete type works because UE auto-converts a concrete class that
  implements the interface into a `TScriptInterface` pin.
  **Cost, accepted deliberately:** the ABP now hard-references the Theatre C++ module, so it can no
  longer be opened in GAS. That cost was already paid — authoring had already moved to a
  Theatre-aware project. The GAS copy and this copy have **forked**; the payload cut is now a one-way
  export rather than a sync.
- **Never construct the predictor in the ABP.** `GetTrajectoryPredictor()` creates it *and* calls
  `Setup(this)`, binding it to the driver. An ABP-constructed one is non-null and produces an empty
  trajectory — nothing errors, motion matching just silently has no future to match against.

---

## 7. My errors this stretch, recorded so the pattern is visible

Three facts I asserted from the uasset name-table reconstruction turned out wrong on contact:

1. The interface is `IPoseSearchTrajectoryPredictor**Interface**` — I dropped the suffix.
2. **"An `Object Reference` pin converts into the `TScriptInterface` pin"** — false. UE converts from
   a *concrete class that implements the interface*, not from base `UObject`. I read `_CastInput` in
   the name table as evidence of the former. This cost a round trip.
3. The config file location (§3).

**The name-table technique locates things; it does not verify their types or semantics.** Anything
load-bearing taken from it needs checking against the header or the editor before it is built on.

---

## 8. Still open after this

1. The crash, and then the actual animation run.
2. Copy-out of the three assets + `0.9.1` payload cut, `Theatre_Tools/locomotion.version` bump.
3. `TheatreCharacterTake` — priority once animation is verified (see the earlier checkpoint §4).
4. Absolute cross-track profile still lies on doubling-back routes, unguarded.
5. Interpenetration on inverting formations (18.7 cm vs a 68 cm agent); the new pairwise detector
   emits the pair and crossing arc the timed-yield fix needs.
