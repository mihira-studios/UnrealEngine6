// Copyright 2026 Mihira Visual Labs

// =====================================================================================
// SPIKE SP2 - ragdoll fall + get-up (.crew/design/71, section S2 + R71-3b; RULED 65-R8 gate). LEAD-RUN. Writes nothing to
// USD: the proxy and the test cube are transient actors; the only files are per-trial CSVs under Saved/TheatreGenAnim/spike/.
//
//   Theatre.GenAnim.RagdollSpike x y z [trials=asis,flag] [steps=72] [cubeup=600] [cubeside=300]
//        trials: comma list of asis | flag | manual (run in the order given; default asis,flag)
//   Theatre.GenAnim.RagdollSpike.Cancel
//
// x y z = FEET of the standing proxy (z = the ground there), UE cm, on clear ground with clear air above x, y+cubeside.
//
// PHASE 1 ONLY - THE PRECONDITION PROBES (doc 71 S2 "log before anything else"). Phase 2 (R-a..R-d) is NOT built. The UE 5.8
// source predicts the kill shot fires (see SOURCE PREDICTION below); building the fall / rest / re-seat / pose-search get-up
// on top of it would be building on sand. This command exists to MEASURE that prediction (and to be the regression for
// whatever fix the lead picks), not to run S2.
//
// SOURCE PREDICTION (UE 5.8, read, not observed):
//   * UWorld::bShouldSimulatePhysics only decides whether the world's Start/EndPhysics tick functions are REGISTERED, and in
//     an editor build `bShouldSimulatePhysics || bEnableTraceCollision` does (PhysLevel.cpp:145-150). It never reaches the
//     solver's time step.
//   * FPhysScene_Chaos::OnStartFrame (PhysScene_Chaos.cpp:2279-2290): `if (IsOwningWorldEditor() && GetSolver()) { ...
//     if (!GetSolver()->IsStandaloneSolver()) UseDeltaTime = 0.0f; }` - IsOwningWorldEditor is "the world's context is
//     EWorldType::Editor" (:632-651). Theatre's world is GEditor's editor world context. So every frame the scene's solver
//     is advanced with dt = 0: bodies set to simulate stay where they are (the ragdoll FREEZES), flag or no flag.
//   * The obvious no-engine-edit escape, SetStandaloneSolver(true), is NOT one: a standalone solver skips spawning its own
//     advance tasks (PhysicsSolverBase.cpp:649-653) - nothing would step at all. Not probed (it would also stall the editor
//     world's scene queries for the run).
//
// TRIALS. Each trial = spawn proxy + cube on the fixed-step gate, 0.5 s pre-roll, then at record step 0 ARM: the cube
// (/Engine/BasicShapes/Cube, 30 cm, profile PhysicsActor) starts simulating `cubeup` cm above the ground `cubeside` cm to the
// side, and the proxy's SIM mesh (UEFN) goes ragdoll: profile Ragdoll, every body simulating at blend weight 1,
// the proxy's own Collider box set NoCollision so the bodies do not start inside it. Then `steps` fixed steps are recorded.
//   asis   - the world as it is.
//   flag   - UWorld::bShouldSimulatePhysics = true for this trial, restored at its end and on EVERY exit path (S2-P6).
//            Expected: identical to asis (the flag cannot reach the dt).
//   manual - EXPERIMENTAL, opt-in, NOT in the first block. The no-engine-edit bypass: from the editor-world scene's own
//            OnPhysSceneStep broadcast (inside OnStartFrame, right after it zeroed the dt and BEFORE its own dispatch loop),
//            the harness calls the scene solver's AdvanceAndDispatch_External(1/72) once per armed step and waits for it, so
//            the scene's EndFrame sync (TG_EndPhysics) pulls the result. While armed it steps EVERY dynamic body in the editor
//            world, not just ours. Refused when the project ticks physics async (fixed async dt; different semantics).
//
//   prod=1 - (2026-10-11) the PRODUCTION API instead of the spike's own arming: ARM calls ATheatreCharacterProxy::StartRagdoll
//            (ComponentTransformIsKinematic + Ragdoll profile + simulate + FTheatreEditorPhysicsStepper + the proxy's
//            TG_PostPhysics blend/flip pose ticks ahead of VisibleManny), DISARM calls StopRagdoll. No manual stepping, no
//            forceblend, no cvar in this mode. Requires trials=manual (the trial label for "physics steps"); refused with
//            forceblend / gasp / detach / noanim (they touch state the proxy now owns). The cube still free-falls as the dt
//            reference - the stepper steps every dynamic body. Adds PRODTRACE one-liners and the VISIBLE probe (Manny vs
//            the bodies, same-frame test). The old trials are untouched for comparison.
//
//   SP2 FALL-ON-COMMAND (2026-10-11, prod=1 only; doc 78 §8 step 4 minus the chooser / get-up, which are blocked on Q1):
//   trigger=now (default)  - ARM at record step 0, exactly as before (the passing block is unchanged by this slice).
//   trigger=N              - stand idle N steps after the pre-roll, then ARM (a plain step-index trigger).
//   trigger=notify [montage=<object path>] - at step 0 the harness plays the montage on the SIM mesh (Montage_PlayWithBlendSettings
//            with the asset's own blend-in, the montage spike's PLAY path), freezes the driver and becomes the montage consumer
//            (ConsumeRootMotion -> ConvertLocalRootMotionToWorld -> actor, the montage spike's `live` mode; pawn seam Traversing).
//            The trigger time is READ OFF THE ASSET: the single UAnimMontage::Notifies entry whose notify class is (or derives from)
//            BP_AnimNotify_TriggerRagdoll_C - matched by class NAME (Blueprint-only class; its own Received_Notify casts to GASP's
//            character and does nothing here, doc 78 T5) - plus its StopActiveMontages / MontageBlendOut / Ragdoll_InjuryState by
//            reflection. At the first fixed step whose montage position is >= that time, ARM = StartRagdoll(trigger), which runs
//            GASP's order (stop montages if asked -> profile + simulate -> seam Ragdoll). That step becomes record step 0, so every
//            probe below (cube, S2-P1 window, POSE, VISIBLE-FIT) is measured from the trigger, as before. Refused: an attacker
//            montage (name ends _A; doc 78 Q9 = victims only), zero or more than one trigger notify, a trigger notify on a segment's
//            sequence rather than the montage. Default montage: AM_M_relaxed_ragdoll_shove_stand_F_V (shove from the front,
//            victim; one of the four shoves gate S2-P5' names, standing start).
//            After the trigger the harness keeps draining (and discarding) the extracted root motion: the ragdoll owns the root.
//   New lines: TRIGGER (asset notify read), MONTAGE (per pre-trigger step), SEAM (the ABP's CharacterProperties.MovementMode read
//   back: Traversing during the montage, Ragdoll while ragdolling - doc 78 §4.4), FOLLOW (collider vs pelvis body), REST, RESTORE
//   CHECK (every proxy field StartRagdoll touches, before Start vs after Stop - S2-P6, logged on EVERY disarm: trial end, Cancel,
//   abort), DETERMINISM (one line: final pelvis body location + rotation + rest step; compared against the previous run's line
//   from Saved/TheatreGenAnim/spike/ragdollspike-determinism-<config hash>.txt under the RULED 0.5 cm / 1 deg tolerance).
//   Theatre.GenAnim.RagdollSpike.KillProxy - destroys the proxy mid-run (the "proxy destroyed mid-ragdoll" exit path); the run
//   then aborts and logs what the stepper holds. A stage (re)open on any AUsdStageActor mid-run aborts the run too.
//
//   SP2 GET-UP (2026-10-12, prod=1 only; doc 78 §2.8). getup=1: on the step the proxy reports AT REST (or hits the 6 s cap), in the
//   same frame (this post-actor tick runs after the TG_PostPhysics blend + flip), ATheatreCharacterProxy::ExitRagdollToGetUp: pose
//   snapshot 'Ragdoll' + OverridePoseHistoryFromOwningMesh('PoseHistory') -> GASP's CHT_GetUpMontages (MovementMode OnGround,
//   RollingGetup = GASP's COM rule, PoseHistory) -> Montage_Play at MontageStartTime -> StopRagdoll -> seam GetUp. The harness is then
//   the get-up montage's consumer (root motion applied live, as before the trigger; seam GetUp with the applied velocity + a live
//   ground trace) until the montage instance is gone -> EndGetUp -> 36 idle steps -> trial end. One attempt per trial: a refusal is
//   logged and the ragdoll runs on. Options (prod=1): getupyaw=gasp|frozen|off (default gasp with getup=1, else off; 'pelvis' = gasp),
//   getuprest=doc71|gasp (default doc71). New lines: GETUP EXIT, GETUP e+1..e+3, RAGDOLL RESTORE CHECK (exit path: get-up hand-off),
//   RAGDOLL GETUP / GETUP CONTINUITY / GETUP SEAM / GETUP END CHECK / GETUP DETERMINISM. The yaw rule is GASP's
//   Get_RagdollTargetOrientation as read by an agent from the compiled Blueprint bytecode - doc 78 Q1 stays open until the lead
//   accepts that read; every get-up line says so.
//
// WHAT EACH PROBE LINE ANSWERS
//   RAGDOLL PROBE (a) WORLD   - world type (UWorld + its world context), bShouldSimulatePhysics, bEnableTraceCollision, whether
//                               the world's Start/EndPhysics tick functions are registered, scene + solver present, solver
//                               standalone / paused / fixed-dt, gravity, P.Chaos.Simulation.Enable. Static: logged at the
//                               command, before anything spawns.
//   RAGDOLL PROBE (a) SETTINGS - UPhysicsSettings that can change the dt (min/max physics dt, substepping, async + its fixed
//                               dt). Any of these != the defaults is the "physics, but the wrong dt" suspect list.
//   RAGDOLL PROBE (b) [trial] - per mesh (SIM UEFN / VISIBLE Manny): physics asset, its body + constraint counts, bodies the
//                               component actually created (valid), collision enabled + profile, physics state, tick group +
//                               prerequisites; then the same after ARM (bodies simulating). Also whether the Ragdoll profile
//                               exists. Answers "is there anything to simulate on each mesh".
//   RAGDOLL PROBE (c) [trial] - the dt the editor-world scene's solver was handed on EVERY world tick (OnPhysSceneStep's
//                               argument = OnStartFrame's UseDeltaTime, after the editor override): callbacks per tick, how
//                               many at 0, at 1/72, other, min/max. Pre-roll and armed steps separately. Plus the manual
//                               advances (manual trial).
//   RAGDOLL PROBE CUBE [trial] - free fall measured vs predicted. Chaos integrates v += g dt; x += v dt, so N steps of dt from
//                               rest drop g dt^2 N(N+1)/2 (1/72 s, N 72: 496.8 cm). Inferred dt = sqrt(2 drop / (g N(N+1))).
//   RAGDOLL PROBE RAGDOLL [trial] - SIM pelvis drop over the window (S2-P1 preview: >= 50 cm within 1.0 s of the trigger)
//                               and the VISIBLE Manny pelvis drop next to it (does the retarget follow a simulating source).
//   RAGDOLL PROBE VERDICT [trial] - one of:
//      NO PHYSICS (dt 0)         - every scene dt was 0 and nothing moved: the editor-world override. Phase 2 blocked.
//      NO PHYSICS (no step)      - no scene callback at all: the physics tick functions do not run in this world.
//      SOLVER STEPS, BODY STILL  - dt > 0 reached the solver but the cube did not fall: a setup problem, not the world.
//      PHYSICS, RIGHT DT         - all dts 1/72 and the cube within GRightDtTolerance of the prediction.
//      PHYSICS, WRONG DT         - it moves, but not at 1/72 (inferred dt + the scene dts say what it used).
//   === RagdollSpike PROBE END ... PHASE 2 GATE: OPEN | BLOCKED === - OPEN only when some trial is PHYSICS, RIGHT DT.
//
// MESH CHOICE (decided, for Phase 2; logged at BEGIN): the SIM mesh (SKM_UEFN_Mannequin, PA_UEFN_Mannequin) simulates; the
// VISIBLE SKM_Manny keeps retargeting it. Evidence: GASP's PSS_Ragdoll schema is on SK_UEFN_Mannequin; the get-up's pose
// history is overridden from the ANIM INSTANCE'S OWN mesh (UPoseSearchLibrary::OverridePoseHistoryFromOwningMesh reads that
// mesh's component-space pose, PoseSearchLibrary.cpp:1023-1069) - i.e. the sim mesh must hold the ragdoll pose or the get-up
// is searched against a standing pose; GASP's own retargeted BP_Manny ticks its mesh in TG_PostPhysics behind its parent
// (name table: TG_PostPhysics, AddTickPrerequisiteComponent, GetAttachParent), which is what lets a retarget copy the
// post-physics source pose; doc 77c puts VisibleManny in Post Physics. The probe's RAGDOLL line checks the follow.
//
// Every exit path (finish, Cancel, abort, stall, world cleanup, editor exit) restores: the fixed step, the world flag, the
// scene delegate, the bodies' simulate flags + collision (then the actors are destroyed).
//
// Throwaway. Delete once doc 66 section 7 / the S2 decision has consumed the answer.
// =====================================================================================

#include "Blocking/TheatreRagdollSpike.h"

#include "Blocking/TheatreGenAnimBakeCommon.h"

#include "Actors/TheatreCharacterProxy.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Animation/AnimClassInterface.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimNode_StateMachine.h"
#include "Animation/AnimNotifies/AnimNotify.h"
#include "Animation/AnimStateMachineTypes.h"
#include "Async/TaskGraphInterfaces.h"
#include "Components/BoxComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "DrawDebugHelpers.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Physics/TheatreEditorPhysicsStepper.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/BodySetup.h"
#include "TheatreGround.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "TheatreStageSettings.h"
#include "USDStageActor.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreRagdollSpike, Log, All);

namespace TheatreRagdollSpike
{
	using namespace TheatreGenAnimBakeCommon;

	// Mirrors of the montage spike / TheatreShotSimCommon.h values (that header is baker-private). Nothing here enters a fingerprint.
	static constexpr double GHz = 72.0;                 // fps 24 x k 3 (D16(11))
	static constexpr double GPreRollSeconds = 0.5;
	static constexpr double GStallWallSeconds = 15.0;
	static constexpr double GWallTimeoutSeconds = 300.0;
	static constexpr int32 GSpawnGateMaxFrames = 30;
	static constexpr double GDtTolerance = 1e-6;        // FOffDtCounter's own tolerance (s)
	// "Nothing moved": the cube must drop less than this over the window. At 1/72 it drops ~500 cm; 0.5 cm corresponds to an
	// effective dt of ~1e-3 s over 72 steps, far below any real step, far above float noise on a resting body.
	static constexpr double GNoMotionCm = 0.5;
	// "Right dt": the cube within this fraction of the 1/72 prediction. Free fall has no contact; the default linear damping
	// (0.01 /s) costs < 0.5 % over 1 s. 2 % keeps a margin over that without admitting a different dt (a 1/60 step is +44 %).
	static constexpr double GRightDtTolerance = 0.02;
	// doc 71 S2-P1 (Architect proposal): pelvis drop within 1.0 s of the trigger.
	static constexpr double GS2P1DropCm = 50.0;
	static constexpr double GS2P1WindowSeconds = 1.0;

	static const TCHAR* GCubePath = TEXT("/Engine/BasicShapes/Cube.Cube");
	static const FName GRagdollProfile(TEXT("Ragdoll"));
	static const FName GPhysicsActorProfile(TEXT("PhysicsActor"));
	// NAME_None + bIncludeSelf = EVERY body (ForEachBodyBelow's all-bodies branch, SkeletalMeshComponentPhysics.cpp:2253-2261) - doc 71's
	// "all bodies below the root", without depending on whether the physics asset has a body on 'root' (it normally does not).
	static const FName GAllBodies = NAME_None;
	static const FName GPelvisBone(TEXT("pelvis"));
	// Same preload the montage spike does before every spawn (ABP_GenericRetarget's async LoadAsset then lands inside the pre-roll).
	static const TCHAR* GRetargeterPath = TEXT("/TheatreLocomotion/Characters/UE5_Mannequins/Rigs/RTG_UEFN_to_UE5_Mannequin.RTG_UEFN_to_UE5_Mannequin");

	// trigger=notify (doc 78 §2.5). The class is Blueprint-only: matched by generated-class NAME up the class chain.
	static const TCHAR* GTriggerNotifyClass = TEXT("BP_AnimNotify_TriggerRagdoll_C");
	// Chosen 2026-10-11 from the 32 tagged montages (byte grep of the name tables for BP_AnimNotify_TriggerRagdoll): shove from the
	// FRONT, VICTIM, from a standing start - matches the spike's standing proxy, and is one of the four shoves gate S2-P5' names.
	static const TCHAR* GDefaultRagdollMontage = TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Interactions/Shoves/AM_M_relaxed_ragdoll_shove_stand_F_V.AM_M_relaxed_ragdoll_shove_stand_F_V");
	// A trigger the montage never reaches within its notify time + this much is an abort, not a silent stand-still.
	static constexpr double GTriggerWaitSlackSeconds = 1.0;
	// RULED 2026-10-11 (lead: "yes to 0.5 cm / 1°"): the ragdoll's final pelvis across two launches.
	static constexpr double GDeterminismCm = 0.5;
	static constexpr double GDeterminismDeg = 1.0;
	// SP2 GET-UP (2026-10-12). Idle steps recorded after the get-up montage is gone (the "back to OnGround / idle" check), then the trial ends.
	static constexpr int32 GGetUpHoldSteps = 36;
	// PROPOSED gates (measure first, the lead rules - doc 78 Q10 style). SNAPSHOT HOLD: the ABP enters 'Blend Out Pose' (the 'Ragdoll'
	// snapshot) with a 0.0 s crossfade (read off SandboxCharacter_Mover_ABP's transition node), so the SIM pelvis in COMPONENT space should
	// not move between the exit step and the next. S2-P4 (doc 78 §6): the visible pelvis per step on the exit step and the next 3.
	static constexpr double GGetUpSnapshotHoldCm = 0.5;
	static constexpr double GS2P4StepCm = 5.0;
	static const TCHAR* GGetUpYawTag = TEXT("YAW RULE: GASP Get_RagdollTargetOrientation as read from compiled bytecode by an agent - doc 78 Q1 open until the lead accepts the read");

	enum class ETrigger : uint8 { Step, Notify };

	enum class ETrial : uint8 { AsIs, Flag, Manual };

	static const TCHAR* TrialName(ETrial T)
	{
		switch (T)
		{
		case ETrial::AsIs:   return TEXT("asis");
		case ETrial::Flag:   return TEXT("flag");
		case ETrial::Manual: return TEXT("manual");
		}
		return TEXT("?");
	}

	/** Scene dts seen by OnPhysSceneStep, one bucket per world tick (drained at the post-actor tick). */
	struct FDtStats
	{
		int32 Calls = 0;
		int32 AtZero = 0;
		int32 AtFixed = 0;
		int32 Other = 0;
		double Min = TNumericLimits<double>::Max();
		double Max = 0.0;
		double Sum = 0.0;

		void Add(double Dt, double Fixed)
		{
			++Calls;
			Sum += Dt;
			Min = FMath::Min(Min, Dt);
			Max = FMath::Max(Max, Dt);
			if (FMath::Abs(Dt) <= GDtTolerance)
			{
				++AtZero;
			}
			else if (FMath::Abs(Dt - Fixed) <= GDtTolerance)
			{
				++AtFixed;
			}
			else
			{
				++Other;
			}
		}

		void Merge(const FDtStats& O)
		{
			Calls += O.Calls;
			AtZero += O.AtZero;
			AtFixed += O.AtFixed;
			Other += O.Other;
			Sum += O.Sum;
			if (O.Calls > 0)
			{
				Min = FMath::Min(Min, O.Min);
				Max = FMath::Max(Max, O.Max);
			}
		}

		FString Text() const
		{
			return Calls == 0
				? FString(TEXT("NO callbacks"))
				: FString::Printf(TEXT("%d callback(s): %d at 0, %d at 1/72, %d other (min %.7f max %.7f sum %.6f s)"), Calls, AtZero, AtFixed, Other, Min, Max, Sum);
		}
	};

	struct FStepRec
	{
		int32 Step = 0;
		FDtStats Dts;
		int32 ManualAdvances = 0;
		double CubeZ = 0.0;
		double CubeBodyZ = 0.0;
		bool bCubeSim = false;
		FVector SimPelvis = FVector::ZeroVector;
		FVector VisPelvis = FVector::ZeroVector;
		int32 SimBodiesSimulating = 0;
		// ENERGY (2026-10-10, after the ragdoll launched itself ~90 cm up): over the SIM mesh's simulating bodies.
		double MaxBodySpeed = 0.0;   // cm/s
		FName MaxSpeedBone = NAME_None;
		double MinBodyZ = 0.0;       // lowest body-bounds Z
		FName MinZBone = NAME_None;
		// POSE vs PHYSICS (2026-10-10): the pelvis BONE (what renders and what the retarget copies) vs the pelvis BODY.
		FVector SimPelvisBody = FVector::ZeroVector;
		// COMPONENT (2026-10-10, after noanim): the SIM mesh component's own world transform + the pelvis in component space.
		// A bone-vs-body gap with a STILL component means the component-space pose is wrong; a MOVING component means
		// something re-places the component while the bodies simulate.
		FVector SimCompLoc = FVector::ZeroVector;
		FRotator SimCompRot = FRotator::ZeroRotator;
		FVector PelvisCS = FVector::ZeroVector;
		// prod=1 (2026-10-11): the proxy's pose-path flips this world tick (expected 1 per armed step; 0 = the path did not run).
		int32 PoseFlips = 0;
		// Fall-on-command (2026-10-11): pelvis body rotation (determinism), the collider's planar distance from the pelvis body after
		// this tick's follow (0 when the follow ran), and the ABP's own copy of MovementMode (display name) at this post-tick.
		FQuat SimPelvisBodyRot = FQuat::Identity;
		double FollowXYErr = 0.0;
		FVector ColliderLoc = FVector::ZeroVector;
		FString AbpMode;
		// SP2 GET-UP (2026-10-12): the phase of this record, the actor (root) and the SIM pelvis BONE's world rotation (continuity).
		bool bRagdolling = false;
		bool bGetUp = false;
		FVector ActorLoc = FVector::ZeroVector;
		double ActorYaw = 0.0;
		FQuat SimPelvisRot = FQuat::Identity;
	};

	/**
	 * S2-P6: every proxy field StartRagdoll touches, read through public API. Captured just before StartRagdoll and just after
	 * StopRagdoll; any difference is a restore gap. The actor's location is NOT in it (the follow moves it by design).
	 */
	struct FRestoreSnap
	{
		bool bValid = false;
		int32 ColliderCollision = -1;
		FName SimProfile = NAME_None;
		int32 SimCollision = -1;
		int32 SimObjectType = -1;
		FCollisionResponseContainer SimResponses;
		int32 TransformMode = -1;
		FString SimParent;
		FName SimSocket = NAME_None;
		FTransform SimRelative = FTransform::Identity;
		FString SimPrereqs;
		FString VisPrereqs;
		int32 DriverTick = -1;
		int32 PhysicsState = -1;
		int32 Bodies = -1;
		int32 Simulating = -1;
		int32 CompSimulate = -1;
		float MaxBlendWeight = 0.0f;
		int32 SeamMode = -1;
		int32 IsRagdoll = -1;
		int32 StepperEngaged = -1;
		int32 StepperUsers = -1;
	};

	struct FTrialResult
	{
		ETrial Kind = ETrial::AsIs;
		bool bRan = false;
		FString Verdict = TEXT("NOT RUN");
		bool bRightDt = false;
	};

	struct FState
	{
		bool bActive = false;
		TWeakObjectPtr<UWorld> World;
		FVector Feet = FVector::ZeroVector;
		double Dt = 1.0 / GHz;
		int32 PreRollSteps = 36;
		int32 Steps = 72;
		double CubeUpCm = 600.0;
		double CubeSideCm = 300.0;
		bool bFreezeDriver = false;          // freeze=1: the nav driver stops ticking at ARM (restored at DISARM)
		double ArmUpCm = 0.0;                // armup=N: the proxy is lifted N cm at ARM, before the bodies simulate
		TWeakObjectPtr<UActorComponent> FrozenDriver;
		bool bNoAnim = false;                // noanim=1: the SIM mesh stops evaluating animation at ARM (restored at DISARM)
		bool bNoAnimTouched = false;
		bool bPrevPauseAnims = false;
		bool bPrevNoSkeletonUpdate = false;
		bool bForceBlend = false;            // forceblend=1: Theatre calls the engine's physics->bones blend every armed step
		bool bDrawBodies = false;            // drawbodies=1: a debug box per physics BODY every step (the bodies, not the bones)
		bool bShowSim = false;               // showsim=1: the hidden SIM (UEFN) mesh is made VISIBLE at ARM (lead, 2026-10-10)
		bool bHideVis = false;               // hidevis=1: the VISIBLE Manny is hidden at ARM, so the UEFN mesh is seen alone
		bool bVisTouched = false;
		bool bGaspStyle = false;             // gasp=1: GASP's setup - Ragdoll profile from spawn, component-level SetSimulatePhysics at ARM
		bool bDetach = false;                // detach=1: the SIM mesh is detached from its parent at ARM (restored at DISARM)
		bool bProd = false;                  // prod=1: ARM/DISARM through ATheatreCharacterProxy::StartRagdoll/StopRagdoll (production path)
		int64 ProdStepCountSeen = 0;         // prod: FTheatreEditorPhysicsStepper::GetStepCount() at the last post-actor tick
		int32 ProdFlipsSeen = 0;             // prod: the proxy's pose-flip count at the last post-actor tick
		TWeakObjectPtr<USceneComponent> DetachedFrom;
		FTransform DetachedRel = FTransform::Identity;

