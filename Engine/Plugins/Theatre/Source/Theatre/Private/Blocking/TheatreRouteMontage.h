// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRouteMontage - the montage player a Route bake will use for leg events (vault / mantle / climb) and the ragdoll fall
// + get-up, LIFTED out of the two spike harnesses (doc 89 step 2 / doc 89a slice X1). Production code; nothing in the baker calls it
// yet (wiring is a later slice). The spikes (TheatreMontageSpike.cpp, TheatreRagdollSpike.cpp) now run THROUGH this file - they are
// its regression harness: their per-step CSVs and determinism lines must stay byte-identical to the pre-lift runs.
//
// RULE OF THE LIFT: arithmetic moved verbatim (same expressions, same types, same order). Logging stays in the spikes - nothing here
// logs except a refusal a caller cannot see otherwise. Every function documents which spike function it came from.
//
// WHAT IS HERE
//   Clip reading      ReadMontageFacts / ReadWarpWindow / ExtractRootMotion / CurveValueAt / ComputeRootTrackFacts / ModelTraversalStop
//                     (spike: LoadMontage minus the census, ComputeRootNumbers minus the log, the CLIMB TOP early-stop model).
//   Warp targets      BuildWarpTargets (from two ledge points + the crossing direction - GASP's FrontLedge / BackLedge / BackFloor
//                     convention, spike ComputeVaultGeometry), ComputeEngineWarpPointOffset (the warp-point offset the engine will
//                     apply, spike ComputeVaultRootTargets), ComputeRootTargets (production composite, dual-mesh proxy only),
//                     ApplyWarpTargets (one target per name, first wins - spike StartVault).
//   Hand-off          ReachedHandOff (spike PATH approach rule), TakeOffPoint (spike entry=standing stop mark), ReleaseDriver /
//                     HandRootToDriver (spike StartVault / Reclaim driver lines).
//   Consumer          FRootMotionConsumer: drains the extracted root motion every step, applies it (live / kinematic / discard),
//                     warps it through UTheatreRouteMontageWarpAdapter, owns the P4 descent (stopper guard, clip hold, ballistic,
//                     contact clamp, hand-back rule). Spike: OnPostActorTick's CONSUME + APPLY blocks, PlayMontage, the P4 block.
//   Pawn seam         WriteRootOwnerSeam (the P1 seam write, both spikes), TraceGroundUnder.
//   Ragdoll fall      ReadRagdollTrigger (spike ReadTriggerNotify), PlayReactionMontage (the trigger montage play, auto blend-out
//                     OFF), ApplyLiveRootMotion (the trigger montage's and the get-up's live consumer), StartRagdollAtTrigger,
//                     ShouldExitRagdollToGetUp, EnsureMontageRootMotionExtracted.
//
// WHAT IS NOT HERE (stays in the spikes): the phase machine, the reclaim WALK (a harness choice; a Route leg walks on to its mark
// instead), the bench chain / seat box, transient obstacle boxes, census / pose-vs-clip / ABP read-back logging, CSV + reports.
//
// INTERIM (flagged): the descent's stopper guard swaps the native pointer of GASP's BP_NotifyState_MontageBlendOut::
// Received_NotifyTick (UFunction::SetNativeFunc), exactly as the spike did. It is class-wide and one owner at a time. The planned
// replacement is a lead content edit (the stopper Blueprint reads an "airborne" seam state - CHECKPOINT-2026-10-10 B.2).
//
// Game thread only (every function touches actors, anim instances or assets), except the pure helpers marked PURE.
// UE world space, cm, Z up.
// =====================================================================================

#include "CoreMinimal.h"
#include "Actors/TheatreCharacterProxy.h"
#include "Animation/AnimMontage.h"
#include "MotionWarpingAdapter.h"
#include "UObject/StrongObjectPtr.h"
#include "TheatreRouteMontage.generated.h"

class FBoolProperty;
class FObjectPropertyBase;
class UAnimInstance;
class UAnimSequenceBase;
class UMotionWarpingComponent;
class UPrimitiveComponent;
class USkeletalMeshComponent;
class UTheatreNavDriverComponent;
struct FAnimMontageInstance;
struct FAnimNotifyEvent;
struct FAnimSegment;
struct FHitResult;

/**
 * The motion-warping adapter for a pawn with NO movement component (lifted verbatim from the montage spike's
 * UTheatreMontageSpikeWarpAdapter). UMotionWarpingComponent only warps what an owner pushes through
 * UMotionWarpingBaseAdapter::WarpLocalRootMotionDelegate; the engine ships two pushers (CMC, Mover) and ATheatreCharacterProxy has
 * neither. This adapter answers the geometry questions the modifiers ask (the same answers UMotionWarpingMoverAdapter gives,
 * MotionWarpingMoverAdapter.cpp:35-72) and exposes Warp(), which FRootMotionConsumer calls once per fixed step.
 * Create it with UMotionWarpingComponent::CreateOwnerAdapter<UTheatreRouteMontageWarpAdapter>() (outered to the component).
 */
