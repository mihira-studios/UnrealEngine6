// Copyright 2026 Mihira Visual Labs

#include "Actors/TheatreCharacterProxy.h"

#include "MotionWarpingComponent.h"
#include "TheatreStageSettings.h"
#include "Animation/AnimInstance.h"
#include "Components/BoxComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Components/TheatrePathFollowingComponent.h"
#include "NavigationSystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreCharacterProxy, Log, All);

ATheatreCharacterProxy::ATheatreCharacterProxy()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;

	// NOBODY POSSESSES THIS PAWN, AND THAT HAS TO BE SAID EXPLICITLY.
	//
	// APawn's own default is AutoPossessAI = EAutoPossessAI::PlacedInWorld (Pawn.cpp:53). These
	// proxies are spawned rather than placed, so today that default would not fire — but it is one
	// editor drag-and-drop away from spawning an AIController that fights UTheatreNavDriverComponent
	// for the transform, and the symptom would be a character that drifts or jitters with nothing in
	// the nav log to explain it. Disabled outright.
	//
	// bUseControllerRotationYaw is already false on APawn (Pawn.cpp:99) and is pinned here for the
	// same reason: the driver owns yaw, and a controller feeding rotation in would silently compete
	// with UpdateOrientation and with every authored standing turn.
	AutoPossessAI = EAutoPossessAI::Disabled;
	AutoPossessPlayer = EAutoReceiveInput::Disabled;
	bUseControllerRotationYaw = false;
	bUseControllerRotationPitch = false;
	bUseControllerRotationRoll = false;

	Collider = CreateDefaultSubobject<UBoxComponent>(TEXT("Collider"));
	RootComponent = Collider;

	// The one and only INavMovementInterface implementer. See the header note — a second one steals
	// the PathFollowing binding silently.
	NavDriver = CreateDefaultSubobject<UTheatreNavDriverComponent>(TEXT("NavDriver"));
	NavDriver->SetUpdatedComponent(Collider);

	// Carried over from ATheatreActor unchanged, INCLUDING the fact that these literals are wrong —
	// AgentHeight 50 is off by roughly 3x for a biped. The drive harness overrides all three from the
	// CVars the navmesh was actually built with, and that override stays the single place the real
	// numbers live. They also size the driver's ground probe window, so a caller that skips the
	// override gets a probe sized for a 50cm agent.
	NavDriver->NavAgentProps.bCanWalk = true;
	NavDriver->NavAgentProps.AgentRadius = 50;
	NavDriver->NavAgentProps.AgentHeight = 50;
	NavDriver->NavAgentProps.AgentStepHeight = 20;

	PathFollowingComponent = CreateDefaultSubobject<UTheatrePathFollowingComponent>(TEXT("PathFollowingComponent"));

	// THE MESH AND WARP COMPONENTS ARE BUILT HERE, NOT AT RUNTIME. The Blueprint child sets the asset
	// and anim class on them (see the header). Created AFTER the driver on purpose - neither
	// implements INavMovementInterface, but construction order is what FindComponentByInterface
	// walks, and the driver staying first keeps that rule true by construction rather than by luck.
	SkelComp = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("SkelComp"));
	SkelComp->SetupAttachment(Collider);

	// The -90 degree yaw is the mesh's own authoring convention, NOT a facing correction. The
	// trajectory predictor READS it back (GetMeshFrameOffset) and applies it to every facing it
	// reports, because pose search compares facings in the mesh's frame. Change it here and the
	// predictor follows; do not "compensate" for it anywhere else.
	SkelComp->SetRelativeRotation(FRotator(0.0f, -90.0f, 0.0f));
	SeatMeshOnFeet();

	MotionWarping = CreateDefaultSubobject<UMotionWarpingComponent>(TEXT("MotionWarping"));
}

