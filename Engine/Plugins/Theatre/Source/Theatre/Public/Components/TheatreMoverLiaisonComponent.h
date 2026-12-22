// Copyright Mihira Visual Labs
// Created by Srinath Sourirajan
// Created on 12/01/2026

#pragma once

#include "CoreMinimal.h"
#include "Backends/MoverStandaloneLiaison.h"
#include "TheatreMoverLiaisonComponent.generated.h"

/*
 *Custom liaison component for ATheatreActor
 */
UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class THEATRE_API UTheatreMoverLiaisonComponent : public UMoverStandaloneLiaisonComponent
{
	GENERATED_BODY()

public:
	// Sets default values for this component's properties
	UTheatreMoverLiaisonComponent();

	/**
	 * PROBE ONLY (ADR 32 D4 spike, 2026-09-03). Logs whether this component's BeginPlay runs at all
	 * and whether the parent's init preconditions hold, then calls Super.
	 *
	 * Why here: with Theatre.Nav.DriveChainTrace on, NEITHER ATheatreActor::OnProduceInput NOR
	 * OnMovementModeChanged ever fires, so the Mover simulation is not running. The parent's BeginPlay
	 * (MoverStandaloneLiaison.cpp:190-221) is where MoverComp is cached and
	 * Simulation->InitializeSimulationState is called; if it never runs, or runs and fails its
	 * FindComponentByClass<UMoverComponent> guard, the simulation is inert and NOTHING downstream
	 * reports an error. This component is created with the UTheatreMoverComponent as its Outer
	 * (TheatreMoverComponent.cpp:98) rather than the actor, which is unusual enough to be worth
	 * confirming rather than assuming.
	 */
	virtual void BeginPlay() override;
};
