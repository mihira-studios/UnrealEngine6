// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// ATheatreCharacterProxy — the nav-driven simulation dummy, as an APawn.
//
// WHY THIS EXISTS AS A SEPARATE CLASS, AND WHY IT IS A PAWN.
//
// SandboxCharacter_Mover_ABP — the locomotion ABP Theatre consumes — calls TryGetPawnOwner()
// (AnimInstance.h:465), which returns APawn*. It then asks that pawn for
// S_CharacterPropertiesForAnimation through BPI_SandboxCharacter_Pawn. The result of that call
// sets HasMover, and HasMover GATES BOTH BlueprintUpdateAnimation AND
// BlueprintThreadSafeUpdateAnimation.
//
// So on an AActor the ABP does not degrade — it does nothing at all, silently, with a valid mesh
// in its reference pose and no error anywhere. ATheatreActor is `public AActor`, which is why the
// locomotion route was blocked on something that looked like a Blueprint-wrapper problem and was
// actually a base-class problem.
//
// THE ALTERNATIVE WAS TO RE-PARENT ATheatreActor ONTO APawn, which is one line and leaves every
// existing consumer compiling (an APawn is an AActor). The lead ruled for a separate class on
// 2026-09-22 to keep ATheatreActor untouched. The cost of that ruling, recorded here so it is not
// rediscovered: TheatreWaypointTake.cpp:165 calls MakeCharacter on an ATheatreActor, so the
// waypoint-take path keeps spawning a proxy the locomotion ABP cannot drive. Anything that wants
// animation must come through THIS class.
//
// A BLUEPRINT CHILD IS REQUIRED, NOT OPTIONAL. C++ cannot implement a Blueprint interface, and
// BPI_SandboxCharacter_Pawn is one. The BP child implements it, assembles
// S_CharacterPropertiesForAnimation from the getters below, and exposes the predictor. Point
// UTheatreStageSettings::SimulationProxyClass at that BP or the drive spawns this bare C++ class
// and the ABP stays gated off.
//
// THE COMPONENT GRAPH IS DELIBERATELY IDENTICAL TO ATheatreActor's, including the single
// INavMovementInterface implementer rule: UTheatrePathFollowingComponent resolves it via
// FindComponentByInterface, first-match-wins by construction order, so a second implementer
// silently steals the binding and presents as "PathFollowing never reached the driver".
// =====================================================================================

#include "CoreMinimal.h"
#include "Animation/AnimMontage.h" // FMontageBlendSettings (FTheatreRagdollTrigger)
#include "GameFramework/Pawn.h"

#include "TheatreCharacterProxy.generated.h"

class UBoxComponent;
class UMotionWarpingComponent;
class UPathFollowingComponent;
class USkeletalMesh;
class USkeletalMeshComponent;
class UTheatreNavDriverComponent;

/**
 * P1 (doc 77): the movement mode the pawn reports to the locomotion ABP while something other than the nav driver owns
 * the root. None = no override (the pawn reports exactly what it reported before P1). Plain C++ on purpose - the
 * Blueprint reads IsTraversing(), not this enum (see IsTraversing for why).
 */
enum class ETheatrePawnModeOverride : uint8
{
	None,
	/** A root-motion montage owns the root (GASP's E_MovementMode "Traversing" - foot placement, pinning and the world-Z damper off). */
	Traversing,
	// doc 78 §2.2 (2026-10-11). APPENDED - None = 0 and Traversing = 1 keep their values. The Blueprint does not read this enum:
	// Movement Mode = Ragdoll comes from IsRagdoll() (see there).
	/** The ragdoll owns the root: written by StartRagdoll, Velocity / GroundLocation filled every step by the actor follow. */
	Ragdoll,
	/** The get-up montage owns the root; reports OnGround to the ABP (doc 78 Q5), the consumer's velocity / ground still apply.
	 *  Declared for the get-up slice (blocked on doc 78 Q1); nothing writes it yet. */
	GetUp,
};

/** P1 (doc 77): the montage consumer's view of the pawn while it owns the root. Only read when Mode != None. */
struct FTheatrePawnAnimOverride
{
	ETheatrePawnModeOverride Mode = ETheatrePawnModeOverride::None;
	/** World cm/s: the root motion the consumer APPLIED on its last step (CMC/Mover report the same: post-move velocity). */
	FVector Velocity = FVector::ZeroVector;
	/** World cm: the stage ground under the root, traced live by the consumer (the driver's own probe is off). */
	FVector GroundLocation = FVector::ZeroVector;
	bool bIsPlayingRootMotion = false;
};

