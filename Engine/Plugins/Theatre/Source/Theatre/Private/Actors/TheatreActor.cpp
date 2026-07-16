// Fill out your copyright notice in the Description page of Project Settings.


#include "Actors/TheatreActor.h"

#include "MotionWarpingComponent.h"
#include "TheatreStageSettings.h"
#include "Components/BoxComponent.h"
#include "Components/TheatreMoverComponent.h"
#include "Components/TheatrePathFollowingComponent.h"
#include "DefaultMovementSet/NavMoverComponent.h"
#include "Statics/TheatreAudioStatics.h"
#include "Components/SkeletalMeshComponent.h"
#include "Animation/AnimInstance.h"


// Sets default values
ATheatreActor::ATheatreActor()
{
	// Set this actor to call Tick() every frame.  You can turn this off to improve performance if you don't need it.
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	
	Collider = CreateDefaultSubobject<UBoxComponent>("Collider");
	RootComponent = Collider;

	Mover = CreateDefaultSubobject<UTheatreMoverComponent>("Mover");
	Mover->SetUpdatedComponent(Collider);

	NavMover = CreateDefaultSubobject<UNavMoverComponent>("NavMover");
	NavMover->NavAgentProps.bCanWalk = true;
	NavMover->NavAgentProps.AgentRadius = 50;
	NavMover->NavAgentProps.AgentHeight = 50;
	NavMover->NavAgentProps.AgentStepHeight = 20;

	PathFollowingComponent = CreateDefaultSubobject<UTheatrePathFollowingComponent>("PathFollowingComponent");
}

// Called when the game starts or when spawned
void ATheatreActor::BeginPlay()
{
	Super::BeginPlay();
	
	Mover->OnMovementModeChanged.AddDynamic(this, &ATheatreActor::OnMovementModeChanged);
	Mover->OnPreSimulationTick.AddDynamic(this, &ATheatreActor::OnPreSimulationTick);
	
	//TODO:: Character default inputs?
	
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
	FVector AgentLocation = FNavigationSystem::InvalidLocation;
	const USceneComponent* UpdatedComponent = Mover ? Mover->GetUpdatedComponent() : nullptr;
	
	if (NavMover)
	{
		AgentLocation = NavMover->GetFeetLocation();
	}
	
	if (FNavigationSystem::IsValidLocation(AgentLocation) == false && UpdatedComponent != nullptr)
	{
		AgentLocation = UpdatedComponent->GetComponentLocation() - FVector(0,0,UpdatedComponent->Bounds.BoxExtent.Z);
	}

	return AgentLocation;
}

void ATheatreActor::GetMoveGoalReachTest(const AActor* MovingActor, const FVector& MoveOffset, FVector& GoalOffset, float& GoalRadius,
	float& GoalHalfHeight) const
{
	GoalOffset = FVector::ZeroVector;
	GetSimpleCollisionCylinder(GoalRadius, GoalHalfHeight);
}

void ATheatreActor::ProduceInput_Implementation(int32 SimTimeMs, FMoverInputCmdContext& InputCmdResult)
{
	OnProduceInput(SimTimeMs, InputCmdResult);
}

void ATheatreActor::OnProduceInput(float DeltaMs, FMoverInputCmdContext& OutInputCmd)
{
	//Copied from AMoverExamplesCharacter
	
	FCharacterDefaultInputs& CharacterInputs = OutInputCmd.InputCollection.FindOrAddMutableDataByType<FCharacterDefaultInputs>();

	CharacterInputs.ControlRotation = FRotator::ZeroRotator;

	FVector CachedMoveInputIntent = FVector::ZeroVector;
	FVector CachedMoveInputVelocity = FVector::ZeroVector;
	
	bool bRequestedNavMovement = false;
	if (UNavMoverComponent* NavMoverComponent = FindComponentByClass<UNavMoverComponent>())
	{
		bRequestedNavMovement = NavMoverComponent->ConsumeNavMovementData(CachedMoveInputIntent, CachedMoveInputVelocity);
	}
	
	// Favor velocity input 

	if (bool bUsingInputIntentForMove = CachedMoveInputVelocity.IsZero())
	{
		const FVector FinalDirectionalIntent = CharacterInputs.ControlRotation.RotateVector(CachedMoveInputIntent);
		CharacterInputs.SetMoveInput(EMoveInputType::DirectionalIntent, FinalDirectionalIntent);
	}
	else
	{
		CharacterInputs.SetMoveInput(EMoveInputType::Velocity, CachedMoveInputVelocity);
	}

	// Normally cached input is cleared by OnMoveCompleted input event but that won't be called if movement came from nav movement
	if (bRequestedNavMovement)
	{
		CachedMoveInputIntent = FVector::ZeroVector;
		CachedMoveInputVelocity = FVector::ZeroVector;
	}
	
	static float RotationMagMin(1e-3);

	const bool bHasAffirmativeMoveInput = (CharacterInputs.GetMoveInput().Size() >= RotationMagMin);
	
	// Figure out intended orientation
	CharacterInputs.OrientationIntent = FVector::ZeroVector;

	bool bOrientRotationToMovement = true;
	if (bHasAffirmativeMoveInput)
	{
		if (bOrientRotationToMovement)
		{
			// set the intent to the actors movement direction
			CharacterInputs.OrientationIntent = CharacterInputs.GetMoveInput().GetSafeNormal();
		}
		else
		{
			// set intent to the control rotation - often a player's camera rotation
			CharacterInputs.OrientationIntent = CharacterInputs.ControlRotation.Vector().GetSafeNormal();
		}

		LastAffirmativeMoveInput = CharacterInputs.GetMoveInput();
	}
	
	{
		CharacterInputs.SuggestedMovementMode = NAME_None;
	}

	// Convert inputs to be relative to the current movement base (depending on options and state)
	CharacterInputs.bUsingMovementBase = false;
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
}

void ATheatreActor::OnMovementModeChanged(const FName& PreviousMovementModeName, const FName& NewMovementModeName)
{
	if (NewMovementModeName == DefaultModeNames::Walking)
	{
		if (PreviousMovementModeName == DefaultModeNames::Falling)
		{
			FFoleyEventParams Params;
			Params.EventOwner = this;
			Params.Volume = FMath::GetMappedRangeValueClamped(TRange<double>(-500, -900), TRange<double>(0.5, 1.5), Mover->GetVelocity().Z);
			UTheatreAudioStatics::PlayFoleyEvent(TAG_FOLEY_Land, Params);
		}
	}
	else if (NewMovementModeName == DefaultModeNames::Falling)
	{
		if (PreviousMovementModeName == DefaultModeNames::Walking)
		{
			//if (PlayerInputState.bWantsToJump)
			{
				FFoleyEventParams Params;
				Params.EventOwner = this;
				Params.Volume = FMath::GetMappedRangeValueClamped(TRange<double>(0, 375), TRange<double>(0.5, 1.0), Mover->GetVelocity().Length());
				UTheatreAudioStatics::PlayFoleyEvent(TAG_FOLEY_Jump, Params);
			}
		}
	}
}

void ATheatreActor::OnPreSimulationTick(const FMoverTimeStep& TimeStep, const FMoverInputCmdContext& InputCmd)
{
	
}

