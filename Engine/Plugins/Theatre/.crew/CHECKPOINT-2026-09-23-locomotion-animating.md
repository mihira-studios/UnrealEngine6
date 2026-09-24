# CHECKPOINT 2026-09-23 — Manny animates on the nav drive; stop/start quirks fixed (unbuilt)

Continues `CHECKPOINT-2026-09-22-locomotion-wiring-and-ragdoll-crash.md`. **That file's crash
diagnosis is WRONG — see §1. Do not resave or re-pull `M_ragdoll_poses_injured`.**

**Status: three characters spawn as `BP_TheatreCharacter`, stand on the ground, face their travel
direction and walk under the locomotion ABP (all lead-verified). The last batch of changes (§5–§7)
is written but NOT BUILT.**

Lead owns builds and visual QA. Every item below marked *verified* was checked by the lead in the
running editor; everything else is code-only.

---

## ⚠ Still true from yesterday

- The three hand-edited assets in `Engine/Plugins/TheatreLocomotion/Content/Blueprints/`
  (`BP_TheatreCharacter`, `BPI_SandboxCharacter_Pawn`, `SandboxCharacter_Mover_ABP`) are **not in
  git and not backed up**. A `Theatre_Setup.bat` `/MIR` deletes them silently. They now WORK — back
  them up before anything touches the payload.
- All of this session's C++ and yesterday's is **uncommitted** on `TTR-561-Character-Animation`.

---

## 1. The crash — real cause: unmounted plugins, NOT a bad asset (*verified fixed*)

`AnimSequenceBase.cpp:130 "no data model found past upgrade object version"` hit on
`M_ragdoll_poses_injured` yesterday and `M_Relaxed_Run_Pose_Lean_Base` in today's bisect. Two different
assets, same assert. The log line two above the assert names it:

```
VerifyImport: Failed to find script package for import object 'Package /Script/AnimationData'
```

`AnimationData` (and most of the rest) is `EnabledByDefault: true`, but `TheatreEditor.uproject` sets
`DisableEnginePluginsByDefault`, so it is compiled and **never mounted**. Same trap as the July
Program-target episode. The bisect (ABP unset) hit it through the mesh/BP's own anim references.

**Method, reusable:** every `/Script/<Module>` string across all 3054 payload `.uasset`/`.umap` files →
owning `.uplugin` → minus the `Mounting Engine plugin` lines in the log. 11 unmounted:

`AnimationData, PropertyAccessNode, Metasound, IKRig, ControlRigSpline, FullBodyIK, PhysicsControl,
RigLogic, ChaosCloth, EngineCameras, GameplayInteractions`

Added as a third `EnablePlugins` block in `Engine/Source/Programs/TheatreEditor/Source/TheatreEditor.Target.cs`,
with the derivation written into the comment. The existing "already compiled in" comment was also
corrected: compiled ≠ mounted. **Re-derive the list when a new payload is cut** — a crash only names
the first asset it trips on. Possibly over-inclusive (a name-table string is not proof of a load-time
import); over-enabling is a two-way door, under-enabling costs a build per crash.

## 2. Mesh floated at mid-box (*verified fixed*)

Proxy root = box collider, origin at its CENTRE. Mesh origin = feet. `MakeCharacter` snapped the mesh
to the root with no Z offset. And the formation spawn calls `MakeCharacter` BEFORE sizing the box, so
a one-shot offset would have baked in UBoxComponent's default 32cm half-height.

Fix: `ATheatreCharacterProxy::SetAgentExtent(Radius, HalfHeight)` sizes the box AND re-seats the mesh
at `-HalfHeight`; `MakeCharacter` also re-seats. Order-independent. Both call sites
(`TheatreNavGroup.cpp`, `TheatreNavDrive.cpp`) switched to it.
Not touched: `TheatreWaypointTake.cpp:171` sizes an `ATheatreActor` directly — `TheatreCharacterTake` scope.

## 3. Walked 90° sideways (*verified fixed*)

The mesh's static -90° yaw was already right (reference pose faced the path). The predictor reported
facing in the ROOT frame, deliberately excluding the rig yaw. Pose search compares facings in the
MESH frame — both engine predictors say so (`PoseSearchTrajectoryLibrary.cpp:113-120`,
`MoverPoseSearchTrajectoryPredictor.cpp:142`). Doc 40's DR-4 VOID was right that facing is Theatre's
to define, wrong about the frame.

Fix: `TheatreTrajectoryPredictorPrivate::GetMeshFrameOffset` (reads the mesh's relative yaw and Z off
the owner) applied ONCE at the output to every sample; integration stays in root space. Also fixed the
POSITION frame: engine reports the mesh location (feet), ours reported the collider centre — a
~AgentHeight/2 gap between pose history and prediction that §2 had just introduced. No mesh → identity.