/**
 * doc 78 §2.2 / §2.5: what fired a ragdoll, read by the CALLER off the trigger notify instance on the montage asset (matched by
 * class NAME - BP_AnimNotify_TriggerRagdoll is Blueprint-only, there is no C++ type to cast to, and its own Received_Notify casts
 * to GASP's character and does nothing on this pawn, doc 78 T5). Optional: StartRagdoll(nullptr) is a plain trigger (console /
 * spike step), with no montage handling at all.
 */
struct FTheatreRagdollTrigger
{
	/** The notify's class (e.g. BP_AnimNotify_TriggerRagdoll_C). Logged. */
	FName SourceNotifyClass = NAME_None;
	/** The montage the notify sits on, its montage-time trigger (s), and the position the caller had reached when it fired. Logged. */
	FString MontageName;
	float NotifyTimeSec = -1.0f;
	float MontagePositionSec = -1.0f;
	/** GASP T6 step 1 (the notify's StopActiveMontages): Montage_StopWithBlendSettings(MontageBlendOut) on every active montage of
	 *  the SIM anim instance. False = the montage keeps playing; it then reaches only bones that have no body (doc 78 §2.2). */
	bool bStopActiveMontages = false;
	FMontageBlendSettings MontageBlendOut;
	/** GASP T6 step 2 (the notify's Ragdoll_InjuryState, enum entry name). LOGGED ONLY: in GASP it drives the PCC and the ABP's
	 *  ragdoll poses through Get_PropertiesForRagdoll, which BP_TheatreCharacter answers with defaults (doc 78 A3). */
	FString InjuryState;
};

/** Per-ragdoll counters kept by the pose tick (follow + rest). Reset by StartRagdoll, KEPT after StopRagdoll for the caller's report. */
struct FTheatreRagdollStats
{
	/** Pose blend ticks since StartRagdoll: 1 = the first world tick whose physics step simulated the bodies. */
	int32 Steps = 0;
	int32 FollowSteps = 0;
	/** Follow steps with no stage ground under the pelvis body (Z held, GroundLocation kept). */
	int32 FollowGroundMisses = 0;
	double MaxFollowStepCm = 0.0;
	/** doc 78 S2-P10: pelvis body world position immediately before vs after the collider move, max over the ragdoll. See TickRagdollFollow. */
	double MaxBodyDragCm = 0.0;
	FVector LastFollowGround = FVector::ZeroVector;
	/** Rest detector (doc 78 §2.7, the doc 71 default while Q2 is unread). */
	int32 QuietSteps = 0;
	/** The first step of the quiet run that reached the hold, and the step the hold completed. INDEX_NONE = not at rest (yet). */
	int32 RestOnsetStep = INDEX_NONE;
	int32 RestStep = INDEX_NONE;
	bool bSettleCapReached = false;
	double LastPelvisSpeedCmS = 0.0;
	double LastMaxBodySpeedCmS = 0.0;
};

/** Which half of the ragdoll pose path a FTheatreRagdollPoseTickFunction runs. See ATheatreCharacterProxy::StartRagdoll. */
enum class ETheatreRagdollPoseStage : uint8
{
	/** physics -> bones blend into the SIM mesh's editable component-space buffer (serial or parallel, per a.ParallelBlendPhysics). */
	Blend,
	/** The one buffer flip the editor world skips; prerequisite: Blend (so a parallel blend has completed). */
	Flip,
};

/**
 * SP2 production pose path (checkpoint 2026-10-10 A.3): one stage of the SIM mesh's ragdoll pose, ticked by the proxy in
 * TG_PostPhysics while it ragdolls. Registered with the proxy's tick functions, DISABLED unless ragdolling.
 */
USTRUCT()
struct THEATRE_API FTheatreRagdollPoseTickFunction : public FTickFunction
{
	GENERATED_BODY()

	/** The owning proxy. Not a UPROPERTY: this struct is a member of it and cannot outlive it. */
	class ATheatreCharacterProxy* Target = nullptr;

	ETheatreRagdollPoseStage Stage = ETheatreRagdollPoseStage::Blend;

	virtual void ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override;
	virtual FString DiagnosticMessage() override;
	virtual FName DiagnosticContext(bool bDetailed) override;
};

template<>
struct TStructOpsTypeTraits<FTheatreRagdollPoseTickFunction> : public TStructOpsTypeTraitsBase2<FTheatreRagdollPoseTickFunction>
{
	enum
	{
		WithCopy = false // EngineBaseTypes.h: it is unsafe to copy FTickFunctions
	};
};

UCLASS(Blueprintable, BlueprintType, ClassGroup = (Theatre), meta = (DisplayName = "Theatre Character Proxy"))
class THEATRE_API ATheatreCharacterProxy : public APawn
{
	GENERATED_BODY()

public:
	ATheatreCharacterProxy();