UCLASS(Transient)
class UTheatreRouteMontageWarpAdapter : public UMotionWarpingBaseAdapter
{
	GENERATED_BODY()

public:
	void SetProxy(ATheatreCharacterProxy* InProxy);

	virtual AActor* GetActor() const override;
	virtual USkeletalMeshComponent* GetMesh() const override;

	/** The mesh component's world location = the root bone's origin = the feet (Mover adapter's rule, :35-40). */
	virtual FVector GetVisualRootLocation() const override;

	/** The mesh's offset from the actor. On the proxy: (0,0,-half height) and a -90 yaw (TheatreCharacterProxy.cpp:62-68). */
	virtual FVector GetBaseVisualTranslationOffset() const override;
	virtual FQuat GetBaseVisualRotationOffset() const override;

	/**
	 * Pushes one step of COMPONENT-LOCAL root motion through the bound UMotionWarpingComponent (window discovery,
	 * modifier update, modifier ProcessRootMotion). Returns the input unchanged when nothing is bound.
	 */
	FTransform Warp(const FTransform& LocalRootMotion, float DeltaSeconds, const FMotionWarpingUpdateContext& Context) const;

	bool IsBound() const { return WarpLocalRootMotionDelegate.IsBound(); }

private:
	/** Weak: the adapter is outered to the proxy's MotionWarping component and dies with it. */
	TWeakObjectPtr<ATheatreCharacterProxy> Proxy;
};

namespace TheatreRouteMontage
{
	// ---- constants (each: where it came from) ----------------------------------------------------------------------------------

	/** P4 descent: "grounded" = the root within this of the stage ground (spike GDescentGroundCm; see its comment for why 2 cm). */
	inline constexpr double GDescentGroundCm = 2.0;
	/** P4 ballistic gravity, cm/s^2 (spike GDescentGravityCmS2). */
	inline constexpr double GDescentGravityCmS2 = 980.0;
	/** GASP's montage stopper notify state, matched by generated-class name on the playing montage's own notifies. */
	inline constexpr const TCHAR* GDescentStopperClass = TEXT("BP_NotifyState_MontageBlendOut_C");
	/** GASP's ragdoll trigger notify (Blueprint-only class), matched by generated-class name up the class chain. */
	inline constexpr const TCHAR* GRagdollTriggerNotifyClass = TEXT("BP_AnimNotify_TriggerRagdoll_C");
	/** RULED 2026-10-11 (lead: "yes to 0.5 cm / 1°"): the ragdoll determinism tolerance - pelvis within 0.5 cm and 1 deg across two
	 *  launches. The ragdoll spike gates on these. The Route bake does NOT use them yet (design in the X1 report: a fall window). */
	inline constexpr double GRagdollDeterminismCm = 0.5;
	inline constexpr double GRagdollDeterminismDeg = 1.0;
	/** Straight walk-in: the root facing stays within this many degrees of pos 0 (spike GStraightYawDeg). */
	inline constexpr double GStraightYawDeg = 5.0;
	/** Turn start = first time after the walk-in that the root speed drops below this fraction of it (spike GTurnSpeedFraction). */
	inline constexpr double GTurnSpeedFraction = 0.5;

	/** GASP warp target names. */
	FName FrontLedgeName();
	FName BackLedgeName();
	FName BackFloorName();
	/** GASP AC_TraversalLogic reads this curve at the BackLedge / BackFloor window ends to place BackFloor. */
	FName DistanceFromLedgeCurveName();

	// ---- clip reading ------------------------------------------------------------------------------------------------------------

	/** One MotionWarping window on a montage (Warp modifiers only), times computed exactly as UMotionWarpingComponent::UpdateWithContext
	 *  does (MotionWarpingComponent.cpp:450-451 / 487-492). Spike FWarpWindowInfo. */
	struct FWarpWindow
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

	/** The numbers the player needs from one montage (spike FMontageInfo minus its notify census). */
	struct FMontageFacts
	{
		TStrongObjectPtr<UAnimMontage> Montage;
		FString Name;
		float Length = 0.0f;
		float Rate = 1.0f;          // PlayRate 1 x RateScale
		float BlendIn = 0.0f;
		/** How long before its end the montage starts its own auto blend-out (0 if auto blend-out is off). */
		float AutoBlendOutLead = 0.0f;
		bool bHasRootMotion = false;
		// The first Warp window found (montage notifies first, then the first slot's segment sequences) and its modifier.
		float WindowStart = -1.0f;
		float WindowEnd = -1.0f;
		FName WarpTargetName = NAME_None;
		bool bWindowOnlyInSegments = false;
		FString FirstModClass;
		float FirstWindowEndExact = -1.0f;
		/** Every Warp window, sorted by start. */
		TArray<FWarpWindow> Windows;
		/** Offline root motion [0, Length], component-local. */
		FTransform OfflineFull = FTransform::Identity;
	};

