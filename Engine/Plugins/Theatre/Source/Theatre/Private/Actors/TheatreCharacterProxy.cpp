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
}

void ATheatreCharacterProxy::BeginPlay()
{
	Super::BeginPlay();

	// Only meaningful for a proxy that already owns a mesh by now. The authoritative call site is
	// MakeCharacter — see the note there.
	if (SkelComp)
	{
		SkelComp->SetUpdateAnimationInEditor(true);
	}
}

void ATheatreCharacterProxy::MakeCharacter(USkeletalMesh* Mesh)
{
	UMotionWarpingComponent* Warp = Cast<UMotionWarpingComponent>(
		AddComponentByClass(UMotionWarpingComponent::StaticClass(), false, FTransform(), false));
	if (Warp)
	{
		Warp->RegisterComponent();
		Warp->InitializeComponent();
	}

	SkelComp = Cast<USkeletalMeshComponent>(
		AddComponentByClass(USkeletalMeshComponent::StaticClass(), false, FTransform(), false));
	if (!SkelComp)
	{
		return;
	}

	SkelComp->RegisterComponent();
	SkelComp->InitializeComponent();
	SkelComp->SetSkeletalMesh(Mesh);
	SkelComp->AttachToComponent(RootComponent, FAttachmentTransformRules(EAttachmentRule::SnapToTarget, true));

	// The -90 degree yaw is the mesh's own authoring convention, NOT a facing correction. The
	// trajectory predictor READS it back (GetMeshFrameOffset) and applies it to every facing it
	// reports, because pose search compares facings in the mesh's frame. Change it here and the
	// predictor follows; do not "compensate" for it anywhere else.
	SkelComp->SetRelativeRotation(FRotator(0.0f, -90.0f, 0.0f));
	SeatMeshOnFeet();
	SkelComp->SetAnimInstanceClass(UTheatreStageSettings::Get().SimulationAnimBlueprintClass);

	// AUTHORITATIVE call site for the editor-animation flag. It must be here, not in BeginPlay:
	//
	//   1. USkeletalMeshComponent::SetUpdateAnimationInEditor (SkeletalMeshComponent.cpp:5434-5442) is
	//      wrapped in `if (IsRegistered())` and is a SILENT no-op otherwise — no log, no return value.
	//   2. BeginPlay's copy is guarded by `if (SkelComp)`, and SkelComp does not exist until this
	//      function runs. For any proxy whose mesh is built after BeginPlay, that guard is false and
	//      the flag is never set at all.
	//
	// Without this, nothing animates in a non-PIE editor world and the failure presents as "the AnimBP
	// is broken" rather than "the flag was never applied".
	SkelComp->SetUpdateAnimationInEditor(true);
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