	/**
	 * Dresses the proxy in Mesh, OVERRIDING the Blueprint's default. The mesh component itself is a
	 * default subobject and always exists; this no longer creates anything.
	 *
	 * Null Mesh keeps whatever the Blueprint child set on SkelComp. The anim class is replaced only
	 * if UTheatreStageSettings::SimulationAnimBlueprintClass is set - otherwise the Blueprint's
	 * stays. Same call shape as ATheatreActor::MakeCharacter, so per-character meshes (a USD
	 * character's own skeletal mesh, as TheatreWaypointTake passes) still go through here.
	 */
	UFUNCTION(BlueprintCallable, Category = "Theatre")
	void MakeCharacter(USkeletalMesh* Mesh);

	// BlueprintThreadSafe ON BOTH, because the consumer is a thread-safe function.
	//
	// The Blueprint child implements Get_PropertiesForAnimation, which the locomotion ABP may call
	// from BlueprintThreadSafeUpdateAnimation. A Blueprint function marked Thread Safe admits only
	// thread-safe-callable nodes, so an accessor without this meta is a compile error inside it - and
	// the workaround someone would reach for (caching the component in a variable set at BeginPlay)
	// reintroduces an initialisation order that only holds while GAllowActorScriptExecutionInEditor
	// is true. Both of these read a default subobject that exists from construction, so there is
	// nothing to race on.
	UFUNCTION(BlueprintPure, Category = "Theatre", meta = (BlueprintThreadSafe))
	UTheatreNavDriverComponent* GetNavDriver() const { return NavDriver; }

	/** The SIM mesh (== GetSimMesh()). Kept for existing callers; new code names SIM or VISIBLE explicitly. */
	UFUNCTION(BlueprintPure, Category = "Theatre", meta = (BlueprintThreadSafe))
	USkeletalMeshComponent* GetSkeletalMesh() const { return SkelComp; }

	// =================================================================================================
	// P2 DUAL-MESH PROXY (doc 77 §P2; audit .crew/design/77b-p2-mesh-audit.md). GASP's
	// RetargetedCharacters/BP_Manny architecture: SkelComp is the hidden SIM mesh (SKM_UEFN_Mannequin on the
	// locomotion ABP - montages, MotionWarping, root motion, pose search); a child SkeletalMeshComponent named
	// exactly VisibleMeshComponentName ("VisibleManny") is the VISIBLE mesh (SKM_Manny on ABP_GenericRetarget,
	// retargeting from its parent). With NO such child (the pre-P2 Blueprint) both accessors return SkelComp and
	// nothing below runs: no warning, no setting touched.
	//
	// Same thread-safety argument as GetSkeletalMesh: SkelComp is a default subobject; VisibleMeshComp is written
	// once in PostInitializeComponents, before the first anim update, and never again.
	// =================================================================================================

	/** The mesh that RUNS the animation: locomotion ABP, montages, warping, root motion, pose search, trajectory frame. */
	UFUNCTION(BlueprintPure, Category = "Theatre", meta = (BlueprintThreadSafe))
	USkeletalMeshComponent* GetSimMesh() const { return SkelComp; }

	/** The mesh that is SEEN: rendering, capture, measurement, bounds, stage-skeleton match. SkelComp without a dual rig. */
	UFUNCTION(BlueprintPure, Category = "Theatre", meta = (BlueprintThreadSafe))
	USkeletalMeshComponent* GetVisibleMesh() const { return VisibleMeshComp ? VisibleMeshComp.Get() : SkelComp.Get(); }

	/** True when the Blueprint carries the visible child (GetVisibleMesh() != GetSimMesh()). */
	bool HasDualRig() const { return VisibleMeshComp != nullptr; }

	/**
	 * Step-0 "is the visible mesh retargeting" probe (port of the montage spike's ProbeDualRig). Logs one RIG STEP0
	 * line; WARNING when the visible mesh's AnimNode_RetargetPoseFromMesh does not hold the retargeter named by the
	 * component's first tag with the sim mesh as its resolved source - i.e. the visible mesh is in its reference pose.
	 * Call it once the anim has had time to settle (ABP_GenericRetarget loads its retargeter ASYNC: "a few frames of
	 * t-pose"), e.g. the baker's record step 0, after the pre-roll. Read-only. No dual rig: returns true, logs nothing.
	 */
	bool ProbeVisibleRetarget(const TCHAR* Context) const;

	/** The exact component name PostInitializeComponents looks for (the Blueprint's variable name). */
	static const FName VisibleMeshComponentName;