	/** A MotionWarping notify state with a Warp modifier -> its window (true). Seg = the segment whose sequence owns Ev (null for a
	 *  montage notify). MontagePlayLength = the montage's GetPlayLength() (the clamp for a montage notify). PURE on the asset. */
	bool ReadWarpWindow(const FAnimNotifyEvent& Ev, const FAnimSegment* Seg, float MontagePlayLength, FWarpWindow& Out);

	/** Fills Out from M (no logging). Same reads, same iteration order and the same window sort as the spike's LoadMontage. */
	void ReadMontageFacts(UAnimMontage* M, FMontageFacts& Out);

	/** Offline root motion over [A, B] (clamped to [0, Length]) - spike OfflineRm. */
	FTransform ExtractRootMotion(const FMontageFacts& M, float A, float B);

	/** UAnimationWarpingLibrary::GetCurveValueFromAnimation, mirrored (montage: the first slot's segment at T; else the asset). */
	bool CurveValueAt(const UAnimSequenceBase* Anim, FName Curve, float T, float& OutValue);

	/** The root track numbers of a walk-in clip, sampled on the bake step from pos 0 to the warp-window end (spike ComputeRootNumbers,
	 *  minus its log). Hand-off distance = DispToWarpEndCm; entry speed = WalkSpeedCmS. */
	struct FRootTrackFacts
	{
		double WindowEnd = 0.0;
		FVector DispToWarpEnd = FVector::ZeroVector;   // root at the warp-window end in the clip's pos-0 root frame
		double DispToWarpEndCm = 0.0;                  // its 2D length: the approach hand-off distance
		double YawToWarpEnd = 0.0;
		double ArcToWarpEndCm = 0.0;
		double StraightEnd = 0.0;
		FVector ApproachDirLocal = FVector(0.0, 1.0, 0.0);
		double StraightCm = 0.0;
		double WalkSpeedCmS = 0.0;                     // median root speed over the straight walk-in
		int32 StraightSamples = 0;
		double TurnThresholdCmS = 0.0;
		double TurnPos = 0.0;
		bool bTurnFromClip = false;
		FVector DispTurnToWarpEnd = FVector::ZeroVector;
		double DispTurnToWarpEndCm = 0.0;
		double YawTurnToWarpEnd = 0.0;
		FString SpeedProfile;
	};
	void ComputeRootTrackFacts(const FMontageFacts& M, double Dt, const TOptional<double>& TurnPosOverride, FRootTrackFacts& C);

	/** The climb-top early-stop model (spike CLIMB TOP, 2026-10-12): the clip stops at the START of the first GASP stopper window
	 *  (BP_NotifyState_MontageBlendOut) WHOSE CONDITION FIRES IN THE BAKE, when that comes before the montage's own auto blend-out,
	 *  else at the auto blend-out. StopAfterCm = the root's travel along the walk-in from the hand-off point to that stop;
	 *  FullAfterCm = the same to the clip's end.
	 *
	 *  The stopper's per-notify BlendOutCondition (GASP's E_TraversalBlendOutCondition), as it plays out in a Theatre bake
	 *  (2026-10-14, the sh002 standing-mantle bake: its only stopper is "With Movement Input" at 1.4212 s and the clip ran on to its
	 *  auto blend-out at 1.75 s - hand-back 1.764 s after the hand-off, preview 1.421 s):
	 *    Force Blend Out      - fires at the window start (the descent guard holds it only while the root is airborne).
	 *    With Movement Input  - the Blueprint stops the clip only while the pawn reports InputAcceleration != 0 (name table:
	 *                           NotEqual_VectorVector on S_CharacterPropertiesForAnimation's InputAcceleration, fed by the nav
	 *                           driver's GetInputAcceleration). bMovementInput false: the driver is released at the hand-off and
	 *                           stopped once the clip has blended in, so the pawn reports zero from then on - the window never fires;
	 *                           a window opening INSIDE the blend-in (driver input may still be fresh) is refused, never guessed.
	 *                           bMovementInput true (lead ruling 2026-10-14: a mantle / climb whose route goes on from the top - the
	 *                           baker holds the intent from the hand-off, UTheatreNavDriverComponent::SetHeldInputDirection): fires.
	 *    If Falling           - refused (Refusal): no listed clip carries one, and how the Blueprint's MovementMode test reads our
	 *                           Traversing seam was never measured.
	 *    anything else        - refused (Refusal): the stop cannot be predicted.
	 *  A stopper class without a BlendOutCondition property is unconditional (fires). */
	struct FTraversalStop
	{
		float StopPos = 0.0f;
		/** True = StopPos is a stopper window start that fires; false = the auto blend-out (or the clip's end). */
		bool bByStopper = false;
		double StopAfterCm = 0.0;
		double FullAfterCm = 0.0;
		/** The earliest stopper window start of ANY condition (< 0 = the clip carries none). While the root is airborne the descent
		 *  guard suppresses every stopper whatever its condition, and the consumer then self-stops the clip once grounded - so a
		 *  vault / hurdle whose first window (of any condition) opens before its touchdown hands back AT the touchdown. */
		float AnyStopperPos = -1.0f;
		/** Every stopper window, in notify order: "pos condition (fires | does not fire: why)". For the logs. */
		FString Stoppers;
		/** Non-empty = the stop cannot be modelled (an unknown condition, a With Movement Input window inside the blend-in). */
		FString Refusal;
	};
	FTraversalStop ModelTraversalStop(const FMontageFacts& M, const FVector& ApproachDirLocal, double HandOffCm, bool bMovementInput = false);