		// Fall-on-command (prod=1). Config:
		ETrigger Trigger = ETrigger::Step;
		int32 TriggerStep = 0;               // trigger=now (0) | trigger=N
		FString MontagePath;                 // trigger=notify
		// Read off the asset at the command (before anything is engaged):
		TStrongObjectPtr<UAnimMontage> Montage;
		FTheatreRagdollTrigger TriggerInfo;  // notify class, time, StopActiveMontages, MontageBlendOut, injury state
		bool bMontageRootMotion = false;
		// Per trial:
		int32 ArmedAtStep = INDEX_NONE;      // post-pre-roll world step of ARM (record step 0); INDEX_NONE until the trigger
		bool bMontagePlayed = false;
		int32 MontagePlayStep = INDEX_NONE;
		/** The previous montage step's SIM pelvis (world), for the MONTAGE line's velocity. */
		FVector PrevMontagePelvis = FVector::ZeroVector;
		bool bHavePrevMontagePelvis = false;
		bool bSeamTraversing = false;        // the harness (montage consumer) wrote the Traversing seam
		FVector LastAppliedDelta = FVector::ZeroVector;
		double MontageAppliedCm = 0.0;
		double DiscardedRootCm = 0.0;        // root motion drained after the trigger (the ragdoll owns the root)
		int32 DiscardedRootSteps = 0;
		int32 TravChecked = 0, TravMismatch = 0;
		bool bTravLogged = false;
		int32 RagChecked = 0, RagMismatch = 0, RagFirstOk = INDEX_NONE;
		bool bRagLogged = false;
		FRestoreSnap PreStart;
		bool bRestoreChecked = false;
		FString RestoreVerdict = TEXT("not run");
		TArray<TPair<TWeakObjectPtr<AUsdStageActor>, FDelegateHandle>> StageHooks;

		// SP2 GET-UP (2026-10-12, prod=1). Config:
		bool bGetUp = false;                                               // getup=1
		ETheatreRagdollYawRule YawRule = ETheatreRagdollYawRule::Off;      // getupyaw= (default gasp with getup=1, else off)
		bool bYawRuleGiven = false;
		ETheatreRagdollRestRule RestRule = ETheatreRagdollRestRule::Doc71; // getuprest=
		// Per trial:
		bool bGetUpExited = false;           // the exit was attempted (once per trial)
		bool bGetUpActive = false;           // the get-up montage plays and the harness consumes its root motion
		bool bGetUpDone = false;
		bool bGetUpRefused = false;
		int32 GetUpExitStep = INDEX_NONE;    // record step of the exit = the snapshot frame (its record is the last ragdoll record)
		int32 GetUpEndStep = INDEX_NONE;
		int32 GetUpBlendOutStep = INDEX_NONE;
		FTheatreGetUpResult GetUp;
		TStrongObjectPtr<UAnimMontage> GetUpMontage;
		double GetUpAppliedCm = 0.0;
		double GetUpAppliedYawDeg = 0.0;
		int32 GetUpChecked = 0, GetUpMismatch = 0;
		bool bGetUpSeamLogged = false;
		FString GetUpEndVerdict = TEXT("not run");
		FString GetUpSmText;
		int32 IdleChecked = 0, IdleMismatch = 0;

		TArray<ETrial> Trials;
		TArray<FTrialResult> Results;
		int32 TrialIdx = 0;
		TArray<TWeakObjectPtr<UPrimitiveComponent>> GroundIgnored;
		FString Stamp;

		// World flag (S2-P6): touched only by the flag trial; restored at its end and in Finish.
		bool bFlagTouched = false;
		bool bPrevShouldSimulatePhysics = false;

		// Scene hook (whole run).
		FPhysScene_Chaos* Scene = nullptr;   // the editor world's scene, captured at Start; validated against World every use
		FDelegateHandle SceneStepHandle;
		FDtStats PendingDts;                 // filled by OnPhysSceneStep, drained at the post-actor tick
		int32 PendingManual = 0;
		int32 NonGameThreadCalls = 0;

		// Per trial.
		TWeakObjectPtr<ATheatreCharacterProxy> Actor;
		TWeakObjectPtr<AStaticMeshActor> Cube;
		bool bArmed = false;
		bool bManualStep = false;            // the current trial is `manual`
		FName SimPrevProfile = NAME_None;
		ECollisionEnabled::Type SimPrevCollision = ECollisionEnabled::NoCollision;
		ECollisionEnabled::Type ColliderPrevCollision = ECollisionEnabled::NoCollision;
		bool bSimCollisionTouched = false;
		bool bColliderTouched = false;
		int32 WorldTicks = 0;
		FDtStats PreRollDts;
		TArray<FStepRec> Recs;
		bool bPendingSpawn = false;
		int32 SpawnWaitFrames = 0;
		bool bTrialDone = false;
		FString PendingAbort;
		FOffDtCounter OffDt;
		double StartWall = 0.0;
		double LastTickWall = 0.0;

		FDelegateHandle PostTickHandle;
		FDelegateHandle CleanupHandle;
		FDelegateHandle ExitHandle;
		FTSTicker::FDelegateHandle TickerHandle;
	};
	static FState G;
	static FFixedStepClock GClock;
	static int32 GPrevParallelBlend = INDEX_NONE; // forceblend: a.ParallelBlendPhysics before the run (outside G: survives G = Cfg)

	bool IsRunning() { return G.bActive; }

	// -----------------------------------------------------------------------------------------------------------------
	// Small helpers
	// -----------------------------------------------------------------------------------------------------------------

	// Copied from TheatreMontageSpike.cpp (static there): V3, TouchesSq01, SpikeDir.
	static FString V3(const FVector& V) { return FString::Printf(TEXT("(%.3f,%.3f,%.3f)"), V.X, V.Y, V.Z); }