	/**
	 * P3: the CLASS-level counterpart of GetVisibleMesh(), for code that must know the visible mesh before anything is
	 * spawned (the baker's calibration source, the solver fingerprint). Returns the Blueprint's SCS TEMPLATE named
	 * VisibleMeshComponentName (inheritable-component overrides applied), or null for a single-mesh class.
	 *
	 * NOT the CDO's components: a Blueprint CDO does not own SCS-added components, so GetVisibleMesh() on a CDO always
	 * falls back to SkelComp - exactly the silent wrong answer this exists to avoid. Same exact-name rule as
	 * SetupDualRig, so "template found" == "a spawned instance has HasDualRig()" (the baker cross-checks it at step 0).
	 */
	static const USkeletalMeshComponent* FindVisibleMeshTemplate(UClass* ProxyClass);

	UBoxComponent* GetCollider() const { return Collider; }

	/** Sizes the collider AND re-seats the mesh on its base. Use this, not Collider->SetBoxExtent:
	 *  the collider's origin is its CENTRE, the mesh's is its FEET, so the mesh must sit at
	 *  -HalfHeight. Sizing the box alone leaves the mesh floating by exactly the half-height. */
	void SetAgentExtent(float RadiusCm, float HalfHeightCm);

	void SetLinkedPrim(FString InPrimPath) { LinkedPrim = InPrimPath; }
	FString GetLinkedPrim() const { return LinkedPrim; }

	// =================================================================================================
	// P1 PAWN STATE SEAM (doc 77 §P1). What BP_TheatreCharacter::Get_PropertiesForAnimation reads for
	// MovementMode / Velocity / GroundLocation. Written by the montage consumer while a montage owns the root;
	// unset otherwise, and UNSET IS THE PRE-P1 PAWN, value for value: IsTraversing() false (the BP selects
	// OnGround, its old literal), GetAnimVelocity() = NavDriver->GetPlanarVelocity(), GetAnimGroundLocation() =
	// NavDriver->GetGroundLocation(). No CVar, no constant - nothing here enters the solver fingerprint, and a
	// bake that never sets the override (the GenAnim baker) reads exactly what it read before.
	//
	// THREADING - GAME THREAD ONLY, BOTH SIDES, AND THE GETTERS ARE DELIBERATELY *NOT* BlueprintThreadSafe.
	// The only reader is Get_PropertiesForAnimation, and the locomotion ABP calls it on the game thread only:
	//  * SandboxCharacter_Mover_ABP fetches it in Update_PropertiesFromCharacter, from BlueprintUpdateAnimation
	//    (UAnimInstance::UpdateAnimation, game thread); its thread-safe functions read the ABP's own copy
	//    (CharacterProperties). Name table: Update_PropertiesFromCharacter, CallFunc_Get_PropertiesForAnimation_ReturnValue.
	//  * The compiler enforces it: a graph with BlueprintThreadSafe metadata (BlueprintThreadSafeUpdateAnimation and
	//    everything it calls) gets "Non-thread safe function @@ called from thread-safe graph" for any call to a function
	//    without that metadata (KismetCompilerMisc.cpp:2109-2124, run from KismetCompiler.cpp:2962-2965), and
	//    BPI_SandboxCharacter_Pawn's Get_PropertiesForAnimation carries none (no "BlueprintThreadSafe" in its name table).
	//    The ABP compiles, so no thread-safe graph calls it.
	//  * Measured: the S1-V-mode run rewrote CharacterProperties.MovementMode on the game thread right after each
	//    BlueprintUpdateAnimation fetch, and the value held 94/94 post-tick read-backs (log 2026-10-09 16.01, "held 94 /
	//    LOST 0"); a worker-thread re-fetch would have put OnGround back.
	//  * BP_NotifyState_MontageBlendOut also calls it (name table) - anim notifies are dispatched on the game thread.
	// Leaving the getters WITHOUT BlueprintThreadSafe makes that same compiler check refuse any future thread-safe
	// caller, which is the guard: the override is plain data written in the consumer's post-actor-tick, and a worker
	// reading it mid-write would tear. Setters and getters ensure() the game thread.
	// =================================================================================================

	/**
	 * True while a montage owns the root. The Blueprint maps it with ONE Select node (false -> OnGround, true -> Traversing),
	 * choosing the E_MovementMode entries BY NAME in the editor. A bool instead of a byte: the byte would hard-code
	 * E_MovementMode's numeric values (Traversing = 3 today) in C++, and the BP's Byte-to-Enum would silently mis-map if
	 * GASP's enum is ever reordered; a C++ UENUM would need a Switch/Select in the BP anyway (more nodes, same mapping).
	 */
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation")
	bool IsTraversing() const;