	// ---- warp targets ------------------------------------------------------------------------------------------------------------

	/** The obstacle as the warp needs it: the two top edges where the leg crosses them, the crossing direction (unit, horizontal,
	 *  INTO the obstacle - X of every warp rotation) and the floor Z beyond. The caller computes the ledge points (the spike from its
	 *  box on the leg; the Route bake from TheatreRouteCrossing's CrossPoint + CrossDirection * Depth). */
	struct FTraversalLedges
	{
		FVector FrontLedge = FVector::ZeroVector;
		FVector BackLedge = FVector::ZeroVector;
		FVector CrossDirection = FVector::ForwardVector;
		double FloorZ = 0.0;
	};

	/** One warp target (spike FVaultTarget's engine half). */
	struct FWarpTarget
	{
		FName Name = NAME_None;
		int32 Window = INDEX_NONE;                      // index into FMontageFacts::Windows
		FTransform Target = FTransform::Identity;       // the ledge target (GASP convention)
		FTransform EngineOffset = FTransform::Identity; // root relative to the warp point, as the engine computes it
		bool bEngineHasBone = false;                    // the warp-point bone is in the anim instance's required bones
		FTransform Offset = FTransform::Identity;       // the offset in effect (== EngineOffset in production)
		FTransform SentTarget = FTransform::Identity;   // what AddOrUpdateWarpTargetFromTransform receives
		FTransform RootTarget = FTransform::Identity;   // Offset * Target: where the ROOT is at the window end
	};

	/** How BackFloor was placed (for the caller's log). */
	struct FBackFloorInfo
	{
		bool bHasWindow = false;        // the montage has a BackFloor window
		bool bGasp = false;             // GASP's Distance_From_Ledge rule (else the clip-travel fallback)
		bool bHasBackLedgeWindow = false;
		float BackLedgeEnd = -1.0f;
		float BackFloorEnd = -1.0f;
		float DistAtBackLedge = 0.0f;
		float DistAtBackFloor = 0.0f;
		float FallbackFrom = 0.0f;
		double BeyondCm = 0.0;
		FVector BackFloor = FVector::ZeroVector;
		FQuat Rotation = FQuat::Identity;
	};

	/**
	 * The BackFloor distance alone (no ledges needed): fills every FBackFloorInfo field except Rotation and BackFloor - bHasWindow,
	 * the window ends, the Distance_From_Ledge reads, bGasp / FallbackFrom and BeyondCm (how far past the BACK ledge the BackFloor
	 * target sits). BuildWarpTargets calls it; so does the planner (TheatreBeatClips::ReadTraversalFacts) - one rule for both.
	 */
	void ReadBackFloorRule(const FMontageFacts& M, const FVector& ApproachDirLocal, FBackFloorInfo& Out);

	/**
	 * Every warp target the montage's windows name, from the ledges alone (spike ComputeVaultGeometry). GASP convention: rotation =
	 * MakeRotFromX(CrossDirection) for every target; FrontLedge / BackLedge on the ledges; BackFloor beyond the back ledge by
	 * |Distance_From_Ledge(BackLedge end) - Distance_From_Ledge(BackFloor end)| at FloorZ (fallback: the clip's own root travel).
	 * A window naming any other target gets none (the modifier disables itself) and is reported in OutSkippedWindows.
	 * False + OutError when no FrontLedge window exists.
	 */
	bool BuildWarpTargets(const FMontageFacts& M, const FTraversalLedges& L, const FVector& ApproachDirLocal, TArray<FWarpTarget>& OutTargets,
		FBackFloorInfo& OutBackFloor, TArray<int32>& OutSkippedWindows, FString& OutError);

	/** The root-relative-to-warp-point offset the engine's modifier caches at the window END (provider 2 bone / 1 static / else
	 *  identity), recomputed with the engine utility on this adapter. FMemMark per call (the utility extracts on FMemStack). */
	FTransform ComputeEngineWarpPointOffset(const UMotionWarpingBaseAdapter& Adapter, const FMontageFacts& M, const FWarpWindow& W);

	/** The engine's own lookup (MotionWarpingComponent.cpp:209-211): is Bone in the anim instance's required bones. */
	bool IsInRequiredBones(const UAnimInstance* Anim, FName Bone);