void ATheatreCharacterProxy::PostInitializeComponents()
{
	Super::PostInitializeComponents();

	// See the header for why this is here and not in BeginPlay. Set unconditionally: on a proxy with
	// no mesh asset the flag costs nothing, and gating it on the asset would re-create the old bug
	// for any mesh assigned later through MakeCharacter (which sets it again, idempotently).
	if (SkelComp)
	{
		SkelComp->SetUpdateAnimationInEditor(true);

		// THE MESH TICKS AFTER THE DRIVER, AND THAT IS A THREAD-SAFETY RULE, NOT A TIDINESS ONE.
		//
		// With DDCVar.ThreadSafeAnimationUpdate.Enable on, the locomotion ABP runs the trajectory
		// predictor on an animation WORKER (FParallelAnimationEvaluationTask, dispatched from this
		// mesh's tick). The predictor reads the driver's location, velocity, facing, approach stop and
		// standing-action state, and PathFollowing's path. The worker is only guaranteed to finish
		// before the mesh's own tick completes (SkeletalMeshComponent.cpp:3091-3096,
		// DontCompleteUntil) - NOT before other ticks in the same group start. Without this
		// prerequisite the mesh and the driver tick in arbitrary order, and on a frame where the
		// mesh goes first the predictor reads the driver while the game thread is writing it: a torn
		// vector or a half-updated standing action, i.e. one wrong forecast that looks exactly like a
		// motion-matching glitch. The driver already ticks after PathFollowing (its BeginPlay), so
		// this one edge sequences all three. The group drive's per-agent logic runs from the core
		// ticker, outside the world tick (LaunchEngineLoop.cpp:6103 vs 5859), and cannot overlap.
		if (NavDriver)
		{
			SkelComp->AddTickPrerequisiteComponent(NavDriver);
		}
	}
}

void ATheatreCharacterProxy::MakeCharacter(USkeletalMesh* Mesh)
{
	// AN OVERRIDE ON TOP OF THE BLUEPRINT, NO LONGER A CONSTRUCTION STEP. This used to create the
	// motion-warping and mesh components with AddComponentByClass(bDeferredFinish=false) - which
	// already registers - and then called RegisterComponent again: the "Already registered.
	// Aborting." warning pair on every spawn. Both components are default subobjects now.
	if (!SkelComp)
	{
		return;
	}

	if (Mesh && SkelComp->GetSkeletalMeshAsset() != Mesh)
	{
		SkelComp->SetSkeletalMesh(Mesh);
	}

	// Transitional: the ABP belongs on the Blueprint child (it only works with the interface that
	// child implements). The setting is honoured while it is still set so an ini that predates the
	// move keeps animating; clear it once the Blueprint's SkelComp carries the anim class.
	if (const TSubclassOf<UAnimInstance> AnimOverride = UTheatreStageSettings::Get().SimulationAnimBlueprintClass)
	{
		if (SkelComp->GetAnimClass() != AnimOverride)
		{
			SkelComp->SetAnimInstanceClass(AnimOverride);
		}
	}

	SeatMeshOnFeet();

	// Idempotent with PostInitializeComponents; repeated so a proxy dressed after spawn by any other
	// path cannot end up with a mesh that never ticks its animation in the editor world.
	SkelComp->SetUpdateAnimationInEditor(true);

	// RE-INITIALISE THE ANIM INSTANCE ON THE FINISHED PAWN. Measured 2026-09-24: with the ABP set on
	// the Blueprint's SkelComp instead of via SetAnimInstanceClass here, characters moved but did not
	// animate. With a Blueprint-default anim class the instance is created and initialised at
	// OnRegister -> InitializeOnRegister -> InitAnim(true) (SkeletalMeshComponent.cpp:1036), which is
	// INSIDE PostSpawnInitialize - before the Blueprint's construction and PostInitializeComponents.
	// The old path created it here, after SpawnActor had returned a fully built pawn, and that is the
	// only ordering ever observed to animate. The ABP's BlueprintInitializeAnimation /
	// InitializeMoverPredictor query the pawn through BPI_SandboxCharacter_Pawn, so initialising
	// against a half-built one plausibly caches a failure. UNPROVEN - hence the probe: if "before"
	// shows a live instance of the right class with editor update on, and the fix works, init timing
	// was the cause. With an existing instance of the same class this re-runs InitializeAnimation
	// (the bForceReinit branch, SkeletalMeshComponent.cpp:1352) rather than spawning a new one.
	const UAnimInstance* Before = SkelComp->GetAnimInstance();
#if WITH_EDITOR
	const int32 UpdateInEditor = SkelComp->GetUpdateAnimationInEditor() ? 1 : 0;
#else
	const int32 UpdateInEditor = -1;
#endif
	UE_LOG(LogTheatreCharacterProxy, Log,
		TEXT("[Proxy] %s MakeCharacter PROBE before re-init: registered=%d mode=%d animClass=%s instance=%s updateInEditor=%d"),
		*GetName(), SkelComp->IsRegistered() ? 1 : 0, static_cast<int32>(SkelComp->GetAnimationMode()),
		*GetNameSafe(SkelComp->GetAnimClass()), *GetNameSafe(Before), UpdateInEditor);

	SkelComp->InitAnim(/*bForceReinit=*/true);

	const UAnimInstance* After = SkelComp->GetAnimInstance();
	UE_LOG(LogTheatreCharacterProxy, Log,
		TEXT("[Proxy] %s MakeCharacter PROBE after re-init: instance=%s (same object=%d)"),
		*GetName(), *GetNameSafe(After), (Before == After) ? 1 : 0);
}