	/** Override set: the applied root-motion velocity. Unset: NavDriver->GetPlanarVelocity() (zero without a driver). */
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation")
	FVector GetAnimVelocity() const;

	/** Override set: the consumer's live stage-ground trace under the root. Unset: NavDriver->GetGroundLocation(). */
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation")
	FVector GetAnimGroundLocation() const;

	/**
	 * True while a root-motion montage owns the root. NOTE: S_CharacterPropertiesForAnimation has no such field and the
	 * locomotion ABP never reads it; BPI_SandboxCharacter_Pawn's Set_IsPlayingRootMotion is a setter INTO the pawn (see
	 * doc 77a). Exposed for C++/Blueprint consumers that need it; nothing in the BP rewire depends on it. Not named
	 * IsPlayingRootMotion: that is the parameter name of the BPI event BP_TheatreCharacter implements, and a parent
	 * function of the same name would sit one rename away from a Blueprint name clash.
	 */
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation")
	bool GetIsPlayingRootMotion() const;

	/** Montage consumer only, game thread only. Mode = None is a clear. Takes effect at the ABP's next update. */
	void SetAnimStateOverride(const FTheatrePawnAnimOverride& InOverride);

	/** Montage consumer only, game thread only. Idempotent. */
	void ClearAnimStateOverride();

	bool HasAnimStateOverride() const { return AnimOverride.Mode != ETheatrePawnModeOverride::None; }
	const FTheatrePawnAnimOverride& GetAnimStateOverride() const { return AnimOverride; }

	// =================================================================================================
	// RAGDOLL (SP2 -> production; checkpoint 2026-10-10 A.2/A.3; spike TheatreRagdollSpike, which proved both fixes).
	//
	// Two editor-world assumptions in UE 5.8 stop a ragdoll in Theatre's editor world, and this API owns the fix for both:
	//  1. The solver is handed dt 0 (PhysScene_Chaos.cpp:2279-2290): StartRagdoll acquires FTheatreEditorPhysicsStepper,
	//     which advances the solver one step per world tick while any proxy ragdolls.
	//  2. RefreshBoneTransforms finalizes AND FLIPS the anim pose in an EWorldType::Editor world (SkeletalMeshComponent.cpp
	//     :3349-3355, "in editor there is no physics tick group"), so the physics blend writes the UNREAD half of the
	//     double-buffered component-space pose and nothing flips it. Measured: bodies land, the drawn mesh does not.
	//     The pose path below runs the blend and the one missing flip, BEFORE VisibleManny copies the pose.
	//
	// POSE PATH (two FTheatreRagdollPoseTickFunction members, TG_PostPhysics, enabled only while ragdolling):
	//    world EndPhysics + SIM primary tick  ->  RagdollBlendTick  ->  RagdollFlipTick  ->  VisibleManny's primary tick
	//  * RagdollBlendTick: USkeletalMeshComponent::BlendInPhysics(*this). The serial PerformBlendPhysicsBones is NOT
	//    callable from Theatre - it, BoneSpaceTransforms and FinalizeAnimationUpdate are private in UE 5.8
	//    (SkeletalMeshComponent.h:2742-2782, :476-481) - and BlendInPhysics is the only public entry. It takes the parallel
	//    path when a.ParallelBlendPhysics is 1, and that path parks its completion on THIS tick function's completion handle
	//    (PhysAnim.cpp:452, DontCompleteUntil), so the cvar is left alone: a real, registered tick function has a valid handle
	//    (the spike's post-actor-tick call did not, hence its forced cvar).
	//  * RagdollFlipTick: ApplyEditedComponentSpaceTransforms() - the flip. A SEPARATE tick because on the parallel path the
	//    blended pose is only in the buffer once the completion task has run, which is exactly when RagdollBlendTick's
	//    completion fires; a flip inside the blend tick would flip the pre-blend buffer.
	//  * VisibleManny gets RagdollFlipTick as a prerequisite WHILE RAGDOLLING (added at Start, removed at Stop), so the retarget
	//    copies the flipped physics pose in the same frame (the spike's post-actor tick left it one frame late). No cycle:
	//    nothing upstream of the blend depends on VisibleManny.
	//  * Editor world only (UWorld::WorldType == Editor, the engine's own condition): PIE / game worlds blend and flip in the
	//    mesh's EndPhysics tick, and a second flip there would show the stale buffer.
	//
	// THE SIM COMPONENT STAYS PUT (doc 78 §0.2): for the life of a ragdoll the SIM mesh runs PhysicsTransformUpdateMode =
	// ComponentTransformIsKinematic, as GASP's SandboxCharacter_Mover does. Under the engine default
	// (SimulationUpatesComponentTransform) the mesh's EndPhysics tick SyncComponentToRBPhysics()es the component onto the root
	// body (SkeletalMeshComponentPhysics.cpp:3434-3442, :4024-4036) - SP2's 65 cm / -102 deg roll, with a standing
	// component-space pelvis that no snapshot or pose search can use. Kinematic: component-level IsSimulatingPhysics() is
	// false (:2168-2172), the sync is skipped, and the blend reads the bodies against the still component, so the
	// component-space pose IS the lying pose. Independent of the flip (the editor buffer bug); both are needed.
	// Life-of-the-ragdoll, not permanent (doc 78 says "always"): the mode is read at three sites only, all physics-on paths,
	// but IsSimulatingPhysics() has many callers, and scoping it to the ragdoll keeps a non-ragdoll proxy untouched BY
	// CONSTRUCTION instead of by that audit. The get-up runs inside the ragdoll (before Stop), so it still sees the
	// kinematic frame.
	//
	// A PROXY THAT NEVER RAGDOLLS IS UNCHANGED: the two tick functions are registered DISABLED (a disabled function sits in
	// the level's disabled set and is never queued, TickTaskManager.cpp:1692-1696 / :2632), nothing has them as a
	// prerequisite, the transform mode is never touched, the stepper is never acquired, the seam / driver / follow / rest state
	// below is only written between StartRagdoll and StopRagdoll. Game thread only.
	//
	// ACTOR FOLLOW (doc 78 §2.6, LOCATION ONLY): every ragdolling step, in the blend tick BEFORE the blend, the Collider (root)
	// moves to the pelvis BODY's XY with its base on the stage ground straight under it (TheatreGround, complex trace); the SIM
	// mesh rides along as its child. Yaw, roll and pitch are untouched - the yaw rule is BLOCKED on doc 78 Q1 (GASP's
	// Get_RagdollTargetOrientation) and is not invented here. Velocity / GroundLocation of the seam come from it.
	//
	// REST (doc 78 §2.7, the doc 71 default while Q2 is unread): pelvis body < 2 cm/s AND every body < 10 cm/s, held 0.5 s of
	// steps; a 6 s cap logs "did not settle". Step-counted. RECORDED ONLY - nothing exits on it in this slice (no get-up: Q1).
	// =================================================================================================