	/** Production composite (dual-mesh proxy: the UEFN sim mesh carries the warp-point bone). Offset = the engine's, sent target = the
	 *  ledge target, root target = offset * target. Refuses a Bone window whose bone the sim mesh's anim instance lacks (the engine
	 *  would warp the ROOT onto the ledge). NOT exercised by the spike (its single-mesh compensation path differs) - X5 must test it. */
	bool ComputeRootTargets(const UMotionWarpingBaseAdapter& Adapter, const USkeletalMeshComponent& SimMesh, const FMontageFacts& M,
		TArray<FWarpTarget>& InOutTargets, FString& OutError);

	/** One MW warp target (AddOrUpdateWarpTargetFromTransform). */
	void AddWarpTarget(UMotionWarpingComponent& MW, FName Name, const FTransform& Target);

	/** First target per name -> AddWarpTarget(Name, SentTarget), in array order (spike StartVault). Returns the indices sent, in order.
	 *  TTarget = FWarpTarget or a type derived from it (the spike's FVaultTarget). */
	template <typename TTarget>
	TArray<int32> ApplyWarpTargets(UMotionWarpingComponent& MW, const TArray<TTarget>& Targets)
	{
		TSet<FName> Done;
		TArray<int32> Sent;
		for (int32 I = 0; I < Targets.Num(); ++I)
		{
			const FWarpTarget& T = Targets[I];
			if (!Done.Contains(T.Name))
			{
				Done.Add(T.Name);
				AddWarpTarget(MW, T.Name, T.SentTarget);
				Sent.Add(I);
			}
		}
		return Sent;
	}

	/** The first target named Name, or null. */
	template <typename TTarget>
	const TTarget* FindTarget(const TArray<TTarget>& Targets, FName Name)
	{
		return Targets.FindByPredicate([Name](const TTarget& T) { return static_cast<const FWarpTarget&>(T).Name == Name; });
	}

	// ---- hand-off ----------------------------------------------------------------------------------------------------------------

	/** PURE. Spike PATH approach rule: hand off on the step whose remaining 2D root -> anchor distance is within half a step of travel
	 *  of the clip's own hand-off distance. */
	bool ReachedHandOff(double RemainingCm, double HandOffCm, float GroundSpeedCmS, double Dt);

	/** PURE. Spike entry=standing stop mark: the FrontLedge ROOT target moved back along the crossing by the hand-off distance, at Z. */
	FVector TakeOffPoint(const FVector& FrontLedgeRootTarget, const FVector& CrossDirection, double HandOffCm, double GroundZ);

	/** The driver lets go of the transform (spike StartVault): approach stop + speed limit cleared, tick off. */
	void ReleaseDriver(UTheatreNavDriverComponent& Driver);

	/** The driver takes the transform back (spike Reclaim): optional StopMovementImmediately, then tick on. */
	void HandRootToDriver(UTheatreNavDriverComponent& Driver, bool bStopMovement);

	/** The ragdoll trigger montage's freeze (spike TickMontageUntilTrigger): StopMovementImmediately, tick off. */
	void FreezeDriver(UTheatreNavDriverComponent& Driver);

	// ---- ground + pawn seam ------------------------------------------------------------------------------------------------------

	/** The stage ground under Feet, through TheatreGround::TraceStageGround, in the driver's own default probe window (up
	 *  max(AgentStepHeight, 10), down max(AgentHeight, 50)), complex, ignoring the proxy and Ignored. */
	bool TraceGroundUnder(AActor& Proxy, UTheatreNavDriverComponent& Driver, const FVector& Feet, const TArray<TWeakObjectPtr<UPrimitiveComponent>>& Ignored,
		FHitResult& OutHit);

	/**
	 * The P1 seam write of a root owner (montage / get-up consumer): Mode, Velocity, bIsPlayingRootMotion, and the stage ground traced
	 * under the driver's feet (FallbackGround when the trace misses or there is no driver). Returns true when the trace hit.
	 */
	bool WriteRootOwnerSeam(ATheatreCharacterProxy& Proxy, ETheatrePawnModeOverride Mode, bool bIsPlayingRootMotion, const FVector& Velocity,
		const FVector& FallbackGround, const TArray<TWeakObjectPtr<UPrimitiveComponent>>& Ignored, FTheatrePawnAnimOverride& OutWritten, FHitResult& OutHit);

	// ---- root motion -------------------------------------------------------------------------------------------------------------

	/** CMC's application: the actor moves by WorldT and turns by DeltaRot (pre-multiplied), no sweep, no teleport. */
	void MoveActorByRootMotion(AActor& Actor, const FVector& WorldT, const FQuat& DeltaRot);

