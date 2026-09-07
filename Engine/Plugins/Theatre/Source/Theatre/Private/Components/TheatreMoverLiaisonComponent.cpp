// Copyright Mihira Visual Labs
// Created by Srinath Sourirajan
// Created on 12/01/2026


#include "Components/TheatreMoverLiaisonComponent.h"

#include "MoverComponent.h"
#include "GameFramework/Actor.h"

// Distinct category name on purpose: TheatreActor.cpp already declares a static LogTheatreDriveChain,
// and two DEFINE_LOG_CATEGORY_STATIC with the same name in different TUs trips UE's duplicate-category
// registration check.
DEFINE_LOG_CATEGORY_STATIC(LogTheatreLiaison, Log, All);


// Sets default values for this component's properties
UTheatreMoverLiaisonComponent::UTheatreMoverLiaisonComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;

	// Belt-and-braces only — NOT the fix for anything, and an earlier version of this comment claimed
	// otherwise. Recorded honestly because a confidently-wrong comment is worse than no comment.
	//
	// What is true: an editor world ticks LEVELTICK_ViewportsOnly, and bTickInEditor
	// (UActorComponent.h:294 — the flag lives on the component, NOT on PrimaryComponentTick) is one of
	// the three ways past that gate.
	//
	// What is NOT true: that this was why the ADR 32 D4 spike saw zero movement. The Mover simulation
	// does not run on PrimaryComponentTick at all — it runs on the liaison's three custom tick
	// functions (ProduceInput / SimulateMovement / ApplyState), and each of those passes a hard-coded
	// `/*bTickInEditor=*/ false` (MoverStandaloneLiaison.cpp:528, 555, 583). Those literals are
	// nonetheless SATISFIED here, because ExecuteTickHelper (Actor.h:4886-4889) ORs in
	// `MyOwner->ShouldTickIfViewportsOnly()`, and ATheatreActor overrides that to true
	// (TheatreActor.h:66). So the simulation was always allowed to tick and this flag changed nothing.
	//
	// Kept because it is correct for this component's own PrimaryComponentTick and costs nothing.
	bTickInEditor = true;
}

void UTheatreMoverLiaisonComponent::BeginPlay()
{
	// PROBE — the one link the ADR 32 D4 spike could not see. Unconditional and once-per-lifetime, so
	// it costs nothing and cannot be missed by forgetting a CVar (which already cost a round trip).
	//
	// The parent's BeginPlay is where the simulation is actually brought to life
	// (MoverStandaloneLiaison.cpp:190-221): it caches MoverComp from
	// GetOwner()->FindComponentByClass<UMoverComponent>() and calls
	// Simulation->InitializeSimulationState. Every one of its failure paths is silent from the
	// outside, so all three preconditions are logged BEFORE Super runs.
	const AActor* OwnerActor = GetOwner();
	const UMoverComponent* FoundMover = OwnerActor ? OwnerActor->FindComponentByClass<UMoverComponent>() : nullptr;

	UE_LOG(LogTheatreLiaison, Log,
		TEXT("[Liaison::BeginPlay] ENTERED. owner=%s  outer=%s  registered=%d  foundMoverComp=%s  netMode=%d"),
		*GetNameSafe(OwnerActor),
		*GetNameSafe(GetOuter()),
		IsRegistered() ? 1 : 0,
		*GetNameSafe(FoundMover),
		OwnerActor ? static_cast<int32>(OwnerActor->GetNetMode()) : -1);

	// Read this line as follows when the log comes back:
	//   ABSENT ENTIRELY  -> BeginPlay never ran on this component. It is created with the
	//                       UTheatreMoverComponent as Outer (TheatreMoverComponent.cpp:98), so if it
	//                       never landed in the actor's OwnedComponents, AActor::DispatchBeginPlay
	//                       cannot reach it. The simulation is then never initialised and nothing
	//                       anywhere reports a problem — which matches what we measured exactly.
	//   owner=None       -> the parent's `if (const AActor* OwnerActor = GetOwner())` guard fails and
	//                       the entire init block is skipped, silently.
	//   foundMoverComp=None -> the parent takes its else branch and DISABLES all three of its tick
	//                       functions (MoverStandaloneLiaison.cpp:216-219). Dead by design.
	//   all populated    -> init preconditions are fine and the break is further in; next probe goes
	//                       inside TickInputProduction.

	Super::BeginPlay();
}