	/**
	 * Ragdolls the SIM mesh, mirroring GASP's Trigger Ragdoll order (doc 78 T6) without a PCC: [the stepper first - a refusal
	 * changes nothing] -> stop active montages if Trigger says so -> collision profile Ragdoll (the previous one restored at Stop),
	 * the Collider set NoCollision (so the bodies do not start inside it), PhysicsTransformUpdateMode =
	 * ComponentTransformIsKinematic, SetSimulatePhysics(true) + every body at blend weight 1 -> nav driver frozen
	 * (StopMovementImmediately + tick off; doc 78 §2.2 step 2) -> pose path on -> seam Mode = Ragdoll (last, as GASP queues the
	 * mode last). Idempotent. False (nothing changed) if the sim mesh has no physics asset / bodies, or the stepper refused (e.g.
	 * no fixed-step run). Trigger is optional (nullptr = a plain trigger); it is logged and read once, not kept.
	 */
	bool StartRagdoll(const FTheatreRagdollTrigger* Trigger = nullptr);

	/**
	 * Reverses StartRagdoll exactly (doc 78 S2-P6): pose path disabled and unwired (VisibleManny's prerequisite removed),
	 * simulation + blend weights off, transform mode back, the sim mesh re-seated at its pre-ragdoll attachment + relative
	 * transform, collision restored, the sim mesh's physics state destroyed again if it had none before, the Collider's collision,
	 * the nav driver's tick and the seam back to their pre-Start values, stepper released. The ACTOR stays where the follow left
	 * it (that is the point of the follow). Idempotent (a no-op when not ragdolling). Called on every exit path (Destroyed,
	 * EndPlay, tick unregistration = actor unregistering / world cleanup / editor exit).
	 * TODO(doc 78 §2.8): a blend OUT of physics (pose snapshot -> get-up) - this is a clean stop, the mesh snaps back to its anim.
	 */
	void StopRagdoll(const TCHAR* Why = TEXT("StopRagdoll"));

	bool IsRagdolling() const { return bRagdolling; }

