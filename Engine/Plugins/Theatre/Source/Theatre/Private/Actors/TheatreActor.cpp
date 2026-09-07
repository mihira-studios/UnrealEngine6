// Fill out your copyright notice in the Description page of Project Settings.


#include "Actors/TheatreActor.h"

#include "MotionWarpingComponent.h"
#include "TheatreStageSettings.h"
#include "Components/BoxComponent.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Components/TheatrePathFollowingComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Animation/AnimInstance.h"

// STAGE C5 LANDED 2026-09-07 — what used to live in this file and why it is gone.
//
// Removed: the UTheatreMoverComponent and UNavMoverComponent subobjects, their agent properties, the
// OnMovementModeChanged / OnPreSimulationTick delegate bindings and handlers, ProduceInput /
// OnProduceInput / FMoverInputCmdContext, IMoverInputProducerInterface on the class declaration, the
// LogTheatreDriveChain category with its Theatre.Nav.DriveChainTrace CVar and both per-link probes,
// and the two foley velocity call sites.
//
// The probes were not deleted because they were noisy — they were deleted because they instrumented
// links that no longer exist. Probe P1 came back DRIVEN on 2026-09-07 (SetPathFollowingAgent bound,
// 143 RequestDirectMove calls, OnRequestFinished Success), which confirmed doc 40 §0's assumption and
// retired option C. Option C forking the liaison was the ONLY reason the Mover subobject survived
// Phase 1; with it dead, keeping the Mover bought nothing and cost ~140 "Simulation start location
// disagrees with actual component location" warnings per run, which would have buried the Phase-2 logs.
//
// The foley calls are deleted, NOT ported: the architect confirmed on 2026-09-04 that nothing consumes
// the foley path on this actor. Do not resurrect them into the driver.
//
// The live instrument is LogTheatreNavDriver in TheatreNavDriverComponent.cpp, behind
// Theatre.Nav.DriverTrace.

// Sets default values
ATheatreActor::ATheatreActor()
{
	// Set this actor to call Tick() every frame.  You can turn this off to improve performance if you don't need it.
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;

	Collider = CreateDefaultSubobject<UBoxComponent>("Collider");
	RootComponent = Collider;

	// The one and only INavMovementInterface implementer on this actor. See the header note:
	// UTheatrePathFollowingComponent::UpdateMovementComponent resolves via FindComponentByInterface,
	// first-match-wins by construction order, so adding a second implementer here silently steals the
	// binding and presents as "PathFollowing never reached the driver".
	NavDriver = CreateDefaultSubobject<UTheatreNavDriverComponent>("NavDriver");
	NavDriver->SetUpdatedComponent(Collider);

	// ADR 32 D6: these literals are wrong — AgentHeight=50 is off by roughly 3x for a biped — and the
	// drive harness overrides all three from the CVars the navmesh was actually built with. Carried
	// over unchanged rather than "fixed" here, so that override stays the single place the real
	// numbers live. NOTE they now also size the driver's ground probe window, so a caller that skips
	// the override gets a probe sized for a 50cm agent.
	NavDriver->NavAgentProps.bCanWalk = true;
	NavDriver->NavAgentProps.AgentRadius = 50;
	NavDriver->NavAgentProps.AgentHeight = 50;
	NavDriver->NavAgentProps.AgentStepHeight = 20;

	PathFollowingComponent = CreateDefaultSubobject<UTheatrePathFollowingComponent>("PathFollowingComponent");
}

// Called when the game starts or when spawned
void ATheatreActor::BeginPlay()
{
	Super::BeginPlay();

	// Retained only for actors that already own a SkelComp by the time BeginPlay runs. The
	// authoritative call site is MakeCharacter — see the note there. This one is a no-op whenever the
	// mesh is built later, which is the common path.
	if (SkelComp)
	{
		SkelComp->SetUpdateAnimationInEditor(true);
	}
}

const FNavAgentProperties& ATheatreActor::GetNavAgentPropertiesRef() const
{
	INavMovementInterface* NavMovementInterface = FindComponentByInterface<INavMovementInterface>();
	return NavMovementInterface ? NavMovementInterface->GetNavAgentPropertiesRef() : FNavAgentProperties::DefaultProperties;
}