	static bool TouchesSq01(const FString& Path)
	{
		TArray<FString> Parts;
		Path.Replace(TEXT("\\"), TEXT("/")).ParseIntoArray(Parts, TEXT("/"), true);
		for (const FString& Part : Parts)
		{
			if (Part.Equals(TEXT("sq01"), ESearchCase::IgnoreCase) || Part.StartsWith(TEXT("sq01_"), ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}

	static FString SpikeDir() { return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TheatreGenAnim"), TEXT("spike")); }

	static const TCHAR* RL() { return G.Trials.IsValidIndex(G.TrialIdx) ? TrialName(G.Trials[G.TrialIdx]) : TEXT("?"); }

	static const TCHAR* SpikeYawRuleName(ETheatreRagdollYawRule R)
	{
		switch (R)
		{
		case ETheatreRagdollYawRule::Off:    return TEXT("off");
		case ETheatreRagdollYawRule::Gasp:   return TEXT("gasp");
		case ETheatreRagdollYawRule::Frozen: return TEXT("frozen");
		}
		return TEXT("?");
	}

	static const TCHAR* SpikeRestRuleName(ETheatreRagdollRestRule R) { return R == ETheatreRagdollRestRule::Gasp ? TEXT("gasp") : TEXT("doc71"); }

	/** Appended to the determinism keys only when a get-up option is set, so the existing references (R1 / R4) keep their keys. */
	static FString RulesKeySuffix()
	{
		return (!G.bGetUp && G.YawRule == ETheatreRagdollYawRule::Off && G.RestRule == ETheatreRagdollRestRule::Doc71)
			? FString()
			: FString::Printf(TEXT(" getup=%d yaw=%s rest=%s"), G.bGetUp ? 1 : 0, SpikeYawRuleName(G.YawRule), SpikeRestRuleName(G.RestRule));
	}

	/** The FOLLOW line's yaw clause: the old text, unchanged, when the rule is off. */
	static FString FollowYawText(const FTheatreRagdollStats& St)
	{
		return G.YawRule == ETheatreRagdollYawRule::Off
			? FString(TEXT("yaw untouched (doc 78 Q1)"))
			: FString::Printf(TEXT("yaw rule %s: frozen %d, rolling %d, torso %d, missing-body %d steps; largest one-step turn %.2f deg, last yaw %.2f deg (%s)"),
				SpikeYawRuleName(G.YawRule), St.YawFrozenSteps, St.YawRollingSteps, St.YawTorsoSteps, St.YawMissingBodySteps, St.MaxYawStepDeg, St.LastYawDeg, GGetUpYawTag);
	}

	static FString WorldTypeText(int32 T)
	{
		switch (T)
		{
		case EWorldType::None:          return TEXT("None");
		case EWorldType::Game:          return TEXT("Game");
		case EWorldType::Editor:        return TEXT("Editor");
		case EWorldType::PIE:           return TEXT("PIE");
		case EWorldType::EditorPreview: return TEXT("EditorPreview");
		case EWorldType::GamePreview:   return TEXT("GamePreview");
		case EWorldType::GameRPC:       return TEXT("GameRPC");
		case EWorldType::Inactive:      return TEXT("Inactive");
		}
		return FString::Printf(TEXT("%d"), T);
	}

	/** FPhysScene_Chaos::IsOwningWorldEditor is private; this is its rule (PhysScene_Chaos.cpp:632-651), read from the contexts. */
	static int32 ContextWorldType(const UWorld* World)
	{
		if (GEngine && World)
		{
			for (const FWorldContext& C : GEngine->GetWorldContexts())
			{
				if (C.World() == World)
				{
					return static_cast<int32>(C.WorldType);
				}
			}
		}
		return -1;
	}

	/** The editor world's scene, only while it is still the scene we hooked (a world cleanup ends the run first anyway). */
	static FPhysScene_Chaos* LiveScene()
	{
		UWorld* World = G.World.Get();
		return (World && G.Scene && World->GetPhysicsScene() == G.Scene) ? G.Scene : nullptr;
	}

	static FString TickText(const UActorComponent* C)
	{
		if (!C)
		{
			return TEXT("<none>");
		}
		FString Pre;
		for (const FTickPrerequisite& P : C->PrimaryComponentTick.GetPrerequisites())
		{
			Pre += FString::Printf(TEXT(" %s"), *GetNameSafe(P.PrerequisiteObject.Get()));
		}
		const UEnum* E = StaticEnum<ETickingGroup>();
		return FString::Printf(TEXT("tick group %s, prerequisites [%s ]"),
			E ? *E->GetNameStringByValue(static_cast<int64>(C->PrimaryComponentTick.TickGroup.GetValue())) : TEXT("?"), *Pre);
	}

	static int32 CountSimulating(const USkeletalMeshComponent* C)
	{
		int32 N = 0;
		if (C)
		{
			for (const FBodyInstance* B : C->Bodies)
			{
				N += (B && B->IsInstanceSimulatingPhysics()) ? 1 : 0;
			}
		}
		return N;
	}

	/** (b) one mesh: physics asset + counts, created bodies, collision, physics state, tick order. */
	static FString MeshPhysicsText(const USkeletalMeshComponent* C)
	{
		if (!C)
		{
			return TEXT("<none>");
		}
		const UPhysicsAsset* PA = C->GetPhysicsAsset();
		int32 Valid = 0;
		for (const FBodyInstance* B : C->Bodies)
		{
			Valid += (B && B->IsValidBodyInstance()) ? 1 : 0;
		}
		const UEnum* CE = StaticEnum<ECollisionEnabled::Type>();
		return FString::Printf(TEXT("%s mesh %s | physics asset %s (%d bodies, %d constraints) | component bodies %d (valid %d, simulating %d) | collision %s profile '%s' | physics state %d | %s"),
			*C->GetName(), *GetPathNameSafe(C->GetSkeletalMeshAsset()), *GetPathNameSafe(PA),
			PA ? PA->SkeletalBodySetups.Num() : 0, PA ? PA->ConstraintSetup.Num() : 0,
			C->Bodies.Num(), Valid, CountSimulating(C),
			CE ? *CE->GetNameStringByValue(static_cast<int64>(C->GetCollisionEnabled())) : TEXT("?"), *C->GetCollisionProfileName().ToString(),
			C->IsPhysicsStateCreated() ? 1 : 0, *TickText(C));
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Fall-on-command helpers (2026-10-11)
	// -----------------------------------------------------------------------------------------------------------------

	/** Copied from TheatreMontageSpike.cpp (static there): UAnimInstance::RootMotionMode is private with no getter. -1 = unreadable. */
	static int32 ReadRootMotionMode(const UAnimInstance* Anim)
	{
		static const FByteProperty* Prop = CastField<FByteProperty>(UAnimInstance::StaticClass()->FindPropertyByName(TEXT("RootMotionMode")));
		return (Prop && Anim) ? static_cast<int32>(Prop->GetPropertyValue_InContainer(Anim)) : -1;
	}

	/** Copied from TheatreMontageSpike.cpp (static there): every state machine with its current state, resolved by machine NAME. */
	static FString StateMachineText(const UAnimInstance* Anim)
	{
		const IAnimClassInterface* Aci = Anim ? IAnimClassInterface::GetFromClass(Anim->GetClass()) : nullptr;
		if (!Aci)
		{
			return TEXT(" <no anim class>");
		}
		FString Out;
		for (const FBakedAnimationStateMachine& M : Aci->GetBakedStateMachines())
		{
			// NOT Anim->GetCurrentStateName(index): its index is the class's anim-node property index, not the baked array's.
			const FAnimNode_StateMachine* Node = Anim->GetStateMachineInstanceFromName(M.MachineName);
			Out += FString::Printf(TEXT(" SM[%s]=%s"), *M.MachineName.ToString(), Node ? *Node->GetCurrentStateName().ToString() : TEXT("<no instance>"));
		}
		return Out.IsEmpty() ? FString(TEXT(" <no state machines>")) : Out;
	}

	/**
	 * The ABP's own copy of the pawn's MovementMode (SandboxCharacter_Mover_ABP: CharacterProperties, filled from
	 * Get_PropertiesForAnimation in Update_PropertiesFromCharacter on the game thread - the montage spike's ReadAbpPawnCopy).
	 * OutDisplay = the entry's display name ("Ragdoll"); OutFull adds the internal name + value for the log.
	 */
	static bool ReadAbpMovementMode(const UAnimInstance* Anim, FString& OutDisplay, FString& OutFull)
	{
		OutDisplay = TEXT("<absent>");
		OutFull = OutDisplay;
		const FStructProperty* SP = Anim ? FindFProperty<FStructProperty>(Anim->GetClass(), TEXT("CharacterProperties")) : nullptr;
		if (!SP || !SP->Struct)
		{
			return false;
		}
		const void* StructPtr = SP->ContainerPtrToValuePtr<void>(const_cast<UAnimInstance*>(Anim));
		for (TFieldIterator<FProperty> It(SP->Struct); It; ++It)
		{
			if (!It->GetName().StartsWith(TEXT("MovementMode_"), ESearchCase::CaseSensitive))
			{
				continue;
			}
			const void* P = It->ContainerPtrToValuePtr<void>(const_cast<void*>(StructPtr));
			const UEnum* E = nullptr;
			int64 V = 0;
			if (const FEnumProperty* EP = CastField<FEnumProperty>(*It))
			{
				E = EP->GetEnum();
				V = EP->GetUnderlyingProperty()->GetSignedIntPropertyValue(P);
			}
			else if (const FByteProperty* BP = CastField<FByteProperty>(*It))
			{
				E = BP->Enum;
				V = BP->GetPropertyValue(P);
			}
			OutDisplay = E ? E->GetDisplayNameTextByValue(V).ToString() : FString::Printf(TEXT("%lld"), V);
			OutFull = E ? FString::Printf(TEXT("%s(%s=%lld)"), *OutDisplay, *E->GetNameStringByValue(V), V) : OutDisplay;
			return true;
		}
		return false;
	}

	static FString PrereqText(const FTickFunction& T)
	{
		FString Out;
		for (const FTickPrerequisite& P : T.GetPrerequisites())
		{
			Out += FString::Printf(TEXT(" %s"), *GetNameSafe(P.PrerequisiteObject.Get()));
		}
		return Out;
	}

	static FRestoreSnap CaptureRestore(ATheatreCharacterProxy* Actor)
	{
		FRestoreSnap S;
		USkeletalMeshComponent* Sim = Actor ? Actor->GetSimMesh() : nullptr;
		if (!Sim)
		{
			return S;
		}
		S.bValid = true;
		S.ColliderCollision = Actor->GetCollider() ? static_cast<int32>(Actor->GetCollider()->GetCollisionEnabled()) : -1;
		S.SimProfile = Sim->GetCollisionProfileName();
		S.SimCollision = static_cast<int32>(Sim->GetCollisionEnabled());
		S.SimObjectType = static_cast<int32>(Sim->GetCollisionObjectType());
		S.SimResponses = Sim->GetCollisionResponseToChannels();
		S.TransformMode = static_cast<int32>(Sim->PhysicsTransformUpdateMode.GetValue());
		S.SimParent = GetNameSafe(Sim->GetAttachParent());
		S.SimSocket = Sim->GetAttachSocketName();
		S.SimRelative = Sim->GetRelativeTransform();
		S.SimPrereqs = PrereqText(Sim->PrimaryComponentTick);
		const USkeletalMeshComponent* Vis = Actor->GetVisibleMesh();
		S.VisPrereqs = (Vis && Vis != Sim) ? PrereqText(Vis->PrimaryComponentTick) : FString(TEXT("-"));
		S.DriverTick = Actor->GetNavDriver() ? (Actor->GetNavDriver()->IsComponentTickEnabled() ? 1 : 0) : -1;
		S.PhysicsState = Sim->IsPhysicsStateCreated() ? 1 : 0;
		S.Bodies = Sim->Bodies.Num();
		S.Simulating = CountSimulating(Sim);
		S.CompSimulate = Sim->BodyInstance.bSimulatePhysics ? 1 : 0;
		for (const FBodyInstance* B : Sim->Bodies)
		{
			S.MaxBlendWeight = (B && B->IsValidBodyInstance()) ? FMath::Max(S.MaxBlendWeight, B->PhysicsBlendWeight) : S.MaxBlendWeight;
		}
		S.SeamMode = static_cast<int32>(Actor->GetAnimStateOverride().Mode);
		S.IsRagdoll = Actor->IsRagdoll() ? 1 : 0;
		S.StepperEngaged = FTheatreEditorPhysicsStepper::IsEngaged() ? 1 : 0;
		S.StepperUsers = FTheatreEditorPhysicsStepper::NumUsers();
		return S;
	}

	/** "PASS (n fields)" or "FAIL: field before -> after; ...". */
	static FString CompareRestore(const FRestoreSnap& A, const FRestoreSnap& B, bool& bOutPass, int32 ExpectedSeamB = -1)
	{
		// ExpectedSeamB >= 0 (the get-up): the seam is compared against that value instead of the pre-Start one - the get-up owns it.
		TArray<FString> Bad;
		int32 N = 0;
		auto I = [&](const TCHAR* Name, int32 X, int32 Y) { ++N; if (X != Y) { Bad.Add(FString::Printf(TEXT("%s %d -> %d"), Name, X, Y)); } };
		auto S = [&](const TCHAR* Name, const FString& X, const FString& Y) { ++N; if (X != Y) { Bad.Add(FString::Printf(TEXT("%s [%s] -> [%s]"), Name, *X, *Y)); } };
		I(TEXT("collider collision"), A.ColliderCollision, B.ColliderCollision);
		S(TEXT("sim profile"), A.SimProfile.ToString(), B.SimProfile.ToString());
		I(TEXT("sim collision"), A.SimCollision, B.SimCollision);
		I(TEXT("sim object type"), A.SimObjectType, B.SimObjectType);
		++N;
		if (!(A.SimResponses == B.SimResponses)) { Bad.Add(TEXT("sim channel responses differ")); }
		I(TEXT("physics transform mode"), A.TransformMode, B.TransformMode);
		S(TEXT("sim attach parent"), A.SimParent, B.SimParent);
		S(TEXT("sim attach socket"), A.SimSocket.ToString(), B.SimSocket.ToString());
		++N;
		if (!A.SimRelative.Equals(B.SimRelative, 1e-4)) { Bad.Add(FString::Printf(TEXT("sim relative %s -> %s"), *A.SimRelative.ToHumanReadableString(), *B.SimRelative.ToHumanReadableString())); }
		S(TEXT("sim tick prerequisites"), A.SimPrereqs, B.SimPrereqs);
		S(TEXT("VisibleManny tick prerequisites"), A.VisPrereqs, B.VisPrereqs);
		I(TEXT("nav driver tick"), A.DriverTick, B.DriverTick);
		I(TEXT("sim physics state"), A.PhysicsState, B.PhysicsState);
		I(TEXT("sim bodies"), A.Bodies, B.Bodies);
		I(TEXT("simulating bodies"), A.Simulating, B.Simulating);
		I(TEXT("component simulate flag"), A.CompSimulate, B.CompSimulate);
		++N;
		if (!FMath::IsNearlyEqual(A.MaxBlendWeight, B.MaxBlendWeight)) { Bad.Add(FString::Printf(TEXT("max body blend weight %.3f -> %.3f"), A.MaxBlendWeight, B.MaxBlendWeight)); }
		I(ExpectedSeamB >= 0 ? TEXT("seam mode (vs the get-up's expected value)") : TEXT("seam mode"), ExpectedSeamB >= 0 ? ExpectedSeamB : A.SeamMode, B.SeamMode);
		I(TEXT("IsRagdoll"), A.IsRagdoll, B.IsRagdoll);
		I(TEXT("stepper engaged"), A.StepperEngaged, B.StepperEngaged);
		I(TEXT("stepper users"), A.StepperUsers, B.StepperUsers);
		bOutPass = Bad.Num() == 0;
		return bOutPass ? FString::Printf(TEXT("PASS (%d fields identical)"), N) : FString::Printf(TEXT("FAIL (%d of %d): %s"), Bad.Num(), N, *FString::Join(Bad, TEXT("; ")));
	}

	/** True iff C is (or derives from) the Blueprint class named Name (generated-class name, e.g. BP_..._C). */
	static bool ClassChainNamed(const UClass* C, const TCHAR* Name)
	{
		for (; C; C = C->GetSuperClass())
		{
			if (C->GetName() == Name)
			{
				return true;
			}
		}
		return false;
	}

	/**
	 * doc 78 §2.5: the trigger notify, read off the montage ASSET. Exactly one TriggerRagdoll notify on the montage's own track is
	 * accepted; zero, several, or one on a segment's sequence (time mapping not supported here) are refusals. Its instance
	 * properties are read by reflection by their Blueprint variable names (name table: StopActiveMontages, MontageBlendOut,
	 * Ragdoll_InjuryState); a missing one is a Warning and GASP's default is used, never a guess at a different field.
	 */
	static bool ReadTriggerNotify(UAnimMontage* M, FTheatreRagdollTrigger& Out, FString& OutError)
	{
		TArray<const FAnimNotifyEvent*> Found;
		for (const FAnimNotifyEvent& Ev : M->Notifies)
		{
			if (Ev.Notify && ClassChainNamed(Ev.Notify->GetClass(), GTriggerNotifyClass))
			{
				Found.Add(&Ev);
			}
		}
		int32 OnSegments = 0;
		for (const FSlotAnimationTrack& Slot : M->SlotAnimTracks)
		{
			for (const FAnimSegment& Seg : Slot.AnimTrack.AnimSegments)
			{
				if (const UAnimSequenceBase* Seq = Seg.GetAnimReference())
				{
					for (const FAnimNotifyEvent& Ev : Seq->Notifies)
					{
						OnSegments += (Ev.Notify && ClassChainNamed(Ev.Notify->GetClass(), GTriggerNotifyClass)) ? 1 : 0;
					}
				}
			}
		}
		if (Found.Num() != 1 || OnSegments > 0)
		{
			OutError = FString::Printf(TEXT("%s carries %d %s notify(ies) on the montage track and %d on its segments' sequences - exactly one, on the montage, is supported (doc 78 §2.5: more than one = refuse loudly)"),
				*M->GetName(), Found.Num(), GTriggerNotifyClass, OnSegments);
			return false;
		}
		const FAnimNotifyEvent& Ev = *Found[0];
		UObject* N = Ev.Notify;
		Out = FTheatreRagdollTrigger();
		Out.SourceNotifyClass = N->GetClass()->GetFName();
		Out.MontageName = M->GetName();
		Out.NotifyTimeSec = Ev.GetTriggerTime();
		TArray<FString> Missing;
		// Blueprint variables can carry spaces in their FName ("Stop Active Montages" - the name table of
		// BP_AnimNotify_TriggerRagdoll holds both spellings), so match ignoring spaces, underscores and case.
		auto FindLoose = [N](const TCHAR* Wanted) -> const FProperty*
		{
			auto Norm = [](FString S) { S.ReplaceInline(TEXT(" "), TEXT("")); S.ReplaceInline(TEXT("_"), TEXT("")); return S.ToLower(); };
			const FString Key = Norm(Wanted);
			for (TFieldIterator<FProperty> It(N->GetClass()); It; ++It)
			{
				if (Norm(It->GetName()) == Key)
				{
					return *It;
				}
			}
			return nullptr;
		};
		if (const FBoolProperty* P = CastField<FBoolProperty>(FindLoose(TEXT("StopActiveMontages"))))
		{
			Out.bStopActiveMontages = P->GetPropertyValue_InContainer(N);
		}
		else
		{
			Missing.Add(TEXT("StopActiveMontages (using false, GASP's default)"));
		}
		const FStructProperty* BP = CastField<FStructProperty>(FindLoose(TEXT("MontageBlendOut")));
		if (BP && BP->Struct == FMontageBlendSettings::StaticStruct())
		{
			Out.MontageBlendOut = *BP->ContainerPtrToValuePtr<FMontageBlendSettings>(N);
		}
		else
		{
			Missing.Add(TEXT("MontageBlendOut (using FMontageBlendSettings defaults)"));
		}
		if (const FProperty* IP = FindLoose(TEXT("Ragdoll_InjuryState")))
		{
			const void* V = IP->ContainerPtrToValuePtr<void>(N);
			if (const FByteProperty* B = CastField<FByteProperty>(IP))
			{
				Out.InjuryState = B->Enum ? B->Enum->GetNameStringByValue(B->GetPropertyValue(V)) : FString::FromInt(B->GetPropertyValue(V));
			}
			else if (const FEnumProperty* E = CastField<FEnumProperty>(IP))
			{
				Out.InjuryState = E->GetEnum()->GetNameStringByValue(E->GetUnderlyingProperty()->GetSignedIntPropertyValue(V));
			}
		}
		else
		{
			Missing.Add(TEXT("Ragdoll_InjuryState"));
		}
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("TRIGGER notify read off the asset: montage %s (length %.4f s, rate %.3f, root motion %d) | %s instance %s on track %d @ %.4f s montage time (trigger offset %.4f) | StopActiveMontages %d | MontageBlendOut %.3f s option %d mode %d | Ragdoll_InjuryState '%s' | notifies on the montage %d"),
			*M->GetName(), M->GetPlayLength(), M->RateScale, M->HasRootMotion() ? 1 : 0, *Out.SourceNotifyClass.ToString(), *N->GetName(), Ev.TrackIndex,
			Out.NotifyTimeSec, Ev.TriggerTimeOffset, Out.bStopActiveMontages ? 1 : 0, Out.MontageBlendOut.Blend.BlendTime,
			static_cast<int32>(Out.MontageBlendOut.Blend.BlendOption), static_cast<int32>(Out.MontageBlendOut.BlendMode), *Out.InjuryState, M->Notifies.Num());
		if (Missing.Num() > 0)
		{
			UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("TRIGGER notify %s: property(ies) not found by name - %s."), *N->GetName(), *FString::Join(Missing, TEXT("; ")));
		}
		return true;
	}

	/** The montage consumer's ground under the feet (the montage spike's TraceGroundUnder window: driver step height up / agent height down). */
	static bool TraceSeamGround(ATheatreCharacterProxy* Actor, FHitResult& OutHit)
	{
		UTheatreNavDriverComponent* Driver = Actor ? Actor->GetNavDriver() : nullptr;
		UWorld* World = Actor ? Actor->GetWorld() : nullptr;
		if (!Driver || !World)
		{
			return false;
		}
		const FVector Feet = Driver->GetFeetLocation();
		FCollisionObjectQueryParams ObjectParams;
		ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
		ObjectParams.AddObjectTypesToQuery(ECC_WorldDynamic);
		FCollisionQueryParams QueryParams;
		QueryParams.bTraceComplex = true;
		QueryParams.AddIgnoredActor(Actor);
		for (const TWeakObjectPtr<UPrimitiveComponent>& W : G.GroundIgnored)
		{
			if (UPrimitiveComponent* C = W.Get())
			{
				QueryParams.AddIgnoredComponent(C);
			}
		}
		return TheatreGround::TraceStageGround(World, OutHit, Feet + FVector(0.0, 0.0, FMath::Max(Driver->NavAgentProps.AgentStepHeight, 10.0f)),
			Feet - FVector(0.0, 0.0, FMath::Max(Driver->NavAgentProps.AgentHeight, 50.0f)), ObjectParams, QueryParams);
	}

	// -----------------------------------------------------------------------------------------------------------------
	// (a) static probe - the command line, before anything spawns
	// -----------------------------------------------------------------------------------------------------------------

	static void LogWorldProbe(UWorld* World, const TCHAR* When)
	{
		FPhysScene_Chaos* Scene = World ? World->GetPhysicsScene() : nullptr;
		Chaos::FPhysicsSolver* Solver = Scene ? Scene->GetSolver() : nullptr;
		const int32 CtxType = ContextWorldType(World);
		UE_LOG(LogTheatreRagdollSpike, Log,
			TEXT("RAGDOLL PROBE (a) WORLD [%s] %s: UWorld::WorldType %s, world-context type %s (FPhysScene_Chaos::IsOwningWorldEditor = %d) | bShouldSimulatePhysics %d | bEnableTraceCollision %d | world StartPhysics tick registered %d, EndPhysics %d | scene %s | solver %s standalone %d paused %d fixedDt %d | gravity Z %.2f | P.Chaos.Simulation.Enable %.0f"),
			When, *GetNameSafe(World), World ? *WorldTypeText(World->WorldType) : TEXT("-"), *WorldTypeText(CtxType), CtxType == EWorldType::Editor ? 1 : 0,
			World && World->bShouldSimulatePhysics ? 1 : 0, World && World->bEnableTraceCollision ? 1 : 0,
			World && World->StartPhysicsTickFunction.IsTickFunctionRegistered() ? 1 : 0, World && World->EndPhysicsTickFunction.IsTickFunctionRegistered() ? 1 : 0,
			Scene ? TEXT("present") : TEXT("NONE"), Solver ? TEXT("present") : TEXT("NONE"),
			Solver && Solver->IsStandaloneSolver() ? 1 : 0, Solver && Solver->IsPaused_External() ? 1 : 0, Solver && Solver->IsUsingFixedDt() ? 1 : 0,
			World ? World->GetGravityZ() : 0.0f, ReadCVarFloat(TEXT("P.Chaos.Simulation.Enable"), -1.0f));
	}

	/**
	 * (a) GROUND (added 2026-10-10 after the first manual trial: the ragdoll fell 123 cm, through the floor). Theatre's own
	 * ground queries trace COMPLEX geometry; Chaos rigid-body contact uses the SIMPLE shapes (AggGeom), and the cooked trimesh
	 * only when the body setup's trace flag is exactly CTF_UseComplexAsSimple. So the same vertical line is traced twice -
	 * complex, then simple - and the first hit's collision setup is logged. "complex hits the floor, simple misses it" means
	 * the bodies have nothing to land on. Static: at the command, before anything spawns.
	 */
	static void LogGroundProbeAt(UWorld* World, const FVector& At, const TCHAR* Label)
	{
		if (!World)
		{
			return;
		}
		// From 2 m above the feet height (not higher: a roof or overhang would be the first hit) to 20 m below.
		const FVector Start(At.X, At.Y, At.Z + 200.0), End(At.X, At.Y, At.Z - 2000.0);
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			const bool bComplex = Pass == 0;
			FCollisionQueryParams Q(SCENE_QUERY_STAT(TheatreRagdollGroundProbe), bComplex);
			FCollisionObjectQueryParams O;
			O.AddObjectTypesToQuery(ECC_WorldStatic);
			O.AddObjectTypesToQuery(ECC_WorldDynamic);
			FHitResult Hit;
			const bool bHit = World->LineTraceSingleByObjectType(Hit, Start, End, O, Q);
			const UPrimitiveComponent* C = bHit ? Hit.GetComponent() : nullptr;
			UBodySetup* BS = C ? const_cast<UPrimitiveComponent*>(C)->GetBodySetup() : nullptr;
			UE_LOG(LogTheatreRagdollSpike, Log,
				TEXT("RAGDOLL PROBE (a) GROUND %s %s trace at (%.1f,%.1f): %s | actor %s comp %s (%s) Z %s | stage ground %d | CollisionEnabled %d (0 none 1 query 2 physics 3 both) | object type %d | response to PhysicsBody %d (2 block) | trace flag %d effective %d (0 default 1 simple+complex 2 simple-as-complex 3 complex-as-simple) | simple shapes %d (box %d sphyl %d sphere %d convex %d) | cooked trimeshes %d | cooked data %d"),
				Label, bComplex ? TEXT("COMPLEX") : TEXT("SIMPLE "), At.X, At.Y, bHit ? TEXT("HIT") : TEXT("NO HIT"),
				*GetNameSafe(Hit.GetActor()), *GetNameSafe(C), C ? *C->GetClass()->GetName() : TEXT("-"),
				bHit ? *FString::Printf(TEXT("%.3f"), Hit.ImpactPoint.Z) : TEXT("-"),
				bHit && TheatreGround::IsStageGround(Hit) ? 1 : 0,
				C ? static_cast<int32>(C->GetCollisionEnabled()) : -1, C ? static_cast<int32>(C->GetCollisionObjectType()) : -1,
				C ? static_cast<int32>(C->GetCollisionResponseToChannel(ECC_PhysicsBody)) : -1,
				BS ? static_cast<int32>(BS->CollisionTraceFlag) : -1, BS ? static_cast<int32>(BS->GetCollisionTraceFlag()) : -1,
				BS ? BS->AggGeom.GetElementCount() : -1, BS ? BS->AggGeom.BoxElems.Num() : -1, BS ? BS->AggGeom.SphylElems.Num() : -1,
				BS ? BS->AggGeom.SphereElems.Num() : -1, BS ? BS->AggGeom.ConvexElems.Num() : -1,
				BS ? BS->TriMeshGeometries.Num() : -1, BS && BS->bHasCookedCollisionData ? 1 : 0);
		}
	}

	static void LogSettingsProbe()
	{
		const UPhysicsSettings* S = UPhysicsSettings::Get();
		if (!S)
		{
			UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("RAGDOLL PROBE (a) SETTINGS: UPhysicsSettings unavailable."));
			return;
		}
		UE_LOG(LogTheatreRagdollSpike, Log,
			TEXT("RAGDOLL PROBE (a) SETTINGS: MinPhysicsDeltaTime %.6f MaxPhysicsDeltaTime %.6f (clamps the scene dt; 1/72 = %.6f) | bSubstepping %d MaxSubstepDeltaTime %.6f MaxSubsteps %d | bTickPhysicsAsync %d AsyncFixedTimeStepSize %.6f%s"),
			S->MinPhysicsDeltaTime, S->MaxPhysicsDeltaTime, G.Dt, S->bSubstepping ? 1 : 0, S->MaxSubstepDeltaTime, S->MaxSubsteps,
			S->bTickPhysicsAsync ? 1 : 0, S->AsyncFixedTimeStepSize,
			(S->bTickPhysicsAsync || S->bSubstepping || (S->MaxPhysicsDeltaTime > 0.0f && S->MaxPhysicsDeltaTime < G.Dt) || S->MinPhysicsDeltaTime > G.Dt)
				? TEXT("  <-- a setting here can change the step from 1/72 (the 'physics, wrong dt' suspect)") : TEXT(""));
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Scene hook: the dt the editor-world solver is handed, every frame (and the experimental manual step)
	// -----------------------------------------------------------------------------------------------------------------

	static void OnPhysSceneStep(FPhysScene_Chaos* Scene, float DeltaSeconds)
	{
		if (!G.bActive || Scene != G.Scene)
		{
			return;
		}
		if (!IsInGameThread())
		{
			++G.NonGameThreadCalls; // recorded, never acted on off the game thread
			return;
		}
		G.PendingDts.Add(DeltaSeconds, G.Dt);

		// EXPERIMENTAL (trial=manual): we are inside FPhysScene_Chaos::OnStartFrame, after the editor override zeroed the dt
		// and before FChaosScene::StartFrame's own dispatch loop (ChaosScene.cpp:374-386). Advance the scene's solver by one
		// fixed step and WAIT, so the step is complete before that loop's dt-0 dispatch blocks on PendingTasks and before
		// EndFrame (TG_EndPhysics) pulls results into the components.
		if (G.bManualStep && G.bArmed)
		{
			if (Chaos::FPhysicsSolver* Solver = Scene->GetSolver())
			{
				FGraphEventRef Ev = Solver->AdvanceAndDispatch_External(static_cast<Chaos::FReal>(G.Dt));
				if (Ev.IsValid())
				{
					FTaskGraphInterface::Get().WaitUntilTaskCompletes(Ev, ENamedThreads::GameThread_Local);
				}
				++G.PendingManual;
			}
		}
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Trial actors: spawn, arm, disarm, destroy
	// -----------------------------------------------------------------------------------------------------------------

	/** Puts the proxy's sim mesh + collider and the cube back (before the actors are destroyed: S2-P6's body flags). */
	static void DisarmTrialActors(const TCHAR* Why)
	{
		G.bArmed = false;
		int32 SimLeft = -1, CubeLeft = -1;
		if (G.bProd)
		{
			// prod=1: the proxy owns the ragdoll's whole state (collision, transform mode, simulate, pose ticks, stepper, driver tick,
			// seam). Idempotent on the proxy's side, so the DISARM at trial end and again at Finish's destroy are both safe.
			// FIRST, before the spike undoes its OWN changes (driver freeze, Traversing seam, visibility): StopRagdoll puts back
			// what it saw at Start - which includes the spike's frozen driver - so a spike restore before it would be overwritten,
			// and the RESTORE CHECK must compare the proxy against its own pre-Start state, nothing else.
			if (ATheatreCharacterProxy* Actor = G.Actor.Get())
			{
				const bool bWasRagdolling = Actor->IsRagdolling();
				const FTheatreRagdollStats St = Actor->GetRagdollStats();
				Actor->StopRagdoll(*FString::Printf(TEXT("spike DISARM: %s"), Why));
				// SP2 GET-UP: a get-up still playing hands the root back (seam + driver) before the spike's own restores below.
				Actor->EndGetUp(*FString::Printf(TEXT("spike DISARM: %s"), Why));
				G.bGetUpActive = false;
				SimLeft = CountSimulating(Actor->GetSimMesh());
				if (G.PreStart.bValid && !G.bRestoreChecked)
				{
					G.bRestoreChecked = true;
					bool bPass = false;
					G.RestoreVerdict = CompareRestore(G.PreStart, CaptureRestore(Actor), bPass);
					const FString Line = FString::Printf(TEXT("RAGDOLL RESTORE CHECK [%s] (S2-P6, exit path: %s; was ragdolling %d at ragdoll step %d, rest %s): before StartRagdoll vs after StopRagdoll -> %s"),
						RL(), Why, bWasRagdolling ? 1 : 0, St.Steps,
						St.RestStep != INDEX_NONE ? *FString::Printf(TEXT("reached at step %d"), St.RestStep) : TEXT("NOT reached (stopped mid-fall / before settling)"),
						*G.RestoreVerdict);
					if (bPass)
					{
						UE_LOG(LogTheatreRagdollSpike, Log, TEXT("%s"), *Line);
					}
					else
					{
						UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("%s"), *Line);
					}
				}
			}
			else if (G.PreStart.bValid && !G.bRestoreChecked)
			{
				G.bRestoreChecked = true;
				G.RestoreVerdict = FString::Printf(TEXT("proxy already destroyed - only the stepper is checkable: engaged %d users %d (expected 0 / 0)"),
					FTheatreEditorPhysicsStepper::IsEngaged() ? 1 : 0, FTheatreEditorPhysicsStepper::NumUsers());
				UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL RESTORE CHECK [%s] (exit path: %s): %s"), RL(), Why, *G.RestoreVerdict);
			}
		}
		if (G.bSeamTraversing)
		{
			// The montage consumer's own seam write (StopRagdoll restored it to Traversing): cleared by its owner, as RECLAIM does.
			if (ATheatreCharacterProxy* Actor = G.Actor.Get())
			{
				Actor->ClearAnimStateOverride();
			}
			G.bSeamTraversing = false;
		}
		if (UActorComponent* Driver = G.FrozenDriver.Get())
		{
			Driver->SetComponentTickEnabled(true);
		}
		G.FrozenDriver.Reset();
		if (USceneComponent* Parent = G.DetachedFrom.Get())
		{
			if (ATheatreCharacterProxy* A = G.Actor.Get())
			{
				if (USkeletalMeshComponent* S = A->GetSimMesh())
				{
					S->AttachToComponent(Parent, FAttachmentTransformRules::KeepRelativeTransform);
					S->SetRelativeTransform(G.DetachedRel, false, nullptr, ETeleportType::TeleportPhysics);
				}
			}
		}
		G.DetachedFrom.Reset();
		if (G.bVisTouched)
		{
			if (ATheatreCharacterProxy* A = G.Actor.Get())
			{
				if (USkeletalMeshComponent* S = A->GetSimMesh()) { S->SetVisibility(false, /*bPropagateToChildren=*/false); }
				if (USkeletalMeshComponent* V = A->GetVisibleMesh()) { V->SetVisibility(true, false); }
			}
			G.bVisTouched = false;
		}
		if (G.bNoAnimTouched)
		{
			if (ATheatreCharacterProxy* A = G.Actor.Get())
			{
				if (USkeletalMeshComponent* S = A->GetSimMesh())
				{
					S->bPauseAnims = G.bPrevPauseAnims;
					S->bNoSkeletonUpdate = G.bPrevNoSkeletonUpdate;
				}
			}
			G.bNoAnimTouched = false;
		}
		ATheatreCharacterProxy* OldTrialActor = G.bProd ? nullptr : G.Actor.Get(); // prod=1 was handled above, first
		if (ATheatreCharacterProxy* Actor = OldTrialActor)
		{
			if (USkeletalMeshComponent* Sim = Actor->GetSimMesh())
			{
				Sim->SetSimulatePhysics(false); // component level too (gasp=1 sets it); also clears every body
				Sim->SetAllBodiesPhysicsBlendWeight(0.0f);
				if (G.bSimCollisionTouched)
				{
					Sim->SetCollisionProfileName(G.SimPrevProfile);
					Sim->SetCollisionEnabled(G.SimPrevCollision);
				}
				SimLeft = CountSimulating(Sim);
			}
			if (G.bColliderTouched)
			{
				if (UBoxComponent* Collider = Actor->GetCollider())
				{
					Collider->SetCollisionEnabled(G.ColliderPrevCollision);
				}
			}
		}
		if (AStaticMeshActor* Cube = G.Cube.Get())
		{
			if (UStaticMeshComponent* SM = Cube->GetStaticMeshComponent())
			{
				SM->SetSimulatePhysics(false);
				CubeLeft = SM->IsSimulatingPhysics() ? 1 : 0;
			}
		}
		G.bSimCollisionTouched = false;
		G.bColliderTouched = false;
		const ATheatreCharacterProxy* After = G.Actor.Get();
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  [%s] DISARM (%s): sim bodies still simulating %d, cube simulating %d (-1 = actor gone); sim collision + collider restored%s | stepper engaged %d users %d | nav driver tick %s, seam %s (after the spike's own restores)."),
			RL(), Why, SimLeft, CubeLeft, G.bProd ? TEXT(" (by StopRagdoll)") : TEXT(""),
			FTheatreEditorPhysicsStepper::IsEngaged() ? 1 : 0, FTheatreEditorPhysicsStepper::NumUsers(),
			(After && After->GetNavDriver()) ? (After->GetNavDriver()->IsComponentTickEnabled() ? TEXT("on") : TEXT("OFF")) : TEXT("-"),
			After ? (After->HasAnimStateOverride() ? TEXT("SET") : TEXT("clear")) : TEXT("-"));
	}

	static void RestoreWorldFlag(const TCHAR* Why)
	{
		if (!G.bFlagTouched)
		{
			return;
		}
		UWorld* World = G.World.Get();
		if (World)
		{
			World->bShouldSimulatePhysics = G.bPrevShouldSimulatePhysics;
		}
		G.bFlagTouched = false;
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  RESTORE (S2-P6, %s): UWorld::bShouldSimulatePhysics = %d (the value before the flag trial)%s."),
			Why, G.bPrevShouldSimulatePhysics ? 1 : 0, World ? TEXT("") : TEXT(" - the world is already gone, nothing to write"));
	}

	static void DestroyTrialActors(const TCHAR* Why)
	{
		DisarmTrialActors(Why);
		UWorld* World = G.World.Get();
		if (World)
		{
			if (AStaticMeshActor* Cube = G.Cube.Get())
			{
				World->DestroyActor(Cube);
			}
			if (ATheatreCharacterProxy* Actor = G.Actor.Get())
			{
				World->DestroyActor(Actor);
			}
		}
		G.Cube.Reset();
		G.Actor.Reset();
	}

	static bool SpawnTrial()
	{
		UWorld* World = G.World.Get();
		if (!World)
		{
			G.PendingAbort = TEXT("the editor world went away");
			return false;
		}
		const ETrial Kind = G.Trials[G.TrialIdx];

		// Seeded per spawn, as every spike and the baker do.
		FMath::RandInit(0x7EA7);
		FMath::SRandInit(0x7EA7);

		if (Kind == ETrial::Flag)
		{
			G.bPrevShouldSimulatePhysics = World->bShouldSimulatePhysics;
			G.bFlagTouched = true;
			World->bShouldSimulatePhysics = true;
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  [flag] UWorld::bShouldSimulatePhysics %d -> 1 for this trial (restored at its end and on every exit path)."),
				G.bPrevShouldSimulatePhysics ? 1 : 0);
		}
		// prod=1: the production stepper advances the solver; the spike's own manual advance must stay OFF, or the editor
		// world gets two steps per frame (doc 78 §2.3's kill shot).
		G.bManualStep = Kind == ETrial::Manual && !G.bProd;

		// The proxy, exactly as the montage spike spawns it (fixed-step gate passed; MakeCharacter wires the dual rig).
		FProxySpawnParams Spawn;
		Spawn.StartFeet = G.Feet;
		Spawn.Rotation = FRotator::ZeroRotator;
		Spawn.GroundIgnored = G.GroundIgnored;
		LoadObject<UObject>(nullptr, GRetargeterPath);
		const bool bPrevAllowScript = GAllowActorScriptExecutionInEditor;
		GAllowActorScriptExecutionInEditor = true;
		FString Error;
		ATheatreCharacterProxy* Actor = SpawnConfiguredProxy(World, Spawn, Error);
		GAllowActorScriptExecutionInEditor = bPrevAllowScript;
		if (!Actor)
		{
			G.PendingAbort = FString::Printf(TEXT("[%s] proxy %s"), TrialName(Kind), *Error);
			return false;
		}
		G.Actor = Actor;
		if (G.bProd)
		{
			// doc 78 Q1 / Q2 rules for this proxy's ragdoll (latched by StartRagdoll). Defaults Off / Doc71 = the verified behaviour.
			Actor->SetRagdollRules(G.YawRule, G.RestRule);
		}
		if (G.bGaspStyle)
		{
			// SandboxCharacter_Mover_Ragdoll keeps its mesh on the Ragdoll collision profile ALL the time, so the bodies are live
			// and track the animated pose through the pre-roll. Ours defaults to NoCollision (the BP). Restored at DISARM via the
			// same SimPrevProfile path ARM uses.
			if (USkeletalMeshComponent* S = Actor->GetSimMesh())
			{
				G.SimPrevProfile = S->GetCollisionProfileName();
				G.SimPrevCollision = S->GetCollisionEnabled();
				G.bSimCollisionTouched = true;
				S->SetCollisionProfileName(GRagdollProfile);
				UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  [%s] gasp=1: SIM mesh on profile '%s' from spawn (was '%s'), collision %d"),
					TrialName(Kind), *S->GetCollisionProfileName().ToString(), *G.SimPrevProfile.ToString(), static_cast<int32>(S->GetCollisionEnabled()));
			}
		}

