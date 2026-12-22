// Copyright Mihira Visual Labs
// Created by Srinath Sourirajan
// Created on 12/01/2026

#include "Components/TheatreMoverComponent.h"

#include "MovementModeStateMachine.h"
#include "Components/TheatreMoverLiaisonComponent.h"
#include "DefaultMovementSet/Modes/WalkingMode.h"
#include "DefaultMovementSet/Settings/CommonLegacyMovementSettings.h"
#include "MoveLibrary/RollbackBlackboard.h"
#include "Engine/World.h"


UTheatreMoverComponent::UTheatreMoverComponent()
{
	BackendClass = UTheatreMoverLiaisonComponent::StaticClass();

	// Editor-world tick gate — see the long note in TheatreMoverLiaisonComponent.cpp. The simulation
	// itself lives in the liaison, but this component's own tick services queries and state that the
	// sim and its consumers read, and it is subject to the same bTickInEditor gate
	// (ActorComponent.cpp:1699). Set here for the same reason and recorded together so the two do not
	// drift apart.
	//
	// bTickInEditor lives on UActorComponent (ActorComponent.h:294), not on PrimaryComponentTick.
	bTickInEditor = true;

	// UWalkingMode, NOT UNavWalkingMode. ADR 32 D4's sixth hard requirement, carried forward from
	// ADR 30 open item 1, and it is a SILENT failure if you get it wrong:
	// UNavWalkingMode::GetNavData() calls World->GetNavigationSystem(). Theatre never has a
	// navigation system — the whole design drives Recast/Detour directly and there will never be an
	// ANavMeshBoundsVolume in a Theatre level (ADR 30/33) — so GetNavData() returns null, the
	// BehaviorOffNavMesh default sets MoveRecord.SetDeltaSeconds(0.0f), and the character stands
	// still forever with no error, no warning and no log line. It reads exactly like "path following
	// does not work", which is why this swap has to land before anyone interprets a drive result.
	UBaseMovementMode* WalkingMode = MovementModes.Add(DefaultModeNames::Walking, CreateDefaultSubobject<UWalkingMode>(TEXT("WalkingMode")));
	WalkingMode->SharedSettingsClasses.Add(UCommonLegacyMovementSettings::StaticClass());
	
	StartingMovementMode = DefaultModeNames::Walking;
}

void UTheatreMoverComponent::InitializeComponent()
{
	//Useful to set the bInInitializeComponent on the parent.
	Super::InitializeComponent();

	const UWorld* MyWorld = GetWorld();

	//Required for non BP actors
	RefreshSharedSettings();
	
	if (MyWorld && !MyWorld->IsPreviewWorld())		//This is the changed part from Parent function. We never have a game world so we just check for preview world.
	{
		if (SimBlackboard)
		{
			SimBlackboard->InvalidateAll();
		}

		SimBlackboard = NewObject<UMoverBlackboard>(this, TEXT("MoverBlackboard"), RF_Transient);

		/*RollbackBlackboard = NewObject<URollbackBlackboard>(this, TEXT("RollbackBlackboard"), RF_Transient);
		RollbackBlackboard_InternalWrapper = NewObject<URollbackBlackboard_InternalWrapper>(this, TEXT("RollbackBlackboard_Internal"), RF_Transient);
		RollbackBlackboard_InternalWrapper->Init(*RollbackBlackboard);*/

		// create any internal entries
		static URollbackBlackboard::EntrySettings ModeChangeRecordSettings;
		ModeChangeRecordSettings.SizingPolicy = EBlackboardSizingPolicy::FixedDeclaredSize;
		ModeChangeRecordSettings.FixedSize = 4;
		ModeChangeRecordSettings.PersistencePolicy = EBlackboardPersistencePolicy::Forever;
		ModeChangeRecordSettings.RollbackPolicy = EBlackboardRollbackPolicy::InvalidatedOnRollback;

		//RollbackBlackboard->CreateEntry<FMovementModeChangeRecord>(CommonBlackboard::LastModeChangeRecord, ModeChangeRecordSettings);


		FindDefaultUpdatedComponent();

		// Set up FSM and initial movement states
		/*ModeFSM = NewObject<UMovementModeStateMachine>(this, TEXT("MoverStateMachine"), RF_Transient);
		ModeFSM->ClearAllMovementModes();
		ModeFSM->ClearAllGlobalTransitions();*/

		bool bHasMatchingStartingState = false;

		for (const TPair<FName, TObjectPtr<UBaseMovementMode>>& Element : MovementModes)
		{
			if (Element.Value.Get() == nullptr)
			{
				UE_LOG(LogMover, Warning, TEXT("Invalid Movement Mode type '%s' detected on %s. Mover actor will not function correctly."),
					*Element.Key.ToString(), *GetNameSafe(GetOwner()));
				continue;
			}

			/*ModeFSM->RegisterMovementMode(Element.Key, Element.Value);*/

			bHasMatchingStartingState |= (StartingMovementMode == Element.Key);
		}

		for (TObjectPtr<UBaseMovementModeTransition>& Transition : Transitions)
		{
			/*ModeFSM->RegisterGlobalTransition(Transition);*/
		}

		UE_CLOG(!bHasMatchingStartingState, LogMover, Warning, TEXT("Invalid StartingMovementMode '%s' specified on %s. Mover actor will not function."),
			*StartingMovementMode.ToString(), *GetNameSafe(GetOwner()));

		if (bHasMatchingStartingState && StartingMovementMode != NAME_None)
		{
			/*ModeFSM->SetDefaultMode(StartingMovementMode);
			ModeFSM->QueueNextMode(StartingMovementMode);*/
		}

		// Instantiate our sister backend component that will actually talk to the system driving the simulation
		if (BackendClass)
		{
			UActorComponent* NewLiaisonComp = NewObject<UActorComponent>(this, BackendClass, TEXT("BackendLiaisonComponent"));
			BackendLiaisonComp.SetObject(NewLiaisonComp);
			BackendLiaisonComp.SetInterface(CastChecked<IMoverBackendLiaisonInterface>(NewLiaisonComp));
			if (BackendLiaisonComp)
			{
				NewLiaisonComp->RegisterComponent();
				NewLiaisonComp->InitializeComponent();
				NewLiaisonComp->SetNetAddressable();
			}
		}
		else
		{
			UE_LOG(LogMover, Error, TEXT("No backend class set on %s. Mover actor will not function."), *GetNameSafe(GetOwner()));
		}
	}

	// Gather initial state to fulfill queries
	FMoverSyncState DefaultMoverSyncState;
	/*CreateDefaultInputAndState(CachedLastProducedInputCmd, DefaultMoverSyncState, CachedLastAuxState);*/
	MoverSyncStateDoubleBuffer.SetBufferedData(DefaultMoverSyncState);
	CachedLastUsedInputCmd = CachedLastProducedInputCmd;
	LastMoverDefaultSyncState = MoverSyncStateDoubleBuffer.GetReadable().SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
}