	/**
	 * doc 78 §4.1: what BP_TheatreCharacter::Get_PropertiesForAnimation reads to report Movement Mode = Ragdoll (a second
	 * Select over the IsTraversing one: Is Ragdoll true -> Ragdoll, else the old value). TRUE EXACTLY WHILE THE BODIES
	 * SIMULATE - StartRagdoll to StopRagdoll, i.e. IsRagdolling(). False on a proxy that never ragdolls, so the BP's Movement
	 * Mode is byte-identical to today's there.
	 * Keyed on the ragdoll itself; the seam's Mode == Ragdoll is written at Start and restored at Stop, so the two are in step by
	 * construction (a caller overwriting the seam mid-ragdoll would break that - nothing does: the montage consumer stops writing
	 * once the ragdoll owns the root).
	 * Same threading rule as IsTraversing (game thread only, deliberately NOT BlueprintThreadSafe - see the P1 block).
	 */
	UFUNCTION(BlueprintPure, Category = "Theatre|Animation")
	bool IsRagdoll() const;

	/** Probe: pose-path flips executed since construction (one per ragdolling world tick when the path is live). */
	int32 GetRagdollPoseFlipCount() const { return RagdollFlipCount; }

	/** Probe: this (or the last) ragdoll's follow + rest counters. */
	const FTheatreRagdollStats& GetRagdollStats() const { return RagdollStats; }

protected:
	/**
	 * AUTHORITATIVE site for SetUpdateAnimationInEditor. NOT BeginPlay: a spawn into a world that has
	 * not begun play (Theatre's editor world) may never receive BeginPlay, and without the flag
	 * nothing animates in a non-PIE world - silently, presenting as a broken AnimBP. By this point
	 * every component is registered, which the setter requires (SkeletalMeshComponent.cpp:5434 - a
	 * silent no-op on an unregistered component).
	 */
	virtual void PostInitializeComponents() override;

	/** Registers the ragdoll pose ticks (DISABLED) alongside PrimaryActorTick; unregistering stops a ragdoll first. Reached in
	 *  the editor world too: actor tick functions register at component registration there (Actor.cpp:6200-6205). */
	virtual void RegisterActorTickFunctions(bool bRegister) override;

	/** Ragdoll exit paths. Destroyed is the one the editor world always routes (EndPlay needs BeginPlay to have run). */
	virtual void Destroyed() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

#if WITH_EDITOR
	/** Tick in a non-PIE editor world. This covers the actor's COMPONENTS too, so bTickInEditor is
	 *  not additionally required — confirmed 2026-09-03 against ExecuteTickHelper. */
	virtual bool ShouldTickIfViewportsOnly() const override { return true; }
#endif

	//~ INavAgentInterface. APawn already implements these; all three are overridden because APawn's
	//  versions are derived from BaseEyeHeight and a movement component this proxy does not have.
	virtual const FNavAgentProperties& GetNavAgentPropertiesRef() const override;
	virtual FVector GetNavAgentLocation() const override;
	virtual void GetMoveGoalReachTest(const AActor* MovingActor, const FVector& MoveOffset,
		FVector& GoalOffset, float& GoalRadius, float& GoalHalfHeight) const override;

	/**
	 * A DEFAULT SUBOBJECT, so it exists from construction and never goes null - the ACharacter::Mesh
	 * pattern. The Blueprint child sets the asset and anim class on this inherited component; C++
	 * owns its existence because C++ depends on it (SeatMeshOnFeet, the thread-safe GetSkeletalMesh,
	 * the trajectory predictor's mesh-frame offset). "Has no mesh" now means SkelComp has no ASSET,
	 * not that SkelComp is null.
	 *
	 * The -90 yaw and the feet seat are set here in C++; a Blueprint that edits the component's
	 * transform overrides the yaw, and the predictor follows whatever it finds (GetMeshFrameOffset).
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Theatre, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<USkeletalMeshComponent> SkelComp;

	/** The locomotion ABP's traversal/stop warping target. Default subobject for the same reason. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Theatre, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UMotionWarpingComponent> MotionWarping;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Theatre, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UBoxComponent> Collider;

	/** THE proxy's INavMovementInterface implementer, and the only one it may have. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Navigation, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UTheatreNavDriverComponent> NavDriver;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Navigation, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UPathFollowingComponent> PathFollowingComponent;

private:
	/** Puts the mesh origin (its feet) on the collider's base — the same point GetNavAgentLocation
	 *  and UTheatreNavDriverComponent::GetFeetLocation report. */
	void SeatMeshOnFeet();

	/** P2: finds VisibleManny (by exact name only), wires it (tick prerequisite, editor update, LOD, ...) and logs RIG. */
	void SetupDualRig();

	/**
	 * P2: the visible child, if the Blueprint has one. Transient: re-resolved in PostInitializeComponents on every
	 * instance (a CDO never has it - SCS components are not on the CDO). A UPROPERTY only so GC sees the reference;
	 * not part of the solver fingerprint (TheatreShotSimCommon.cpp reads the CDO's SkelComp and named driver fields).
	 */
	UPROPERTY(Transient, VisibleInstanceOnly, Category = Theatre)
	TObjectPtr<USkeletalMeshComponent> VisibleMeshComp;