## 4. Speeds are ALREADY different

Pacing (arrive-together) gave 200 / 176 / 154 cm/s on the last run. They all read as a fast walk
because the slowest is above a normal human walk (~130–140).

---

## 5. UNBUILT — walk cycle on the spot during a start hold

Agent [0] (red) has an authored start action: +102.7° turn, then 2.0s hold. It walked in place through it.
- `GetInputAcceleration()` reported intent while the driver refused it (PathFollowing keeps calling
  `RequestPathMove` through a hold; after arrival the last request just goes stale). Now zero during a
  standing action and when the request is stale — the same two gates `ApplyPlanarMotion` uses.
- The predictor forecast walking along the still-valid path. Now: during a standing action it forecasts
  standing still, and during a turn it forecasts the rotation at `StandingTurnRateDegS` toward
  `GetStandingTargetYawDeg()` (so motion matching can pick turn-in-place).
- NOT done: forecasting departure near the end of a hold. The start anim may begin a beat late.

## 6. UNBUILT — slide / warp at the goal (two layers)

**Layer 1 — the goal had no ramp.** Only via marks had the brake ramp; the goal was left to the
integrator's 4000 cm/s² (5cm stop). Log: all three at ~180 cm/s into the goal, stop in one frame.
- The goal now gets the via-mark ramp (arrival 0, floor 10 cm/s so it can never park outside the
  follower's reach test).
- `SetApproachStop` publishes the next rest point (next authored mark or the goal) EVERY frame, so the
  predictor — ~1.5s / ~3m lookahead — sees the stop coming and forecasts the ramp and stops there.
- One ramp definition: `UTheatreNavDriverComponent::ComputeApproachSpeedCap`, used by the drive and the
  predictor.

**Layer 2 — measured after layer 1 was built (lead video 2026-09-23 18:35).** Per-tick trace:
```
[0] 3.33 … 1.20 1.09 0.97 | 0.00     (cm/tick @60Hz; ramp measured at 414 vs 400 cm/s² configured)
[1] 2.94 … 1.12 1.01      | 0.00
[2] 2.57 … 1.26 1.15      | 0.00
```
The ramp works but is TRUNCATED: A5's 5cm reach test ends the move ~4cm out at ~58 cm/s, then a
one-frame stop. MARK 3.3 / 3.6 / 4.8cm = the reach-ball edge.
- New `TickSettleToStop`: after the follower stops steering, continue the SAME ramp toward the rest
  point and land on it. Only within 15cm (an aborted mid-path move still stops dead), only ever
  decelerates, never steps past. Does NOT contradict the A5 hard-stop rationale (that was about
  travel PAST the mark); ApplyPlanarMotion's comment amended.
- `BeginStandingAction` no longer stops dead if within settle range; the hold/turn waits for the glide.
- No `UpdateOrientation` during the glide (mark can sit off the travel line).
- Drive END waits for the glide, so the MARK line measures the landed position.

**Expected after build:** MARK lines near 0cm (from 3–5). If still warping WITH near-zero MARK, the
motion is continuous and the residual is ABP-side (stop selection / blend) — needs frames.

**Reading the trace OBJ:** it's a ribbon (4 verts/segment, zero-length segments skipped) followed by
one marker square per traced tick. Per-tick positions = centres of the LAST `4 × samples` vertices.

## 7. UNBUILT — per-character speeds

`Theatre.Nav.Group.AgentSpeedsCmS "90,130,170"` — roster order (`[n]` in the log), read at drive start,
no rebuild. Set ⇒ arrive-together pacing OFF for that run (pacing would rescale the asked-for speeds),
logged per character. `Theatre.Nav.DriverSpeedCmS > 0` still overrides everyone (warned). Gait is a
literal `Walk` in the BP, so the extremes will show where the walk database runs out (foot slide slow,
over-stride fast) — that bound is the useful result.

---

## 8. Build checklist (for the lead)

1. Red at start: idle + turn in place through the 2s hold, then walks.
2. All three at the goal: visible ~50cm slow-down, stop anim, no warp.
3. Log: `MARK (feet, 2D)` near 0cm; no new `reached by STALL`; drive END ~0.15s later than before.
4. `Theatre.Nav.Group.AgentSpeedsCmS "90,130,170"`, re-run: three visibly different gaits, per-char
   `speed:` lines in the log.

## 9. Files touched this session

- `Engine/Source/Programs/TheatreEditor/Source/TheatreEditor.Target.cs` — 11 plugins (§1)
- `Engine/Source/Programs/TheatreEditor/Config/DefaultTheatre.ini` — `SimulationAnimBlueprintClass` commented out for the bisect, **re-enabled by the lead**
- `Source/Theatre/Public/Actors/TheatreCharacterProxy.h`, `Private/Actors/TheatreCharacterProxy.cpp` — §2
- `Source/Theatre/Private/Animation/TheatreTrajectoryPredictor.cpp` — §3, §5, §6
- `Source/Theatre/Public/Components/TheatreNavDriverComponent.h`, `Private/Components/TheatreNavDriverComponent.cpp` — §5, §6
- `Source/Theatre/Private/Blocking/TheatreNavGroup.cpp` — §2 call site, §6, §7
- `Source/Theatre/Private/Blocking/TheatreNavDrive.cpp` — §2 call site

## 10. Still open

1. Build + verify §5–§7.
2. Hold departure not forecast (§5).
3. No positive log line confirming which proxy class actually spawned (raised twice, not added).
4. Back up the three assets; `0.9.1` payload cut; `locomotion.version` bump.
5. `TheatreCharacterTake` — lead's stated priority once animation is verified. `TheatreTimeline.cpp:391`
   `TActorIterator<ATheatreActor>` is blind to the proxy.
6. Carried: cross-track profile lies on doubling-back routes; interpenetration on inverting formations.
7. Correct yesterday's checkpoint §4/§5 (bad-asset diagnosis) if it is going to be re-read.

---

## 11. ADDENDUM 2026-09-24 — §5–§7 WERE built and run (DLL 19:18, run 19:25); log-verified

The "UNBUILT" status above was stale when written. Run: speeds `100,130,350`, [0] start `2.0 arrow 113
turnfirst`, [1] goal `0 arrow 180`, [2] goal `3.0`. From the log + trace OBJs (not visual):

- **§6 settle glide WORKS.** MARK 0.0cm ×3 (was 3.3/3.6/4.8). [0]/[1] per-tick: 1.67 … 0.51 0.38 0.25 | 0.00 —
  a clean ramp to rest. Drive END 38.89s, no STALL, no timeout.
- **§7 WORKS.** Per-char `speed:` lines, pacing OFF.
- **§5 start hold:** [0] held on the mark 2.86s (0.86s turn +102.7° + 2.0s hold). Walk-in-place is visual-only — unconfirmed.
- **NEW BUG, FIXED (unbuilt): ramp chatter above ~200 cm/s.** [2] at 350 into its goal: 112/95/**149**/62/100/35/63 cm/s
  on consecutive ticks. 95.5 + 0.802×4000/60 = 149.0 exactly ⇒ on alternate ticks the approach cap was OFF. Cause:
  `TheatreNavGroup.cpp` switched the cap on only when dist < CURRENT speed's v²/2a; PathFollowing's throttle
  (brakeDist 15.3cm > 5cm reach ball) pulled speed under the cap → gate flipped → bang-bang. Fix: cap applied every
  frame on both goal and via branches (it's a sqrt ceiling, above cruise when far). The predictor already did this.
  **Left alone, deliberately:** at >200 cm/s the live speed is cap × PathFollowing throttle in the last v²/8000 cm —
  a steeper tail than the pure ramp. The predictor models the same product, so they agree; cosmetic only.
- **NEW FINDING, NOT FIXED: 5 GASP DataDrivenCVars are undefined in Theatre.** Every ABP tick warns
  `Failed to find console variable` for `DDCVar.FootPlacementMode`, `DDCVar.LocomotionSetupMover`,
  `DDCVar.ThreadSafeAnimationUpdate.Enable`, `DDCvar.MMDatabaseLOD`, `DDCvar.OffsetRootBone.TranslationRadius`.
  They're `[/Script/Engine.DataDrivenConsoleVariableSettings] +CVarsArray=` entries in the GASP PROJECT's
  DefaultEngine.ini; the payload is content-only, so they never came across and all read 0/false. ThreadSafe=false
  contradicts DR-2; OffsetRootBone radius 0 plausibly affects foot slide. **Needs the sample's real values** — do not guess.
  Full list of 24 DDCVar names across the payload was extracted from name tables (most are sandbox/debug-only).
- **DDCVar — RESOLVED (untested) 2026-09-24.** Lead supplied `C:\Unreal Projects\GameAnimationSample\Config\DefaultEngine.ini`;
  all 27 `+CVarsArray` entries copied verbatim into `Engine/Source/Programs/TheatreEditor/Config/DefaultEngine.ini`.
  Correction: GASP's `OffsetRootBone.TranslationRadius` IS 0 — the foot-slide hypothesis above was wrong. Real deltas vs
  the 0/false Theatre was reading: `ThreadSafeAnimationUpdate.Enable=True`, `LocomotionSetupMover=1`, `FootPlacementMode=1`.
  Verify: zero `Failed to find console variable` lines in the next log. If they persist, the settings CDO isn't being
  created in Theatre.exe (it skips EditorInit) — check that before anything else.