	/** Live consumer step (ragdoll trigger montage / get-up): component-local root motion -> world -> MoveActorByRootMotion. Returns
	 *  the world delta (translation = what moved the actor). */
	FTransform ApplyLiveRootMotion(AActor& Actor, USkeletalMeshComponent& Mesh, const FTransform& LocalRootMotion);

	/** UAnimInstance::RootMotionMode is private with no getter; read through reflection. -1 = unreadable. */
	int32 ReadRootMotionMode(const UAnimInstance* Anim);

	/** A mode that extracts no MONTAGE root motion is switched to RootMotionFromMontagesOnly; MontagesOnly / Everything are left alone
	 *  (switching would change how the locomotion graph evaluates). True = it switched; OutPrevious = the mode it found (-1 unreadable). */
	bool EnsureMontageRootMotionExtracted(UAnimInstance& Anim, int32& OutPrevious);

	/** The incoming asset's own blend-in, as Montage_Play builds it (AnimInstance.cpp:2837-2843). */
	FMontageBlendSettings OwnBlendIn(const UAnimMontage& M);

	/** The P4 descent state (spike FSpike::FDescent). Public: the owner reads it for its log and run data. */
	struct FDescentState
	{
		// The stopper guard (class-wide UFunction native pointer; only the owner's calls are ever skipped).
		TWeakObjectPtr<UFunction> HookFn;
		FNativeFuncPtr HookOrig = nullptr;
		bool bHooked = false;
		const FObjectPropertyBase* MeshParam = nullptr;  // Received_NotifyTick's MeshComp
		const FObjectPropertyBase* AnimParam = nullptr;  // ... and Animation (the notify's owning asset)
		const FBoolProperty* RetParam = nullptr;
		int32 HookNonGameThread = 0;
		// Ground under the root after each owned step's APPLY.
		bool bGroundHit = false;
		double OverCm = 0.0;
		double GroundZ = 0.0;
		bool bAirborne = false;
		// The descent itself.
		bool bActive = false;
		bool bSuppressed = false;
		bool bHold = false;
		bool bBallistic = false;
		bool bSelfStopped = false;
		const FMontageFacts* Src = nullptr;
		int32 StartStep = INDEX_NONE;
		float StartPos = -1.0f;
		double StartZ = 0.0, StartOverCm = 0.0;
		int32 Suppressions = 0;
		int32 ClipHoldSteps = 0, BallisticSteps = 0;
		float HoldPos = 0.0f;
		int32 HoldStartStep = INDEX_NONE;
		float HoldStartPos = -1.0f;
		/** The position the montage stopped at when the hold began, before the clamp to [0, Length] (the owner's HOLD line). */
		float HoldStopPos = -1.0f;
		double VzCmS = 0.0;
		FVector VhCmS = FVector::ZeroVector;
		FVector LastAppliedVel = FVector::ZeroVector;
		int32 GroundedStep = INDEX_NONE;
		int32 ClampSteps = 0;
		double MaxClampCm = 0.0;
	};

	/** What installing the stopper guard did (for the owner's log). */
	struct FStopperHookReport
	{
		enum class EResult : uint8 { NotApplicable, Refused, Installed };
		EResult Result = EResult::NotApplicable;
		FString Why;
		UClass* Stopper = nullptr;
		UFunction* Fn = nullptr;
	};

	/** Where a step's root motion comes from (spike ERmMode: control / live / kinematic). */
	enum class EConsumeMode : uint8 { Discard, Live, Kinematic };

	/** The P4 hand-back decision (spike DescentHandBack's branches). */
	enum class EHandBack : uint8
	{
		Keep,               // the montage is active (or the descent continues): keep ownership
		SelfStopped,        // grounded after a suppressed stop, the stopper did not stop it: stopped here with the asset's blend-out -> hand back
		HoldGrounded,       // the hold reached the ground (or lost it: bGroundHit false) -> hand back
		HoldStarted,        // stopped by the engine while airborne: the consumer drives the root from the clip's track -> keep
		StillDescending,    // holding, still airborne -> keep
		StopperFired,       // the descent was active and the stopper's own stop came once grounded -> hand back
		NoDescent,          // stopped while grounded (or over no known ground): nothing held -> hand back
	};

	/**
	 * The root-motion consumer. One per character, per run. The owner calls, every post-actor tick (after the world tick, the mesh
	 * tick and its parallel work):
	 *     Drain()                                  - FIRST, every step incl. pre-roll (nothing else drains ExtractedRootMotion)
	 *     ApplyStep()                              - while the owner owns the root (SetOwnsRoot(true))
	 *     EvaluateHandBack() + FinishDescent()     - where the montage would hand back
	 *     NoteRootMotionInstance()                 - LAST: who extracts next tick
	 * and SetUpcomingStep(next step index) once the step index is known (the stopper guard's descent start step).
	 */
	class FRootMotionConsumer
	{
	public:
		struct FDrained
		{
			const UAnimMontage* LiveSrc = nullptr;
			const FAnimMontageInstance* LiveInst = nullptr;
			float LivePrev = -1.0f;
			float LiveCur = -1.0f;
			bool bHasRootMotion = false;
			FTransform Extracted = FTransform::Identity;
		};