FVector ATheatreActor::GetNavAgentLocation() const
{
	// Stage C4 (doc 40). Computed from the collider DIRECTLY — no Mover, no NavMover, no interface hop.
	//
	// This is the highest-risk site in the whole Mover removal and it is plumbing, not a feature. Both
	// of the previous implementations died with the Mover: the primary read NavMover->GetFeetLocation()
	// and the fallback read Mover->GetUpdatedComponent(). Ported naively, this function returns
	// FNavigationSystem::InvalidLocation unconditionally — and that is doc 38 probe P4's hazard exactly.
	// A constant InvalidLocation makes every block sample identical, UPathFollowingComponent::IsBlocked()
	// goes true, and the run aborts in a way that is OBSERVATIONALLY IDENTICAL TO CORRECT BLOCK
	// DETECTION. It would read as "the character is stuck on geometry" when the truth is "the feet were
	// garbage for 4.4 seconds".
	//
	// Hence: no null-and-fall-through chain, no interface lookup that can come back empty. One
	// unconditional formula off a subobject that always exists, and it MUST stay identical to
	// UTheatreNavDriverComponent::GetFeetLocation — PathFollowing reads feet from the driver while the
	// nav system reads them from here, and a divergence between the two presents as an agent that never
	// arrives at a goal it is already standing on.
	if (!Collider)
	{
		return FNavigationSystem::InvalidLocation;
	}

	return Collider->GetComponentLocation() - FVector(0.0, 0.0, Collider->Bounds.BoxExtent.Z);
}

void ATheatreActor::GetMoveGoalReachTest(const AActor* MovingActor, const FVector& MoveOffset, FVector& GoalOffset, float& GoalRadius,
	float& GoalHalfHeight) const
{
	// CAUTION — this feeds the acceptance test, and on the 2026-09-07 P1 run the agent finished
	// "Success" with its feet ~58cm (2D) from the path endpoint against a 5cm requested acceptance
	// radius. UPathFollowingComponent::HasReachedInternal takes
	// Max(RadiusThreshold, GoalRadius + AgentRadius * MinAgentRadiusPct) with MinAgentRadiusPct = 1.1
	// (PathFollowingComponent.cpp:136, 1446), and the box collider yields an agent radius near 48cm, so
	// the requested radius is a Max loser and does nothing. That is an OPEN LEAD DECISION (mark
	// accuracy for director-authored blocking, brief 37 D3) and is deliberately NOT worked around here.
	GoalOffset = FVector::ZeroVector;
	GetSimpleCollisionCylinder(GoalRadius, GoalHalfHeight);
}

// Called every frame
void ATheatreActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
}

void ATheatreActor::MakeCharacter(USkeletalMesh* Mesh)
{
	UMotionWarpingComponent* Warp = Cast<UMotionWarpingComponent>(AddComponentByClass(UMotionWarpingComponent::StaticClass(),false, FTransform(), false));
	Warp->RegisterComponent();
	Warp->InitializeComponent();

	SkelComp = Cast<USkeletalMeshComponent>(AddComponentByClass(USkeletalMeshComponent::StaticClass(), false, FTransform(), false));
	SkelComp->RegisterComponent();
	SkelComp->InitializeComponent();
	SkelComp->SetSkeletalMesh(Mesh);
	SkelComp->AttachToComponent(RootComponent, FAttachmentTransformRules(EAttachmentRule::SnapToTarget, true));
	SkelComp->SetRelativeRotation(FRotator(0.0f, -90.0f, 0.0f));
	SkelComp->SetAnimInstanceClass(UTheatreStageSettings::Get().SimulationAnimBlueprintClass);

	// AUTHORITATIVE call site for the editor-animation flag. It must be here, not in BeginPlay:
	//
	//   1. USkeletalMeshComponent::SetUpdateAnimationInEditor (SkeletalMeshComponent.cpp:5434-5442) is
	//      wrapped in `if (IsRegistered())` and is a SILENT no-op otherwise — no log, no return value.
	//   2. BeginPlay's copy is guarded by `if (SkelComp)`, and SkelComp does not exist until this
	//      function runs. For any actor whose mesh is built after BeginPlay, that guard is false and
	//      the flag is never set at all.
	//
	// Without this, nothing on the proxy animates in a non-PIE editor world and the failure presents
	// as "the AnimBP is broken" rather than "the flag was never applied".
	SkelComp->SetUpdateAnimationInEditor(true);
}