	/** Prim path of the USD prim this proxy stands in for. */
	FString LinkedPrim;

	/** P1 seam state. NOT a UPROPERTY: transient run state, never serialized, never part of the CDO the solver
	 *  fingerprint reads (TheatreShotSimCommon.cpp:124-140 reads named driver fields only). */
	FTheatrePawnAnimOverride AnimOverride;

	// ---- Ragdoll (see the RAGDOLL block above). Transient run state, none of it a UPROPERTY or in the fingerprint. ----

	friend struct FTheatreRagdollPoseTickFunction;

	/** FTheatreRagdollPoseTickFunction::ExecuteTick lands here (after the editor tick gate). */
	void ExecuteRagdollPoseTick(ETheatreRagdollPoseStage Stage, float DeltaSeconds, FTickFunction& ThisTickFunction);

	/**
	 * ACTOR FOLLOW (location only). Called from the blend stage, BEFORE the blend (doc 78 §2.4 step 2: the blend expresses the
	 * bodies relative to GetComponentTransform(), PhysAnim.cpp:182, read inside PerformBlendPhysicsBones - on the parallel path
	 * inside the task this tick dispatches - so a follow after it leaves a one-step gap equal to the follow delta). Moves the
	 * Collider to the pelvis body XY + stage-ground Z (the SIM mesh follows it as a child under ComponentTransformIsKinematic);
	 * yaw is BLOCKED on Q1 (GASP's Get_RagdollTargetOrientation) and must not be invented - PSS_Ragdoll's channels are
	 * component-relative (G12). Writes the seam's Velocity / GroundLocation.
	 */
	void TickRagdollFollow(float DeltaSeconds);

	/** Rest detector (see the RAGDOLL block). Called from the blend stage after the follow; reads the synced body velocities. */
	void TickRagdollRest(float DeltaSeconds);

	/** Adds (bWire) or removes the pose path's prerequisites, including the one on VisibleManny. */
	void WireRagdollPosePath(bool bWire);

	FTheatreRagdollPoseTickFunction RagdollBlendTick;
	FTheatreRagdollPoseTickFunction RagdollFlipTick;

	bool bRagdolling = false;
	/** The pose path is live (editor world): the ticks are enabled and wired. False in PIE/game, where the engine flips. */
	bool bRagdollPosePathLive = false;
	/** FTheatreEditorPhysicsStepper::Acquire returned Stepping (Release is a no-op otherwise, but say what we hold). */
	bool bRagdollStepperHeld = false;
	/** GFrameCounter of the last blend that will write the pose; the flip only runs on a frame whose blend ran. */
	uint64 RagdollBlendFrame = MAX_uint64;
	int32 RagdollFlipCount = 0;

	/** VisibleManny as it was when the prerequisite was added (removed from the same component at Stop). */
	TWeakObjectPtr<USkeletalMeshComponent> RagdollVisPrereqOn;

	// Pre-ragdoll state, restored at Stop.
	FName RagdollPrevSimProfile = NAME_None;
	TEnumAsByte<ECollisionEnabled::Type> RagdollPrevSimCollision = ECollisionEnabled::NoCollision;
	TEnumAsByte<ECollisionChannel> RagdollPrevSimObjectType = ECC_WorldDynamic;
	FCollisionResponseContainer RagdollPrevSimResponses;
	TEnumAsByte<ECollisionEnabled::Type> RagdollPrevColliderCollision = ECollisionEnabled::NoCollision;
	/** EPhysicsTransformUpdateMode::Type of the SIM mesh before Start (a byte: keeps SkeletalMeshComponent.h out of this header). */
	uint8 RagdollPrevTransformMode = 0;
	TWeakObjectPtr<USceneComponent> RagdollPrevSimParent;
	FName RagdollPrevSimSocket = NAME_None;
	FTransform RagdollPrevSimRelative = FTransform::Identity;
	/** The sim mesh had a physics state before Start (the Blueprint's NoCollision mesh has none: restored by Stop). */
	bool bRagdollPrevPhysicsState = false;
	/** The nav driver's tick before Start (Start freezes it; the caller may already have). */
	bool bRagdollPrevDriverTick = true;
	bool bRagdollDriverTouched = false;
	/** The seam before Start (None, or the montage consumer's Traversing); restored at Stop if the seam is still the ragdoll's. */
	FTheatrePawnAnimOverride RagdollPrevOverride;

	FTheatreRagdollStats RagdollStats;
};