		struct FStepOut
		{
			bool bHaveSource = false;
			const UAnimMontage* AppliedSrc = nullptr;
			float AppliedPrev = -1.0f;
			float AppliedCur = -1.0f;
			FTransform PreWarpLocal = FTransform::Identity;
			FTransform AppliedLocal = FTransform::Identity;
			FVector WorldDeltaT = FVector::ZeroVector;
			double WorldDeltaYaw = 0.0;
			/** The descent's per-step events, exactly the spike's CSV text (" DESCENT:clip", " DESCENT:ballistic", contact, suppressed). */
			FString DescentEvents;
			/** This step entered the ballistic phase; the values at entry (the spike's BALLISTIC line). */
			bool bBallisticStarted = false;
			double BallisticStartVzCmS = 0.0;
			FVector BallisticStartVhCmS = FVector::ZeroVector;
			float BallisticClipLength = 0.0f;
			double BallisticStartOverCm = 0.0;
		};

		FRootMotionConsumer() = default;
		/** Copyable (the spike resets its whole state struct by assignment). A copy never owns the stopper guard. */
		FRootMotionConsumer(const FRootMotionConsumer&) = default;
		FRootMotionConsumer& operator=(const FRootMotionConsumer&) = default;
		~FRootMotionConsumer();

		void Configure(EConsumeMode InMode, bool bInWarp, double InDt);
		/** Per run: drops the previous run's state (uninstalls the guard first), binds the proxy, adapter and the ground ignore list. */
		void BeginRun(ATheatreCharacterProxy* InProxy, UTheatreRouteMontageWarpAdapter* InAdapter, const TArray<TWeakObjectPtr<UPrimitiveComponent>>& InGroundIgnored);
		/** Every exit path: the guard is never left installed. Idempotent. */
		void EndRun();

		FDrained Drain(USkeletalMeshComponent& Skel, UAnimInstance* Anim);

		/** The owner owns the root (the spike: a MONTAGE phase). The stopper guard only acts while this is true. */
		void SetOwnsRoot(bool bOwns) { bOwnsRoot = bOwns; }
		bool OwnsRoot() const { return bOwnsRoot; }
		/** The step index the NEXT post-actor tick will record (the guard runs inside that world tick). */
		void SetUpcomingStep(int32 Step) { UpcomingStep = Step; }

		/** Montage_PlayWithBlendSettings with the asset's own blend-in (or BlendInOverride), stopping all montages; a root-motion
		 *  montage becomes the kinematic source from Step + 1 and gets the stopper guard. False = the play was refused.
		 *  bWarpThisClip false (doc 95 C4a, a paired takedown clip): this clip's root motion is applied UNWARPED even on a consumer
		 *  configured to warp (the characters are placed exactly; the clip's interaction-warp windows have no target). Default true =
		 *  the traversal behaviour, unchanged. */
		bool PlayMontage(UAnimInstance& Anim, const FMontageFacts& M, int32 Step, float StartPos, const TOptional<double>& BlendInOverride,
			FMontageBlendSettings& OutSettings, FStopperHookReport& OutHook, bool bWarpThisClip = true);

		void ApplyStep(ATheatreCharacterProxy& Actor, USkeletalMeshComponent& Skel, UTheatreNavDriverComponent& Driver, UAnimInstance& Anim,
			const FDrained& In, int32 Step, FStepOut& Out);

		/** OutSelfStopBlendSeconds: the blend-out used by a SelfStopped stop. The owner logs + records, then calls FinishDescent on a
		 *  hand-back that ends an active descent (SelfStopped, HoldGrounded, StopperFired). */
		EHandBack EvaluateHandBack(UAnimInstance& Anim, const FMontageFacts& M, const UAnimMontage* AppliedSrc, float AppliedCur, const FVector& MeshLocation,
			int32 Step, float& OutSelfStopBlendSeconds);
		void FinishDescent();

		/** RECLAIM: the kinematic source is dropped. (Ownership itself is SetOwnsRoot.) */
		void DropKinematicSource() { KinSrc = nullptr; }

		/** 2026-11-11 (vault-then-drop): while set, the stopper guard treats the root as AIRBORNE whatever the ground probe says - the
		 *  clip of a vault over a lower far side must play its track to the planned hand-off to the fall, and over a drop deeper than the
		 *  probe's reach the probe misses ("unknown, not airborne") and GASP's stopper would end it early. Set only by the Route baker for
		 *  that clip; cleared (with ClearDescentAfterFallHandOff) when the fall takes the root; reset by BeginRun / EndRun. False = every
		 *  other clip, exactly as before. */
		void SetForceAirborne(bool bForce) { bForceAirborne = bForce; }
		bool IsForceAirborne() const { return bForceAirborne; }
		/** 2026-11-11 (vault-then-drop): the clip handed the root to the fall - the descent the forced suppression opened is over (active,
		 *  hold, ballistic, suppressed, grounded step, source cleared); the guard's installation is kept. Only the vault-then-drop calls it. */
		void ClearDescentAfterFallHandOff();
		void NoteRootMotionInstance(UAnimInstance& Anim);