void ATheatreCharacterProxy::SetAgentExtent(float RadiusCm, float HalfHeightCm)
{
	if (!Collider)
	{
		return;
	}

	Collider->SetBoxExtent(FVector(RadiusCm, RadiusCm, HalfHeightCm));
	SeatMeshOnFeet();
}

void ATheatreCharacterProxy::SeatMeshOnFeet()
{
	// ORDER-INDEPENDENT ON PURPOSE. The formation spawn calls MakeCharacter BEFORE it sizes the
	// collider, so a one-shot offset in MakeCharacter would bake in UBoxComponent's default 32cm
	// extent. Both entry points call this, whichever runs last wins, and the result is the same.
	//
	// Unscaled extent: the relative location is expressed in the collider's own space, which already
	// carries its scale.
	if (!SkelComp || !Collider)
	{
		return;
	}

	SkelComp->SetRelativeLocation(FVector(0.0, 0.0, -Collider->GetUnscaledBoxExtent().Z));
}

const FNavAgentProperties& ATheatreCharacterProxy::GetNavAgentPropertiesRef() const
{
	INavMovementInterface* NavMovementInterface = FindComponentByInterface<INavMovementInterface>();
	return NavMovementInterface
		? NavMovementInterface->GetNavAgentPropertiesRef()
		: FNavAgentProperties::DefaultProperties;
}

FVector ATheatreCharacterProxy::GetNavAgentLocation() const
{
	// Computed from the collider DIRECTLY, and it MUST stay identical to
	// UTheatreNavDriverComponent::GetFeetLocation. PathFollowing reads feet from the driver while the
	// nav system reads them from here; a divergence between the two presents as an agent that never
	// arrives at a goal it is already standing on.
	//
	// APawn's own implementation is derived from BaseEyeHeight, which is meaningless for this proxy —
	// overriding is not optional. And note there is deliberately no null-and-fall-through chain: a
	// constant InvalidLocation makes every block sample identical, UPathFollowingComponent::IsBlocked()
	// goes true, and the run aborts in a way OBSERVATIONALLY IDENTICAL to correct block detection.
	if (!Collider)
	{
		return FNavigationSystem::InvalidLocation;
	}

	return Collider->GetComponentLocation() - FVector(0.0, 0.0, Collider->Bounds.BoxExtent.Z);
}

void ATheatreCharacterProxy::GetMoveGoalReachTest(const AActor* MovingActor, const FVector& MoveOffset,
	FVector& GoalOffset, float& GoalRadius, float& GoalHalfHeight) const
{
	// CAUTION — this feeds the acceptance test, and the requested acceptance radius is usually a Max
	// LOSER against it: UPathFollowingComponent::HasReachedInternal takes
	// Max(RadiusThreshold, GoalRadius + AgentRadius * MinAgentRadiusPct) with MinAgentRadiusPct = 1.1
	// (PathFollowingComponent.cpp:136, 1446), and the box collider yields an agent radius near 48cm.
	// That is an OPEN LEAD DECISION (brief 37 D3) and is deliberately NOT worked around here.
	GoalOffset = FVector::ZeroVector;
	GetSimpleCollisionCylinder(GoalRadius, GoalHalfHeight);
}
