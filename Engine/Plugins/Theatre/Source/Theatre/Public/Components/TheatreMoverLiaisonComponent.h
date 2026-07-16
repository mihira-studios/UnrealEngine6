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
};