		FDescentState& Descent() { return DescentState; }
		const FDescentState& Descent() const { return DescentState; }
		const TArray<TWeakObjectPtr<UPrimitiveComponent>>& GroundIgnored() const { return Ignored; }

		void UninstallStopperHook();

		/** Called on the FIRST suppressed stop of a descent (the owner's log). Context = the notify state instance. */
		TFunction<void(const FRootMotionConsumer& Consumer, const UObject* Asset, const UObject* Context)> OnSuppressedStop;

	private:
		void InstallStopperHook(const FMontageFacts& M, FStopperHookReport& OutReport);
		void UpdateDescentGround(ATheatreCharacterProxy& Actor, UTheatreNavDriverComponent& Driver, int32 Step);
		double ClampDescentStep(ATheatreCharacterProxy& Actor, UTheatreNavDriverComponent& Driver, FVector& WorldT);
		const FMontageFacts* FactsFor(const UObject* Asset) const;
		static void StopperThunk(UObject* Context, FFrame& Stack, RESULT_DECL);

		EConsumeMode Mode = EConsumeMode::Live;
		bool bWarp = false;
		double Dt = 1.0 / 72.0;
		TWeakObjectPtr<ATheatreCharacterProxy> Proxy;
		TWeakObjectPtr<UTheatreRouteMontageWarpAdapter> Adapter;
		TArray<TWeakObjectPtr<UPrimitiveComponent>> Ignored;
		bool bOwnsRoot = false;
		int32 UpcomingStep = 0;
		const UAnimMontage* LiveSrc = nullptr;
		const FMontageFacts* KinSrc = nullptr;
		/** PlayMontage's bWarpThisClip for the current kinematic source (doc 95 C4a). */
		bool bKinWarp = true;
		/** SetForceAirborne (2026-11-11, vault-then-drop). */
		bool bForceAirborne = false;
		int32 KinFirstStep = 0;
		float KinStartPos = 0.0f;
		TArray<const FMontageFacts*> Played;
		FDescentState DescentState;

		/** The one consumer whose guard is installed (the hook is class-wide). */
		static FRootMotionConsumer* GStopperOwner;
	};

	// ---- ragdoll fall + get-up ---------------------------------------------------------------------------------------------------

	/** True iff C is (or derives from) the class named Name (generated-class name, e.g. BP_..._C). */
	bool ClassChainNamed(const UClass* C, const TCHAR* Name);

	/** What ReadRagdollTrigger read besides the trigger itself (for the caller's TRIGGER line). */
	struct FRagdollTriggerRead
	{
		FString NotifyObjectName;
		int32 TrackIndex = INDEX_NONE;
		float TriggerTimeOffset = 0.0f;
		/** Properties not found by name, each with the default used. */
		TArray<FString> Missing;
	};

	/** doc 78 §2.5: the trigger notify read off the montage ASSET - exactly one BP_AnimNotify_TriggerRagdoll on the montage's own
	 *  track (zero, several, or one on a segment's sequence = false + OutError). Its StopActiveMontages / MontageBlendOut /
	 *  Ragdoll_InjuryState by reflection, names matched ignoring spaces, underscores and case. Spike ReadTriggerNotify minus its log. */
	bool ReadRagdollTrigger(UAnimMontage& M, FTheatreRagdollTrigger& Out, FRagdollTriggerRead& OutRead, FString& OutError);

	/** The reaction montage: Montage_PlayWithBlendSettings with its own blend-in from pos 0 (stopping all montages), then auto
	 *  blend-out OFF on the played instance (2026-10-12: the shove starts blending out before its notify - the hand-off jerk). Returns
	 *  Montage_PlayWithBlendSettings' result (<= 0 = refused). */
	float PlayReactionMontage(UAnimInstance& Anim, UAnimMontage& M, FMontageBlendSettings& OutSettings);

	/** PURE. The trigger rule: the first step whose montage position is at/after the notify time (doc 78 §2.5). */
	inline bool ReachedRagdollTrigger(float MontagePos, float NotifyTimeSec) { return MontagePos >= NotifyTimeSec; }

	/** ARM: the trigger with the montage position actually reached (GetInstanceForMontage - incl. blending out) -> StartRagdoll. */
	bool StartRagdollAtTrigger(ATheatreCharacterProxy& Proxy, const FTheatreRagdollTrigger& Trigger, const UAnimMontage* Montage);

	/** PURE. The get-up exit rule: the proxy reports at rest, or its settle cap was reached. */
	bool ShouldExitRagdollToGetUp(const FTheatreRagdollStats& Stats);
}