		// The free-fall reference body.
		UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, GCubePath);
		if (!CubeMesh)
		{
			G.PendingAbort = FString::Printf(TEXT("[%s] %s did not load"), TrialName(Kind), GCubePath);
			return false;
		}
		FActorSpawnParameters P;
		P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		P.ObjectFlags |= RF_Transient;
		const FVector CubeAt = G.Feet + FVector(0.0, G.CubeSideCm, G.CubeUpCm);
		AStaticMeshActor* Cube = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), CubeAt, FRotator::ZeroRotator, P);
		if (!Cube)
		{
			G.PendingAbort = FString::Printf(TEXT("[%s] the test cube did not spawn"), TrialName(Kind));
			return false;
		}
		UStaticMeshComponent* SM = Cube->GetStaticMeshComponent();
		SM->SetMobility(EComponentMobility::Movable);
		SM->SetCanEverAffectNavigation(false);
		SM->SetStaticMesh(CubeMesh);
		SM->SetCollisionProfileName(GPhysicsActorProfile);
		Cube->SetActorScale3D(FVector(0.3));
		G.Cube = Cube;

		// (b) before ARM.
		const USkeletalMeshComponent* Sim = Actor->GetSimMesh();
		const USkeletalMeshComponent* Vis = Actor->GetVisibleMesh();
		FCollisionResponseTemplate Tmpl;
		const bool bRagdollProfile = UCollisionProfile::Get()->GetProfileTemplate(GRagdollProfile, Tmpl);
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE (b) [%s] proxy %s (%s) %s | profile '%s' exists %d"), TrialName(Kind), *Actor->GetName(),
			*GetNameSafe(Actor->GetClass()), Actor->HasDualRig() ? TEXT("DUAL-MESH") : TEXT("SINGLE-MESH (sim == visible)"), *GRagdollProfile.ToString(), bRagdollProfile ? 1 : 0);
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE (b) [%s] SIM     %s"), TrialName(Kind), *MeshPhysicsText(Sim));
		if (Vis != Sim)
		{
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE (b) [%s] VISIBLE %s"), TrialName(Kind), *MeshPhysicsText(Vis));
		}
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE (b) [%s] cube %s at %s: body valid %d, collision profile '%s', simulating %d (armed at step 0)"),
			TrialName(Kind), *Cube->GetName(), *V3(CubeAt), SM->GetBodyInstance() && SM->GetBodyInstance()->IsValidBodyInstance() ? 1 : 0,
			*SM->GetCollisionProfileName().ToString(), SM->IsSimulatingPhysics() ? 1 : 0);

		// Per-trial state.
		G.bArmed = false;
		G.WorldTicks = 0;
		G.PreRollDts = FDtStats();
		G.PendingDts = FDtStats();
		G.PendingManual = 0;
		G.ProdStepCountSeen = FTheatreEditorPhysicsStepper::GetStepCount();
		G.ProdFlipsSeen = Actor->GetRagdollPoseFlipCount();
		G.Recs.Reset();
		G.bTrialDone = false;
		G.ArmedAtStep = INDEX_NONE;
		G.bMontagePlayed = false;
		G.MontagePlayStep = INDEX_NONE;
		G.bHavePrevMontagePelvis = false;
		G.bSeamTraversing = false;
		G.LastAppliedDelta = FVector::ZeroVector;
		G.MontageAppliedCm = 0.0;
		G.DiscardedRootCm = 0.0;
		G.DiscardedRootSteps = 0;
		G.TravChecked = G.TravMismatch = 0;
		G.bTravLogged = false;
		G.RagChecked = G.RagMismatch = 0;
		G.RagFirstOk = INDEX_NONE;
		G.bRagLogged = false;
		G.PreStart = FRestoreSnap();
		G.bRestoreChecked = false;
		G.RestoreVerdict = TEXT("not run");
		G.bGetUpExited = false;
		G.bGetUpActive = false;
		G.bGetUpDone = false;
		G.bGetUpRefused = false;
		G.GetUpExitStep = INDEX_NONE;
		G.GetUpEndStep = INDEX_NONE;
		G.GetUpBlendOutStep = INDEX_NONE;
		G.GetUp = FTheatreGetUpResult();
		G.GetUpMontage.Reset();
		G.GetUpAppliedCm = 0.0;
		G.GetUpAppliedYawDeg = 0.0;
		G.GetUpChecked = G.GetUpMismatch = 0;
		G.bGetUpSeamLogged = false;
		G.GetUpEndVerdict = TEXT("not run");
		G.GetUpSmText.Reset();
		G.IdleChecked = G.IdleMismatch = 0;
		G.OffDt = FOffDtCounter(static_cast<float>(G.Dt));
		G.LastTickWall = FPlatformTime::Seconds();
		G.Results[G.TrialIdx].bRan = true;
		return true;
	}

	/** ENERGY scan: fastest simulating body and lowest body bounds on the SIM mesh. Returns the number of bodies whose bounds
	 *  start more than 1 cm below GroundZ (OutDeepest = the worst depth). */
	static int32 ScanBodies(const USkeletalMeshComponent* Sim, double GroundZ, FStepRec& Rec, double& OutDeepest, FName& OutDeepestBone)
	{
		int32 Below = 0;
		OutDeepest = 0.0;
		OutDeepestBone = NAME_None;
		Rec.MaxBodySpeed = 0.0;
		Rec.MinBodyZ = TNumericLimits<double>::Max();
		for (const FBodyInstance* BI : Sim->Bodies)
		{
			if (!BI || !BI->IsValidBodyInstance())
			{
				continue;
			}
			const FName Bone = Sim->GetBoneName(BI->InstanceBoneIndex);
			const double Speed = BI->GetUnrealWorldVelocity().Size();
			if (Speed > Rec.MaxBodySpeed)
			{
				Rec.MaxBodySpeed = Speed;
				Rec.MaxSpeedBone = Bone;
			}
			const double MinZ = BI->GetBodyBounds().Min.Z;
			if (MinZ < Rec.MinBodyZ)
			{
				Rec.MinBodyZ = MinZ;
				Rec.MinZBone = Bone;
			}
			if (MinZ < GroundZ - 1.0)
			{
				++Below;
				if (GroundZ - MinZ > OutDeepest)
				{
					OutDeepest = GroundZ - MinZ;
					OutDeepestBone = Bone;
				}
			}
		}
		if (Rec.MinBodyZ == TNumericLimits<double>::Max())
		{
			Rec.MinBodyZ = 0.0;
		}
		return Below;
	}

	/** Record step 0: the cube starts falling, the sim mesh goes ragdoll. The next world tick is the first armed physics step. */
	static bool Arm()
	{
		ATheatreCharacterProxy* Actor = G.Actor.Get();
		AStaticMeshActor* Cube = G.Cube.Get();
		USkeletalMeshComponent* Sim = Actor ? Actor->GetSimMesh() : nullptr;
		if (!Actor || !Cube || !Sim)
		{
			G.PendingAbort = TEXT("the proxy / cube went away before ARM");
			return false;
		}
		UStaticMeshComponent* SM = Cube->GetStaticMeshComponent();
		SM->SetSimulatePhysics(true);

		// Partition switches (2026-10-10). freeze: nothing on the proxy moves the actor while the bodies simulate.
		// armup: the bodies start in the air, so floor contact (initial penetration / depenetration) is out of the first steps.
		if (G.bFreezeDriver && !G.FrozenDriver.IsValid()) // trigger=notify froze it at the montage already
		{
			if (UActorComponent* Driver = Actor->FindComponentByClass<UTheatreNavDriverComponent>())
			{
				Driver->SetComponentTickEnabled(false);
				G.FrozenDriver = Driver;
			}
		}
		if (G.bNoAnim)
		{
			// USkeletalMeshComponent::RefreshBoneTransforms, WITH_EDITOR (SkeletalMeshComponent.cpp ~:3350): in an
			// EWorldType::Editor world it finalizes the ANIMATED pose every tick ("in editor there is no physics tick group"),
			// while the EndPhysics tick (registered here, because the world's EndPhysics tick is) blends the physics pose too:
			// two writers. noanim stops the animated one, so only the physics blend writes the pose.
			G.bPrevPauseAnims = Sim->bPauseAnims;
			G.bPrevNoSkeletonUpdate = Sim->bNoSkeletonUpdate;
			G.bNoAnimTouched = true;
			Sim->bPauseAnims = true;
			Sim->bNoSkeletonUpdate = true;
		}
		if (G.ArmUpCm > 0.0)
		{
			Actor->SetActorLocation(Actor->GetActorLocation() + FVector(0.0, 0.0, G.ArmUpCm), false, nullptr, ETeleportType::TeleportPhysics);
		}
		{
			// What else on the proxy can touch the ragdoll bodies.
			TArray<FString> Colliding;
			TArray<UPrimitiveComponent*> Prims;
			Actor->GetComponents(Prims);
			for (const UPrimitiveComponent* P : Prims)
			{
				if (P && P != Sim && P->GetCollisionEnabled() != ECollisionEnabled::NoCollision && !(P == Actor->GetCollider()))
				{
					Colliding.Add(FString::Printf(TEXT("%s(%s, enabled %d, PhysicsBody response %d)"), *P->GetName(), *P->GetClass()->GetName(),
						static_cast<int32>(P->GetCollisionEnabled()), static_cast<int32>(P->GetCollisionResponseToChannel(ECC_PhysicsBody))));
				}
			}
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  [%s] ARM partition: noanim %d | freeze driver %d (%s) | armup %.1f cm (actor now %s) | other colliding primitives on the proxy: %s"),
				RL(), G.bNoAnim ? 1 : 0, G.bFreezeDriver ? 1 : 0, G.FrozenDriver.IsValid() ? *G.FrozenDriver->GetName() : TEXT("-"), G.ArmUpCm, *V3(Actor->GetActorLocation()),
				Colliding.Num() ? *FString::Join(Colliding, TEXT(", ")) : TEXT("none"));
		}

		if (G.bProd)
		{
			// prod=1: the production API does all of the below (and the stepper + the pose path). The spike's own collision
			// bookkeeping stays untouched (bSimCollisionTouched / bColliderTouched false), so DISARM restores nothing twice.
			G.SimPrevProfile = Sim->GetCollisionProfileName(); // for the ARMED line only
			G.ColliderPrevCollision = Actor->GetCollider() ? Actor->GetCollider()->GetCollisionEnabled() : ECollisionEnabled::NoCollision;
			// S2-P6: the proxy as StartRagdoll finds it (the spike's own driver freeze / Traversing seam included - StopRagdoll must
			// hand exactly this back; the spike then undoes its own changes after the check).
			G.PreStart = CaptureRestore(Actor);
			G.bRestoreChecked = false;
			FTheatreRagdollTrigger Trig;
			const FTheatreRagdollTrigger* TrigPtr = nullptr;
			if (G.Trigger == ETrigger::Notify)
			{
				Trig = G.TriggerInfo;
				const UAnimInstance* Anim = Sim->GetAnimInstance();
				const FAnimMontageInstance* Inst = Anim ? Anim->GetInstanceForMontage(G.Montage.Get()) : nullptr;	// incl. blending out
				Trig.MontagePositionSec = Inst ? Inst->GetPosition() : -1.0f;
				TrigPtr = &Trig;
			}
			if (!Actor->StartRagdoll(TrigPtr))
			{
				G.PendingAbort = TEXT("prod=1: ATheatreCharacterProxy::StartRagdoll refused (reason in LogTheatreCharacterProxy / LogTheatreEditorPhysics)");
				return false;
			}
		}
		else
		{
		if (UBoxComponent* Collider = Actor->GetCollider())
		{
			G.ColliderPrevCollision = Collider->GetCollisionEnabled();
			G.bColliderTouched = true;
			Collider->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}
		if (!G.bGaspStyle)
		{
			G.SimPrevProfile = Sim->GetCollisionProfileName();
			G.SimPrevCollision = Sim->GetCollisionEnabled();
		}
		G.bSimCollisionTouched = true;
		Sim->SetCollisionProfileName(GRagdollProfile);
		if (Sim->GetCollisionEnabled() == ECollisionEnabled::NoCollision)
		{
			Sim->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics); // the profile did not exist / disabled it: bodies need physics collision
		}
		if (!Sim->IsPhysicsStateCreated() || Sim->Bodies.Num() == 0)
		{
			Sim->RecreatePhysicsState(); // a NoCollision mesh never instantiated its physics asset (no bodies to simulate)
		}
		if (G.bGaspStyle)
		{
			// GASP's Trigger Ragdoll "Step 3": SetSimulatePhysics(true) on the MESH (component level: sets the component's own
			// BodyInstance.bSimulatePhysics, so IsSimulatingPhysics() is true for the component - SetAllBodiesBelow does not).
			Sim->SetSimulatePhysics(true);
			Sim->SetAllBodiesPhysicsBlendWeight(1.0f);
		}
		else
		{
			Sim->SetAllBodiesBelowSimulatePhysics(GAllBodies, true, /*bIncludeSelf=*/true);
			Sim->SetAllBodiesBelowPhysicsBlendWeight(GAllBodies, 1.0f, /*bSkipCustomPhysicsType=*/false, /*bIncludeSelf=*/true);
		}
		} // !prod (old trials, unchanged - indentation kept so the diff against the measured code stays readable)
		G.bArmed = true;

		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE (b) [%s] ARMED SIM %s"), RL(), *MeshPhysicsText(Sim));
		if (G.bShowSim || G.bHideVis)
		{
			// See what the SIMULATING mesh itself does, with no retarget in between. Non-propagating, as GASP hides it.
			USkeletalMeshComponent* Vis = Actor->GetVisibleMesh();
			G.bVisTouched = true;
			if (G.bShowSim) { Sim->SetVisibility(true, /*bPropagateToChildren=*/false); }
			if (G.bHideVis && Vis && Vis != Sim) { Vis->SetVisibility(false, false); }
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  [%s] showsim %d hidevis %d: SIM %s visible %d | VISIBLE %s visible %d"), RL(), G.bShowSim ? 1 : 0, G.bHideVis ? 1 : 0,
				*Sim->GetName(), Sim->IsVisible() ? 1 : 0, *GetNameSafe(Vis), Vis && Vis->IsVisible() ? 1 : 0);
		}
		if (G.bDetach && Sim->GetAttachParent())
		{
			// FBodyInstance::SetInstanceSimulatePhysics (BodyInstance.cpp ~:2675) DETACHES a component when its root body starts
			// simulating; SetAllBodiesBelowSimulatePhysics left ours attached to the Collider (BLEND line: attach parent). The
			// physics scene then MoveComponent()s it after the root body every sync (PhysScene_Chaos.cpp ~:2703) while it is
			// still parented - the COMPONENT line measured it moving 65 cm / turning 74 deg. detach restores UE's invariant.
			G.DetachedFrom = Sim->GetAttachParent();
			G.DetachedRel = Sim->GetRelativeTransform();
			Sim->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
		}
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE BLEND [%s] at ARM: gasp %d | component IsSimulatingPhysics %d | bBlendPhysics %d | bSimulationUpdatesChildTransforms %d | a.ParallelBlendPhysics %.0f | attach parent %s | bPauseAnims %d bNoSkeletonUpdate %d"),
			RL(), G.bGaspStyle ? 1 : 0, Sim->IsSimulatingPhysics() ? 1 : 0, Sim->bBlendPhysics ? 1 : 0, Sim->bSimulationUpdatesChildTransforms ? 1 : 0, ReadCVarFloat(TEXT("a.ParallelBlendPhysics"), -1.0f),
			*GetNameSafe(Sim->GetAttachParent()), Sim->bPauseAnims ? 1 : 0, Sim->bNoSkeletonUpdate ? 1 : 0);
		// The physics->bones blend runs from the mesh's EndPhysics tick, whose ExecuteTick uses ExecuteTickHelper with
		// bTickInEditor=false (SkeletalMeshComponentPhysics.cpp:134): in a LEVELTICK_ViewportsOnly world tick it only runs if
		// the OWNER's ShouldTickIfViewportsOnly() is true (Actor.h ~:4887). The physics scene's component sync is not gated.
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE TICKGATE [%s] at ARM: owner %s ShouldTickIfViewportsOnly %d | mesh PrimaryComponentTick registered %d enabled %d"),
			RL(), *Actor->GetName(), static_cast<const AActor*>(Actor)->ShouldTickIfViewportsOnly() ? 1 : 0,
			Sim->PrimaryComponentTick.IsTickFunctionRegistered() ? 1 : 0, Sim->PrimaryComponentTick.IsTickFunctionEnabled() ? 1 : 0);
		{
			// Bounds are conservative (AABB of each shape), so "below" over-counts by the AABB slack; a deep value still means
			// a body starts inside the floor and will be depenetrated (pushed up) on the first step.
			FStepRec Scan;
			double Deepest = 0.0;
			FName DeepestBone;
			const int32 Below = ScanBodies(Sim, G.Feet.Z, Scan, Deepest, DeepestBone);
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE ENERGY [%s] at ARM: bodies whose bounds start > 1 cm below the ground Z %.2f: %d (deepest %s %.2f cm) | lowest body %s at Z %.2f | fastest body %s %.1f cm/s"),
				RL(), G.Feet.Z, Below, *DeepestBone.ToString(), Deepest, *Scan.MinZBone.ToString(), Scan.MinBodyZ, *Scan.MaxSpeedBone.ToString(), Scan.MaxBodySpeed);
		}
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  [%s] ARMED: cube simulating %d; proxy collider NoCollision (was %d); sim profile '%s' (was '%s'); every body simulating at blend weight 1%s"),
			RL(), SM->IsSimulatingPhysics() ? 1 : 0, static_cast<int32>(G.ColliderPrevCollision), *Sim->GetCollisionProfileName().ToString(), *G.SimPrevProfile.ToString(),
			G.bManualStep ? TEXT(" | MANUAL STEP ON: the editor-world solver is advanced 1/72 per step by the harness (EXPERIMENTAL)")
				: (G.bProd ? TEXT(" | PROD: armed by ATheatreCharacterProxy::StartRagdoll (FTheatreEditorPhysicsStepper + kinematic component + TG_PostPhysics blend/flip ahead of VisibleManny)") : TEXT("")));
		return true;
	}

	/**
	 * trigger=notify: every post-tick from the first post-pre-roll step until the trigger. The harness is the MONTAGE CONSUMER here,
	 * exactly the montage spike's `live` path: the driver frozen (the montage owns the root), ConsumeRootMotion ->
	 * ConvertLocalRootMotionToWorld -> SetActorLocationAndRotation, pawn seam Traversing (velocity = the applied delta / dt, ground =
	 * a live stage trace under the feet). Returns true on the first step whose montage position is >= the notify's trigger time:
	 * that step becomes record step 0 and ARMs (doc 78 §2.5: "the first fixed step at/after that time", +-1 step). A montage that
	 * stops first, or never gets there, aborts the run (never a silent stand-still).
	 */
	static bool TickMontageUntilTrigger(ATheatreCharacterProxy* Actor, USkeletalMeshComponent* Sim, int32 WStep)
	{
		UAnimInstance* Anim = Sim->GetAnimInstance();
		UAnimMontage* M = G.Montage.Get();
		UTheatreNavDriverComponent* Driver = Actor->GetNavDriver();
		if (!Anim || !M || !Driver)
		{
			G.PendingAbort = FString::Printf(TEXT("trigger=notify: anim instance %s, montage %s, nav driver %s"), *GetNameSafe(Anim), *GetNameSafe(M), *GetNameSafe(Driver));
			return false;
		}
		// Drained every step from the play on: nothing else consumes UAnimInstance::ExtractedRootMotion on this pawn.
		const FRootMotionMovementParams Ex = Sim->ConsumeRootMotion();
		const float Notify = G.TriggerInfo.NotifyTimeSec;

		if (!G.bMontagePlayed)
		{
			// The montage owns the root from here: the RECLAIM pattern in reverse (TheatreMontageSpike.cpp:3834-3837). Restored at DISARM.
			if (!G.FrozenDriver.IsValid())
			{
				Driver->StopMovementImmediately();
				Driver->SetComponentTickEnabled(false);
				G.FrozenDriver = Driver;
			}
			// The montage spike's ROOT-MOTION MODE rule: a mode that extracts no montage root motion is switched to MontagesOnly for
			// the run (shouted); MontagesOnly / Everything are left alone.
			const int32 Original = ReadRootMotionMode(Anim);
			if (Original != ERootMotionMode::RootMotionFromMontagesOnly && Original != ERootMotionMode::RootMotionFromEverything)
			{
				Anim->SetRootMotionMode(ERootMotionMode::RootMotionFromMontagesOnly);
				UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("  [%s] ABP RootMotionMode was %d (no montage root motion extracted) -> RootMotionFromMontagesOnly for the run."), RL(), Original);
			}
			// The incoming asset's own blend-in, as Montage_Play builds it (the montage spike's IncomingBlend).
			FMontageBlendSettings S;
			S.Blend = FAlphaBlendArgs(M->BlendIn);
			S.BlendMode = M->BlendModeIn;
			S.BlendProfile = M->BlendProfileIn;
			if (Anim->Montage_PlayWithBlendSettings(M, S, 1.0f, EMontagePlayReturnType::MontageLength, 0.0f, /*bStopAllMontages=*/true) <= 0.0f)
			{
				G.PendingAbort = FString::Printf(TEXT("trigger=notify: Montage_PlayWithBlendSettings(%s) refused (wrong skeleton for %s / no DefaultSlot?)"),
					*M->GetName(), *GetPathNameSafe(Sim->GetSkeletalMeshAsset()));
				return false;
			}
			// No auto blend-out for the ragdoll clip (2026-10-12, lead: a 4-5 frame jerk at the hand-off). The shove (1.3333 s, 0.25 s
			// blend-out) starts blending out at 1.0833 s, BEFORE its notify at 1.1026 s, so the last 2-3 steps blend back toward the
			// standing pose: the trigger pose is off and the momentum hand-off measured "standing back up" (pelvis +93 cm/s in +X while
			// the root motion ran ~79 cm/s in -X). The ragdoll replaces the montage at the notify; StartRagdoll's StopActiveMontages
			// still blends the montage out afterwards (bodiless bones only). Per instance - the asset is untouched. A deliberate
			// deviation from GASP, which carries ~1 frame of this blend at 60 fps.
			if (FAnimMontageInstance* PlayedInst = Anim->GetActiveInstanceForMontage(M))
			{
				PlayedInst->bEnableAutoBlendOut = false;
			}
			G.bMontagePlayed = true;
			G.MontagePlayStep = WStep;
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  [%s] MONTAGE PLAY %s @ step %d (blend-in %.3f s option %d mode %d; RootMotionMode %d) - driver frozen, the harness consumes the root motion (live) and writes the Traversing seam until the notify time %.4f s; root motion drained before the play %s"),
				RL(), *M->GetName(), WStep, S.Blend.BlendTime, static_cast<int32>(S.Blend.BlendOption), static_cast<int32>(S.BlendMode), ReadRootMotionMode(Anim), Notify,
				Ex.bHasRootMotion ? *Ex.GetRootMotionTransform().GetTranslation().ToCompactString() : TEXT("none"));
			return false; // its first advance is the next world tick
		}

		// GetInstanceForMontage, NOT GetActiveInstanceForMontage: the active lookup drops a montage once its auto blend-out
		// starts (DesiredWeight 0), and GASP's ragdoll notifies sit INSIDE the blend-out - the shove (1.3333 s, 0.25 s
		// blend-out) starts blending out at 1.0833 s = step 78, its notify is at 1.1026 s. Notifies still fire while a
		// montage blends out, so the position keeps counting until the instance is gone.
		const FAnimMontageInstance* Inst = Anim->GetInstanceForMontage(M);
		const float Pos = Inst ? Inst->GetPosition() : -1.0f;

		// APPLY (live): CMC's application, component-local -> world delta (SkeletalMeshComponent.cpp:4461-4492), onto the actor.
		FVector WorldT = FVector::ZeroVector;
		if (Ex.bHasRootMotion)
		{
			const FTransform W = Sim->ConvertLocalRootMotionToWorld(Ex.GetRootMotionTransform());
			WorldT = W.GetTranslation();
			const FQuat NewRot = (W.GetRotation() * Actor->GetActorQuat()).GetNormalized();
			Actor->SetActorLocationAndRotation(Actor->GetActorLocation() + WorldT, NewRot, false, nullptr, ETeleportType::None);
			G.MontageAppliedCm += WorldT.Size();
		}
		G.LastAppliedDelta = WorldT;

		// SEAM (P1, the montage consumer's): did the ABP fetch what the previous step wrote? Then write this step's.
		FString AbpDisplay, AbpFull;
		ReadAbpMovementMode(Anim, AbpDisplay, AbpFull);
		if (G.bSeamTraversing)
		{
			++G.TravChecked;
			const bool bOk = AbpDisplay == TEXT("Traversing");
			G.TravMismatch += bOk ? 0 : 1;
			if (!G.bTravLogged)
			{
				G.bTravLogged = true;
				UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  SEAM [%s] montage step %d: ABP CharacterProperties.MovementMode=%s (seam Traversing) %s"), RL(), WStep, *AbpFull, bOk ? TEXT("OK") : TEXT("MISMATCH"));
			}
		}
		{
			FTheatrePawnAnimOverride O;
			O.Mode = ETheatrePawnModeOverride::Traversing;
			O.bIsPlayingRootMotion = G.bMontageRootMotion;
			O.Velocity = WorldT / G.Dt;
			FHitResult Hit;
			O.GroundLocation = TraceSeamGround(Actor, Hit) ? FVector(Hit.ImpactPoint) : Driver->GetGroundLocation();
			Actor->SetAnimStateOverride(O);
			G.bSeamTraversing = true;
		}

		// The hand-off check (2026-10-12): the SIM pelvis' world velocity over this step, to compare with ragdoll step 1's.
		const FVector PelvisW = Sim->GetBoneIndex(GPelvisBone) != INDEX_NONE ? Sim->GetBoneLocation(GPelvisBone, EBoneSpaces::WorldSpace) : FVector::ZeroVector;
		const FVector PelvisV = G.bHavePrevMontagePelvis ? (PelvisW - G.PrevMontagePelvis) / G.Dt : FVector::ZeroVector;
		G.PrevMontagePelvis = PelvisW;
		G.bHavePrevMontagePelvis = true;
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  [%s] MONTAGE w=%d pos %.4f / notify %.4f weight %.3f%s | applied root motion %s (%.3f cm) | actor %s yaw %.3f | SIM pelvis %s velocity %s cm/s | ABP mode %s"),
			RL(), WStep, Pos, Notify, Inst ? Inst->GetWeight() : -1.0f, (Inst && Inst->IsStopped()) ? TEXT(" BLENDING OUT") : TEXT(""),
			*V3(WorldT), WorldT.Size(), *V3(Actor->GetActorLocation()), Actor->GetActorRotation().Yaw, *V3(PelvisW), *V3(PelvisV), *AbpDisplay);

		if (!Inst)
		{
			G.PendingAbort = FString::Printf(TEXT("trigger=notify: %s is no longer active at step %d, before its notify time %.4f s (stopped / blended out by something?)"), *M->GetName(), WStep, Notify);
			return false;
		}
		if (Pos >= Notify)
		{
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  [%s] TRIGGER REACHED @ step %d (%d steps after the play): montage pos %.4f >= notify %.4f (overshoot %.4f s; one step = %.4f s) -> ARM now; the first simulated physics step is the next world tick (GASP: the notify's own frame - doc 78 §2.5's +-1 step)"),
				RL(), WStep, WStep - G.MontagePlayStep, Pos, Notify, Pos - Notify, G.Dt);
			return true;
		}
		// Not this step: snapshot the pose, so the StartRagdoll on the trigger step (the next frame at the earliest) can hand the
		// anim's last-step velocity to the bodies (the proxy's MOMENTUM HAND-OFF).
		Actor->CaptureRagdollPrevPose();
		const int32 MaxWait = FMath::CeilToInt((Notify + GTriggerWaitSlackSeconds) / G.Dt);
		if (WStep - G.MontagePlayStep > MaxWait)
		{
			G.PendingAbort = FString::Printf(TEXT("trigger=notify: %s reached only %.4f s after %d steps, notify at %.4f s - never triggered"), *M->GetName(), Pos, WStep - G.MontagePlayStep, Notify);
		}
		return false;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// SP2 GET-UP (2026-10-12, getup=1)
	// -----------------------------------------------------------------------------------------------------------------

	/**
	 * The exit, in the post-actor tick of the step the proxy reported AT REST (or hit the 6 s cap): the same frame as that step's
	 * TG_PostPhysics blend + flip, which ExitRagdollToGetUp requires. One attempt per trial; a refusal leaves the ragdoll running.
	 */
	static void DoGetUpExit(ATheatreCharacterProxy* Actor, USkeletalMeshComponent* Sim, int32 Step)
	{
		G.bGetUpExited = true;
		const FTheatreRagdollStats St = Actor->GetRagdollStats();
		const bool bCap = St.RestStep == INDEX_NONE;
		const int32 UsersBefore = FTheatreEditorPhysicsStepper::NumUsers();
		FTheatreGetUpResult R;
		const bool bOk = Actor->ExitRagdollToGetUp(R);
		G.GetUp = R;
		G.GetUpExitStep = Step;
		if (!bOk)
		{
			G.bGetUpRefused = true;
			UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("  [%s] GETUP REFUSED at record step %d (%s): %s - the ragdoll runs on to the end of the trial."),
				RL(), Step, bCap ? TEXT("the 6 s cap") : TEXT("at rest"), *R.Refusal);
			return;
		}
		G.GetUpMontage = TStrongObjectPtr<UAnimMontage>(R.Montage);
		G.bGetUpActive = true;
		// StopRagdoll (inside the exit) put the harness's Traversing seam back and the get-up replaced it with GetUp: the get-up owns the
		// seam now, cleared by EndGetUp - not by the spike's DISARM.
		G.bSeamTraversing = false;

		// S2-P6 at the hand-off: StopRagdoll ran inside ExitRagdollToGetUp; the only expected difference from the pre-Start pawn is the
		// get-up's own seam (GetUp). The driver tick must match: the get-up freezes it again, from the value StopRagdoll put back.
		if (G.PreStart.bValid && !G.bRestoreChecked)
		{
			G.bRestoreChecked = true;
			bool bPass = false;
			G.RestoreVerdict = CompareRestore(G.PreStart, CaptureRestore(Actor), bPass, static_cast<int32>(ETheatrePawnModeOverride::GetUp));
			const FString Line = FString::Printf(TEXT("RAGDOLL RESTORE CHECK [%s] (S2-P6, exit path: get-up hand-off at ragdoll step %d, %s): before StartRagdoll vs after StopRagdoll inside ExitRagdollToGetUp -> %s"),
				RL(), St.Steps, bCap ? TEXT("6 s cap, NOT at rest") : *FString::Printf(TEXT("rest reached at step %d"), St.RestStep), *G.RestoreVerdict);
			if (bPass)
			{
				UE_LOG(LogTheatreRagdollSpike, Log, TEXT("%s"), *Line);
			}
			else
			{
				UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("%s"), *Line);
			}
		}

		// The montage spike's ROOT-MOTION MODE rule (as at the trigger montage): a mode that extracts no montage root motion would leave the
		// get-up standing up on the spot.
		UAnimInstance* Anim = Sim->GetAnimInstance();
		const int32 Mode = ReadRootMotionMode(Anim);
		if (Anim && Mode != ERootMotionMode::RootMotionFromMontagesOnly && Mode != ERootMotionMode::RootMotionFromEverything)
		{
			Anim->SetRootMotionMode(ERootMotionMode::RootMotionFromMontagesOnly);
			UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("  [%s] ABP RootMotionMode was %d (no montage root motion extracted) -> RootMotionFromMontagesOnly for the get-up."), RL(), Mode);
		}
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  [%s] GETUP EXIT @ record step %d (ragdoll step %d, %s): %s @ %.4f s (rolling %d, COM planar %.2f cm/s) | %s | stepper users %d -> %d (released at StopRagdoll: expected 0) | rest rule %s | %s"),
			RL(), Step, St.Steps, bCap ? TEXT("6 s CAP - did not settle") : TEXT("at rest"), *GetNameSafe(R.Montage), R.StartTime, R.bRollingGetup ? 1 : 0, R.ComPlanarSpeedCmS,
			*R.ContextText, UsersBefore, FTheatreEditorPhysicsStepper::NumUsers(), SpikeRestRuleName(G.RestRule), GGetUpYawTag);
	}

	/**
	 * Every post-tick while the get-up plays: the harness is the montage consumer (the trigger montage's `live` path) - the extracted root
	 * motion is applied to the actor, the GetUp seam gets the applied velocity + a live ground trace, the ABP's MovementMode is checked
	 * (OnGround from the first fetch after the exit), and when the montage instance is gone (completed or fully blended out) EndGetUp.
	 */
	static void TickGetUpConsumer(ATheatreCharacterProxy* Actor, USkeletalMeshComponent* Sim, const FRootMotionMovementParams& Ex, int32 Step)
	{
		UAnimInstance* Anim = Sim->GetAnimInstance();
		UAnimMontage* M = G.GetUpMontage.Get();
		const int32 E = Step - G.GetUpExitStep; // 1 = the first step after the exit
		FVector WorldT = FVector::ZeroVector;
		double DYaw = 0.0;
		if (Ex.bHasRootMotion)
		{
			// CMC's application (SkeletalMeshComponent.cpp:4461-4492), as TickMontageUntilTrigger does.
			const FTransform W = Sim->ConvertLocalRootMotionToWorld(Ex.GetRootMotionTransform());
			WorldT = W.GetTranslation();
			DYaw = W.GetRotation().Rotator().Yaw;
			const FQuat NewRot = (W.GetRotation() * Actor->GetActorQuat()).GetNormalized();
			Actor->SetActorLocationAndRotation(Actor->GetActorLocation() + WorldT, NewRot, false, nullptr, ETeleportType::None);
			G.GetUpAppliedCm += WorldT.Size();
			G.GetUpAppliedYawDeg += FMath::Abs(DYaw);
		}
		const FAnimMontageInstance* Inst = (Anim && M) ? Anim->GetInstanceForMontage(M) : nullptr; // incl. blending out
		FString AbpDisplay, AbpFull;
		ReadAbpMovementMode(Anim, AbpDisplay, AbpFull);
		if (Actor->IsGettingUp())
		{
			++G.GetUpChecked;
			const bool bOk = AbpDisplay == TEXT("OnGround");
			G.GetUpMismatch += bOk ? 0 : 1;
			if (!G.bGetUpSeamLogged)
			{
				G.bGetUpSeamLogged = true;
				UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  SEAM [%s] e+%d (the first ABP fetch after the exit): IsRagdoll %d IsTraversing %d seam mode %d | ABP CharacterProperties.MovementMode=%s -> %s |%s"),
					RL(), E, Actor->IsRagdoll() ? 1 : 0, Actor->IsTraversing() ? 1 : 0, static_cast<int32>(Actor->GetAnimStateOverride().Mode), *AbpFull,
					bOk ? TEXT("the anim instance SEES OnGround (doc 78 Q5)") : TEXT("MISMATCH"), *StateMachineText(Anim));
			}
		}
		if (E >= 1 && E <= 3)
		{
			const FString Sm = StateMachineText(Anim);
			G.GetUpSmText += FString::Printf(TEXT(" e+%d:%s"), E, *Sm);
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  GETUP [%s] e+%d (record step %d): montage pos %.4f weight %.3f%s | applied root motion %s (%.3f cm) yaw %.3f | ABP mode %s |%s"),
				RL(), E, Step, Inst ? Inst->GetPosition() : -1.0f, Inst ? Inst->GetWeight() : -1.0f, (Inst && Inst->IsStopped()) ? TEXT(" BLENDING OUT") : TEXT(""),
				*V3(WorldT), WorldT.Size(), DYaw, *AbpDisplay, *Sm);
		}
		if (Inst && Inst->IsStopped() && G.GetUpBlendOutStep == INDEX_NONE)
		{
			G.GetUpBlendOutStep = Step;
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  GETUP [%s] blend-out started at record step %d (e+%d): montage pos %.4f weight %.3f | ABP mode %s"),
				RL(), Step, E, Inst->GetPosition(), Inst->GetWeight(), *AbpDisplay);
		}
		if (Actor->IsGettingUp())
		{
			FTheatrePawnAnimOverride O;
			O.Mode = ETheatrePawnModeOverride::GetUp;
			O.bIsPlayingRootMotion = M && M->HasRootMotion();
			O.Velocity = WorldT / G.Dt;
			FHitResult Hit;
			O.GroundLocation = TraceSeamGround(Actor, Hit) ? FVector(Hit.ImpactPoint) : Actor->GetAnimGroundLocation();
			Actor->SetAnimStateOverride(O);
		}
		if (!Inst)
		{
			Actor->EndGetUp(TEXT("get-up montage finished (spike consumer)"));
			G.bGetUpActive = false;
			G.bGetUpDone = true;
			G.GetUpEndStep = Step;
			// The pawn handed back: everything as before StartRagdoll except the seam, which ends CLEARED (doc 78 §2.8 step 8; the
			// pre-Start value was the harness's Traversing for trigger=notify).
			bool bPass = false;
			G.GetUpEndVerdict = CompareRestore(G.PreStart, CaptureRestore(Actor), bPass, static_cast<int32>(ETheatrePawnModeOverride::None));
			const FString Line = FString::Printf(TEXT("RAGDOLL GETUP END CHECK [%s] at record step %d (e+%d; blend-out from step %d): before StartRagdoll vs after EndGetUp (seam expected None) -> %s | stepper engaged %d users %d"),
				RL(), Step, E, G.GetUpBlendOutStep, *G.GetUpEndVerdict, FTheatreEditorPhysicsStepper::IsEngaged() ? 1 : 0, FTheatreEditorPhysicsStepper::NumUsers());
			if (bPass)
			{
				UE_LOG(LogTheatreRagdollSpike, Log, TEXT("%s"), *Line);
			}
			else
			{
				UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("%s"), *Line);
			}
		}
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Teardown
	// -----------------------------------------------------------------------------------------------------------------

	static void Report();

	/** Every exit path ends here (finish, cancel, abort, timeout, stall, world cleanup, editor exit). Idempotent. */
	static void Finish(const FString& Why, bool bOk)
	{
		if (!G.bActive)
		{
			return;
		}
		G.bActive = false;
		G.bManualStep = false;
		if (GPrevParallelBlend != INDEX_NONE)
		{
			if (IConsoleVariable* CV = IConsoleManager::Get().FindConsoleVariable(TEXT("a.ParallelBlendPhysics")))
			{
				CV->Set(GPrevParallelBlend, ECVF_SetByConsole);
			}
			GPrevParallelBlend = INDEX_NONE;
		}
		FWorldDelegates::OnWorldPostActorTick.Remove(G.PostTickHandle);
		FWorldDelegates::OnWorldCleanup.Remove(G.CleanupHandle);
		FCoreDelegates::OnEnginePreExit.Remove(G.ExitHandle);
		for (const TPair<TWeakObjectPtr<AUsdStageActor>, FDelegateHandle>& H : G.StageHooks)
		{
			if (AUsdStageActor* Stage = H.Key.Get())
			{
				Stage->OnStageChanged.Remove(H.Value);
			}
		}
		G.StageHooks.Reset();
		if (FPhysScene_Chaos* Scene = LiveScene())
		{
			Scene->OnPhysSceneStep.Remove(G.SceneStepHandle);
		}
		G.SceneStepHandle.Reset();
		G.Scene = nullptr;
		DestroyTrialActors(bOk ? TEXT("run end") : TEXT("exit"));
		RestoreWorldFlag(bOk ? TEXT("run end") : TEXT("exit"));
		G.Montage.Reset(); // the strong reference held the trigger montage loaded for the run only
		G.GetUpMontage.Reset();
		GClock.Restore(); // the core ticker unregisters itself by returning false once bActive is clear
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  RagdollSpike finished: %s (fixed time step restored to %d, %.4fs; scene hook removed; proxy + cube destroyed)"),
			*Why, GClock.GetPrevUseFixedTimeStep() ? 1 : 0, GClock.GetPrevFixedDeltaTime());
		if (bOk)
		{
			Report();
		}
		else
		{
			UE_LOG(LogTheatreRagdollSpike, Error, TEXT("=== RagdollSpike PROBE END ABORTED: %s ==="), *Why);
		}
	}

	static void OnWorldCleanup(UWorld* World, bool /*bSessionEnded*/, bool /*bCleanupResources*/)
	{
		if (G.bActive && World == G.World.Get())
		{
			Finish(TEXT("the editor world is being cleaned up (map change?)"), false);
		}
	}

	static void OnEnginePreExit()
	{
		Finish(TEXT("the editor is exiting"), false);
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Per step
	// -----------------------------------------------------------------------------------------------------------------

	static void OnPostActorTick(UWorld* World, ELevelTick /*TickType*/, float DeltaSeconds)
	{
		if (!G.bActive || G.bPendingSpawn || G.bTrialDone || !G.PendingAbort.IsEmpty() || World != G.World.Get())
		{
			return;
		}
		ATheatreCharacterProxy* Actor = G.Actor.Get();
		AStaticMeshActor* Cube = G.Cube.Get();
		USkeletalMeshComponent* Sim = Actor ? Actor->GetSimMesh() : nullptr;
		USkeletalMeshComponent* Vis = Actor ? Actor->GetVisibleMesh() : nullptr;
		if (!Sim || !Vis || !Cube)
		{
			G.PendingAbort = TEXT("the proxy (or its meshes) / the cube went away mid-trial");
			return;
		}
		G.LastTickWall = FPlatformTime::Seconds();

		// This tick's scene callbacks (OnStartFrame runs inside this world tick, before the post-actor tick).
		const FDtStats TickDts = G.PendingDts;
		int32 TickManual = G.PendingManual;
		G.PendingDts = FDtStats();
		G.PendingManual = 0;
		int32 TickFlips = 0;
		if (G.bProd)
		{
			// prod=1: the production stepper's advances this world tick feed the same "manual advances" column (S2-P3:
			// exactly 1 per armed tick), and the proxy's pose-path flips get their own (exactly 1 per armed tick).
			const int64 StepsNow = FTheatreEditorPhysicsStepper::GetStepCount();
			TickManual = static_cast<int32>(StepsNow - G.ProdStepCountSeen);
			G.ProdStepCountSeen = StepsNow;
			const int32 FlipsNow = Actor->GetRagdollPoseFlipCount();
			TickFlips = FlipsNow - G.ProdFlipsSeen;
			G.ProdFlipsSeen = FlipsNow;
		}

		// STRICT OFF-DT (the baker's rule): the step already ran - count it and abort.
		if (!G.OffDt.Account(DeltaSeconds))
		{
			G.PendingAbort = FString::Printf(TEXT("off-dt world tick %d (trial %s): delta %.6fs != fixed %.6fs"), G.WorldTicks, RL(), DeltaSeconds, G.Dt);
			return;
		}
		const int32 Tick = G.WorldTicks++;
		const int32 WStep = Tick - (G.PreRollSteps - 1); // world step since the pre-roll ended
		if (WStep < 0)
		{
			G.PreRollDts.Merge(TickDts);
			return; // pre-roll: the ABP settles, nothing armed
		}
		if (G.ArmedAtStep == INDEX_NONE)
		{
			// Waiting for the trigger (trigger=N: standing; trigger=notify: the montage plays). For the probes these ticks are
			// more pre-roll: nothing is recorded until the trigger step, which becomes record step 0 (ARM), as trigger=now's step 0.
			const bool bTrigger = G.Trigger == ETrigger::Notify ? TickMontageUntilTrigger(Actor, Sim, WStep) : WStep >= G.TriggerStep;
			if (!bTrigger)
			{
				G.PreRollDts.Merge(TickDts);
				return;
			}
			G.ArmedAtStep = WStep;
		}
		else if (G.Trigger == ETrigger::Notify || G.bGetUpActive)
		{
			const FRootMotionMovementParams Ex = Sim->ConsumeRootMotion();
			if (G.bGetUpActive)
			{
				// SP2 GET-UP: the get-up montage owns the root - applied by the harness (its consumer), not discarded.
				TickGetUpConsumer(Actor, Sim, Ex, WStep - G.ArmedAtStep);
			}
			else if (Ex.bHasRootMotion)
			{
				// After the trigger the ragdoll owns the root: keep draining the montage's extracted root motion, and discard it.
				++G.DiscardedRootSteps;
				G.DiscardedRootCm += Ex.GetRootMotionTransform().GetTranslation().Size();
			}
		}
		const int32 Step = WStep - G.ArmedAtStep; // record step: 0 = the trigger / ARM step

		FStepRec Rec;
		Rec.Step = Step;
		Rec.Dts = TickDts;
		Rec.ManualAdvances = TickManual;
		Rec.PoseFlips = TickFlips;
		UStaticMeshComponent* SM = Cube->GetStaticMeshComponent();
		Rec.CubeZ = SM->GetComponentLocation().Z;
		const FBodyInstance* CubeBody = SM->GetBodyInstance();
		Rec.CubeBodyZ = (CubeBody && CubeBody->IsValidBodyInstance()) ? CubeBody->GetUnrealWorldTransform().GetLocation().Z : Rec.CubeZ;
		Rec.bCubeSim = SM->IsSimulatingPhysics();
		if (G.bForceBlend && G.bArmed && ReadCVarFloat(TEXT("a.ParallelBlendPhysics"), 1.0f) != 0.0f)
		{
			// Never take the parallel path from here (it asserts: FTickFunction::GetCompletionHandle, TickTaskManager.cpp:2554 -
			// the 2026-10-10 crash, when the console block's trailing "a.ParallelBlendPhysics 1" ran before the first armed step).
			G.PendingAbort = TEXT("forceblend: a.ParallelBlendPhysics is not 0 at the armed step - the blend would take the parallel path and assert; not called");
			return;
		}
		if (G.bForceBlend && G.bArmed)
		{
			// forceblend (2026-10-10, after drawbodies proved the BODIES land and the MESH does not): Theatre runs the engine's
			// own physics->bones blend itself, here, after the world tick (the physics results are synced by now). Serial path
			// only - a.ParallelBlendPhysics 0 is enforced at the command - because the parallel path parks its completion on
			// the calling tick function's handle (PhysAnim.cpp BlendInPhysicsInternal), and there is none here. If the mesh
			// then lies on the bodies, the engine's EndPhysics blend is not reaching the pose in the editor world.
			// BLENDTRACE (2026-10-10, forceblend run 1 left the gap unchanged): what the blend sees and what it changes, around
			// the call. PerformBlendPhysicsBones returns early with no bone-space transforms (PhysAnim.cpp ~:155-163) and skips a
			// body whose PhysicsBlendWeight is 0 or IsPhysicsDisabled (~:302-314).
			const FBodyInstance* PB0 = Sim->GetBodyInstance(GPelvisBone);
			const int32 PIdx = Sim->GetBoneIndex(GPelvisBone);
			const FVector BoneBefore = PIdx != INDEX_NONE ? Sim->GetBoneLocation(GPelvisBone, EBoneSpaces::WorldSpace) : FVector::ZeroVector;
			const FVector CSBefore = Sim->GetComponentSpaceTransforms().IsValidIndex(PIdx) ? Sim->GetComponentSpaceTransforms()[PIdx].GetLocation() : FVector::ZeroVector;
			const int32 NumBS = Sim->GetBoneSpaceTransforms().Num();
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			Sim->BlendInPhysics(Sim->PrimaryComponentTick);
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
			// BLENDTRACE run (2026-10-10) proved the blend writes NOTHING visible: pelvis CS identical before/after with every
			// precondition met. The blend writes the EDITABLE half of the double-buffered component-space pose and relies on
			// FinalizeBoneTransform to flip it - which only flips when bNeedToFlipSpaceBaseBuffers is set
			// (SkinnedMeshComponent.cpp ~:4902). In an EWorldType::Editor world RefreshBoneTransforms already finalized (and
			// flipped) the ANIMATED pose this tick (SkeletalMeshComponent.cpp ~:3351, "in editor there is no physics tick
			// group"), so the flag is clear and the physics pose stays in the buffer nobody reads. ApplyEditedComponentSpaceTransforms
			// (WITH_EDITOR, public; "Called after modifying Component Space Transforms externally") forces exactly one flip.
			Sim->ApplyEditedComponentSpaceTransforms();
			const int32 BStep = Step;
			if (BStep <= 3 || BStep % 72 == 0)
			{
				const FVector BoneAfter = PIdx != INDEX_NONE ? Sim->GetBoneLocation(GPelvisBone, EBoneSpaces::WorldSpace) : FVector::ZeroVector;
				const FVector CSAfter = Sim->GetComponentSpaceTransforms().IsValidIndex(PIdx) ? Sim->GetComponentSpaceTransforms()[PIdx].GetLocation() : FVector::ZeroVector;
				const FVector BodyAt = (PB0 && PB0->IsValidBodyInstance()) ? PB0->GetUnrealWorldTransform().GetLocation() : FVector::ZeroVector;
				UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  BLENDTRACE [%s] s=%d: bone-space transforms %d | pelvis body weight %.3f simulating %d physicsDisabled %d | bBlendPhysics %d collision %d | pelvis CS %s -> %s | pelvis bone %s -> %s | pelvis body %s (gap after %.2f cm) | comp %s"),
					RL(), BStep, NumBS, PB0 ? PB0->PhysicsBlendWeight : -1.0f, PB0 && PB0->IsInstanceSimulatingPhysics() ? 1 : 0, PB0 && PB0->IsPhysicsDisabled() ? 1 : 0,
					Sim->bBlendPhysics ? 1 : 0, static_cast<int32>(Sim->GetCollisionEnabled()), *V3(CSBefore), *V3(CSAfter), *V3(BoneBefore), *V3(BoneAfter), *V3(BodyAt),
					FVector::Dist(BoneAfter, BodyAt), *V3(Sim->GetComponentLocation()));
			}
		}
		Rec.SimPelvis = Sim->GetBoneIndex(GPelvisBone) != INDEX_NONE ? Sim->GetBoneLocation(GPelvisBone, EBoneSpaces::WorldSpace) : FVector::ZeroVector;
		Rec.VisPelvis = Vis->GetBoneIndex(GPelvisBone) != INDEX_NONE ? Vis->GetBoneLocation(GPelvisBone, EBoneSpaces::WorldSpace) : FVector::ZeroVector;
		Rec.SimBodiesSimulating = CountSimulating(Sim);
		{
			double Unused = 0.0;
			FName UnusedBone;
			ScanBodies(Sim, G.Feet.Z, Rec, Unused, UnusedBone);
			if (G.bDrawBodies)
			{
				// Each body's AABB as the PHYSICS body reports it (GetBodyBounds), green; the pelvis body red. Lives 2 steps.
				for (const FBodyInstance* BI : Sim->Bodies)
				{
					if (BI && BI->IsValidBodyInstance())
					{
						const FBox B = BI->GetBodyBounds();
						const bool bPelvis = Sim->GetBoneName(BI->InstanceBoneIndex) == GPelvisBone;
						DrawDebugBox(World, B.GetCenter(), B.GetExtent(), bPelvis ? FColor::Red : FColor::Green, false, static_cast<float>(2.0 * G.Dt), 0, 1.0f);
					}
				}
			}
			const FBodyInstance* PB = Sim->GetBodyInstance(GPelvisBone);
			Rec.SimPelvisBody = (PB && PB->IsValidBodyInstance()) ? PB->GetUnrealWorldTransform().GetLocation() : Rec.SimPelvis;
			Rec.SimCompLoc = Sim->GetComponentLocation();
			Rec.SimCompRot = Sim->GetComponentRotation();
			const int32 PelvisIdx = Sim->GetBoneIndex(GPelvisBone);
			Rec.PelvisCS = (PelvisIdx != INDEX_NONE && Sim->GetComponentSpaceTransforms().IsValidIndex(PelvisIdx)) ? Sim->GetComponentSpaceTransforms()[PelvisIdx].GetLocation() : FVector::ZeroVector;
			Rec.SimPelvisBodyRot = (PB && PB->IsValidBodyInstance()) ? PB->GetUnrealWorldTransform().GetRotation() : FQuat::Identity;
			Rec.ColliderLoc = Actor->GetCollider() ? Actor->GetCollider()->GetComponentLocation() : FVector::ZeroVector;
			Rec.FollowXYErr = FVector::Dist2D(Rec.ColliderLoc, Rec.SimPelvisBody);
			Rec.bRagdolling = Actor->IsRagdolling();
			Rec.bGetUp = G.bGetUpActive;
			Rec.ActorLoc = Actor->GetActorLocation();
			Rec.ActorYaw = Actor->GetActorRotation().Yaw;
			Rec.SimPelvisRot = PelvisIdx != INDEX_NONE ? Sim->GetBoneQuaternion(GPelvisBone, EBoneSpaces::WorldSpace) : FQuat::Identity;
		}
		{
			// SEAM (doc 78 §4.4): the ABP's own copy of MovementMode, fetched from Get_PropertiesForAnimation during THIS world tick's
			// SIM mesh tick (game thread, Update_PropertiesFromCharacter). StartRagdoll ran in the previous post-tick, so from record
			// step 1 on the fetch must have seen IsRagdoll() == true -> Movement Mode Ragdoll (the lead's §4.1 BP edit).
			FString AbpFull;
			ReadAbpMovementMode(Sim->GetAnimInstance(), Rec.AbpMode, AbpFull);
			if (G.bProd && Step >= 1 && Actor->IsRagdolling())
			{
				++G.RagChecked;
				const bool bOk = Rec.AbpMode == TEXT("Ragdoll");
				G.RagMismatch += bOk ? 0 : 1;
				if (bOk && G.RagFirstOk == INDEX_NONE)
				{
					G.RagFirstOk = Step;
				}
				if (!G.bRagLogged)
				{
					G.bRagLogged = true;
					const FTheatrePawnAnimOverride& O = Actor->GetAnimStateOverride();
					UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  SEAM [%s] s=%d (the first ABP fetch after StartRagdoll): IsRagdoll %d IsTraversing %d | proxy seam mode %d velocity %s ground %s | ABP CharacterProperties.MovementMode=%s -> %s |%s"),
						RL(), Step, Actor->IsRagdoll() ? 1 : 0, Actor->IsTraversing() ? 1 : 0, static_cast<int32>(O.Mode), *V3(O.Velocity), *V3(O.GroundLocation), *AbpFull,
						bOk ? TEXT("the anim instance SEES Ragdoll") : TEXT("MISMATCH - the BP's Get_PropertiesForAnimation does not map Is Ragdoll (doc 78 §4.1), or the ABP did not fetch"),
						*StateMachineText(Sim->GetAnimInstance()));
				}
			}
		}

		// VISIBLE probe (2026-10-11, prod=1): Manny is the captured mesh. Its pelvis vs the pelvis BODY (expected ~0 apart from
		// the retarget offset) and vs the SIM pelvis bone (the retarget offset itself; constant if Manny is in the same frame).
		const double VisBodyGap = FVector::Dist(Rec.VisPelvis, Rec.SimPelvisBody);
		const double VisSimDelta = FVector::Dist(Rec.VisPelvis, Rec.SimPelvis);
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  [%s] s=%d t=%.4f | scene dt: %s | manual %d | cube z %.3f (body %.3f) sim %d | SIM pelvis %s | VIS pelvis %s | sim bodies simulating %d | fastest body %s %.1f cm/s | lowest body %s Z %.2f | pelvis bone-body gap %.2f cm | SIM comp %s rot %s | pelvis CS %s | VIS-body gap %.2f cm | VIS-SIM pelvis %.2f cm | pose flips %d | collider %s, XY off the pelvis body %.3f cm | ABP mode %s"),
			RL(), Step, Step * G.Dt, *Rec.Dts.Text(), Rec.ManualAdvances, Rec.CubeZ, Rec.CubeBodyZ, Rec.bCubeSim ? 1 : 0,
			*V3(Rec.SimPelvis), *V3(Rec.VisPelvis), Rec.SimBodiesSimulating, *Rec.MaxSpeedBone.ToString(), Rec.MaxBodySpeed, *Rec.MinZBone.ToString(), Rec.MinBodyZ, FVector::Dist(Rec.SimPelvis, Rec.SimPelvisBody),
			*V3(Rec.SimCompLoc), *Rec.SimCompRot.ToCompactString(), *V3(Rec.PelvisCS), VisBodyGap, VisSimDelta, Rec.PoseFlips, *V3(Rec.ColliderLoc), Rec.FollowXYErr, *Rec.AbpMode);
		if (G.bProd && (Step <= 3 || Step % 72 == 0))
		{
			// PRODTRACE: the BLENDTRACE cadence for the production path. Nothing is blended here (the proxy did it, ahead of
			// VisibleManny); this reads what the production path left behind.
			const FBodyInstance* PBt = Sim->GetBodyInstance(GPelvisBone);
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  PRODTRACE [%s] s=%d: ragdolling %d | stepper engaged %d users %d, advances this tick %d, last dt %.7f | pose flips this tick %d (total %d) | SIM transform mode %d (1 = kinematic) | pelvis body weight %.3f simulating %d | pelvis CS %s | SIM pelvis bone %s | pelvis body %s (SIM gap %.2f cm) | VIS pelvis %s (VIS-body %.2f cm, VIS-SIM %.2f cm) | SIM comp %s rot %s"),
				RL(), Step, Actor->IsRagdolling() ? 1 : 0, FTheatreEditorPhysicsStepper::IsEngaged() ? 1 : 0, FTheatreEditorPhysicsStepper::NumUsers(), Rec.ManualAdvances,
				FTheatreEditorPhysicsStepper::GetLastStepDt(), Rec.PoseFlips, Actor->GetRagdollPoseFlipCount(), static_cast<int32>(Sim->PhysicsTransformUpdateMode.GetValue()),
				PBt ? PBt->PhysicsBlendWeight : -1.0f, PBt && PBt->IsInstanceSimulatingPhysics() ? 1 : 0, *V3(Rec.PelvisCS), *V3(Rec.SimPelvis), *V3(Rec.SimPelvisBody),
				FVector::Dist(Rec.SimPelvis, Rec.SimPelvisBody), *V3(Rec.VisPelvis), VisBodyGap, VisSimDelta, *V3(Rec.SimCompLoc), *Rec.SimCompRot.ToCompactString());
		}
		if (G.bGetUpDone)
		{
			// Back to OnGround / idle after the get-up (seam cleared: IsTraversing / IsRagdoll false -> the BP's OnGround).
			++G.IdleChecked;
			G.IdleMismatch += Rec.AbpMode == TEXT("OnGround") ? 0 : 1;
		}
		G.Recs.Add(Rec);

		// SP2 GET-UP: exit on the step the proxy reports AT REST (or the 6 s cap) - this post-actor tick runs after the step's TG_PostPhysics
		// blend + flip, so the snapshot and the pose history read THIS step's physics pose (ExitRagdollToGetUp refuses anything else).
		if (G.bGetUp && !G.bGetUpExited && Step >= 1 && Actor->IsRagdolling())
		{
			const FTheatreRagdollStats& St = Actor->GetRagdollStats();
			if (St.RestStep != INDEX_NONE || St.bSettleCapReached)
			{
				DoGetUpExit(Actor, Sim, Step);
			}
		}

		if (Step == 0)
		{
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE (c) [%s] PRE-ROLL (%d world ticks, nothing armed; %d of them waiting for the trigger): scene dt %s"),
				RL(), G.PreRollSteps - 1 + G.ArmedAtStep, G.ArmedAtStep, *G.PreRollDts.Text());
			Arm();
		}
		else if (Step >= G.Steps || (G.bGetUpDone && Step >= G.GetUpEndStep + GGetUpHoldSteps))
		{
			G.bTrialDone = true;
		}
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Per-trial report + CSV
	// -----------------------------------------------------------------------------------------------------------------

	static void WriteTrialCsv()
	{
		FString Csv = TEXT("trial,step,t,scene_calls,scene_dt_zero,scene_dt_fixed,scene_dt_other,scene_dt_sum,manual_advances,cube_z,cube_body_z,cube_sim,sim_pelvis_x,sim_pelvis_y,sim_pelvis_z,vis_pelvis_x,vis_pelvis_y,vis_pelvis_z,sim_bodies_simulating,max_body_speed,max_speed_bone,min_body_z,min_z_bone,sim_pelvis_body_x,sim_pelvis_body_y,sim_pelvis_body_z,pelvis_bone_body_gap,sim_comp_x,sim_comp_y,sim_comp_z,sim_comp_pitch,sim_comp_yaw,sim_comp_roll,pelvis_cs_x,pelvis_cs_y,pelvis_cs_z,vis_pelvis_body_gap,vis_sim_pelvis_delta,pose_flips,pelvis_body_qx,pelvis_body_qy,pelvis_body_qz,pelvis_body_qw,collider_x,collider_y,collider_z,follow_xy_err,abp_mode,ragdolling,getup,actor_x,actor_y,actor_z,actor_yaw\n");
		for (const FStepRec& R : G.Recs)
		{
			Csv += FString::Printf(TEXT("%s,%d,%.5f,%d,%d,%d,%d,%.7f,%d,%.5f,%.5f,%d,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%d,%.3f,%s,%.5f,%s,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%d,%.7f,%.7f,%.7f,%.7f,%.5f,%.5f,%.5f,%.5f,%s,%d,%d,%.5f,%.5f,%.5f,%.5f\n"), RL(), R.Step, R.Step * G.Dt,
				R.Dts.Calls, R.Dts.AtZero, R.Dts.AtFixed, R.Dts.Other, R.Dts.Sum, R.ManualAdvances, R.CubeZ, R.CubeBodyZ, R.bCubeSim ? 1 : 0,
				R.SimPelvis.X, R.SimPelvis.Y, R.SimPelvis.Z, R.VisPelvis.X, R.VisPelvis.Y, R.VisPelvis.Z, R.SimBodiesSimulating,
				R.MaxBodySpeed, *R.MaxSpeedBone.ToString(), R.MinBodyZ, *R.MinZBone.ToString(),
				R.SimPelvisBody.X, R.SimPelvisBody.Y, R.SimPelvisBody.Z, FVector::Dist(R.SimPelvis, R.SimPelvisBody),
				R.SimCompLoc.X, R.SimCompLoc.Y, R.SimCompLoc.Z, R.SimCompRot.Pitch, R.SimCompRot.Yaw, R.SimCompRot.Roll,
				R.PelvisCS.X, R.PelvisCS.Y, R.PelvisCS.Z,
				FVector::Dist(R.VisPelvis, R.SimPelvisBody), FVector::Dist(R.VisPelvis, R.SimPelvis), R.PoseFlips,
				R.SimPelvisBodyRot.X, R.SimPelvisBodyRot.Y, R.SimPelvisBodyRot.Z, R.SimPelvisBodyRot.W, R.ColliderLoc.X, R.ColliderLoc.Y, R.ColliderLoc.Z,
				R.FollowXYErr, R.AbpMode.IsEmpty() ? TEXT("-") : *R.AbpMode,
				R.bRagdolling ? 1 : 0, R.bGetUp ? 1 : 0, R.ActorLoc.X, R.ActorLoc.Y, R.ActorLoc.Z, R.ActorYaw);
		}
		const FString Path = FPaths::Combine(SpikeDir(), FString::Printf(TEXT("ragdollspike-probe-%s-%s.csv"), RL(), *G.Stamp));
		const bool bOk = FFileHelper::SaveStringToFile(Csv, *Path);
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  per-step csv [%s] -> %s%s"), RL(), *Path, bOk ? TEXT("") : TEXT("  [WRITE FAILED]"));
	}

	/** The determinism file: the last run's summary PER CONFIGURATION (the key's hash in the name, so a run of another block does not
	 *  overwrite it), compared on the next run with the same configuration (the lead restarts the editor in between). */
	static FString DeterminismPath(const FString& Key)
	{
		return FPaths::Combine(SpikeDir(), FString::Printf(TEXT("ragdollspike-determinism-%08x.txt"), GetTypeHash(Key)));
	}

	/**
	 * SP2 GET-UP: records [0, n) are the trigger step + the ragdoll; a get-up appends its records after the exit step (whose record is the
	 * last ragdoll record = the snapshot frame). Every ragdoll probe reads [0, n). Without a get-up n == G.Recs.Num() (byte-identical).
	 */
	static int32 RagdollRecCount()
	{
		if (G.bGetUpExited && !G.bGetUpRefused && G.GetUpExitStep != INDEX_NONE)
		{
			for (int32 K = 0; K < G.Recs.Num(); ++K)
			{
				if (G.Recs[K].Step == G.GetUpExitStep)
				{
					return K + 1;
				}
			}
		}
		return G.Recs.Num();
	}

	/** prod=1 summary lines: trigger, SEAM, FOLLOW, REST, DETERMINISM (+ the previous run's line under the ruled tolerance). */
	static void ReportFallOnCommand(const FStepRec& R0, const FStepRec& RN)
	{
		const ATheatreCharacterProxy* Actor = G.Actor.Get();
		const FTheatreRagdollStats St = Actor ? Actor->GetRagdollStats() : FTheatreRagdollStats();
		const FString TriggerText = G.Trigger == ETrigger::Notify
			? FString::Printf(TEXT("notify (%s @ %.4f s on %s; ARM at post-pre-roll step %d, %d steps after the play; root motion applied before the trigger %.3f cm, drained + discarded after it %.3f cm over %d steps)"),
				*G.TriggerInfo.SourceNotifyClass.ToString(), G.TriggerInfo.NotifyTimeSec, *G.TriggerInfo.MontageName, G.ArmedAtStep, G.ArmedAtStep - G.MontagePlayStep,
				G.MontageAppliedCm, G.DiscardedRootCm, G.DiscardedRootSteps)
			: FString::Printf(TEXT("step (ARM at post-pre-roll step %d)"), G.ArmedAtStep);

		// SEAM (doc 78 §4.4): Ragdoll on every armed step from the first fetch after the trigger.
		const bool bSeamPass = G.RagChecked > 0 && G.RagMismatch == 0;
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE SEAM [%s]: trigger %s | ABP CharacterProperties.MovementMode while ragdolling: Ragdoll on %d of %d armed steps (first at step %d), mismatches %d -> %s | montage phase: Traversing read back on %d of %d steps (mismatches %d)"),
			RL(), *TriggerText, G.RagChecked - G.RagMismatch, G.RagChecked, G.RagFirstOk, G.RagMismatch,
			bSeamPass ? TEXT("PASS (the anim instance sees Ragdoll)") : TEXT("FAIL"), G.TravChecked - G.TravMismatch, G.TravChecked, G.TravMismatch);

		// FOLLOW (doc 78 §2.6 + S2-P10): the collider over the pelvis body after each step's follow; the bodies not dragged by it.
		double MaxXY = 0.0, ColliderPath = 0.0;
		int32 MaxXYStep = 0;
		const int32 NRF = RagdollRecCount(); // the ragdoll's records only (a get-up moves the collider by root motion, not by the follow)
		for (int32 K = 1; K < NRF; ++K)
		{
			if (G.Recs[K].FollowXYErr > MaxXY) { MaxXY = G.Recs[K].FollowXYErr; MaxXYStep = G.Recs[K].Step; }
			ColliderPath += FVector::Dist(G.Recs[K].ColliderLoc, G.Recs[K - 1].ColliderLoc);
		}
		const bool bFollowPass = MaxXY <= 0.01 && St.MaxBodyDragCm <= 0.001 && St.FollowSteps > 0;
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE FOLLOW [%s]: follow steps %d of %d ragdoll steps | collider XY off the pelvis body after the follow: max %.4f cm (step %d; <= 0.01) | S2-P10 pelvis body moved by the collider move: max %.4f cm (<= 0.001; a same-frame read - catches a teleport, not a kinematic target) | collider path %.2f cm (start %s -> end %s, net %.2f cm), largest single follow step %.3f cm | ground misses %d, last ground %s | %s -> %s"),
			RL(), St.FollowSteps, St.Steps, MaxXY, MaxXYStep, St.MaxBodyDragCm, ColliderPath, *V3(R0.ColliderLoc), *V3(RN.ColliderLoc),
			FVector::Dist(R0.ColliderLoc, RN.ColliderLoc), St.MaxFollowStepCm, St.FollowGroundMisses, *V3(St.LastFollowGround), *FollowYawText(St), bFollowPass ? TEXT("PASS") : TEXT("FAIL"));

		// REST (doc 78 §2.7, Q2 default).
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE REST [%s]: %s | at the last step: pelvis %.3f cm/s, fastest body %.3f cm/s%s"),
			RL(), St.RestStep != INDEX_NONE
				? *FString::Printf(TEXT("AT REST from ragdoll step %d (%.3f s after the trigger), confirmed at step %d"), St.RestOnsetStep, St.RestOnsetStep * G.Dt, St.RestStep)
				: TEXT("NOT at rest within the run (raise steps= or check the ENERGY line)"),
			St.LastPelvisSpeedCmS, St.LastMaxBodySpeedCmS, St.bSettleCapReached ? TEXT(" | the 6 s settle cap was reached") : TEXT(""));

		// DETERMINISM (RULED 0.5 cm / 1 deg across two launches): the final pelvis BODY, recorded while still ragdolling.
		const FVector Loc = RN.SimPelvisBody;
		const FQuat Rot = RN.SimPelvisBodyRot.GetNormalized();
		const FString Key = FString::Printf(TEXT("feet=%s trigger=%s montage=%s steps=%d cubeup=%.0f cubeside=%.0f"), *V3(G.Feet),
			G.Trigger == ETrigger::Notify ? TEXT("notify") : *FString::FromInt(G.TriggerStep), G.Trigger == ETrigger::Notify ? *G.TriggerInfo.MontageName : TEXT("-"),
			G.Steps, G.CubeUpCm, G.CubeSideCm) + RulesKeySuffix();
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL DETERMINISM [%s] %s | final step %d: pelvis body loc (%.4f, %.4f, %.4f) rot %s quat (%.6f, %.6f, %.6f, %.6f) | rest onset step %d | run %s"),
			RL(), *Key, RN.Step, Loc.X, Loc.Y, Loc.Z, *Rot.Rotator().ToCompactString(), Rot.X, Rot.Y, Rot.Z, Rot.W, St.RestOnsetStep, *G.Stamp);

		FString Prev;
		if (FFileHelper::LoadFileToString(Prev, *DeterminismPath(Key)))
		{
			TMap<FString, FString> P;
			TArray<FString> Lines;
			Prev.ParseIntoArrayLines(Lines);
			for (const FString& L : Lines)
			{
				FString K, V;
				if (L.Split(TEXT("="), &K, &V)) { P.Add(K, V); }
			}
			TArray<FString> Lv, Qv;
			P.FindRef(TEXT("loc")).ParseIntoArray(Lv, TEXT(","));
			P.FindRef(TEXT("quat")).ParseIntoArray(Qv, TEXT(","));
			if (P.FindRef(TEXT("key")) != Key)
			{
				UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL DETERMINISM [%s] vs previous run %s: NOT compared - different configuration (%s)."), RL(), *P.FindRef(TEXT("stamp")), *P.FindRef(TEXT("key")));
			}
			else if (Lv.Num() == 3 && Qv.Num() == 4)
			{
				const FVector PL(FCString::Atod(*Lv[0]), FCString::Atod(*Lv[1]), FCString::Atod(*Lv[2]));
				const FQuat PQ = FQuat(FCString::Atod(*Qv[0]), FCString::Atod(*Qv[1]), FCString::Atod(*Qv[2]), FCString::Atod(*Qv[3])).GetNormalized();
				const double DCm = FVector::Dist(PL, Loc);
				const double DDeg = FMath::RadiansToDegrees(PQ.AngularDistance(Rot));
				const bool bPass = DCm <= GDeterminismCm && DDeg <= GDeterminismDeg;
				UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL DETERMINISM [%s] vs previous run %s: pelvis %.4f cm (<= %.1f), %.4f deg (<= %.1f) | rest onset step %s vs %d -> %s (same process twice is a regression check only; the RULED gate is two LAUNCHES)"),
					RL(), *P.FindRef(TEXT("stamp")), DCm, GDeterminismCm, DDeg, GDeterminismDeg, *P.FindRef(TEXT("rest")), St.RestOnsetStep,
					bPass ? TEXT("PASS") : TEXT("FAIL"));
			}
		}
		else
		{
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL DETERMINISM [%s]: no previous run on disk (%s) - this run is the reference for the next."), RL(), *DeterminismPath(Key));
		}
		const FString Out = FString::Printf(TEXT("key=%s\nstamp=%s\nloc=%.6f,%.6f,%.6f\nquat=%.9f,%.9f,%.9f,%.9f\nrest=%d\n"),
			*Key, *G.Stamp, Loc.X, Loc.Y, Loc.Z, Rot.X, Rot.Y, Rot.Z, Rot.W, St.RestOnsetStep);
		if (!FFileHelper::SaveStringToFile(Out, *DeterminismPath(Key)))
		{
			UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("RAGDOLL DETERMINISM: could not write %s."), *DeterminismPath(Key));
		}
	}

	/** SP2 GET-UP summary (getup=1): the get-up itself, CONTINUITY across the hand-off, SEAM, the END check and a get-up DETERMINISM line. */
	static void ReportGetUp()
	{
		if (!G.bGetUp)
		{
			return;
		}
		if (!G.bGetUpExited)
		{
			UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("RAGDOLL GETUP [%s]: NOT REACHED - neither at rest (rule %s) nor at the 6 s cap within steps=%d; raise steps=. | %s"),
				RL(), SpikeRestRuleName(G.RestRule), G.Steps, GGetUpYawTag);
			return;
		}
		if (G.bGetUpRefused)
		{
			UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("RAGDOLL GETUP [%s]: REFUSED at record step %d - %s | %s"), RL(), G.GetUpExitStep, *G.GetUp.Refusal, GGetUpYawTag);
			return;
		}
		const int32 KE = RagdollRecCount() - 1; // the exit step's record = the snapshot frame (the last ragdoll record)
		const FStepRec& RE = G.Recs[KE];
		const FStepRec& RLast = G.Recs.Last();

		// CONTINUITY. Per-step jumps on the exit step and the next 3 (doc 78 S2-P4), against the largest VISIBLE pelvis step in the 0.5 s
		// before the exit. SNAPSHOT HOLD: the SIM pelvis in COMPONENT space at exit+1 vs the snapshot - the ABP's Blend Out Pose state is
		// the 'Ragdoll' snapshot, entered with a 0.0 s crossfade, so this is the "no re-seat pop by construction" claim, measured.
		double PreMaxVis = 0.0;
		for (int32 K = FMath::Max(1, KE - 35); K <= KE; ++K)
		{
			PreMaxVis = FMath::Max(PreMaxVis, FVector::Dist(G.Recs[K].VisPelvis, G.Recs[K - 1].VisPelvis));
		}
		double SimCm = 0.0, SimDeg = 0.0, VisCm = 0.0, RootCm = 0.0, RootDeg = 0.0;
		FString PerStep;
		for (int32 K = FMath::Max(1, KE); K <= FMath::Min(KE + 3, G.Recs.Num() - 1); ++K)
		{
			const FStepRec& A = G.Recs[K - 1];
			const FStepRec& B = G.Recs[K];
			const double SC = FVector::Dist(B.SimPelvis, A.SimPelvis);
			const double SD = FMath::RadiansToDegrees(B.SimPelvisRot.GetNormalized().AngularDistance(A.SimPelvisRot.GetNormalized()));
			const double VC = FVector::Dist(B.VisPelvis, A.VisPelvis);
			const double RC = FVector::Dist(B.ActorLoc, A.ActorLoc);
			const double RD = FMath::Abs(FRotator::NormalizeAxis(B.ActorYaw - A.ActorYaw));
			SimCm = FMath::Max(SimCm, SC);
			SimDeg = FMath::Max(SimDeg, SD);
			VisCm = FMath::Max(VisCm, VC);
			RootCm = FMath::Max(RootCm, RC);
			RootDeg = FMath::Max(RootDeg, RD);
			PerStep += FString::Printf(TEXT(" e%+d: SIM %.3f cm %.3f deg, VIS %.3f cm, root %.3f cm %.3f deg;"), K - KE, SC, SD, VC, RC, RD);
		}
		const bool bHave1 = KE + 1 < G.Recs.Num();
		const double HoldCm = bHave1 ? FVector::Dist(G.Recs[KE + 1].PelvisCS, RE.PelvisCS) : -1.0;
		const bool bHold = bHave1 && HoldCm <= GGetUpSnapshotHoldCm;
		const bool bAbs = VisCm <= GS2P4StepCm;
		const bool bRel = VisCm <= 1.5 * PreMaxVis;
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL GETUP CONTINUITY [%s] exit at record step %d:%s | max SIM pelvis %.3f cm / %.3f deg, VIS pelvis %.3f cm, root %.3f cm / %.3f deg | SNAPSHOT HOLD (SIM pelvis CS at e+1 vs the snapshot, proposed <= %.1f cm): %.3f cm -> %s | S2-P4 absolute (VIS <= %.1f cm per step): %s | S2-P4 relative (<= 1.5 x %.3f cm, the largest VIS step in the 0.5 s before): %s"),
			RL(), G.GetUpExitStep, *PerStep, SimCm, SimDeg, VisCm, RootCm, RootDeg, GGetUpSnapshotHoldCm, HoldCm, bHave1 ? (bHold ? TEXT("PASS") : TEXT("FAIL")) : TEXT("NO DATA"),
			GS2P4StepCm, bAbs ? TEXT("PASS") : TEXT("FAIL"), PreMaxVis,
			bRel ? TEXT("PASS") : TEXT("FAIL - expected for an exit AT REST: the 0.5 s before is still by definition, so this clause is degenerate; the lead rules it"));

		// SEAM (doc 78 §4.4 / Q5): OnGround while the get-up plays (from the first fetch after the exit) and on the idle steps after it.
		const bool bSeam = G.GetUpChecked > 0 && G.GetUpMismatch == 0;
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL GETUP SEAM [%s]: ABP CharacterProperties.MovementMode while the get-up plays: OnGround on %d of %d steps (mismatches %d) -> %s | idle after the get-up: OnGround on %d of %d steps (mismatches %d) | ABP state machines:%s"),
			RL(), G.GetUpChecked - G.GetUpMismatch, G.GetUpChecked, G.GetUpMismatch, bSeam ? TEXT("PASS") : TEXT("FAIL"),
			G.IdleChecked - G.IdleMismatch, G.IdleChecked, G.IdleMismatch, G.GetUpSmText.IsEmpty() ? TEXT(" (none logged)") : *G.GetUpSmText);

		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL GETUP [%s]: %s @ %.4f s (rolling %d, COM planar %.2f cm/s, MovementMode %s) | exit at record step %d (ragdoll step %d) | blend-out from step %d, finished at step %d (%s) | root motion applied %.2f cm, |yaw| %.2f deg | final root %s yaw %.3f | RESTORE CHECK at the hand-off: %s | END CHECK: %s | %s"),
			RL(), *GetNameSafe(G.GetUpMontage.Get()), G.GetUp.StartTime, G.GetUp.bRollingGetup ? 1 : 0, G.GetUp.ComPlanarSpeedCmS, *G.GetUp.MovementModeEntry,
			G.GetUpExitStep, G.GetUp.ExitRagdollStep, G.GetUpBlendOutStep, G.GetUpEndStep, G.bGetUpDone ? TEXT("montage done") : TEXT("STILL PLAYING at the end of the trial - raise steps="),
			G.GetUpAppliedCm, G.GetUpAppliedYawDeg, *V3(RLast.ActorLoc), RLast.ActorYaw, *G.RestoreVerdict, *G.GetUpEndVerdict, GGetUpYawTag);

		// DETERMINISM (getup): the chosen montage, its start time, the exit step and the final root (RULED 0.5 cm / 1 deg across two launches;
		// the montage must be identical - a different get-up is a visibly different take - and the start within one step, doc 78 S2-P8x).
		const FString Key = FString::Printf(TEXT("GETUP feet=%s trigger=%s montage=%s steps=%d%s"), *V3(G.Feet),
			G.Trigger == ETrigger::Notify ? TEXT("notify") : *FString::FromInt(G.TriggerStep), G.Trigger == ETrigger::Notify ? *G.TriggerInfo.MontageName : TEXT("-"),
			G.Steps, *RulesKeySuffix());
		const FString Getup = GetNameSafe(G.GetUpMontage.Get());
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL GETUP DETERMINISM [%s] %s | get-up %s @ %.6f s | exit record step %d | final root (%.4f, %.4f, %.4f) yaw %.4f | run %s"),
			RL(), *Key, *Getup, G.GetUp.StartTime, G.GetUpExitStep, RLast.ActorLoc.X, RLast.ActorLoc.Y, RLast.ActorLoc.Z, RLast.ActorYaw, *G.Stamp);
		FString Prev;
		if (FFileHelper::LoadFileToString(Prev, *DeterminismPath(Key)))
		{
			TMap<FString, FString> P;
			TArray<FString> Lines;
			Prev.ParseIntoArrayLines(Lines);
			for (const FString& L : Lines)
			{
				FString K, V;
				if (L.Split(TEXT("="), &K, &V)) { P.Add(K, V); }
			}
			TArray<FString> Rv;
			P.FindRef(TEXT("root")).ParseIntoArray(Rv, TEXT(","));
			if (P.FindRef(TEXT("key")) != Key || Rv.Num() != 4)
			{
				UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL GETUP DETERMINISM [%s] vs previous run %s: NOT compared - different configuration / file (%s)."), RL(), *P.FindRef(TEXT("stamp")), *P.FindRef(TEXT("key")));
			}
			else
			{
				const FVector PR(FCString::Atod(*Rv[0]), FCString::Atod(*Rv[1]), FCString::Atod(*Rv[2]));
				const double DCm = FVector::Dist(PR, RLast.ActorLoc);
				const double DDeg = FMath::Abs(FRotator::NormalizeAxis(FCString::Atod(*Rv[3]) - RLast.ActorYaw));
				const double DStart = FMath::Abs(FCString::Atod(*P.FindRef(TEXT("start"))) - G.GetUp.StartTime);
				const int32 DExit = FMath::Abs(FCString::Atoi(*P.FindRef(TEXT("exit"))) - G.GetUpExitStep);
				const bool bSame = P.FindRef(TEXT("getup")) == Getup;
				const bool bPass = bSame && DStart <= G.Dt + 1e-6 && DExit <= 1 && DCm <= GDeterminismCm && DDeg <= GDeterminismDeg;
				UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL GETUP DETERMINISM [%s] vs previous run %s: get-up %s vs %s (%s) | start %.6f s apart (<= one step %.6f) | exit step %d apart (<= 1) | final root %.4f cm (<= %.1f), %.4f deg (<= %.1f) -> %s (same process twice is a regression check only; the RULED gate is two LAUNCHES)"),
					RL(), *P.FindRef(TEXT("stamp")), *Getup, *P.FindRef(TEXT("getup")), bSame ? TEXT("same") : TEXT("DIFFERENT"), DStart, G.Dt, DExit, DCm, GDeterminismCm, DDeg, GDeterminismDeg,
					bPass ? TEXT("PASS") : TEXT("FAIL"));
			}
		}
		else
		{
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL GETUP DETERMINISM [%s]: no previous run on disk (%s) - this run is the reference for the next."), RL(), *DeterminismPath(Key));
		}
		const FString Out = FString::Printf(TEXT("key=%s\nstamp=%s\ngetup=%s\nstart=%.6f\nexit=%d\nroot=%.6f,%.6f,%.6f,%.6f\n"),
			*Key, *G.Stamp, *Getup, G.GetUp.StartTime, G.GetUpExitStep, RLast.ActorLoc.X, RLast.ActorLoc.Y, RLast.ActorLoc.Z, RLast.ActorYaw);
		if (!FFileHelper::SaveStringToFile(Out, *DeterminismPath(Key)))
		{
			UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("RAGDOLL GETUP DETERMINISM: could not write %s."), *DeterminismPath(Key));
		}
	}

	static void ReportTrial()
	{
		FTrialResult& Res = G.Results[G.TrialIdx];
		WriteTrialCsv();
		if (G.Recs.Num() < 2)
		{
			Res.Verdict = TEXT("NO DATA");
			UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("RAGDOLL PROBE VERDICT [%s]: NO DATA (%d recorded steps)."), RL(), G.Recs.Num());
			return;
		}
		const FStepRec& R0 = G.Recs[0];
		// SP2 GET-UP: every ragdoll probe below reads the trigger step + the ragdoll only, [0, NR); a get-up's records come after it
		// (ReportGetUp). Without a get-up NR == G.Recs.Num() and RN == RLast: byte-identical to before.
		const int32 NR = RagdollRecCount();
		const FStepRec& RN = G.Recs[NR - 1];
		const FStepRec& RLast = G.Recs.Last();
		const int32 N = RN.Step - R0.Step; // armed physics steps

		// (c) armed steps only (step 0's bucket is the last un-armed tick).
		FDtStats Armed;
		int32 Manual = 0;
		for (int32 K = 1; K < NR; ++K)
		{
			Armed.Merge(G.Recs[K].Dts);
			Manual += G.Recs[K].ManualAdvances;
		}
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE (c) [%s] ARMED (%d world ticks): scene dt handed to the solver %s | manual advances %d | off-dt ticks %d (min %.6f max %.6f) | non-game-thread scene callbacks %d"),
			RL(), N, *Armed.Text(), Manual, G.OffDt.Count, G.OffDt.MinDelta, G.OffDt.MaxDelta, G.NonGameThreadCalls);

		// Cube free fall.
		UWorld* World = G.World.Get();
		const double Gravity = World ? FMath::Abs(static_cast<double>(World->GetGravityZ())) : 980.0;
		// FREE-FALL WINDOW (2026-10-10): with cubeup=200 the cube lands inside the run, and a landed cube read as "WRONG DT".
		// Only the steps where the predicted drop still clears the floor (the stage ground at the feet + the 15 cm half-size
		// + 2 cm) are free fall; the dt is inferred over that window.
		const double FallRoom = R0.CubeBodyZ - (G.Feet.Z + 15.0 + 2.0);
		int32 FreeIdx = 0;
		for (int32 K = 1; K < G.Recs.Num(); ++K)
		{
			const int32 NK = G.Recs[K].Step - R0.Step;
			if (Gravity * G.Dt * G.Dt * NK * (NK + 1) * 0.5 > FallRoom)
			{
				break;
			}
			FreeIdx = K;
		}
		const FStepRec& RF = G.Recs[FreeIdx];
		const int32 NF = RF.Step - R0.Step;
		const double Drop = R0.CubeBodyZ - RF.CubeBodyZ;
		const double Pred = Gravity * G.Dt * G.Dt * NF * (NF + 1) * 0.5;
		const double DtEff = (Drop > 0.0 && NF > 0) ? FMath::Sqrt(2.0 * Drop / (Gravity * NF * (NF + 1))) : 0.0;
		const double RelErr = Pred > 0.0 ? (Drop - Pred) / Pred : 0.0;
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE CUBE [%s]: free-fall window %d of %d steps (before it can reach the floor): drop %.3f cm vs %.3f cm predicted at dt=1/72 (%+.2f%%) -> inferred dt %.7f s (1/72 = %.7f) | whole run drop %.3f cm, rest Z %.3f; simulating at the end %d"),
			RL(), NF, N, Drop, Pred, RelErr * 100.0, DtEff, G.Dt, R0.CubeBodyZ - RLast.CubeBodyZ, RLast.CubeBodyZ, RLast.bCubeSim ? 1 : 0);

		// ENERGY: a body falling from rest for 1 s reaches 980 cm/s at most; anything faster was pushed.
		{
			int32 FirstFast = INDEX_NONE;
			FName FirstFastBone;
			double PeakSpeed = 0.0, PeakRise = 0.0, LowestZ = TNumericLimits<double>::Max();
			FName PeakBone, LowestBone;
			int32 PeakStep = 0;
			for (int32 K = 1; K < NR; ++K)
			{
				const FStepRec& R = G.Recs[K];
				const double FreeFallSpeed = Gravity * (R.Step - R0.Step) * G.Dt;
				if (FirstFast == INDEX_NONE && R.MaxBodySpeed > FreeFallSpeed + 300.0)
				{
					FirstFast = R.Step;
					FirstFastBone = R.MaxSpeedBone;
				}
				if (R.MaxBodySpeed > PeakSpeed)
				{
					PeakSpeed = R.MaxBodySpeed;
					PeakBone = R.MaxSpeedBone;
					PeakStep = R.Step;
				}
				PeakRise = FMath::Max(PeakRise, R.SimPelvis.Z - R0.SimPelvis.Z);
				if (R.MinBodyZ < LowestZ)
				{
					LowestZ = R.MinBodyZ;
					LowestBone = R.MinZBone;
				}
			}
			double MaxGapPB = 0.0;
			int32 MaxGapStep = 0;
			for (int32 K = 1; K < NR; ++K)
			{
				const double Gp = FVector::Dist(G.Recs[K].SimPelvis, G.Recs[K].SimPelvisBody);
				if (Gp > MaxGapPB) { MaxGapPB = Gp; MaxGapStep = G.Recs[K].Step; }
			}
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE POSE [%s]: pelvis BONE vs pelvis BODY max gap %.2f cm (step %d) - %s"),
				RL(), MaxGapPB, MaxGapStep, MaxGapPB <= 5.0 ? TEXT("the rendered pose follows the physics bodies") : TEXT("the rendered pose does NOT follow the bodies: a pose-writer problem, not physics"));
			double CompMoveCm = 0.0, CompTurnDeg = 0.0;
			for (int32 K = 1; K < NR; ++K)
			{
				CompMoveCm = FMath::Max(CompMoveCm, FVector::Dist(G.Recs[K].SimCompLoc, R0.SimCompLoc));
				CompTurnDeg = FMath::Max(CompTurnDeg, FMath::RadiansToDegrees(G.Recs[K].SimCompRot.Quaternion().AngularDistance(R0.SimCompRot.Quaternion())));
			}
			// prod=1 (2026-10-11): the actor follow MOVES the component by design (location only), so only a TURN is suspect there.
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE COMPONENT [%s]: SIM mesh component moved max %.3f cm / turned max %.3f deg from step 0 - %s"),
				RL(), CompMoveCm, CompTurnDeg,
				G.bProd
					? (CompTurnDeg > 1.0 ? (G.YawRule != ETheatreRagdollYawRule::Off ? TEXT("turned by the follow's yaw rule (expected with getupyaw / getup=1 - see FOLLOW)") : TEXT("TURNED: something rotates the component (the follow is location-only, yaw untouched - doc 78 Q1)"))
						: TEXT("no turn; the move is the actor follow (collider under the pelvis body, transform mode ComponentTransformIsKinematic)"))
					: ((CompMoveCm > 1.0 || CompTurnDeg > 1.0)
						? TEXT("something RE-PLACES the component while the bodies simulate (bones are then read against a moved frame)")
						: TEXT("the component is STILL")));
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE ENERGY [%s]: first step a body outran free fall by > 300 cm/s: %s | peak body speed %.1f cm/s (%s, step %d) | pelvis max RISE above its start %.2f cm (a ragdoll should only fall) | lowest body Z %.2f (%s) vs ground %.2f%s"),
				RL(), FirstFast == INDEX_NONE ? TEXT("never") : *FString::Printf(TEXT("step %d (%s)"), FirstFast, *FirstFastBone.ToString()),
				PeakSpeed, *PeakBone.ToString(), PeakStep, PeakRise, LowestZ, *LowestBone.ToString(), G.Feet.Z,
				LowestZ < G.Feet.Z - 10.0 ? TEXT("  <-- a body may be through the floor (this is body-AABB min Z: a flat-lying spine_04 reads ~8 cm low)") : TEXT(""));
		}

		// Ragdoll: S2-P1 preview + the visible follow.
		const int32 WindowSteps = FMath::Min(N, FMath::RoundToInt(GS2P1WindowSeconds / G.Dt));
		double MaxSimDrop = 0.0, MaxVisDrop = 0.0, MaxGap = 0.0;
		for (int32 K = 1; K < NR && G.Recs[K].Step - R0.Step <= WindowSteps; ++K)
		{
			const double SD = R0.SimPelvis.Z - G.Recs[K].SimPelvis.Z;
			const double VD = R0.VisPelvis.Z - G.Recs[K].VisPelvis.Z;
			MaxSimDrop = FMath::Max(MaxSimDrop, SD);
			MaxVisDrop = FMath::Max(MaxVisDrop, VD);
			MaxGap = FMath::Max(MaxGap, FMath::Abs(SD - VD));
		}
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE RAGDOLL [%s]: SIM (UEFN) pelvis max drop %.2f cm within %.2f s (S2-P1 preview, >= %.0f cm: %s) | VISIBLE (Manny) pelvis max drop %.2f cm | |sim drop - visible drop| max %.2f cm (%s) | sim bodies simulating at the end %d"),
			RL(), MaxSimDrop, WindowSteps * G.Dt, GS2P1DropCm, MaxSimDrop >= GS2P1DropCm ? TEXT("PASS") : TEXT("FAIL"), MaxVisDrop, MaxGap,
			MaxSimDrop < GNoMotionCm ? TEXT("nothing to follow") : (MaxGap <= 5.0 ? TEXT("the visible mesh follows the simulating source") : TEXT("the visible mesh does NOT follow - check its tick group (b) vs TG_PostPhysics")),
			RN.SimBodiesSimulating);

		// VISIBLE (2026-10-11): Manny - the CAPTURED mesh - against the physics. Step 0 is recorded before ARM (standing), so its
		// |VIS - SIM| pelvis distance is the retarget offset baseline. Same-frame test: on every armed step where the SIM pelvis
		// moved > 1 cm, is Manny's pelvis nearer this step's SIM pelvis or the previous step's? The spike's post-actor blend left
		// Manny one step late (doc 78 S2-P2b: |VIS-SIM| minus baseline <= 1.0 cm every armed step).
		{
			const double Baseline = FVector::Dist(R0.VisPelvis, R0.SimPelvis);
			double MaxVisBody = 0.0, MaxVisSim = 0.0, MaxOffBaseline = 0.0;
			int32 MaxVisBodyStep = 0, MaxOffStep = 0, SameStep = 0, PrevStep = 0, Moving = 0, FlipMiss = 0, StepperMiss = 0;
			for (int32 K = 1; K < G.Recs.Num(); ++K)
			{
				const FStepRec& R = G.Recs[K];
				const double VB = FVector::Dist(R.VisPelvis, R.SimPelvisBody);
				const double VS = FVector::Dist(R.VisPelvis, R.SimPelvis);
				if (VB > MaxVisBody) { MaxVisBody = VB; MaxVisBodyStep = R.Step; }
				MaxVisSim = FMath::Max(MaxVisSim, VS);
				if (FMath::Abs(VS - Baseline) > MaxOffBaseline) { MaxOffBaseline = FMath::Abs(VS - Baseline); MaxOffStep = R.Step; }
				if (G.bProd && K < NR) // S2-P3 holds while ragdolling; after a get-up exit there is no flip / stepper by design
				{
					FlipMiss += R.PoseFlips == 1 ? 0 : 1;
					StepperMiss += R.ManualAdvances == 1 ? 0 : 1;
				}
				if (K >= 2 && FVector::Dist(R.SimPelvis, G.Recs[K - 1].SimPelvis) > 1.0)
				{
					++Moving;
					if (VS <= FVector::Dist(R.VisPelvis, G.Recs[K - 1].SimPelvis)) { ++SameStep; } else { ++PrevStep; }
				}
			}
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE VISIBLE [%s]: VIS (Manny) pelvis vs pelvis BODY max %.2f cm (step %d) | VIS vs SIM pelvis: baseline %.2f cm (step 0, retarget offset), max %.2f cm, max change from baseline %.2f cm (step %d; INFO, not retarget-aware - grows with pelvis height on a get-up; the S2-P2b gate is VISIBLE-FIT) | same-frame test on %d moving steps: nearer THIS step's SIM %d, nearer the PREVIOUS step's %d -> %s%s"),
				RL(), MaxVisBody, MaxVisBodyStep, Baseline, MaxVisSim, MaxOffBaseline, MaxOffStep,
				Moving, SameStep, PrevStep,
				Moving == 0 ? TEXT("nothing moved") : (PrevStep == 0 ? TEXT("Manny copies the physics pose in the SAME frame") : (SameStep >= PrevStep ? TEXT("mostly same frame, some lag") : TEXT("Manny is a frame LATE"))),
				G.bProd ? *FString::Printf(TEXT(" | prod: armed ticks without exactly 1 pose flip %d, without exactly 1 stepper advance %d (S2-P3: both 0)"), FlipMiss, StepperMiss) : TEXT(""));

			// S2-P2b, retarget-aware (2026-10-11). The retargeter maps the pelvis as VIS_cs = k * SIM_cs + o (k = the Manny/UEFN
			// height ratio, ~1.033 here, plus a fixed offset), so |VIS - SIM| changes with where the pelvis IS, not with lag - the
			// "change from baseline" above FAILS a same-frame copy. Fit k and o by least squares over every armed step, in the SIM
			// component's frame, then compare the residual against THIS step's SIM pelvis and the PREVIOUS step's. Same frame:
			// this-step residual ~0 and under the previous-step residual on every moving step.
			if (G.Recs.Num() >= 3)
			{
				auto ToCS = [](const FStepRec& R, const FVector& W) { return FTransform(R.SimCompRot, R.SimCompLoc).InverseTransformPosition(W); };
				FVector MeanX = FVector::ZeroVector, MeanY = FVector::ZeroVector;
				const int32 M = G.Recs.Num() - 1;
				for (int32 K = 1; K < G.Recs.Num(); ++K)
				{
					MeanX += ToCS(G.Recs[K], G.Recs[K].SimPelvis);
					MeanY += ToCS(G.Recs[K], G.Recs[K].VisPelvis);
				}
				MeanX /= M;
				MeanY /= M;
				double Num = 0.0, Den = 0.0;
				for (int32 K = 1; K < G.Recs.Num(); ++K)
				{
					const FVector DX = ToCS(G.Recs[K], G.Recs[K].SimPelvis) - MeanX;
					Num += DX | (ToCS(G.Recs[K], G.Recs[K].VisPelvis) - MeanY);
					Den += DX | DX;
				}
				const double Kfit = Den > UE_KINDA_SMALL_NUMBER ? Num / Den : 1.0;
				const FVector Ofit = MeanY - Kfit * MeanX;
				double MaxResThis = 0.0, MaxResPrev = 0.0;
				int32 MaxResStep = 0, MovingP = 0, Nearer = 0;
				// SP2 GET-UP: the same fit and the same-frame test over the get-up's records only (K >= NR), reported on their own line.
				double MaxResGetUp = 0.0;
				int32 MovingG = 0, NearerG = 0;
				for (int32 K = 1; K < G.Recs.Num(); ++K)
				{
					const FStepRec& R = G.Recs[K];
					const FVector VisCS = ToCS(R, R.VisPelvis);
					const double ResThis = FVector::Dist(VisCS, Kfit * ToCS(R, R.SimPelvis) + Ofit);
					if (ResThis > MaxResThis) { MaxResThis = ResThis; MaxResStep = R.Step; }
					if (K >= NR) { MaxResGetUp = FMath::Max(MaxResGetUp, ResThis); }
					if (K >= 2 && FVector::Dist(R.SimPelvis, G.Recs[K - 1].SimPelvis) > 1.0)
					{
						++MovingP;
						const double ResPrev = FVector::Dist(VisCS, Kfit * ToCS(R, G.Recs[K - 1].SimPelvis) + Ofit);
						MaxResPrev = FMath::Max(MaxResPrev, ResPrev);
						Nearer += ResThis < ResPrev ? 1 : 0;
						if (K >= NR)
						{
							++MovingG;
							NearerG += ResThis < ResPrev ? 1 : 0;
						}
					}
				}
				if (NR < G.Recs.Num())
				{
					UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE VISIBLE-FIT GETUP [%s]: the fit below over the %d get-up / idle records only: residual vs THIS step's SIM max %.4f cm | moving steps %d, nearer THIS step %d -> %s"),
						RL(), G.Recs.Num() - NR, MaxResGetUp, MovingG, NearerG,
						(MaxResGetUp <= 0.10 && NearerG == MovingG) ? TEXT("PASS - Manny copies the get-up pose in the SAME frame") : TEXT("FAIL"));
				}
				const bool bPass = MaxResThis <= 0.10 && Nearer == MovingP;
				UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE VISIBLE-FIT [%s]: retarget fit VIS_cs = %.4f * SIM_cs + (%.3f, %.3f, %.3f) | residual vs THIS step's SIM max %.4f cm (step %d) | vs the PREVIOUS step's max %.3f cm | moving steps %d, nearer THIS step %d -> S2-P2b (residual <= 0.10 cm, every moving step nearer THIS step): %s"),
					RL(), Kfit, Ofit.X, Ofit.Y, Ofit.Z, MaxResThis, MaxResStep, MaxResPrev, MovingP, Nearer,
					bPass ? TEXT("PASS - Manny copies the physics pose in the SAME frame") : TEXT("FAIL"));
			}
		}

		if (G.bProd)
		{
			ReportFallOnCommand(R0, RN);
			ReportGetUp();
		}

		// Verdict.
		FString V;
		if (Armed.Calls == 0 && Manual == 0)
		{
			V = TEXT("NO PHYSICS (no step) - no OnPhysSceneStep callback while armed: the world's physics tick functions do not run here");
		}
		else if (Drop < GNoMotionCm)
		{
			V = (Armed.Calls > 0 && Armed.AtZero == Armed.Calls && Manual == 0)
				? TEXT("NO PHYSICS (dt 0) - every scene dt was 0 and nothing moved: the editor-world override (PhysScene_Chaos.cpp:2279-2290). Phase 2 is blocked on it")
				: TEXT("SOLVER STEPS, BODY STILL - a non-zero step reached the solver but the cube did not fall: a body/setup problem, not the world");
		}
		else if (FMath::Abs(RelErr) <= GRightDtTolerance && (Manual > 0 || (Armed.AtFixed == Armed.Calls)))
		{
			V = TEXT("PHYSICS, RIGHT DT");
			Res.bRightDt = true;
		}
		else
		{
			V = FString::Printf(TEXT("PHYSICS, WRONG DT - it moves at an inferred %.7f s, not %.7f (scene dts above; settings in (a) SETTINGS)"), DtEff, G.Dt);
		}
		Res.Verdict = V;
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RAGDOLL PROBE VERDICT [%s]: %s"), RL(), *V);
	}

	static void Report()
	{
		bool bOpen = false;
		FString Line;
		for (const FTrialResult& R : G.Results)
		{
			bOpen |= R.bRightDt;
			Line += FString::Printf(TEXT(" %s=%s;"), TrialName(R.Kind), R.bRan ? (R.bRightDt ? TEXT("RIGHT-DT") : TEXT("BLOCKED/WRONG")) : TEXT("not-run"));
		}
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("=== RagdollSpike PROBE END:%s PHASE 2 GATE: %s ==="), *Line,
			bOpen ? TEXT("OPEN (physics steps at 1/72 in the editor world under the mechanism of the RIGHT-DT trial)") : TEXT("BLOCKED (no trial stepped bodies at 1/72 in the editor world)"));
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Core ticker: spawn gate, trial hand-over, timeouts, abort
	// -----------------------------------------------------------------------------------------------------------------

	static bool OnCoreTick(float /*DeltaTime*/)
	{
		if (!G.bActive)
		{
			return false;
		}
		const double Now = FPlatformTime::Seconds();
		if (!G.PendingAbort.IsEmpty())
		{
			Finish(G.PendingAbort, false);
			return false;
		}
		if (Now - G.StartWall > GWallTimeoutSeconds)
		{
			Finish(FString::Printf(TEXT("wall timeout (%.0f s)"), GWallTimeoutSeconds), false);
			return false;
		}
		if (G.bPendingSpawn)
		{
			if (!IsCurrentFrameOnFixedStep(G.Dt))
			{
				if (++G.SpawnWaitFrames > GSpawnGateMaxFrames)
				{
					Finish(FString::Printf(TEXT("the engine loop never picked the fixed step up in %d frames (delta %.6fs)"), GSpawnGateMaxFrames, FApp::GetDeltaTime()), false);
					return false;
				}
				return true;
			}
			G.bPendingSpawn = false;
			if (!SpawnTrial())
			{
				Finish(G.PendingAbort, false);
				return false;
			}
			return true;
		}
		if (Now - G.LastTickWall > GStallWallSeconds)
		{
			Finish(FString::Printf(TEXT("no world tick for %.0f s - is the editor world ticking (minimised / throttled)?"), GStallWallSeconds), false);
			return false;
		}
		if (!G.bTrialDone)
		{
			return true;
		}

		ReportTrial();
		DestroyTrialActors(TEXT("trial end"));
		RestoreWorldFlag(TEXT("trial end"));
		G.bManualStep = false;
		if (G.TrialIdx + 1 < G.Trials.Num())
		{
			++G.TrialIdx;
			G.bTrialDone = false;
			G.bPendingSpawn = true; // through the same fixed-step gate
			G.SpawnWaitFrames = 0;
			LogWorldProbe(G.World.Get(), *FString::Printf(TEXT("before trial %s"), RL()));
			return true;
		}
		Finish(TEXT("all trials complete"), true);
		return false;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Console
	// -----------------------------------------------------------------------------------------------------------------

	static void Start(const TArray<FString>& Args)
	{
		static const TCHAR* Usage = TEXT("Usage: Theatre.GenAnim.RagdollSpike x y z [trials=asis,flag] [steps=72] [cubeup=600] [cubeside=300] [prod=1 (with trials=manual)] [trigger=now|notify|N (prod=1)] [montage=<object path> (trigger=notify)] [getup=1 (prod=1)] [getupyaw=gasp|frozen|off] [getuprest=doc71|gasp]   "
			"(x y z = the standing proxy's FEET, UE cm; trials = comma list of asis|flag|manual, manual EXPERIMENTAL; prod=1 = the production StartRagdoll/StopRagdoll path; trigger=notify plays a TriggerRagdoll-tagged montage and ragdolls at its notify time). PHASE 1 (precondition probes) ONLY - "
			"Phase 2 (R-a..R-d) is not built until the probe says the editor world steps physics.");
		if (G.bActive)
		{
			UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("RagdollSpike already running - Theatre.GenAnim.RagdollSpike.Cancel stops it."));
			return;
		}
		if (FFixedStepClock::IsAnyEngaged())
		{
			UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("FApp fixed step is owned by another run (a bake or a spike) - not starting."));
			return;
		}
		if (Args.Num() < 3)
		{
			UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("%s"), Usage);
			return;
		}
		for (const TCHAR* Phase2 : { TEXT("run"), TEXT("ra"), TEXT("rb"), TEXT("rc"), TEXT("rd"), TEXT("R-a"), TEXT("R-b"), TEXT("R-c"), TEXT("R-d") })
		{
			if (Args[0].Equals(Phase2, ESearchCase::IgnoreCase))
			{
				UE_LOG(LogTheatreRagdollSpike, Warning,
					TEXT("REFUSED: Phase 2 (%s) is not built. UE 5.8 steps an EWorldType::Editor world's Chaos solver with dt 0 (PhysScene_Chaos.cpp:2279-2290), so the fall cannot happen in the editor world. Run the probe first: %s"),
					*Args[0], Usage);
				return;
			}
		}

		FState Cfg;
		Cfg.Feet = FVector(FCString::Atod(*Args[0]), FCString::Atod(*Args[1]), FCString::Atod(*Args[2]));
		Cfg.Trials = { ETrial::AsIs, ETrial::Flag };
		for (int32 I = 3; I < Args.Num(); ++I)
		{
			FString Key, Value;
			if (!Args[I].Split(TEXT("="), &Key, &Value))
			{
				UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("Bad option '%s'. %s"), *Args[I], Usage);
				return;
			}
			if (Key == TEXT("steps"))         { Cfg.Steps = FMath::Clamp(FCString::Atoi(*Value), 2, 720); }
			else if (Key == TEXT("cubeup"))   { Cfg.CubeUpCm = FMath::Max(50.0, FCString::Atod(*Value)); }
			else if (Key == TEXT("cubeside")) { Cfg.CubeSideCm = FCString::Atod(*Value); }
			else if (Key == TEXT("freeze"))   { Cfg.bFreezeDriver = FCString::Atoi(*Value) != 0; }
			else if (Key == TEXT("forceblend")) { Cfg.bForceBlend = FCString::Atoi(*Value) != 0; }
			else if (Key == TEXT("drawbodies")) { Cfg.bDrawBodies = FCString::Atoi(*Value) != 0; }
			else if (Key == TEXT("showsim"))  { Cfg.bShowSim = FCString::Atoi(*Value) != 0; }
			else if (Key == TEXT("hidevis"))  { Cfg.bHideVis = FCString::Atoi(*Value) != 0; }
			else if (Key == TEXT("gasp"))     { Cfg.bGaspStyle = FCString::Atoi(*Value) != 0; }
			else if (Key == TEXT("detach"))   { Cfg.bDetach = FCString::Atoi(*Value) != 0; }
			else if (Key == TEXT("prod"))     { Cfg.bProd = FCString::Atoi(*Value) != 0; }
			else if (Key == TEXT("noanim"))   { Cfg.bNoAnim = FCString::Atoi(*Value) != 0; }
			else if (Key == TEXT("armup"))    { Cfg.ArmUpCm = FMath::Clamp(FCString::Atod(*Value), 0.0, 500.0); }
			else if (Key == TEXT("montage"))  { Cfg.MontagePath = Value; }
			else if (Key == TEXT("getup"))    { Cfg.bGetUp = FCString::Atoi(*Value) != 0; }
			else if (Key == TEXT("getupyaw"))
			{
				if (Value.Equals(TEXT("gasp"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("pelvis"), ESearchCase::IgnoreCase)) { Cfg.YawRule = ETheatreRagdollYawRule::Gasp; }
				else if (Value.Equals(TEXT("frozen"), ESearchCase::IgnoreCase)) { Cfg.YawRule = ETheatreRagdollYawRule::Frozen; }
				else if (Value.Equals(TEXT("off"), ESearchCase::IgnoreCase))    { Cfg.YawRule = ETheatreRagdollYawRule::Off; }
				else { UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("Bad getupyaw '%s' (gasp | frozen | off; 'pelvis' = gasp). %s"), *Value, Usage); return; }
				Cfg.bYawRuleGiven = true;
			}
			else if (Key == TEXT("getuprest"))
			{
				if (Value.Equals(TEXT("doc71"), ESearchCase::IgnoreCase))     { Cfg.RestRule = ETheatreRagdollRestRule::Doc71; }
				else if (Value.Equals(TEXT("gasp"), ESearchCase::IgnoreCase)) { Cfg.RestRule = ETheatreRagdollRestRule::Gasp; }
				else { UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("Bad getuprest '%s' (doc71 | gasp). %s"), *Value, Usage); return; }
			}
			else if (Key == TEXT("trigger"))
			{
				if (Value.Equals(TEXT("now"), ESearchCase::IgnoreCase))         { Cfg.Trigger = ETrigger::Step; Cfg.TriggerStep = 0; }
				else if (Value.Equals(TEXT("notify"), ESearchCase::IgnoreCase)) { Cfg.Trigger = ETrigger::Notify; }
				else if (Value.IsNumeric() && FCString::Atoi(*Value) >= 0)      { Cfg.Trigger = ETrigger::Step; Cfg.TriggerStep = FMath::Min(FCString::Atoi(*Value), 720); }
				else { UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("Bad trigger '%s' (now | notify | a step index >= 0). %s"), *Value, Usage); return; }
			}
			else if (Key == TEXT("trials"))
			{
				Cfg.Trials.Reset();
				TArray<FString> Parts;
				Value.ParseIntoArray(Parts, TEXT(","), true);
				for (const FString& P : Parts)
				{
					if (P.Equals(TEXT("asis"), ESearchCase::IgnoreCase))        { Cfg.Trials.Add(ETrial::AsIs); }
					else if (P.Equals(TEXT("flag"), ESearchCase::IgnoreCase))   { Cfg.Trials.Add(ETrial::Flag); }
					else if (P.Equals(TEXT("manual"), ESearchCase::IgnoreCase)) { Cfg.Trials.Add(ETrial::Manual); }
					else { UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("Unknown trial '%s' (asis|flag|manual). %s"), *P, Usage); return; }
				}
				if (Cfg.Trials.Num() == 0)
				{
					UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("trials= is empty. %s"), Usage);
					return;
				}
			}
			else { UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("Unknown option '%s'. %s"), *Key, Usage); return; }
		}
		if (Cfg.bProd)
		{
			// prod=1 is the production path end to end: anything that steps, blends or owns the sim mesh's collision /
			// attachment / anim from the spike side would either double it (two solver steps, two flips) or fight the proxy's
			// restore. Refused rather than silently ignored.
			if (Cfg.Trials.Num() != 1 || Cfg.Trials[0] != ETrial::Manual)
			{
				UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("REFUSED: prod=1 needs trials=manual (exactly; the production stepper does the stepping, asis/flag would mislabel it). %s"), Usage);
				return;
			}
			if (Cfg.bForceBlend || Cfg.bGaspStyle || Cfg.bDetach || Cfg.bNoAnim)
			{
				UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("REFUSED: prod=1 with forceblend=%d gasp=%d detach=%d noanim=%d - the proxy owns the blend, collision, attachment and stepping in prod mode; drop those switches."),
					Cfg.bForceBlend ? 1 : 0, Cfg.bGaspStyle ? 1 : 0, Cfg.bDetach ? 1 : 0, Cfg.bNoAnim ? 1 : 0);
				return;
			}
			if (FTheatreEditorPhysicsStepper::IsEngaged())
			{
				UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("REFUSED: prod=1 while the editor physics stepper is already engaged by %d other user(s) - the run would not own its physics."),
					FTheatreEditorPhysicsStepper::NumUsers());
				return;
			}
		}
		if (!Cfg.bProd && (Cfg.Trigger != ETrigger::Step || Cfg.TriggerStep != 0))
		{
			UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("REFUSED: trigger= other than now needs prod=1 (fall-on-command drives the production StartRagdoll). %s"), Usage);
			return;
		}
		if (!Cfg.MontagePath.IsEmpty() && Cfg.Trigger != ETrigger::Notify)
		{
			UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("REFUSED: montage= without trigger=notify would be ignored - add trigger=notify or drop montage=."));
			return;
		}
		if ((Cfg.bGetUp || Cfg.bYawRuleGiven || Cfg.RestRule != ETheatreRagdollRestRule::Doc71) && !Cfg.bProd)
		{
			UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("REFUSED: getup= / getupyaw= / getuprest= need prod=1 (they drive the production proxy). %s"), Usage);
			return;
		}
		if (Cfg.bGetUp && !Cfg.bYawRuleGiven)
		{
			// doc 78 Q1: GASP's Get_RagdollTargetOrientation, read from its compiled bytecode (RUN-STATE "SP2 GET-UP"). getupyaw=frozen is the
			// fallback if the lead rejects that read.
			Cfg.YawRule = ETheatreRagdollYawRule::Gasp;
		}
		if (Cfg.Trigger == ETrigger::Notify)
		{
			// Everything about the trigger is read off the ASSET here, before anything is engaged or spawned: a montage without a
			// usable notify is a refusal at the command, not an abort mid-run.
			FString Path = Cfg.MontagePath.IsEmpty() ? FString(GDefaultRagdollMontage) : Cfg.MontagePath;
			if (!Path.Contains(TEXT(".")))
			{
				Path += TEXT(".") + FPackageName::GetShortName(Path); // /Pkg/Name -> /Pkg/Name.Name
			}
			UAnimMontage* M = LoadObject<UAnimMontage>(nullptr, *Path);
			if (!M)
			{
				UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("REFUSED: trigger=notify - montage %s did not load as a UAnimMontage."), *Path);
				return;
			}
			if (M->GetName().EndsWith(TEXT("_A")))
			{
				// doc 78 Q9 RULED: victims only - the tackle ATTACKERS carry the notify too (T2); it is logged and ignored. GASP's
				// naming: _A attacker, _V victim.
				FTheatreRagdollTrigger Ignored;
				FString Why;
				ReadTriggerNotify(M, Ignored, Why);
				UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("REFUSED: %s is an ATTACKER montage (_A) - doc 78 Q9 is ruled victims only; its notify (above, if any) is logged and ignored. Use the matching _V montage."), *M->GetName());
				return;
			}
			FString Error;
			if (!ReadTriggerNotify(M, Cfg.TriggerInfo, Error))
			{
				UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("REFUSED: trigger=notify - %s."), *Error);
				return;
			}
			if (Cfg.TriggerInfo.NotifyTimeSec < 0.0f || Cfg.TriggerInfo.NotifyTimeSec >= M->GetPlayLength())
			{
				UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("REFUSED: trigger=notify - the notify time %.4f s is outside %s's length %.4f s."), Cfg.TriggerInfo.NotifyTimeSec, *M->GetName(), M->GetPlayLength());
				return;
			}
			Cfg.Montage = TStrongObjectPtr<UAnimMontage>(M);
			Cfg.MontagePath = Path;
			Cfg.bMontageRootMotion = M->HasRootMotion();
		}
		const UPhysicsSettings* PS = UPhysicsSettings::Get();
		if (Cfg.Trials.Contains(ETrial::Manual) && PS && PS->bTickPhysicsAsync)
		{
			UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("REFUSED: trial=manual with bTickPhysicsAsync on - the solver steps its own fixed %.6f s there; a manual 1/72 advance would mean something else. Drop manual."),
				PS->AsyncFixedTimeStepSize);
			return;
		}

		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!World)
		{
			UE_LOG(LogTheatreRagdollSpike, Error, TEXT("No editor world."));
			return;
		}
		for (TActorIterator<AUsdStageActor> It(World); It; ++It)
		{
			if (TouchesSq01(It->RootLayer.FilePath))
			{
				UE_LOG(LogTheatreRagdollSpike, Error, TEXT("REFUSED: the loaded stage %s is under sq01 - sq01 is off-limits."), *It->RootLayer.FilePath);
				return;
			}
		}
		for (TActorIterator<ATheatreCharacterProxy> It(World); It; ++It)
		{
			if (IsValid(*It))
			{
				UE_LOG(LogTheatreRagdollSpike, Error, TEXT("REFUSED: a character proxy (%s) already exists in the world - delete it first."), *It->GetName());
				return;
			}
		}
		FPhysScene_Chaos* Scene = World->GetPhysicsScene();
		if (!Scene)
		{
			// Nothing to hook: the probe's own answer, logged as such (no physics scene = no physics, full stop).
			LogWorldProbe(World, TEXT("at the command"));
			UE_LOG(LogTheatreRagdollSpike, Error, TEXT("=== RagdollSpike PROBE END: the editor world has NO physics scene. PHASE 2 GATE: BLOCKED ==="));
			return;
		}

		FTSTicker::GetCoreTicker().RemoveTicker(G.TickerHandle);
		G = MoveTemp(Cfg);
		G.World = World;
		G.Dt = 1.0 / GHz;
		G.PreRollSteps = FMath::Max(1, FMath::RoundToInt(GPreRollSeconds / G.Dt));
		G.Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"));
		G.StartWall = FPlatformTime::Seconds();
		G.LastTickWall = G.StartWall;
		G.Results.SetNum(G.Trials.Num());
		for (int32 I = 0; I < G.Trials.Num(); ++I)
		{
			G.Results[I].Kind = G.Trials[I];
		}

		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("=== RagdollSpike BEGIN (PHASE 1: precondition probes) feet %s | trials %s | %d armed steps (%.3f s) | cube %.0f cm up, %.0f cm to the side | %.0f Hz fixed step | prod %d | trigger %s | getup %d (follow yaw %s, rest %s) ==="),
			*V3(G.Feet), *FString::JoinBy(G.Trials, TEXT(","), [](ETrial T) { return FString(TrialName(T)); }), G.Steps, G.Steps * G.Dt, G.CubeUpCm, G.CubeSideCm, GHz, G.bProd ? 1 : 0,
			G.Trigger == ETrigger::Notify ? *FString::Printf(TEXT("notify (%s @ %.4f s)"), *G.MontagePath, G.TriggerInfo.NotifyTimeSec)
				: (G.TriggerStep == 0 ? TEXT("now (record step 0)") : *FString::Printf(TEXT("step %d"), G.TriggerStep)),
			G.bGetUp ? 1 : 0, SpikeYawRuleName(G.YawRule), SpikeRestRuleName(G.RestRule));
		// (a) first, before anything is engaged or spawned.
		LogWorldProbe(World, TEXT("at the command"));
		LogSettingsProbe();
		LogGroundProbeAt(World, G.Feet, TEXT("[feet]"));
		LogGroundProbeAt(World, G.Feet + FVector(0.0, G.CubeSideCm, 0.0), TEXT("[cube]"));
		UE_LOG(LogTheatreRagdollSpike, Log,
			TEXT("  SOURCE PREDICTION (UE 5.8, read not observed): FPhysScene_Chaos::OnStartFrame hands the solver dt 0 for an EWorldType::Editor world unless the solver is standalone (PhysScene_Chaos.cpp:2279-2290); bShouldSimulatePhysics only (un)registers the physics tick functions (PhysLevel.cpp:145-150). Expected: asis and flag both 'NO PHYSICS (dt 0)'."));
		UE_LOG(LogTheatreRagdollSpike, Log,
			TEXT("  MESH CHOICE (Phase 2): the SIM mesh (UEFN, PA_UEFN_Mannequin) simulates and the VISIBLE Manny retargets it - PSS_Ragdoll is on SK_UEFN_Mannequin and OverridePoseHistoryFromOwningMesh reads the anim instance's own (sim) mesh; GASP's BP_Manny ticks TG_PostPhysics behind its parent. The RAGDOLL line checks the follow."));
		{
			UClass* ProxyClass = UTheatreStageSettings::Get().SimulationProxyClass.Get();
			ProxyClass = ProxyClass ? ProxyClass : ATheatreCharacterProxy::StaticClass();
			const USkeletalMeshComponent* VisTemplate = ATheatreCharacterProxy::FindVisibleMeshTemplate(ProxyClass);
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  RIG %s is %s"), *GetNameSafe(ProxyClass),
				VisTemplate ? *FString::Printf(TEXT("DUAL-MESH ('%s' = %s)"), *VisTemplate->GetName(), *GetPathNameSafe(VisTemplate->GetSkeletalMeshAsset()))
					: TEXT("SINGLE-MESH (no VisibleManny): the VISIBLE columns read the sim mesh"));
		}

		FString Warning;
		G.GroundIgnored = GatherCharacterComponents(World, &Warning);
		if (!Warning.IsEmpty())
		{
			UE_LOG(LogTheatreRagdollSpike, Warning, TEXT("  %s"), *Warning);
		}

		if (!GClock.Engage(G.Dt))
		{
			UE_LOG(LogTheatreRagdollSpike, Error, TEXT("FApp fixed step is owned by another run - not starting."));
			G = FState();
			return;
		}
		if (G.bForceBlend)
		{
			// The spike OWNS a.ParallelBlendPhysics for the run (0), restored in Finish. A console block cannot do it: every line
			// runs in the same frame, so a trailing "a.ParallelBlendPhysics 1" lands before the first armed step (the crash).
			// Set only here, after every refusal, so a refused command never leaves it changed.
			if (IConsoleVariable* CV = IConsoleManager::Get().FindConsoleVariable(TEXT("a.ParallelBlendPhysics")))
			{
				GPrevParallelBlend = CV->GetInt();
				CV->Set(0, ECVF_SetByConsole); // console priority: a lower one is ignored once the user set it from the console
				UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  forceblend: a.ParallelBlendPhysics %d -> 0 for the run (restored at finish)."), GPrevParallelBlend);
			}
		}
		G.bActive = true;
		G.Scene = Scene;
		G.SceneStepHandle = Scene->OnPhysSceneStep.AddStatic(&OnPhysSceneStep);
		G.bPendingSpawn = true; // spawned from the core ticker once the engine loop is demonstrably on the fixed step
		G.PostTickHandle = FWorldDelegates::OnWorldPostActorTick.AddStatic(&OnPostActorTick);
		G.CleanupHandle = FWorldDelegates::OnWorldCleanup.AddStatic(&OnWorldCleanup);
		G.ExitHandle = FCoreDelegates::OnEnginePreExit.AddStatic(&OnEnginePreExit);
		G.TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&OnCoreTick));
		// A stage (re)open mid-run swaps the ground out from under the bodies: abort the run (through the normal Finish path,
		// next core tick - not from inside the stage actor's broadcast) rather than measure a fall onto a floor being rebuilt.
		for (TActorIterator<AUsdStageActor> It(World); It; ++It)
		{
			const FDelegateHandle H = It->OnStageChanged.AddLambda([]()
			{
				if (G.bActive && G.PendingAbort.IsEmpty())
				{
					G.PendingAbort = TEXT("a USD stage was (re)opened mid-run (AUsdStageActor::OnStageChanged) - the stage-reload exit path");
				}
			});
			G.StageHooks.Add(TPair<TWeakObjectPtr<AUsdStageActor>, FDelegateHandle>(*It, H));
		}
	}

	static void Cancel(const TArray<FString>& /*Args*/)
	{
		if (!G.bActive)
		{
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RagdollSpike is not running."));
			return;
		}
		// Logged BEFORE Finish tears down: where the ragdoll was when the user pulled it (S2-P6 "cancel mid-fall" = rest not reached yet).
		if (const ATheatreCharacterProxy* A = G.Actor.Get())
		{
			const FTheatreRagdollStats& St = A->GetRagdollStats();
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  [%s] CANCEL requested: armed %d, ragdolling %d at ragdoll step %d, rest %s -> %s"),
				RL(), G.bArmed ? 1 : 0, A->IsRagdolling() ? 1 : 0, St.Steps,
				St.RestStep != INDEX_NONE ? *FString::Printf(TEXT("reached at step %d"), St.RestStep) : TEXT("not reached"),
				A->IsGettingUp() ? TEXT("a MID-GET-UP cancel (EndGetUp runs at DISARM; the hand-off RESTORE CHECK already ran)")
				: !A->IsRagdolling() ? TEXT("NOT a mid-ragdoll cancel (re-run and paste the Cancel after the START line)")
					: (St.RestStep == INDEX_NONE ? TEXT("a MID-FALL cancel") : TEXT("a cancel AFTER rest (still a mid-ragdoll exit path)")));
		}
		Finish(TEXT("cancelled by user"), false);
	}

	/** S2-P6 exit path "the proxy destroyed mid-ragdoll": destroys the proxy now; the run then aborts on the missing actor. */
	static void KillProxy(const TArray<FString>& /*Args*/)
	{
		ATheatreCharacterProxy* A = G.Actor.Get();
		UWorld* World = G.World.Get();
		if (!G.bActive || !A || !World)
		{
			UE_LOG(LogTheatreRagdollSpike, Log, TEXT("RagdollSpike KillProxy: no running trial with a live proxy."));
			return;
		}
		const bool bWas = A->IsRagdolling();
		const int32 Steps = A->GetRagdollStats().Steps;
		const FString Name = A->GetName();
		// Destroyed() -> StopRagdoll (and RegisterActorTickFunctions(false) on unregister): the stepper must be released by it.
		World->DestroyActor(A);
		UE_LOG(LogTheatreRagdollSpike, Log, TEXT("  [%s] KILLPROXY: destroyed %s (ragdolling %d at ragdoll step %d) -> stepper engaged %d users %d (expected 0 / 0: released by the proxy's Destroyed -> StopRagdoll); the run aborts at the next tick."),
			RL(), *Name, bWas ? 1 : 0, Steps, FTheatreEditorPhysicsStepper::IsEngaged() ? 1 : 0, FTheatreEditorPhysicsStepper::NumUsers());
		G.Actor.Reset();
		if (G.PendingAbort.IsEmpty())
		{
			G.PendingAbort = TEXT("the proxy was destroyed mid-run (Theatre.GenAnim.RagdollSpike.KillProxy)");
		}
	}

	static FAutoConsoleCommand GStartCmd(
		TEXT("Theatre.GenAnim.RagdollSpike"),
		TEXT("SPIKE SP2 (doc 71 S2) PHASE 1: precondition probes for a ragdoll in the 72 Hz fixed-step editor world. Usage: Theatre.GenAnim.RagdollSpike x y z "
			 "[trials=asis,flag] [steps=72] [cubeup=600] [cubeside=300] - x y z = the proxy's feet. Logs RAGDOLL PROBE (a) world/settings, (b) physics assets + bodies per mesh, "
			 "(c) the solver dt per step, CUBE free fall vs prediction, RAGDOLL pelvis drop (sim + visible), VERDICT per trial, PHASE 2 GATE. trials=manual is an EXPERIMENTAL "
			 "no-engine-edit bypass (advances the editor-world solver 1/72 per step itself). Phase 2 (R-a..R-d) is not built."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Start));

	static FAutoConsoleCommand GCancelCmd(
		TEXT("Theatre.GenAnim.RagdollSpike.Cancel"),
		TEXT("Stops a running RagdollSpike: restores the fixed step and the world physics flag, removes the scene hook, destroys the proxy and the cube."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Cancel));

	static FAutoConsoleCommand GKillProxyCmd(
		TEXT("Theatre.GenAnim.RagdollSpike.KillProxy"),
		TEXT("Destroys the running RagdollSpike's proxy (mid-ragdoll exit path test): logs what the editor physics stepper still holds, then the run aborts."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&KillProxy));
}
