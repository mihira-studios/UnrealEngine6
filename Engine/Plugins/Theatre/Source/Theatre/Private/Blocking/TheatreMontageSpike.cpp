// Copyright 2026 Mihira Visual Labs

// =====================================================================================
// SPIKE S1 - montage root-motion hand-off in the fixed-step editor-world bake (.crew/design/71, section S1 +
// Revision 3; RULED 65-R2 gate). LEAD-RUN. Without p7slot= it writes nothing to USD: the proxy and the seat box are
// transient actors, the only files are the per-step CSVs under Saved/TheatreGenAnim/spike/. With p7slot= (S1-P7) it
// goes through the read-back spike's write path (cache + lay activation) and RESTORES the lay afterwards.
//
//   Theatre.GenAnim.MontageSpike <control|live|kinematic> <unwarped|warped> x0 y0 z0 x1 y1 z1
//        [entry=approach|standing|stop] [chain=crossfade|natural] [runs=1] [speed=150] [ahead=40] [away=200]
//        [idle=2.0] [seatz=<world Z>] [box=1] [turnpos=<s>] [settlepos=<s>] [p7slot=</world/.../chr/slot>]
//   Theatre.GenAnim.MontageSpike.Cancel
//
// x1 MEANING DEPENDS ON entry= (SP1b changed it):
//   entry=approach (DEFAULT) / standing - x1 is the SEAT: the warp target, i.e. where the root must be at into's
//                  warp-window end. ahead= is ignored.
//   entry=stop     - x1 is the STOP MARK and the seat is `ahead` cm in front of it (the SP1 run-1 setup, kept verbatim;
//                  `entry=stop chain=natural` reproduces run 1).
//
// SEQUENCE:
//   approach  - spawn at x0, pre-roll 0.5 s, walk toward the seat at the CLIP'S OWN walk-in speed (PATH), and hand off
//               into M_interaction_bench_into_F_Rfoot_Montage WHILE WALKING when the remaining 2D distance to the seat
//               equals the clip's root displacement [pos 0, warp-window end] (both read from the clip at start-up).
//   standing  - walk to a stop mark placed so the seat is the clip's remaining root displacement [turn, warp end]
//               away, stand 0.5 s, then start into AT THE CLIP'S TURN (first time after the walk-in that the root
//               speed falls below half the walk-in speed), with into's own blend-in.
//   stop      - SP1 run 1: walk to x1, stand 0.5 s, into from pos 0 with the seat `ahead` cm in front.
//   then      - into -> idle_loop `idle` s -> out_to_stand -> RECLAIM -> walk `away` cm -> settle 0.5 s -> done.
//               chain=crossfade (DEFAULT): each next montage starts BEFORE the current one ends (into: at its settle
//               point read from the clip), so the outgoing blend-out and the incoming blend-in are the SAME blend.
//               chain=natural: run 1's chaining (next montage only once the current one is no longer active).
//   blendin=<s> - overrides the FIRST montage's blend-in (into / vault; 0 allowed). Default: the asset's own.
//
// S1-V (doc 71 R71-3a) - kind=vault. Same consumer, same adapter, same fixed step, same P7 path:
//   Theatre.GenAnim.MontageSpike <live|kinematic|control> <warped|unwarped> x0 y0 z0 x1 y1 z1 kind=vault
//        [montage=walk|run|stand|hurdle_walk] [boxat=400] [boxh=90] [boxd=30] [boxw=120] [away=150] [entry=approach|standing]
//        [attachsrc=anim|none]
//   attachsrc (S1-V-attach) - anim (default): when the playback mesh lacks a window's warp-point bone (SKM_Manny has no
//   'attach'), the engine's offset is IDENTITY and it would warp the ROOT onto the ledge. Theatre then reads the
//   root-relative-to-'attach' offset off the vault ANIMATION's own skeleton (same recipe as the engine) and sends
//   offset * ledge as the warp target, so the clip's attach point lands on the ledge. none = the pre-S1-V-attach behaviour.
//   x0 = start feet (z0 = the ground Z), x1 = any point further along the CLEAR leg (direction only; the reclaim walk is
//   checked against |x0 x1|). A transient blockout box WITH collision (it never affects the navmesh) is spawned per run,
//   centred `boxat` cm along the leg, its depth along the leg. The vault montage gets every warp target its MW windows
//   name, built from the box (see ComputeVaultGeometry for the GASP convention). entry=approach (default) hands off
//   while walking at the clip's own entry speed when the 2D root -> FrontLedge ROOT target distance equals the clip's
//   root displacement [0, FrontLedge window end]. RECLAIM when the vault montage stops being active (its own
//   blend-out, or a notify that stops it), then walk `away` cm on along the leg. Pass lines: S1V-P1..P5 (+ S1-P5, S1-P8).
//
// S1-C - kind=climb. A GASP mantle onto a ledge the character ENDS UP STANDING ON. The vault's machinery verbatim (same
//   consumer, adapter, box geometry + warp targets, StartVault hand-off, P4 descent rule, P1 seam, P7 path, gate functions)
//   with these differences only:
//   Theatre.GenAnim.MontageSpike <live|kinematic|control> <warped|unwarped> x0 y0 z0 x1 y1 z1 kind=climb
//        [montage=walk|run|stand|walk_relaxed|high_walk] [boxat=500] [boxh=<authored: 100; high_walk 250>] [boxd=200]
//        [boxw=120] [away=60] [entry=approach|standing]
//   - montages: GASP's Mantle_1_0 set (FrontLedge only; GClimbClips). boxh defaults to the clip's authored ledge height; the
//     CLIMB AUTHORED line checks it against the 'attach' ledge marker and warns when they differ by > 5 cm.
//   - the box is STAGE GROUND (attached to the AUsdStageActor - AttachClimbBoxToStage): the descent hook, the seam and the
//     nav driver stand on its top. Verified at step 0 (CLIMB GROUND). The vault's box is not (unchanged).
//   - the CLIMB TOP check at spawn refuses a clip that would end past the far edge; RECLAIM walks on along the top, SHORTENED
//     to stay 40 cm short of the far edge (skipped below 10 cm) - the RECLAIM line says which.
//   - gates S1C-P1..P5 = S1V-P1..P5's functions; S1C-P3's landing reference is the box TOP and its dZ window runs to the end.
//
// RIG (doc 77 P2; was S1-DM rig=direct|dual, removed 2026-10-10). The rig is BP_TheatreCharacter's. A proxy whose Blueprint
//   carries 'VisibleManny' (doc 77c) is DUAL-MESH (ATheatreCharacterProxy::HasDualRig, cached per spawn in G.bProxyDual):
//   SkelComp = the hidden SIM mesh (SKM_UEFN_Mannequin on the locomotion ABP: montages, MotionWarping + the warp adapter,
//   root motion, every anim-instance read), VisibleManny = the VISIBLE mesh (SKM_Manny on ABP_GenericRetarget, tag
//   RTG_UEFN_to_UE5_Mannequin), wired by the proxy's own SetupDualRig (tick prerequisite on the sim mesh, LOD 0, ...).
//   GASP's retargeted-character pattern (SandboxCharacter_Mover + BP_Manny via AC_VisualOverrideManager), now in content.
//   Everything measured as "the character" (pelvis / bones / feet / hands, S1V-P2, the P7 capture + recorded mesh) reads
//   GetVisibleMesh(); warp / root-motion / clip checks keep the sim mesh. On a dual proxy attachsrc defaults to none ('attach'
//   is on the UEFN mesh; an explicit attachsrc=anim is refused), the bench seat-point fix runs, the dual CSV columns
//   (src_*) and the visible-mesh determinism gate run, and the proxy's ProbeVisibleRetarget at step 0 aborts the run if the
//   visible mesh is not retargeting. A single-mesh proxy is warned about loudly at start and runs on its one mesh.
//
// S1-V-abp - does the locomotion ABP alter the montage pose? READS ONLY, every kind / rig. Each MONTAGE step compares the SIM
//   mesh's component-space pelvis / foot_l / foot_r / hand_l /
//   hand_r, expressed in its ROOT BONE's frame, with the foreground montage's own pose at the same position evaluated
//   offline on the montage's skeleton with root motion NOT extracted (EvalOnSkeleton) in ITS root bone's frame. CSV columns
//   pose_vs_clip_* are APPENDED (the existing columns are untouched); lines VAULT/BENCH POSE-VS-CLIP (summary) and
//   POSE-VS-CLIP ABP-GATES (READ-ONLY: the sim ABP's Blueprint bool/enum members whose names say ground / foot / pelvis /
//   damper / raycast / movement mode / landed / root motion / traversal / IK, the Control Rig nodes' __CustomProperty_ pins,
//   CharacterProperties.MovementMode and every state machine; logged at the first montage step and on every change, through
//   RECLAIM and after - the evidence that the P1 seam drives WorldZDamper / SlopeWarping / FootPinning).
//   abpstate=frozen (live is refused). CSV column mesh_root_offset_z (APPENDED LAST, every kind): sim pelvis world Z - live
//   pelvis-over-root Z - the mesh component's Z (= the actor root, root_z); line VAULT ROOT-LAG: its min / max and steps,
//   with the live ROOT BONE's own component-space Z at those steps.
//   REMOVED 2026-10-10 (doc 77 P1 made them obsolete): abpforce=none|nodamper|nofoot|noroot|all|mode (the SetNativeFunc
//   wrapper on BlueprintUpdateAnimation and the CR-thunk detach). Passing abpforce= is refused, naming the seam.
//
// P1 (doc 77) - the pawn-state seam, ALWAYS ON (pawnstate= removed and refused). The harness is the montage consumer: on the
//   first MONTAGE step it sets ATheatreCharacterProxy's pawn-state override (Traversing; velocity = the applied root-motion
//   world delta / dt, the driver's planar velocity on the take-over step; ground = a live TheatreGround::TraceStageGround
//   under the root; bIsPlayingRootMotion), rewrites velocity + ground every MONTAGE step, and clears it at RECLAIM and in
//   DestroyRunActors. Read by BP_TheatreCharacter::Get_PropertiesForAnimation (doc 77a). Lines PAWN-STATE SET / ABP
//   READ-BACK (the ABP's CharacterProperties vs what the previous step wrote) / CLEARED.
//
// P4 (doc 77) - the consumer owns the descent. Every kind, every rig, always on (no switch). A root-owning montage that
//   would hand back while the root is more than GDescentGroundCm over the stage ground (TheatreGround::TraceStageGround
//   under the root) keeps MONTAGE ownership - pawn seam Traversing, no RECLAIM - until the root is within that threshold:
//   (a) SUPPRESSED STOP (preferred): GASP's BP_NotifyState_MontageBlendOut stops the vault from its Received_NotifyTick
//       (name table: Received_NotifyTick -> Get_PropertiesForAnimation -> switch E_TraversalBlendOutCondition -> Montage_
//       StopWithBlendSettings; this vault: "Force Blend Out", window [1.3141, end]). UAnimNotifyState::NotifyTick calls
//       Received_NotifyTick (AnimNotifyState.cpp:34-37), a BlueprintImplementableEvent with a bool return - so the BP
//       implements it as a FUNCTION override, never an ubergraph event: ProcessEvent copies the parms into a fresh frame
//       (ScriptCore.cpp:2173), Invoke calls the native pointer (ScriptCore.cpp:2232 -> Class.cpp:7584), and ProcessEvent
//       itself initialises and destroys the locals around it (ScriptCore.cpp:2222-2226 / 2236-2246). The spike wraps that pointer (UFunction::SetNativeFunc) and skips
//       the BP body while THIS proxy's sim mesh is airborne and the notify belongs to the root-motion montage; otherwise
//       the BP runs untouched. The montage keeps playing, so the root follows the clip's own track through the SAME consumer
//       (live/kinematic) and the pose IS the clip at that position - root and pose from one clip at one time. Once grounded,
//       the wrapper lets the BP through and its own stop (its 0.2 s blend) is the hand-off; RECLAIM as before.
//   (b) HOLD (fallback): the engine already stopped the montage (its auto blend-out, any other stopper, or no hook).
//       Stop() cannot be undone (it clears the active map and RootMotionMontageInstance - EPhase::Out's note), so the pose blends out to
//       locomotion while the consumer drives the root along the clip's own track from the stop position
//       (UMotionWarpingUtilities::ExtractRootMotionFromAnimation over [pos, pos + dt] -> ConvertLocalRootMotionToWorld, the
//       kinematic consumer's path, no warp - every window has ended), then BALLISTIC (g = GDescentGravityCmS2, vertical
//       velocity from the last applied step, horizontal held) once the track runs out.
//   During a descent the step that would put the root below the ground lands it ON the ground (contact clamp). Lines VAULT
//   DESCENT (vault) / MONTAGE DESCENT (other kinds) and the S1V-P3 landing gates.
//
// MODES (setup 5 + the doc 71 P2 fallback):
//   control    - nothing applies root motion. The AnimInstance still extracts it; the consumer DISCARDS it. The
//                montage plays in place: this is the silent failure S1 exists to rule out, made visible.
//   live       - CMC-equivalent: consume what the AnimInstance extracted this step (SkeletalMeshComponent.cpp:4495),
//                optionally warp it, convert to world (:4461), apply to the actor.
//   kinematic  - Mover-equivalent (AnimRootMotionLayeredMove.cpp:81-102): the step's root motion is read OFFLINE
//                from the montage track on the spike's own clock (UMotionWarpingUtilities::ExtractRootMotionFromAnimation,
//                which ignores bEnableRootMotion, MotionWarpingComponent.cpp:66-71); the AnimInstance's own extraction is
//                consumed and DISCARDED (logged, for comparison).
// "Root motion ignored" is implemented as consume-and-discard, NOT as ERootMotionMode::IgnoreRootMotion: that mode
// also flips FAnimInstanceProxy::ShouldExtractRootMotion (AnimInstance.h:446), which root-locks every locomotion
// sequence player in the graph (AnimSequence.cpp:1862) - it would change the WALK, not just the montage. The montage's
// own root lock is identical in both (AnimInstanceProxy.cpp:1630 locks for any mode but NoRootMotionExtraction).
//
// ROOT-MOTION CONSUMPTION ORDER (the kill-shot question). One editor frame on the fixed step:
//   TG_PrePhysics  PathFollowing -> NavDriver (owns the transform in PATH/STANDING; tick DISABLED in MONTAGE) ->
//                  SkelComp::TickComponent (tick prerequisite on the driver, TheatreCharacterProxy.cpp:99-102):
//                    TickPose -> UAnimInstance::UpdateAnimation, GAME THREAD: UpdateMontage -> Montage_Advance ->
//                    FAnimMontageInstance::Advance extracts the montage's root motion into UAnimInstance::
//                    ExtractedRootMotion (AnimInstance.cpp:2272-2305, AnimMontage.cpp:2651-2662) -> Native/BP update ->
//                    dispatch the parallel (thread-safe) update + evaluation (NeedsImmediateUpdate false,
//                    AnimInstance.cpp:1020) - completes by the mesh's EndTickGroup -> PostUpdateAnimation (merges proxy
//                    root motion; only RootMotionFromEverything/Ignore feed it, AnimInstance.cpp:904-925) -> notifies.
//   after all groups  FWorldDelegates::OnWorldPostActorTick -> THIS CONSUMER: ConsumeRootMotion -> (warp) ->
//                  ConvertLocalRootMotionToWorld -> SetActorLocationAndRotation -> record.
// Why here and not CMC's slot (CMC ticks the pose itself before the mesh, then consumes): the proxy mesh has
// bUpdateAnimationInEditor (TheatreCharacterProxy.cpp:84), and in an editor world ShouldTickPose returns true BEFORE
// the once-per-frame check (SkeletalMeshComponent.cpp:1893-1900) - a consumer that ticked the pose early would
// advance the montage twice per frame. Post-actor-tick is after the worker joined (no race with the trajectory
// predictor's reads of the actor), it is the hook the baker samples on, and the recorded pose of step n sits on the
// root of step n - CMC's end-of-frame state. Cost: step n's pose is EVALUATED with the component at step n-1's root
// (one 1/72 s stale world transform inside the graph) - visible only to world-space work in the ABP (foot IK traces).
//
// WARPING WITHOUT CMC/MOVER: see TheatreMontageSpike.h. UMotionWarpingComponent only warps what is pushed through
// its adapter; this file pushes, once per step, with the CMC adapter's context (live, MotionWarpingCharacterAdapter.cpp:
// 193-205) or Mover's (kinematic, Weight 1, own clock, AnimRootMotionLayeredMove.cpp:92-97).
//
// CROSSFADE MECHANISM (SP1b, UE 5.8 source): every montage is started with UAnimInstance::Montage_PlayWithBlendSettings
// (AnimInstance.h:634) and an FMontageBlendSettings built from the INCOMING asset (Blend = FAlphaBlendArgs(BlendIn),
// BlendMode = BlendModeIn, BlendProfile = BlendProfileIn - the values Montage_Play itself uses, AnimInstance.cpp:2835-
// 2846). Montage_PlayInternal stops the outgoing montage of the same group, and the outgoing root-motion montage, WITH
// THOSE SAME SETTINGS (StopAllMontagesByGroupName(Group, BlendInSettings) and ActiveRootMotionMontageInstance->
// Stop(BlendInSettings), AnimInstance.cpp:2770 / 2790). FAnimMontageInstance::Stop re-initialises the outgoing blend
// from those args and blends its current weight to 0 (AnimMontage.cpp:1577-1586) while the incoming one blends 0 -> 1:
// same time, same curve, same step => Standard-mode weights sum to 1. Run 1's dip came from starting idle only after
// into had begun its OWN auto blend-out (into's BlendOut, not idle's BlendIn) - SP1b's fix is the timing.
//
// Throwaway. Delete once doc 66 section 7 has consumed the answer.
// =====================================================================================

#include "Blocking/TheatreMontageSpike.h"

#include "Blocking/TheatreGenAnimBakeCommon.h"
#include "Blocking/TheatreGenAnimReadbackSpike.h"

#include "Actors/TheatreCharacterProxy.h"
#include "AnimNotifyState_MotionWarping.h"
#include "Animation/AnimClassInterface.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimNode_StateMachine.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimNodeBase.h"
#include "Animation/AnimNotifyQueue.h"
#include "Animation/AnimNotifies/AnimNotify.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimStateMachineTypes.h"
#include "Animation/AnimCurveTypes.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/Skeleton.h"
#include "BonePose.h"
#include "Components/BoxComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Components/TheatrePathFollowingComponent.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/CollisionProfile.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/MemStack.h"
#include "Misc/Paths.h"
#include "MotionWarpingComponent.h"
#include "Navigation/PathFollowingComponent.h"
#include "RootMotionModifier.h"
#include "RootMotionModifier_PrecomputedWarp.h"
#include "TheatreGround.h"
#include "TheatreStageSettings.h"
#include "USDStageActor.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreMontageSpike, Log, All);

// ---------------------------------------------------------------------------------------------------------------------
// The adapter
// ---------------------------------------------------------------------------------------------------------------------

void UTheatreMontageSpikeWarpAdapter::SetProxy(ATheatreCharacterProxy* InProxy)
{
	Proxy = InProxy;
}

AActor* UTheatreMontageSpikeWarpAdapter::GetActor() const
{
	return Proxy.Get();
}

USkeletalMeshComponent* UTheatreMontageSpikeWarpAdapter::GetMesh() const
{
	const ATheatreCharacterProxy* P = Proxy.Get();
	return P ? P->GetSkeletalMesh() : nullptr;
}

FVector UTheatreMontageSpikeWarpAdapter::GetVisualRootLocation() const
{
	if (const USkeletalMeshComponent* Mesh = GetMesh())
	{
		return Mesh->GetComponentLocation();
	}
	const AActor* A = GetActor();
	return A ? A->GetActorLocation() : FVector::ZeroVector;
}

FVector UTheatreMontageSpikeWarpAdapter::GetBaseVisualTranslationOffset() const
{
	const USkeletalMeshComponent* Mesh = GetMesh();
	return Mesh ? Mesh->GetRelativeLocation() : FVector::ZeroVector;
}

FQuat UTheatreMontageSpikeWarpAdapter::GetBaseVisualRotationOffset() const
{
	const USkeletalMeshComponent* Mesh = GetMesh();
	return Mesh ? Mesh->GetRelativeRotation().Quaternion() : FQuat::Identity;
}

FTransform UTheatreMontageSpikeWarpAdapter::Warp(const FTransform& LocalRootMotion, float DeltaSeconds, const FMotionWarpingUpdateContext& Context) const
{
	return WarpLocalRootMotionDelegate.IsBound()
		? WarpLocalRootMotionDelegate.Execute(LocalRootMotion, DeltaSeconds, &Context)
		: LocalRootMotion;
}

// ---------------------------------------------------------------------------------------------------------------------
// The harness
// ---------------------------------------------------------------------------------------------------------------------

namespace TheatreMontageSpike
{
	using namespace TheatreGenAnimBakeCommon;

	// Mirrors of TheatreShotSimCommon.h's values (that header is module-private to the baker/session by its own rule;
	// spikes include TheatreGenAnimBakeCommon.h only). Same literals; nothing here enters a fingerprint.
	static constexpr double GHz = 72.0;                 // fps 24 x k 3 (D16(11))
	static constexpr int32 GSubsteps = 3;
	static constexpr double GPreRollSeconds = 0.5;
	static constexpr double GSettleSpeedCmS = 0.5;
	static constexpr double GStandSeconds = 0.5;        // doc 71 S1 setup 1: "STANDING, 0.5 s idle"
	static constexpr double GGoalCrawlCmS = 10.0;
	static constexpr double GStallWallSeconds = 15.0;
	static constexpr int32 GSpawnGateMaxFrames = 30;
	static constexpr double GDeterminismCm = 0.001;     // D12/D14
	static constexpr double GMaxSimSeconds = 90.0;      // hard cap on one run (the sequence is ~15 s)
	static constexpr double GPhaseCapSeconds = 25.0;    // hard cap on any one phase

	// Doc 71 S1 thresholds (Architect proposals unless ruled).
	static constexpr double GP1Weight = 0.99;
	static constexpr double GP1BoneDeltaCm = 10.0;
	static constexpr double GP2Cm = 1.0, GP2Deg = 1.0;
	static constexpr double GP3Cm = 2.0, GP3Deg = 2.0;
	static constexpr double GP4Ratio = 1.5, GP4YawDegPerStep = 2.0;
	static constexpr double GP4HalfWindowSeconds = 0.25;

	// SP1b. Each value is DERIVED from the clip at start-up with the rule below; only the rule's constants live here.
	// Straight-walk portion of into's walk-in: the prefix over which the ROOT FACING stays within this many degrees of
	// pos 0. The turn to sit is a root rotation (~180 deg); mocap root yaw noise on a straight walk is ~1 deg.
	static constexpr double GStraightYawDeg = 5.0;
	// Turn start (entry=standing) = the first time after the walk-in that the root speed drops below this fraction of
	// the walk-in speed. 0.5: a walk's root-speed gait oscillation stays well inside +-30% of cruise, so half speed can
	// only be crossed by the deceleration itself, and half speed is its midpoint whatever the ramp's length or shape.
	static constexpr double GTurnSpeedFraction = 0.5;
	// "Settled" (into's cap): the first pos >= the warp-window end from which the clip's OWN remaining motion, to the
	// last pos before its auto blend-out, stays within GSettleCm for the pelvis AND the root (and GSettleDeg of root
	// yaw). GSettleCm = half of S1-P9's 1.0 cm pelvis budget: cutting into there can drop at most 0.5 cm of into's own
	// motion, leaving the other half for the into-vs-idle pose difference the crossfade blends across.
	static constexpr double GSettleCm = 0.5;
	static constexpr double GSettleDeg = 0.5;
	// S1-P9 (doc 71 S1, SP1b): slot weight floor across each montage->montage boundary, and the pelvis rise budget over
	// the seated baseline (median of the 0.5 s before the boundary) until out_to_stand's own rise begins.
	static constexpr double GP9Weight = 0.99;
	static constexpr double GP9RiseCm = 1.0;
	static constexpr double GP9BaselineSeconds = 0.5;
	// out_to_stand's "own rise": the first clip time its pelvis (root-motion composed) is GP9RiseCm above its pos-0 value
	// - the same 1.0 cm, so the P9 window ends exactly where out itself would breach P9's budget.
	// Reclaim walk (approach / standing): back toward x0 (the known-clear side). If the facing the clip left is within
	// this angle of that direction, walk along the facing instead, so S1-P4's MONTAGE->RECLAIM yaw term measures the
	// hand-off, not a driver turn (6.9 deg/step at 500 deg/s). 15 deg = <= 52 cm lateral over a 200 cm walk.
	static constexpr double GReclaimFacingTolDeg = 15.0;
	// P7: wall time for the stage actor to compose the activated cache before the verify is declared unstartable.
	static constexpr double GP7ResyncWaitSeconds = 10.0;
	static constexpr double GP7PollSeconds = 0.25;

	static const FName GSlotName(TEXT("DefaultSlot"));
	static const TCHAR* GIntoPath = TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Interactions/Bench/M_interaction_bench_into_F_Rfoot_Montage.M_interaction_bench_into_F_Rfoot_Montage");
	static const TCHAR* GIdlePath = TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Interactions/Bench/M_interaction_bench_idle_loop_Montage.M_interaction_bench_idle_loop_Montage");
	static const TCHAR* GOutPath  = TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Interactions/Bench/M_interaction_bench_out_to_stand_Montage.M_interaction_bench_out_to_stand_Montage");
	static const TCHAR* GCubePath = TEXT("/Engine/BasicShapes/Cube.Cube");

	// S1-V. Montage per montage= key. SP-R: the walk/run vaults warp FrontLedge only, stand warps FrontLedge + BackLedge,
	// the hurdle walk FrontLedge / BackLedge / BackFloor (_Rfoot: its name table carries all three; _Lfoot lacks BackLedge).
	struct FVaultClip { const TCHAR* Key; const TCHAR* Path; };
	static const FVaultClip GVaultClips[] = {
		{ TEXT("walk"),        TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Traversal/Vault/AM_M_Neutral_Traversal_Vault_1_0_walk_F_Rfoot.AM_M_Neutral_Traversal_Vault_1_0_walk_F_Rfoot") },
		{ TEXT("run"),         TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Traversal/Vault/AM_M_Neutral_Traversal_Vault_1_0_run_F_Lfoot.AM_M_Neutral_Traversal_Vault_1_0_run_F_Lfoot") },
		{ TEXT("stand"),       TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Traversal/Vault/AM_M_Neutral_Traversal_Vault_1_0_stand_F_Lfoot.AM_M_Neutral_Traversal_Vault_1_0_stand_F_Lfoot") },
		{ TEXT("hurdle_walk"), TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Traversal/Hurdle/AM_M_Neutral_Traversal_Hurdle_1_0_walk_F_Rfoot.AM_M_Neutral_Traversal_Hurdle_1_0_walk_F_Rfoot") },
	};
	// S1-C (kind=climb). GASP's Mantle_1_0 set: FrontLedge only, SkewWarp on 'attach' (name tables, every variant below).
	// CHT_TraversalMontages_Mover -> nested chooser "Mantles" (PSD_Mantles), ObstacleHeight column: Mantle_1_0 rows (0, 150],
	// Climb_Start_2_5 rows (150, 275] (decoded from the chooser's FloatRange row data, 2026-10-10). Mover's chooser lists the
	// RELAXED mantles; Neutral is the default here because the verified vault is Neutral (same style family); walk_relaxed is
	// the chooser's own. DefaultBoxH = the clip's authored ledge height by name (1_0 = 100 cm, 2_5 = 250 cm) - the run CHECKS
	// it against the 'attach' ledge marker on the animation skeleton (CLIMB AUTHORED line) and warns on a mismatch.
	struct FClimbClip { const TCHAR* Key; const TCHAR* Path; double DefaultBoxH; };
	static const FClimbClip GClimbClips[] = {
		{ TEXT("walk"),         TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Traversal/Mantle/AM_M_Neutral_Traversal_Mantle_1_0_walk_F_Rfoot.AM_M_Neutral_Traversal_Mantle_1_0_walk_F_Rfoot"), 100.0 },
		{ TEXT("run"),          TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Traversal/Mantle/AM_M_Neutral_Traversal_Mantle_1_0_run_F_Lfoot.AM_M_Neutral_Traversal_Mantle_1_0_run_F_Lfoot"), 100.0 },
		{ TEXT("stand"),        TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Traversal/Mantle/AM_M_Neutral_Traversal_Mantle_1_0_stand_F_Lfoot.AM_M_Neutral_Traversal_Mantle_1_0_stand_F_Lfoot"), 100.0 },
		{ TEXT("walk_relaxed"), TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Traversal/Mantle/AM_M_Relaxed_Traversal_Mantle_1_0_walk_F_Rfoot.AM_M_Relaxed_Traversal_Mantle_1_0_walk_F_Rfoot"), 100.0 },
		// EXPERIMENTAL: GASP's (150, 275] band. Unverified that it ends standing on top (it may start a climb state) - S1C-P3 says.
		{ TEXT("high_walk"),    TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Traversal/Climb/AM_M_Neutral_Traversal_Climb_Start_2_5_walk_F_Rfoot.AM_M_Neutral_Traversal_Climb_Start_2_5_walk_F_Rfoot"), 250.0 },
	};
	// Climb box defaults (only when not given). Depth 200: the character must STAND on the top after the clip, and the
	// reclaim walk runs on it. Centre 500 along the leg: front edge at 400 cm leaves a walk-up long enough to reach the
	// clip's entry speed in the vault's clear area (740 cm leg), far edge at 600 stays inside x1.
	static constexpr double GClimbBoxAtCm = 500.0, GClimbBoxDepthCm = 200.0, GClimbAwayCm = 60.0;
	// The reclaim walk on the top stops this far short of the far edge: agent radius 34 (the preamble's AgentRadiusCm) + 6.
	static constexpr double GClimbEdgeMarginCm = 40.0;
	// Below this the shortened reclaim walk is skipped (STANDING on the top directly).
	static constexpr double GClimbMinWalkCm = 10.0;
	// |boxh - authored ledge height| above this = the toe-clip lesson from the vault (90 vs 100 clipped 7 cm): warned.
	static constexpr double GClimbAuthoredTolCm = 5.0;
	static const FName GFrontLedge(TEXT("FrontLedge"));
	static const FName GBackLedge(TEXT("BackLedge"));
	static const FName GBackFloor(TEXT("BackFloor"));
	// GASP AC_TraversalLogic reads this curve at the BackLedge / BackFloor window ends to place BackFloor (name table:
	// GetCurveValueFromAnimation, Distance_From_Ledge, AnimatedDistanceFromFrontLedgeToBackLedge / ...ToBackFloor).
	static const FName GDistanceFromLedgeCurve(TEXT("Distance_From_Ledge"));
	static const FName GMovingTraversalCurve(TEXT("MovingTraversal"));
	// S1-V pass thresholds (doc 71 R71-3a + the S1-V brief).
	static constexpr double GV1Cm = 2.0, GV1Deg = 2.0;
	static constexpr double GV2ClearanceCm = 2.0;
	// P4 descent. "Grounded" = the root within this of the stage ground. 2 cm = the S1V-P3 landing gates themselves (root Z
	// at RECLAIM within 2 cm; driver dZ/step after RECLAIM < 2 cm): handing back above it would make the driver's first ground
	// snap the gated step. It sits well above a standing root's measured noise on flat ground (S1-P9: 0.5 cm max pelvis rise),
	// so a grounded hand-off (the bench) never qualifies, and well below one descent step (the vault's clip falls ~6 cm/step at
	// the landing), so the contact clamp, not the threshold, normally ends the descent at 0.
	static constexpr double GDescentGroundCm = 2.0;
	static constexpr double GDescentGravityCmS2 = 980.0;
	/** GASP's montage stopper (BP_NotifyState_MontageBlendOut): matched by generated-class name on the playing montage's notifies. */
	static const TCHAR* GDescentStopperClass = TEXT("BP_NotifyState_MontageBlendOut_C");
	// Clip entry speed below this = the clip starts from rest: entry=approach cannot join a walk to it.
	static constexpr double GVaultMinEntrySpeedCmS = 30.0;
	// PATH straight-line check (the driver must walk INTO the box, not around it): lateral drift from the x0->x1 line.
	static constexpr double GStraightLateralCm = 1.0;
	// Feet bones for S1V-P2 (doc'd by the lead) + the GASP warp-point bone for S1V-P1's info column.
	static const TCHAR* GFeetBones[] = { TEXT("foot_l"), TEXT("foot_r"), TEXT("ball_l"), TEXT("ball_r") };
	static constexpr int32 GNumFeet = UE_ARRAY_COUNT(GFeetBones);
	// PrecomputedWarp's own sampling rate (RootMotionModifier_PrecomputedWarp.cpp:36). Used ONLY to mirror its
	// first-frame arithmetic in the frame-drop check below.
	static constexpr float GPwSamplingFrameTime = 1.0f / 30.0f;

	static const TCHAR* GBones[] = { TEXT("pelvis"), TEXT("head"), TEXT("hand_l"), TEXT("hand_r"), TEXT("foot_l"), TEXT("foot_r") };
	static constexpr int32 GNumBones = UE_ARRAY_COUNT(GBones);

	// S1-V-abp: pose-vs-clip bones (CSV column order) and the ABP member-name keywords the gate census reads.
	static const TCHAR* GPvcBones[] = { TEXT("pelvis"), TEXT("foot_l"), TEXT("foot_r"), TEXT("hand_l"), TEXT("hand_r") };
	static constexpr int32 GNumPvcBones = UE_ARRAY_COUNT(GPvcBones);
	static const TCHAR* GAbpGateKeys[] = { TEXT("Ground"), TEXT("Foot"), TEXT("Pelvis"), TEXT("Damper"), TEXT("Raycast"), TEXT("MovementMode"),
		TEXT("MovementState"), TEXT("Landed"), TEXT("InAir"), TEXT("RootMotion"), TEXT("Traversal"), TEXT("OffsetRoot"), TEXT("IK"), TEXT("__CustomProperty_") };

	// The retargeter BP_TheatreCharacter's VisibleManny names by its first component tag (doc 77c). Preloaded synchronously
	// before each spawn, as the old rig=dual did, so ABP_GenericRetarget's async LoadAsset finds it resident inside the
	// 0.5 s pre-roll (the RIG STEP0 probe at step 0 aborts the run if it did not).
	static const TCHAR* GRetargeterPath = TEXT("/TheatreLocomotion/Characters/UE5_Mannequins/Rigs/RTG_UEFN_to_UE5_Mannequin.RTG_UEFN_to_UE5_Mannequin");
	static const FName GHandBtsCurve[2] = { FName(TEXT("Retarget_Hand_L_BlendToSource")), FName(TEXT("Retarget_Hand_R_BlendToSource")) };

	// The doc 71 E2 notify list - reported by name in the census whether or not they are on these montages.
	static const TCHAR* GE2Notifies[] = { TEXT("BP_AnimNotify_TriggerRagdoll"), TEXT("BP_NotifyState_OverrideCapsuleCollision"),
		TEXT("BP_NotifyState_OverrideMovementMode"), TEXT("BP_NotifyState_MMI_MotionWarping"), TEXT("BP_NotifyState_MMI_IK") };
	// S1-V additions to the census (the traversal montages' name tables: TraversalBlendOut_C, MontageBlendOut_C, the PSD
	// branch-in / sampling states, the montage notify window).
	static const TCHAR* GVaultNotifies[] = { TEXT("BP_NotifyState_TraversalBlendOut"), TEXT("BP_NotifyState_MontageBlendOut"),
		TEXT("AnimNotifyState_MotionWarping"), TEXT("AnimNotify_PlayMontageNotifyWindow"), TEXT("AnimNotifyState_PoseSearchBranchIn"),
		TEXT("AnimNotifyState_PoseSearchSamplingRange") };

	enum class ERmMode : uint8 { Control, Live, Kinematic };
	enum class EPhase : uint8 { PreRoll, Path1, Stand1, Into, Idle, Out, Path2, Stand2, Done };
	enum class EEntry : uint8 { Approach, Standing, Stop };
	enum class EChain : uint8 { Crossfade, Natural };
	enum class EKind : uint8 { Bench, Vault, Climb };
	/** Vault and climb share every piece of the S1-V machinery (one root-owning traversal montage + a box). */
	static bool IsTraversal(EKind K) { return K == EKind::Vault || K == EKind::Climb; }
	/** Set at Start: kind=vault / climb print EPhase::Into as MONTAGE:vault / MONTAGE:climb (one montage, no idle/out). */
	static const TCHAR* GIntoPhaseName = TEXT("MONTAGE:into");

	static const TCHAR* EntryName(EEntry E)
	{
		switch (E)
		{
		case EEntry::Approach: return TEXT("approach");
		case EEntry::Standing: return TEXT("standing");
		case EEntry::Stop:     return TEXT("stop");
		}
		return TEXT("?");
	}

	static const TCHAR* ChainName(EChain C) { return C == EChain::Crossfade ? TEXT("crossfade") : TEXT("natural"); }

	static const TCHAR* ModeName(ERmMode M)
	{
		switch (M)
		{
		case ERmMode::Control:   return TEXT("control");
		case ERmMode::Live:      return TEXT("live");
		case ERmMode::Kinematic: return TEXT("kinematic");
		}
		return TEXT("?");
	}

	static const TCHAR* PhaseName(EPhase P)
	{
		switch (P)
		{
		case EPhase::PreRoll: return TEXT("PREROLL");
		case EPhase::Path1:   return TEXT("PATH");
		case EPhase::Stand1:  return TEXT("STANDING");
		case EPhase::Into:    return GIntoPhaseName;
		case EPhase::Idle:    return TEXT("MONTAGE:idle");
		case EPhase::Out:     return TEXT("MONTAGE:out");
		case EPhase::Path2:   return TEXT("PATH(reclaimed)");
		case EPhase::Stand2:  return TEXT("STANDING(reclaimed)");
		case EPhase::Done:    return TEXT("DONE");
		}
		return TEXT("?");
	}

	static bool IsMontagePhase(EPhase P) { return P == EPhase::Into || P == EPhase::Idle || P == EPhase::Out; }

	struct FConfig
	{
		ERmMode Mode = ERmMode::Live;
		bool bWarp = false;
		FVector StartFeet = FVector::ZeroVector;
		FVector GoalFeet = FVector::ZeroVector;
		int32 Runs = 1;
		float SpeedCmS = 150.0f;
		double AheadCm = 40.0;
		double AwayCm = 200.0;
		double IdleSeconds = 2.0;
		TOptional<double> SeatTopZ;
		bool bBox = true;
		EEntry Entry = EEntry::Approach;
		EChain Chain = EChain::Crossfade;
		bool bSpeedGiven = false;
		TOptional<double> TurnPosOverride;
		TOptional<double> SettlePosOverride;
		FString P7Slot;
		/** SP1b fix-up 2: overrides the FIRST montage's blend-in (into or vault); unset = the asset's own. 0 allowed. */
		TOptional<double> BlendInOverride;
		// S1-V.
		EKind Kind = EKind::Bench;
		FString VaultKey = TEXT("walk");
		double BoxAtCm = 400.0;     // box centre, cm along x0 -> x1
		double BoxHeightCm = 90.0;
		double BoxDepthCm = 30.0;   // along the leg
		double BoxWidthCm = 120.0;  // across the leg
		bool bAwayGiven = false;
		// S1-C: which box options the command gave (climb defaults apply to the rest).
		bool bBoxAtGiven = false, bBoxHGiven = false, bBoxDGiven = false;
		/** S1-V-attach: compensate a warp-point bone the playback mesh lacks from the animation's own skeleton (default). */
		bool bAttachFromAnim = true;
		bool bAttachSrcGiven = false;
		/** S1-V-abp: abpstate= given on the command line (only frozen is accepted - see Start). */
		bool bAbpStateGiven = false;
	};

	/** One MotionWarping window on a montage, with the modifier settings the S1-V checks need. Times are MONTAGE time,
	 *  computed exactly as UMotionWarpingComponent::UpdateWithContext does (MotionWarpingComponent.cpp:450-451 / 487-492). */
	struct FWarpWindowInfo
	{
		FName Target = NAME_None;
		float Start = 0.0f;
		float End = 0.0f;
		FString ModClass;
		int32 Provider = 0;          // EWarpPointAnimProvider: 0 None, 1 Static, 2 Bone
		FName Bone = NAME_None;
		FTransform StaticPoint = FTransform::Identity;
		bool bWarpTranslation = true;
		bool bIgnoreZ = true;
		bool bWarpRotation = true;
		int32 RotationType = 0;
		bool bSubtractRemaining = false;
	};

	/**
	 * Numbers read from the clips (SP1b). Root-track numbers (no AnimInstance needed) are computed at the command; the
	 * pose numbers need the proxy's AnimInstance (bone container) and are computed at run A's spawn, before any montage.
	 */
	struct FClipNumbers
	{
		double WindowEnd = 0.0;
		// Root at into's warp-window end in the clip's pos-0 root frame (= component space at pos 0).
		FVector DispToWarpEnd = FVector::ZeroVector;
		double DispToWarpEndCm = 0.0;     // its 2D length: the approach hand-off distance
		double YawToWarpEnd = 0.0;
		double ArcToWarpEndCm = 0.0;      // root path length over the same span (info)
		double StraightEnd = 0.0;         // end of the straight walk-in (root facing within GStraightYawDeg of pos 0)
		FVector ApproachDirLocal = FVector(0.0, 1.0, 0.0); // unit 2D chord of the straight walk-in, pos-0 root frame
		double StraightCm = 0.0;
		double WalkSpeedCmS = 0.0;        // median root speed over the straight walk-in
		double TurnThresholdCmS = 0.0;
		double TurnPos = 0.0;             // entry=standing start
		bool bTurnFromClip = false;
		FVector DispTurnToWarpEnd = FVector::ZeroVector; // root at window end in the clip's root frame AT TurnPos
		double DispTurnToWarpEndCm = 0.0;
		double YawTurnToWarpEnd = 0.0;
		FString SpeedProfile;
		// Pose numbers.
		bool bPoseDone = false;
		double SettlePos = -1.0;
		bool bSettleFromClip = false;
		double SettleSearchEnd = 0.0;     // last pos into may reach before its auto blend-out minus idle's blend-in
		double SettlePelvisSpeedCmS = 0.0;
		double RisePos = -1.0;            // out_to_stand's own rise (+GP9RiseCm over out@0; kept for reference)
		double RiseStartPos = -1.0;       // SP1b fix-up 1: the pelvis MINIMUM of out over [0, RisePos] = where its rise starts
		double RiseStartZ = 0.0, RiseOut0Z = 0.0, RiseZ = 0.0; // pelvis Z (clip root frame) at RiseStartPos / 0 / RisePos
		FString PoseHow;
	};

	/** One notify / notify-state on an asset, in that asset's own time. */
	struct FAssetNotify
	{
		FString Label;      // class name, or the notify name for a named notify
		FString Source;     // asset that owns the event (montage or a segment's sequence)
		float Time = 0.0f;  // trigger time in Source's time
		float Duration = 0.0f;
		float MontageTime = 0.0f; // the same instant in montage time
		bool bState = false;
	};

	struct FMontageInfo
	{
		TStrongObjectPtr<UAnimMontage> Montage;
		FString Name;
		float Length = 0.0f;
		float Rate = 1.0f;          // PlayRate 1 x RateScale
		float BlendIn = 0.0f;
		/** How long before its end the montage starts its own auto blend-out (0 if auto blend-out is off). */
		float AutoBlendOutLead = 0.0f;
		bool bHasRootMotion = false;
		// First MotionWarping window (montage time) and its modifier.
		float WindowStart = -1.0f;
		float WindowEnd = -1.0f;
		FName WarpTargetName = NAME_None;
		bool bWindowOnlyInSegments = false;
		FString FirstModClass;      // the first window's modifier class (PrecomputedWarp -> the frame-drop check)
		float FirstWindowEndExact = -1.0f; // the first window's end exactly as the MW component computes it
		TArray<FWarpWindowInfo> Windows; // every Warp window, sorted by start (S1-V)
		TArray<FAssetNotify> Notifies;
		FTransform OfflineFull = FTransform::Identity; // [0, Length], local
	};

	struct FNotifyObs
	{
		FString Label;
		FString Source;
		float TriggerTime = 0.0f;
		bool bState = false;
		int32 BeginStep = INDEX_NONE;
		int32 EndStep = INDEX_NONE;
		FString Effect;
	};

	struct FStepRec
	{
		int32 Step = 0;
		double T = 0.0;
		EPhase Phase = EPhase::PreRoll;
		// Foreground montage (the last one played) as the AnimInstance reports it.
		FString Montage;
		float Pos = -1.0f;
		float InstWeight = 0.0f;
		float SlotWeight = 0.0f;
		bool bSlotActive = false;
		// What the AnimInstance extracted this step (consumed in every mode) and which instance it came from.
		const UAnimMontage* LiveSrc = nullptr;
		float LivePrev = -1.0f, LiveCur = -1.0f;
		FTransform Extracted = FTransform::Identity;
		bool bExtracted = false;
		// What the consumer applied (local, after warp) and its source span.
		const UAnimMontage* AppliedSrc = nullptr;
		float AppliedPrev = -1.0f, AppliedCur = -1.0f;
		FTransform AppliedLocal = FTransform::Identity;
		FTransform PreWarpLocal = FTransform::Identity;
		FVector WorldDeltaT = FVector::ZeroVector;
		double WorldDeltaYaw = 0.0;
		// State after the step.
		FVector ActorLoc = FVector::ZeroVector;
		double ActorYaw = 0.0;
		FTransform MeshWorld = FTransform::Identity;
		FVector Pelvis = FVector::ZeroVector;
		FVector Cs[GNumBones];
		float GroundSpeed = 0.0f;
		bool bDriverTick = true;
		FString Events;
		// S1-V: world positions of GFeetBones, the warp-point bone (S1V-P1 info), the MovingTraversal curve as the ABP sees it.
		FVector FeetW[GNumFeet];
		FVector WarpBoneW = FVector::ZeroVector;
		float CurveMT = 0.0f;
		// S1-V-instr (logging only): the 'attach' bone's world position when the PLAYBACK mesh has it, and the vault
		// montage instance's own blend state (Into's instance, whatever is foreground).
		FVector AttachW = FVector::ZeroVector;
		bool bAttachW = false;
		bool bVFound = false, bVActive = false, bVStopped = false, bVPlaying = false, bVMontageIsActive = false;
		float VWeight = 0.0f, VDesired = 0.0f;
		// S1-DM. MeasWorld = the MEASURED mesh's component transform (single-mesh proxy: the same component and read as MeshWorld,
		// so the two are bitwise equal). Pelvis / Cs / FeetW above come from the measured mesh. Src* = the UEFN sim mesh
		// (dual-mesh proxy only); *Bts = the Retarget_Hand_L/R_BlendToSource curves on each AnimInstance.
		FTransform MeasWorld = FTransform::Identity;
		FVector SrcPelvis = FVector::ZeroVector;
		FVector SrcHandW[2] = { FVector::ZeroVector, FVector::ZeroVector };
		float SrcBts[2] = { 0.0f, 0.0f };
		float VisBts[2] = { 0.0f, 0.0f };
		// S1-V-abp (MONTAGE steps only): GPvcBones in the root bone's frame - the SIM mesh's live pose and the foreground
		// montage's own pose at Pos (root not extracted, its own skeleton). bPvc = measured this step; bPvcBone = both sides
		// have the bone. AbpGates = the sim ABP's gate members (bool / enum only).
		bool bPvc = false;
		bool bPvcBone[GNumPvcBones] = {};
		FVector PvcLive[GNumPvcBones];
		FVector PvcClip[GNumPvcBones];
		FString AbpGates;
		// S1-V-damper: the SIM mesh's live ROOT BONE component-space Z (the frame PvcLive is expressed in), MONTAGE steps.
		double PvcLiveRootCsZ = 0.0;
	};

	struct FRunData
	{
		TArray<FStepRec> Steps;
		int32 IntoPlayStep = INDEX_NONE;   // post-tick at which Montage_Play(into) ran; the montage's first tick is +1
		int32 IdlePlayStep = INDEX_NONE;
		int32 OutPlayStep = INDEX_NONE;
		int32 ReclaimStep = INDEX_NONE;    // post-tick at which the driver got the transform back; its first tick is +1
		int32 DoneStep = INDEX_NONE;
		FTransform IntoStartMesh = FTransform::Identity;
		double IntoStartYaw = 0.0;
		bool bWarpTargetSet = false;
		FVector WarpTargetLoc = FVector::ZeroVector;
		double WarpTargetYaw = 0.0;
		int32 FramesCaptured = 0;
		bool bAlignmentBroken = false;
		FOffDtCounter OffDt;
		double WallSeconds = 0.0;
		TArray<FNotifyObs> Notifies;
		TArray<FString> PawnStateChanges;
		bool bOk = false;
		// SP1b.
		float IntoStartPos = 0.0f;
		double HandoffRemainingCm = -1.0;  // approach: 2D root -> seat at the hand-off step
		double HandoffSpeedCmS = -1.0;
		double IntoSettledPosAtPlay = -1.0; // into's position when idle was started
		TArray<TheatreGenAnim::FSourceFrame> Frames; // S1-P7 capture (run A, p7slot= only)
		// SP1b fix-up 2: the first montage's EFFECTIVE blend-in, and the blend-in root-motion instrumentation sums.
		float FirstBlendIn = 0.0f;
		int32 BlendSteps = 0;
		double BlendSumExtYaw = 0.0, BlendSumClipYaw = 0.0, BlendSumWClipYaw = 0.0;
		double BlendSumExtCm = 0.0, BlendSumClipCm = 0.0, BlendSumWClipCm = 0.0;
		// S1-V.
		float ReclaimPos = -1.0f;          // vault montage position when it stopped being active
		double PathMaxLateralCm = 0.0;     // PATH (pre-hand-off) max 2D distance of the root from the x0 -> x1 line
		double PathMaxDz = 0.0;            // PATH max |root Z - z0|
		// P4 descent (set at the RECLAIM that ends it; bDescent false = the hand-off was grounded, nothing held).
		bool bDescent = false;
		FString DescentPath;
		int32 DescentStartStep = INDEX_NONE; // the step the montage would have handed back on (= the old RECLAIM step)
		float DescentStartPos = -1.0f;
		double DescentStartOverCm = 0.0;     // root over the stage ground there
		int32 DescentSteps = 0;              // RECLAIM step - DescentStartStep = how many steps the hand-off moved
		double HandBackOverCm = 0.0;         // root over the stage ground at the hand-off decision (every RECLAIM, info)
		bool bHandBackGroundHit = false;
		// S1-C: the reclaim walk on the box top (asked vs walked; shortened so it never leaves the top).
		double ClimbAwayAskedCm = -1.0, ClimbAwayCm = -1.0, ClimbTopLeftCm = 0.0;
	};

	struct FSpike
	{
		bool bActive = false;
		FConfig Cfg;
		double Dt = 1.0 / GHz;
		int32 PreRollSteps = 36;
		int32 StandSteps = 36;
		TWeakObjectPtr<UWorld> World;
		TArray<TWeakObjectPtr<UPrimitiveComponent>> GroundIgnored;
		FMontageInfo Into, Idle, Out;

		int32 RunIndex = 0;
		FRunData Runs[2];

		// Per-run live state.
		TWeakObjectPtr<ATheatreCharacterProxy> Actor;
		TWeakObjectPtr<AActor> Box;
		TWeakObjectPtr<UTheatreMontageSpikeWarpAdapter> Adapter;
		EPhase Phase = EPhase::PreRoll;
		int32 WorldTicks = 0;
		int32 PhaseStartStep = 0;
		int32 StillSteps = 0;
		FVector PathGoal = FVector::ZeroVector;
		const UAnimMontage* LiveSrc = nullptr;   // GetRootMotionMontageInstance() after the previous post-tick
		const FMontageInfo* KinSrc = nullptr;     // kinematic source; Mover's clock
		int32 KinFirstStep = 0;
		float KinStartPos = 0.0f;                 // the montage position the kinematic clock starts from
		FClipNumbers Clip;
		FVector StopMark = FVector::ZeroVector;   // entry=standing: where the walk stops
		bool bP7 = false;
		bool bDriverZeroed = false;               // entry=approach: driver velocity cleared once into is fully in
		TWeakObjectPtr<const USkeletalMesh> P7Mesh;
		const UAnimMontage* Foreground = nullptr;
		TArray<int32> OpenNotify;                 // indices into Runs[R].Notifies, currently-active states
		FString PawnSig;
		int32 DiscardedSteps = 0;
		double DiscardedCm = 0.0;
		float SeatHeightCm = -1.0f;
		FString SeatHow;
		/** S1-V: the obstacle and every warp target, built from the box at Start (targets) and run A's spawn (root targets). */
		struct FVaultTarget
		{
			FName Name = NAME_None;
			int32 Window = INDEX_NONE;            // index into Into.Windows
			FTransform Target = FTransform::Identity;      // the warp target sent to the MW component (GASP convention)
			FTransform Offset = FTransform::Identity;      // the EFFECTIVE root-relative-to-warp-point offset (engine's, or Theatre's compensation)
			FTransform RootTarget = FTransform::Identity;  // Offset * Target: where the ROOT must be at the window end
			bool bRootReady = false;
			// S1-V-attach.
			FTransform EngineOffset = FTransform::Identity; // the modifier's CachedOffsetFromWarpPoint, recomputed with the engine utility
			FTransform SentTarget = FTransform::Identity;   // what StartVault hands AddOrUpdateWarpTargetFromTransform
			bool bAnimOffset = false;                       // the warp point was read off the ANIMATION's skeleton
			FTransform AnimOffset = FTransform::Identity;   // engine-convention root-relative-to-warp-point, from the animation skeleton
			FTransform AnimPointRelRootCs = FTransform::Identity; // the warp point relative to the root, UNROTATED component space (S1V-P1 measure)
			FString Path;                                   // NONE / ENGINE / THEATRE / ...
		};
		FVector LegDir = FVector::ForwardVector;  // unit 2D, x0 -> x1
		FVector LegRight = FVector::RightVector;
		FVector BoxCentre = FVector::ZeroVector;  // on the floor
		double GroundZ = 0.0;
		double TopZ = 0.0;
		double LegYaw = 0.0;
		TArray<FVaultTarget> VTargets;
		FString BackFloorHow;
		FVector ApproachAnchor = FVector::ZeroVector; // approach hand-off is measured to this (seat; vault: FrontLedge ROOT target)
		bool bWarpBoneValid = false;
		FName WarpBone = NAME_None;
		bool bAttachOnMesh = false;               // S1-V-instr: 'attach' is on the PLAYBACK mesh (CSV attach_* columns)
		// S1-V-mode bench fix (dual-mesh proxy only; a single-mesh proxy never sets it): into's warp window puts the warp-point
		// BONE (the seat point, 'attach') on the target, so the ROOT ends at AnimOffset * target. Set per run in StartInto.
		bool bBenchAttach = false;
		FName BenchBone = NAME_None;
		float BenchWindowEnd = 0.0f;
		bool bBenchIgnoreZ = true;
		FTransform BenchAnimOffset = FTransform::Identity;    // root relative to the warp point (engine convention, anim skeleton)
		FTransform BenchEngineOffset = FTransform::Identity;  // the same from the engine utility (cross-check, logged)
		FTransform BenchPointRelRootCs = FTransform::Identity; // the warp point relative to the root, UNROTATED component space
		// P2 (doc 77): ATheatreCharacterProxy::HasDualRig() of the spawned proxy, cached at each spawn (the Blueprint decides;
		// the value cannot change during a run). true = SIM SkelComp (UEFN) + VISIBLE 'VisibleManny' (SKM_Manny, retargeted).
		// Everything that used to key on rig=dual keys on this. The retargeter preloaded before spawn (logging only).
		bool bProxyDual = false;
		TWeakObjectPtr<UObject> RigRetargeter;
		bool bFeetValid[GNumFeet] = { false, false, false, false };
		// S1-V-abp: the last ABP-GATES text logged, and the run it was logged in (each run logs its first montage step).
		FString LastAbpGates;
		int32 AbpGatesRun = INDEX_NONE;
		// P1: the proxy's pawn-state override, per run.
		struct FPawnSeam
		{
			bool bSet = false;                    // the override is on the proxy now
			int32 Run = INDEX_NONE;
			int32 FirstStep = INDEX_NONE;
			int32 Steps = 0;                      // montage steps the override was written on
			int32 GroundMisses = 0;               // live traces that found no stage ground (driver's value used instead)
			double GroundZMin = TNumericLimits<double>::Max();
			double GroundZMax = TNumericLimits<double>::Lowest();
			FTheatrePawnAnimOverride Last;        // what the previous step wrote (= what this step's ABP fetch should hold)
			bool bHaveLast = false;
			int32 Checked = 0;                    // steps whose ABP copy was compared with Last
			int32 ModeMismatch = 0, VelMismatch = 0, GroundMismatch = 0;
			int32 FirstMismatch = INDEX_NONE;
			bool bReadbackLogged = false;
		};
		FPawnSeam PawnSeam;
		// P4 (doc 77): the consumer owns the descent. Per run (reset at spawn; the hook is removed in DestroyRunActors).
		struct FDescent
		{
			// The stopper wrapper (class-wide UFunction native pointer; only THIS proxy's calls are ever skipped).
			TWeakObjectPtr<UFunction> HookFn;
			FNativeFuncPtr HookOrig = nullptr;
			bool bHooked = false;
			const FObjectPropertyBase* MeshParam = nullptr;  // Received_NotifyTick's MeshComp
			const FObjectPropertyBase* AnimParam = nullptr;  // ... and Animation (the notify's owning asset)
			const FBoolProperty* RetParam = nullptr;
			int32 HookNonGameThread = 0;
			// Ground under the root after each MONTAGE step's APPLY (what the wrapper reads in the NEXT world tick).
			bool bGroundHit = false;
			double OverCm = 0.0;
			double GroundZ = 0.0;
			bool bAirborne = false;
			// The descent itself.
			bool bActive = false;                 // first suppressed stop / hold start .. RECLAIM
			bool bSuppressed = false;             // path (a) ran
			bool bHold = false;                   // path (b) running: the engine stopped the montage, the consumer drives
			bool bBallistic = false;              // path (b) past the clip's end
			bool bSelfStopped = false;            // grounded but the stopper did not fire: stopped with the asset's blend-out
			const FMontageInfo* Src = nullptr;
			int32 StartStep = INDEX_NONE;
			float StartPos = -1.0f;
			double StartZ = 0.0, StartOverCm = 0.0;
			int32 Suppressions = 0;               // stopper ticks skipped
			int32 ClipHoldSteps = 0, BallisticSteps = 0;
			float HoldPos = 0.0f;                 // path (b) clip clock
			int32 HoldStartStep = INDEX_NONE;
			float HoldStartPos = -1.0f;
			double VzCmS = 0.0;                   // ballistic vertical velocity
			FVector VhCmS = FVector::ZeroVector;  // ballistic horizontal velocity (held)
			FVector LastAppliedVel = FVector::ZeroVector; // last MONTAGE step's applied world delta / dt
			int32 GroundedStep = INDEX_NONE;
			int32 ClampSteps = 0;
			double MaxClampCm = 0.0;
		};
		FDescent Descent;
		bool bPendingSpawn = false;
		int32 SpawnWaitFrames = 0;
		bool bRunDone = false;
		FString PendingAbort;
		double StartWall = 0.0;
		double RunWallStart = 0.0;
		double LastTickWall = 0.0;
		FString Stamp;

		FDelegateHandle PostTickHandle;
		FDelegateHandle CleanupHandle;
		FDelegateHandle ExitHandle;
		FTSTicker::FDelegateHandle TickerHandle;
	};
	static FSpike G;
	static FFixedStepClock GClock;

	/** The read-back check's pass-line tag: S1-P7 on the bench, S1V-P5 on the vault, S1C-P5 on the climb (same machinery). */
	static const TCHAR* P7Tag() { return G.Cfg.Kind == EKind::Climb ? TEXT("S1C-P5") : (G.Cfg.Kind == EKind::Vault ? TEXT("S1V-P5") : TEXT("S1-P7")); }
	/** Traversal gate prefix: S1V (vault) / S1C (climb). The gate functions are shared; only the name differs. */
	static const TCHAR* TravGate() { return G.Cfg.Kind == EKind::Climb ? TEXT("S1C") : TEXT("S1V"); }
	static const TCHAR* KindName() { return G.Cfg.Kind == EKind::Climb ? TEXT("climb") : (G.Cfg.Kind == EKind::Vault ? TEXT("vault") : TEXT("bench")); }

	// -----------------------------------------------------------------------------------------------------------------
	// Small helpers
	// -----------------------------------------------------------------------------------------------------------------

	static double YawOf(const FQuat& Q) { return Q.Rotator().Yaw; }
	static double AbsYawDelta(double A, double B) { return FMath::Abs(FMath::FindDeltaAngleDegrees(A, B)); }
	static FString V3(const FVector& V) { return FString::Printf(TEXT("(%.3f,%.3f,%.3f)"), V.X, V.Y, V.Z); }
	static FString RmText(const FTransform& T) { return FString::Printf(TEXT("%.3fcm/%.3fdeg"), T.GetTranslation().Size(), YawOf(T.GetRotation())); }

	static FAnimMontageInstance* FindInstance(UAnimInstance* Anim, const UAnimMontage* M)
	{
		if (!Anim || !M)
		{
			return nullptr;
		}
		for (int32 I = Anim->MontageInstances.Num() - 1; I >= 0; --I)
		{
			FAnimMontageInstance* Inst = Anim->MontageInstances[I];
			if (Inst && Inst->Montage.Get() == M)
			{
				return Inst;
			}
		}
		return nullptr;
	}

	static FTransform OfflineRm(const FMontageInfo& M, float A, float B)
	{
		const float L = M.Length;
		return UMotionWarpingUtilities::ExtractRootMotionFromAnimation(M.Montage.Get(), FMath::Clamp(A, 0.0f, L), FMath::Clamp(B, 0.0f, L));
	}

	static FString NotifyLabel(const FAnimNotifyEvent& Ev)
	{
		if (Ev.NotifyStateClass)
		{
			return Ev.NotifyStateClass->GetClass()->GetName();
		}
		if (Ev.Notify)
		{
			return Ev.Notify->GetClass()->GetName();
		}
		return FString::Printf(TEXT("named:%s"), *Ev.NotifyName.ToString());
	}

	static FString CsvSafe(FString S)
	{
		S.ReplaceInline(TEXT(","), TEXT(";"));
		S.ReplaceInline(TEXT("\n"), TEXT(" "));
		return S;
	}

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

	/** UAnimInstance::RootMotionMode is private (AnimInstance.h:372) with no getter; read it through reflection. -1 = unreadable. */
	static int32 ReadRootMotionMode(const UAnimInstance* Anim)
	{
		static const FByteProperty* Prop = CastField<FByteProperty>(UAnimInstance::StaticClass()->FindPropertyByName(TEXT("RootMotionMode")));
		return (Prop && Anim) ? static_cast<int32>(Prop->GetPropertyValue_InContainer(Anim)) : -1;
	}

	static FString SpikeDir() { return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TheatreGenAnim"), TEXT("spike")); }

	// -----------------------------------------------------------------------------------------------------------------
	// Asset census (resolves SP-R's UNKNOWNs: warp target name, windows, root-motion flags, notify lists)
	// -----------------------------------------------------------------------------------------------------------------

	static bool LoadMontage(const TCHAR* Path, FMontageInfo& Out)
	{
		UAnimMontage* M = LoadObject<UAnimMontage>(nullptr, Path);
		if (!M)
		{
			UE_LOG(LogTheatreMontageSpike, Error, TEXT("Could not load montage %s"), Path);
			return false;
		}
		Out = FMontageInfo();
		Out.Montage = TStrongObjectPtr<UAnimMontage>(M);
		Out.Name = M->GetName();
		Out.Length = M->GetPlayLength();
		Out.Rate = M->RateScale;
		Out.BlendIn = M->BlendIn.GetBlendTime();
		// FAnimMontageInstance::Advance's auto blend-out trigger: BlendOutTriggerTime if >= 0, else the blend-out time.
		Out.AutoBlendOutLead = M->bEnableAutoBlendOut ? (M->BlendOutTriggerTime >= 0.0f ? M->BlendOutTriggerTime : M->BlendOut.GetBlendTime()) : 0.0f;
		Out.bHasRootMotion = M->HasRootMotion();
		Out.OfflineFull = UMotionWarpingUtilities::ExtractRootMotionFromAnimation(M, 0.0f, Out.Length);
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("  ASSET %s blends: in %.3fs option %d mode %d (0 Standard, 1 Inertialization) profile %s | out %.3fs option %d mode %d | autoBlendOut %d -> starts %.3fs before the end (pos %.4f)"),
			*Out.Name, M->BlendIn.GetBlendTime(), static_cast<int32>(M->BlendIn.GetBlendOption()), static_cast<int32>(M->BlendModeIn), *GetNameSafe(M->BlendProfileIn.Get()),
			M->BlendOut.GetBlendTime(), static_cast<int32>(M->BlendOut.GetBlendOption()), static_cast<int32>(M->BlendModeOut),
			M->bEnableAutoBlendOut ? 1 : 0, Out.AutoBlendOutLead, Out.Length - Out.AutoBlendOutLead);

		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("  ASSET %s: length %.4fs rateScale %.3f blendIn %.3fs blendOut %.3fs blendOutTrigger %.3fs | montage bEnableRootMotionTranslation=%d bEnableRootMotionRotation=%d rootLock=%d HasRootMotion=%d | offline root motion [0,len]: T=%s yaw %.3f"),
			*Out.Name, Out.Length, M->RateScale, Out.BlendIn, M->BlendOut.GetBlendTime(), M->BlendOutTriggerTime,
			M->bEnableRootMotionTranslation ? 1 : 0, M->bEnableRootMotionRotation ? 1 : 0, static_cast<int32>(M->RootMotionRootLock.GetValue()),
			Out.bHasRootMotion ? 1 : 0, *V3(Out.OfflineFull.GetTranslation()), YawOf(Out.OfflineFull.GetRotation()));

		auto AddNotify = [&Out, M](const FAnimNotifyEvent& Ev, const FString& Source, float MontageTime, const FAnimSegment* Seg)
		{
			FAssetNotify N;
			N.Label = NotifyLabel(Ev);
			N.Source = Source;
			N.Time = Ev.GetTriggerTime();
			N.Duration = Ev.GetDuration();
			N.MontageTime = MontageTime;
			N.bState = Ev.NotifyStateClass != nullptr;
			Out.Notifies.Add(N);
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("    notify %s%s on %s @ %.4fs (montage %.4fs) dur %.4fs weightThreshold %.3f chance %.3f"),
				N.bState ? TEXT("STATE ") : TEXT(""), *N.Label, *Source, N.Time, MontageTime, N.Duration,
				Ev.TriggerWeightThreshold, Ev.NotifyTriggerChance);

			if (const UAnimNotifyState_MotionWarping* MW = Cast<UAnimNotifyState_MotionWarping>(Ev.NotifyStateClass))
			{
				const URootMotionModifier* Mod = MW->RootMotionModifier;
				const URootMotionModifier_Warp* Warp = Cast<URootMotionModifier_Warp>(Mod);
				UE_LOG(LogTheatreMontageSpike, Log,
					TEXT("      MOTION WARPING window [%.4f, %.4f]s modifier=%s warpTargetName='%s' warpPointAnimProvider=%d bWarpTranslation=%d bIgnoreZAxis=%d bWarpRotation=%d"),
					Ev.GetTriggerTime(), Ev.GetEndTriggerTime(), *GetNameSafe(Mod ? Mod->GetClass() : nullptr),
					Warp ? *Warp->WarpTargetName.ToString() : TEXT("<not a Warp modifier>"),
					Warp ? static_cast<int32>(Warp->WarpPointAnimProvider) : -1,
					Warp ? (Warp->bWarpTranslation ? 1 : 0) : -1, Warp ? (Warp->bIgnoreZAxis ? 1 : 0) : -1, Warp ? (Warp->bWarpRotation ? 1 : 0) : -1);
				if (const URootMotionModifier_PrecomputedWarp* Pre = Cast<URootMotionModifier_PrecomputedWarp>(Mod))
				{
					UE_LOG(LogTheatreMontageSpike, Log, TEXT("      PrecomputedWarp: updateMode=%d alignOffset T=%s R=%s forceUpright=%d"),
						static_cast<int32>(Pre->UpdateMode), *V3(Pre->AlignOffset.GetTranslation()),
						*Pre->AlignOffset.GetRotation().Rotator().ToCompactString(), Pre->bForceTargetTransformUpright ? 1 : 0);
				}
				// The window exactly as UMotionWarpingComponent::UpdateWithContext computes it (float, clamped).
				FWarpWindowInfo W;
				if (Seg && Seg->GetAnimReference())
				{
					const float RefLen = Seg->GetAnimReference()->GetPlayLength();
					W.Start = (FMath::Clamp(Ev.GetTriggerTime(), 0.f, RefLen) - Seg->AnimStartTime) + Seg->StartPos;
					W.End = (FMath::Clamp(Ev.GetEndTriggerTime(), 0.f, RefLen) - Seg->AnimStartTime) + Seg->StartPos;
				}
				else
				{
					W.Start = FMath::Clamp(Ev.GetTriggerTime(), 0.f, M->GetPlayLength());
					W.End = FMath::Clamp(Ev.GetEndTriggerTime(), 0.f, M->GetPlayLength());
				}
				W.ModClass = GetNameSafe(Mod ? Mod->GetClass() : nullptr);
				if (Warp)
				{
					W.Target = Warp->WarpTargetName;
					W.Provider = static_cast<int32>(Warp->WarpPointAnimProvider);
					W.Bone = Warp->WarpPointAnimBoneName;
					W.StaticPoint = Warp->WarpPointAnimTransform;
					W.bWarpTranslation = Warp->bWarpTranslation;
					W.bIgnoreZ = Warp->bIgnoreZAxis;
					W.bWarpRotation = Warp->bWarpRotation;
					W.RotationType = static_cast<int32>(Warp->RotationType);
					W.bSubtractRemaining = Warp->bSubtractRemainingRootMotion;
					Out.Windows.Add(W);
					UE_LOG(LogTheatreMontageSpike, Log, TEXT("      window '%s' (MW-component times) [%.4f, %.4f] warpPointBone '%s' rotationType %d subtractRemaining %d"),
						*W.Target.ToString(), W.Start, W.End, *W.Bone.ToString(), W.RotationType, W.bSubtractRemaining ? 1 : 0);
				}
				if (Out.WindowStart < 0.0f && Warp)
				{
					Out.WindowStart = MontageTime;
					Out.WindowEnd = MontageTime + (Ev.GetEndTriggerTime() - Ev.GetTriggerTime());
					Out.WarpTargetName = Warp->WarpTargetName;
					Out.bWindowOnlyInSegments = (Source != Out.Name);
					Out.FirstModClass = W.ModClass;
					Out.FirstWindowEndExact = W.End;
				}
			}
		};

		for (const FAnimNotifyEvent& Ev : M->Notifies)
		{
			AddNotify(Ev, Out.Name, Ev.GetTriggerTime(), nullptr);
		}
		for (const FSlotAnimationTrack& Slot : M->SlotAnimTracks)
		{
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("    slot '%s': %d segment(s)"), *Slot.SlotName.ToString(), Slot.AnimTrack.AnimSegments.Num());
			for (const FAnimSegment& Seg : Slot.AnimTrack.AnimSegments)
			{
				const UAnimSequenceBase* Ref = Seg.GetAnimReference();
				const UAnimSequence* Seq = Cast<UAnimSequence>(Ref);
				UE_LOG(LogTheatreMontageSpike, Log,
					TEXT("      segment %s [anim %.4f..%.4f] at montage %.4f rate %.3f | bEnableRootMotion=%d bForceRootLock=%d rootLock=%d"),
					*GetNameSafe(Ref), Seg.AnimStartTime, Seg.AnimEndTime, Seg.StartPos, Seg.AnimPlayRate,
					Seq ? (Seq->bEnableRootMotion ? 1 : 0) : -1, Seq ? (Seq->bForceRootLock ? 1 : 0) : -1,
					Seq ? static_cast<int32>(Seq->RootMotionRootLock.GetValue()) : -1);
				if (Ref && Slot.SlotName == M->SlotAnimTracks[0].SlotName)
				{
					for (const FAnimNotifyEvent& Ev : Ref->Notifies)
					{
						// Same conversion UMotionWarpingComponent::UpdateWithContext uses (MotionWarpingComponent.cpp:487-489).
						AddNotify(Ev, Ref->GetName(), (Ev.GetTriggerTime() - Seg.AnimStartTime) + Seg.StartPos, &Seg);
					}
				}
			}
		}
		Out.Windows.Sort([](const FWarpWindowInfo& A, const FWarpWindowInfo& B) { return A.Start < B.Start; });
		return true;
	}

	/** UAnimationWarpingLibrary::GetCurveValueFromAnimation, mirrored (AnimationWarpingLibrary.cpp:23-58) - Theatre does
	 *  not depend on AnimationWarpingRuntime and the spike may not change Build.cs. Montage: the first slot's segment at T.
	 *  Also reads a curve on the montage itself (the traversal montages carry MovingTraversal there). */
	static bool CurveValueAt(const UAnimSequenceBase* Anim, FName Curve, float T, float& OutValue)
	{
		OutValue = 0.0f;
		if (!Anim)
		{
			return false;
		}
		if (const UAnimMontage* Montage = Cast<UAnimMontage>(Anim))
		{
			if (Montage->SlotAnimTracks.Num() > 0)
			{
				if (const FAnimSegment* Seg = Montage->SlotAnimTracks[0].AnimTrack.GetSegmentAtTime(T))
				{
					const UAnimSequenceBase* Ref = Seg->GetAnimReference();
					if (Ref && Ref->HasCurveData(Curve))
					{
						const float AnimT = FMath::Clamp(Seg->ConvertTrackPosToAnimPos(T), Seg->AnimStartTime, Seg->AnimEndTime);
						OutValue = Ref->EvaluateCurveData(Curve, FAnimExtractContext(static_cast<double>(AnimT)));
						return true;
					}
				}
			}
		}
		if (Anim->HasCurveData(Curve))
		{
			OutValue = Anim->EvaluateCurveData(Curve, FAnimExtractContext(static_cast<double>(T)));
			return true;
		}
		return false;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// SP1b fix-up 2: PrecomputedWarp first-frame arithmetic, mirrored with the SAME types
	// (RootMotionModifier_PrecomputedWarp.cpp:163-196; ActualStartTime / RoundedEndTime are float members, .h:146-147).
	//   RoundedEndTime = ActualStartTime + Ceil((EndTime - ActualStartTime) / S) * S        (double, stored as float)
	//   NumFrames      = 1 + RoundToInt((RoundedEndTime - ActualStartTime) / S)             (P0 THEATRE EDIT, :196)
	// COMPUTED BY THE SPIKE, NOT READ FROM THE ENGINE: the modifier keeps NumFrames local. P0 (doc 77) replaced the
	// engine's implicit truncation with RoundToInt; this mirror models the EDITED engine. Before P0 the quotient's float
	// landing on N - eps truncated to N - 1 and dropped the LAST 1/30 s frame (the 2.92 deg standing miss at pos 2.0972).
	// With rounding, NumFrames < Expected can only mean the engine build does not carry the edit, or a quotient off by
	// >= 0.5 frame (not float error) - either way the line says so.
	// -----------------------------------------------------------------------------------------------------------------
	struct FPwFrameCheck
	{
		float ActualStart = 0.0f;
		float RoundedEnd = 0.0f;
		int32 NumFrames = 0;
		int32 Expected = 0;
		float AlignedPos = 0.0f;  // clip time the warp aligns with its target
		bool bDrop = false;
	};

	static FPwFrameCheck PwFrameCheck(float ActualStartTime, float EndTime)
	{
		constexpr float S = GPwSamplingFrameTime;
		FPwFrameCheck C;
		C.ActualStart = ActualStartTime;
		C.RoundedEnd = static_cast<float>(ActualStartTime + FMath::CeilToDouble((EndTime - ActualStartTime) / S) * S);
		C.NumFrames = 1 + FMath::RoundToInt((C.RoundedEnd - ActualStartTime) / S); // P0: same expression as the engine's :196
		C.Expected = 1 + static_cast<int32>(FMath::CeilToDouble((EndTime - ActualStartTime) / S));
		C.AlignedPos = ActualStartTime + static_cast<float>(C.NumFrames - 1) * S;
		C.bDrop = C.NumFrames < C.Expected;
		return C;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Clip numbers (SP1b): everything the approach / standing entries and the crossfade chain need, read from the assets
	// -----------------------------------------------------------------------------------------------------------------

	/**
	 * into's root track, sampled on the bake step from pos 0 to the warp-window end: hand-off distance, walk-in speed,
	 * approach direction, turn start. UMotionWarpingUtilities::ExtractRootMotionFromAnimation(into, 0, t) is the root at t
	 * in the pos-0 root frame (component space), the same call S1-P2 measures against.
	 */
	static void ComputeRootNumbers(const FMontageInfo& M, const FConfig& Cfg, double Dt, FClipNumbers& C)
	{
		C.WindowEnd = M.WindowEnd >= 0.0f ? M.WindowEnd : M.Length;
		TArray<double> Tm;
		TArray<FVector> P;
		TArray<double> Yaw;
		auto Sample = [&](double T)
		{
			const FTransform X = OfflineRm(M, 0.0f, static_cast<float>(T));
			Tm.Add(T);
			P.Add(X.GetTranslation());
			Yaw.Add(YawOf(X.GetRotation()));
		};
		for (int32 K = 0; K * Dt < C.WindowEnd - 1e-6; ++K)
		{
			Sample(K * Dt);
		}
		Sample(C.WindowEnd);
		const int32 Last = P.Num() - 1;

		C.DispToWarpEnd = P[Last];
		C.DispToWarpEndCm = FVector(P[Last].X, P[Last].Y, 0.0).Size();
		C.YawToWarpEnd = Yaw[Last];

		TArray<double> Speed;
		Speed.SetNumZeroed(P.Num());
		C.ArcToWarpEndCm = 0.0;
		for (int32 K = 1; K <= Last; ++K)
		{
			const double D = FVector::Dist2D(P[K], P[K - 1]);
			C.ArcToWarpEndCm += D;
			Speed[K] = D / FMath::Max(Tm[K] - Tm[K - 1], 1e-9);
		}

		// Straight walk-in: the prefix over which the root facing stays within GStraightYawDeg of pos 0.
		int32 KS = Last;
		for (int32 K = 1; K <= Last; ++K)
		{
			if (AbsYawDelta(Yaw[K], Yaw[0]) > GStraightYawDeg)
			{
				KS = FMath::Max(1, K - 1);
				break;
			}
		}
		C.StraightEnd = Tm[KS];
		const FVector Chord(P[KS].X - P[0].X, P[KS].Y - P[0].Y, 0.0);
		C.StraightCm = Chord.Size();
		C.ApproachDirLocal = C.StraightCm > 1.0 ? Chord / C.StraightCm : FVector(C.DispToWarpEnd.X, C.DispToWarpEnd.Y, 0.0).GetSafeNormal();

		// Walk-in speed: MEDIAN root speed over the straight walk-in (robust to the gait oscillation and to the start of the
		// deceleration that may precede the root's rotation).
		TArray<double> Straight;
		for (int32 K = 1; K <= KS; ++K)
		{
			Straight.Add(Speed[K]);
		}
		Straight.Sort();
		C.WalkSpeedCmS = Straight.Num() ? Straight[Straight.Num() / 2] : 0.0;
		C.TurnThresholdCmS = GTurnSpeedFraction * C.WalkSpeedCmS;

		// Turn start: first sample after the clip is at walking speed whose interval runs below the threshold; the turn
		// starts at the BEGINNING of that interval.
		int32 KC = INDEX_NONE, KT = INDEX_NONE;
		for (int32 K = 1; K <= Last && KC == INDEX_NONE; ++K)
		{
			KC = Speed[K] >= C.TurnThresholdCmS ? K : INDEX_NONE;
		}
		for (int32 K = KC == INDEX_NONE ? Last + 1 : KC + 1; K <= Last; ++K)
		{
			if (Speed[K] < C.TurnThresholdCmS)
			{
				KT = K;
				break;
			}
		}
		if (Cfg.TurnPosOverride.IsSet())
		{
			C.TurnPos = FMath::Clamp(Cfg.TurnPosOverride.GetValue(), 0.0, C.WindowEnd);
			C.bTurnFromClip = false;
		}
		else if (KT != INDEX_NONE)
		{
			C.TurnPos = Tm[KT - 1];
			C.bTurnFromClip = true;
		}
		else
		{
			C.TurnPos = C.StraightEnd; // no slow-down before the warp end: fall back to where the facing starts to turn
			C.bTurnFromClip = false;
		}
		const FTransform Rem = OfflineRm(M, static_cast<float>(C.TurnPos), static_cast<float>(C.WindowEnd));
		C.DispTurnToWarpEnd = Rem.GetTranslation();
		C.DispTurnToWarpEndCm = FVector(C.DispTurnToWarpEnd.X, C.DispTurnToWarpEnd.Y, 0.0).Size();
		C.YawTurnToWarpEnd = YawOf(Rem.GetRotation());

		C.SpeedProfile.Reset();
		const int32 Every = FMath::Max(1, FMath::RoundToInt(0.1 / Dt));
		for (int32 K = Every; K <= Last; K += Every)
		{
			C.SpeedProfile += FString::Printf(TEXT(" %.1f:%.0f/%.0f"), Tm[K], Speed[K], FMath::FindDeltaAngleDegrees(Yaw[0], Yaw[K]));
		}

		// The forward / lateral split of the hand-off displacement, along the straight walk-in's direction.
		const FVector D2(C.DispToWarpEnd.X, C.DispToWarpEnd.Y, 0.0);
		const double Fwd = D2 | C.ApproachDirLocal;
		const double Lat = (D2 - C.ApproachDirLocal * Fwd).Size();
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("  CLIP NUMBERS (%s root track, %.4f s steps, [0, %s warp-window end %.4f]): displacement to the warp end %s = %.2f cm 2D (forward %.2f / lateral %.2f along the walk-in; dz %.2f; path length %.2f cm), yaw %.2f deg"),
			*M.Name, Dt, *M.WarpTargetName.ToString(), C.WindowEnd, *V3(C.DispToWarpEnd), C.DispToWarpEndCm, Fwd, Lat, C.DispToWarpEnd.Z, C.ArcToWarpEndCm, C.YawToWarpEnd);
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("  CLIP NUMBERS: straight walk-in [0, %.4f] s (root facing within %.0f deg of pos 0), chord %.2f cm along local %s; WALK-IN SPEED = median root speed over it = %.2f cm/s (%d samples)"),
			C.StraightEnd, GStraightYawDeg, C.StraightCm, *V3(C.ApproachDirLocal), C.WalkSpeedCmS, Straight.Num());
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("  CLIP NUMBERS: TURN START = %.4f s (%s; threshold %.0f%% of walk-in = %.2f cm/s); displacement turn -> warp end %s = %.2f cm 2D, yaw %.2f deg"),
			C.TurnPos, Cfg.TurnPosOverride.IsSet() ? TEXT("turnpos= override") : (C.bTurnFromClip ? TEXT("first slow interval after walking speed") : TEXT("NO slow-down before the warp end - fell back to the straight walk-in's end")),
			100.0 * GTurnSpeedFraction, C.TurnThresholdCmS, *V3(C.DispTurnToWarpEnd), C.DispTurnToWarpEndCm, C.YawTurnToWarpEnd);
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("  CLIP NUMBERS: root speed cm/s / facing deg every 0.1 s:%s"), *C.SpeedProfile);
	}

	/** A bone's position at clip time T in the root frame at StartPos (root-locked pose composed with the root track). */
	static FVector ClipBoneInFrame(const UAnimInstance* Anim, const FMontageInfo& M, float StartPos, float T, FName Bone)
	{
		FTransform Cs;
		UMotionWarpingUtilities::ExtractBoneTransformFromAnimationAtTime(Anim, M.Montage.Get(), T, /*bExtractRootMotion=*/true, Bone, /*bLocalSpace=*/false, Cs);
		return OfflineRm(M, StartPos, T).TransformPosition(Cs.GetTranslation());
	}

	/** into's settle point and out's rise, from the poses. Needs the proxy's AnimInstance; run A's spawn, before any montage. */
	static void ComputePoseNumbers(const UAnimInstance* Anim)
	{
		FClipNumbers& C = G.Clip;
		const FMontageInfo& I = G.Into;
		const double Dt = G.Dt;
		static const FName Pelvis(TEXT("pelvis"));

		// SETTLE. Search [warp end, the last pos into may hold before its own auto blend-out, minus idle's blend-in so the
		// crossfade also finishes before that].
		C.SettleSearchEnd = I.Length - I.AutoBlendOutLead - G.Idle.BlendIn - Dt;
		TArray<double> Tm, Yaw;
		TArray<FVector> Pel, Root;
		for (int32 K = 0; C.WindowEnd + K * Dt <= C.SettleSearchEnd + 1e-9; ++K)
		{
			const double T = C.WindowEnd + K * Dt;
			const FTransform X = OfflineRm(I, 0.0f, static_cast<float>(T));
			Tm.Add(T);
			Root.Add(X.GetTranslation());
			Yaw.Add(YawOf(X.GetRotation()));
			Pel.Add(ClipBoneInFrame(Anim, I, 0.0f, static_cast<float>(T), Pelvis));
		}
		int32 Found = INDEX_NONE;
		for (int32 A = 0; A < Tm.Num() && Found == INDEX_NONE; ++A)
		{
			bool bOk = true;
			for (int32 B = A + 1; B < Tm.Num() && bOk; ++B)
			{
				bOk = FVector::Dist(Pel[B], Pel[A]) <= GSettleCm && FVector::Dist(Root[B], Root[A]) <= GSettleCm && AbsYawDelta(Yaw[B], Yaw[A]) <= GSettleDeg;
			}
			Found = bOk ? A : INDEX_NONE;
		}
		if (G.Cfg.SettlePosOverride.IsSet())
		{
			C.SettlePos = G.Cfg.SettlePosOverride.GetValue();
			C.bSettleFromClip = false;
		}
		else if (Found != INDEX_NONE)
		{
			C.SettlePos = Tm[Found];
			C.bSettleFromClip = true;
		}
		else
		{
			C.SettlePos = FMath::Max(C.WindowEnd, C.SettleSearchEnd);
			C.bSettleFromClip = false;
		}
		C.SettlePelvisSpeedCmS = (Found != INDEX_NONE && Found + 1 < Pel.Num()) ? FVector::Dist(Pel[Found + 1], Pel[Found]) / Dt : -1.0;

		// RISE of out_to_stand: first clip time its pelvis is GP9RiseCm above its pos-0 height.
		const FMontageInfo& O = G.Out;
		const FVector OutP0 = ClipBoneInFrame(Anim, O, 0.0f, 0.0f, Pelvis);
		C.RisePos = -1.0;
		TArray<double> OutZ;
		OutZ.Add(OutP0.Z);
		for (int32 K = 1; K * Dt <= O.Length + 1e-9; ++K)
		{
			const double Z = ClipBoneInFrame(Anim, O, 0.0f, static_cast<float>(K * Dt), Pelvis).Z;
			OutZ.Add(Z);
			if (Z - OutP0.Z > GP9RiseCm)
			{
				C.RisePos = K * Dt;
				break;
			}
		}
		// SP1b fix-up 1 (S1-P9 definition): the rise STARTS at the pelvis minimum before it - out_to_stand first dips
		// (SP1b run: 68.30 -> 67.31 at ~pos 0.43) and only then rises monotonically. ARGMIN over [0, RisePos], not a
		// backward walk from RisePos: a backward "while still descending" walk stops at the first mocap wiggle; the argmin
		// is the same point on a clean dip and robust on a noisy one.
		C.RiseStartPos = -1.0;
		if (C.RisePos >= 0.0)
		{
			int32 KMin = 0;
			for (int32 K = 1; K < OutZ.Num(); ++K)
			{
				KMin = OutZ[K] < OutZ[KMin] ? K : KMin;
			}
			C.RiseStartPos = KMin * Dt;
			C.RiseStartZ = OutZ[KMin];
			C.RiseOut0Z = OutZ[0];
			C.RiseZ = OutZ.Last();
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("  CLIP NUMBERS: OUT RISE START = %.4f s = pelvis minimum over [0, rise pos %.4f] (pelvis Z in out's pos-0 root frame: @0 %.3f, min %.3f, @rise %.3f) - S1-P9's pelvis window now ends here"),
				C.RiseStartPos, C.RisePos, C.RiseOut0Z, C.RiseStartZ, C.RiseZ);
		}

		// What the crossfades blend across: the root-locked pelvis of the outgoing pose vs the incoming one (component space).
		FTransform IntoAtSettle, IdleAt0, OutAt0;
		UMotionWarpingUtilities::ExtractBoneTransformFromAnimationAtTime(Anim, I.Montage.Get(), static_cast<float>(C.SettlePos), true, Pelvis, false, IntoAtSettle);
		UMotionWarpingUtilities::ExtractBoneTransformFromAnimationAtTime(Anim, G.Idle.Montage.Get(), 0.0f, true, Pelvis, false, IdleAt0);
		UMotionWarpingUtilities::ExtractBoneTransformFromAnimationAtTime(Anim, O.Montage.Get(), 0.0f, true, Pelvis, false, OutAt0);
		C.bPoseDone = true;
		C.PoseHow = FString::Printf(
			TEXT("INTO SETTLE POS = %.4f s (%s; searched [%.4f, %.4f] = warp end .. length %.4f - auto blend-out lead %.3f - idle blend-in %.3f - 1 step; pelvis speed there %.3f cm/s); OUT RISE POS = %.4f s (pelvis +%.1f cm over out@0; %s); pelvis component-space into@settle %s vs idle@0 %s (dz %.3f, 3D %.3f cm), idle@0 vs out@0 %s (dz %.3f, 3D %.3f cm)"),
			C.SettlePos,
			G.Cfg.SettlePosOverride.IsSet() ? TEXT("settlepos= override") : (C.bSettleFromClip ? TEXT("remaining pelvis + root travel <= 0.5 cm, yaw <= 0.5 deg") : TEXT("NEVER SETTLED inside the search window - capped at its end")),
			C.WindowEnd, C.SettleSearchEnd, I.Length, I.AutoBlendOutLead, G.Idle.BlendIn, C.SettlePelvisSpeedCmS,
			C.RisePos, GP9RiseCm, C.RisePos < 0.0 ? TEXT("NEVER ROSE - P9's window runs to RECLAIM") : TEXT("from the clip"),
			*V3(IntoAtSettle.GetTranslation()), *V3(IdleAt0.GetTranslation()), IdleAt0.GetTranslation().Z - IntoAtSettle.GetTranslation().Z,
			FVector::Dist(IdleAt0.GetTranslation(), IntoAtSettle.GetTranslation()),
			*V3(OutAt0.GetTranslation()), OutAt0.GetTranslation().Z - IdleAt0.GetTranslation().Z, FVector::Dist(OutAt0.GetTranslation(), IdleAt0.GetTranslation()));
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("  CLIP NUMBERS: %s"), *C.PoseHow);
		if (!G.Cfg.SettlePosOverride.IsSet() && !C.bSettleFromClip)
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  into never settles to %.1f cm before its auto blend-out: idle starts at the last safe pos %.4f instead."), GSettleCm, C.SettlePos);
		}
	}

	// -----------------------------------------------------------------------------------------------------------------
	// S1-V: obstacle + warp targets
	// -----------------------------------------------------------------------------------------------------------------

	/**
	 * The box and every warp target the vault montage's windows name, from the box alone (no AnimInstance needed).
	 *
	 * CONVENTION - mirrors GASP, read from two name tables (binary .uasset, the graph itself is not readable):
	 *  - LevelBlock_Traversable.GetLedgeTransforms: a ledge is a spline along a top edge. Its LOCATION is the closest point
	 *    on it to the actor, clamped >= MinLedgeWidth/2 from the corners ("FindLocationClosestToWorldLocation",
	 *    "Min Ledge Width"); its NORMAL is the spline's up vector there ("FindUpVectorClosestToWorldLocation"), pointing OUT
	 *    of the block ("an offset is added away from the ledge using its normal"): FrontLedgeNormal faces the ACTOR,
	 *    BackLedgeNormal faces away. BackLedge = the closest point on the opposite ledge to the front ledge's location.
	 *  - AC_TraversalLogic.SetWarpTargets: rotation = MakeRotFromX(NegateVector(FrontLedgeNormal)) - X points INTO the
	 *    obstacle, along the travel. FrontLedge at FrontLedgeLocation. BackLedge at BackLedgeLocation, only if the montage
	 *    has a BackLedge window (GetMotionWarpingWindowsForWarpTargetFromAnimation; else RemoveWarpTarget). BackFloor at
	 *    BackLedgeLocation + BackLedgeNormal * |Distance_From_Ledge(BackLedge window end) - Distance_From_Ledge(BackFloor
	 *    window end)| with Z = the floor trace's Z (Subtract_DoubleDouble, Abs, Conv_DoubleToVector, Multiply_VectorVector,
	 *    Add_VectorVector, MakeVector, AnimatedDistanceFromFrontLedgeToBackLedge / ...ToBackFloor).
	 *  INFERENCE (flagged): whether BackLedge / BackFloor reuse the FrontLedge rotation or MakeRotFromX(BackLedgeNormal) is not
	 *  recoverable from a name table - for a box crossed square-on both are the same yaw, so it cannot change this spike.
	 * Here: the leg crosses the box perpendicular to its depth on the leg's own line (no corner clamp applies while
	 * width/2 >= any GASP MinLedgeWidth/2), so FrontLedge = the near top edge on that line, BackLedge = the far top edge,
	 * BackFloor on the floor (z0) beyond; every rotation = (pitch 0, yaw = leg yaw, roll 0).
	 */
	static bool ComputeVaultGeometry(const FConfig& Cfg, FString& OutError)
	{
		G.LegDir = (Cfg.GoalFeet - Cfg.StartFeet).GetSafeNormal2D();
		G.LegRight = FVector(-G.LegDir.Y, G.LegDir.X, 0.0);
		G.LegYaw = G.LegDir.Rotation().Yaw;
		G.GroundZ = Cfg.StartFeet.Z;
		G.TopZ = G.GroundZ + Cfg.BoxHeightCm;
		G.BoxCentre = FVector(Cfg.StartFeet.X, Cfg.StartFeet.Y, G.GroundZ) + G.LegDir * Cfg.BoxAtCm;
		const FVector FrontNormal = -G.LegDir;  // faces the actor
		const FVector BackNormal = G.LegDir;    // faces away
		const FVector FrontLedge = G.BoxCentre - G.LegDir * (0.5 * Cfg.BoxDepthCm) + FVector(0.0, 0.0, Cfg.BoxHeightCm);
		const FVector BackLedge = G.BoxCentre + G.LegDir * (0.5 * Cfg.BoxDepthCm) + FVector(0.0, 0.0, Cfg.BoxHeightCm);
		const FQuat Rot = FRotationMatrix::MakeFromX(-FrontNormal).ToQuat(); // MakeRotFromX(NegateVector(FrontLedgeNormal))

		const FMontageInfo& M = G.Into;
		const UAnimMontage* Montage = M.Montage.Get();
		const FWarpWindowInfo* BLWin = M.Windows.FindByPredicate([](const FWarpWindowInfo& W) { return W.Target == GBackLedge; });
		const FWarpWindowInfo* BFWin = M.Windows.FindByPredicate([](const FWarpWindowInfo& W) { return W.Target == GBackFloor; });

		// BackFloor (only computed when the montage has a BackFloor window).
		FVector BackFloor = FVector(BackLedge.X, BackLedge.Y, G.GroundZ);
		G.BackFloorHow = TEXT("no BackFloor window");
		if (BFWin)
		{
			float DBL = 0.0f, DBF = 0.0f;
			const bool bBL = BLWin && CurveValueAt(Montage, GDistanceFromLedgeCurve, BLWin->End, DBL);
			const bool bBF = CurveValueAt(Montage, GDistanceFromLedgeCurve, BFWin->End, DBF);
			if (bBF && (bBL || !BLWin))
			{
				const double Beyond = FMath::Abs(static_cast<double>(DBL) - static_cast<double>(DBF));
				BackFloor = FVector(BackLedge.X, BackLedge.Y, 0.0) + BackNormal * Beyond;
				BackFloor.Z = G.GroundZ;
				G.BackFloorHow = FString::Printf(TEXT("GASP: BackLedge + BackLedgeNormal * |%s(BackLedge end %.4f) %.3f - %s(BackFloor end %.4f) %.3f| = %.2f cm beyond the far edge, Z = floor %.2f%s"),
					*GDistanceFromLedgeCurve.ToString(), BLWin ? BLWin->End : -1.0f, DBL, *GDistanceFromLedgeCurve.ToString(), BFWin->End, DBF, Beyond, G.GroundZ,
					BLWin ? TEXT("") : TEXT("  [NO BackLedge window: GASP would use a STALE AnimatedDistanceFromFrontLedgeToBackLedge - 0 used here]"));
			}
			else
			{
				// FALLBACK (not GASP): the clip's own root travel from the back-ledge window end (or the front-ledge one) to the
				// BackFloor window end, along the clip's walk-in direction.
				const float From = BLWin ? BLWin->End : (M.WindowEnd >= 0.0f ? M.WindowEnd : 0.0f);
				const double Beyond = FMath::Max(0.0, OfflineRm(M, From, BFWin->End).GetTranslation() | G.Clip.ApproachDirLocal);
				BackFloor = FVector(BackLedge.X, BackLedge.Y, 0.0) + BackNormal * Beyond;
				BackFloor.Z = G.GroundZ;
				G.BackFloorHow = FString::Printf(TEXT("FALLBACK (curve %s missing on the montage's segment): clip root travel [%.4f, %.4f] along the walk-in = %.2f cm beyond the far edge, Z = floor %.2f"),
					*GDistanceFromLedgeCurve.ToString(), From, BFWin->End, Beyond, G.GroundZ);
				UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  VAULT: %s"), *G.BackFloorHow);
			}
		}

		G.VTargets.Reset();
		for (int32 I = 0; I < M.Windows.Num(); ++I)
		{
			const FWarpWindowInfo& W = M.Windows[I];
			FSpike::FVaultTarget T;
			T.Name = W.Target;
			T.Window = I;
			if (W.Target == GFrontLedge)     { T.Target = FTransform(Rot, FrontLedge); }
			else if (W.Target == GBackLedge) { T.Target = FTransform(Rot, BackLedge); }
			else if (W.Target == GBackFloor) { T.Target = FTransform(Rot, BackFloor); }
			else
			{
				UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  VAULT: window '%s' [%.4f, %.4f] names a target this spike does not build - no target set, the modifier disables itself."),
					*W.Target.ToString(), W.Start, W.End);
				continue;
			}
			if (W.bSubtractRemaining)
			{
				UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  VAULT: window '%s' has bSubtractRemainingRootMotion: its target is reached at the ANIMATION end, not the window end - S1V-P1 measures the window end."), *W.Target.ToString());
			}
			if (W.RotationType != 0)
			{
				UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  VAULT: window '%s' RotationType %d (not Default): S1V-P1's rotation term assumes Default (match the target's rotation)."), *W.Target.ToString(), W.RotationType);
			}
			G.VTargets.Add(T);
		}
		if (!G.VTargets.ContainsByPredicate([](const FSpike::FVaultTarget& T) { return T.Name == GFrontLedge; }))
		{
			OutError = FString::Printf(TEXT("%s has no FrontLedge MotionWarping window (%d window(s)) - nothing to hand off against."), *M.Name, M.Windows.Num());
			return false;
		}
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("  VAULT BOX: centre (floor) %s, %.1f cm along the leg (yaw %.3f) from x0; height %.1f (top Z %.2f), depth %.1f along the leg, width %.1f across; FrontLedge %s, BackLedge %s, BackFloor %s (%s); every target rotation = MakeRotFromX(-FrontLedgeNormal) = yaw %.3f"),
			*V3(G.BoxCentre), Cfg.BoxAtCm, G.LegYaw, Cfg.BoxHeightCm, G.TopZ, Cfg.BoxDepthCm, Cfg.BoxWidthCm, *V3(FrontLedge), *V3(BackLedge), *V3(BackFloor), *G.BackFloorHow,
			Rot.Rotator().Yaw);
		return true;
	}

	// Defined in the S1-V-instr block below.
	static const UAnimSequenceBase* VaultSequence(const UAnimMontage* M);
	static bool EvalOnSkeleton(const UAnimSequenceBase* Anim, USkeleton* Skeleton, float T, bool bExtractRootMotion, const TArray<FName>& Bones,
		FTransform& OutRoot, TArray<FTransform>& OutCs, TArray<bool>& OutFound);

	/**
	 * Run A's spawn: the ROOT target of each window = the modifier's own CachedOffsetFromWarpPoint * the warp target
	 * (URootMotionModifier_Warp::Update, RootMotionModifier.cpp:426-453), recomputed with the same utility on the spike's
	 * adapter. With WarpPointAnimProvider=Bone the warp puts the warp-point BONE (GASP: 'attach') on the target, so the root
	 * ends offset from the ledge - the approach hand-off and S1V-P1 both measure against these root targets.
	 *
	 * S1-V-attach. The engine reads the bone through AnimInstance->GetRequiredBones() and returns IDENTITY when it is absent
	 * (MotionWarpingComponent.cpp:209-213 / :232) - SKM_Manny has no 'attach', so the ROOT is warped onto the ledge.
	 * attachsrc=anim compensates by PATH (a): the SAME offset the engine would compute (:213-227: {root, bone}, root motion
	 * NOT extracted, both pre-multiplied by the mesh's relative-rotation inverse, root.GetRelativeTransform(bone)) is
	 * evaluated on the ANIMATION's own skeleton, and offset * ledge is sent as the warp target itself. The engine then
	 * caches CachedOffsetFromWarpPoint = Identity (RootMotionModifier.cpp:436-438) and builds TargetTransform = Identity *
	 * the game target (:453); the mesh-scale step (:442-449) scales Identity's zero translation - a no-op. So the offset is
	 * applied exactly once. Not path (b): the offset is computed by a static utility off the AnimInstance's required bones,
	 * not through any adapter virtual - the adapter only supplies the mesh and its rotation offset, so (b) has no seam.
	 * Double-compensation guard: compensate ONLY when the engine's own lookup (the same required-bones call) misses the bone,
	 * AND the engine utility really returned Identity. On a mesh that HAS the bone (UEFN) the engine path runs unchanged.
	 */
	static bool ComputeVaultRootTargets(const UTheatreMontageSpikeWarpAdapter* Adapter, const USkeletalMeshComponent* Skel, FString& OutError)
	{
		const FMontageInfo& M = G.Into;
		if (!Adapter)
		{
			OutError = TEXT("no warp adapter (no UMotionWarpingComponent on the proxy) - the vault's root targets cannot be computed");
			return false;
		}
		const FVector Scale = Skel->GetComponentTransform().GetScale3D();
		if (!Scale.Equals(FVector::OneVector, 1e-4))
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  VAULT: mesh world scale %s != 1 - the modifier may scale its warp-point offset (a.MotionWarping mesh-scale cvar); the root targets here do NOT."), *V3(Scale));
		}
		const UAnimInstance* AnimInst = Skel->GetAnimInstance();
		const UAnimSequenceBase* Seq = VaultSequence(M.Montage.Get());
		USkeleton* AnimSkeleton = Seq ? Seq->GetSkeleton() : nullptr;
		const FTransform Rinv(Adapter->GetBaseVisualRotationOffset().Inverse()); // MotionWarpingComponent.cpp:223
		for (FSpike::FVaultTarget& T : G.VTargets)
		{
			const FWarpWindowInfo& W = M.Windows[T.Window];
			// The utility extracts a FCompactPose on FMemStack (MotionWarpingComponent.cpp:41), which asserts without a
			// mark outside anim evaluation (MemStack.h:138). On the old SKM_Manny rig it never got that far ('attach'
			// missing -> Identity at :232); with dual-mesh proxy the bone exists, so the extraction runs. Mark per call.
			FMemMark Mark(FMemStack::Get());
			switch (W.Provider)
			{
			case 2: T.EngineOffset = UMotionWarpingUtilities::CalculateRootTransformRelativeToWarpPointAtTime(*Adapter, M.Montage.Get(), W.End, W.Bone); break;
			case 1: T.EngineOffset = UMotionWarpingUtilities::CalculateRootTransformRelativeToWarpPointAtTime(*Adapter, M.Montage.Get(), W.End, W.StaticPoint); break;
			default: T.EngineOffset = FTransform::Identity; break;
			}
			T.Offset = T.EngineOffset;
			T.SentTarget = T.Target;
			T.Path = W.Provider == 2 ? TEXT("ENGINE") : (W.Provider == 1 ? TEXT("ENGINE (static warp point)") : TEXT("NONE (no warp point)"));
			bool bEngineHasBone = false;
			if (W.Provider == 2)
			{
				// The engine's exact condition (MotionWarpingComponent.cpp:209-211), not the mesh ref skeleton: a LOD can strip a bone.
				bEngineHasBone = AnimInst && AnimInst->GetRequiredBones().GetPoseBoneIndexForBoneName(W.Bone) != INDEX_NONE;
				if (G.bProxyDual && !bEngineHasBone)
				{
					// S1-DM: the whole point of the UEFN sim mesh is that the engine finds the warp-point bone itself.
					OutError = FString::Printf(TEXT("dual-mesh proxy: window '%s' warps bone '%s', which is ABSENT from the sim mesh %s's AnimInstance required bones (the engine's own lookup, MotionWarpingComponent.cpp:210-211) - the engine would warp the ROOT onto the target. Refusing (no Theatre compensation on a dual-mesh proxy)."),
						*T.Name.ToString(), *W.Bone.ToString(), *GetPathNameSafe(Skel->GetSkeletalMeshAsset()));
					return false;
				}
				if (Skel->GetBoneIndex(W.Bone) == INDEX_NONE)
				{
					UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  VAULT: warp-point bone '%s' is NOT on %s - the engine returns an IDENTITY offset (the root itself goes to the target)."),
						*W.Bone.ToString(), *GetNameSafe(Skel->GetSkeletalMeshAsset()));
				}
				else if (!G.bWarpBoneValid)
				{
					G.bWarpBoneValid = true;
					G.WarpBone = W.Bone;
				}

				// The warp point as the CLIP authors it: the engine's recipe on the animation's own skeleton. Always read (S1V-P1
				// measures this point in both attachsrc modes); fed to the warp only when attachsrc=anim and the engine misses it.
				FTransform RootCs;
				TArray<FTransform> Cs;
				TArray<bool> Found;
				// W.End is MONTAGE time: evaluate the montage (as the engine call above and VAULT ATTACH do), on the sequence's skeleton.
				EvalOnSkeleton(M.Montage.Get(), AnimSkeleton, W.End, /*bExtractRootMotion=*/false, TArray<FName>{ W.Bone }, RootCs, Cs, Found);
				if (Found.Num() == 1 && Found[0])
				{
					T.bAnimOffset = true;
					T.AnimOffset = (Rinv * RootCs).GetRelativeTransform(Rinv * Cs[0]); // = MotionWarpingComponent.cpp:223-227
					T.AnimPointRelRootCs = Cs[0].GetRelativeTransform(RootCs);
				}

				if (!G.Cfg.bAttachFromAnim)
				{
					T.Path = bEngineHasBone ? TEXT("ENGINE (attachsrc=none)") : TEXT("ENGINE IDENTITY (attachsrc=none; bone missing - the ROOT goes to the target)");
				}
				else if (bEngineHasBone)
				{
					T.Path = TEXT("ENGINE (bone IS in the AnimInstance's required bones - the engine applies its own offset; NO Theatre compensation)");
				}
				else if (!T.bAnimOffset)
				{
					OutError = FString::Printf(TEXT("attachsrc=anim: window '%s' warps bone '%s', which is neither in the playback mesh's required bones nor on the animation skeleton %s - nothing to compensate from (attachsrc=none runs uncompensated)"),
						*T.Name.ToString(), *W.Bone.ToString(), *GetPathNameSafe(AnimSkeleton));
					return false;
				}
				else if (!T.EngineOffset.Equals(FTransform::Identity, 1e-4))
				{
					// Unreachable while the lookup above mirrors the engine's - refuse rather than compensate twice.
					OutError = FString::Printf(TEXT("attachsrc=anim: window '%s' bone '%s' is missing from the required bones yet the engine utility returned a NON-identity offset T=%s - refusing to compensate on top of it"),
						*T.Name.ToString(), *W.Bone.ToString(), *V3(T.EngineOffset.GetTranslation()));
					return false;
				}
				else
				{
					T.Offset = T.AnimOffset;
					T.SentTarget = T.AnimOffset * T.Target; // the engine adds Identity on top (RootMotionModifier.cpp:453)
					T.Path = G.Cfg.bWarp ? TEXT("THEATRE (bone missing from the playback mesh: compensated ROOT target sent as the warp target)")
						: TEXT("THEATRE (bone missing from the playback mesh; unwarped run: hand-off anchor only, no target sent)");
				}
			}
			T.RootTarget = T.Offset * T.Target;
			T.bRootReady = true;
			if (G.bProxyDual && W.Provider == 2)
			{
				// S1-DM assertion: bone found by the engine's lookup, engine offset used as-is, ledge target sent as-is.
				const bool bNoComp = !G.Cfg.bAttachFromAnim && T.Offset.Equals(T.EngineOffset, 0.0) && T.SentTarget.Equals(T.Target, 0.0);
				const bool bIdentity = T.EngineOffset.Equals(FTransform::Identity, 1e-4);
				UE_LOG(LogTheatreMontageSpike, Log,
					TEXT("  VAULT ATTACH dual '%s' window end %.4f: warp-point bone '%s' PRESENT in the sim mesh %s's required bones (pose index %d, mesh ref index %d) -> ENGINE offset T=%s yaw %.3f%s | Theatre compensation: %s (sent target %s yaw %.3f, ledge target %s yaw %.3f)"),
					*T.Name.ToString(), W.End, *W.Bone.ToString(), *GetNameSafe(Skel->GetSkeletalMeshAsset()),
					AnimInst ? AnimInst->GetRequiredBones().GetPoseBoneIndexForBoneName(W.Bone) : INDEX_NONE, Skel->GetBoneIndex(W.Bone),
					*V3(T.EngineOffset.GetTranslation()), YawOf(T.EngineOffset.GetRotation()),
					bIdentity ? TEXT("  <-- IDENTITY although the bone is present: the bone coincides with the root at the window end?") : TEXT(""),
					bNoComp ? TEXT("NONE") : TEXT("APPLIED - BUG"), *V3(T.SentTarget.GetLocation()), YawOf(T.SentTarget.GetRotation()),
					*V3(T.Target.GetLocation()), YawOf(T.Target.GetRotation()));
				if (!bNoComp)
				{
					OutError = FString::Printf(TEXT("dual-mesh proxy: window '%s' - a Theatre compensation was applied on top of the engine's own offset (path %s). Refusing."), *T.Name.ToString(), *T.Path);
					return false;
				}
			}
			UE_LOG(LogTheatreMontageSpike, Log,
				TEXT("  VAULT TARGET '%s' window [%.4f, %.4f] %s: target %s yaw %.3f | warp point %s '%s' -> root offset T=%s yaw %.3f | ROOT TARGET %s yaw %.3f | translation %s%s, rotation %s"),
				*T.Name.ToString(), W.Start, W.End, *W.ModClass, *V3(T.Target.GetLocation()), YawOf(T.Target.GetRotation()),
				W.Provider == 2 ? TEXT("bone") : (W.Provider == 1 ? TEXT("static") : TEXT("none")), *W.Bone.ToString(),
				*V3(T.Offset.GetTranslation()), YawOf(T.Offset.GetRotation()), *V3(T.RootTarget.GetLocation()), YawOf(T.RootTarget.GetRotation()),
				W.bWarpTranslation ? TEXT("warped") : TEXT("NOT warped"), W.bWarpTranslation ? (W.bIgnoreZ ? TEXT(" (XY only)") : TEXT(" (XYZ)")) : TEXT(""),
				W.bWarpRotation ? TEXT("warped") : TEXT("NOT warped"));
			UE_LOG(LogTheatreMontageSpike, Log,
				TEXT("  VAULT ATTACH-COMP '%s' window end %.4f attachsrc=%s path=%s | engine offset T=%s yaw %.3f (bone in required bones %d, on mesh %d) | anim offset %s from %s (skeleton %s): root-rel-point T=%s yaw %.3f, point-rel-root (CS) T=%s | offset USED T=%s yaw %.3f | sent target %s yaw %.3f | compensated ROOT target %s yaw %.3f (%+.2f cm vs the ledge target Z)"),
				*T.Name.ToString(), W.End, G.Cfg.bAttachFromAnim ? TEXT("anim") : TEXT("none"), *T.Path,
				*V3(T.EngineOffset.GetTranslation()), YawOf(T.EngineOffset.GetRotation()), bEngineHasBone ? 1 : 0,
				(W.Provider == 2 && Skel->GetBoneIndex(W.Bone) != INDEX_NONE) ? 1 : 0,
				T.bAnimOffset ? TEXT("READ") : TEXT("n/a"), *GetPathNameSafe(Seq), *GetPathNameSafe(AnimSkeleton),
				*V3(T.AnimOffset.GetTranslation()), YawOf(T.AnimOffset.GetRotation()), *V3(T.AnimPointRelRootCs.GetTranslation()),
				*V3(T.Offset.GetTranslation()), YawOf(T.Offset.GetRotation()), *V3(T.SentTarget.GetLocation()), YawOf(T.SentTarget.GetRotation()),
				*V3(T.RootTarget.GetLocation()), YawOf(T.RootTarget.GetRotation()), T.RootTarget.GetLocation().Z - T.Target.GetLocation().Z);
		}
		// One MW target per NAME: StartVault sends the first window's. A compensated target depends on the window END, so a
		// second window of the same name with a different end would need a different target - flag it.
		for (int32 I = 0; I < G.VTargets.Num(); ++I)
		{
			for (int32 J = I + 1; J < G.VTargets.Num(); ++J)
			{
				if (G.VTargets[I].Name == G.VTargets[J].Name && !G.VTargets[I].SentTarget.Equals(G.VTargets[J].SentTarget, 1e-3))
				{
					UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  VAULT ATTACH-COMP: two windows name '%s' with different sent targets - only the first is sent (one MW target per name)."),
						*G.VTargets[I].Name.ToString());
				}
			}
		}
		const FSpike::FVaultTarget* FL = G.VTargets.FindByPredicate([](const FSpike::FVaultTarget& T) { return T.Name == GFrontLedge; });
		G.ApproachAnchor = FL->RootTarget.GetLocation();
		return true;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// S1-V-instr: LOGGING ONLY. Nothing below writes spike state that the consumer, the phase logic or the warp reads;
	// every evaluation is offline (asset + a throwaway bone container) or a read of the live mesh / montage instance.
	// -----------------------------------------------------------------------------------------------------------------

	static const FName GAttachBone(TEXT("attach"));
	static const TCHAR* GAuthoredBones[] = { TEXT("attach"), TEXT("hand_l"), TEXT("hand_r"), TEXT("ball_l"), TEXT("ball_r"), TEXT("pelvis") };

	static const FSpike::FVaultTarget* FrontLedgeTarget()
	{
		return G.VTargets.FindByPredicate([](const FSpike::FVaultTarget& T) { return T.Name == GFrontLedge; });
	}

	/** The vault montage's first-slot sequence (where its bone tracks, curves and skeleton live). */
	static const UAnimSequenceBase* VaultSequence(const UAnimMontage* M)
	{
		return (M && M->SlotAnimTracks.Num() > 0 && M->SlotAnimTracks[0].AnimTrack.AnimSegments.Num() > 0)
			? M->SlotAnimTracks[0].AnimTrack.AnimSegments[0].GetAnimReference() : nullptr;
	}

	/** real (index, parent) / VIRTUAL (source -> target) / ABSENT, on one reference skeleton (+ that skeleton's VB list). */
	static FString BoneStatus(const FReferenceSkeleton* Ref, const USkeleton* Skeleton, FName Bone)
	{
		if (Skeleton)
		{
			for (const FVirtualBone& VB : Skeleton->GetVirtualBones())
			{
				if (VB.VirtualBoneName == Bone)
				{
					return FString::Printf(TEXT("VIRTUAL (%s -> %s)"), *VB.SourceBoneName.ToString(), *VB.TargetBoneName.ToString());
				}
			}
		}
		if (!Ref)
		{
			return TEXT("n/a (no reference skeleton)");
		}
		const int32 I = Ref->FindBoneIndex(Bone);
		if (I == INDEX_NONE)
		{
			return TEXT("ABSENT");
		}
		const int32 P = Ref->GetParentIndex(I);
		return FString::Printf(TEXT("REAL bone (index %d, parent '%s')"), I, P == INDEX_NONE ? TEXT("-") : *Ref->GetBoneName(P).ToString());
	}

	/**
	 * Component-space transforms of Bones at montage time T, evaluated on Skeleton's OWN reference skeleton - no mesh, no
	 * AnimInstance. Same container recipe as UMotionWarpingUtilities::CalculateRootTransformRelativeToWarpPointAtTime
	 * (MotionWarpingComponent.cpp:214-220: {root, bone} + EnsureParentsExistAndSort, curves DisallowAll, then
	 * ExtractComponentSpacePose), but on the animation's skeleton instead of AnimInstance->GetRequiredBones() - which is
	 * how 'attach' can be read when the playback mesh lacks it. OutRoot = compact bone 0 (the skeleton's root).
	 */
	static bool EvalOnSkeleton(const UAnimSequenceBase* Anim, USkeleton* Skeleton, float T, bool bExtractRootMotion, const TArray<FName>& Bones,
		FTransform& OutRoot, TArray<FTransform>& OutCs, TArray<bool>& OutFound)
	{
		OutRoot = FTransform::Identity;
		OutCs.Init(FTransform::Identity, Bones.Num());
		OutFound.Init(false, Bones.Num());
		if (!Anim || !Skeleton)
		{
			return false;
		}
		const FReferenceSkeleton& Ref = Skeleton->GetReferenceSkeleton();
		TArray<FBoneIndexType> Req = { 0 };
		for (const FName B : Bones)
		{
			const int32 I = Ref.FindBoneIndex(B);
			if (I != INDEX_NONE)
			{
				Req.AddUnique(static_cast<FBoneIndexType>(I));
			}
		}
		Ref.EnsureParentsExistAndSort(Req);
		FMemMark Mark(FMemStack::Get());
		FBoneContainer Container(Req, UE::Anim::FCurveFilterSettings(UE::Anim::ECurveFilterMode::DisallowAll), *Skeleton);
		FCSPose<FCompactPose> Pose;
		UMotionWarpingUtilities::ExtractComponentSpacePose(Anim, Container, T, bExtractRootMotion, Pose);
		OutRoot = Pose.GetComponentSpaceTransform(FCompactPoseBoneIndex(0));
		for (int32 K = 0; K < Bones.Num(); ++K)
		{
			const int32 MeshIdx = Container.GetPoseBoneIndexForBoneName(Bones[K]);
			if (MeshIdx == INDEX_NONE)
			{
				continue;
			}
			const FCompactPoseBoneIndex C = Container.MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshIdx));
			if (C != INDEX_NONE)
			{
				OutCs[K] = Pose.GetComponentSpaceTransform(C);
				OutFound[K] = true;
			}
		}
		return true;
	}

	/**
	 * S1-V-abp. Reads only. GPvcBones of the SIM mesh in its root bone's frame vs the montage's own pose at Pos (root NOT
	 * extracted, the montage's skeleton) in that pose's root bone frame. The root-bone frame on both sides cancels what root
	 * motion extraction does to the live root (it only rewrites the root bone; children keep their local transforms), so a
	 * difference here is something the ABP did to the montage pose (or, single-mesh proxy, the mesh's proportions).
	 */
	static void MeasurePoseVsClip(const USkeletalMeshComponent* Sim, const UAnimMontage* Montage, float Pos, FStepRec& Rec)
	{
		USkeleton* ClipSkeleton = Montage ? Montage->GetSkeleton() : nullptr;
		if (!Sim || !ClipSkeleton || Pos < 0.0f || Sim->GetNumBones() == 0)
		{
			return;
		}
		TArray<FName> Bones;
		for (const TCHAR* B : GPvcBones)
		{
			Bones.Add(FName(B));
		}
		FTransform ClipRoot;
		TArray<FTransform> ClipCs;
		TArray<bool> Found;
		if (!EvalOnSkeleton(Montage, ClipSkeleton, Pos, /*bExtractRootMotion=*/false, Bones, ClipRoot, ClipCs, Found))
		{
			return;
		}
		const FTransform LiveRoot = Sim->GetSocketTransform(Sim->GetBoneName(0), RTS_Component);
		Rec.bPvc = true;
		Rec.PvcLiveRootCsZ = LiveRoot.GetLocation().Z;
		for (int32 K = 0; K < GNumPvcBones; ++K)
		{
			Rec.bPvcBone[K] = Found[K] && Sim->GetBoneIndex(Bones[K]) != INDEX_NONE;
			if (Rec.bPvcBone[K])
			{
				Rec.PvcLive[K] = LiveRoot.InverseTransformPosition(Sim->GetSocketTransform(Bones[K], RTS_Component).GetLocation());
				Rec.PvcClip[K] = ClipRoot.InverseTransformPosition(ClipCs[K].GetLocation());
			}
		}
	}

	/** S1-V-abp: the ABP's Blueprint-added bool / enum / byte members whose names hold a GAbpGateKeys word (reads only). */
	static FString AbpGateText(const UAnimInstance* Anim)
	{
		FString Out;
		if (!Anim)
		{
			return Out;
		}
		for (TFieldIterator<FProperty> It(Anim->GetClass()); It; ++It)
		{
			const FProperty* P = *It;
			const UClass* Owner = P->GetOwnerClass();
			if ((Owner && Owner->HasAnyClassFlags(CLASS_Native))
				|| !(P->IsA<FBoolProperty>() || P->IsA<FEnumProperty>() || P->IsA<FByteProperty>()))
			{
				continue;
			}
			FString Name = P->GetName();
			bool bMatch = false;
			for (const TCHAR* Key : GAbpGateKeys)
			{
				bMatch |= Name.Contains(Key, ESearchCase::CaseSensitive);
			}
			if (!bMatch)
			{
				continue;
			}
			// Exposed-pin members are __CustomProperty_<pin>_<32-hex node GUID>: drop the GUID for the log.
			int32 Us = INDEX_NONE;
			if (Name.FindLastChar(TEXT('_'), Us) && Name.Len() - Us - 1 == 32)
			{
				Name.LeftInline(Us);
			}
			Out += FString::Printf(TEXT(" %s=%s"), *Name, *ReadPropertyForLog(P, Anim));
		}
		return Out;
	}

	/** Every state machine baked into the anim class, with its current state (reads only; post-tick, the worker has joined). */
	static FString StateMachineText(const UAnimInstance* Anim)
	{
		const IAnimClassInterface* Aci = Anim ? IAnimClassInterface::GetFromClass(Anim->GetClass()) : nullptr;
		if (!Aci)
		{
			return TEXT(" <no anim class>");
		}
		FString Out;
		const TArray<FBakedAnimationStateMachine>& Machines = Aci->GetBakedStateMachines();
		for (int32 I = 0; I < Machines.Num(); ++I)
		{
			// NOT Anim->GetCurrentStateName(I): its MachineIndex indexes the class's anim-node PROPERTIES, not the baked
			// machine array, so a baked index lands on an unrelated node and reads a garbage FName (crash, 2026-10-09).
			// Resolve the live node by the machine's name instead.
			const FAnimNode_StateMachine* Node = Anim->GetStateMachineInstanceFromName(Machines[I].MachineName);
			const FName State = Node ? Node->GetCurrentStateName() : NAME_None;
			Out += FString::Printf(TEXT(" SM[%s]=%s"), *Machines[I].MachineName.ToString(), Node ? *State.ToString() : TEXT("<no instance>"));
		}
		return Out.IsEmpty() ? FString(TEXT(" <no state machines>")) : Out;
	}

	/** Appended to the read-only ABP-GATES census: the ABP's own copy of the movement mode (what the P1 seam drives) and every state machine. */
	static FString ModeAuditText(const UAnimInstance* Anim)
	{
		FString Mode = TEXT("<absent>");
		const FStructProperty* SP = Anim ? FindFProperty<FStructProperty>(Anim->GetClass(), TEXT("CharacterProperties")) : nullptr;
		if (SP && SP->Struct)
		{
			const void* StructPtr = SP->ContainerPtrToValuePtr<void>(const_cast<UAnimInstance*>(Anim));
			for (TFieldIterator<FProperty> It(SP->Struct); It; ++It)
			{
				if (It->GetName().StartsWith(TEXT("MovementMode_"), ESearchCase::CaseSensitive))
				{
					Mode = ReadPropertyForLog(*It, StructPtr);
				}
			}
		}
		return FString::Printf(TEXT(" CharacterProperties.MovementMode=%s%s"), *Mode, *StateMachineText(Anim));
	}

	// -----------------------------------------------------------------------------------------------------------------
	// P1 (doc 77): the pawn-state seam, always on. The montage consumer (this harness) writes the proxy's pawn-state override during MONTAGE
	// phases: Traversing, the applied root-motion velocity, a live stage-ground trace under the root, bIsPlayingRootMotion.
	// Cleared at RECLAIM and in DestroyRunActors (every exit path). It reaches the ABP through BP_TheatreCharacter's
	// Get_PropertiesForAnimation (doc 77a, rewired and verified 2026-10-09). The
	// PAWN-STATE ABP lines compare the ABP's own copy (CharacterProperties) with what the previous step wrote - that is the
	// check that the lead's rewire is live (a pin left on its old source shows up as a mismatch, not as silence).
	// Game thread throughout: OnWorldPostActorTick, after the mesh tick and its parallel work have completed.
	// -----------------------------------------------------------------------------------------------------------------

	/** The ABP's copy of the pawn's MovementMode (display name), Velocity and GroundLocation, read by reflection. */
	struct FAbpPawnCopy
	{
		bool bStruct = false;
		FString Mode = TEXT("<absent>");
		bool bVel = false, bGround = false;
		FVector Velocity = FVector::ZeroVector;
		FVector Ground = FVector::ZeroVector;
	};

	static FAbpPawnCopy ReadAbpPawnCopy(const UAnimInstance* Anim)
	{
		FAbpPawnCopy C;
		const FStructProperty* SP = Anim ? FindFProperty<FStructProperty>(Anim->GetClass(), TEXT("CharacterProperties")) : nullptr;
		if (!SP || !SP->Struct)
		{
			return C;
		}
		C.bStruct = true;
		const void* StructPtr = SP->ContainerPtrToValuePtr<void>(const_cast<UAnimInstance*>(Anim));
		for (TFieldIterator<FProperty> It(SP->Struct); It; ++It)
		{
			const FString Name = It->GetName();
			// User-defined struct fields are <Name>_<n>_<GUID>; "LandVelocity_..." does not start with "Velocity_".
			if (Name.StartsWith(TEXT("MovementMode_"), ESearchCase::CaseSensitive))
			{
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
				C.Mode = E ? E->GetDisplayNameTextByValue(V).ToString() : FString::Printf(TEXT("%lld"), V);
			}
			else if (const FStructProperty* VP = CastField<FStructProperty>(*It); VP && VP->Struct == TBaseStructure<FVector>::Get())
			{
				if (Name.StartsWith(TEXT("Velocity_"), ESearchCase::CaseSensitive))
				{
					C.Velocity = *VP->ContainerPtrToValuePtr<FVector>(const_cast<void*>(StructPtr));
					C.bVel = true;
				}
				else if (Name.StartsWith(TEXT("GroundLocation_"), ESearchCase::CaseSensitive))
				{
					C.Ground = *VP->ContainerPtrToValuePtr<FVector>(const_cast<void*>(StructPtr));
					C.bGround = true;
				}
			}
		}
		return C;
	}

	/**
	 * The live ground under the root, through the shared stage-ground predicate. Window = the driver's own default probe
	 * window (UTheatreNavDriverComponent::ResolveGround: up max(AgentStepHeight, 10), down max(AgentHeight, 50); its CVar
	 * overrides are not read - the seam adds no CVar dependency). Complex trace, ignoring the proxy and the stage character
	 * components, as the driver does. NOTE (spike vs production): the spike's vault box is a transient actor, NOT stage
	 * geometry, so this trace passes through it to the floor; in production the obstacle is a stage prim and is ground.
	 * The CLIMB box is attached to the stage actor (AttachClimbBoxToStage), so this trace - and the driver's - stands on it.
	 * P4 also probes at a PREDICTED feet position (the descent's contact clamp), hence the explicit Feet.
	 */
	static bool TraceGroundUnder(ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver, const FVector& Feet, FHitResult& OutHit)
	{
		UWorld* World = Actor->GetWorld();
		if (!World)
		{
			return false;
		}
		const double UpCm = FMath::Max(Driver->NavAgentProps.AgentStepHeight, 10.0f);
		const double DownCm = FMath::Max(Driver->NavAgentProps.AgentHeight, 50.0f);
		FCollisionObjectQueryParams ObjectParams;
		ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
		ObjectParams.AddObjectTypesToQuery(ECC_WorldDynamic);
		FCollisionQueryParams QueryParams;
		QueryParams.bTraceComplex = true; // as the driver's probe (USD environment meshes may lack simple collision)
		QueryParams.AddIgnoredActor(Actor);
		for (const TWeakObjectPtr<UPrimitiveComponent>& W : G.GroundIgnored)
		{
			if (UPrimitiveComponent* C = W.Get())
			{
				QueryParams.AddIgnoredComponent(C);
			}
		}
		return TheatreGround::TraceStageGround(World, OutHit, Feet + FVector(0.0, 0.0, UpCm), Feet - FVector(0.0, 0.0, DownCm), ObjectParams, QueryParams);
	}

	/** The seam's trace: TraceGroundUnder at the driver's feet (= the root). */
	static bool TraceSeamGround(ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver, FHitResult& OutHit)
	{
		return TraceGroundUnder(Actor, Driver, Driver->GetFeetLocation(), OutHit);
	}

	static FString OverrideText(const FTheatrePawnAnimOverride& O)
	{
		return FString::Printf(TEXT("mode=%s velocity=%s (%.2f cm/s) ground=%s bIsPlayingRootMotion=%d"),
			O.Mode == ETheatrePawnModeOverride::Traversing ? TEXT("Traversing") : TEXT("None"), *V3(O.Velocity), O.Velocity.Size(), *V3(O.GroundLocation), O.bIsPlayingRootMotion ? 1 : 0);
	}

	/**
	 * Every MONTAGE step, after the phase logic: compare the ABP's copy with what the PREVIOUS step wrote
	 * (the fetch inside this step's world tick read it), then write this step's values. bAppliedThisStep = this step's
	 * APPLY ran under a MONTAGE phase (its world delta is the montage's); false on the take-over step, whose motion was the
	 * driver's, so the driver's planar velocity is the velocity the pawn actually had.
	 */
	static void SetPawnSeam(ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver, UAnimInstance* Anim, const FStepRec& Rec,
		bool bAppliedThisStep, int32 Step, const TCHAR* RL)
	{
		auto& S = G.PawnSeam;
		if (S.Run != G.RunIndex)
		{
			S = FSpike::FPawnSeam();
			S.Run = G.RunIndex;
		}

		// 1. Did the ABP fetch what the previous step wrote? (Only meaningful once something was written.)
		if (S.bHaveLast)
		{
			const FAbpPawnCopy C = ReadAbpPawnCopy(Anim);
			const bool bModeOk = C.Mode == TEXT("Traversing");
			const bool bVelOk = C.bVel && C.Velocity.Equals(S.Last.Velocity, 1e-6);
			const bool bGroundOk = C.bGround && C.Ground.Equals(S.Last.GroundLocation, 1e-6);
			++S.Checked;
			S.ModeMismatch += bModeOk ? 0 : 1;
			S.VelMismatch += bVelOk ? 0 : 1;
			S.GroundMismatch += bGroundOk ? 0 : 1;
			if (!(bModeOk && bVelOk && bGroundOk) && S.FirstMismatch == INDEX_NONE)
			{
				S.FirstMismatch = Step;
			}
			if (!S.bReadbackLogged)
			{
				S.bReadbackLogged = true;
				const FString Line = FString::Printf(
					TEXT("PAWN-STATE [%s] ABP READ-BACK step %d (the first fetch after the set): CharacterProperties.MovementMode=%s (seam Traversing) %s | Velocity=%s (seam %s) %s | GroundLocation=%s (seam %s) %s"),
					RL, Step, *C.Mode, bModeOk ? TEXT("OK") : TEXT("MISMATCH"),
					C.bVel ? *V3(C.Velocity) : TEXT("<absent>"), *V3(S.Last.Velocity), bVelOk ? TEXT("OK") : TEXT("MISMATCH"),
					C.bGround ? *V3(C.Ground) : TEXT("<absent>"), *V3(S.Last.GroundLocation), bGroundOk ? TEXT("OK") : TEXT("MISMATCH"));
				if (bModeOk && bVelOk && bGroundOk)
				{
					UE_LOG(LogTheatreMontageSpike, Log, TEXT("%s -> BP_TheatreCharacter reads the seam."), *Line);
				}
				else
				{
					UE_LOG(LogTheatreMontageSpike, Warning, TEXT("%s -> BP_TheatreCharacter does NOT read the seam on the MISMATCH pins (not rewired yet, or a pin still on its old source - doc 77a)."), *Line);
				}
			}
		}

		// 2. This step's values.
		FTheatrePawnAnimOverride O;
		O.Mode = ETheatrePawnModeOverride::Traversing;
		O.bIsPlayingRootMotion = true;
		O.Velocity = bAppliedThisStep ? Rec.WorldDeltaT / G.Dt : Driver->GetPlanarVelocity();
		FHitResult Hit;
		FString GroundHow;
		if (TraceSeamGround(Actor, Driver, Hit))
		{
			O.GroundLocation = Hit.ImpactPoint;
			GroundHow = FString::Printf(TEXT("live trace hit %s"), *GetNameSafe(Hit.GetActor()));
		}
		else
		{
			// No stage ground in the window: keep the driver's last ground (the pre-P1 value) rather than invent one.
			O.GroundLocation = Driver->GetGroundLocation();
			GroundHow = TEXT("live trace MISSED - the driver's last ground kept");
			if (S.GroundMisses++ == 0)
			{
				UE_LOG(LogTheatreMontageSpike, Warning, TEXT("PAWN-STATE [%s] step %d: no stage ground under the root %s (window: driver step height up / agent height down) - GroundLocation falls back to the driver's last %s."),
					RL, Step, *V3(Driver->GetFeetLocation()), *V3(O.GroundLocation));
			}
		}
		S.GroundZMin = FMath::Min(S.GroundZMin, O.GroundLocation.Z);
		S.GroundZMax = FMath::Max(S.GroundZMax, O.GroundLocation.Z);
		Actor->SetAnimStateOverride(O);
		S.Last = O;
		S.bHaveLast = true;
		++S.Steps;
		if (!S.bSet)
		{
			S.bSet = true;
			S.FirstStep = Step;
			UE_LOG(LogTheatreMontageSpike, Log,
				TEXT("PAWN-STATE [%s] SET at the first MONTAGE step %d (%s; the ABP fetches it in the next world tick): %s | velocity from %s | ground: %s | getters now: IsTraversing=%d GetAnimVelocity=%s GetAnimGroundLocation=%s GetIsPlayingRootMotion=%d | the driver would report: planar velocity %s, ground %s"),
				RL, Step, PhaseName(G.Phase), *OverrideText(O),
				bAppliedThisStep ? TEXT("this step's applied root motion / dt") : TEXT("the driver's planar velocity (the take-over step's motion was the driver's)"),
				*GroundHow, Actor->IsTraversing() ? 1 : 0, *V3(Actor->GetAnimVelocity()), *V3(Actor->GetAnimGroundLocation()), Actor->GetIsPlayingRootMotion() ? 1 : 0,
				*V3(Driver->GetPlanarVelocity()), *V3(Driver->GetGroundLocation()));
		}
	}

	/** RECLAIM (Where = "RECLAIM") or any exit (DestroyRunActors). Idempotent; a no-op when nothing is set. */
	static void ClearPawnSeam(ATheatreCharacterProxy* Actor, int32 Step, const TCHAR* RL, const TCHAR* Where)
	{
		auto& S = G.PawnSeam;
		if (!S.bSet)
		{
			return;
		}
		S.bSet = false;
		if (Actor)
		{
			Actor->ClearAnimStateOverride();
		}
		const bool bBad = S.ModeMismatch + S.VelMismatch + S.GroundMismatch > 0;
		const FString Msg = FString::Printf(
			TEXT("PAWN-STATE [%s] CLEARED at %s step %d (set from step %d, written on %d MONTAGE steps): ABP copy vs seam over %d checked steps - mode mismatches %d, velocity %d, ground %d%s | ground Z range [%.3f, %.3f], live-trace misses %d | getters now: %s"),
			RL, Where, Step, S.FirstStep, S.Steps, S.Checked, S.ModeMismatch, S.VelMismatch, S.GroundMismatch,
			S.FirstMismatch != INDEX_NONE ? *FString::Printf(TEXT(" (first at step %d)"), S.FirstMismatch) : TEXT(""),
			S.GroundZMin, S.GroundZMax, S.GroundMisses,
			Actor ? *FString::Printf(TEXT("IsTraversing=%d GetAnimVelocity=%s GetAnimGroundLocation=%s GetIsPlayingRootMotion=%d (= the driver's values)"),
				Actor->IsTraversing() ? 1 : 0, *V3(Actor->GetAnimVelocity()), *V3(Actor->GetAnimGroundLocation()), Actor->GetIsPlayingRootMotion() ? 1 : 0)
				: TEXT("<proxy gone - nothing to clear>"));
		if (bBad)
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("%s  <-- the ABP did not read the seam on every step (BP not rewired, or a pin on its old source)"), *Msg);
		}
		else
		{
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("%s"), *Msg);
		}
	}

	// -----------------------------------------------------------------------------------------------------------------
	// P4 (doc 77): the consumer owns the descent. See the file header for paths (a) SUPPRESSED STOP and (b) HOLD.
	// Game thread throughout: the wrapper runs inside UAnimInstance::TriggerAnimNotifies (AnimInstance.cpp:1820, the notify
	// state tick at :2034) and refuses to act off the game thread; everything else runs in OnPostActorTick.
	// -----------------------------------------------------------------------------------------------------------------

	static const TCHAR* DescentTag() { return G.Cfg.Kind == EKind::Climb ? TEXT("CLIMB DESCENT") : (G.Cfg.Kind == EKind::Vault ? TEXT("VAULT DESCENT") : TEXT("MONTAGE DESCENT")); }

	static const FMontageInfo* MontageInfoFor(const UObject* Asset)
	{
		for (const FMontageInfo* M : { &G.Into, &G.Idle, &G.Out })
		{
			if (Asset && M->Montage.Get() == Asset)
			{
				return M;
			}
		}
		return nullptr;
	}

	/**
	 * The stopper wrapper. Skips the BP body (its Montage_StopWithBlendSettings) only when ALL hold: the spike is in a MONTAGE
	 * phase and not already holding; game thread; the call is for THIS proxy's sim mesh; the notify's asset is the montage
	 * that owns the root; the previous step left the root airborne. Anything else runs the original untouched.
	 */
	static void DescentHookThunk(UObject* Context, FFrame& Stack, RESULT_DECL)
	{
		FSpike::FDescent& D = G.Descent;
		const FNativeFuncPtr Orig = D.HookOrig;
		if (!ensureMsgf(Orig != nullptr, TEXT("MontageSpike descent hook: original native pointer lost - stopper notify tick skipped")))
		{
			return;
		}
		bool bSuppress = false;
		if (G.bActive && D.bHooked && !D.bHold && IsMontagePhase(G.Phase) && D.MeshParam && D.AnimParam && Stack.Locals)
		{
			if (!IsInGameThread())
			{
				++D.HookNonGameThread;
			}
			else
			{
				ATheatreCharacterProxy* Actor = G.Actor.Get();
				USkeletalMeshComponent* Skel = Actor ? Actor->GetSkeletalMesh() : nullptr;
				UAnimInstance* Anim = Skel ? Skel->GetAnimInstance() : nullptr;
				const FAnimMontageInstance* RmInst = Anim ? Anim->GetRootMotionMontageInstance() : nullptr;
				const UObject* Mesh = D.MeshParam->GetObjectPropertyValue_InContainer(Stack.Locals);
				const UObject* Asset = D.AnimParam->GetObjectPropertyValue_InContainer(Stack.Locals);
				if (Skel && Mesh == Skel && RmInst && RmInst->Montage.Get() == Asset && D.bAirborne)
				{
					bSuppress = true;
					++D.Suppressions;
					if (!D.bActive)
					{
						D.bActive = true;
						D.bSuppressed = true;
						D.Src = MontageInfoFor(Asset);
						D.StartStep = G.WorldTicks - (G.PreRollSteps - 1); // the step whose post-tick follows (OnPostActorTick's numbering)
						D.StartPos = RmInst->GetPosition();
						D.StartZ = Skel->GetComponentLocation().Z;
						D.StartOverCm = D.OverCm;
						UE_LOG(LogTheatreMontageSpike, Log,
							TEXT("%s [%s] SUPPRESSED STOP at step %d: %s's %s::Received_NotifyTick (it would Montage_StopWithBlendSettings) skipped at pos %.4f - the root is %+.3f cm over the stage ground (Z %.3f; > %.1f cm, as of the previous step). The montage keeps playing: root + pose continue along the clip until the root is within %.1f cm of the ground, then the stopper is let through."),
							DescentTag(), G.RunIndex == 0 ? TEXT("A") : TEXT("B"), D.StartStep, *GetNameSafe(Asset), *GetNameSafe(Context ? Context->GetClass() : nullptr),
							D.StartPos, D.OverCm, D.GroundZ, GDescentGroundCm, GDescentGroundCm);
					}
				}
			}
		}
		if (!bSuppress)
		{
			(*Orig)(Context, Stack, RESULT_PARAM);
			return;
		}
		if (D.RetParam && RESULT_PARAM)
		{
			D.RetParam->SetPropertyValue(RESULT_PARAM, false); // what the UHT parms default to; NotifyTick ignores it
		}
	}

	static void UninstallDescentHook()
	{
		FSpike::FDescent& D = G.Descent;
		if (!D.bHooked)
		{
			return;
		}
		D.bHooked = false;
		if (UFunction* Fn = D.HookFn.Get())
		{
			if (Fn->GetNativeFunc() == &DescentHookThunk)
			{
				Fn->SetNativeFunc(D.HookOrig);
			}
		}
	}

	/** At each root-motion PLAY: wrap GASP's stopper if this montage carries it (once per run). No stopper = nothing to do. */
	static void InstallDescentHook(const FMontageInfo& M)
	{
		FSpike::FDescent& D = G.Descent;
		const TCHAR* RL = G.RunIndex == 0 ? TEXT("A") : TEXT("B");
		const UAnimMontage* Montage = M.Montage.Get();
		if (D.bHooked || !Montage)
		{
			return;
		}
		UClass* Stopper = nullptr;
		for (const FAnimNotifyEvent& Ev : Montage->Notifies)
		{
			if (Ev.NotifyStateClass && Ev.NotifyStateClass->GetClass()->GetName() == GDescentStopperClass)
			{
				Stopper = Ev.NotifyStateClass->GetClass();
				break;
			}
		}
		if (!Stopper)
		{
			return;
		}
		UFunction* Fn = Stopper->FindFunctionByName(TEXT("Received_NotifyTick"));
		FString Why;
		if (!Fn || Fn->GetOuter() != Stopper)
		{
			Why = TEXT("it does not override Received_NotifyTick in Blueprint");
		}
		else if (Fn->HasAnyFunctionFlags(FUNC_Native) || Fn->GetNativeFunc() == nullptr)
		{
			Why = TEXT("its Received_NotifyTick is native / has no native pointer");
		}
#if UE_BLUEPRINT_EVENTGRAPH_FASTCALLS
		else if (Fn->EventGraphFunction != nullptr)
		{
			Why = TEXT("its Received_NotifyTick is an ubergraph fast call - the parms are not in the invoked frame");
		}
#endif
		else if (Fn->GetNativeFunc() == &DescentHookThunk)
		{
			Why = TEXT("it is ALREADY wrapped (a previous run did not unwrap it - restart the editor)");
		}
		D.MeshParam = Fn ? CastField<FObjectPropertyBase>(Fn->FindPropertyByName(TEXT("MeshComp"))) : nullptr;
		D.AnimParam = Fn ? CastField<FObjectPropertyBase>(Fn->FindPropertyByName(TEXT("Animation"))) : nullptr;
		D.RetParam = Fn ? CastField<FBoolProperty>(Fn->GetReturnProperty()) : nullptr;
		if (Why.IsEmpty() && (!D.MeshParam || !D.AnimParam))
		{
			Why = TEXT("its Received_NotifyTick has no MeshComp / Animation object parameter");
		}
		if (!Why.IsEmpty())
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("%s [%s] HOOK NOT INSTALLED on %s (%s carries it): %s. An airborne stop falls back to the HOLD path (pose blends out)."),
				DescentTag(), RL, *GetPathNameSafe(Stopper), *M.Name, *Why);
			return;
		}
		D.HookFn = Fn;
		D.HookOrig = Fn->GetNativeFunc();
		Fn->SetNativeFunc(&DescentHookThunk);
		D.bHooked = true;
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("%s [%s] HOOK on %s (on %s): skipped only for this proxy's sim mesh, for the root-motion montage, while the root is > %.1f cm over the stage ground; removed at run end."),
			DescentTag(), RL, *GetPathNameSafe(Fn), *M.Name, GDescentGroundCm);
	}

	/** After each MONTAGE step's APPLY: the root over the stage ground (what the wrapper and the hand-off rule read). */
	static void UpdateDescentGround(ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver, int32 Step)
	{
		FSpike::FDescent& D = G.Descent;
		FHitResult Hit;
		D.bGroundHit = TraceSeamGround(Actor, Driver, Hit);
		D.GroundZ = D.bGroundHit ? Hit.ImpactPoint.Z : 0.0;
		D.OverCm = D.bGroundHit ? Driver->GetFeetLocation().Z - D.GroundZ : 0.0;
		const bool bWas = D.bAirborne;
		// A miss is "unknown", not "airborne": nothing is held without a ground to land on.
		D.bAirborne = D.bGroundHit && D.OverCm > GDescentGroundCm;
		if (D.bActive && bWas && !D.bAirborne && D.GroundedStep == INDEX_NONE)
		{
			D.GroundedStep = Step;
		}
	}

	/** During a descent: a step that would end below the stage ground ends ON it (returns the lift, cm; 0 = untouched). */
	static double ClampDescentStep(ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver, FVector& WorldT)
	{
		const FVector OldFeet = Driver->GetFeetLocation();
		const FVector NewFeet = OldFeet + WorldT;
		// Probe from the higher of the two, so the trace starts above the ground even when the step would end under it.
		FHitResult Hit;
		if (TraceGroundUnder(Actor, Driver, FVector(NewFeet.X, NewFeet.Y, FMath::Max(OldFeet.Z, NewFeet.Z)), Hit) && NewFeet.Z < Hit.ImpactPoint.Z)
		{
			const double Lift = Hit.ImpactPoint.Z - NewFeet.Z;
			WorldT.Z += Lift;
			return Lift;
		}
		return 0.0;
	}

	/** Closes a descent at the RECLAIM step: run data for S1V-P3 and the VAULT DESCENT line. */
	static void EndDescent(UAnimInstance* Anim, const FMontageInfo& M, const FStepRec& Rec, int32 Step, const TCHAR* RL, const TCHAR* How)
	{
		FSpike::FDescent& D = G.Descent;
		FRunData& R = G.Runs[G.RunIndex];
		FString Path;
		if (D.bSuppressed)
		{
			Path = FString::Printf(TEXT("suppressed-stop (clip track through the still-playing montage, %s consumer)"), ModeName(G.Cfg.Mode));
		}
		if (D.bHold)
		{
			Path += FString::Printf(TEXT("%sclip track (HOLD: the engine stopped the montage, the pose blended out; kinematic extraction %d steps from pos %.4f)"),
				Path.IsEmpty() ? TEXT("") : TEXT(" -> "), D.ClipHoldSteps, D.HoldStartPos);
		}
		if (D.bBallistic)
		{
			Path += FString::Printf(TEXT(" -> ballistic (%d steps, g %.0f cm/s2)"), D.BallisticSteps, GDescentGravityCmS2);
		}
		if (D.bSelfStopped)
		{
			Path += TEXT(" + the stopper did not fire once grounded: stopped with the asset's blend-out");
		}
		const FAnimMontageInstance* Inst = FindInstance(Anim, M.Montage.Get());
		const float EndPos = D.bHold ? D.HoldPos : (Rec.AppliedSrc == M.Montage.Get() ? Rec.AppliedCur : (Inst ? Inst->GetPosition() : -1.0f));
		const double EndZ = Rec.MeshWorld.GetLocation().Z;
		R.bDescent = true;
		R.DescentPath = Path;
		R.DescentStartStep = D.StartStep;
		R.DescentStartPos = D.StartPos;
		R.DescentStartOverCm = D.StartOverCm;
		R.DescentSteps = Step - D.StartStep;
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("%s [%s] %s: path=%s | start step %d pos %.4f root Z %.3f (%+.3f cm over the ground) | end step %d pos %s root Z %.3f (%+.3f cm over ground Z %.3f) | duration %.4f s (%d steps) | stopper ticks suppressed %d, contact-clamped steps %d (max lift %.3f cm), non-game-thread stopper calls %d | the hand-off moved %d steps later: the montage holds the root %.4f s longer, so every downstream mark shifts +%.4f s"),
			DescentTag(), RL, How, *Path, D.StartStep, D.StartPos, D.StartZ, D.StartOverCm, Step,
			EndPos >= 0.0f ? *FString::Printf(TEXT("%.4f"), EndPos) : TEXT("- (ballistic)"), EndZ, D.OverCm, D.GroundZ,
			R.DescentSteps * G.Dt, R.DescentSteps, D.Suppressions, D.ClampSteps, D.MaxClampCm, D.HookNonGameThread,
			R.DescentSteps, R.DescentSteps * G.Dt, R.DescentSteps * G.Dt);
		D.bActive = false;
		D.bHold = false;
		D.bBallistic = false;
	}

	/**
	 * The hand-off rule, called where a root-owning montage used to RECLAIM the moment it stopped being active (the vault, and
	 * the bench's out_to_stand). Returns true = RECLAIM now. Not called for the bench chain's own crossfades (stops by us).
	 */
	static bool DescentHandBack(UAnimInstance* Anim, const FMontageInfo& M, const FStepRec& Rec, int32 Step, const TCHAR* RL)
	{
		FSpike::FDescent& D = G.Descent;
		FRunData& R = G.Runs[G.RunIndex];
		if (Anim->Montage_IsActive(M.Montage.Get()))
		{
			// Path (a) grounded: the wrapper has let the stopper through for a full tick. If it still did not stop the montage
			// (its window ended, or its condition reads false now), stop it with the asset's own blend-out - the normal hand-off.
			if (D.bActive && D.bSuppressed && !D.bAirborne && D.GroundedStep != INDEX_NONE && Step > D.GroundedStep)
			{
				FMontageBlendSettings S;
				S.Blend = FAlphaBlendArgs(M.Montage->BlendOut);
				S.BlendMode = M.Montage->BlendModeOut;
				S.BlendProfile = M.Montage->BlendProfileOut;
				Anim->Montage_StopWithBlendSettings(S, M.Montage.Get());
				D.bSelfStopped = true;
				UE_LOG(LogTheatreMontageSpike, Warning, TEXT("%s [%s] step %d: grounded since step %d but the stopper did not stop %s - stopped here with the asset's blend-out (%.3f s)."),
					DescentTag(), RL, Step, D.GroundedStep, *M.Name, S.Blend.BlendTime);
				R.HandBackOverCm = D.OverCm;
				R.bHandBackGroundHit = D.bGroundHit;
				EndDescent(Anim, M, Rec, Step, RL, TEXT("GROUNDED, self-stopped -> RECLAIM"));
				return true;
			}
			return false;
		}
		if (D.bHold)
		{
			if (D.bAirborne)
			{
				return false; // still descending
			}
			if (!D.bGroundHit)
			{
				UE_LOG(LogTheatreMontageSpike, Warning, TEXT("%s [%s] step %d: the ground trace MISSED during the hold - handing back where the root is."), DescentTag(), RL, Step);
			}
			R.HandBackOverCm = D.OverCm;
			R.bHandBackGroundHit = D.bGroundHit;
			EndDescent(Anim, M, Rec, Step, RL, TEXT("GROUNDED -> RECLAIM"));
			return true;
		}
		R.HandBackOverCm = D.OverCm;
		R.bHandBackGroundHit = D.bGroundHit;
		if (D.bAirborne)
		{
			// Path (b): stopped by the engine (not by us) while airborne. The pose is already blending out; drive the root.
			const FAnimMontageInstance* Inst = FindInstance(Anim, M.Montage.Get());
			const float StopPos = (Rec.AppliedSrc == M.Montage.Get() && Rec.AppliedCur >= 0.0f) ? Rec.AppliedCur : (Inst ? Inst->GetPosition() : M.Length);
			if (!D.bActive)
			{
				D.bActive = true;
				D.Src = &M;
				D.StartStep = Step;
				D.StartPos = StopPos;
				D.StartZ = Rec.MeshWorld.GetLocation().Z;
				D.StartOverCm = D.OverCm;
			}
			D.Src = &M;
			D.bHold = true;
			D.HoldStartStep = Step;
			D.HoldPos = FMath::Clamp(StopPos, 0.0f, M.Length);
			D.HoldStartPos = D.HoldPos;
			UE_LOG(LogTheatreMontageSpike, Log,
				TEXT("%s [%s] HOLD at step %d: %s stopped being active (not by the spike) at pos %.4f with the root %+.3f cm over the stage ground (Z %.3f; > %.1f cm)%s. MONTAGE ownership kept (pawn seam Traversing); the pose blends out to locomotion (Stop cannot be undone) while the root follows the clip's own track from pos %.4f (kinematic extraction, no warp), then ballistic past pos %.4f."),
				DescentTag(), RL, Step, *M.Name, StopPos, D.OverCm, D.GroundZ, GDescentGroundCm,
				D.bSuppressed ? TEXT(" - AFTER the suppressed stop (its auto blend-out, or another stopper)") : (D.bHooked ? TEXT(" - the wrapper did not see this stop") : TEXT(" - no stopper wrapper on this montage")),
				D.HoldPos, M.Length);
			return false;
		}
		if (D.bActive)
		{
			EndDescent(Anim, M, Rec, Step, RL, TEXT("GROUNDED, the stopper fired -> RECLAIM"));
			return true;
		}
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("%s [%s] step %d: %s handed back with the root %s - no descent (no-op)."),
			DescentTag(), RL, Step, *M.Name,
			D.bGroundHit ? *FString::Printf(TEXT("%+.3f cm over the stage ground (<= %.1f cm)"), D.OverCm, GDescentGroundCm) : TEXT("over NO stage ground in the probe window (unknown - nothing held)"));
		return true;
	}

	/** S1-V-damper: sim pelvis world Z - live pelvis-over-root Z - the mesh component's Z (= the actor root, root_z). */
	static bool MeshRootOffsetZ(const FStepRec& S, double& Out)
	{
		if (!S.bPvc || !S.bPvcBone[0])
		{
			return false;
		}
		// The SIM mesh's pelvis: dual-mesh proxy SrcPelvis (the proxy's SkelComp); single-mesh proxy Pelvis (the measured mesh IS the SkelComp).
		const double SimPelvisZ = G.bProxyDual ? S.SrcPelvis.Z : S.Pelvis.Z;
		Out = SimPelvisZ - S.PvcLive[0].Z - S.MeshWorld.GetLocation().Z;
		return true;
	}

	/** Every property of Obj: bNonNativeOnly = Blueprint-added only (a BP notify's settings), else every CPF_Edit one. */
	static FString DumpProps(const UObject* Obj, bool bNonNativeOnly)
	{
		FString Out;
		if (!Obj)
		{
			return Out;
		}
		for (TFieldIterator<FProperty> It(Obj->GetClass()); It; ++It)
		{
			const FProperty* P = *It;
			const UClass* Owner = P->GetOwnerClass();
			const bool bSkip = bNonNativeOnly
				? ((Owner && Owner->HasAnyClassFlags(CLASS_Native)) || P->HasAnyPropertyFlags(CPF_Transient))
				: !P->HasAnyPropertyFlags(CPF_Edit);
			if (bSkip)
			{
				continue;
			}
			FString V;
			P->ExportTextItem_InContainer(V, Obj, nullptr, nullptr, PPF_None);
			Out += FString::Printf(TEXT(" %s=%s"), *P->GetName(), *V);
		}
		return Out.IsEmpty() ? FString(TEXT(" <no properties>")) : Out;
	}

	/** Curve names on one asset (its own curve data; in the editor this mirrors the data model, AnimSequenceBase.cpp:195). */
	static void CollectCurveNames(const UAnimSequenceBase* Anim, TArray<FName>& InOut)
	{
		if (Anim)
		{
			for (const FFloatCurve& C : Anim->GetCurveData().FloatCurves)
			{
				InOut.AddUnique(C.GetName());
			}
		}
	}

	/**
	 * A: one VAULT ASSET block at the vault's start (run A). Montage, sections, every notify (with a BP notify's own
	 * settings and every MotionWarping modifier's properties), the root track and every curve.
	 * Modifier fields that decide WHICH point is warped (UE 5.8): URootMotionModifier_Warp::WarpPointAnimProvider /
	 * WarpPointAnimTransform / WarpPointAnimBoneName (RootMotionModifier.h:357-366), bWarpToFeetLocation (:378, used by
	 * SkewWarp at RootMotionModifier_SkewWarp.cpp:165-168), bIgnoreZAxis (:374), bSubtractRemainingRootMotion (:403). The
	 * bone offset is taken at the window END (RootMotionModifier.cpp:436-438) via
	 * CalculateRootTransformRelativeToWarpPointAtTime, which returns IDENTITY when the bone is not in the AnimInstance's
	 * required bones (MotionWarpingComponent.cpp:210-213 / 232).
	 */
	static void LogVaultAsset()
	{
		const FMontageInfo& M = G.Into;
		const UAnimMontage* VM = M.Montage.Get();
		if (!VM)
		{
			return;
		}
		const UAnimSequenceBase* Seq = VaultSequence(VM);
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("VAULT ASSET montage %s (skeleton %s): length %.4f rateScale %.3f | blendIn %.3fs option %d mode %d profile %s | blendOut %.3fs option %d mode %d | blendOutTriggerTime %.3f bEnableAutoBlendOut %d -> auto blend-out starts at pos %.4f | sequence %s (skeleton %s)"),
			*VM->GetPathName(), *GetPathNameSafe(VM->GetSkeleton()), M.Length, VM->RateScale,
			VM->BlendIn.GetBlendTime(), static_cast<int32>(VM->BlendIn.GetBlendOption()), static_cast<int32>(VM->BlendModeIn), *GetNameSafe(VM->BlendProfileIn.Get()),
			VM->BlendOut.GetBlendTime(), static_cast<int32>(VM->BlendOut.GetBlendOption()), static_cast<int32>(VM->BlendModeOut),
			VM->BlendOutTriggerTime, VM->bEnableAutoBlendOut ? 1 : 0, M.Length - M.AutoBlendOutLead,
			*GetPathNameSafe(Seq), *GetPathNameSafe(Seq ? Seq->GetSkeleton() : nullptr));
		for (int32 I = 0; I < VM->CompositeSections.Num(); ++I)
		{
			float S = 0.0f, E = 0.0f;
			VM->GetSectionStartAndEndTime(I, S, E);
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("VAULT ASSET   section %d '%s' [%.4f, %.4f] next '%s'"),
				I, *VM->CompositeSections[I].SectionName.ToString(), S, E, *VM->CompositeSections[I].NextSectionName.ToString());
		}

		// Notifies: the montage's own, then the first slot's segment sequences' (montage time = (t - AnimStartTime) + StartPos).
		TSet<FString> Present;
		auto LogEvent = [&Present](const FAnimNotifyEvent& Ev, const FString& Source, float MontageT)
		{
			const FString Label = NotifyLabel(Ev);
			Present.Add(Label.EndsWith(TEXT("_C")) ? Label.LeftChop(2) : Label);
			const UObject* Obj = Ev.NotifyStateClass ? static_cast<const UObject*>(Ev.NotifyStateClass.Get()) : static_cast<const UObject*>(Ev.Notify.Get());
			const bool bBp = Obj && !Obj->GetClass()->HasAnyClassFlags(CLASS_Native);
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("VAULT ASSET   notify %s%s on %s: montage [%.4f, %.4f] (dur %.4f)%s%s"),
				Ev.NotifyStateClass ? TEXT("STATE ") : TEXT(""), *Label, *Source, MontageT, MontageT + Ev.GetDuration(), Ev.GetDuration(),
				bBp ? TEXT(" | BP settings:") : TEXT(""), bBp ? *DumpProps(Obj, true) : TEXT(""));
			if (const UAnimNotifyState_MotionWarping* MW = Cast<UAnimNotifyState_MotionWarping>(Ev.NotifyStateClass))
			{
				const URootMotionModifier* Mod = MW->RootMotionModifier;
				UE_LOG(LogTheatreMontageSpike, Log, TEXT("VAULT ASSET     modifier %s:%s"), *GetNameSafe(Mod ? Mod->GetClass() : nullptr), *DumpProps(Mod, false));
			}
		};
		for (const FAnimNotifyEvent& Ev : VM->Notifies)
		{
			LogEvent(Ev, VM->GetName(), Ev.GetTriggerTime());
		}
		if (VM->SlotAnimTracks.Num() > 0)
		{
			for (const FAnimSegment& Seg : VM->SlotAnimTracks[0].AnimTrack.AnimSegments)
			{
				if (const UAnimSequenceBase* Ref = Seg.GetAnimReference())
				{
					for (const FAnimNotifyEvent& Ev : Ref->Notifies)
					{
						LogEvent(Ev, Ref->GetName(), (Ev.GetTriggerTime() - Seg.AnimStartTime) + Seg.StartPos);
					}
				}
			}
		}
		FString Missing;
		for (const TCHAR* N : GVaultNotifies)
		{
			Missing += Present.Contains(FString(N)) ? FString() : FString::Printf(TEXT(" %s"), N);
		}
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("VAULT ASSET   census names NOT on any notify track of this montage/sequence:%s"), Missing.IsEmpty() ? TEXT(" none") : *Missing);

		// Sample times: every 0.1 s over [0, length] + every warp window's start/end.
		TArray<float> Ts;
		for (int32 K = 0; K * 0.1f <= M.Length + 1e-4f; ++K)
		{
			Ts.Add(FMath::Min(K * 0.1f, M.Length));
		}
		FString Marks;
		for (const FWarpWindowInfo& W : M.Windows)
		{
			Ts.Add(W.Start);
			Ts.Add(W.End);
			Marks += FString::Printf(TEXT(" %s[%.4f,%.4f]"), *W.Target.ToString(), W.Start, W.End);
		}
		Ts.Add(M.Length - M.AutoBlendOutLead);
		Ts.Add(M.Length);
		Ts.Sort();

		FString Root;
		for (const float T : Ts)
		{
			const FVector P = OfflineRm(M, 0.0f, T).GetTranslation();
			Root += FString::Printf(TEXT(" %.4f:(%.1f,%.1f,%.2f)"), T, P.X, P.Y, P.Z);
		}
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("VAULT ASSET   root track (offline root motion [0, t] = root in the pos-0 root frame, cm; Z = height over the pos-0 floor; windows%s):%s"), *Marks, *Root);

		TArray<FName> Curves;
		CollectCurveNames(VM, Curves);
		CollectCurveNames(Seq, Curves);
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("VAULT ASSET   curves: %d on the montage + its sequence%s"), Curves.Num(), Curves.Num() ? TEXT("") : TEXT(" (none)"));
		for (const FName C : Curves)
		{
			FString Vals;
			for (const float T : Ts)
			{
				float V = 0.0f;
				const bool bOk = CurveValueAt(VM, C, T, V);
				Vals += bOk ? FString::Printf(TEXT(" %.4f:%.3f"), T, V) : FString::Printf(TEXT(" %.4f:-"), T);
			}
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("VAULT ASSET   curve '%s':%s"), *C.ToString(), *Vals);
		}
	}

	/**
	 * B + E: the 'attach' bone. Which mesh the proxy really runs (and why), where 'attach' exists, its transforms read off
	 * the ANIMATION's own skeleton, the offset the warp WOULD have used, and the authored obstacle height.
	 */
	static void LogVaultAttachAndAuthored(const UAnimInstance* Anim, const USkeletalMeshComponent* Skel, const UTheatreMontageSpikeWarpAdapter* Adapter)
	{
		const FMontageInfo& M = G.Into;
		const UAnimMontage* VM = M.Montage.Get();
		const UAnimSequenceBase* Seq = VaultSequence(VM);
		const USkeletalMesh* Mesh = Skel ? Skel->GetSkeletalMeshAsset() : nullptr;
		const USkeleton* MeshSkeleton = Mesh ? Mesh->GetSkeleton() : nullptr;
		USkeleton* AnimSkeleton = Seq ? Seq->GetSkeleton() : nullptr;
		const UTheatreStageSettings& Settings = UTheatreStageSettings::Get();

		// (1) Which mesh, and from where. ATheatreCharacterProxy::MakeCharacter only replaces the Blueprint's mesh when the
		// setting is non-null (TheatreCharacterProxy.cpp:118-121); unset = the SimulationProxyClass Blueprint's own SkelComp mesh.
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("VAULT ATTACH proxy %s: mesh %s (skeleton %s) | settings SimulationSkeletalMesh=%s, SimulationProxyClass=%s -> the mesh comes from %s"),
			*GetNameSafe(Skel ? Skel->GetOwner() : nullptr), *GetPathNameSafe(Mesh), *GetPathNameSafe(MeshSkeleton),
			Settings.SimulationSkeletalMesh.IsNull() ? TEXT("<UNSET>") : *Settings.SimulationSkeletalMesh.ToSoftObjectPath().ToString(),
			*GetPathNameSafe(Settings.SimulationProxyClass.Get()),
			Settings.SimulationSkeletalMesh.IsNull() ? TEXT("the proxy Blueprint's own SkelComp (the setting is unset)") : TEXT("the setting (MakeCharacter override)"));

		// (2)/(3) Where 'attach' exists.
		const int32 ReqIdx = Anim ? Anim->GetRequiredBones().GetPoseBoneIndexForBoneName(GAttachBone) : INDEX_NONE;
		FString Track = TEXT("n/a");
#if WITH_EDITOR
		if (Seq && Seq->GetDataModel())
		{
			Track = Seq->GetDataModel()->IsValidBoneTrackName(GAttachBone) ? TEXT("YES") : TEXT("NO (ref pose only)");
		}
#endif
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("VAULT ATTACH where is 'attach': playback mesh ref skeleton: %s | mesh skeleton %s: %s | AnimInstance required bones (the engine's lookup, MotionWarpingComponent.cpp:210-211): %s | animation skeleton %s: %s | bone track in %s: %s"),
			*BoneStatus(Mesh ? &Mesh->GetRefSkeleton() : nullptr, nullptr, GAttachBone),
			*GetNameSafe(MeshSkeleton), *BoneStatus(MeshSkeleton ? &MeshSkeleton->GetReferenceSkeleton() : nullptr, MeshSkeleton, GAttachBone),
			ReqIdx == INDEX_NONE ? TEXT("ABSENT -> CalculateRootTransformRelativeToWarpPointAtTime returns IDENTITY (:232)") : *FString::Printf(TEXT("index %d"), ReqIdx),
			*GetNameSafe(AnimSkeleton), *BoneStatus(AnimSkeleton ? &AnimSkeleton->GetReferenceSkeleton() : nullptr, AnimSkeleton, GAttachBone),
			*GetNameSafe(Seq), *Track);

		if (!AnimSkeleton || !VM)
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("VAULT ATTACH: no animation skeleton - attach transforms not extracted."));
			return;
		}

		// B: the engine's space (bExtractRootMotion=false, MotionWarpingComponent.cpp:220; Rinv = the mesh's relative
		// rotation inverse, :223-227), at pos 0 and every FrontLedge window end.
		const FQuat BaseRot = Adapter ? Adapter->GetBaseVisualRotationOffset() : (Skel ? Skel->GetRelativeRotation().Quaternion() : FQuat::Identity);
		const FTransform Rinv(BaseRot.Inverse());
		const TArray<FName> AttachOnly = { GAttachBone };
		TArray<float> Times = { 0.0f };
		for (const FWarpWindowInfo& W : M.Windows)
		{
			if (W.Target == GFrontLedge)
			{
				Times.AddUnique(W.End);
			}
		}
		const FSpike::FVaultTarget* FL = FrontLedgeTarget();
		for (const float T : Times)
		{
			FTransform RootCs;
			TArray<FTransform> Cs;
			TArray<bool> Found;
			EvalOnSkeleton(VM, AnimSkeleton, T, /*bExtractRootMotion=*/false, AttachOnly, RootCs, Cs, Found);
			if (!Found[0])
			{
				UE_LOG(LogTheatreMontageSpike, Log, TEXT("VAULT ATTACH @ pos %.4f: 'attach' not on the animation skeleton either."), T);
				continue;
			}
			const FTransform AttachRelRoot = Cs[0].GetRelativeTransform(RootCs);
			const FTransform WouldOffset = (Rinv * RootCs).GetRelativeTransform(Rinv * Cs[0]); // = the modifier's CachedOffsetFromWarpPoint
			FString Would;
			if (FL && T > 0.0f)
			{
				const FTransform WouldRoot = WouldOffset * FL->Target;
				const FTransform Unwarped = OfflineRm(M, 0.0f, T); // pos-0 root frame, for the dz the warp would then absorb
				Would = FString::Printf(TEXT(" | WOULD-BE root target (offset x FrontLedge target) %s yaw %.3f vs the one used %s (dz %+.3f) -> root Z over the floor %.2f (the clip's own unwarped root at this pos: %.2f)"),
					*V3(WouldRoot.GetLocation()), YawOf(WouldRoot.GetRotation()), *V3(FL->RootTarget.GetLocation()),
					WouldRoot.GetLocation().Z - FL->RootTarget.GetLocation().Z, WouldRoot.GetLocation().Z - G.GroundZ, Unwarped.GetTranslation().Z);
			}
			UE_LOG(LogTheatreMontageSpike, Log,
				TEXT("VAULT ATTACH @ pos %.4f (animation skeleton, root NOT extracted = the engine's space): root CS %s yaw %.3f | attach CS %s yaw %.3f | attach relative to root %s yaw %.3f | engine-equivalent root-relative-to-warp-point offset T=%s yaw %.3f%s"),
				T, *V3(RootCs.GetLocation()), YawOf(RootCs.GetRotation()), *V3(Cs[0].GetLocation()), YawOf(Cs[0].GetRotation()),
				*V3(AttachRelRoot.GetLocation()), YawOf(AttachRelRoot.GetRotation()), *V3(WouldOffset.GetLocation()), YawOf(WouldOffset.GetRotation()), *Would);
		}
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("VAULT ATTACH verdict: the harness's T=(0,0,0) is %s. Time is not the cause (the modifier and the harness both use the window END, RootMotionModifier.cpp:438 / ComputeVaultRootTargets); space is not the cause (same utility, same adapter)."),
			ReqIdx == INDEX_NONE ? TEXT("a MISSING BONE: 'attach' is not in the playback mesh's required bones, so the engine utility returns Identity and the warp puts the ROOT on the ledge") : TEXT("NOT a missing bone (attach IS in the required bones) - compare the offsets above"));

		// E: the authored obstacle height. Root-locked pose (bExtractRootMotion=true, as the live mesh plays it) composed
		// with the clip's root motion = each bone in the pos-0 root frame; Z = height over the pos-0 floor, fwd = along the
		// clip's walk-in. Animation skeleton = authored; playback mesh (retargeted to its proportions) = what runs.
		TArray<FName> Bones;
		for (const TCHAR* B : GAuthoredBones)
		{
			Bones.Add(FName(B));
		}
		for (const float T : Times)
		{
			if (T <= 0.0f)
			{
				continue;
			}
			FTransform RootCs;
			TArray<FTransform> Cs;
			TArray<bool> Found;
			EvalOnSkeleton(VM, AnimSkeleton, T, /*bExtractRootMotion=*/true, Bones, RootCs, Cs, Found);
			const FTransform Clip = OfflineRm(M, 0.0f, T);
			FString Auth, Live;
			for (int32 K = 0; K < Bones.Num(); ++K)
			{
				if (Found[K])
				{
					const FVector P = Clip.TransformPosition(Cs[K].GetLocation());
					Auth += FString::Printf(TEXT(" %s z %.2f fwd %.2f;"), *Bones[K].ToString(), P.Z, P | G.Clip.ApproachDirLocal);
				}
				else
				{
					Auth += FString::Printf(TEXT(" %s ABSENT;"), *Bones[K].ToString());
				}
				if (Anim && Skel && Skel->GetBoneIndex(Bones[K]) != INDEX_NONE)
				{
					const FVector P = ClipBoneInFrame(Anim, M, 0.0f, T, Bones[K]);
					Live += FString::Printf(TEXT(" %s z %.2f fwd %.2f;"), *Bones[K].ToString(), P.Z, P | G.Clip.ApproachDirLocal);
				}
				else
				{
					Live += FString::Printf(TEXT(" %s ABSENT;"), *Bones[K].ToString());
				}
			}
			UE_LOG(LogTheatreMontageSpike, Log,
				TEXT("VAULT AUTHORED @ FrontLedge window end %.4f: clip root z %.2f fwd %.2f over its pos-0 floor | animation skeleton %s:%s | playback mesh %s (retargeted):%s | box here: top %.1f cm over the floor"),
				T, Clip.GetTranslation().Z, Clip.GetTranslation() | G.Clip.ApproachDirLocal, *GetNameSafe(AnimSkeleton), *Auth, *GetNameSafe(Mesh), *Live, G.Cfg.BoxHeightCm);
		}
	}

	/** D: why the vault hands back. Called from Reclaim BEFORE it touches the driver (reads only). */
	static void LogVaultReclaim(UAnimInstance* Anim, const USkeletalMeshComponent* Skel, int32 Step)
	{
		const FRunData& R = G.Runs[G.RunIndex];
		const FMontageInfo& M = G.Into;
		const FAnimMontageInstance* Inst = FindInstance(Anim, M.Montage.Get());
		const float Pos = Inst ? Inst->GetPosition() : -1.0f;
		const float AutoOut = M.Length - M.AutoBlendOutLead;
		FString InBlendOutNotify;
		for (const FAssetNotify& N : M.Notifies)
		{
			if (N.bState && N.Label.Contains(TEXT("BlendOut")))
			{
				const bool bIn = Pos >= N.MontageTime - 1e-4f && Pos <= N.MontageTime + N.Duration + 1e-4f;
				InBlendOutNotify += FString::Printf(TEXT(" %s[%.4f, %.4f]%s"), *N.Label, N.MontageTime, N.MontageTime + N.Duration, bIn ? TEXT("=CONTAINS pos") : TEXT(""));
			}
		}
		const double ClipZ = Pos >= 0.0f ? OfflineRm(M, 0.0f, Pos).GetTranslation().Z : 0.0;
		const double WorldZ = Skel->GetComponentLocation().Z;
		const double StartZ = R.IntoStartMesh.GetLocation().Z;
		const bool bStopped = Inst && Inst->IsStopped();
		const bool bEarly = Pos + 2.0f * static_cast<float>(G.Dt) < AutoOut;
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("VAULT RECLAIM [%s] step %d: condition fired = Montage_IsActive(vault) == 0 (the EPhase::Into vault branch; the instance left the active map) | instance %s: IsActive %d IsStopped %d IsPlaying %d weight %.4f desired %.4f blendTime %.3f | pos %.4f of length %.4f, auto blend-out starts %.4f -> %s; blend-out notify states:%s | clip's own root Z at pos %.4f = %+.3f cm vs its pos 0 (at the auto blend-out start %+.3f, at the end %+.3f) | world root Z %.3f = start %.3f + clip %+.3f + warp-added %+.3f; floor %.3f (%+.3f)"),
			G.RunIndex == 0 ? TEXT("A") : TEXT("B"), Step,
			Inst ? TEXT("found (blending out)") : TEXT("GONE"), Inst && Inst->IsActive() ? 1 : 0, bStopped ? 1 : 0, Inst && Inst->IsPlaying() ? 1 : 0,
			Inst ? Inst->GetWeight() : 0.0f, Inst ? Inst->GetDesiredWeight() : 0.0f, Inst ? Inst->GetBlendTime() : 0.0f,
			Pos, M.Length, AutoOut,
			!bEarly ? TEXT("its OWN auto blend-out") : (bStopped ? TEXT("EARLY: something called Stop on it (desired weight 0) before the auto blend-out - inside a BlendOut notify state => that notify's Montage_StopWithBlendSettings (its BP settings are in VAULT ASSET)") : TEXT("EARLY, instance not stopped - unexpected")),
			InBlendOutNotify.IsEmpty() ? TEXT(" none") : *InBlendOutNotify,
			Pos, ClipZ, OfflineRm(M, 0.0f, AutoOut).GetTranslation().Z, OfflineRm(M, 0.0f, M.Length).GetTranslation().Z,
			WorldZ, StartZ, ClipZ, WorldZ - StartZ - ClipZ, G.GroundZ, WorldZ - G.GroundZ);
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("VAULT RECLAIM ABP state (the copy the ABP holds; the BlendOut notify reads the pawn's Get_PropertiesForAnimation):%s"), *DescribeAbpVars(Skel));
	}

	/** The obstacle: transient, WITH collision (BlockAll), never affects the navmesh, writes nothing to USD. The driver's
	 *  ground probe never stands on it (TheatreGround::IsStageGround accepts only geometry under the AUsdStageActor). */
	static void SpawnVaultBox(UWorld* World)
	{
		UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, GCubePath);
		if (!World || !Cube)
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  VAULT BOX NOT SPAWNED - cube mesh or world missing (the vault still runs against the computed targets)."));
			return;
		}
		FActorSpawnParameters P;
		P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		P.ObjectFlags |= RF_Transient;
		AStaticMeshActor* Box = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(),
			G.BoxCentre + FVector(0.0, 0.0, 0.5 * G.Cfg.BoxHeightCm), FRotator(0.0, G.LegYaw, 0.0), P);
		if (!Box)
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  VAULT BOX NOT SPAWNED - SpawnActor failed."));
			return;
		}
		UStaticMeshComponent* SM = Box->GetStaticMeshComponent();
		SM->SetMobility(EComponentMobility::Movable);
		SM->SetCanEverAffectNavigation(false);
		SM->SetStaticMesh(Cube);
		SM->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		SM->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		// /Engine/BasicShapes/Cube is 100 cm, pivot centred: X = depth (along the leg), Y = width, Z = height.
		Box->SetActorScale3D(FVector(G.Cfg.BoxDepthCm / 100.0, G.Cfg.BoxWidthCm / 100.0, G.Cfg.BoxHeightCm / 100.0));
		G.Box = Box;
	}

	/**
	 * S1-C: the climb box must be GROUND. The vault's box is deliberately not (above): every ground query - the P4 descent
	 * hook's airborne test, the P1 seam's GroundLocation, the descent contact clamp AND the nav driver's ResolveGround after
	 * RECLAIM - goes through TheatreGround::TraceStageGround, which accepts only geometry whose attach chain reaches the
	 * AUsdStageActor (TheatreGround.cpp:13-45). On a climb that would trace THROUGH the box to the floor: the hook would read
	 * the root +boxh "airborne" on the top and hold, the clamp would land it on the floor, and after RECLAIM the driver would
	 * snap it down through the box at its descent rate. So the climb box is attached (KeepWorldTransform) to the stage actor -
	 * the production shape, where the obstacle IS a stage prim. Nothing is written to USD: the box has no prim twin, the
	 * parent's AttachChildren is Transient (SceneComponent.h), and the box dies in DestroyRunActors. Vault: NOT attached
	 * (its verified numbers stay byte-identical). Verified end-to-end at step 0 (VerifyClimbBoxIsGround).
	 */
	static bool AttachClimbBoxToStage(UWorld* World, FString& OutError)
	{
		AActor* Box = G.Box.Get();
		AUsdStageActor* Stage = nullptr;
		for (TActorIterator<AUsdStageActor> It(World); It && !Stage; ++It)
		{
			Stage = *It;
		}
		if (!Box || !Stage)
		{
			OutError = !Box ? TEXT("the climb box did not spawn") : TEXT("no AUsdStageActor in the world - the climb box cannot be stage ground (TheatreGround::IsStageGround), the driver would push the character through it");
			return false;
		}
		Box->AttachToActor(Stage, FAttachmentTransformRules::KeepWorldTransform);
		const bool bChain = Box->GetAttachParentActor() == Stage;
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("  CLIMB BOX %s attached to the stage actor %s (KeepWorldTransform; attach parent now %s): its top Z %.2f is STAGE GROUND for the descent hook, the pawn seam and the nav driver. World location after attach %s (spawned at %s)."),
			*Box->GetName(), *Stage->GetName(), *GetNameSafe(Box->GetAttachParentActor()), G.TopZ, *V3(Box->GetActorLocation()),
			*V3(G.BoxCentre + FVector(0.0, 0.0, 0.5 * G.Cfg.BoxHeightCm)));
		if (!bChain)
		{
			OutError = FString::Printf(TEXT("AttachToActor(%s) did not take (attach parent %s)"), *Stage->GetName(), *GetNameSafe(Box->GetAttachParentActor()));
			return false;
		}
		return true;
	}

	/**
	 * S1-C, step 0 (after the 0.5 s pre-roll, so the box's body is in the scene-query structure): the ground the DRIVER would
	 * find on the box top. Same trace as the hook / seam / clamp (TraceGroundUnder = TraceStageGround, the driver's object
	 * types, complex, the proxy + stage characters ignored), from a point on the top's centre. Must hit the box at TopZ.
	 */
	static bool VerifyClimbBoxIsGround(ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver, const TCHAR* RL, FString& OutError)
	{
		const FVector OnTop(G.BoxCentre.X, G.BoxCentre.Y, G.TopZ);
		FHitResult Hit;
		const bool bHit = TraceGroundUnder(Actor, Driver, OnTop, Hit);
		const bool bBox = bHit && Hit.GetActor() == G.Box.Get();
		const bool bZ = bHit && FMath::Abs(Hit.ImpactPoint.Z - G.TopZ) <= 0.5;
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("  CLIMB GROUND [%s] step 0: stage-ground trace at the top's centre %s -> %s (Z %s vs top %.2f) %s"),
			RL, *V3(OnTop), bHit ? *GetNameSafe(Hit.GetActor()) : TEXT("NO HIT"), bHit ? *FString::Printf(TEXT("%.3f"), Hit.ImpactPoint.Z) : TEXT("-"), G.TopZ,
			(bBox && bZ) ? TEXT("OK - the driver will stand on the top") : TEXT("FAIL"));
		if (!(bBox && bZ))
		{
			OutError = FString::Printf(TEXT("[%s] climb: the box top is NOT stage ground at step 0 (hit %s at Z %.3f, top %.2f) - the driver would put the character on %s. Nothing measured."),
				RL, bHit ? *GetNameSafe(Hit.GetActor()) : TEXT("nothing"), bHit ? Hit.ImpactPoint.Z : 0.0, G.TopZ, bHit ? TEXT("that") : TEXT("whatever it last had"));
			return false;
		}
		return true;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Teardown
	// -----------------------------------------------------------------------------------------------------------------

	static void Report();

	static void DestroyRunActors()
	{
		// Every exit path (run end, abort, cancel, world cleanup, editor exit) comes through here.
		// P1: clear the pawn-state seam (a no-op when RECLAIM already cleared it). Before the proxy is destroyed.
		ClearPawnSeam(G.Actor.Get(), INDEX_NONE, G.RunIndex == 0 ? TEXT("A") : TEXT("B"), TEXT("EXIT (run end / abort / cancel) with the seam still set -"));
		// P4: never leave GASP's stopper wrapped (class-wide) past a run.
		UninstallDescentHook();
		UWorld* World = G.World.Get();
		if (AActor* Box = G.Box.Get())
		{
			if (World)
			{
				World->DestroyActor(Box);
			}
		}
		G.Box.Reset();
		if (ATheatreCharacterProxy* Actor = G.Actor.Get())
		{
			if (World)
			{
				World->DestroyActor(Actor); // the adapter is outered to its MotionWarping component and goes with it
			}
		}
		G.Actor.Reset();
		G.Adapter.Reset();
	}

	/** Every exit path ends here: finish, cancel, abort, timeout, stall, world cleanup. Idempotent. */
	static void Finish(const FString& Why, bool bReport)
	{
		if (!G.bActive)
		{
			return;
		}
		G.bActive = false;
		FWorldDelegates::OnWorldPostActorTick.Remove(G.PostTickHandle);
		FWorldDelegates::OnWorldCleanup.Remove(G.CleanupHandle);
		FCoreDelegates::OnEnginePreExit.Remove(G.ExitHandle);
		// The core ticker unregisters itself by returning false once bActive is clear (this may run inside it).
		GClock.Restore();
		DestroyRunActors();

		UE_LOG(LogTheatreMontageSpike, Log, TEXT("  MontageSpike finished: %s (fixed time step restored to %d, %.4fs; proxy + box destroyed)"),
			*Why, GClock.GetPrevUseFixedTimeStep() ? 1 : 0, GClock.GetPrevFixedDeltaTime());

		if (bReport)
		{
			Report();
		}
		else
		{
			if (G.bP7)
			{
				TheatreGenAnimReadbackSpike::AbandonExternalRecord(); // nothing was written yet: the commit only runs after a full report
				UE_LOG(LogTheatreMontageSpike, Log, TEXT("%s NOT RUN: the run aborted before the commit - nothing written to the stage."), P7Tag());
			}
			UE_LOG(LogTheatreMontageSpike, Error, TEXT("=== MontageSpike END ABORTED %s %s entry=%s: %s ==="),
				ModeName(G.Cfg.Mode), G.Cfg.bWarp ? TEXT("warped") : TEXT("unwarped"), EntryName(G.Cfg.Entry), *Why);
		}
		G.Into = FMontageInfo();
		G.Idle = FMontageInfo();
		G.Out = FMontageInfo();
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
	// Spawn
	// -----------------------------------------------------------------------------------------------------------------

	static void ComputeSeatHeight(UAnimInstance* Anim)
	{
		// "Seat height read from the clip" (doc 71 S1 setup 2). No asset carries a seat height, so it is DERIVED: the
		// seated pose is idle_loop @ 0 with the root locked; the seat surface is taken at the lower of the two THIGH
		// BONES' component-space heights above the root (= the floor). INTERPRETATION (flagged to the lead in the SP1 report):
		// the thigh bone sits above the skin contact by the thigh's soft-tissue radius, so this is an UPPER bound on
		// the true seat top. The box is cosmetic (NoCollision) - no P-measure depends on it; seatz= overrides it.
		FTransform ThighL, ThighR, Pelvis, Root;
		const UAnimMontage* Idle = G.Idle.Montage.Get();
		UMotionWarpingUtilities::ExtractBoneTransformFromAnimationAtTime(Anim, Idle, 0.0f, true, FName(TEXT("thigh_l")), false, ThighL);
		UMotionWarpingUtilities::ExtractBoneTransformFromAnimationAtTime(Anim, Idle, 0.0f, true, FName(TEXT("thigh_r")), false, ThighR);
		UMotionWarpingUtilities::ExtractBoneTransformFromAnimationAtTime(Anim, Idle, 0.0f, true, FName(TEXT("pelvis")), false, Pelvis);
		UMotionWarpingUtilities::ExtractBoneTransformFromAnimationAtTime(Anim, Idle, 0.0f, true, FName(TEXT("root")), false, Root);
		G.SeatHeightCm = static_cast<float>(FMath::Min(ThighL.GetTranslation().Z, ThighR.GetTranslation().Z) - Root.GetTranslation().Z);
		G.SeatHow = FString::Printf(TEXT("seated pose (idle_loop @0, root locked), component space: root Z %.2f, pelvis Z %.2f, thigh_l Z %.2f, thigh_r Z %.2f -> seat top = min thigh - root = %.2f cm above the floor (UPPER bound by the thigh's tissue radius)"),
			Root.GetTranslation().Z, Pelvis.GetTranslation().Z, ThighL.GetTranslation().Z, ThighR.GetTranslation().Z, G.SeatHeightCm);
	}

	// -----------------------------------------------------------------------------------------------------------------
	// P2 (doc 77): the dual-mesh proxy comes from BP_TheatreCharacter ('VisibleManny', doc 77c); the spike only reads it
	// -----------------------------------------------------------------------------------------------------------------

	/**
	 * The mesh every "the character" measurement reads (pelvis / bones / feet / hands, S1V-P2, the P7 capture): the proxy's
	 * VISIBLE mesh - 'VisibleManny' on a dual-mesh proxy, the single SkelComp otherwise. Warp, montage, root motion and
	 * anim-instance reads stay on the SIM mesh (GetSkeletalMesh() == GetSimMesh()).
	 */
	static USkeletalMeshComponent* MeasureMesh(ATheatreCharacterProxy* Actor)
	{
		return Actor ? Actor->GetVisibleMesh() : nullptr;
	}

	static FString TickText(const USkeletalMeshComponent* C)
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
		return FString::Printf(TEXT("tick group %s, enabled %d, prerequisites [%s ]"),
			E ? *E->GetNameStringByValue(static_cast<int64>(C->PrimaryComponentTick.TickGroup.GetValue())) : TEXT("?"),
			C->IsComponentTickEnabled() ? 1 : 0, *Pre);
	}

	/** Bone NAMES in ORDER: the stage's generated mesh (= USD Skeleton joint order, asserted in Calibrate) vs a candidate. */
	static FString CompareBoneOrder(const FReferenceSkeleton& Stage, const FReferenceSkeleton& Mesh)
	{
		const int32 NS = Stage.GetNum(), NM = Mesh.GetNum();
		int32 FirstDiff = INDEX_NONE;
		for (int32 I = 0; I < FMath::Min(NS, NM) && FirstDiff == INDEX_NONE; ++I)
		{
			FirstDiff = Stage.GetBoneName(I) != Mesh.GetBoneName(I) ? I : INDEX_NONE;
		}
		if (FirstDiff == INDEX_NONE && NS != NM)
		{
			FirstDiff = FMath::Min(NS, NM);
		}
		int32 StageOnly = 0, MeshOnly = 0;
		for (int32 I = 0; I < NS; ++I)
		{
			StageOnly += Mesh.FindBoneIndex(Stage.GetBoneName(I)) == INDEX_NONE ? 1 : 0;
		}
		for (int32 I = 0; I < NM; ++I)
		{
			MeshOnly += Stage.FindBoneIndex(Mesh.GetBoneName(I)) == INDEX_NONE ? 1 : 0;
		}
		if (FirstDiff == INDEX_NONE)
		{
			return FString::Printf(TEXT("IDENTICAL names + order (%d bones)"), NS);
		}
		return FString::Printf(TEXT("%d vs %d bones; order diverges at %d ('%s' vs '%s'); %d stage bone(s) absent from it, %d of its bones absent from the stage"),
			NS, NM, FirstDiff, FirstDiff < NS ? *Stage.GetBoneName(FirstDiff).ToString() : TEXT("-"), FirstDiff < NM ? *Mesh.GetBoneName(FirstDiff).ToString() : TEXT("-"),
			StageOnly, MeshOnly);
	}

	/** RIG at spawn (dual-mesh proxy): both meshes + skeletons, anim classes (and post-process instances), the tag, tick order, visibility. */
	static void LogRig(ATheatreCharacterProxy* Actor, const TCHAR* Label)
	{
		const USkeletalMeshComponent* Sim = Actor->GetSimMesh();
		const USkeletalMeshComponent* Vis = Actor->GetVisibleMesh();
		const UEnum* Vbato = StaticEnum<EVisibilityBasedAnimTickOption>();
		auto MeshText = [Vbato](const USkeletalMeshComponent* C)
		{
			const USkeletalMesh* M = C ? C->GetSkeletalMeshAsset() : nullptr;
#if WITH_EDITOR
			const int32 UpdateInEditor = C && C->GetUpdateAnimationInEditor() ? 1 : 0;
#else
			const int32 UpdateInEditor = -1;
#endif
			return FString::Printf(TEXT("%s: mesh %s (skeleton %s, %d bones) anim %s (instance %s) post-process %s | visible %d hiddenInGame %d VisibilityBasedAnimTickOption %s URO %d forcedLOD %d updateInEditor %d | attach parent %s rel T=%s R=%s | world %s"),
				*GetNameSafe(C), *GetPathNameSafe(M), *GetPathNameSafe(M ? M->GetSkeleton() : nullptr), M ? M->GetRefSkeleton().GetNum() : 0,
				*GetNameSafe(C ? C->AnimClass.Get() : nullptr), *GetNameSafe(C ? C->GetAnimInstance() : nullptr), *GetNameSafe(C ? C->GetPostProcessInstance() : nullptr),
				C && C->IsVisible() ? 1 : 0, C && C->bHiddenInGame ? 1 : 0,
				C && Vbato ? *Vbato->GetNameStringByValue(static_cast<int64>(C->VisibilityBasedAnimTickOption)) : TEXT("?"),
				C && C->ShouldUseUpdateRateOptimizations() ? 1 : 0, C ? C->GetForcedLOD() : -1, UpdateInEditor,
				*GetNameSafe(C ? C->GetAttachParent() : nullptr), C ? *V3(C->GetRelativeLocation()) : TEXT("-"), C ? *C->GetRelativeRotation().ToCompactString() : TEXT("-"),
				C ? *C->GetComponentTransform().ToHumanReadableString() : TEXT("-"));
		};
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("RIG [%s] dual-mesh proxy SIM (montages, MotionWarping, warp adapter mesh %s, root motion) %s"), Label,
			*GetNameSafe(G.Adapter.IsValid() ? G.Adapter->GetMesh() : nullptr), *MeshText(Sim));
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("RIG [%s] dual-mesh proxy VISIBLE (measured + captured) %s | component tags [%s] | retargeter preloaded before spawn: %s"), Label, *MeshText(Vis),
			Vis ? *FString::JoinBy(Vis->ComponentTags, TEXT(","), [](const FName& N) { return N.ToString(); }) : TEXT(""), *GetPathNameSafe(G.RigRetargeter.Get()));
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("RIG [%s] tick order: driver %s | SIM %s | VISIBLE %s -> per fixed step: driver -> sim mesh (tick + parallel eval + game-thread completion/buffer flip) -> visible mesh (PreUpdate copies the sim's THIS-step component-space pose, retargets) -> OnWorldPostActorTick consumer"),
			Label, *GetNameSafe(Actor->GetNavDriver()), *TickText(Sim), *TickText(Vis));
	}

	/**
	 * Run A, dual-mesh proxy (reads only): every stage /chr/ skeletal mesh (the ground-trace ignore list) vs the proxy's
	 * VISIBLE mesh asset, bone NAMES in ORDER - the capture lands on the stage skeleton only if they match.
	 */
	static void LogStageMatch(const USkeletalMesh* VisAsset)
	{
		AUsdStageActor* StageActor = nullptr;
		if (UWorld* World = G.World.Get())
		{
			for (TActorIterator<AUsdStageActor> It(World); It; ++It)
			{
				StageActor = *It;
				break;
			}
		}
		int32 Seen = 0;
		for (const TWeakObjectPtr<UPrimitiveComponent>& W : G.GroundIgnored)
		{
			const USkeletalMeshComponent* StageSkel = Cast<USkeletalMeshComponent>(W.Get());
			const USkeletalMesh* StageMesh = StageSkel ? StageSkel->GetSkeletalMeshAsset() : nullptr;
			if (!StageMesh || !VisAsset)
			{
				continue;
			}
			++Seen;
			const FString Prim = StageActor ? StageActor->GetSourcePrimPath(StageSkel) : FString();
			const bool bSlot = !G.Cfg.P7Slot.IsEmpty() && (Prim == G.Cfg.P7Slot || Prim.StartsWith(G.Cfg.P7Slot + TEXT("/")));
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("  RIG STAGE MATCH %s (prim %s, mesh %s, skeleton %s)%s: vs the proxy's visible %s -> %s"),
				*StageSkel->GetName(), *Prim, *StageMesh->GetName(), *GetNameSafe(StageMesh->GetSkeleton()), bSlot ? TEXT(" [the p7slot]") : TEXT(""),
				*VisAsset->GetName(), *CompareBoneOrder(StageMesh->GetRefSkeleton(), VisAsset->GetRefSkeleton()));
		}
		if (Seen == 0)
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  RIG STAGE MATCH: no stage /chr/ skeletal mesh found (or no visible mesh asset) - the visible mesh is unverified against the stage."));
		}
	}

	static bool SpawnRun()
	{
		UWorld* World = G.World.Get();
		if (!World)
		{
			G.PendingAbort = TEXT("the editor world went away");
			return false;
		}
		const TCHAR* Label = G.RunIndex == 0 ? TEXT("A") : TEXT("B");

		// Seeded per spawn, as every spike and the baker do (the ABP's chooser RNG on workers is out of reach - D14).
		FMath::RandInit(0x7EA7);
		FMath::SRandInit(0x7EA7);

		FProxySpawnParams Spawn;
		Spawn.StartFeet = G.Cfg.StartFeet;
		Spawn.Rotation = (G.Cfg.GoalFeet - G.Cfg.StartFeet).GetSafeNormal2D().Rotation();
		// entry=approach walks at the clip's own walk-in speed, so the hand-off joins two walks of the same speed.
		Spawn.SpeedCmS = G.Cfg.Entry == EEntry::Approach ? static_cast<float>(G.Clip.WalkSpeedCmS) : G.Cfg.SpeedCmS;
		Spawn.GroundIgnored = G.GroundIgnored;
		// The retargeter, resident BEFORE the spawn builds the visible mesh's ABP_GenericRetarget instance (its async LoadAsset
		// then completes at once - the old rig=dual's condition). Same function as the spawn: no GC window in between.
		// Harmless on a single-mesh proxy (nothing uses it).
		G.RigRetargeter = LoadObject<UObject>(nullptr, GRetargeterPath);
		const bool bPrevAllowScript = GAllowActorScriptExecutionInEditor;
		GAllowActorScriptExecutionInEditor = true;
		FString Error;
		ATheatreCharacterProxy* Actor = SpawnConfiguredProxy(World, Spawn, Error);
		GAllowActorScriptExecutionInEditor = bPrevAllowScript;
		if (!Actor)
		{
			G.PendingAbort = FString::Printf(TEXT("[%s] proxy %s"), Label, *Error);
			return false;
		}
		G.Actor = Actor;

		// P2: the rig is the Blueprint's. Everything that keyed on rig=dual keys on this.
		G.bProxyDual = Actor->HasDualRig();
		if (G.bProxyDual)
		{
			// The UEFN sim mesh carries 'attach'; the engine resolves it natively. The S1-V-attach compensation (attachsrc=anim)
			// would be a second offset on top of the engine's - refused when asked for explicitly, else resolved to none.
			if (G.Cfg.bAttachSrcGiven && G.Cfg.bAttachFromAnim)
			{
				G.PendingAbort = FString::Printf(TEXT("[%s] REFUSED: the proxy %s is dual-mesh (its UEFN sim mesh has 'attach'; the engine applies its own warp-point offset) - attachsrc=anim would compensate twice. Drop attachsrc=anim."),
					Label, *GetNameSafe(Actor->GetClass()));
				return false;
			}
			G.Cfg.bAttachFromAnim = false;
			if (!G.RigRetargeter.IsValid())
			{
				UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  [%s] the retargeter %s did not load - the visible mesh may stay in its T-pose (RIG STEP0 at step 0 decides)."), Label, GRetargeterPath);
			}
		}
		else if (G.RunIndex == 0)
		{
			UE_LOG(LogTheatreMontageSpike, Warning,
				TEXT("  [A] *** SINGLE-MESH PROXY *** %s has no 'VisibleManny' (BP_TheatreCharacter not yet on the doc 77c dual-mesh setup): the playback mesh %s %s 'attach'. %s Measurements read that one mesh; the RIG STEP0 probe, the dual CSV columns and the visible-mesh determinism gate do not run. Continuing."),
				*GetNameSafe(Actor->GetClass()), *GetPathNameSafe(Actor->GetSimMesh() ? Actor->GetSimMesh()->GetSkeletalMeshAsset() : nullptr),
				(Actor->GetSimMesh() && Actor->GetSimMesh()->GetBoneIndex(GAttachBone) != INDEX_NONE) ? TEXT("HAS") : TEXT("does NOT have"),
				IsTraversal(G.Cfg.Kind)
					? (G.Cfg.bAttachFromAnim ? TEXT("The vault falls back to the S1-V-attach compensation (attachsrc=anim) when the bone is missing.") : TEXT("attachsrc=none: with the bone missing the ROOT is warped onto each target."))
					: TEXT("The bench keeps the root=target path (no seat-point fix)."));
		}

		USkeletalMeshComponent* Skel = Actor->GetSkeletalMesh();
		UAnimInstance* Anim = Skel ? Skel->GetAnimInstance() : nullptr;
		if (!Anim)
		{
			G.PendingAbort = FString::Printf(TEXT("[%s] the proxy mesh has no anim instance"), Label);
			return false;
		}

		// ROOT-MOTION MODE. Montage root motion is extracted under RootMotionFromMontagesOnly and RootMotionFromEverything
		// (AnimInstance.cpp:2293-2305). Either is left alone - switching would change how the LOCOMOTION graph is
		// evaluated (AnimInstance.h:446) and the walk would stop being the production walk. Only a mode that extracts
		// no montage root motion is switched, for the whole run, and that is shouted.
		const int32 Original = ReadRootMotionMode(Anim);
		if (Original != ERootMotionMode::RootMotionFromMontagesOnly && Original != ERootMotionMode::RootMotionFromEverything)
		{
			Anim->SetRootMotionMode(ERootMotionMode::RootMotionFromMontagesOnly);
			UE_LOG(LogTheatreMontageSpike, Warning,
				TEXT("  [%s] ABP RootMotionMode was %d (no montage root motion extracted) -> set RootMotionFromMontagesOnly for the WHOLE run. The walk's graph root lock now differs from a production bake."),
				Label, Original);
		}
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("  [%s] spawned %s (%s) anim=%s RootMotionMode=%d (0 NoExtraction, 1 Ignore, 2 Everything, 3 MontagesOnly) URO=%d meshRel T=%s R=%s"),
			Label, *Actor->GetName(), *GetNameSafe(Actor->GetClass()), *GetNameSafe(Anim->GetClass()),
			ReadRootMotionMode(Anim), Skel->ShouldUseUpdateRateOptimizations() ? 1 : 0,
			*V3(Skel->GetRelativeLocation()), *Skel->GetRelativeRotation().ToCompactString());

		// THE WARP ADAPTER. Created for every mode so control/kinematic/live see the same component state; only warped
		// runs push through it. An adapter set by the BP child would be replaced - logged.
		UMotionWarpingComponent* MW = Actor->FindComponentByClass<UMotionWarpingComponent>();
		if (!MW)
		{
			if (G.Cfg.bWarp)
			{
				G.PendingAbort = FString::Printf(TEXT("[%s] the proxy has no UMotionWarpingComponent - a warped run cannot run"), Label);
				return false;
			}
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  [%s] no UMotionWarpingComponent on the proxy."), Label);
		}
		else
		{
			if (UMotionWarpingBaseAdapter* Existing = MW->GetOwnerAdapter())
			{
				UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  [%s] the MotionWarping component already had an adapter (%s) - replaced by the spike's."),
					Label, *GetNameSafe(Existing->GetClass()));
			}
			UTheatreMontageSpikeWarpAdapter* Adapter = MW->CreateOwnerAdapter<UTheatreMontageSpikeWarpAdapter>();
			Adapter->SetProxy(Actor);
			G.Adapter = Adapter;
			if (G.Into.bWindowOnlyInSegments && !MW->bSearchForWindowsInAnimsWithinMontages)
			{
				// UpdateWithContext only scans the segments' sequences when this is set (MotionWarpingComponent.cpp:463).
				MW->bSearchForWindowsInAnimsWithinMontages = true;
				UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  [%s] into's warp window lives on a SEGMENT sequence, not the montage: bSearchForWindowsInAnimsWithinMontages set true on this proxy."), Label);
			}
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("  [%s] warp adapter bound=%d bSearchForWindowsInAnimsWithinMontages=%d"),
				Label, Adapter->IsBound() ? 1 : 0, MW->bSearchForWindowsInAnimsWithinMontages ? 1 : 0);
		}
		if (G.bProxyDual)
		{
			LogRig(Actor, Label);
		}
		// The measured / captured mesh: the proxy's VISIBLE mesh (dual: VisibleManny; single-mesh: Skel itself).
		USkeletalMeshComponent* Meas = MeasureMesh(Actor);
		if (G.bProxyDual && G.RunIndex == 0)
		{
			LogStageMatch(Meas->GetSkeletalMeshAsset());
		}

		if (G.bP7)
		{
			// LOD 0 for the whole run (both runs, so A and B stay comparable): at LOD > 0 bones outside the LOD's required
			// set are not evaluated, and the read-back compares every mapped bone. ReadbackSpike.Record does the same.
			Skel->SetForcedLOD(1);
			if (Meas != Skel)
			{
				Meas->SetForcedLOD(1);
			}
			if (G.RunIndex == 0)
			{
				// The CAPTURED + RECORDED mesh = GetVisibleMesh() (dual: VisibleManny - what a bake writes, on the stage's
				// skeleton). P3: BeginExternalRecord calibrated against the class's VisibleManny SCS template on a dual class
				// (ResolveCaptureSource), and the commit refuses a different RecordedMesh - so this must be the visible asset.
				G.P7Mesh = Meas->GetSkeletalMeshAsset();
				UE_LOG(LogTheatreMontageSpike, Log, TEXT("  [A] P7 capture + recorded mesh: %s on %s (%s)"), *GetPathNameSafe(G.P7Mesh.Get()), *Meas->GetName(),
					G.bProxyDual ? TEXT("dual-mesh proxy: the VISIBLE mesh") : TEXT("single-mesh proxy: its only mesh"));
			}
		}
		if (G.RunIndex == 0 && G.Cfg.Kind == EKind::Bench)
		{
			ComputeSeatHeight(Anim);
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("  seat: %s"), *G.SeatHow);
			ComputePoseNumbers(Anim);
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("  [A] ABP before the first world tick:%s"), *DescribeAbpVars(Skel));
		}
		if (IsTraversal(G.Cfg.Kind))
		{
			if (G.RunIndex == 0)
			{
				FString VError;
				if (!ComputeVaultRootTargets(G.Adapter.Get(), Skel, VError))
				{
					G.PendingAbort = FString::Printf(TEXT("[A] %s"), *VError);
					return false;
				}
				G.bAttachOnMesh = Skel->GetBoneIndex(GAttachBone) != INDEX_NONE; // S1-V-instr: CSV attach_* columns
				for (int32 F = 0; F < GNumFeet; ++F)
				{
					G.bFeetValid[F] = Meas->GetBoneIndex(FName(GFeetBones[F])) != INDEX_NONE;
					if (!G.bFeetValid[F])
					{
						UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  VAULT: feet bone '%s' is not on the mesh - S1V-P2 ignores it."), GFeetBones[F]);
					}
				}
				const double HandoffCm = G.Clip.DispToWarpEndCm;
				const double ToAnchor = FVector::Dist2D(G.Cfg.StartFeet, G.ApproachAnchor);
				if (G.Cfg.Entry == EEntry::Standing)
				{
					// The stop mark: the FrontLedge ROOT target minus the clip's whole [0, FrontLedge end] displacement, on the leg.
					G.StopMark = G.ApproachAnchor - G.LegDir * HandoffCm;
					G.StopMark.Z = G.GroundZ;
					if (FVector::Dist2D(G.Cfg.StartFeet, G.StopMark) < 50.0 || HandoffCm >= ToAnchor)
					{
						G.PendingAbort = FString::Printf(TEXT("[A] vault entry=standing: the stop mark %s is %.1f cm from x0 along the leg (need >= 50) - move the box further (boxat=)."),
							*V3(G.StopMark), FVector::Dist2D(G.Cfg.StartFeet, G.StopMark));
						return false;
					}
					UE_LOG(LogTheatreMontageSpike, Log, TEXT("  VAULT STANDING: stop mark %s = FrontLedge root target - %.2f cm along the leg; the vault starts at pos 0."), *V3(G.StopMark), HandoffCm);
				}
				else
				{
					const double WalkUp = ToAnchor - HandoffCm;
					if (G.Clip.WalkSpeedCmS < GVaultMinEntrySpeedCmS || WalkUp <= 0.0)
					{
						G.PendingAbort = FString::Printf(TEXT("[A] vault entry=approach: x0 is %.1f cm from the FrontLedge root target, the hand-off distance is %.1f cm, the clip's entry speed %.1f cm/s (needs >= %.0f; a standing-start clip needs entry=standing) - move the box further (boxat=) or use entry=standing."),
							ToAnchor, HandoffCm, G.Clip.WalkSpeedCmS, GVaultMinEntrySpeedCmS);
						return false;
					}
					UE_LOG(LogTheatreMontageSpike, Log, TEXT("  VAULT APPROACH: hand-off at %.2f cm 2D from the FrontLedge ROOT target %s (the ledge itself %.2f cm further), after %.2f cm of walk-up from x0 at the clip's entry speed %.2f cm/s%s."),
						HandoffCm, *V3(G.ApproachAnchor), FVector::Dist2D(G.ApproachAnchor, G.BoxCentre - G.LegDir * (0.5 * G.Cfg.BoxDepthCm)), WalkUp, G.Clip.WalkSpeedCmS,
						WalkUp < 100.0 ? TEXT("  <-- under 100 cm: the driver may not reach the entry speed") : TEXT(""));
				}
				// The whole sequence must stay on the clear leg: box far edge + the clip's travel past it + the reclaim walk.
				const double ClipAfterCm = FMath::Max(0.0, G.Into.OfflineFull.GetTranslation() | G.Clip.ApproachDirLocal) - HandoffCm;
				const double PlannedEnd = ToAnchor + ClipAfterCm + G.Cfg.AwayCm;
				const double LegCm = FVector::Dist2D(G.Cfg.StartFeet, G.Cfg.GoalFeet);
				if (G.Cfg.Kind == EKind::Climb)
				{
					// S1-C: the clip must END on the top (the warp only moves the ledge contact; the clip's travel past it is its
					// own). Unwarped estimate: x0 -> FrontLedge root target + the clip's 2D travel after the hand-off point. Off the
					// far edge = the character would end in the air past the box: refuse. Inside the margin = warn.
					const double FrontEdge = G.Cfg.BoxAtCm - 0.5 * G.Cfg.BoxDepthCm, FarEdge = G.Cfg.BoxAtCm + 0.5 * G.Cfg.BoxDepthCm;
					// EARLY STOP (2026-10-12; was held since 10-10). The clip rarely plays to its end: GASP's stopper
					// (BP_NotifyState_MontageBlendOut) stops it once its notify window starts - the descent hook skips it only while the
					// root is airborne, and on the top it is grounded (the 1 m walk mantle: 3.8 s clip, 747 cm of travel, stopped at pos
					// 1.68). Else the montage's own auto blend-out. Model the root's travel up to THAT position; keep the full-clip
					// figure as a warning, since a stopper whose Blueprint condition does not fire would let the clip run on.
					float StopPos = G.Into.Length - G.Into.AutoBlendOutLead;
					FString StopWhy = FString::Printf(TEXT("its own auto blend-out at pos %.4f"), StopPos);
					if (const UAnimMontage* IntoM = G.Into.Montage.Get())
					{
						for (const FAnimNotifyEvent& Ev : IntoM->Notifies)
						{
							if (Ev.NotifyStateClass && Ev.NotifyStateClass->GetClass()->GetName() == GDescentStopperClass && Ev.GetTriggerTime() < StopPos)
							{
								StopPos = Ev.GetTriggerTime();
								StopWhy = FString::Printf(TEXT("%s's window start at pos %.4f"), GDescentStopperClass, StopPos);
							}
						}
					}
					const double FullEnd = ToAnchor + ClipAfterCm;
					const double StopAfterCm = FMath::Max(0.0, OfflineRm(G.Into, 0.0f, StopPos).GetTranslation() | G.Clip.ApproachDirLocal) - HandoffCm;
					const double ClipEnd = ToAnchor + StopAfterCm;
					UE_LOG(LogTheatreMontageSpike, Log, TEXT("  CLIMB TOP: the clip stops at %s -> ends ~%.1f cm along the leg (x0 -> FrontLedge root target %.1f + the clip's travel after it up to the stop %.1f) = %.1f cm onto the top [%.1f, %.1f] (%.1f cm short of the far edge; margin %.0f); played to its END it would reach %.1f cm; clip root rise over its length %+.2f cm vs box %.1f cm; the reclaim walk (away %.0f) is shortened at RECLAIM to stay >= %.0f cm from the far edge."),
						*StopWhy, ClipEnd, ToAnchor, StopAfterCm, ClipEnd - FrontEdge, FrontEdge, FarEdge, FarEdge - ClipEnd, GClimbEdgeMarginCm, FullEnd,
						G.Into.OfflineFull.GetTranslation().Z, G.Cfg.BoxHeightCm, G.Cfg.AwayCm, GClimbEdgeMarginCm);
					if (FullEnd >= FarEdge && ClipEnd < FarEdge)
					{
						UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  CLIMB TOP: this box relies on the early stop - played to its end the clip would pass the far edge (%.1f >= %.1f). RECLAIM's stop position below must read ~%.4f."),
							FullEnd, FarEdge, StopPos);
					}
					if (ClipEnd >= FarEdge)
					{
						G.PendingAbort = FString::Printf(TEXT("[A] climb: the clip ends ~%.1f cm along the leg, PAST the box's far edge %.1f - it would finish in the air beyond the top. Increase boxd= (or move boxat=)."), ClipEnd, FarEdge);
						return false;
					}
					if (ClipEnd <= FrontEdge || FarEdge - ClipEnd < GClimbEdgeMarginCm)
					{
						UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  CLIMB TOP: the clip's end is %s - check S1C-P2/P3."),
							ClipEnd <= FrontEdge ? TEXT("NOT past the front edge (the root never gets over the top?)") : TEXT("inside the far-edge margin (the agent radius overhangs the edge)"));
					}
				}
				else
				{
					UE_LOG(LogTheatreMontageSpike, Log, TEXT("  VAULT LEG: planned end of the reclaim walk ~%.1f cm along the leg (x0 -> FrontLedge root target %.1f + the clip's travel after it %.1f + away %.1f) vs x0 -> x1 %.1f cm%s"),
						PlannedEnd, ToAnchor, ClipAfterCm, G.Cfg.AwayCm, LegCm, PlannedEnd > LegCm ? TEXT("  <-- BEYOND x1: the reclaim walk may leave the clear leg") : TEXT(""));
				}
				UE_LOG(LogTheatreMontageSpike, Log, TEXT("  [A] ABP before the first world tick:%s"), *DescribeAbpVars(Skel));
			}
			SpawnVaultBox(World);
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("  [%s] %s BOX %s (collision %s, affects navigation 0)"), Label, G.Cfg.Kind == EKind::Climb ? TEXT("CLIMB") : TEXT("VAULT"),
				G.Box.IsValid() ? *G.Box->GetName() : TEXT("<none>"), G.Box.IsValid() ? TEXT("BlockAll") : TEXT("-"));
			if (G.Cfg.Kind == EKind::Climb)
			{
				FString CError;
				if (!AttachClimbBoxToStage(World, CError))
				{
					G.PendingAbort = FString::Printf(TEXT("[%s] climb: %s"), Label, *CError);
					return false;
				}
			}
		}

		// Per-run state.
		G.Phase = EPhase::PreRoll;
		UninstallDescentHook();       // P4: a no-op after DestroyRunActors; never drop a wrapped stopper
		G.Descent = FSpike::FDescent();
		G.WorldTicks = 0;
		G.PhaseStartStep = 0;
		G.StillSteps = 0;
		G.PathGoal = G.Cfg.Entry == EEntry::Standing ? G.StopMark : G.Cfg.GoalFeet;
		G.LiveSrc = nullptr;
		G.KinSrc = nullptr;
		G.KinFirstStep = 0;
		G.KinStartPos = 0.0f;
		G.bDriverZeroed = false;
		G.Foreground = nullptr;
		G.OpenNotify.Reset();
		G.PawnSig.Reset();
		G.DiscardedSteps = 0;
		G.DiscardedCm = 0.0;
		G.bRunDone = false;
		G.RunWallStart = FPlatformTime::Seconds();
		G.LastTickWall = G.RunWallStart;
		FRunData& R = G.Runs[G.RunIndex];
		R = FRunData();
		R.OffDt = FOffDtCounter(static_cast<float>(G.Dt));
		return true;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Per-step logic
	// -----------------------------------------------------------------------------------------------------------------

	/** TheatreGenAnimBakeSpike's goal approach, verbatim in behaviour (the group drive's goal case). Every PATH/STANDING step. */
	static void ApplyGoalApproach(ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver, const FVector& Goal)
	{
		const float Override = ReadCVarFloat(TEXT("Theatre.Nav.Group.MarkApproachDecelCmS2"), -1.0f);
		const float DecelCmS2 = FMath::Max(1.0f, Override > 0.0f ? Override : Driver->GetGaitStopDecelCmS2());
		Driver->SetApproachStop(Goal, DecelCmS2, /*InArrivalCm=*/0.0f, static_cast<float>(GGoalCrawlCmS));
		Driver->SetApproachSpeedLimitCmS(Driver->GetApproachStopSpeedCap(FVector::Dist2D(Actor->GetActorLocation(), Goal)));
	}

	static void EnterPhase(EPhase P, int32 Step)
	{
		G.Phase = P;
		G.PhaseStartStep = Step;
		G.StillSteps = 0;
	}

	/** The incoming montage's own blend-in, as Montage_Play builds it (AnimInstance.cpp:2837-2843) - used for BOTH sides of a crossfade. */
	static FMontageBlendSettings IncomingBlend(const UAnimMontage* M)
	{
		FMontageBlendSettings S;
		S.Blend = FAlphaBlendArgs(M->BlendIn);
		S.BlendMode = M->BlendModeIn;
		S.BlendProfile = M->BlendProfileIn;
		return S;
	}

	/** Montage_PlayWithBlendSettings + the bookkeeping every chain step shares. StartPos in montage time. */
	static bool PlayMontage(UAnimInstance* Anim, const FMontageInfo& M, int32 Step, float StartPos)
	{
		FMontageBlendSettings S = IncomingBlend(M.Montage.Get());
		const bool bFirst = &M == &G.Into;
		if (bFirst && G.Cfg.BlendInOverride.IsSet())
		{
			// blendin= (SP1b fix-up 2): only the FIRST montage's blend-in from the locomotion graph; the chain's crossfades
			// keep the incoming asset's own blend.
			S.Blend.BlendTime = static_cast<float>(G.Cfg.BlendInOverride.GetValue());
		}
		if (bFirst)
		{
			G.Runs[G.RunIndex].FirstBlendIn = S.Blend.BlendTime;
		}
		if (Anim->Montage_PlayWithBlendSettings(M.Montage.Get(), S, 1.0f, EMontagePlayReturnType::MontageLength, StartPos, /*bStopAllMontages=*/true) <= 0.0f)
		{
			G.PendingAbort = FString::Printf(TEXT("Montage_PlayWithBlendSettings(%s) refused (wrong skeleton / no valid slot?)"), *M.Name);
			return false;
		}
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("  PLAY %s @ step %d from pos %.4f: blend %.3fs%s option %d mode %d profile %s (any outgoing montage is stopped with these SAME settings)"),
			*M.Name, Step, StartPos, S.Blend.BlendTime, (bFirst && G.Cfg.BlendInOverride.IsSet()) ? TEXT(" (blendin= override)") : TEXT(""),
			static_cast<int32>(S.Blend.BlendOption), static_cast<int32>(S.BlendMode), *GetNameSafe(S.BlendProfile.Get()));
		G.Foreground = M.Montage.Get();
		if (M.bHasRootMotion)
		{
			G.KinSrc = &M;
			G.KinFirstStep = Step + 1;
			G.KinStartPos = StartPos;
			InstallDescentHook(M); // P4: only if this montage carries GASP's stopper
		}
		return true;
	}

	/** Which foot is planted: the slower of the two (world speed), with heights over the floor. */
	static FString PlantedText(double LZ, double LV, double RZ, double RV)
	{
		return FString::Printf(TEXT("planted=%s (foot_l z %.1f cm v %.1f cm/s, foot_r z %.1f cm v %.1f cm/s)"), LV < RV ? TEXT("L") : TEXT("R"), LZ, LV, RZ, RV);
	}

	/** S1 SP1b foot-phase INFO line at the hand-off (not gated). Live: this step's pose vs the previous recorded step. */
	static void LogFootPhase(const UAnimInstance* Anim, const USkeletalMeshComponent* Skel, const FRunData& R, int32 Step, float StartPos)
	{
		static const FName FootL(TEXT("foot_l")), FootR(TEXT("foot_r"));
		FString Live = TEXT("no previous step recorded");
		bool bLiveR = false;
		if (R.Steps.Num() > 0)
		{
			const FStepRec& Prev = R.Steps.Last();
			const FVector L = Skel->GetSocketLocation(FootL), Rr = Skel->GetSocketLocation(FootR);
			const FVector LP = Prev.MeasWorld.TransformPosition(Prev.Cs[4]), RP = Prev.MeasWorld.TransformPosition(Prev.Cs[5]);
			const double Floor = Skel->GetComponentLocation().Z;
			const double LV = FVector::Dist(L, LP) / G.Dt, RV = FVector::Dist(Rr, RP) / G.Dt;
			bLiveR = RV <= LV;
			Live = PlantedText(L.Z - Floor, LV, Rr.Z - Floor, RV);
		}
		const float T1 = StartPos + static_cast<float>(G.Dt);
		const FVector CL0 = ClipBoneInFrame(Anim, G.Into, StartPos, StartPos, FootL), CL1 = ClipBoneInFrame(Anim, G.Into, StartPos, T1, FootL);
		const FVector CR0 = ClipBoneInFrame(Anim, G.Into, StartPos, StartPos, FootR), CR1 = ClipBoneInFrame(Anim, G.Into, StartPos, T1, FootR);
		const double CLV = FVector::Dist(CL1, CL0) / G.Dt, CRV = FVector::Dist(CR1, CR0) / G.Dt;
		const bool bClipR = CRV <= CLV;
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("  FOOT PHASE (INFO, not gated) at hand-off step %d: live %s | into @pos %.4f %s | asset name says F_Rfoot -> clip planted foot %s, live %s the clip"),
			Step, *Live, StartPos, *PlantedText(CL0.Z, CLV, CR0.Z, CRV), bClipR ? TEXT("R (agrees with the name)") : TEXT("L (DIFFERS from the name)"),
			R.Steps.Num() == 0 ? TEXT("n/a vs") : (bLiveR == bClipR ? TEXT("MATCHES") : TEXT("MISMATCHES")));
	}

	/** S1-V hand-off: same driver release as the bench, every vault warp target set from the box, play from pos 0. */
	static bool StartVault(ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver, USkeletalMeshComponent* Skel, UAnimInstance* Anim, int32 Step)
	{
		FRunData& R = G.Runs[G.RunIndex];
		const FMontageInfo& M = G.Into;
		R.IntoStartMesh = Skel->GetComponentTransform();
		R.IntoStartYaw = Actor->GetActorRotation().Yaw;
		R.IntoStartPos = 0.0f;

		Driver->ClearApproachStop();
		Driver->ClearApproachSpeedLimit();
		Driver->SetComponentTickEnabled(false);

		const FSpike::FVaultTarget* FL = G.VTargets.FindByPredicate([](const FSpike::FVaultTarget& T) { return T.Name == GFrontLedge; });
		R.WarpTargetLoc = FL->RootTarget.GetLocation();
		R.WarpTargetYaw = YawOf(FL->RootTarget.GetRotation());
		const FTransform Unwarped = OfflineRm(M, 0.0f, M.WindowEnd) * R.IntoStartMesh;
		const double UnwarpedActorYaw = FRotator::NormalizeAxis(YawOf(Unwarped.GetRotation()) - Skel->GetRelativeRotation().Yaw);
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("  VAULT @ step %d (entry=%s, %s from pos 0): root %s yaw %.3f, ground speed %.2f vs clip entry %.2f cm/s | 2D to the FrontLedge root target %.3f cm vs clip displacement %.3f (residual %.3f) | unwarped root at the FrontLedge window end %.4f would be %s yaw %.3f -> the warp absorbs %.2f cm 2D, dz %.2f, %.3f deg"),
			Step, EntryName(G.Cfg.Entry), *M.Name, *V3(R.IntoStartMesh.GetLocation()), R.IntoStartYaw, Driver->GetGroundSpeedCmS(), G.Clip.WalkSpeedCmS,
			FVector::Dist2D(R.IntoStartMesh.GetLocation(), R.WarpTargetLoc), G.Clip.DispToWarpEndCm, FVector::Dist2D(R.IntoStartMesh.GetLocation(), R.WarpTargetLoc) - G.Clip.DispToWarpEndCm,
			M.WindowEnd, *V3(Unwarped.GetLocation()), UnwarpedActorYaw, FVector::Dist2D(Unwarped.GetLocation(), R.WarpTargetLoc), R.WarpTargetLoc.Z - Unwarped.GetLocation().Z,
			AbsYawDelta(UnwarpedActorYaw, R.WarpTargetYaw));
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("  VAULT PATH CHECK: before the hand-off the root stayed within %.3f cm of the x0 -> x1 line and %.3f cm of z0 (straight walk INTO the box %s)"),
			R.PathMaxLateralCm, R.PathMaxDz, R.PathMaxLateralCm <= GStraightLateralCm ? TEXT("CONFIRMED - no navmesh detour") : TEXT("NOT CONFIRMED - the walk drifted off the line"));
		if (G.RunIndex == 0)
		{
			// S1-V-instr A / B / E: logging only (offline evaluations + reads), before the montage is played.
			LogVaultAsset();
			LogVaultAttachAndAuthored(Anim, Skel, G.Adapter.Get());
		}

		if (G.Cfg.bWarp)
		{
			UMotionWarpingComponent* MW = Actor->FindComponentByClass<UMotionWarpingComponent>();
			if (!MW)
			{
				G.PendingAbort = TEXT("warped vault but the proxy has no UMotionWarpingComponent");
				return false;
			}
			TSet<FName> Done;
			for (const FSpike::FVaultTarget& T : G.VTargets)
			{
				if (!Done.Contains(T.Name))
				{
					Done.Add(T.Name);
					MW->AddOrUpdateWarpTargetFromTransform(T.Name, T.SentTarget); // == T.Target unless attachsrc=anim compensated
					UE_LOG(LogTheatreMontageSpike, Log, TEXT("  WARP TARGET '%s' = %s yaw %.3f (ledge target %s; path %s)"), *T.Name.ToString(), *V3(T.SentTarget.GetLocation()), YawOf(T.SentTarget.GetRotation()),
						*V3(T.Target.GetLocation()), *T.Path);
				}
			}
			R.bWarpTargetSet = true;
		}
		if (!PlayMontage(Anim, M, Step, 0.0f))
		{
			return false;
		}
		R.IntoPlayStep = Step;
		EnterPhase(EPhase::Into, Step);
		return true;
	}

	/**
	 * S1-V-mode bench fix, dual-mesh proxy only (single-mesh proxy: never called, G.bBenchAttach stays false = the root path, byte-identical).
	 * Into's first window warps the warp-point BONE (GASP bench: window 'SmartObject', bone 'attach' = the seat point); on the
	 * UEFN sim mesh the engine finds it (MotionWarpingComponent.cpp:209-213) and puts IT on the target, so the ROOT ends at
	 * offset * target. The offset is read exactly as VAULT ATTACH reads it (ComputeVaultRootTargets): the montage evaluated at
	 * the window END on its own skeleton, root motion NOT extracted, both transforms pre-multiplied by the adapter's
	 * mesh-rotation inverse (= MotionWarpingComponent.cpp:213-227). The engine utility's own answer is logged next to it.
	 */
	static void ComputeBenchAttach(const USkeletalMeshComponent* Skel, int32 Step)
	{
		G.bBenchAttach = false;
		const FMontageInfo& M = G.Into;
		const FWarpWindowInfo* W = M.Windows.FindByPredicate([&M](const FWarpWindowInfo& X) { return X.Target == M.WarpTargetName; });
		const UTheatreMontageSpikeWarpAdapter* Adapter = G.Adapter.Get();
		const UAnimInstance* AnimInst = Skel ? Skel->GetAnimInstance() : nullptr;
		FString Why;
		if (!W)
		{
			Why = FString::Printf(TEXT("no window targets '%s'"), *M.WarpTargetName.ToString());
		}
		else if (W->Provider != 2)
		{
			Why = FString::Printf(TEXT("window '%s' warp-point provider %d (not Bone)"), *W->Target.ToString(), W->Provider);
		}
		else if (!AnimInst || AnimInst->GetRequiredBones().GetPoseBoneIndexForBoneName(W->Bone) == INDEX_NONE)
		{
			Why = FString::Printf(TEXT("bone '%s' is NOT in the sim mesh's AnimInstance required bones - the engine warps the ROOT"), *W->Bone.ToString());
		}
		else if (!Adapter)
		{
			Why = TEXT("no warp adapter");
		}
		if (!Why.IsEmpty())
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  BENCH ATTACH dual @ step %d: %s -> seat box / S1-P3 keep the ROOT path."), Step, *Why);
			return;
		}
		USkeleton* AnimSkeleton = M.Montage->GetSkeleton();
		FTransform RootCs;
		TArray<FTransform> Cs;
		TArray<bool> Found;
		{
			FMemMark Mark(FMemStack::Get()); // see ComputeVaultRootTargets
			G.BenchEngineOffset = UMotionWarpingUtilities::CalculateRootTransformRelativeToWarpPointAtTime(*Adapter, M.Montage.Get(), W->End, W->Bone);
		}
		EvalOnSkeleton(M.Montage.Get(), AnimSkeleton, W->End, /*bExtractRootMotion=*/false, TArray<FName>{ W->Bone }, RootCs, Cs, Found);
		if (Found.Num() != 1 || !Found[0])
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  BENCH ATTACH dual @ step %d: bone '%s' not on the animation skeleton %s -> seat box / S1-P3 keep the ROOT path."),
				Step, *W->Bone.ToString(), *GetPathNameSafe(AnimSkeleton));
			return;
		}
		const FTransform Rinv(Adapter->GetBaseVisualRotationOffset().Inverse()); // MotionWarpingComponent.cpp:223
		G.BenchAnimOffset = (Rinv * RootCs).GetRelativeTransform(Rinv * Cs[0]);
		G.BenchPointRelRootCs = Cs[0].GetRelativeTransform(RootCs);
		G.BenchBone = W->Bone;
		G.BenchWindowEnd = W->End;
		G.bBenchIgnoreZ = W->bIgnoreZ;
		G.bBenchAttach = true;
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("  BENCH ATTACH dual @ step %d: window '%s' [%.4f, %.4f] warps bone '%s' (in the sim mesh's required bones) -> the engine puts the SEAT POINT on the target, not the root | anim offset (root rel. point, anim skeleton %s) T=%s yaw %.3f | engine utility offset T=%s yaw %.3f (diff %.4f cm) | point rel. root (CS) T=%s | translation %s%s"),
			Step, *W->Target.ToString(), W->Start, W->End, *W->Bone.ToString(), *GetPathNameSafe(AnimSkeleton),
			*V3(G.BenchAnimOffset.GetTranslation()), YawOf(G.BenchAnimOffset.GetRotation()),
			*V3(G.BenchEngineOffset.GetTranslation()), YawOf(G.BenchEngineOffset.GetRotation()),
			FVector::Dist(G.BenchAnimOffset.GetTranslation(), G.BenchEngineOffset.GetTranslation()), *V3(G.BenchPointRelRootCs.GetTranslation()),
			W->bWarpTranslation ? TEXT("warped") : TEXT("NOT warped"), W->bIgnoreZ ? TEXT(" (XY only: the root keeps the clip's Z)") : TEXT(" (XYZ)"));
	}

	/** PATH / STANDING -> MONTAGE: the hand-off from the driver. Runs in the post-tick of Step; the montage's first tick is Step+1. */
	static bool StartInto(ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver, USkeletalMeshComponent* Skel, UAnimInstance* Anim, int32 Step)
	{
		FRunData& R = G.Runs[G.RunIndex];
		const FMontageInfo& M = G.Into;

		if (IsTraversal(G.Cfg.Kind))
		{
			return StartVault(Actor, Driver, Skel, Anim, Step); // climb: the same hand-off, targets from the same box geometry
		}

		R.IntoStartMesh = Skel->GetComponentTransform();
		R.IntoStartYaw = Actor->GetActorRotation().Yaw;
		R.IntoStartPos = G.Cfg.Entry == EEntry::Standing ? static_cast<float>(G.Clip.TurnPos) : 0.0f;

		// The driver lets go: its tick is the only thing that writes the transform outside this consumer.
		Driver->ClearApproachStop();
		Driver->ClearApproachSpeedLimit();
		Driver->SetComponentTickEnabled(false);

		const FVector Fwd = Actor->GetActorForwardVector().GetSafeNormal2D();
		const FVector RootNow = R.IntoStartMesh.GetLocation();
		const float WindowEnd = M.WindowEnd >= 0.0f ? M.WindowEnd : M.Length;
		const FTransform OfflineToWindowEnd = OfflineRm(M, R.IntoStartPos, WindowEnd);
		const FTransform UnwarpedAtWindowEnd = OfflineToWindowEnd * R.IntoStartMesh;
		const double ClipYaw = YawOf(OfflineToWindowEnd.GetRotation());
		FString TargetHow;
		switch (G.Cfg.Entry)
		{
		case EEntry::Stop:
			// Run 1: the seat slot `ahead` cm in front of where the character stands, facing the clip's own end facing.
			R.WarpTargetLoc = RootNow + Fwd * G.Cfg.AheadCm;
			R.WarpTargetYaw = FRotator::NormalizeAxis(R.IntoStartYaw + ClipYaw);
			TargetHow = FString::Printf(TEXT("stop: seat %.1f cm ahead, facing = actor yaw + clip yaw [0, warp end]"), G.Cfg.AheadCm);
			break;
		case EEntry::Approach:
		{
			// The seat is x1. Facing: the clip's end facing, with the clip rotated so its walk-in direction lies along the
			// path (x0 -> x1): actor yaw that puts the clip's approach chord on the path, plus the clip's own yaw to the
			// warp end. The approach chord is in the mesh's component frame; the actor frame is Rel * component.
			const FVector PathDir = (G.Cfg.GoalFeet - G.Cfg.StartFeet).GetSafeNormal2D();
			const FVector ChordInActor = Skel->GetRelativeRotation().Quaternion().RotateVector(G.Clip.ApproachDirLocal);
			const double ApproachAngle = ChordInActor.Rotation().Yaw;
			const double AlignedYaw = PathDir.Rotation().Yaw - ApproachAngle;
			R.WarpTargetLoc = G.Cfg.GoalFeet;
			R.WarpTargetYaw = FRotator::NormalizeAxis(AlignedYaw + ClipYaw);
			TargetHow = FString::Printf(TEXT("approach: seat = x1; facing = path yaw %.3f - clip approach angle %.3f (chord vs actor forward) + clip yaw [0, warp end] %.3f; actor yaw now %.3f (%.3f deg off the aligned yaw); remaining 2D %.3f cm vs clip displacement %.3f cm (residual %.3f), ground speed %.2f vs walk-in %.2f cm/s"),
				PathDir.Rotation().Yaw, ApproachAngle, ClipYaw, R.IntoStartYaw, FMath::FindDeltaAngleDegrees(AlignedYaw, R.IntoStartYaw),
				R.HandoffRemainingCm, G.Clip.DispToWarpEndCm, R.HandoffRemainingCm - G.Clip.DispToWarpEndCm, R.HandoffSpeedCmS, G.Clip.WalkSpeedCmS);
			break;
		}
		case EEntry::Standing:
			R.WarpTargetLoc = G.Cfg.GoalFeet;
			R.WarpTargetYaw = FRotator::NormalizeAxis(R.IntoStartYaw + ClipYaw);
			TargetHow = FString::Printf(TEXT("standing: seat = x1; facing = actor yaw + clip yaw [turn %.4f, warp end] %.3f; stop mark %s, 2D to seat %.3f cm vs clip %.3f cm"),
				G.Clip.TurnPos, ClipYaw, *V3(G.StopMark), FVector::Dist2D(RootNow, G.Cfg.GoalFeet), G.Clip.DispTurnToWarpEndCm);
			break;
		}
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("  INTO @ step %d (entry=%s, from pos %.4f): root %s yaw %.3f | window [%.4f, %.4f] target '%s' | %s"),
			Step, EntryName(G.Cfg.Entry), R.IntoStartPos, *V3(RootNow), R.IntoStartYaw, M.WindowStart, M.WindowEnd, *M.WarpTargetName.ToString(), *TargetHow);
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("  INTO: unwarped root at the window end would be %s yaw %.3f -> the warp must absorb %.2f cm 2D (dz %.2f) and %.3f deg (run 1 squashed ~353 cm here)"),
			*V3(UnwarpedAtWindowEnd.GetLocation()), FRotator::NormalizeAxis(R.IntoStartYaw + ClipYaw),
			FVector::Dist2D(UnwarpedAtWindowEnd.GetLocation(), R.WarpTargetLoc), UnwarpedAtWindowEnd.GetLocation().Z - R.WarpTargetLoc.Z,
			AbsYawDelta(FRotator::NormalizeAxis(R.IntoStartYaw + ClipYaw), R.WarpTargetYaw));
		LogFootPhase(Anim, MeasureMesh(Actor), R, Step, R.IntoStartPos); // live side = the measured mesh (its Cs are recorded)
		if (G.Cfg.bWarp && M.FirstModClass.Contains(TEXT("PrecomputedWarp")) && M.FirstWindowEndExact > 0.0f)
		{
			// Predicted with the float the montage will report after its first 1/72 s step; the report repeats it with the
			// position the modifier actually got (S1 PW-FRAME line).
			const FPwFrameCheck P = PwFrameCheck(R.IntoStartPos + static_cast<float>(G.Dt) * M.Rate, M.FirstWindowEndExact);
			UE_LOG(LogTheatreMontageSpike, Log,
				TEXT("  PW-FRAME (predicted; COMPUTED BY THE SPIKE from the P0 rounding model, 1 + RoundToInt(...) at RootMotionModifier_PrecomputedWarp.cpp:196 - NOT read from the engine): start pos %.4f -> ActualStartTime %.6f, RoundedEndTime %.6f, NumFrames %d vs %d %s - the warp aligns its target with the clip pose at pos %.4f (window end %.4f)"),
				R.IntoStartPos, P.ActualStart, P.RoundedEnd, P.NumFrames, P.Expected,
				P.bDrop ? TEXT("SHORT BY A FRAME EVEN WITH ROUNDING - not float error; check the engine build carries P0") : TEXT("ok"), P.AlignedPos, M.FirstWindowEndExact);
		}

		if (G.Cfg.bWarp)
		{
			UMotionWarpingComponent* MW = Actor->FindComponentByClass<UMotionWarpingComponent>();
			if (!MW || M.WarpTargetName.IsNone() || M.WindowStart < 0.0f)
			{
				G.PendingAbort = TEXT("warped run but into has no MotionWarping window / warp target name (see the ASSET census above)");
				return false;
			}
			MW->AddOrUpdateWarpTargetFromTransform(M.WarpTargetName, FTransform(FRotator(0.0, R.WarpTargetYaw, 0.0), R.WarpTargetLoc));
			R.bWarpTargetSet = true;
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("  WARP TARGET '%s' = %s yaw %.3f"), *M.WarpTargetName.ToString(), *V3(R.WarpTargetLoc), R.WarpTargetYaw);
		}

		// S1-V-mode bench fix: dual-mesh proxy warped runs only; everything else keeps G.bBenchAttach = false (the root path).
		G.bBenchAttach = false;
		if (G.bProxyDual && G.Cfg.bWarp)
		{
			ComputeBenchAttach(Skel, Step);
		}

		// The seat box: cosmetic, NoCollision (the driver's ground probe and every P-measure ignore it).
		if (G.Cfg.bBox)
		{
			UWorld* World = G.World.Get();
			UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, GCubePath);
			// Where the pelvis sits: the seated root (warp target / unwarped clip) composed with the seated pose. With the
			// crossfade chain into is cut at its settle point, so the seated root is taken there.
			const float SeatedPos = (G.Cfg.Chain == EChain::Crossfade && G.Clip.SettlePos > 0.0) ? static_cast<float>(G.Clip.SettlePos) : M.Length;
			FTransform SeatedRootMesh = G.Cfg.bWarp
				? OfflineRm(M, WindowEnd, SeatedPos) * FTransform(FRotator(0.0, R.WarpTargetYaw, 0.0).Quaternion() * Skel->GetRelativeRotation().Quaternion(), R.WarpTargetLoc)
				: OfflineRm(M, R.IntoStartPos, SeatedPos) * R.IntoStartMesh;
			if (G.bBenchAttach)
			{
				// The engine puts the SEAT POINT on the target: the root at the window end is AnimOffset * target (actor frame),
				// then the clip's own [window end, seated] motion. bIgnoreZ: the warp leaves Z alone, so the root keeps the
				// target's Z exactly as the root path assumed (only the offset's XY applies).
				const FTransform RootAtEnd = G.BenchAnimOffset * FTransform(FRotator(0.0, R.WarpTargetYaw, 0.0), R.WarpTargetLoc);
				FVector RootLoc = RootAtEnd.GetLocation();
				if (G.bBenchIgnoreZ)
				{
					RootLoc.Z = R.WarpTargetLoc.Z;
				}
				const FTransform RootSeatPath = SeatedRootMesh;
				SeatedRootMesh = OfflineRm(M, WindowEnd, SeatedPos) * FTransform(RootAtEnd.GetRotation() * Skel->GetRelativeRotation().Quaternion(), RootLoc);
				UE_LOG(LogTheatreMontageSpike, Log,
					TEXT("  SEAT BOX dual: seated root from the '%s' (seat point) path %s yaw %.3f vs the old root=target path %s yaw %.3f -> moved %.2f cm 2D (dz %+.2f)"),
					*G.BenchBone.ToString(), *V3(SeatedRootMesh.GetLocation()), YawOf(SeatedRootMesh.GetRotation()) - Skel->GetRelativeRotation().Yaw,
					*V3(RootSeatPath.GetLocation()), YawOf(RootSeatPath.GetRotation()) - Skel->GetRelativeRotation().Yaw,
					FVector::Dist2D(SeatedRootMesh.GetLocation(), RootSeatPath.GetLocation()), SeatedRootMesh.GetLocation().Z - RootSeatPath.GetLocation().Z);
			}
			FTransform PelvisCs;
			UMotionWarpingUtilities::ExtractBoneTransformFromAnimationAtTime(Anim, G.Idle.Montage.Get(), 0.0f, true, FName(TEXT("pelvis")), false, PelvisCs);
			const FVector PelvisWorld = SeatedRootMesh.TransformPosition(PelvisCs.GetTranslation());
			const double FloorZ = SeatedRootMesh.GetLocation().Z;
			const double TopZ = G.Cfg.SeatTopZ.IsSet() ? G.Cfg.SeatTopZ.GetValue() : FloorZ + G.SeatHeightCm;
			const double Height = FMath::Max(1.0, TopZ - FloorZ);
			if (World && Cube)
			{
				FActorSpawnParameters P;
				P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				P.ObjectFlags |= RF_Transient;
				const double SeatYaw = YawOf(SeatedRootMesh.GetRotation()) - Skel->GetRelativeRotation().Yaw;
				AStaticMeshActor* Box = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(),
					FVector(PelvisWorld.X, PelvisWorld.Y, FloorZ + Height * 0.5), FRotator(0.0, SeatYaw, 0.0), P);
				if (Box)
				{
					UStaticMeshComponent* SM = Box->GetStaticMeshComponent();
					SM->SetMobility(EComponentMobility::Movable);
					SM->SetStaticMesh(Cube);
					SM->SetCollisionEnabled(ECollisionEnabled::NoCollision);
					// 45 x 120 cm footprint: cosmetic bench proportions, not measured.
					Box->SetActorScale3D(FVector(0.45, 1.2, Height / 100.0));
					G.Box = Box;
				}
			}
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("  SEAT BOX top Z %.2f (%s), floor Z %.2f, centred under the seated pelvis %s%s"),
				TopZ, G.Cfg.SeatTopZ.IsSet() ? TEXT("seatz= override") : TEXT("from the clip"), FloorZ, *V3(PelvisWorld),
				G.Box.IsValid() ? TEXT("") : TEXT("  [NOT SPAWNED - cube mesh or world missing]"));
		}

		if (!PlayMontage(Anim, M, Step, R.IntoStartPos))
		{
			return false;
		}
		R.IntoPlayStep = Step;
		EnterPhase(EPhase::Into, Step);
		return true;
	}

	/** Montage chaining: the engine's own single-root-motion-montage rule decides who owns the root (AnimInstance.cpp:2786-2815). */
	static bool PlayNext(UAnimInstance* Anim, const FMontageInfo& M, int32 Step)
	{
		return PlayMontage(Anim, M, Step, 0.0f);
	}

	static void Reclaim(ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver, int32 Step)
	{
		if (IsTraversal(G.Cfg.Kind))
		{
			// S1-V-instr D: before anything below touches the driver (reads only).
			LogVaultReclaim(Actor->GetSkeletalMesh()->GetAnimInstance(), Actor->GetSkeletalMesh(), Step);
		}
		FRunData& R = G.Runs[G.RunIndex];
		R.ReclaimStep = Step;
		G.KinSrc = nullptr;
		if (G.Cfg.Entry == EEntry::Approach && !G.bDriverZeroed)
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  RECLAIM: into never reached full weight - clearing the driver's walk velocity only now."));
			Driver->StopMovementImmediately();
			G.bDriverZeroed = true;
		}
		Driver->SetComponentTickEnabled(true);
		const FVector Feet = Driver->GetFeetLocation();
		const FVector Facing = Actor->GetActorForwardVector().GetSafeNormal2D();
		FVector Dir = Facing;
		FString How = TEXT("along the facing the clip left (entry=stop, run 1)");
		double AwayCm = G.Cfg.AwayCm;
		if (IsTraversal(G.Cfg.Kind))
		{
			// S1-V: "walk 150 cm on" - onward along the leg (x0 -> x1). Along the facing when that is within
			// GReclaimFacingTolDeg of the leg, for the same reason as below (no driver turn inside S1V-P3's window).
			const double OffDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Facing | G.LegDir, -1.0, 1.0)));
			if (OffDeg <= GReclaimFacingTolDeg)
			{
				How = FString::Printf(TEXT("onward along the facing, %.2f deg off the leg (<= %.0f)"), OffDeg, GReclaimFacingTolDeg);
			}
			else
			{
				Dir = G.LegDir;
				How = FString::Printf(TEXT("onward along the leg, %.2f deg off the facing (> %.0f): the driver TURNS first"), OffDeg, GReclaimFacingTolDeg);
			}
			const FAnimMontageInstance* VInst = FindInstance(Actor->GetSkeletalMesh()->GetAnimInstance(), G.Into.Montage.Get());
			R.ReclaimPos = VInst ? VInst->GetPosition() : -1.0f;
			const float AutoOut = G.Into.Length - G.Into.AutoBlendOutLead;
			const double PastFar = ((Feet - G.BoxCentre) | G.LegDir) - 0.5 * G.Cfg.BoxDepthCm;
			if (G.Cfg.Kind == EKind::Climb)
			{
				// S1-C: hand back ON the top and stay on it. The walk is shortened so its end (along the leg) stays
				// GClimbEdgeMarginCm short of the far edge; under GClimbMinWalkCm it is skipped (STANDING on the top at once).
				const double Along = FMath::Max(Dir | G.LegDir, 1e-3);
				const double TopLeft = -PastFar - GClimbEdgeMarginCm; // cm along the leg still available before the margin
				R.ClimbAwayAskedCm = G.Cfg.AwayCm;
				R.ClimbTopLeftCm = TopLeft;
				AwayCm = FMath::Clamp(TopLeft / Along, 0.0, G.Cfg.AwayCm);
				R.ClimbAwayCm = AwayCm < GClimbMinWalkCm ? 0.0 : AwayCm;
				How += FString::Printf(TEXT(" | the climb stopped at pos %.4f (%s; its auto blend-out starts at %.4f) | root Z %.3f vs the box top %.3f (%+.3f cm), %.2f cm short of the far edge | reclaim walk %s"),
					R.ReclaimPos, R.ReclaimPos + 2.0f * static_cast<float>(G.Dt) < AutoOut ? TEXT("EARLY - stopped by a notify / BP, see the census") : TEXT("its own auto blend-out"),
					AutoOut, Feet.Z, G.TopZ, Feet.Z - G.TopZ, -PastFar,
					R.ClimbAwayCm <= 0.0 ? *FString::Printf(TEXT("SKIPPED (%.1f cm left on the top before the %.0f cm edge margin < %.0f): STANDING on the top"), TopLeft, GClimbEdgeMarginCm, GClimbMinWalkCm)
						: (AwayCm < G.Cfg.AwayCm ? *FString::Printf(TEXT("SHORTENED %.0f -> %.1f cm (stays %.0f cm short of the far edge)"), G.Cfg.AwayCm, AwayCm, GClimbEdgeMarginCm)
							: *FString::Printf(TEXT("%.0f cm as asked (fits on the top)"), AwayCm)));
				if (Feet.Z < G.TopZ - GDescentGroundCm || PastFar > 0.0)
				{
					UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  RECLAIM (climb): the root is %s - S1C-P3 will fail."),
						PastFar > 0.0 ? *FString::Printf(TEXT("%.2f cm PAST the far edge (off the top)"), PastFar) : *FString::Printf(TEXT("%.2f cm BELOW the top"), G.TopZ - Feet.Z));
				}
			}
			else
			{
				How += FString::Printf(TEXT(" | the vault stopped at pos %.4f (%s; its auto blend-out starts at %.4f) | landed root Z %.3f vs floor z0 %.3f (%+.3f cm), %.2f cm past the far edge"),
					R.ReclaimPos, R.ReclaimPos + 2.0f * static_cast<float>(G.Dt) < AutoOut ? TEXT("EARLY - stopped by a notify / BP, see the census") : TEXT("its own auto blend-out"),
					AutoOut, Feet.Z, G.GroundZ, Feet.Z - G.GroundZ, PastFar);
			}
		}
		else if (G.Cfg.Entry != EEntry::Stop)
		{
			// Back toward x0 - the side of the leg known to be clear. Along the facing instead when that is within
			// GReclaimFacingTolDeg of it: any other direction adds a driver turn (500 deg/s, 6.9 deg/step) to the hand-off
			// and P4 would measure the turn, not the hand-off.
			const FVector ToStart = (G.Cfg.StartFeet - Feet).GetSafeNormal2D();
			const double OffDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Facing | ToStart, -1.0, 1.0)));
			if (OffDeg <= GReclaimFacingTolDeg)
			{
				How = FString::Printf(TEXT("along the facing, %.2f deg off the direction back to x0 (<= %.0f)"), OffDeg, GReclaimFacingTolDeg);
			}
			else
			{
				Dir = ToStart;
				How = FString::Printf(TEXT("back toward x0, %.2f deg off the facing (> %.0f): the driver TURNS first - S1-P4's RECLAIM yaw term includes that turn"), OffDeg, GReclaimFacingTolDeg);
				UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  RECLAIM: the clip left the character facing %.2f deg away from x0 - walking back toward x0 with a turn."), OffDeg);
			}
		}
		if (G.Cfg.Kind == EKind::Climb && R.ClimbAwayCm <= 0.0)
		{
			// S1-C: no room left on the top for a walk - stand where the clip left it (the driver holds it via the approach stop).
			G.PathGoal = Feet;
			ApplyGoalApproach(Actor, Driver, G.PathGoal);
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("  RECLAIM @ step %d: driver tick ON, NO walk (stand on the top at %s), %s"), Step, *V3(Feet), *How);
			EnterPhase(EPhase::Stand2, Step);
			return;
		}
		G.PathGoal = Feet + Dir * AwayCm;
		FString Error;
		if (!RequestPolylineMove(Actor, TArray<FVector>{ Feet, G.PathGoal }, Error))
		{
			G.PendingAbort = FString::Printf(TEXT("RECLAIM: %s"), *Error);
			return;
		}
		ApplyGoalApproach(Actor, Driver, G.PathGoal);
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("  RECLAIM @ step %d: driver tick ON, walk %.1f cm %s -> %s, %s"),
			Step, AwayCm, *V3(Feet), *V3(G.PathGoal), *How);
		EnterPhase(EPhase::Path2, Step);
	}

	static FString PawnSignature(ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver, UAnimInstance* Anim)
	{
		const UBoxComponent* C = Actor->GetCollider();
		return FString::Printf(TEXT("collider=%d/%s hidden=%d driverTick=%d rmMode=%d"),
			C ? static_cast<int32>(C->GetCollisionEnabled()) : -1, C ? *C->GetCollisionProfileName().ToString() : TEXT("-"),
			Actor->IsHidden() ? 1 : 0, Driver->IsComponentTickEnabled() ? 1 : 0, ReadRootMotionMode(Anim));
	}

	/** Notify / notify-state begin + end this step, by class (doc 71 per-step line + P8). */
	static FString CensusStep(UAnimInstance* Anim, int32 Step, const FString& PawnChange)
	{
		FRunData& R = G.Runs[G.RunIndex];
		FString Out;
		TArray<int32> StillOpen;
		TSet<int32> SeenOpen;
		for (const FAnimNotifyEventReference& Ref : Anim->ActiveAnimNotifyEventReference)
		{
			const FAnimNotifyEvent* Ev = Ref.GetNotify();
			if (!Ev)
			{
				continue;
			}
			const FString Label = NotifyLabel(*Ev);
			const FString Source = GetNameSafe(Ref.GetSourceObject());
			int32 Found = INDEX_NONE;
			for (int32 Idx : G.OpenNotify)
			{
				const FNotifyObs& O = R.Notifies[Idx];
				if (O.Label == Label && O.Source == Source && FMath::IsNearlyEqual(O.TriggerTime, Ev->GetTriggerTime(), 1e-4f))
				{
					Found = Idx;
					break;
				}
			}
			if (Found == INDEX_NONE)
			{
				FNotifyObs O;
				O.Label = Label;
				O.Source = Source;
				O.TriggerTime = Ev->GetTriggerTime();
				O.bState = true;
				O.BeginStep = Step;
				Found = R.Notifies.Add(O);
				Out += FString::Printf(TEXT(" BEGIN:%s(%s)"), *Label, *Source);
			}
			if (!SeenOpen.Contains(Found))
			{
				SeenOpen.Add(Found);
				StillOpen.Add(Found);
			}
		}
		for (int32 Idx : G.OpenNotify)
		{
			if (!SeenOpen.Contains(Idx))
			{
				R.Notifies[Idx].EndStep = Step;
				Out += FString::Printf(TEXT(" END:%s(%s)"), *R.Notifies[Idx].Label, *R.Notifies[Idx].Source);
			}
		}
		G.OpenNotify = MoveTemp(StillOpen);

		for (const FAnimNotifyEventReference& Ref : Anim->NotifyQueue.AnimNotifies)
		{
			const FAnimNotifyEvent* Ev = Ref.GetNotify();
			if (Ev && !Ev->NotifyStateClass)
			{
				FNotifyObs O;
				O.Label = NotifyLabel(*Ev);
				O.Source = GetNameSafe(Ref.GetSourceObject());
				O.TriggerTime = Ev->GetTriggerTime();
				O.BeginStep = O.EndStep = Step;
				R.Notifies.Add(O);
				Out += FString::Printf(TEXT(" FIRE:%s(%s)"), *O.Label, *O.Source);
			}
		}
		if (!PawnChange.IsEmpty())
		{
			// "Whether it changes anything on our pawn": attribute the change to every notify that began, ended or is open now.
			for (int32 Idx = 0; Idx < R.Notifies.Num(); ++Idx)
			{
				FNotifyObs& O = R.Notifies[Idx];
				if (O.BeginStep == Step || O.EndStep == Step || G.OpenNotify.Contains(Idx))
				{
					O.Effect += FString::Printf(TEXT("[step %d: %s]"), Step, *PawnChange);
				}
			}
		}
		return Out;
	}

	static void OnPostActorTick(UWorld* World, ELevelTick /*TickType*/, float DeltaSeconds)
	{
		if (!G.bActive || G.bPendingSpawn || G.bRunDone || !G.PendingAbort.IsEmpty() || World != G.World.Get())
		{
			return;
		}
		ATheatreCharacterProxy* Actor = G.Actor.Get();
		USkeletalMeshComponent* Skel = Actor ? Actor->GetSkeletalMesh() : nullptr;
		UTheatreNavDriverComponent* Driver = Actor ? Actor->GetNavDriver() : nullptr;
		UTheatrePathFollowingComponent* PathFollow = Actor ? Actor->GetComponentByClass<UTheatrePathFollowingComponent>() : nullptr;
		UAnimInstance* Anim = Skel ? Skel->GetAnimInstance() : nullptr;
		if (!Skel || !Driver || !PathFollow || !Anim)
		{
			G.PendingAbort = TEXT("the proxy (or its mesh / driver / path following / anim instance) went away mid-run");
			return;
		}
		USkeletalMeshComponent* Meas = MeasureMesh(Actor);
		if (!Meas)
		{
			G.PendingAbort = TEXT("the proxy's visible mesh went away mid-run");
			return;
		}
		G.LastTickWall = FPlatformTime::Seconds();
		FRunData& R = G.Runs[G.RunIndex];
		const TCHAR* RL = G.RunIndex == 0 ? TEXT("A") : TEXT("B");

		// STRICT OFF-DT (doc 71 common setup; the baker's rule): the step already ran - count it and abort.
		if (!R.OffDt.Account(DeltaSeconds))
		{
			G.PendingAbort = FString::Printf(TEXT("off-dt world tick %d (run %s): delta %.6fs != fixed %.6fs"), G.WorldTicks, RL, DeltaSeconds, G.Dt);
			return;
		}

		const int32 Tick = G.WorldTicks++;
		const int32 Step = Tick - (G.PreRollSteps - 1);

		// ---- CONSUME, every tick, every mode. Nothing else drains UAnimInstance::ExtractedRootMotion on this pawn; left
		// alone it would accumulate for the whole run. Read the instances BEFORE the consume (nothing changes them here).
		const UAnimMontage* LiveSrc = G.LiveSrc;
		const FAnimMontageInstance* LiveInst = FindInstance(Anim, LiveSrc);
		const FRootMotionMovementParams Ex = Skel->ConsumeRootMotion();
		const FTransform ExT = Ex.bHasRootMotion ? Ex.GetRootMotionTransform() : FTransform::Identity;

		if (Step < 0)
		{
			return; // pre-roll: held in place, not recorded (the baker's rule)
		}
		if (Step == 0 && G.Cfg.Kind == EKind::Climb)
		{
			FString CError;
			if (!VerifyClimbBoxIsGround(Actor, Driver, RL, CError))
			{
				G.PendingAbort = CError;
				return;
			}
		}

		FStepRec Rec;
		FString DescentEvt; // P4: appended to this step's events (CSV events column) on descent steps only
		Rec.Step = Step;
		Rec.T = Step * G.Dt;
		Rec.Phase = G.Phase;
		Rec.LiveSrc = LiveSrc;
		Rec.LivePrev = LiveInst ? LiveInst->GetPreviousPosition() : -1.0f;
		Rec.LiveCur = LiveInst ? LiveInst->GetPosition() : -1.0f;
		Rec.Extracted = ExT;
		Rec.bExtracted = Ex.bHasRootMotion;
		Rec.bDriverTick = Driver->IsComponentTickEnabled();

		// ---- APPLY (MONTAGE phases only: the driver owns PATH / STANDING, so anything extracted there is discarded).
		if (IsMontagePhase(G.Phase))
		{
			FTransform Local = FTransform::Identity;
			FMotionWarpingUpdateContext Ctx;
			Ctx.DeltaSeconds = static_cast<float>(G.Dt);
			bool bHaveSource = false;
			// P4 HOLD (path b): the consumer drives the root after the engine stopped the montage airborne.
			FSpike::FDescent& D = G.Descent;
			bool bNoWarp = false;
			bool bBallisticStep = false;
			FVector BallisticT = FVector::ZeroVector;
			double AppliedSeconds = G.Dt;

			if (D.bHold && D.Src)
			{
				const FMontageInfo& K = *D.Src;
				if (!D.bBallistic && D.HoldPos < K.Length)
				{
					// The clip's own track past the stop point, on Mover's clock (the kinematic consumer's extraction). No warp:
					// every window ended before the stop (the warp's context would be a stopped instance's).
					const float P0 = D.HoldPos;
					const float P1 = FMath::Min(P0 + static_cast<float>(G.Dt * K.Rate), K.Length);
					Local = OfflineRm(K, P0, P1);
					D.HoldPos = P1;
					++D.ClipHoldSteps;
					AppliedSeconds = K.Rate > 0.0f ? (P1 - P0) / K.Rate : G.Dt;
					Rec.AppliedSrc = K.Montage.Get();
					Rec.AppliedPrev = P0;
					Rec.AppliedCur = P1;
					bHaveSource = true;
					bNoWarp = true;
					DescentEvt = TEXT(" DESCENT:clip");
				}
				else
				{
					if (!D.bBallistic)
					{
						D.bBallistic = true;
						D.VzCmS = D.LastAppliedVel.Z;
						D.VhCmS = FVector(D.LastAppliedVel.X, D.LastAppliedVel.Y, 0.0);
						UE_LOG(LogTheatreMontageSpike, Log, TEXT("%s [%s] BALLISTIC from step %d: the clip's track ended at pos %.4f with the root %+.3f cm over the ground - vertical %.2f cm/s, horizontal %s cm/s held, g %.0f cm/s2."),
							DescentTag(), RL, Step, K.Length, D.OverCm, D.VzCmS, *V3(D.VhCmS), GDescentGravityCmS2);
					}
					BallisticT = D.VhCmS * G.Dt + FVector(0.0, 0.0, D.VzCmS * G.Dt - 0.5 * GDescentGravityCmS2 * G.Dt * G.Dt);
					D.VzCmS -= GDescentGravityCmS2 * G.Dt;
					++D.BallisticSteps;
					bBallisticStep = true;
					DescentEvt = TEXT(" DESCENT:ballistic");
				}
			}
			else if (G.Cfg.Mode == ERmMode::Live && LiveSrc)
			{
				// CMC's context (MotionWarpingCharacterAdapter.cpp:195-205).
				Local = ExT;
				Ctx.Animation = LiveSrc;
				Ctx.PreviousPosition = Rec.LivePrev;
				Ctx.CurrentPosition = Rec.LiveCur;
				Ctx.Weight = LiveInst ? LiveInst->GetWeight() : 1.0f;
				Ctx.PlayRate = LiveInst ? LiveSrc->RateScale * LiveInst->GetPlayRate() : LiveSrc->RateScale;
				Rec.AppliedSrc = LiveSrc;
				Rec.AppliedPrev = Rec.LivePrev;
				Rec.AppliedCur = Rec.LiveCur;
				bHaveSource = true;
			}
			else if (G.Cfg.Mode == ERmMode::Kinematic && G.KinSrc)
			{
				// Mover's clock and context (AnimRootMotionLayeredMove.cpp:81-97): start + elapsed x rate, Weight 1.
				const FMontageInfo& K = *G.KinSrc;
				const float Prev = G.KinStartPos + static_cast<float>((Step - G.KinFirstStep) * G.Dt * K.Rate);
				const float Cur = Prev + static_cast<float>(G.Dt * K.Rate);
				Local = OfflineRm(K, Prev, Cur);
				Ctx.Animation = K.Montage.Get();
				Ctx.PreviousPosition = FMath::Min(Prev, K.Length);
				Ctx.CurrentPosition = FMath::Min(Cur, K.Length);
				Ctx.Weight = 1.0f;
				Ctx.PlayRate = K.Rate;
				Rec.AppliedSrc = K.Montage.Get();
				Rec.AppliedPrev = Ctx.PreviousPosition;
				Rec.AppliedCur = Ctx.CurrentPosition;
				bHaveSource = true;
			}
			// Control: Local stays identity - the extraction is discarded.

			Rec.PreWarpLocal = Local;
			if (bHaveSource && G.Cfg.bWarp && !bNoWarp)
			{
				if (UTheatreMontageSpikeWarpAdapter* Adapter = G.Adapter.Get())
				{
					Local = Adapter->Warp(Local, static_cast<float>(G.Dt), Ctx);
				}
			}
			Rec.AppliedLocal = Local;

			if (bHaveSource || bBallisticStep)
			{
				// CMC's application: component-local -> world delta (SkeletalMeshComponent.cpp:4461-4492), onto the actor.
				// (Ballistic: a world delta directly, no rotation.)
				const FTransform W = bHaveSource ? Skel->ConvertLocalRootMotionToWorld(Local) : FTransform(BallisticT);
				FVector WorldT = W.GetTranslation();
				D.LastAppliedVel = WorldT / FMath::Max(AppliedSeconds, 1e-6);
				if (D.bActive)
				{
					// P4 contact clamp: a descent step never ends below the stage ground.
					const double Lift = ClampDescentStep(Actor, Driver, WorldT);
					if (Lift > 0.0)
					{
						++D.ClampSteps;
						D.MaxClampCm = FMath::Max(D.MaxClampCm, Lift);
						DescentEvt += FString::Printf(TEXT(" DESCENT:contact(+%.3fcm)"), Lift);
					}
					else if (DescentEvt.IsEmpty())
					{
						DescentEvt = TEXT(" DESCENT:suppressed");
					}
				}
				Rec.WorldDeltaT = WorldT;
				Rec.WorldDeltaYaw = YawOf(W.GetRotation());
				const FQuat NewRot = (W.GetRotation() * Actor->GetActorQuat()).GetNormalized();
				Actor->SetActorLocationAndRotation(Actor->GetActorLocation() + WorldT, NewRot, false, nullptr, ETeleportType::None);
			}
			// P4: the ground under the root after this step (read by the stopper wrapper next tick and by the hand-off rule).
			UpdateDescentGround(Actor, Driver, Step);

			// The kinematic source ends where the live one does: when its instance stops (Stop clears both the active
			// map and RootMotionMontageInstance, AnimInstance.cpp:3701-3726). This step was still extracted live.
			if (G.KinSrc && !Anim->Montage_IsActive(G.KinSrc->Montage.Get()))
			{
				G.KinSrc = nullptr;
			}
		}
		else if (Ex.bHasRootMotion)
		{
			++G.DiscardedSteps;
			G.DiscardedCm += ExT.GetTranslation().Size();
		}

		// ---- RECORD (after the apply: the pose of step n on the root of step n).
		const FAnimMontageInstance* FgInst = FindInstance(Anim, G.Foreground);
		Rec.Montage = G.Foreground ? G.Foreground->GetName() : FString(TEXT("-"));
		Rec.Pos = FgInst ? FgInst->GetPosition() : -1.0f;
		Rec.InstWeight = FgInst ? FgInst->GetWeight() : 0.0f;
		Rec.SlotWeight = Anim->GetSlotMontageGlobalWeight(GSlotName);
		Rec.bSlotActive = Anim->IsSlotActive(GSlotName);
		Rec.ActorLoc = Actor->GetActorLocation();
		Rec.ActorYaw = Actor->GetActorRotation().Yaw;
		Rec.MeshWorld = Skel->GetComponentTransform();
		// "the character" (pelvis, bones, feet) is read off the MEASURED mesh - the proxy's visible mesh.
		Rec.MeasWorld = Meas->GetComponentTransform();
		Rec.Pelvis = Meas->GetSocketLocation(FName(GBones[0]));
		for (int32 B = 0; B < GNumBones; ++B)
		{
			Rec.Cs[B] = Meas->GetSocketTransform(FName(GBones[B]), RTS_Component).GetLocation();
		}
		Rec.GroundSpeed = Driver->GetGroundSpeedCmS();
		for (int32 F = 0; F < GNumFeet; ++F)
		{
			Rec.FeetW[F] = Meas->GetSocketLocation(FName(GFeetBones[F]));
		}
		if (G.bProxyDual)
		{
			// The UEFN source, for the extra columns / the A-vs-B info, and the hand blend-to-source curves on both instances.
			Rec.SrcPelvis = Skel->GetSocketLocation(FName(GBones[0]));
			Rec.SrcHandW[0] = Skel->GetSocketLocation(FName(GBones[2]));
			Rec.SrcHandW[1] = Skel->GetSocketLocation(FName(GBones[3]));
			const UAnimInstance* VisAnim = Meas->GetAnimInstance();
			for (int32 H = 0; H < 2; ++H)
			{
				Rec.SrcBts[H] = Anim->GetCurveValue(GHandBtsCurve[H]);
				Rec.VisBts[H] = VisAnim ? VisAnim->GetCurveValue(GHandBtsCurve[H]) : 0.0f;
			}
			// First RECORDED step (after the 0.5 s pre-roll): the proxy's own probe (P2) - the retarget node must hold the
			// tagged retargeter with the sim mesh as its source, else the visible mesh is in its T-pose and every measurement
			// would be of that. Logs RIG STEP0 under LogTheatreCharacterProxy. The abort is the spike's (P2 only warns).
			if (Step == 0 && !Actor->ProbeVisibleRetarget(*FString::Printf(TEXT("montagespike run %s step 0"), RL)))
			{
				G.PendingAbort = FString::Printf(TEXT("[%s] dual-mesh proxy: at the first recorded step the visible mesh is NOT RETARGETING (RIG STEP0 above) - ABP_GenericRetarget's async LoadAsset of the tagged retargeter has not landed after the 0.5 s pre-roll, the tag is wrong, or the parent search failed. Nothing measured."), RL);
				return;
			}
		}
		Rec.WarpBoneW = G.bWarpBoneValid ? Skel->GetSocketLocation(G.WarpBone) : Rec.MeshWorld.GetLocation();
		Rec.CurveMT = Anim->GetCurveValue(GMovingTraversalCurve);
		// S1-V-abp (reads only): the SIM mesh's pose vs the foreground montage's own pose at Rec.Pos, and the ABP's gates.
		if (IsMontagePhase(Rec.Phase))
		{
			MeasurePoseVsClip(Skel, G.Foreground, Rec.Pos, Rec);
			// READ-ONLY census (the forcing it once audited is gone): the gates, the ABP's own movement mode (the P1 seam's
			// Traversing) and every state machine - the proof that the seam, not a force, drives the gates.
			Rec.AbpGates = AbpGateText(Anim) + ModeAuditText(Anim);
			if (G.AbpGatesRun != G.RunIndex || Rec.AbpGates != G.LastAbpGates)
			{
				UE_LOG(LogTheatreMontageSpike, Log, TEXT("POSE-VS-CLIP ABP-GATES [%s] step %d (%s %s pos %.4f, slot %.4f)%s:%s"), RL, Step, PhaseName(Rec.Phase),
					*Rec.Montage, Rec.Pos, Rec.SlotWeight, G.AbpGatesRun != G.RunIndex ? TEXT(" FIRST MONTAGE STEP") : TEXT(" CHANGED"),
					Rec.AbpGates.IsEmpty() ? TEXT(" <no matching Blueprint bool/enum members>") : *Rec.AbpGates);
				G.AbpGatesRun = G.RunIndex;
				G.LastAbpGates = Rec.AbpGates;
			}
		}
		else if (G.AbpGatesRun == G.RunIndex)
		{
			// After the montage phases (RECLAIM onward): the flip back to the pawn's own mode (the seam cleared), the gates
			// re-enabling, and any in-air branch the graph took. Logged on change only; Rec.AbpGates stays empty here.
			const FString Gates = AbpGateText(Anim) + ModeAuditText(Anim);
			if (Gates != G.LastAbpGates)
			{
				UE_LOG(LogTheatreMontageSpike, Log, TEXT("POSE-VS-CLIP ABP-GATES [%s] step %d (%s, after the montage phases) CHANGED:%s"), RL, Step, PhaseName(Rec.Phase), *Gates);
				G.LastAbpGates = Gates;
			}
		}
		if (IsTraversal(G.Cfg.Kind))
		{
			// S1-V-instr C: reads only.
			Rec.bAttachW = G.bAttachOnMesh;
			Rec.AttachW = G.bAttachOnMesh ? Skel->GetSocketLocation(GAttachBone) : FVector::ZeroVector;
			const FAnimMontageInstance* VInst = FindInstance(Anim, G.Into.Montage.Get());
			Rec.bVFound = VInst != nullptr;
			Rec.bVActive = VInst && VInst->IsActive();
			Rec.bVStopped = VInst && VInst->IsStopped();
			Rec.bVPlaying = VInst && VInst->IsPlaying();
			Rec.VWeight = VInst ? VInst->GetWeight() : 0.0f;
			Rec.VDesired = VInst ? VInst->GetDesiredWeight() : 0.0f;
			Rec.bVMontageIsActive = Anim->Montage_IsActive(G.Into.Montage.Get());
		}

		// PATH before the hand-off: how far the root strays from the x0 -> x1 line (S1-V: "the driver walks a straight line
		// INTO the obstacle", no navmesh detour) and from z0.
		if (Rec.Phase == EPhase::Path1)
		{
			const FVector Dir = (G.Cfg.GoalFeet - G.Cfg.StartFeet).GetSafeNormal2D();
			const FVector Off = Rec.MeshWorld.GetLocation() - G.Cfg.StartFeet;
			R.PathMaxLateralCm = FMath::Max(R.PathMaxLateralCm, FMath::Abs(Off.X * -Dir.Y + Off.Y * Dir.X));
			R.PathMaxDz = FMath::Max(R.PathMaxDz, FMath::Abs(Off.Z));
		}

		// SP1b fix-up 2 INSTRUMENT: during the first montage's blend-in, what the AnimInstance extracted vs the clip's own
		// delta for the same [prev, cur] interval. Weight-scaled extraction would read ext ~= w x clip; unscaled ext ~= clip.
		// (Source: RootMotionMode MontagesOnly accumulates the montage's root motion UNSCALED, AnimMontage.cpp:2654-2662;
		// only RootMotionFromEverything queues it weighted, AnimInstance.cpp:2293 / 913-924 - this line measures it.)
		if (Rec.Phase == EPhase::Into && R.IntoPlayStep != INDEX_NONE && LiveSrc == G.Into.Montage.Get() && LiveInst && Rec.bExtracted
			&& Step <= R.IntoPlayStep + FMath::CeilToInt(R.FirstBlendIn / G.Dt) + 2)
		{
			const FTransform Clip = OfflineRm(G.Into, Rec.LivePrev, Rec.LiveCur);
			const double W = LiveInst->GetWeight();
			const double EY = YawOf(ExT.GetRotation()), CY = YawOf(Clip.GetRotation());
			const double ET = ExT.GetTranslation().Size(), CT = Clip.GetTranslation().Size();
			++R.BlendSteps;
			R.BlendSumExtYaw += EY;  R.BlendSumClipYaw += CY;  R.BlendSumWClipYaw += W * CY;
			R.BlendSumExtCm += ET;   R.BlendSumClipCm += CT;   R.BlendSumWClipCm += W * CT;
			UE_LOG(LogTheatreMontageSpike, Log,
				TEXT("  BLENDIN-RM [%s] s=%d pos %.5f->%.5f w=%.4f | yaw ext %.5f clip %.5f (ext/clip %s, w x clip %.5f) | cm ext %.5f clip %.5f (ext/clip %s)"),
				RL, Step, Rec.LivePrev, Rec.LiveCur, W, EY, CY, FMath::Abs(CY) > 1e-6 ? *FString::Printf(TEXT("%.4f"), EY / CY) : TEXT("n/a"), W * CY,
				ET, CT, CT > 1e-6 ? *FString::Printf(TEXT("%.4f"), ET / CT) : TEXT("n/a"));
		}

		const FString Sig = PawnSignature(Actor, Driver, Anim);
		FString PawnChange;
		if (!G.PawnSig.IsEmpty() && Sig != G.PawnSig)
		{
			PawnChange = FString::Printf(TEXT("%s -> %s"), *G.PawnSig, *Sig);
			R.PawnStateChanges.Add(FString::Printf(TEXT("step %d (%s): %s"), Step, PhaseName(G.Phase), *PawnChange));
		}
		G.PawnSig = Sig;
		Rec.Events = CensusStep(Anim, Step, PawnChange) + DescentEvt;

		// entry=approach: the driver let go while WALKING, so its stored velocity is the walk's. It is kept through into's
		// blend-in (the locomotion graph under the blend keeps walking, as it should), then cleared - with the approach
		// path request - once into is fully blended in, so the graph under the montage settles to standing exactly as in
		// a standing start, and RECLAIM resumes from rest instead of lurching out at the walk-in speed.
		if (G.Cfg.Entry == EEntry::Approach && !G.bDriverZeroed && G.Phase == EPhase::Into && Rec.SlotWeight >= GP1Weight)
		{
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("  APPROACH: into fully blended in at step %d (slot %.4f) - driver velocity (ground speed %.2f cm/s) and the approach path cleared (StopMovementImmediately)."),
				Step, Rec.SlotWeight, Driver->GetGroundSpeedCmS());
			Driver->StopMovementImmediately();
			G.bDriverZeroed = true;
		}

		// Capture on the cache cadence with the baker's alignment assert (doc 71 P5 / common setup).
		if (Step % GSubsteps == 0)
		{
			if (R.FramesCaptured != Step / GSubsteps)
			{
				R.bAlignmentBroken = true;
				G.PendingAbort = FString::Printf(TEXT("step alignment broken: step %d would be sample %d but %d samples exist"), Step, Step / GSubsteps, R.FramesCaptured);
				return;
			}
			// The read-back recorder's capture, exercised through the montage windows; kept for S1-P7 on run A.
			// S1-DM: from the measured mesh (dual-mesh proxy: the visible Manny - what the bake would write).
			TheatreGenAnim::FSourceFrame Frame = CaptureSourceFrame(*Meas);
			if (G.bP7 && G.RunIndex == 0)
			{
				R.Frames.Add(MoveTemp(Frame));
			}
			++R.FramesCaptured;
		}

		// ---- PHASE LOGIC (takes effect from the next world tick).
		const double PhaseSeconds = (Step - G.PhaseStartStep) * G.Dt;
		if (PhaseSeconds > GPhaseCapSeconds || Step * G.Dt > GMaxSimSeconds)
		{
			G.PendingAbort = FString::Printf(TEXT("phase %s exceeded its cap (%.1fs in phase, %.1fs sim)"), PhaseName(G.Phase), PhaseSeconds, Step * G.Dt);
			return;
		}
		switch (G.Phase)
		{
		case EPhase::PreRoll:
			if (Step == 0)
			{
				FString Error;
				if (!RequestPolylineMove(Actor, TArray<FVector>{ Driver->GetFeetLocation(), G.PathGoal }, Error))
				{
					G.PendingAbort = Error;
					return;
				}
				if (G.Cfg.Entry != EEntry::Approach)
				{
					ApplyGoalApproach(Actor, Driver, G.PathGoal);
				}
				EnterPhase(EPhase::Path1, Step);
			}
			break;
		case EPhase::Path1:
		case EPhase::Path2:
			if (G.Phase == EPhase::Path1 && G.Cfg.Entry == EEntry::Approach)
			{
				// APPROACH: never stop before the sit. No approach-stop deceleration (the hand-off is far outside its
				// braking distance anyway); hand off on the step whose remaining 2D root -> seat distance is nearest the
				// clip's own displacement [0, warp end]: trigger once the residual is within half a step of travel.
				const double Remaining = FVector::Dist2D(Skel->GetComponentLocation(), G.ApproachAnchor); // bench: the seat; vault: the FrontLedge ROOT target
				const double HalfStepCm = 0.5 * FMath::Max(static_cast<double>(Driver->GetGroundSpeedCmS()), 1.0) * G.Dt;
				if (Remaining - G.Clip.DispToWarpEndCm <= HalfStepCm)
				{
					R.HandoffRemainingCm = Remaining;
					R.HandoffSpeedCmS = Driver->GetGroundSpeedCmS();
					if (!StartInto(Actor, Driver, Skel, Anim, Step))
					{
						return;
					}
				}
				else if (PathFollow->GetStatus() != EPathFollowingStatus::Moving && Step > G.PhaseStartStep)
				{
					G.PendingAbort = FString::Printf(TEXT("approach: the walk ended %.2f cm from the hand-off anchor without reaching the hand-off distance %.2f cm"),
						Remaining, G.Clip.DispToWarpEndCm);
					return;
				}
				break;
			}
			ApplyGoalApproach(Actor, Driver, G.PathGoal);
			if (PathFollow->GetStatus() != EPathFollowingStatus::Moving && Step > G.PhaseStartStep)
			{
				EnterPhase(G.Phase == EPhase::Path1 ? EPhase::Stand1 : EPhase::Stand2, Step);
			}
			break;
		case EPhase::Stand1:
		case EPhase::Stand2:
			ApplyGoalApproach(Actor, Driver, G.PathGoal);
			G.StillSteps = Driver->GetGroundSpeedCmS() < GSettleSpeedCmS ? G.StillSteps + 1 : 0;
			if (G.StillSteps >= G.StandSteps)
			{
				if (G.Phase == EPhase::Stand1)
				{
					if (!StartInto(Actor, Driver, Skel, Anim, Step))
					{
						return;
					}
				}
				else
				{
					R.DoneStep = Step;
					EnterPhase(EPhase::Done, Step);
				}
			}
			break;
		case EPhase::Into:
			if (IsTraversal(G.Cfg.Kind))
			{
				// S1-V: one montage. RECLAIM the moment it stops being active (its auto blend-out, or a notify/BP that stops
				// it) - root motion stops at that instant (see EPhase::Out), so the driver takes over the same step.
				// P4: unless it stopped airborne - then the descent keeps MONTAGE ownership until the root is grounded.
				if (DescentHandBack(Anim, G.Into, Rec, Step, RL))
				{
					Reclaim(Actor, Driver, Step);
				}
				break;
			}
		{
			// chain=crossfade: idle takes over once into has SETTLED (its position reaches the settle point read from the
			// clip), long before into's own auto blend-out. chain=natural (run 1): only once into is no longer active.
			const bool bIntoActive = Anim->Montage_IsActive(G.Into.Montage.Get());
			const FAnimMontageInstance* IntoInst = FindInstance(Anim, G.Into.Montage.Get());
			const float IntoPos = IntoInst ? IntoInst->GetPosition() : -1.0f;
			const bool bSettled = G.Cfg.Chain == EChain::Crossfade && bIntoActive && IntoPos + 1e-5f >= static_cast<float>(G.Clip.SettlePos);
			if (bSettled || !bIntoActive)
			{
				if (!bIntoActive && G.Cfg.Chain == EChain::Crossfade)
				{
					UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  CHAIN BROKEN: into stopped being active (its own blend-out) at step %d, pos %.4f, BEFORE the settle point %.4f - idle starts late, as in run 1."),
						Step, IntoPos, G.Clip.SettlePos);
				}
				R.IntoSettledPosAtPlay = IntoPos;
				if (!PlayNext(Anim, G.Idle, Step))
				{
					return;
				}
				R.IdlePlayStep = Step;
				EnterPhase(EPhase::Idle, Step);
			}
			break;
		}
		case EPhase::Idle:
			if (PhaseSeconds + 1e-9 >= G.Cfg.IdleSeconds || !Anim->Montage_IsActive(G.Idle.Montage.Get()))
			{
				if (!Anim->Montage_IsActive(G.Idle.Montage.Get()))
				{
					UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  idle_loop stopped by itself after %.3fs (< %.1fs): not looping?"), PhaseSeconds, G.Cfg.IdleSeconds);
				}
				if (!PlayNext(Anim, G.Out, Step))
				{
					return;
				}
				R.OutPlayStep = Step;
				EnterPhase(EPhase::Out, Step);
			}
			break;
		case EPhase::Out:
			// The engine stops root motion the moment the montage starts blending out (Stop -> ClearMontageInstanceReferences,
			// AnimInstance.cpp:3701-3726); CMC hands back at the same instant. So does RECLAIM.
			// P4: the same descent rule (a grounded out_to_stand hand-off is a logged no-op).
			if (DescentHandBack(Anim, G.Out, Rec, Step, RL))
			{
				Reclaim(Actor, Driver, Step);
			}
			break;
		case EPhase::Done:
			break;
		}

		// Who extracts NEXT tick (after any Montage_Play above).
		const FAnimMontageInstance* RmInst = Anim->GetRootMotionMontageInstance();
		G.LiveSrc = RmInst ? RmInst->Montage.Get() : nullptr;

		// ---- P1: the pawn-state seam (always on). Written after the phase switch, so the first MONTAGE step's values reach the
		// montage's first world tick, and RECLAIM clears before the driver's first.
		if (IsMontagePhase(G.Phase))
		{
			SetPawnSeam(Actor, Driver, Anim, Rec, /*bAppliedThisStep=*/IsMontagePhase(Rec.Phase), Step, RL);
		}
		else
		{
			ClearPawnSeam(Actor, Step, RL, TEXT("RECLAIM"));
		}

		// ---- PER-STEP LINE (doc 71 common setup).
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("  [%s] s=%d t=%.4f mode=%s | M=%s pos=%.4f w=%.3f slot=%.3f/%d | rm extracted=%s consumed=%s | worldDelta=%s/%.3fdeg | actor=%s yaw=%.3f | pelvis=%s | speed=%.2f%s"),
			RL, Step, Rec.T, PhaseName(Rec.Phase), *Rec.Montage, Rec.Pos, Rec.InstWeight, Rec.SlotWeight, Rec.bSlotActive ? 1 : 0,
			Rec.bExtracted ? *RmText(Rec.Extracted) : TEXT("none"), *RmText(Rec.AppliedLocal),
			*V3(Rec.WorldDeltaT), Rec.WorldDeltaYaw, *V3(Rec.ActorLoc), Rec.ActorYaw, *V3(Rec.Pelvis), Rec.GroundSpeed, *Rec.Events);

		R.Steps.Add(MoveTemp(Rec));
		if (G.Phase == EPhase::Done)
		{
			R.WallSeconds = FPlatformTime::Seconds() - G.RunWallStart;
			R.bOk = true;
			G.bRunDone = true;
		}
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Core ticker: spawn gate, run hand-over, timeouts, abort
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
		if (Now - G.StartWall > 600.0)
		{
			Finish(TEXT("wall timeout (600 s)"), false);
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
			if (!SpawnRun())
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
		if (!G.bRunDone)
		{
			return true;
		}

		const FRunData& R = G.Runs[G.RunIndex];
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("  run %s complete: %d steps (%.2fs sim) in %.2fs wall; off-dt %d (min %.6f max %.6f); %d root-motion extraction(s) outside MONTAGE discarded (%.3f cm)"),
			G.RunIndex == 0 ? TEXT("A") : TEXT("B"), R.Steps.Num(), R.Steps.Num() * G.Dt, R.WallSeconds, R.OffDt.Count, R.OffDt.MinDelta, R.OffDt.MaxDelta,
			G.DiscardedSteps, G.DiscardedCm);
		DestroyRunActors();
		if (G.RunIndex + 1 < G.Cfg.Runs)
		{
			G.RunIndex = 1;
			G.bRunDone = false;
			G.bPendingSpawn = true; // through the same fixed-step gate
			G.SpawnWaitFrames = 0;
			return true;
		}
		Finish(TEXT("all runs complete"), true);
		return false;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Report: P1-P8, CSV
	// -----------------------------------------------------------------------------------------------------------------

	static void WriteCsv(int32 RunIdx)
	{
		const FRunData& R = G.Runs[RunIdx];
		FString Csv = TEXT("run,step,t,phase,driver_tick,montage,pos,inst_weight,slot_weight,slot_active,live_src,live_prev,live_cur,ext_x,ext_y,ext_z,ext_yaw,applied_src,applied_prev,applied_cur,prewarp_x,prewarp_y,prewarp_z,prewarp_yaw,app_x,app_y,app_z,app_yaw,wd_x,wd_y,wd_z,wd_yaw,actor_x,actor_y,actor_z,actor_yaw,root_x,root_y,root_z,pelvis_x,pelvis_y,pelvis_z,speed,foot_l_z,foot_r_z,ball_l_z,ball_r_z,warpbone_x,warpbone_y,warpbone_z,curve_movingtraversal,events");
		// S1-V-instr C: vault CSVs only gain columns, APPENDED; the bench CSV is unchanged.
		const bool bVaultCols = IsTraversal(G.Cfg.Kind);
		const FSpike::FVaultTarget* FLT = bVaultCols ? FrontLedgeTarget() : nullptr;
		const FVector Edge = FLT ? FLT->Target.GetLocation() : FVector::ZeroVector;
		if (bVaultCols)
		{
			Csv += TEXT(",hand_l_x,hand_l_y,hand_l_z,hand_r_x,hand_r_y,hand_r_z,attach_x,attach_y,attach_z,hand_l_past_edge_cm,hand_l_over_top_cm,hand_r_past_edge_cm,hand_r_over_top_cm,attach_past_edge_cm,attach_over_top_cm,vault_inst_found,vault_weight,vault_desired_weight,vault_is_active,vault_is_stopped,vault_is_playing,vault_montage_is_active,vault_blending_out");
		}
		// S1-DM, dual-mesh proxy only, APPENDED: every column above that says pelvis / bones / feet / hand_* is the VISIBLE Manny;
		// root_* / attach_* / warpbone_* / curve_movingtraversal are the UEFN sim mesh. These add the UEFN source's own
		// pelvis + hands (past_edge / over_top: vault only, else nan), the visible-minus-source hand gap, and the
		// Retarget_Hand_L/R_BlendToSource curve on each AnimInstance.
		const bool bDualCols = G.bProxyDual;
		if (bDualCols)
		{
			Csv += TEXT(",src_pelvis_x,src_pelvis_y,src_pelvis_z,src_hand_l_x,src_hand_l_y,src_hand_l_z,src_hand_r_x,src_hand_r_y,src_hand_r_z,src_hand_l_past_edge_cm,src_hand_l_over_top_cm,src_hand_r_past_edge_cm,src_hand_r_over_top_cm,vis_minus_src_hand_l_cm,vis_minus_src_hand_r_cm,src_curve_hand_l_bts,src_curve_hand_r_bts,vis_curve_hand_l_bts,vis_curve_hand_r_bts");
		}
		// S1-V-abp, every kind / rig, APPENDED LAST: SIM mesh minus the clip's own pose, both in their root bone's frame
		// (MONTAGE steps; nan elsewhere). _cm = 3D distance, _dz = live Z - clip Z; the two pelvis Z columns are the raw
		// pelvis-over-root heights the difference is made of.
		for (const TCHAR* B : GPvcBones)
		{
			Csv += FString::Printf(TEXT(",pose_vs_clip_%s_cm,pose_vs_clip_%s_dz"), B, B);
		}
		Csv += TEXT(",pose_vs_clip_live_pelvis_rel_root_z,pose_vs_clip_clip_pelvis_rel_root_z");
		// S1-V-damper, APPENDED LAST, every kind / rig (nan outside MONTAGE): see MeshRootOffsetZ.
		Csv += TEXT(",mesh_root_offset_z");
		Csv += TEXT("\n");
		for (const FStepRec& S : R.Steps)
		{
			const FVector E = S.Extracted.GetTranslation(), P = S.PreWarpLocal.GetTranslation(), A = S.AppliedLocal.GetTranslation(), M = S.MeshWorld.GetLocation();
			auto T4 = [](const FVector& V, double Yaw) { return FString::Printf(TEXT("%.5f,%.5f,%.5f,%.5f"), V.X, V.Y, V.Z, Yaw); };
			Csv += FString::Printf(TEXT("%s,%d,%.5f,%s,%d,%s,%.5f,%.4f,%.4f,%d,"),
				RunIdx == 0 ? TEXT("A") : TEXT("B"), S.Step, S.T, PhaseName(S.Phase), S.bDriverTick ? 1 : 0, *S.Montage, S.Pos, S.InstWeight, S.SlotWeight, S.bSlotActive ? 1 : 0);
			Csv += FString::Printf(TEXT("%s,%.5f,%.5f,%s,"), *GetNameSafe(S.LiveSrc), S.LivePrev, S.LiveCur, *T4(E, YawOf(S.Extracted.GetRotation())));
			Csv += FString::Printf(TEXT("%s,%.5f,%.5f,%s,%s,"), *GetNameSafe(S.AppliedSrc), S.AppliedPrev, S.AppliedCur,
				*T4(P, YawOf(S.PreWarpLocal.GetRotation())), *T4(A, YawOf(S.AppliedLocal.GetRotation())));
			Csv += FString::Printf(TEXT("%s,%s,"), *T4(S.WorldDeltaT, S.WorldDeltaYaw), *T4(S.ActorLoc, S.ActorYaw));
			Csv += FString::Printf(TEXT("%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.4f,"), M.X, M.Y, M.Z, S.Pelvis.X, S.Pelvis.Y, S.Pelvis.Z, S.GroundSpeed);
			Csv += FString::Printf(TEXT("%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%s"), S.FeetW[0].Z, S.FeetW[1].Z, S.FeetW[2].Z, S.FeetW[3].Z,
				S.WarpBoneW.X, S.WarpBoneW.Y, S.WarpBoneW.Z, S.CurveMT, *CsvSafe(S.Events));
			if (bVaultCols)
			{
				// Hands from the recorded component-space bones (GBones[2]/[3] = hand_l/hand_r). past_edge = signed cm along the
				// leg from the FrontLedge edge (+ = over/past the edge); over_top = cm above the box top.
				const FVector HL = S.MeasWorld.TransformPosition(S.Cs[2]), HR = S.MeasWorld.TransformPosition(S.Cs[3]);
				auto Past = [&Edge](const FVector& P) { return (P - Edge) | G.LegDir; };
				const FString AttachXyz = S.bAttachW ? FString::Printf(TEXT("%.5f,%.5f,%.5f"), S.AttachW.X, S.AttachW.Y, S.AttachW.Z) : FString(TEXT("nan,nan,nan"));
				const FString AttachRel = S.bAttachW ? FString::Printf(TEXT("%.5f,%.5f"), Past(S.AttachW), S.AttachW.Z - G.TopZ) : FString(TEXT("nan,nan"));
				Csv += FString::Printf(TEXT(",%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%s,%.5f,%.5f,%.5f,%.5f,%s,%d,%.5f,%.5f,%d,%d,%d,%d,%d"),
					HL.X, HL.Y, HL.Z, HR.X, HR.Y, HR.Z, *AttachXyz, Past(HL), HL.Z - G.TopZ, Past(HR), HR.Z - G.TopZ, *AttachRel,
					S.bVFound ? 1 : 0, S.VWeight, S.VDesired, S.bVActive ? 1 : 0, S.bVStopped ? 1 : 0, S.bVPlaying ? 1 : 0, S.bVMontageIsActive ? 1 : 0,
					(S.bVFound && S.bVStopped && S.VWeight > 0.0f) ? 1 : 0);
			}
			if (bDualCols)
			{
				const FVector HV[2] = { S.MeasWorld.TransformPosition(S.Cs[2]), S.MeasWorld.TransformPosition(S.Cs[3]) };
				Csv += FString::Printf(TEXT(",%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f"), S.SrcPelvis.X, S.SrcPelvis.Y, S.SrcPelvis.Z,
					S.SrcHandW[0].X, S.SrcHandW[0].Y, S.SrcHandW[0].Z, S.SrcHandW[1].X, S.SrcHandW[1].Y, S.SrcHandW[1].Z);
				for (int32 H = 0; H < 2; ++H)
				{
					Csv += bVaultCols
						? FString::Printf(TEXT(",%.5f,%.5f"), (S.SrcHandW[H] - Edge) | G.LegDir, S.SrcHandW[H].Z - G.TopZ)
						: FString(TEXT(",nan,nan"));
				}
				Csv += FString::Printf(TEXT(",%.5f,%.5f,%.5f,%.5f,%.5f,%.5f"), FVector::Dist(HV[0], S.SrcHandW[0]), FVector::Dist(HV[1], S.SrcHandW[1]),
					S.SrcBts[0], S.SrcBts[1], S.VisBts[0], S.VisBts[1]);
			}
			for (int32 K = 0; K < GNumPvcBones; ++K)
			{
				Csv += (S.bPvc && S.bPvcBone[K])
					? FString::Printf(TEXT(",%.5f,%.5f"), FVector::Dist(S.PvcLive[K], S.PvcClip[K]), S.PvcLive[K].Z - S.PvcClip[K].Z)
					: FString(TEXT(",nan,nan"));
			}
			Csv += (S.bPvc && S.bPvcBone[0]) ? FString::Printf(TEXT(",%.5f,%.5f"), S.PvcLive[0].Z, S.PvcClip[0].Z) : FString(TEXT(",nan,nan"));
			double RootOffZ = 0.0;
			Csv += MeshRootOffsetZ(S, RootOffZ) ? FString::Printf(TEXT(",%.5f"), RootOffZ) : FString(TEXT(",nan"));
			Csv += TEXT("\n");
		}
		const FString Path = FPaths::Combine(SpikeDir(), FString::Printf(TEXT("montagespike-%s-%s-%s%s-%s-%s.csv"),
			ModeName(G.Cfg.Mode), G.Cfg.bWarp ? TEXT("warped") : TEXT("unwarped"),
			IsTraversal(G.Cfg.Kind) ? *FString::Printf(TEXT("%s_%s_%s"), KindName(), *G.Cfg.VaultKey, EntryName(G.Cfg.Entry)) : EntryName(G.Cfg.Entry),
			G.bProxyDual ? TEXT("-dual") : TEXT(""), RunIdx == 0 ? TEXT("A") : TEXT("B"), *G.Stamp));
		const bool bOk = FFileHelper::SaveStringToFile(Csv, *Path);
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("  per-step csv (run %s) -> %s%s"), RunIdx == 0 ? TEXT("A") : TEXT("B"), *Path, bOk ? TEXT("") : TEXT("  [WRITE FAILED]"));
	}

	static int32 IndexOfStep(const FRunData& R, int32 Step)
	{
		// Steps are recorded densely from 0; guard anyway.
		return R.Steps.IsValidIndex(Step) && R.Steps[Step].Step == Step ? Step : INDEX_NONE;
	}

	static void ReportP4(const FRunData& R, int32 Handoff, const TCHAR* What, bool& bPass, FString& Text)
	{
		const int32 H = IndexOfStep(R, Handoff);
		if (H == INDEX_NONE || H < 1)
		{
			bPass = false;
			Text += FString::Printf(TEXT(" %s: NOT REACHED;"), What);
			return;
		}
		const int32 Half = FMath::RoundToInt(GP4HalfWindowSeconds / G.Dt);
		double AroundMax = 0.0;
		for (int32 K = FMath::Max(1, H - Half); K <= FMath::Min(R.Steps.Num() - 1, H + Half); ++K)
		{
			if (K != H)
			{
				AroundMax = FMath::Max(AroundMax, FVector::Dist(R.Steps[K].Pelvis, R.Steps[K - 1].Pelvis));
			}
		}
		const double Jump = FVector::Dist(R.Steps[H].Pelvis, R.Steps[H - 1].Pelvis);
		const double Ratio = Jump / FMath::Max(AroundMax, 1e-9);
		const double Yaw = AbsYawDelta(R.Steps[H - 1].ActorYaw, R.Steps[H].ActorYaw);
		const bool bOk = Ratio <= GP4Ratio && Yaw <= GP4YawDegPerStep;
		bPass &= bOk;
		Text += FString::Printf(TEXT(" %s @ step %d: pelvis %.4f cm vs max %.4f cm in +-%.2fs = %.2fx (<= %.1fx), yaw %.3f deg/step (<= %.1f) %s;"),
			What, Handoff, Jump, AroundMax, GP4HalfWindowSeconds, Ratio, GP4Ratio, Yaw, GP4YawDegPerStep, bOk ? TEXT("ok") : TEXT("FAIL"));
	}

	/**
	 * SP1b fix-up 2, INFO (not gated): (a) the blend-in root-motion verdict from the BLENDIN-RM lines; (b) where the warp
	 * stopped changing the root motion, and the PrecomputedWarp frame check with the ActualStartTime the modifier really got
	 * (the first owned step's CurrentPosition), with the clip motion the dropped frame leaves unwarped.
	 */
	static void ReportWarpTiming(const FRunData& R, const TCHAR* RL, const FMontageInfo& M, const UAnimMontage* Src)
	{
		if (R.BlendSteps > 0)
		{
			const double ToClip = FMath::Abs(R.BlendSumExtYaw - R.BlendSumClipYaw), ToW = FMath::Abs(R.BlendSumExtYaw - R.BlendSumWClipYaw);
			const double ToClipCm = FMath::Abs(R.BlendSumExtCm - R.BlendSumClipCm), ToWCm = FMath::Abs(R.BlendSumExtCm - R.BlendSumWClipCm);
			UE_LOG(LogTheatreMontageSpike, Log,
				TEXT("  BLENDIN-RM SUMMARY [%s] (blend-in %.3f s, %d steps): yaw sum extracted %.4f vs clip %.4f vs weight x clip %.4f; cm sum extracted %.4f vs clip %.4f vs weight x clip %.4f -> live root motion during the blend-in is %s"),
				RL, R.FirstBlendIn, R.BlendSteps, R.BlendSumExtYaw, R.BlendSumClipYaw, R.BlendSumWClipYaw, R.BlendSumExtCm, R.BlendSumClipCm, R.BlendSumWClipCm,
				(FMath::Max(ToClip, ToClipCm) < 1e-3) ? TEXT("UNSCALED (= the clip)")
					: ((ToW < ToClip && ToWCm < ToClipCm) ? TEXT("WEIGHT-SCALED") : TEXT("NEITHER - inspect the BLENDIN-RM lines")));
		}
		int32 First = INDEX_NONE, LastMod = INDEX_NONE;
		for (int32 K = 0; K < R.Steps.Num(); ++K)
		{
			const FStepRec& S = R.Steps[K];
			if (S.AppliedSrc != Src)
			{
				continue;
			}
			First = First == INDEX_NONE ? K : First;
			const bool bMod = !S.AppliedLocal.GetTranslation().Equals(S.PreWarpLocal.GetTranslation(), 1e-4)
				|| FMath::Abs(YawOf(S.AppliedLocal.GetRotation()) - YawOf(S.PreWarpLocal.GetRotation())) > 1e-4;
			LastMod = bMod ? K : LastMod;
		}
		if (LastMod != INDEX_NONE)
		{
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("  WARP LAST ACTIVE [%s]: the warp last changed the root motion at step %d (pos %.4f -> %.4f); first window end %.4f"),
				RL, LastMod, R.Steps[LastMod].AppliedPrev, R.Steps[LastMod].AppliedCur, M.FirstWindowEndExact);
		}
		if (First != INDEX_NONE && M.FirstModClass.Contains(TEXT("PrecomputedWarp")) && M.FirstWindowEndExact > 0.0f)
		{
			const FPwFrameCheck P = PwFrameCheck(R.Steps[First].AppliedCur, M.FirstWindowEndExact);
			const FTransform Gap = P.AlignedPos < M.FirstWindowEndExact ? OfflineRm(M, P.AlignedPos, M.FirstWindowEndExact) : FTransform::Identity;
			UE_LOG(LogTheatreMontageSpike, Log,
				TEXT("  PW-FRAME [%s] (COMPUTED BY THE SPIKE from the P0 rounding model, 1 + RoundToInt(...) at RootMotionModifier_PrecomputedWarp.cpp:196 - NOT read from the engine; WARP LAST ACTIVE above is the measured side): ActualStartTime %.6f (the first owned step's position) -> RoundedEndTime %.6f, NumFrames %d vs %d: %s; the warp aligns its target with the clip pose at pos %.4f vs the window end %.4f%s"),
				RL, P.ActualStart, P.RoundedEnd, P.NumFrames, P.Expected,
				P.bDrop ? TEXT("MODEL SAYS A FRAME IS SHORT EVEN WITH ROUNDING (not float error - check the engine build carries P0)") : TEXT("no frame dropped"),
				P.AlignedPos, M.FirstWindowEndExact,
				P.bDrop ? *FString::Printf(TEXT(" - the clip's own motion over that gap (%.2f cm, %.3f deg) lands on top of the target = the predicted miss"), Gap.GetTranslation().Size2D(), YawOf(Gap.GetRotation())) : TEXT(""));
		}
	}

	/** S1-P8 census, shared by the bench and S1-V (S1-V adds the traversal notifies to the E2 list and the MovingTraversal curve). */
	static void ReportCensus(const FRunData& R, const TCHAR* RL)
	{
		FString Fired, NotFired, Effects;
		int32 InSpan = 0, FiredCount = 0;
		for (const FMontageInfo* MI : { &G.Into, &G.Idle, &G.Out })
		{
			float MaxPos = -1.0f;
			for (const FStepRec& S : R.Steps)
			{
				if (S.Montage == MI->Name)
				{
					MaxPos = FMath::Max(MaxPos, S.Pos);
				}
			}
			for (const FAssetNotify& N : MI->Notifies)
			{
				const bool bIn = MaxPos >= 0.0f && N.MontageTime <= MaxPos + 1e-4f;
				const FNotifyObs* Obs = R.Notifies.FindByPredicate([&N](const FNotifyObs& O)
				{
					return O.Label == N.Label && O.Source == N.Source && FMath::IsNearlyEqual(O.TriggerTime, N.Time, 1e-3f);
				});
				const FString Item = FString::Printf(TEXT("%s@%s:%.3f"), *N.Label, *N.Source, N.Time);
				if (Obs)
				{
					++FiredCount;
					Fired += FString::Printf(TEXT(" %s[step %d..%d]"), *Item, Obs->BeginStep, Obs->EndStep);
					if (!Obs->Effect.IsEmpty())
					{
						Effects += FString::Printf(TEXT(" %s%s"), *Item, *Obs->Effect);
					}
				}
				else
				{
					NotFired += FString::Printf(TEXT(" %s%s"), *Item, bIn ? TEXT("(IN SPAN)") : TEXT("(not reached)"));
				}
				InSpan += bIn ? 1 : 0;
			}
		}
		FString E2;
		TArray<const TCHAR*> E2Names(GE2Notifies, UE_ARRAY_COUNT(GE2Notifies));
		if (IsTraversal(G.Cfg.Kind))
		{
			E2Names.Append(GVaultNotifies, UE_ARRAY_COUNT(GVaultNotifies));
		}
		for (const TCHAR* Name : E2Names)
		{
			const bool bOnAsset = G.Into.Notifies.ContainsByPredicate([Name](const FAssetNotify& N) { return N.Label.StartsWith(Name); })
				|| G.Idle.Notifies.ContainsByPredicate([Name](const FAssetNotify& N) { return N.Label.StartsWith(Name); })
				|| G.Out.Notifies.ContainsByPredicate([Name](const FAssetNotify& N) { return N.Label.StartsWith(Name); });
			const bool bFired = R.Notifies.ContainsByPredicate([Name](const FNotifyObs& O) { return O.Label.StartsWith(Name); });
			E2 += FString::Printf(TEXT(" %s:%s/%s"), Name, bOnAsset ? TEXT("on-asset") : TEXT("absent"), bFired ? TEXT("FIRED") : TEXT("not-fired"));
		}
		int32 Unlisted = 0;
		for (const FNotifyObs& O : R.Notifies)
		{
			const bool bListed = G.Into.Notifies.ContainsByPredicate([&O](const FAssetNotify& N) { return N.Label == O.Label && N.Source == O.Source; })
				|| G.Idle.Notifies.ContainsByPredicate([&O](const FAssetNotify& N) { return N.Label == O.Label && N.Source == O.Source; })
				|| G.Out.Notifies.ContainsByPredicate([&O](const FAssetNotify& N) { return N.Label == O.Label && N.Source == O.Source; });
			Unlisted += bListed ? 0 : 1;
		}
		// The MovingTraversal curve (S1-V): offline on the asset vs what the AnimInstance reported each step.
		FString CurveText;
		if (IsTraversal(G.Cfg.Kind))
		{
			const FMontageInfo& V = G.Into;
			float Min = 0.0f, Max = 0.0f, First = -1.0f, LastNz = -1.0f, Val = 0.0f;
			bool bOnAsset = false;
			for (int32 K = 0; K * G.Dt <= V.Length + 1e-9; ++K)
			{
				const float T = static_cast<float>(K * G.Dt);
				if (CurveValueAt(V.Montage.Get(), GMovingTraversalCurve, T, Val))
				{
					bOnAsset = true;
					Min = FMath::Min(Min, Val);
					Max = FMath::Max(Max, Val);
					if (FMath::Abs(Val) > 1e-4f)
					{
						First = First < 0.0f ? T : First;
						LastNz = T;
					}
				}
			}
			float LMax = 0.0f;
			int32 LFirst = INDEX_NONE, LLast = INDEX_NONE;
			for (const FStepRec& S : R.Steps)
			{
				LMax = FMath::Max(LMax, FMath::Abs(S.CurveMT));
				if (FMath::Abs(S.CurveMT) > 1e-4f)
				{
					LFirst = LFirst == INDEX_NONE ? S.Step : LFirst;
					LLast = S.Step;
				}
			}
			CurveText = FString::Printf(TEXT(" | CURVE %s: asset %s (range [%.3f, %.3f], non-zero pos %.4f..%.4f); ABP-visible max |value| %.3f, non-zero steps %d..%d"),
				*GMovingTraversalCurve.ToString(), bOnAsset ? TEXT("has it") : TEXT("does NOT have it (montage + first-slot segment)"), Min, Max, First, LastNz, LMax, LFirst, LLast);
		}
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("S1-P8 PASS (census recorded) [%s]: %d asset notify(s), %d in the played span, %d fired. FIRED:%s | NOT FIRED:%s | EFFECTS ON PAWN:%s | E2:%s | %d fired notify(s) from outside these montages (locomotion graph); pawn-state changes: %s%s"),
			RL, G.Into.Notifies.Num() + G.Idle.Notifies.Num() + G.Out.Notifies.Num(), InSpan, FiredCount,
			Fired.IsEmpty() ? TEXT(" none") : *Fired, NotFired.IsEmpty() ? TEXT(" none") : *NotFired,
			Effects.IsEmpty() ? TEXT(" none") : *Effects, *E2, Unlisted,
			R.PawnStateChanges.Num() ? *FString::Join(R.PawnStateChanges, TEXT(" | ")) : TEXT("none"), *CurveText);
	}

	/**
	 * S1-V-abp summary (INFO, no pass/fail): per bone, the largest 3D SIM-pose-vs-clip distance and the largest |dz| over the
	 * MONTAGE steps - all of them, then only the fully weighted ones (foreground instance weight >= GP1Weight, so a blend
	 * with the locomotion pose is not mistaken for the ABP altering the montage).
	 */
	static void ReportPoseVsClip(const FRunData& R, const TCHAR* RL)
	{
		auto BoneText = [&R](int32 K, bool bFullOnly, int32& OutSteps)
		{
			double Max3 = -1.0, MaxAbsDz = -1.0;
			int32 I3 = INDEX_NONE, IDz = INDEX_NONE;
			OutSteps = 0;
			for (int32 I = 0; I < R.Steps.Num(); ++I)
			{
				const FStepRec& S = R.Steps[I];
				if (!S.bPvc || !S.bPvcBone[K] || (bFullOnly && S.InstWeight < GP1Weight))
				{
					continue;
				}
				++OutSteps;
				const double D3 = FVector::Dist(S.PvcLive[K], S.PvcClip[K]);
				const double ADz = FMath::Abs(S.PvcLive[K].Z - S.PvcClip[K].Z);
				if (D3 > Max3) { Max3 = D3; I3 = I; }
				if (ADz > MaxAbsDz) { MaxAbsDz = ADz; IDz = I; }
			}
			if (I3 == INDEX_NONE)
			{
				return FString::Printf(TEXT(" %s: no measured step;"), GPvcBones[K]);
			}
			const FStepRec& A = R.Steps[I3];
			const FStepRec& B = R.Steps[IDz];
			return FString::Printf(TEXT(" %s: max %.2f cm at step %d (%s pos %.4f w %.3f, dz %+.2f) | max |dz| %.2f at step %d (pos %.4f: live %.2f vs clip %.2f over the root);"),
				GPvcBones[K], Max3, A.Step, *A.Montage, A.Pos, A.InstWeight, A.PvcLive[K].Z - A.PvcClip[K].Z,
				MaxAbsDz, B.Step, B.Pos, B.PvcLive[K].Z, B.PvcClip[K].Z);
		};
		FString All, Full;
		int32 NAll = 0, NFull = 0;
		for (int32 K = 0; K < GNumPvcBones; ++K)
		{
			int32 Steps = 0;
			All += BoneText(K, false, Steps);
			NAll = FMath::Max(NAll, Steps);
			Full += BoneText(K, true, Steps);
			NFull = FMath::Max(NFull, Steps);
		}
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("%s [%s] (INFO; SIM mesh%s, component space in each pose's ROOT BONE frame, vs the foreground montage's own pose at the same position on its skeleton, root not extracted; %s): ALL %d montage steps:%s || FULLY WEIGHTED (inst weight >= %.2f) %d steps:%s"),
			G.Cfg.Kind == EKind::Climb ? TEXT("CLIMB POSE-VS-CLIP") : (G.Cfg.Kind == EKind::Vault ? TEXT("VAULT POSE-VS-CLIP") : TEXT("BENCH POSE-VS-CLIP")), RL,
			G.bProxyDual ? TEXT(" = the hidden UEFN mesh") : TEXT(" = the proxy mesh"),
			G.bProxyDual ? TEXT("same skeleton as the clips") : TEXT("single-mesh proxy: includes the playback mesh's proportion difference from the clip skeleton"),
			NAll, *All, GP1Weight, NFull, *Full);
	}

	/**
	 * S1-V-damper summary (INFO, no pass/fail): mesh_root_offset_z over the MONTAGE steps - min / max and where - with the live
	 * ROOT BONE's own component-space Z at those steps. Root-bone CS Z ~= the offset: the lag lives in the root bone (something in
	 * the graph moved it off the component), not in the component / actor.
	 */
	static void ReportRootLag(const FRunData& R, const TCHAR* RL)
	{
		int32 IMin = INDEX_NONE, IMax = INDEX_NONE, IFirst = INDEX_NONE, ILast = INDEX_NONE, IRootTop = INDEX_NONE, N = 0;
		double Min = 0.0, Max = 0.0, RootTop = 0.0;
		for (int32 I = 0; I < R.Steps.Num(); ++I)
		{
			double V = 0.0;
			if (!MeshRootOffsetZ(R.Steps[I], V))
			{
				continue;
			}
			++N;
			IFirst = IFirst == INDEX_NONE ? I : IFirst;
			ILast = I;
			if (IMin == INDEX_NONE || V < Min) { Min = V; IMin = I; }
			if (IMax == INDEX_NONE || V > Max) { Max = V; IMax = I; }
			const double RootZ = R.Steps[I].MeshWorld.GetLocation().Z;
			if (IRootTop == INDEX_NONE || RootZ > RootTop) { RootTop = RootZ; IRootTop = I; }
		}
		if (N == 0)
		{
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("VAULT ROOT-LAG [%s]: no measured MONTAGE step."), RL);
			return;
		}
		const FStepRec& A = R.Steps[IMin];
		const FStepRec& B = R.Steps[IMax];
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("VAULT ROOT-LAG [%s] (INFO; mesh_root_offset_z = sim pelvis world Z - live pelvis-over-root Z - mesh component Z (= the actor root, root_z); %d MONTAGE steps %d..%d): MIN %+.2f cm at step %d (pos %.4f, actor root Z %.2f, live root-bone CS Z %+.2f) | MAX %+.2f cm at step %d (pos %.4f, actor root Z %.2f, live root-bone CS Z %+.2f) | span %.2f cm | actor root %+.2f cm from the first MONTAGE step to its top at step %d"),
			RL, N, R.Steps[IFirst].Step, R.Steps[ILast].Step,
			Min, A.Step, A.Pos, A.MeshWorld.GetLocation().Z, A.PvcLiveRootCsZ,
			Max, B.Step, B.Pos, B.MeshWorld.GetLocation().Z, B.PvcLiveRootCsZ,
			Max - Min, RootTop - R.Steps[IFirst].MeshWorld.GetLocation().Z, R.Steps[IRootTop].Step);
	}

	static void ReportRunVault(int32 RunIdx);

	static void ReportRun(int32 RunIdx)
	{
		if (IsTraversal(G.Cfg.Kind))
		{
			ReportRunVault(RunIdx);
			return;
		}
		const FRunData& R = G.Runs[RunIdx];
		const TCHAR* RL = RunIdx == 0 ? TEXT("A") : TEXT("B");
		const FMontageInfo& M = G.Into;
		const UAnimMontage* IntoM = M.Montage.Get();
		const bool bUnwarped = !G.Cfg.bWarp;

		// ---- P1: slot reachable.
		if (R.IntoPlayStep == INDEX_NONE)
		{
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("S1-P1 FAIL [%s]: the into montage was never played (the run never reached the hand-off)."), RL);
		}
		else
		{
			int32 FirstFull = INDEX_NONE;
			bool bEverActive = false;
			double MaxBone = 0.0;
			FString MaxBoneName;
			const int32 Ref = IndexOfStep(R, R.IntoPlayStep);
			for (int32 K = R.IntoPlayStep + 1; K < R.Steps.Num() && (R.IdlePlayStep == INDEX_NONE || K <= R.IdlePlayStep); ++K)
			{
				const FStepRec& S = R.Steps[K];
				bEverActive |= S.bSlotActive;
				if (FirstFull == INDEX_NONE && S.SlotWeight >= GP1Weight)
				{
					FirstFull = K;
				}
				if (Ref != INDEX_NONE)
				{
					for (int32 B = 0; B < GNumBones; ++B)
					{
						const double D = FVector::Dist(S.Cs[B], R.Steps[Ref].Cs[B]);
						if (D > MaxBone)
						{
							MaxBone = D;
							MaxBoneName = GBones[B];
						}
					}
				}
			}
			const float PosAtFull = FirstFull != INDEX_NONE ? R.Steps[FirstFull].Pos : -1.0f;
			// Measured from where into started (entry=standing starts it at the turn pos, not 0).
			const bool bWeight = FirstFull != INDEX_NONE && PosAtFull - R.IntoStartPos <= R.FirstBlendIn + G.Dt * M.Rate + 1e-4;
			const bool bPass = bEverActive && bWeight && MaxBone > GP1BoneDeltaCm;
			UE_LOG(LogTheatreMontageSpike, Log,
				TEXT("S1-P1 %s [%s]: slot '%s' active=%d; slot montage weight >= %.2f first at step %d (montage pos %.4f, blend-in %.4f s); max bone delta vs the standing pose %.2f cm (%s, > %.1f)"),
				bPass ? TEXT("PASS") : TEXT("FAIL"), RL, *GSlotName.ToString(), bEverActive ? 1 : 0, GP1Weight, FirstFull, PosAtFull, R.FirstBlendIn,
				MaxBone, *MaxBoneName, GP1BoneDeltaCm);
		}

		// ---- P2: root motion extracted + consumed vs the offline track (into, the steps into owned the root).
		{
			int32 S0 = INDEX_NONE, S1 = INDEX_NONE;
			int32 L0 = INDEX_NONE, L1 = INDEX_NONE;
			FRootMotionMovementParams LiveSum;
			for (int32 K = 0; K < R.Steps.Num(); ++K)
			{
				const FStepRec& S = R.Steps[K];
				const UAnimMontage* Owner = G.Cfg.Mode == ERmMode::Control ? S.LiveSrc : S.AppliedSrc;
				if (Owner == IntoM && IsMontagePhase(S.Phase))
				{
					S0 = S0 == INDEX_NONE ? K : S0;
					S1 = K;
				}
				if (S.LiveSrc == IntoM && IsMontagePhase(S.Phase))
				{
					L0 = L0 == INDEX_NONE ? K : L0;
					L1 = K;
					if (S.bExtracted)
					{
						LiveSum.Accumulate(S.Extracted);
					}
				}
			}
			if (L0 != INDEX_NONE)
			{
				const FTransform Off = OfflineRm(M, R.Steps[L0].LivePrev, R.Steps[L1].LiveCur);
				const FTransform Sum = LiveSum.bHasRootMotion ? LiveSum.GetRootMotionTransform() : FTransform::Identity;
				UE_LOG(LogTheatreMontageSpike, Log,
					TEXT("  info [%s]: AnimInstance-extracted root motion over into's ownership (steps %d..%d, pos %.4f..%.4f): sum %s vs offline %s -> %.4f cm, %.4f deg (extraction alone, every mode)"),
					RL, L0, L1, R.Steps[L0].LivePrev, R.Steps[L1].LiveCur, *RmText(Sum), *RmText(Off),
					FVector::Dist(Sum.GetTranslation(), Off.GetTranslation()), FMath::RadiansToDegrees(Sum.GetRotation().AngularDistance(Off.GetRotation())));
			}
			if (S0 == INDEX_NONE || S0 < 1)
			{
				UE_LOG(LogTheatreMontageSpike, Log, TEXT("S1-P2 FAIL [%s]: into never owned the root (no root-motion source recorded)."), RL);
			}
			else
			{
				const float From = G.Cfg.Mode == ERmMode::Control ? R.Steps[S0].LivePrev : R.Steps[S0].AppliedPrev;
				const float To = G.Cfg.Mode == ERmMode::Control ? R.Steps[S1].LiveCur : R.Steps[S1].AppliedCur;
				const FTransform Off = OfflineRm(M, From, To);
				// NewComponentToWorld = Local * Component (SkeletalMeshComponent.cpp:4475), composed over the span.
				const FTransform Expected = Off * R.Steps[S0 - 1].MeshWorld;
				const FTransform Actual = R.Steps[S1].MeshWorld;
				const double Cm = FVector::Dist(Expected.GetLocation(), Actual.GetLocation());
				const double Deg = AbsYawDelta(YawOf(Expected.GetRotation()), YawOf(Actual.GetRotation()));
				const bool bPass = Cm <= GP2Cm && Deg <= GP2Deg;
				const TCHAR* Verdict = !bUnwarped ? TEXT("N/A (warped run - measured in the unwarped run)")
					: G.Cfg.Mode == ERmMode::Control ? (bPass ? TEXT("PASS?! (control applies nothing - investigate)") : TEXT("FAIL (control: EXPECTED - the montage played in place)"))
					: (bPass ? TEXT("PASS") : TEXT("FAIL"));
				UE_LOG(LogTheatreMontageSpike, Log,
					TEXT("S1-P2 %s [%s %s]: root at the end of into's ownership (steps %d..%d, pos %.4f..%.4f) %s yaw %.3f vs start x offline track %s yaw %.3f -> %.4f cm, %.4f deg (<= %.1f cm, %.1f deg); offline span root motion %s"),
					Verdict, RL, ModeName(G.Cfg.Mode), S0, S1, From, To, *V3(Actual.GetLocation()), YawOf(Actual.GetRotation()),
					*V3(Expected.GetLocation()), YawOf(Expected.GetRotation()), Cm, Deg, GP2Cm, GP2Deg, *RmText(Off));
			}
		}

		// ---- P3: warping (warped runs) - root vs the warp target at the warp window's end.
		if (!G.Cfg.bWarp)
		{
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("S1-P3 N/A [%s]: unwarped run."), RL);
		}
		else if (G.Cfg.Mode == ERmMode::Control)
		{
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("S1-P3 N/A [%s]: control applies no root motion."), RL);
		}
		else
		{
			int32 At = INDEX_NONE, Last = INDEX_NONE;
			for (int32 K = 0; K < R.Steps.Num(); ++K)
			{
				const FStepRec& S = R.Steps[K];
				if (S.AppliedSrc == IntoM)
				{
					Last = K;
					if (At == INDEX_NONE && S.AppliedCur >= M.WindowEnd - 1e-5f)
					{
						At = K;
					}
				}
			}
			const bool bReached = At != INDEX_NONE;
			const int32 K = bReached ? At : Last;
			if (K == INDEX_NONE || !R.bWarpTargetSet)
			{
				UE_LOG(LogTheatreMontageSpike, Log, TEXT("S1-P3 FAIL [%s]: no warped step recorded (target set %d)."), RL, R.bWarpTargetSet ? 1 : 0);
			}
			else if (G.bBenchAttach)
			{
				// S1-V-mode, dual-mesh proxy: mirrors S1V-P1. The GATE is the CLIP's seat point ('attach', anim skeleton, at the window
				// end) against the warp target: the live mesh at step K is wound back to the window end by the clip's own
				// [end, pos] motion, then the point's root-relative CS offset is applied. Yaw: the root against the root yaw that
				// point requires (AnimOffset * target). The root against the target = INFO (the old measure).
				const FStepRec& S = R.Steps[K];
				const FTransform TargetT(FRotator(0.0, R.WarpTargetYaw, 0.0), R.WarpTargetLoc);
				const FTransform Extra = OfflineRm(M, G.BenchWindowEnd, S.AppliedCur);
				const FTransform MeshAtEnd = Extra.Inverse() * S.MeshWorld;
				const FVector Point = (G.BenchPointRelRootCs * MeshAtEnd).GetLocation();
				const double Cm = G.bBenchIgnoreZ ? FVector::Dist2D(Point, R.WarpTargetLoc) : FVector::Dist(Point, R.WarpTargetLoc);
				const FTransform RootTarget = G.BenchAnimOffset * TargetT;
				const double ExpYaw = FRotator::NormalizeAxis(YawOf(RootTarget.GetRotation()) + YawOf(Extra.GetRotation()));
				const double Deg = AbsYawDelta(S.ActorYaw, ExpYaw);
				const bool bPass = bReached && Cm <= GP3Cm && Deg <= GP3Deg;
				const FVector Root = S.MeshWorld.GetLocation();
				FVector ExpRoot = RootTarget.GetLocation() + S.MeshWorld.GetRotation().RotateVector(Extra.GetTranslation());
				if (G.bBenchIgnoreZ)
				{
					ExpRoot.Z = R.WarpTargetLoc.Z + Extra.GetTranslation().Z; // the warp leaves Z alone (as the seat box assumes)
				}
				UE_LOG(LogTheatreMontageSpike, Log,
					TEXT("S1-P3 %s [%s %s] dual seat point: at step %d (pos %.4f, window end %.4f%s; + clip [end, pos] %.3f cm / %.3f deg) CLIP '%s' point %s vs warp target %s -> %.4f cm %s (dz %+.4f) | root yaw %.3f vs required %.3f -> %.4f deg (<= %.1f cm, %.1f deg) | INFO root %s vs root target %s -> %.4f cm (dz %+.4f); root vs warp target %.4f cm (dz %+.4f) (the old root=target measure)"),
					bPass ? TEXT("PASS") : TEXT("FAIL"), RL, ModeName(G.Cfg.Mode), K, S.AppliedCur, G.BenchWindowEnd,
					bReached ? TEXT("") : TEXT(" - NEVER REACHED, last owned step used"), Extra.GetTranslation().Size(), YawOf(Extra.GetRotation()),
					*G.BenchBone.ToString(), *V3(Point), *V3(R.WarpTargetLoc), Cm, G.bBenchIgnoreZ ? TEXT("2D") : TEXT("3D"), Point.Z - R.WarpTargetLoc.Z,
					S.ActorYaw, ExpYaw, Deg, GP3Cm, GP3Deg,
					*V3(Root), *V3(ExpRoot), FVector::Dist(Root, ExpRoot), Root.Z - ExpRoot.Z, FVector::Dist(Root, R.WarpTargetLoc), Root.Z - R.WarpTargetLoc.Z);
				ReportWarpTiming(R, RL, M, IntoM);
			}
			else
			{
				const FStepRec& S = R.Steps[K];
				const FVector Root = S.MeshWorld.GetLocation();
				const double Cm = FVector::Dist(Root, R.WarpTargetLoc);
				const double Deg = AbsYawDelta(S.ActorYaw, R.WarpTargetYaw);
				const bool bPass = bReached && Cm <= GP3Cm && Deg <= GP3Deg;
				UE_LOG(LogTheatreMontageSpike, Log,
					TEXT("S1-P3 %s [%s %s]: at step %d (pos %.4f, window end %.4f%s) root %s yaw %.3f vs warp target %s yaw %.3f -> %.4f cm (dz %.4f), %.4f deg (<= %.1f cm, %.1f deg)"),
					bPass ? TEXT("PASS") : TEXT("FAIL"), RL, ModeName(G.Cfg.Mode), K, S.AppliedCur, M.WindowEnd,
					bReached ? TEXT("") : TEXT(" - NEVER REACHED, last owned step used"), *V3(Root), S.ActorYaw,
					*V3(R.WarpTargetLoc), R.WarpTargetYaw, Cm, Root.Z - R.WarpTargetLoc.Z, Deg, GP3Cm, GP3Deg);
				ReportWarpTiming(R, RL, M, IntoM);
			}
		}

		// ---- P4: hand-off continuity.
		{
			bool bPass = true;
			FString Text;
			ReportP4(R, R.IntoPlayStep + 1, TEXT("PATH->MONTAGE"), bPass, Text);
			ReportP4(R, R.ReclaimStep + 1, TEXT("MONTAGE->RECLAIM"), bPass, Text);
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("S1-P4 %s [%s]:%s"), bPass ? TEXT("PASS") : TEXT("FAIL"), RL, *Text);
		}

		// ---- P5: fixed step.
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("S1-P5 %s [%s]: off-dt ticks %d (min %.6f max %.6f, dt %.6f); alignment assert %s; %d frames captured at every %d-th step"),
			(R.OffDt.Count == 0 && !R.bAlignmentBroken) ? TEXT("PASS") : TEXT("FAIL"), RL, R.OffDt.Count, R.OffDt.MinDelta, R.OffDt.MaxDelta, G.Dt,
			R.bAlignmentBroken ? TEXT("FIRED") : TEXT("never fired"), R.FramesCaptured, GSubsteps);

		// ---- P7: read-back verify (asynchronous: runs after the END line, see StartP7).
		if (!G.bP7)
		{
			UE_LOG(LogTheatreMontageSpike, Log,
				TEXT("S1-P7 NOT RUN [%s]: no p7slot= given. BLOCKER on cor sc_02 sh001: the stage has ONE /chr/ slot, /world/sc_02/chr/scaler_1, and its Animation spec in the lay carries the protected GenAnim baseline take's active payload (genanim_9d16accf); the read-back activation (load_skel_anim_to_layer) would remove_payload exactly that spec. The ReadbackSpike now refuses that slot. P7 needs a shot with a /chr/ slot that has no GenAnim take. %d frames were captured."),
				RL, R.FramesCaptured);
		}
		else
		{
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("S1-P7 PENDING [%s]: %d frames captured on slot %s - the write / verify / restore lines follow the END line."),
				RL, R.Frames.Num(), *G.Cfg.P7Slot);
		}

		// ---- P9: crossfaded chaining (SP1b). Per montage->montage boundary B (the first step the incoming montage ticks):
		// slot weight >= GP9Weight over [B - 0.5 s, B + incoming blend + 0.5 s] (never past RECLAIM), and the pelvis world Z
		// never more than GP9RiseCm above the seated baseline (median Z of the 0.5 s before B) from B until out_to_stand's own
		// rise STARTS (the first step out's position reaches the clip's rise-start pos = its pelvis minimum; SP1b fix-up 1).
		{
			const int32 Half = FMath::RoundToInt(GP9BaselineSeconds / G.Dt);
			const int32 LastStep = (R.ReclaimStep != INDEX_NONE ? R.ReclaimStep : R.Steps.Num()) - 1;
			// SP1b fix-up 1: the pelvis window ends at out's rise START (its pelvis minimum, RiseStartPos), inclusive - not
			// at the +1.0 cm-over-out@0 threshold, which let out's own dip-and-rise (measured against into's seated
			// baseline) fail the check.
			int32 RiseStep = INDEX_NONE;
			for (int32 K = 0; K < R.Steps.Num() && G.Clip.RiseStartPos >= 0.0; ++K)
			{
				if (R.Steps[K].Montage == G.Out.Name && R.Steps[K].Pos + 1e-5f >= static_cast<float>(G.Clip.RiseStartPos))
				{
					RiseStep = K;
					break;
				}
			}
			const int32 ZEnd = (RiseStep != INDEX_NONE ? FMath::Min(RiseStep, LastStep) : LastStep);
			struct FBoundary { const TCHAR* Name; int32 PlayStep; const FMontageInfo* Incoming; };
			const FBoundary Boundaries[] = { { TEXT("into->idle"), R.IdlePlayStep, &G.Idle }, { TEXT("idle->out"), R.OutPlayStep, &G.Out } };
			bool bPass = true;
			FString Text;
			for (const FBoundary& Bd : Boundaries)
			{
				const int32 B = Bd.PlayStep == INDEX_NONE ? INDEX_NONE : Bd.PlayStep + 1;
				if (B == INDEX_NONE || B - Half < 0 || B > LastStep)
				{
					bPass = false;
					Text += FString::Printf(TEXT(" %s: NOT REACHED / no 0.5 s baseline;"), Bd.Name);
					continue;
				}
				TArray<double> Zs;
				for (int32 K = B - Half; K < B; ++K)
				{
					Zs.Add(R.Steps[K].Pelvis.Z);
				}
				Zs.Sort();
				const double Baseline = Zs[Zs.Num() / 2];
				const int32 WEnd = FMath::Min(LastStep, B + FMath::CeilToInt(Bd.Incoming->BlendIn / G.Dt) + Half);
				double MinW = 1e9;
				int32 MinWStep = INDEX_NONE;
				for (int32 K = B - Half; K <= WEnd; ++K)
				{
					if (R.Steps[K].SlotWeight < MinW)
					{
						MinW = R.Steps[K].SlotWeight;
						MinWStep = K;
					}
				}
				double MaxRise = -1e9;
				int32 MaxRiseStep = INDEX_NONE;
				for (int32 K = B; K <= ZEnd; ++K)
				{
					if (R.Steps[K].Pelvis.Z - Baseline > MaxRise)
					{
						MaxRise = R.Steps[K].Pelvis.Z - Baseline;
						MaxRiseStep = K;
					}
				}
				const bool bOk = MinW >= GP9Weight && MaxRise <= GP9RiseCm;
				bPass &= bOk;
				Text += FString::Printf(TEXT(" %s @ step %d: min slot weight %.4f at step %d over steps %d..%d (>= %.2f); pelvis Z max rise %.3f cm at step %d over the seated baseline %.3f (median of steps %d..%d) through step %d (<= %.1f) %s;"),
					Bd.Name, B, MinW, MinWStep, B - Half, WEnd, GP9Weight, MaxRise, MaxRiseStep, Baseline, B - Half, B - 1, ZEnd, GP9RiseCm, bOk ? TEXT("ok") : TEXT("FAIL"));
			}
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("S1-P9 %s [%s %s chain=%s]:%s out_to_stand's rise START (pelvis minimum, pos %.4f; the old +1.0 cm threshold pos %.4f) at step %d%s."),
				bPass ? TEXT("PASS") : TEXT("FAIL"), RL, EntryName(G.Cfg.Entry), ChainName(G.Cfg.Chain), *Text, G.Clip.RiseStartPos, G.Clip.RisePos, RiseStep,
				RiseStep == INDEX_NONE ? TEXT(" (NOT FOUND - the Z window ran to RECLAIM)") : TEXT(""));
		}

		// ---- S1-V-abp (INFO).
		ReportPoseVsClip(R, *FString::Printf(TEXT("%s %s %s"), RL, ModeName(G.Cfg.Mode), EntryName(G.Cfg.Entry)));

		// ---- P8: notify census.
		ReportCensus(R, RL);
	}

	/**
	 * S1-V / S1-C per-run pass lines (one function, the gate prefix from TravGate()): P1 (targets), P2 (clearance), P3 (hand-off
	 * continuity + landing), S1-P5, P5 pending, S1-P8. Climb differences, all here: P2's message; P3's landing reference is the
	 * BOX TOP (not the floor) and its dZ window runs from RECLAIM to the END of the run (the walk on the top included).
	 */
	static void ReportRunVault(int32 RunIdx)
	{
		const FRunData& R = G.Runs[RunIdx];
		const FMontageInfo& M = G.Into;
		const UAnimMontage* VM = M.Montage.Get();
		const FString RLs = FString::Printf(TEXT("%s %s %s_%s"), RunIdx == 0 ? TEXT("A") : TEXT("B"), ModeName(G.Cfg.Mode), KindName(), *G.Cfg.VaultKey);
		const TCHAR* RL = *RLs;
		const TCHAR* GT = TravGate();
		const bool bClimb = G.Cfg.Kind == EKind::Climb;
		if (R.Steps.Num() == 0)
		{
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("%s-P1 FAIL [%s]: no steps recorded."), GT, RL);
			return;
		}

		// ---- S1V-P1: each warp target reached at its window end. The ROOT target = the modifier's own offset * the target
		// (with WarpPointAnimProvider=Bone the warp puts the bone on the ledge, the root offset from it). Measured at the
		// first step whose position reaches the window end, with the clip's own [window end, that position] motion added to
		// the target - SkewWarp applies exactly that part unwarped (RootMotionModifier_SkewWarp.cpp:152-155 / 201), so the
		// 1/72 s step quantisation does not count against the warp (up to ~2 cm per step at walk speed otherwise).
		if (G.Cfg.Mode == ERmMode::Control || !G.Cfg.bWarp)
		{
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("%s-P1 N/A [%s]: %s."), GT, RL, G.Cfg.Mode == ERmMode::Control ? TEXT("control applies no root motion") : TEXT("unwarped run - no warp targets set"));
		}
		else
		{
			int32 NPass = 0, NTotal = 0;
			FString Worst;
			double WorstCm = -1.0;
			for (const FSpike::FVaultTarget& T : G.VTargets)
			{
				const FWarpWindowInfo& W = M.Windows[T.Window];
				++NTotal;
				int32 K = INDEX_NONE;
				for (int32 I = 0; I < R.Steps.Num() && K == INDEX_NONE; ++I)
				{
					K = (R.Steps[I].AppliedSrc == VM && R.Steps[I].AppliedCur >= W.End - 1e-5f) ? I : INDEX_NONE;
				}
				if (K == INDEX_NONE)
				{
					UE_LOG(LogTheatreMontageSpike, Log, TEXT("  %s-P1 target '%s' FAIL [%s]: window end %.4f NEVER REACHED while the %s owned the root."), GT, *T.Name.ToString(), RL, W.End, KindName());
					continue;
				}
				const FStepRec& S = R.Steps[K];
				const FTransform Extra = OfflineRm(M, W.End, S.AppliedCur);
				const FVector ExpLoc = T.RootTarget.GetLocation() + S.MeshWorld.GetRotation().RotateVector(Extra.GetTranslation());
				const FVector Root = S.MeshWorld.GetLocation();
				const double RootCm = W.bIgnoreZ ? FVector::Dist2D(Root, ExpLoc) : FVector::Dist(Root, ExpLoc);

				// S1-V-attach: the GATE is the CLIP's warp point (GASP: 'attach', read off the animation skeleton) against the
				// ledge target, in BOTH attachsrc modes - so attachsrc=none shows the miss the root-on-ledge warp leaves. The live
				// mesh at step K is wound back to the window end by the clip's own [end, pos] motion (SkewWarp applies that part
				// unwarped), then the point's root-relative CS offset at the window end is applied. The yaw gate is the root
				// against the root yaw that point requires (= the compensated root target's yaw). No anim warp point (static /
				// none provider, or the skeleton lacks the bone): the root against the root target, as before.
				const FTransform ClipRootTarget = T.bAnimOffset ? T.AnimOffset * T.Target : T.RootTarget;
				const double ExpYaw = FRotator::NormalizeAxis(YawOf(ClipRootTarget.GetRotation()) + YawOf(Extra.GetRotation()));
				const FTransform MeshAtEnd = Extra.Inverse() * S.MeshWorld;
				const FVector Point = T.bAnimOffset ? (T.AnimPointRelRootCs * MeshAtEnd).GetLocation() : Root;
				const FVector PointTarget = T.bAnimOffset ? T.Target.GetLocation() : ExpLoc;
				const double Cm = W.bIgnoreZ ? FVector::Dist2D(Point, PointTarget) : FVector::Dist(Point, PointTarget);
				const double Deg = AbsYawDelta(S.ActorYaw, ExpYaw);
				const FString PointInfo = T.bAnimOffset
					? FString::Printf(TEXT("CLIP '%s' point (anim skeleton, at the window end) %s vs the ledge target %s -> %.4f cm %s (dz %+.4f)"),
						*W.Bone.ToString(), *V3(Point), *V3(PointTarget), Cm, W.bIgnoreZ ? TEXT("2D") : TEXT("3D"), Point.Z - PointTarget.Z)
					: FString::Printf(TEXT("ROOT (no animation warp point) %s vs root target %s -> %.4f cm %s (dz %+.4f)"),
						*V3(Point), *V3(PointTarget), Cm, W.bIgnoreZ ? TEXT("2D") : TEXT("3D"), Point.Z - PointTarget.Z);
				const bool bTOk = !W.bWarpTranslation || Cm <= GV1Cm;
				const bool bROk = !W.bWarpRotation || Deg <= GV1Deg;
				NPass += (bTOk && bROk) ? 1 : 0;
				if (Cm > WorstCm)
				{
					WorstCm = Cm;
					Worst = T.Name.ToString();
				}
				const FString BoneInfo = G.bWarpBoneValid
					? FString::Printf(TEXT(" | INFO live warp-point bone '%s' %s vs the target %s: %.3f cm (dz %+.3f; unwarped pose + this step's overshoot, not gated)"),
						*G.WarpBone.ToString(), *V3(S.WarpBoneW), *V3(T.Target.GetLocation()), FVector::Dist(S.WarpBoneW, T.Target.GetLocation()), S.WarpBoneW.Z - T.Target.GetLocation().Z)
					: FString();
				UE_LOG(LogTheatreMontageSpike, Log,
					TEXT("  %s-P1 target '%s' %s [%s] attachsrc=%s path=%s: window [%.4f, %.4f] at step %d (pos %.4f; + clip [end, pos] %.3f cm / %.3f deg) %s%s | root yaw %.3f vs required %.3f -> %.4f deg%s (<= %.1f cm, %.1f deg) | INFO root %s vs root target %s -> %.4f cm %s (dz %+.4f)%s"),
					GT, *T.Name.ToString(), (bTOk && bROk) ? TEXT("PASS") : TEXT("FAIL"), RL, G.Cfg.bAttachFromAnim ? TEXT("anim") : TEXT("none"), *T.Path,
					W.Start, W.End, K, S.AppliedCur, Extra.GetTranslation().Size(), YawOf(Extra.GetRotation()),
					*PointInfo, W.bWarpTranslation ? TEXT("") : TEXT(" [translation NOT warped by this window - info]"),
					S.ActorYaw, ExpYaw, Deg, W.bWarpRotation ? TEXT("") : TEXT(" [rotation NOT warped by this window - info]"), GV1Cm, GV1Deg,
					*V3(Root), *V3(ExpLoc), RootCm, W.bIgnoreZ ? TEXT("2D") : TEXT("3D"), Root.Z - ExpLoc.Z, *BoneInfo);
			}
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("%s-P1 %s [%s] attachsrc=%s: %d/%d warp target(s) reached at their window ends by the CLIP's warp point (worst translation: '%s' %.4f cm)."),
				GT, (NTotal > 0 && NPass == NTotal) ? TEXT("PASS") : TEXT("FAIL"), RL, G.Cfg.bAttachFromAnim ? TEXT("anim") : TEXT("none"), NPass, NTotal, *Worst, WorstCm);
		}

		// ---- S1V-P2: clearance. While the ROOT's XY is inside the box footprint, the lowest of the feet bones (bone
		// ORIGINS - the sole is a few cm lower) must stay >= the box top - GV2ClearanceCm.
		{
			int32 Inside = 0, MinStep = INDEX_NONE, MinBone = INDEX_NONE, FirstIn = INDEX_NONE, LastIn = INDEX_NONE;
			double MinMargin = TNumericLimits<double>::Max(), MinRootZ = TNumericLimits<double>::Max(), MinPelvisZ = TNumericLimits<double>::Max();
			double FootOwnMin = TNumericLimits<double>::Max();
			int32 FootOwnStep = INDEX_NONE;
			auto InFootprint = [](const FVector& P)
			{
				const FVector D = P - G.BoxCentre;
				return FMath::Abs(D | G.LegDir) <= 0.5 * G.Cfg.BoxDepthCm && FMath::Abs(D | G.LegRight) <= 0.5 * G.Cfg.BoxWidthCm;
			};
			for (int32 K = 0; K < R.Steps.Num(); ++K)
			{
				const FStepRec& S = R.Steps[K];
				for (int32 F = 0; F < GNumFeet; ++F)
				{
					if (G.bFeetValid[F] && InFootprint(S.FeetW[F]) && S.FeetW[F].Z - G.TopZ < FootOwnMin)
					{
						FootOwnMin = S.FeetW[F].Z - G.TopZ;
						FootOwnStep = K;
					}
				}
				if (!InFootprint(S.MeshWorld.GetLocation()))
				{
					continue;
				}
				++Inside;
				FirstIn = FirstIn == INDEX_NONE ? K : FirstIn;
				LastIn = K;
				MinRootZ = FMath::Min(MinRootZ, S.MeshWorld.GetLocation().Z);
				MinPelvisZ = FMath::Min(MinPelvisZ, S.Pelvis.Z);
				for (int32 F = 0; F < GNumFeet; ++F)
				{
					if (G.bFeetValid[F] && S.FeetW[F].Z - G.TopZ < MinMargin)
					{
						MinMargin = S.FeetW[F].Z - G.TopZ;
						MinStep = K;
						MinBone = F;
					}
				}
			}
			if (Inside == 0 || MinStep == INDEX_NONE)
			{
				UE_LOG(LogTheatreMontageSpike, Log, TEXT("%s-P2 FAIL [%s]: the root's XY was never inside the box footprint (%d steps) - the proxy did not %s the box."), GT, RL, Inside,
					bClimb ? TEXT("get onto") : TEXT("cross"));
			}
			else
			{
				// Every recorded step with the root over the footprint counts (MONTAGE and, on a climb, the reclaimed steps standing
				// and walking on the top): "no leg through the box" for as long as the character is over it.
				const FStepRec& S = R.Steps[MinStep];
				UE_LOG(LogTheatreMontageSpike, Log,
					TEXT("%s-P2 %s [%s]: root XY inside the footprint at %d steps (%d..%d, %s); lowest feet bone vs the box top %.2f: MIN MARGIN %+.3f cm (%s at step %d; root Z %.3f = %+.3f over the top, pelvis Z %.3f = %+.3f) (>= -%.1f); over the footprint: min root Z %.3f (%+.3f), min pelvis Z %.3f (%+.3f) | INFO any feet bone whose OWN XY is over the footprint: min %+.3f cm at step %d"),
					GT, MinMargin >= -GV2ClearanceCm ? TEXT("PASS") : TEXT("FAIL"), RL, Inside, FirstIn, LastIn, PhaseName(R.Steps[FirstIn].Phase), G.TopZ, MinMargin,
					GFeetBones[MinBone], MinStep, S.MeshWorld.GetLocation().Z, S.MeshWorld.GetLocation().Z - G.TopZ, S.Pelvis.Z, S.Pelvis.Z - G.TopZ, GV2ClearanceCm,
					MinRootZ, MinRootZ - G.TopZ, MinPelvisZ, MinPelvisZ - G.TopZ,
					FootOwnStep == INDEX_NONE ? 0.0 : FootOwnMin, FootOwnStep);
			}
		}

		// ---- S1-V-instr C, INFO (not gated): where the hands went relative to the FrontLedge edge while the vault owned the root.
		if (const FSpike::FVaultTarget* FLT = FrontLedgeTarget())
		{
			const FVector Edge = FLT->Target.GetLocation();
			// S1-DM: bSrc = the UEFN sim mesh's hands (dual-mesh proxy INFO line); otherwise the measured (visible) mesh's.
			auto HandsText = [&R, &Edge](bool bSrc)
			{
				FString Text;
				for (int32 H = 0; H < 2; ++H)
				{
					double BestD = TNumericLimits<double>::Max(), BestPast = 0.0, BestOver = 0.0, MinOverOnTop = TNumericLimits<double>::Max();
					int32 BestK = INDEX_NONE, OnTopK = INDEX_NONE;
					for (int32 K = 0; K < R.Steps.Num(); ++K)
					{
						const FStepRec& S = R.Steps[K];
						if (S.Phase != EPhase::Into)
						{
							continue;
						}
						const FVector P = bSrc ? S.SrcHandW[H] : S.MeasWorld.TransformPosition(S.Cs[2 + H]);
						const double Past = (P - Edge) | G.LegDir, Over = P.Z - G.TopZ;
						const double D = FMath::Sqrt(Past * Past + Over * Over); // distance to the edge LINE (across the leg)
						if (D < BestD)
						{
							BestD = D; BestPast = Past; BestOver = Over; BestK = K;
						}
						if (Past >= 0.0 && Past <= G.Cfg.BoxDepthCm && Over < MinOverOnTop)
						{
							MinOverOnTop = Over; OnTopK = K;
						}
					}
					Text += FString::Printf(TEXT(" %s: closest to the edge %.2f cm at step %d (past %+.2f, over the top %+.2f)%s;"), H == 0 ? TEXT("hand_l") : TEXT("hand_r"),
						BestK == INDEX_NONE ? -1.0 : BestD, BestK, BestPast, BestOver,
						OnTopK == INDEX_NONE ? TEXT(", NEVER over the box top's depth") : *FString::Printf(TEXT(", lowest while over the top %+.2f cm at step %d"), MinOverOnTop, OnTopK));
				}
				return Text;
			};
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("VAULT HANDS [%s] (INFO, MONTAGE:vault steps; edge = FrontLedge target %s, top Z %.2f):%s"), RL, *V3(Edge), G.TopZ, *HandsText(false));
			if (G.bProxyDual)
			{
				UE_LOG(LogTheatreMontageSpike, Log, TEXT("VAULT HANDS SRC [%s] (INFO, dual-mesh proxy: the line above is the VISIBLE retargeted Manny; this is the hidden UEFN sim mesh it is retargeted from):%s"), RL, *HandsText(true));
			}
		}

		// ---- S1V-P3: landing hand-off continuity = the S1-P4 metric at MONTAGE->RECLAIM (PATH->MONTAGE reported as info),
		// AND (P4) the landing gates: root Z at RECLAIM within 2 cm of the floor, max root dZ/step in the 0.25 s after < 2 cm.
		{
			bool bPass = true, bInfo = true;
			FString Text, Info;
			ReportP4(R, R.ReclaimStep + 1, TEXT("MONTAGE->RECLAIM"), bPass, Text);
			ReportP4(R, R.IntoPlayStep + 1, TEXT("PATH->MONTAGE"), bInfo, Info);
			FString Landing;
			if (R.Steps.IsValidIndex(R.ReclaimStep))
			{
				const int32 Q = FMath::RoundToInt(GP4HalfWindowSeconds / G.Dt);
				// Vault: the GP4HalfWindowSeconds after RECLAIM (the snap window). Climb: to the END of the run - staying on the top
				// through the walk and the settle is the point (a walk off the edge, or a driver snap through the box to the floor,
				// lands anywhere in it). The 0.25 s value is printed alongside on the climb.
				const int32 DzEnd = bClimb ? R.Steps.Num() : FMath::Min(R.Steps.Num(), R.ReclaimStep + 1 + Q);
				double MaxDz = 0.0, MaxDzQ = 0.0;
				int32 MaxDzStep = INDEX_NONE;
				for (int32 K = R.ReclaimStep + 1; K < DzEnd; ++K)
				{
					const double Dz = FMath::Abs(R.Steps[K].MeshWorld.GetLocation().Z - R.Steps[K - 1].MeshWorld.GetLocation().Z);
					if (Dz > MaxDz)
					{
						MaxDz = Dz;
						MaxDzStep = K;
					}
					if (K < R.ReclaimStep + 1 + Q)
					{
						MaxDzQ = FMath::Max(MaxDzQ, Dz);
					}
				}
				// P4 landing gates (doc 77 P4 verify): the root at RECLAIM within GDescentGroundCm of the landing surface - the
				// floor (vault) or the BOX TOP (climb) - and the driver moving it < GDescentGroundCm per step vertically after.
				const double LandZ = bClimb ? G.TopZ : G.GroundZ;
				const TCHAR* LandName = bClimb ? TEXT("the box top") : TEXT("floor");
				const double ReclaimOver = R.Steps[R.ReclaimStep].MeshWorld.GetLocation().Z - LandZ;
				const bool bZOk = FMath::Abs(ReclaimOver) <= GDescentGroundCm;
				const bool bDzOk = MaxDz < GDescentGroundCm;
				bPass &= bZOk && bDzOk;
				const FString Descent = R.bDescent
					? FString::Printf(TEXT("DESCENT %s from step %d (pos %.4f, root %+.3f cm over the ground) to RECLAIM step %d (pos %.4f) = %.4f s / %d steps: the %s's montage phase grew %.4f s, downstream marks shift +%.4f s"),
						*R.DescentPath, R.DescentStartStep, R.DescentStartPos, R.DescentStartOverCm, R.ReclaimStep, R.ReclaimPos, R.DescentSteps * G.Dt, R.DescentSteps,
						KindName(), R.DescentSteps * G.Dt, R.DescentSteps * G.Dt)
					: FString::Printf(TEXT("NO DESCENT (the hand-off was grounded: root %s) - the %s's duration is unchanged"),
						R.bHandBackGroundHit ? *FString::Printf(TEXT("%+.3f cm over the stage ground"), R.HandBackOverCm) : TEXT("over no stage ground"), KindName());
				const FString DzWindow = bClimb
					? FString::Printf(TEXT("from RECLAIM to the run's end (%d steps; the first %.2f s: %.3f cm)"), FMath::Max(0, DzEnd - R.ReclaimStep - 1), GP4HalfWindowSeconds, MaxDzQ)
					: FString::Printf(TEXT("in the %.2f s after RECLAIM"), GP4HalfWindowSeconds);
				const FString Walk = bClimb
					? FString::Printf(TEXT(" | reclaim walk on the top: asked %.1f cm, walked %.1f cm (%.1f cm of the top left before the %.0f cm far-edge margin at RECLAIM)"),
						R.ClimbAwayAskedCm, R.ClimbAwayCm, R.ClimbTopLeftCm, GClimbEdgeMarginCm)
					: FString();
				Landing = FString::Printf(TEXT(" landing: %s | root Z at RECLAIM %.3f vs %s %.3f = %+.3f cm (|.| <= %.1f) %s | max root dZ per step %s %.3f cm at step %d (< %.1f) %s | %s stopped at pos %.4f%s."),
					*Descent, R.Steps[R.ReclaimStep].MeshWorld.GetLocation().Z, LandName, LandZ, ReclaimOver, GDescentGroundCm, bZOk ? TEXT("ok") : TEXT("FAIL"),
					*DzWindow, MaxDz, MaxDzStep, GDescentGroundCm, bDzOk ? TEXT("ok") : TEXT("FAIL"), KindName(), R.ReclaimPos, *Walk);
			}
			else
			{
				bPass = false;
				Landing = TEXT(" landing: RECLAIM NOT REACHED - the landing gates cannot be evaluated (FAIL).");
			}
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("%s-P3 %s [%s]:%s%s | INFO%s"), GT, bPass ? TEXT("PASS") : TEXT("FAIL"), RL, *Text, *Landing, *Info);
		}

		// ---- S1-P5: fixed step (unchanged).
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("S1-P5 %s [%s]: off-dt ticks %d (min %.6f max %.6f, dt %.6f); alignment assert %s; %d frames captured at every %d-th step"),
			(R.OffDt.Count == 0 && !R.bAlignmentBroken) ? TEXT("PASS") : TEXT("FAIL"), RL, R.OffDt.Count, R.OffDt.MinDelta, R.OffDt.MaxDelta, G.Dt,
			R.bAlignmentBroken ? TEXT("FIRED") : TEXT("never fired"), R.FramesCaptured, GSubsteps);

		// ---- S1V-P5: read-back (the S1-P7 machinery; asynchronous, after the END line).
		if (!G.bP7)
		{
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("%s NOT RUN [%s]: no p7slot= given (%d frames captured)."), P7Tag(), RL, R.FramesCaptured);
		}
		else if (RunIdx == 0)
		{
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("%s PENDING [%s]: %d frames captured on slot %s - the write / verify / restore lines follow the END line."), P7Tag(), RL, R.Frames.Num(), *G.Cfg.P7Slot);
		}

		ReportPoseVsClip(R, RL); // S1-V-abp (INFO)
		ReportRootLag(R, RL);    // S1-V-damper (INFO)
		ReportWarpTiming(R, RL, M, VM);
		ReportCensus(R, RL);
	}

	// -----------------------------------------------------------------------------------------------------------------
	// S1-P7 (SP1b): run A's captured frames -> the read-back spike's write path -> StartReadbackVerify -> Restore.
	// Runs after Finish (the fixed step is already restored and the proxy destroyed: the verify only steps the stage
	// actor). Every exit path after a successful commit ends in RestoreP7.
	// -----------------------------------------------------------------------------------------------------------------

	struct FP7State
	{
		bool bActive = false;          // committed; verify / restore still to run
		bool bVerifyStarted = false;
		double CommitWall = 0.0;
		double LastPollWall = 0.0;
		FString Slot;
		FTSTicker::FDelegateHandle Ticker;
	};
	static FP7State GP7;

	static void RestoreP7(const TCHAR* Why)
	{
		const bool bOk = TheatreGenAnimReadbackSpike::RestoreActive();
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("%s RESTORE %s (%s): the lay was put back from the ReadbackSpike backup (D8 deactivation, byte-compare, bytes restored if needed, spike folder deleted) - detail in the LogTheatreReadbackSpike lines above.%s"), P7Tag(),
			bOk ? TEXT("OK") : TEXT("FAILED"), Why,
			bOk ? TEXT("") : TEXT(" RUN Theatre.GenAnim.ReadbackSpike.Restore BY HAND before anything else touches the lay."));
		GP7.bActive = false;
	}

	static void OnP7VerifyDone(const TheatreGenAnimBakeCommon::FReadbackVerifyResult& Res)
	{
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("%s %s [A %s]: read-back verify over %d frames on %s: max %.4f cm, root %.4f cm, rot %.3f deg, time-offset frames %d, bounds-out %d, missing bones %d%s | %s | csv %s"), P7Tag(),
			!Res.bCompleted ? TEXT("FAIL (aborted)") : (Res.bPass ? TEXT("PASS") : TEXT("FAIL")), ModeName(G.Cfg.Mode), Res.FramesChecked, *GP7.Slot,
			Res.MaxErrCm, Res.RootErrCm, Res.MaxRotErrDeg, Res.OffsetFrames, Res.OutOfBounds, Res.MissingBones,
			Res.bCompleted ? TEXT("") : *FString::Printf(TEXT(" - %s"), *Res.AbortReason), *Res.SummaryLine, *Res.CsvPath);
		RestoreP7(TEXT("after the verify"));
	}

	static bool OnP7Tick(float /*DeltaTime*/)
	{
		if (!GP7.bActive)
		{
			return false;
		}
		if (GP7.bVerifyStarted)
		{
			return true; // OnP7VerifyDone restores and clears bActive
		}
		const double Now = FPlatformTime::Seconds();
		if (Now - GP7.LastPollWall < GP7PollSeconds)
		{
			return true;
		}
		GP7.LastPollWall = Now;
		const bool bLoud = Now - GP7.CommitWall > GP7ResyncWaitSeconds;
		FString Error;
		switch (TheatreGenAnimReadbackSpike::TryStartActiveVerify(1, bLoud, &OnP7VerifyDone, Error))
		{
		case TheatreGenAnimReadbackSpike::EVerifyStart::Started:
			GP7.bVerifyStarted = true;
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("  P7: the stage actor composes the cache %.2fs after activation - verify running (one frame per editor tick)."), Now - GP7.CommitWall);
			return GP7.bActive;
		case TheatreGenAnimReadbackSpike::EVerifyStart::NotReady:
			return true;
		case TheatreGenAnimReadbackSpike::EVerifyStart::Failed:
		default:
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("%s FAIL [A]: the verify could not start: %s"), P7Tag(), *Error);
			RestoreP7(TEXT("verify did not start"));
			return false;
		}
	}

	static void StartP7()
	{
		const FRunData& A = G.Runs[0];
		if (!A.bOk)
		{
			TheatreGenAnimReadbackSpike::AbandonExternalRecord();
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("%s NOT RUN [A]: run A did not complete - nothing written."), P7Tag());
			return;
		}
		FString Error;
		const int32 Frames = A.Frames.Num();
		if (G.bProxyDual)
		{
			// S1-DM: the joint names / order assertions the write path itself makes (no second implementation here).
			UE_LOG(LogTheatreMontageSpike, Log,
				TEXT("%s RIG [A]: %d frames captured from the VISIBLE %s. Skeleton gates on the way in (LogTheatreReadbackSpike / LogTheatreGenAnimCache): Calibrate refuses unless the stage mesh's bones are in USD Skeleton joint order ('Skeleton joint %%d ... != generated bone', TheatreGenAnimCacheWriter.cpp:389-396; ran at BeginExternalRecord - its 'BONE COVERAGE' line above lists mapped / target-only / source-only names, :456-458); WriteAndActivate refuses unless the recorded mesh is the calibrated one ('the proxy rendered ... but calibration used', TheatreGenAnimReadbackSpike.cpp:436-441); WriteCache refuses unless the emitted joints are in the target order ('emission order is not the target ref order', TheatreGenAnimCacheWriter.cpp:827-835). RIG STAGE MATCH above = the same names/order compared directly."),
				P7Tag(), Frames, *GetPathNameSafe(G.P7Mesh.Get()));
		}
		if (!TheatreGenAnimReadbackSpike::CommitExternalRecord(MoveTemp(G.Runs[0].Frames), G.P7Mesh.Get(), Error))
		{
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("%s FAIL [A]: %d frames not committed: %s"), P7Tag(), Frames, *Error);
			if (TheatreGenAnimReadbackSpike::IsReadbackActive())
			{
				RestoreP7(TEXT("commit failed after activation"));
			}
			return;
		}
		GP7 = FP7State();
		GP7.bActive = true;
		GP7.CommitWall = FPlatformTime::Seconds();
		GP7.Slot = G.Cfg.P7Slot;
		GP7.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&OnP7Tick));
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("  P7: %d frames written + ACTIVE on %s; waiting up to %.0fs for the stage actor to compose it, then the verify, then the RESTORE. Wait for '%s RESTORE'. (Editor closed before that line: run Theatre.GenAnim.ReadbackSpike.Restore on the next launch.)"),
			Frames, *G.Cfg.P7Slot, GP7ResyncWaitSeconds, P7Tag());
	}

	static void Report()
	{
		const TCHAR* Warp = G.Cfg.bWarp ? TEXT("warped") : TEXT("unwarped");
		if (IsTraversal(G.Cfg.Kind))
		{
			UE_LOG(LogTheatreMontageSpike, Log,
				TEXT("  CLIP NUMBERS (recap, %s): hand-off distance = 2D root displacement [0, FrontLedge window end %.4f] = %.2f cm (path %.2f cm, dz %.2f); entry speed = median 2D root speed over [0, %.4f] = %.2f cm/s; hand-off anchor = FrontLedge ROOT target %s"),
				*G.Into.Name, G.Clip.WindowEnd, G.Clip.DispToWarpEndCm, G.Clip.ArcToWarpEndCm, G.Clip.DispToWarpEnd.Z, G.Clip.StraightEnd, G.Clip.WalkSpeedCmS, *V3(G.ApproachAnchor));
		}
		else
		{
			UE_LOG(LogTheatreMontageSpike, Log,
				TEXT("  CLIP NUMBERS (recap): into displacement [0, warp end %.4f] = %.2f cm 2D (path %.2f cm); walk-in speed %.2f cm/s over [0, %.4f]; turn pos %.4f (%s), displacement [turn, warp end] = %.2f cm 2D; settle pos %.4f (%s); out rise START pos %.4f (old +1 cm rise pos %.4f)"),
				G.Clip.WindowEnd, G.Clip.DispToWarpEndCm, G.Clip.ArcToWarpEndCm, G.Clip.WalkSpeedCmS, G.Clip.StraightEnd, G.Clip.TurnPos,
				G.Cfg.TurnPosOverride.IsSet() ? TEXT("override") : (G.Clip.bTurnFromClip ? TEXT("clip") : TEXT("fallback")), G.Clip.DispTurnToWarpEndCm,
				G.Clip.SettlePos, G.Cfg.SettlePosOverride.IsSet() ? TEXT("override") : (G.Clip.bSettleFromClip ? TEXT("clip") : TEXT("capped")), G.Clip.RiseStartPos, G.Clip.RisePos);
		}
		for (int32 RunIdx = 0; RunIdx < G.Cfg.Runs; ++RunIdx)
		{
			WriteCsv(RunIdx);
			ReportRun(RunIdx);
		}

		// ---- P6: determinism (root only).
		if (G.Cfg.Runs < 2)
		{
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("%s NOT RUN: runs=1 (the determinism pair is the runs=2 command)."), IsTraversal(G.Cfg.Kind) ? *FString::Printf(TEXT("%s-P4"), TravGate()) : TEXT("S1-P6"));
		}
		else
		{
			const FRunData& A = G.Runs[0];
			const FRunData& B = G.Runs[1];
			const int32 N = FMath::Min(A.Steps.Num(), B.Steps.Num());
			double Max = 0.0;
			int32 Worst = INDEX_NONE;
			int32 FirstDiv = INDEX_NONE;
			for (int32 K = 0; K < N; ++K)
			{
				const double D = FVector::Dist(A.Steps[K].MeshWorld.GetLocation(), B.Steps[K].MeshWorld.GetLocation());
				if (D > Max)
				{
					Max = D;
					Worst = K;
				}
				if (FirstDiv == INDEX_NONE && D > GDeterminismCm)
				{
					FirstDiv = K;
				}
			}
			const bool bSameLen = A.Steps.Num() == B.Steps.Num();
			const bool bSameEvents = A.IntoPlayStep == B.IntoPlayStep && A.IdlePlayStep == B.IdlePlayStep && A.OutPlayStep == B.OutPlayStep && A.ReclaimStep == B.ReclaimStep;
			// S1-DM: the retarget step is new between the sim and what is measured - gate the VISIBLE Manny's pelvis and
			// hands A vs B on the same 0.001 cm, not just the root (the sim UEFN pelvis / hands reported alongside, info).
			bool bDualOk = true;
			FString DualText;
			if (G.bProxyDual)
			{
				double MaxP = 0.0, MaxH = 0.0, MaxSP = 0.0, MaxSH = 0.0;
				int32 WorstP = INDEX_NONE, WorstH = INDEX_NONE;
				for (int32 K = 0; K < N; ++K)
				{
					const FStepRec& SA = A.Steps[K];
					const FStepRec& SB = B.Steps[K];
					const double DP = FVector::Dist(SA.Pelvis, SB.Pelvis);
					if (DP > MaxP) { MaxP = DP; WorstP = K; }
					for (int32 H = 0; H < 2; ++H)
					{
						const double DH = FVector::Dist(SA.MeasWorld.TransformPosition(SA.Cs[2 + H]), SB.MeasWorld.TransformPosition(SB.Cs[2 + H]));
						if (DH > MaxH) { MaxH = DH; WorstH = K; }
						MaxSH = FMath::Max(MaxSH, FVector::Dist(SA.SrcHandW[H], SB.SrcHandW[H]));
					}
					MaxSP = FMath::Max(MaxSP, FVector::Dist(SA.SrcPelvis, SB.SrcPelvis));
				}
				bDualOk = MaxP <= GDeterminismCm && MaxH <= GDeterminismCm;
				DualText = FString::Printf(TEXT(" | dual-mesh VISIBLE Manny: pelvis max %.6f cm at step %d (%s), hands max %.6f cm at step %d (%s) (<= %.3f) %s; INFO sim UEFN: pelvis max %.6f cm, hands max %.6f cm"),
					MaxP, WorstP, WorstP != INDEX_NONE ? PhaseName(A.Steps[WorstP].Phase) : TEXT("-"), MaxH, WorstH, WorstH != INDEX_NONE ? PhaseName(A.Steps[WorstH].Phase) : TEXT("-"),
					GDeterminismCm, bDualOk ? TEXT("ok") : TEXT("FAIL"), MaxSP, MaxSH);
			}
			UE_LOG(LogTheatreMontageSpike, Log,
				TEXT("%s %s: root max delta A vs B %.6f cm at step %d (%s) (<= %.3f); first step over the gate %d (%s); steps %d vs %d; hand-off steps into %d/%d idle %d/%d out %d/%d reclaim %d/%d%s"),
				IsTraversal(G.Cfg.Kind) ? *FString::Printf(TEXT("%s-P4"), TravGate()) : TEXT("S1-P6"), (Max <= GDeterminismCm && bSameLen && bSameEvents && bDualOk) ? TEXT("PASS") : TEXT("FAIL"), Max, Worst,
				Worst != INDEX_NONE ? PhaseName(A.Steps[Worst].Phase) : TEXT("-"), GDeterminismCm, FirstDiv,
				FirstDiv != INDEX_NONE ? PhaseName(A.Steps[FirstDiv].Phase) : TEXT("-"), A.Steps.Num(), B.Steps.Num(),
				A.IntoPlayStep, B.IntoPlayStep, A.IdlePlayStep, B.IdlePlayStep, A.OutPlayStep, B.OutPlayStep, A.ReclaimStep, B.ReclaimStep, *DualText);
		}

		UE_LOG(LogTheatreMontageSpike, Log, TEXT("=== MontageSpike END %s %s %sentry=%s chain=%s runs=%d%s%s ==="), ModeName(G.Cfg.Mode), Warp,
			IsTraversal(G.Cfg.Kind) ? *FString::Printf(TEXT("kind=%s montage=%s "), KindName(), *G.Cfg.VaultKey) : TEXT(""),
			EntryName(G.Cfg.Entry), ChainName(G.Cfg.Chain), G.Cfg.Runs, G.bProxyDual ? TEXT(" proxy=dual") : TEXT(""),
			G.bP7 ? *FString::Printf(TEXT(" (%s continues below)"), P7Tag()) : TEXT(""));
		if (G.bP7)
		{
			StartP7();
		}
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Console
	// -----------------------------------------------------------------------------------------------------------------

	static void Start(const TArray<FString>& Args)
	{
		static const TCHAR* Usage = TEXT("Usage: Theatre.GenAnim.MontageSpike <control|live|kinematic> <unwarped|warped> x0 y0 z0 x1 y1 z1 "
			"[entry=approach|standing|stop] [chain=crossfade|natural] [runs=1] [speed=150] [ahead=40] [away=200] [idle=2.0] [seatz=<world Z>] [box=1] "
			"[turnpos=<s>] [settlepos=<s>] [blendin=<s>] [p7slot=</world/.../chr/slot>]   (feet positions, UE cm; x1 = the SEAT for approach/standing, the STOP MARK for stop) | "
			"S1-V: ... x0 y0 z0 x1 y1 z1 kind=vault [montage=walk|run|stand|hurdle_walk] [boxat=400] [boxh=90] [boxd=30] [boxw=120] [away=150] [entry=approach|standing] [attachsrc=anim|none] "
			"(x0 = start feet, z0 = ground Z; x1 = a point further along the clear leg; attachsrc defaults to none on a dual-mesh proxy, anim otherwise) | "
			"S1-C: ... kind=climb [montage=walk|run|stand|walk_relaxed|high_walk] [boxat=500] [boxh=100 (high_walk 250)] [boxd=200] [boxw=120] [away=60] [entry=approach|standing] | "
			"S1-V-abp: [abpstate=frozen] | the rig is BP_TheatreCharacter's (dual-mesh = VisibleManny present); the P1 pawn-state seam is always on. "
			"REMOVED (refused): rig=, abpforce=, pawnstate=");
		if (G.bActive)
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("MontageSpike already running - Theatre.GenAnim.MontageSpike.Cancel stops it."));
			return;
		}
		if (GP7.bActive || TheatreGenAnimBakeCommon::IsReadbackVerifyActive())
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("The previous run's S1-P7 verify / restore is still running - wait for 'S1-P7 RESTORE'."));
			return;
		}
		if (FFixedStepClock::IsAnyEngaged())
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("FApp fixed step is owned by another run (a bake or a record spike) - not starting."));
			return;
		}
		if (Args.Num() < 8)
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("%s"), Usage);
			return;
		}
		FConfig Cfg;
		if (Args[0].Equals(TEXT("control"), ESearchCase::IgnoreCase))        { Cfg.Mode = ERmMode::Control; }
		else if (Args[0].Equals(TEXT("live"), ESearchCase::IgnoreCase))      { Cfg.Mode = ERmMode::Live; }
		else if (Args[0].Equals(TEXT("kinematic"), ESearchCase::IgnoreCase)) { Cfg.Mode = ERmMode::Kinematic; }
		else { UE_LOG(LogTheatreMontageSpike, Warning, TEXT("Unknown mode '%s'. %s"), *Args[0], Usage); return; }
		if (Args[1].Equals(TEXT("warped"), ESearchCase::IgnoreCase))         { Cfg.bWarp = true; }
		else if (!Args[1].Equals(TEXT("unwarped"), ESearchCase::IgnoreCase)) { UE_LOG(LogTheatreMontageSpike, Warning, TEXT("Unknown warp '%s'. %s"), *Args[1], Usage); return; }
		if (Cfg.Mode == ERmMode::Control && Cfg.bWarp)
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("control applies no root motion, so there is nothing to warp - use 'control unwarped'."));
			return;
		}
		Cfg.StartFeet = FVector(FCString::Atod(*Args[2]), FCString::Atod(*Args[3]), FCString::Atod(*Args[4]));
		Cfg.GoalFeet = FVector(FCString::Atod(*Args[5]), FCString::Atod(*Args[6]), FCString::Atod(*Args[7]));
		for (int32 I = 8; I < Args.Num(); ++I)
		{
			FString Key, Value;
			if (!Args[I].Split(TEXT("="), &Key, &Value))
			{
				UE_LOG(LogTheatreMontageSpike, Warning, TEXT("Bad option '%s'. %s"), *Args[I], Usage);
				return;
			}
			if (Key == TEXT("runs"))       { Cfg.Runs = FMath::Clamp(FCString::Atoi(*Value), 1, 2); }
			else if (Key == TEXT("speed")) { Cfg.SpeedCmS = FMath::Max(1.0f, FCString::Atof(*Value)); Cfg.bSpeedGiven = true; }
			else if (Key == TEXT("ahead")) { Cfg.AheadCm = FCString::Atod(*Value); }
			else if (Key == TEXT("away"))  { Cfg.AwayCm = FMath::Max(10.0, FCString::Atod(*Value)); Cfg.bAwayGiven = true; }
			else if (Key == TEXT("idle"))  { Cfg.IdleSeconds = FMath::Max(0.0, FCString::Atod(*Value)); }
			else if (Key == TEXT("seatz")) { Cfg.SeatTopZ = FCString::Atod(*Value); }
			else if (Key == TEXT("box"))   { Cfg.bBox = FCString::Atoi(*Value) != 0; }
			else if (Key == TEXT("entry"))
			{
				if (Value.Equals(TEXT("approach"), ESearchCase::IgnoreCase))      { Cfg.Entry = EEntry::Approach; }
				else if (Value.Equals(TEXT("standing"), ESearchCase::IgnoreCase)) { Cfg.Entry = EEntry::Standing; }
				else if (Value.Equals(TEXT("stop"), ESearchCase::IgnoreCase))     { Cfg.Entry = EEntry::Stop; }
				else { UE_LOG(LogTheatreMontageSpike, Warning, TEXT("Unknown entry '%s'. %s"), *Value, Usage); return; }
			}
			else if (Key == TEXT("chain"))
			{
				if (Value.Equals(TEXT("crossfade"), ESearchCase::IgnoreCase))    { Cfg.Chain = EChain::Crossfade; }
				else if (Value.Equals(TEXT("natural"), ESearchCase::IgnoreCase)) { Cfg.Chain = EChain::Natural; }
				else { UE_LOG(LogTheatreMontageSpike, Warning, TEXT("Unknown chain '%s'. %s"), *Value, Usage); return; }
			}
			else if (Key == TEXT("turnpos"))   { Cfg.TurnPosOverride = FMath::Max(0.0, FCString::Atod(*Value)); }
			else if (Key == TEXT("settlepos")) { Cfg.SettlePosOverride = FMath::Max(0.0, FCString::Atod(*Value)); }
			else if (Key == TEXT("p7slot"))    { Cfg.P7Slot = Value; }
			else if (Key == TEXT("blendin"))   { Cfg.BlendInOverride = FMath::Max(0.0, FCString::Atod(*Value)); }
			else if (Key == TEXT("kind"))
			{
				if (Value.Equals(TEXT("vault"), ESearchCase::IgnoreCase))      { Cfg.Kind = EKind::Vault; }
				else if (Value.Equals(TEXT("climb"), ESearchCase::IgnoreCase)) { Cfg.Kind = EKind::Climb; }
				else if (Value.Equals(TEXT("bench"), ESearchCase::IgnoreCase)) { Cfg.Kind = EKind::Bench; }
				else { UE_LOG(LogTheatreMontageSpike, Warning, TEXT("Unknown kind '%s'. %s"), *Value, Usage); return; }
			}
			else if (Key == TEXT("montage"))
			{
				// Validated after the loop, against the table of the kind (kind= may come after montage=).
				Cfg.VaultKey = Value.ToLower();
			}
			else if (Key == TEXT("boxat")) { Cfg.BoxAtCm = FCString::Atod(*Value); Cfg.bBoxAtGiven = true; }
			else if (Key == TEXT("boxh"))  { Cfg.BoxHeightCm = FMath::Max(1.0, FCString::Atod(*Value)); Cfg.bBoxHGiven = true; }
			else if (Key == TEXT("boxd"))  { Cfg.BoxDepthCm = FMath::Max(1.0, FCString::Atod(*Value)); Cfg.bBoxDGiven = true; }
			else if (Key == TEXT("boxw"))  { Cfg.BoxWidthCm = FMath::Max(1.0, FCString::Atod(*Value)); }
			else if (Key == TEXT("attachsrc"))
			{
				if (Value.Equals(TEXT("anim"), ESearchCase::IgnoreCase))      { Cfg.bAttachFromAnim = true; }
				else if (Value.Equals(TEXT("none"), ESearchCase::IgnoreCase)) { Cfg.bAttachFromAnim = false; }
				else { UE_LOG(LogTheatreMontageSpike, Warning, TEXT("Unknown attachsrc '%s' (anim|none). %s"), *Value, Usage); return; }
				Cfg.bAttachSrcGiven = true;
			}
			else if (Key == TEXT("rig"))
			{
				// Refused, never ignored: rig=dual built a SECOND Manny in code; on the dual BP_TheatreCharacter that would stack a
				// second visible mesh on VisibleManny. The rig now comes from the Blueprint (doc 77 P2).
				UE_LOG(LogTheatreMontageSpike, Warning,
					TEXT("REFUSED: rig=%s is removed (doc 77 P2). The rig is BP_TheatreCharacter's: a proxy with a 'VisibleManny' component runs dual-mesh (ATheatreCharacterProxy::HasDualRig / GetVisibleMesh / ProbeVisibleRetarget), one without runs single-mesh. Drop rig= from the command."),
					*Value);
				return;
			}
			else if (Key == TEXT("abpstate"))
			{
				// S1-V-abp. frozen = what the pawn reports today (nothing changes). live is REFUSED, not approximated: the values
				// the ABP reads come from BP_TheatreCharacter's Get_PropertiesForAnimation - Velocity <- NavDriver GetPlanarVelocity,
				// GroundLocation <- GetGroundLocation (private, unreflected driver fields, frozen while the driver's tick is off in
				// MONTAGE), MovementMode <- a LITERAL in the MakeStruct - and the Blueprint does not implement IsPlayingRootMotion.
				// The spike has nothing to write through; faking part of it would make the A/B measure something else.
				if (Value.Equals(TEXT("frozen"), ESearchCase::IgnoreCase)) { Cfg.bAbpStateGiven = true; }
				else if (Value.Equals(TEXT("live"), ESearchCase::IgnoreCase))
				{
					UE_LOG(LogTheatreMontageSpike, Warning,
						TEXT("REFUSED: abpstate=live needs a seam that does not exist. BP_TheatreCharacter::Get_PropertiesForAnimation fills Velocity from UTheatreNavDriverComponent::GetPlanarVelocity, GroundLocation from GetGroundLocation (private non-UPROPERTY fields CurrentPlanarVelocity / CurrentGroundLocation, not updated while the driver's tick is off in MONTAGE) and MovementMode from a literal (OnGround); it does not implement BPI IsPlayingRootMotion. Needs a C++ override on ATheatreCharacterProxy AND the Blueprint rewired to it (content edit) - see the S1-V-abp report. Run abpstate=frozen."));
					return;
				}
				else { UE_LOG(LogTheatreMontageSpike, Warning, TEXT("Unknown abpstate '%s' (frozen|live). %s"), *Value, Usage); return; }
			}
			else if (Key == TEXT("abpforce"))
			{
				UE_LOG(LogTheatreMontageSpike, Warning,
					TEXT("REFUSED: abpforce=%s is removed (doc 77 P1). Its replacement is the pawn-state seam (ATheatreCharacterProxy::SetAnimStateOverride, read by BP_TheatreCharacter::Get_PropertiesForAnimation), which the spike always sets during montages; the read-only POSE-VS-CLIP ABP-GATES line shows the mode and gates it drives. Drop abpforce= from the command."),
					*Value);
				return;
			}
			else if (Key == TEXT("pawnstate"))
			{
				UE_LOG(LogTheatreMontageSpike, Warning,
					TEXT("REFUSED: pawnstate=%s is removed (doc 77 P1 is permanent): the pawn-state seam is always on during montages (lines PAWN-STATE SET / ABP READ-BACK / CLEARED). There is no off switch. Drop pawnstate= from the command."),
					*Value);
				return;
			}
			else { UE_LOG(LogTheatreMontageSpike, Warning, TEXT("Unknown option '%s'. %s"), *Key, Usage); return; }
		}
		if (FVector::Dist2D(Cfg.StartFeet, Cfg.GoalFeet) < 50.0)
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("x0 -> x1 is %.1f cm - too short for any entry."), FVector::Dist2D(Cfg.StartFeet, Cfg.GoalFeet));
			return;
		}
		// attachsrc on a dual-mesh proxy (none; an explicit anim is refused) is resolved at spawn, where HasDualRig() is known.
		if (Cfg.Entry == EEntry::Approach && Cfg.bSpeedGiven)
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  speed= is IGNORED for entry=approach: the walk uses the clip's own walk-in speed."));
		}
		// montage= against the kind's table (vault: GVaultClips; climb: GClimbClips; the bench ignores it).
		const FClimbClip* ClimbClip = nullptr;
		if (Cfg.Kind == EKind::Climb)
		{
			for (const FClimbClip& C : GClimbClips)
			{
				ClimbClip = Cfg.VaultKey.Equals(C.Key, ESearchCase::IgnoreCase) ? &C : ClimbClip;
			}
			if (!ClimbClip)
			{
				UE_LOG(LogTheatreMontageSpike, Warning, TEXT("Unknown climb montage '%s' (walk|run|stand|walk_relaxed|high_walk). %s"), *Cfg.VaultKey, Usage);
				return;
			}
		}
		else if (Cfg.Kind == EKind::Vault)
		{
			bool bKnown = false;
			for (const FVaultClip& C : GVaultClips)
			{
				bKnown |= Cfg.VaultKey.Equals(C.Key, ESearchCase::IgnoreCase);
			}
			if (!bKnown)
			{
				UE_LOG(LogTheatreMontageSpike, Warning, TEXT("Unknown montage '%s' (walk|run|stand|hurdle_walk). %s"), *Cfg.VaultKey, Usage);
				return;
			}
		}
		if (IsTraversal(Cfg.Kind))
		{
			const TCHAR* K = Cfg.Kind == EKind::Climb ? TEXT("climb") : TEXT("vault");
			if (Cfg.Entry == EEntry::Stop)
			{
				UE_LOG(LogTheatreMontageSpike, Warning, TEXT("kind=%s takes entry=approach (default) or entry=standing, not entry=stop."), K);
				return;
			}
			if (Cfg.TurnPosOverride.IsSet() || Cfg.SettlePosOverride.IsSet())
			{
				UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  turnpos= / settlepos= are bench options - IGNORED for kind=%s (it starts at pos 0)."), K);
			}
			if (Cfg.Kind == EKind::Climb)
			{
				// S1-C defaults for whatever the command left out (see GClimbBoxAtCm). boxw keeps the vault's 120.
				Cfg.AwayCm = Cfg.bAwayGiven ? Cfg.AwayCm : GClimbAwayCm;
				Cfg.BoxAtCm = Cfg.bBoxAtGiven ? Cfg.BoxAtCm : GClimbBoxAtCm;
				Cfg.BoxDepthCm = Cfg.bBoxDGiven ? Cfg.BoxDepthCm : GClimbBoxDepthCm;
				Cfg.BoxHeightCm = Cfg.bBoxHGiven ? Cfg.BoxHeightCm : ClimbClip->DefaultBoxH;
			}
			else if (!Cfg.bAwayGiven)
			{
				Cfg.AwayCm = 150.0; // S1-V brief: "walk 150 cm on"
			}
			if (Cfg.BoxAtCm - 0.5 * Cfg.BoxDepthCm <= 0.0 || Cfg.BoxAtCm + 0.5 * Cfg.BoxDepthCm >= FVector::Dist2D(Cfg.StartFeet, Cfg.GoalFeet))
			{
				UE_LOG(LogTheatreMontageSpike, Warning, TEXT("kind=%s: the box [%.1f, %.1f] cm along the leg must lie between x0 and x1 (%.1f cm)."), K,
					Cfg.BoxAtCm - 0.5 * Cfg.BoxDepthCm, Cfg.BoxAtCm + 0.5 * Cfg.BoxDepthCm, FVector::Dist2D(Cfg.StartFeet, Cfg.GoalFeet));
				return;
			}
		}
		else if (Cfg.BlendInOverride.IsSet() && Cfg.Entry == EEntry::Approach)
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  blendin= on entry=approach changes into's blend-in from the WALK - the approach entry's validated behaviour is the asset's own blend-in."));
		}

		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!World)
		{
			UE_LOG(LogTheatreMontageSpike, Error, TEXT("No editor world."));
			return;
		}
		for (TActorIterator<AUsdStageActor> It(World); It; ++It)
		{
			if (TouchesSq01(It->RootLayer.FilePath))
			{
				UE_LOG(LogTheatreMontageSpike, Error, TEXT("REFUSED: the loaded stage %s is under sq01 - sq01 is off-limits."), *It->RootLayer.FilePath);
				return;
			}
		}
		for (TActorIterator<ATheatreCharacterProxy> It(World); It; ++It)
		{
			if (IsValid(*It))
			{
				UE_LOG(LogTheatreMontageSpike, Error, TEXT("REFUSED: a character proxy (%s) already exists in the world - delete it first."), *It->GetName());
				return;
			}
		}

		FTSTicker::GetCoreTicker().RemoveTicker(G.TickerHandle);
		G = FSpike();
		G.Cfg = Cfg;
		G.World = World;
		G.Dt = 1.0 / GHz;
		G.PreRollSteps = FMath::Max(1, FMath::RoundToInt(GPreRollSeconds / G.Dt));
		G.StandSteps = FMath::Max(1, FMath::CeilToInt(GStandSeconds / G.Dt - 1e-9));
		G.Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"));
		G.StartWall = FPlatformTime::Seconds();

		const FString X1Meaning = IsTraversal(Cfg.Kind)
			? FString::Printf(TEXT("the clear leg's direction; kind=%s montage=%s attachsrc=%s, box %.0fx%.0fx%.0f cm (h x d x w) at %.1f cm, %s%s"),
				Cfg.Kind == EKind::Climb ? TEXT("climb") : TEXT("vault"), *Cfg.VaultKey, !Cfg.bAttachSrcGiven ? TEXT("auto(none if dual-mesh, else anim)") : (Cfg.bAttachFromAnim ? TEXT("anim") : TEXT("none")), Cfg.BoxHeightCm, Cfg.BoxDepthCm, Cfg.BoxWidthCm, Cfg.BoxAtCm,
				Cfg.Entry == EEntry::Approach ? TEXT("walk at the clip's entry speed") : TEXT("walk to a stop mark"),
				Cfg.BlendInOverride.IsSet() ? *FString::Printf(TEXT(", blendin %.3f s"), Cfg.BlendInOverride.GetValue()) : TEXT(""))
			: Cfg.Entry == EEntry::Stop
			? FString::Printf(TEXT("the stop mark, seat %.1f cm ahead, walk %.0f cm/s"), Cfg.AheadCm, Cfg.SpeedCmS)
			: (Cfg.Entry == EEntry::Approach ? FString(TEXT("the seat, walk at the clip's walk-in speed"))
				: FString::Printf(TEXT("the seat, walk %.0f cm/s to the stop mark%s"), Cfg.SpeedCmS,
					Cfg.BlendInOverride.IsSet() ? *FString::Printf(TEXT(", into blendin %.3f s"), Cfg.BlendInOverride.GetValue()) : TEXT("")));
		const FString P7Text = Cfg.P7Slot.IsEmpty() ? FString() : FString::Printf(TEXT(", %s on %s"), Cfg.Kind == EKind::Climb ? TEXT("S1C-P5") : (Cfg.Kind == EKind::Vault ? TEXT("S1V-P5") : TEXT("S1-P7")), *Cfg.P7Slot);
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("=== MontageSpike BEGIN %s %s entry=%s chain=%s runs=%d | x0 %s -> x1 %s (%.1f cm; x1 = %s), idle %.2f s, reclaim walk %.0f cm%s | %.0f Hz fixed step ==="),
			ModeName(Cfg.Mode), Cfg.bWarp ? TEXT("warped") : TEXT("unwarped"), EntryName(Cfg.Entry), ChainName(Cfg.Chain), Cfg.Runs, *V3(Cfg.StartFeet), *V3(Cfg.GoalFeet),
			FVector::Dist2D(Cfg.StartFeet, Cfg.GoalFeet), *X1Meaning, Cfg.IdleSeconds, Cfg.AwayCm, *P7Text, GHz);
		{
			// P2: the class-level answer before anything spawns (the spawn re-reads HasDualRig() on the instance and acts on that).
			UClass* ProxyClass = UTheatreStageSettings::Get().SimulationProxyClass.Get();
			ProxyClass = ProxyClass ? ProxyClass : ATheatreCharacterProxy::StaticClass();
			const USkeletalMeshComponent* VisTemplate = ATheatreCharacterProxy::FindVisibleMeshTemplate(ProxyClass);
			if (VisTemplate)
			{
				UE_LOG(LogTheatreMontageSpike, Log,
					TEXT("  RIG %s is DUAL-MESH ('%s' = %s): SIM SkelComp runs montages / MotionWarping / root motion / the warp adapter; the VISIBLE mesh is measured + captured; attachsrc %s; RIG STEP0 probe at step 0 aborts if it is not retargeting."),
					*GetNameSafe(ProxyClass), *VisTemplate->GetName(), *GetPathNameSafe(VisTemplate->GetSkeletalMeshAsset()),
					Cfg.bAttachSrcGiven && Cfg.bAttachFromAnim ? TEXT("=anim WILL BE REFUSED at spawn") : TEXT("resolves to none"));
			}
			else
			{
				UE_LOG(LogTheatreMontageSpike, Warning,
					TEXT("  *** RIG %s is SINGLE-MESH (no '%s' SCS component; BP_TheatreCharacter not on the doc 77c dual-mesh setup): everything reads its one mesh. %s Continuing. ***"),
					*GetNameSafe(ProxyClass), *ATheatreCharacterProxy::VisibleMeshComponentName.ToString(),
					IsTraversal(Cfg.Kind) ? TEXT("The vault / climb will not find 'attach' on the sim mesh unless that mesh carries it (S1-V-attach compensation if attachsrc=anim, the root path if none).") : TEXT("The bench keeps the root=target path."));
			}
		}
		if (Cfg.bAbpStateGiven)
		{
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("  ABPSTATE frozen (S1-V-abp): the pawn reports what it reports today - nothing is overridden."));
		}
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("  PAWN-STATE (P1, doc 77, always on): during MONTAGE phases the proxy reports Traversing + the applied root-motion velocity + a live stage-ground trace + bIsPlayingRootMotion through ATheatreCharacterProxy's getters, read by BP_TheatreCharacter::Get_PropertiesForAnimation (doc 77a); cleared at RECLAIM and on every exit path. The PAWN-STATE ABP READ-BACK line says whether the ABP reads it; POSE-VS-CLIP ABP-GATES (read-only) logs the mode, gates and state machines on every change."));
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("  consumer order: world tick [driver -> mesh TickPose (montage root motion extracted on the GAME THREAD in Montage_Advance) -> thread-safe update + eval -> PostUpdate/notifies] -> OnWorldPostActorTick: ConsumeRootMotion -> warp -> ConvertLocalRootMotionToWorld -> actor"));
		UE_LOG(LogTheatreMontageSpike, Log,
			TEXT("  cvars: Theatre.Nav.AgentRadiusCm=%.1f AgentHeightCm=%.1f DriverSpeedCmS=%.1f Group.MarkApproachDecelCmS2=%.1f a.MotionWarping.Disable=%.0f DDCVar.ThreadSafeAnimationUpdate.Enable=%.0f a.ParallelAnimUpdate=%.0f"),
			ReadCVarFloat(TEXT("Theatre.Nav.AgentRadiusCm"), -999.0f), ReadCVarFloat(TEXT("Theatre.Nav.AgentHeightCm"), -999.0f),
			ReadCVarFloat(TEXT("Theatre.Nav.DriverSpeedCmS"), -999.0f), ReadCVarFloat(TEXT("Theatre.Nav.Group.MarkApproachDecelCmS2"), -999.0f),
			ReadCVarFloat(TEXT("a.MotionWarping.Disable"), -999.0f), ReadCVarFloat(TEXT("DDCVar.ThreadSafeAnimationUpdate.Enable"), -999.0f),
			ReadCVarFloat(TEXT("a.ParallelAnimUpdate"), -999.0f));
		if (ReadCVarFloat(TEXT("Theatre.Nav.DriverSpeedCmS"), -1.0f) > 0.0f)
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  Theatre.Nav.DriverSpeedCmS > 0 overrides the walk speed - set it to -1."));
		}

		GIntoPhaseName = Cfg.Kind == EKind::Climb ? TEXT("MONTAGE:climb") : (Cfg.Kind == EKind::Vault ? TEXT("MONTAGE:vault") : TEXT("MONTAGE:into"));
		G.ApproachAnchor = Cfg.GoalFeet; // bench: the seat. kind=vault / climb replace it with the FrontLedge ROOT target at run A's spawn.
		if (IsTraversal(Cfg.Kind))
		{
			// S1-V / S1-C: ONE montage, held in G.Into so the consumer, the kinematic clock, P2-style bookkeeping and the census
			// are the bench's own code. Its "first window" is forced to FrontLedge: the hand-off numbers are measured to it.
			const TCHAR* VaultPath = nullptr;
			if (Cfg.Kind == EKind::Climb)
			{
				for (const FClimbClip& C : GClimbClips)
				{
					VaultPath = Cfg.VaultKey.Equals(C.Key, ESearchCase::IgnoreCase) ? C.Path : VaultPath;
				}
			}
			else
			{
				for (const FVaultClip& C : GVaultClips)
				{
					VaultPath = Cfg.VaultKey.Equals(C.Key, ESearchCase::IgnoreCase) ? C.Path : VaultPath;
				}
			}
			FString VError;
			const bool bLoaded = VaultPath && LoadMontage(VaultPath, G.Into);
			const FWarpWindowInfo* FLW = bLoaded ? G.Into.Windows.FindByPredicate([](const FWarpWindowInfo& W) { return W.Target == GFrontLedge; }) : nullptr;
			if (FLW)
			{
				G.Into.WindowStart = FLW->Start;
				G.Into.WindowEnd = FLW->End;
				G.Into.WarpTargetName = GFrontLedge;
				G.Into.FirstModClass = FLW->ModClass;
				G.Into.FirstWindowEndExact = FLW->End;
				ComputeRootNumbers(G.Into, Cfg, G.Dt, G.Clip);
			}
			if (!bLoaded || !FLW || !ComputeVaultGeometry(Cfg, VError))
			{
				UE_LOG(LogTheatreMontageSpike, Error, TEXT("=== MontageSpike END ABORTED (kind=%s montage=%s): %s ==="), Cfg.Kind == EKind::Climb ? TEXT("climb") : TEXT("vault"), *Cfg.VaultKey,
					!bLoaded ? TEXT("the montage did not load (content path changed?)") : (!FLW ? TEXT("no FrontLedge MotionWarping window on it") : *VError));
				G = FSpike();
				return;
			}
			if (Cfg.Kind == EKind::Climb)
			{
				// S1-C: the ledge height the clip was AUTHORED for. GASP's 'attach' bone is the ledge marker in clip space (the
				// vault's: (0, 225.8, 100.0) at pos 0 = a 100 cm ledge 225.8 cm ahead, and it stays put in the pos-0 frame as the
				// root moves - VAULT ATTACH, 2026-10-10). Read at pos 0 on the animation skeleton, root NOT extracted (= the
				// root frame at pos 0). Second witness: the clip root's own rise over its length (a mantle ends standing on the
				// ledge, so rise ~= the ledge). The box should match; the vault's 90-vs-100 clipped the toe 7 cm.
				const UAnimSequenceBase* Seq = VaultSequence(G.Into.Montage.Get());
				USkeleton* AnimSkeleton = Seq ? Seq->GetSkeleton() : nullptr;
				FTransform RootCs;
				TArray<FTransform> Cs;
				TArray<bool> Found;
				if (AnimSkeleton)
				{
					EvalOnSkeleton(G.Into.Montage.Get(), AnimSkeleton, 0.0f, /*bExtractRootMotion=*/false, TArray<FName>{ GAttachBone }, RootCs, Cs, Found);
				}
				const bool bMarker = Found.Num() == 1 && Found[0];
				const double MarkerZ = bMarker ? Cs[0].GetLocation().Z - RootCs.GetLocation().Z : 0.0;
				const double RiseZ = G.Into.OfflineFull.GetTranslation().Z;
				const double Authored = bMarker ? MarkerZ : RiseZ;
				UE_LOG(LogTheatreMontageSpike, Log, TEXT("  CLIMB AUTHORED (%s): ledge marker 'attach' at pos 0 %s | clip root rise over its length %+.2f cm | box height %.1f cm (%s) -> %+.2f cm vs the authored ledge (|.| <= %.0f)"),
					*G.Into.Name, bMarker ? *FString::Printf(TEXT("Z %.2f cm over the pos-0 floor, %.2f cm ahead"), MarkerZ, FVector(Cs[0].GetLocation() - RootCs.GetLocation()).Size2D()) : TEXT("NOT on the animation skeleton (using the root rise)"),
					RiseZ, Cfg.BoxHeightCm, Cfg.bBoxHGiven ? TEXT("boxh=") : TEXT("default by name"), Cfg.BoxHeightCm - Authored, GClimbAuthoredTolCm);
				if (FMath::Abs(Cfg.BoxHeightCm - Authored) > GClimbAuthoredTolCm)
				{
					UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  CLIMB AUTHORED: the box is %+.1f cm off the clip's authored ledge (%.1f). The XYZ warp still puts 'attach' on the ledge, but the legs/feet are posed for %.1f cm - expect S1C-P2 to move (the vault's 90 vs 100 clipped the toe 7 cm)."),
						Cfg.BoxHeightCm - Authored, Authored, Authored);
				}
				if (RiseZ < Cfg.BoxHeightCm - 20.0)
				{
					UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  CLIMB AUTHORED: the clip's root rises only %+.1f cm over its length vs a %.1f cm box - it may NOT end standing on the top (a climb-start / catch clip?). S1C-P3 decides."),
						RiseZ, Cfg.BoxHeightCm);
				}
			}
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("  VAULT CLIP NUMBERS (%s): hand-off distance = 2D root displacement [0, FrontLedge window end %.4f] = %.2f cm; entry speed = median 2D root speed over [0, %.4f] = %.2f cm/s; %d warp window(s): %s"),
				*G.Into.Name, G.Clip.WindowEnd, G.Clip.DispToWarpEndCm, G.Clip.StraightEnd, G.Clip.WalkSpeedCmS, G.Into.Windows.Num(),
				*FString::JoinBy(G.Into.Windows, TEXT(", "), [](const FWarpWindowInfo& W) { return FString::Printf(TEXT("%s [%.4f, %.4f] %s"), *W.Target.ToString(), W.Start, W.End, *W.ModClass); }));
		}
		else
		{
			if (!LoadMontage(GIntoPath, G.Into) || !LoadMontage(GIdlePath, G.Idle) || !LoadMontage(GOutPath, G.Out))
			{
				UE_LOG(LogTheatreMontageSpike, Error, TEXT("=== MontageSpike END ABORTED: a montage did not load (content path changed?) ==="));
				G = FSpike();
				return;
			}
			if (G.Into.WindowStart < 0.0f)
			{
				UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  into has NO MotionWarping window with a Warp modifier%s"), Cfg.bWarp ? TEXT(" - the warped run will abort at the hand-off.") : TEXT("."));
			}

			// SP1b: the clip numbers every entry needs, from into's root track (pose numbers follow at run A's spawn).
			ComputeRootNumbers(G.Into, Cfg, G.Dt, G.Clip);
		}
		const FVector PathDir = (Cfg.GoalFeet - Cfg.StartFeet).GetSafeNormal2D();
		const double LegCm = FVector::Dist2D(Cfg.StartFeet, Cfg.GoalFeet);
		if (Cfg.Kind == EKind::Bench && Cfg.Entry == EEntry::Approach)
		{
			// INTERPRETATION (SP1b brief: "remaining distance to the seat warp target equals the clip's own root displacement
			// from pos 0 to the warp-window end"): the straight-line 2D root distance, compared with the 2D length of the
			// clip's displacement vector - not its path length, not its forward component. The forward/lateral split and the
			// path length are logged in the CLIP NUMBERS lines; whatever lateral part the clip has is left to the warp, and
			// the INTO line prints exactly how much the warp absorbs.
			const double WalkUp = LegCm - G.Clip.DispToWarpEndCm;
			if (G.Clip.WalkSpeedCmS < 1.0 || WalkUp <= 0.0)
			{
				UE_LOG(LogTheatreMontageSpike, Error, TEXT("REFUSED (entry=approach): x0 is %.1f cm from the seat but the hand-off distance is %.1f cm (walk-in speed %.1f cm/s) - move x0 back along the leg."),
					LegCm, G.Clip.DispToWarpEndCm, G.Clip.WalkSpeedCmS);
				G = FSpike();
				return;
			}
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("  APPROACH: hand-off at %.2f cm 2D from the seat %s, after %.2f cm of walk-up from x0 at %.2f cm/s%s."),
				G.Clip.DispToWarpEndCm, *V3(Cfg.GoalFeet), WalkUp, G.Clip.WalkSpeedCmS, WalkUp < 100.0 ? TEXT("  <-- under 100 cm: the driver may not reach the walk-in speed") : TEXT(""));
		}
		else if (Cfg.Kind == EKind::Bench && Cfg.Entry == EEntry::Standing)
		{
			// Same interpretation, from the turn: the stop mark lies on x0 -> x1 at the clip's remaining 2D displacement
			// [turn, warp end] short of the seat.
			G.StopMark = Cfg.GoalFeet - PathDir * G.Clip.DispTurnToWarpEndCm;
			G.StopMark.Z = Cfg.GoalFeet.Z;
			if (FVector::Dist2D(Cfg.StartFeet, G.StopMark) < 50.0 || G.Clip.DispTurnToWarpEndCm >= LegCm)
			{
				UE_LOG(LogTheatreMontageSpike, Error, TEXT("REFUSED (entry=standing): the stop mark %s is %.1f cm from x0 (need >= 50, along x0 -> x1)."),
					*V3(G.StopMark), FVector::Dist2D(Cfg.StartFeet, G.StopMark));
				G = FSpike();
				return;
			}
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("  STANDING: stop mark %s = seat - %.2f cm along the leg; into starts at the turn pos %.4f."),
				*V3(G.StopMark), G.Clip.DispTurnToWarpEndCm, G.Clip.TurnPos);
		}

		// S1-P7: guards + calibration now (nothing written); the commit runs after the report.
		if (!Cfg.P7Slot.IsEmpty())
		{
			FString P7Error;
			if (!TheatreGenAnimReadbackSpike::BeginExternalRecord(Cfg.P7Slot, FString(), FString::Printf(TEXT("montagespike_%s"), *G.Stamp), P7Error))
			{
				UE_LOG(LogTheatreMontageSpike, Error, TEXT("=== MontageSpike REFUSED: S1-P7 on %s: %s ==="), *Cfg.P7Slot, *P7Error);
				G = FSpike();
				return;
			}
			if (TheatreGenAnimReadbackSpike::GetExternalStepsPerFrame() != GSubsteps)
			{
				UE_LOG(LogTheatreMontageSpike, Error, TEXT("=== MontageSpike REFUSED: S1-P7 needs one stage frame per %d steps; the shot's rate gives %d. ==="),
					GSubsteps, TheatreGenAnimReadbackSpike::GetExternalStepsPerFrame());
				TheatreGenAnimReadbackSpike::AbandonExternalRecord();
				G = FSpike();
				return;
			}
			G.bP7 = true;
		}

		FString Warning;
		G.GroundIgnored = GatherCharacterComponents(World, &Warning);
		if (!Warning.IsEmpty())
		{
			UE_LOG(LogTheatreMontageSpike, Warning, TEXT("  %s"), *Warning);
		}
		UE_LOG(LogTheatreMontageSpike, Log, TEXT("  ground trace ignores %d stage character component(s)."), G.GroundIgnored.Num());

		if (!GClock.Engage(G.Dt))
		{
			UE_LOG(LogTheatreMontageSpike, Error, TEXT("FApp fixed step is owned by another run - not starting."));
			if (G.bP7)
			{
				TheatreGenAnimReadbackSpike::AbandonExternalRecord();
			}
			G = FSpike();
			return;
		}
		G.bActive = true;
		G.bPendingSpawn = true; // spawned from the core ticker once the engine loop is demonstrably on the fixed step
		G.PostTickHandle = FWorldDelegates::OnWorldPostActorTick.AddStatic(&OnPostActorTick);
		G.CleanupHandle = FWorldDelegates::OnWorldCleanup.AddStatic(&OnWorldCleanup);
		// Editor exit mid-run: restore the clock and drop the montage refs while the UObject system is still up.
		G.ExitHandle = FCoreDelegates::OnEnginePreExit.AddStatic(&OnEnginePreExit);
		G.TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&OnCoreTick));
	}

	static void Cancel(const TArray<FString>& /*Args*/)
	{
		if (!G.bActive)
		{
			UE_LOG(LogTheatreMontageSpike, Log, TEXT("MontageSpike is not running."));
			return;
		}
		Finish(TEXT("cancelled by user"), false);
	}

	static FAutoConsoleCommand GStartCmd(
		TEXT("Theatre.GenAnim.MontageSpike"),
		TEXT("SPIKE S1 (doc 71, SP1b). Montage root-motion hand-off in the 72 Hz fixed-step editor-world bake: walk -> bench "
			 "into/idle/out montages (crossfaded) -> reclaim -> walk. Usage: Theatre.GenAnim.MontageSpike <control|live|kinematic> <unwarped|warped> "
			 "x0 y0 z0 x1 y1 z1 [entry=approach|standing|stop] [chain=crossfade|natural] [runs=1] [speed=150] [ahead=40] [away=200] [idle=2.0] "
			 "[seatz=<world Z>] [box=1] [turnpos=<s>] [settlepos=<s>] [blendin=<s>] [p7slot=<slot prim>]. x1 = the SEAT (warp target) for approach/standing, "
			 "the STOP MARK for entry=stop (seat `ahead` cm beyond). S1-V: add kind=vault [montage=walk|run|stand|hurdle_walk] [boxat=400] [boxh=90] [boxd=30] [boxw=120] [away=150] [attachsrc=anim|none] - x1 = a point further along the clear leg. "
			 "S1-C: kind=climb [montage=walk|run|stand|walk_relaxed|high_walk] [boxat=500] [boxh=100] [boxd=200] [away=60] - a mantle onto a box (stage ground) the proxy stays on; gates S1C-P1..P5. "
			 "The rig is BP_TheatreCharacter's: dual-mesh when it carries 'VisibleManny' (UEFN sim + retargeted SKM_Manny measured/captured; attachsrc defaults to none). "
			 "S1-V-abp: [abpstate=frozen]; POSE-VS-CLIP lines + pose_vs_clip_* CSV columns + read-only ABP-GATES always; mesh_root_offset_z CSV column + VAULT ROOT-LAG line always. "
			 "P1 pawn-state seam always on during montages. REMOVED and refused: rig=, abpforce=, pawnstate=."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Start));

	static FAutoConsoleCommand GCancelCmd(
		TEXT("Theatre.GenAnim.MontageSpike.Cancel"),
		TEXT("Stops a running MontageSpike: restores the fixed step, destroys the proxy and the seat box."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Cancel));
}
