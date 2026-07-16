// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Navigation/PathFollowingComponent.h"
#include "TheatrePathFollowingComponent.generated.h"


/*
 *Path following component designed to work with ATheatreActor
 */
UCLASS(ClassGroup=(Navigation), meta=(BlueprintSpawnableComponent))
class THEATRE_API UTheatrePathFollowingComponent : public UPathFollowingComponent
{
	GENERATED_BODY()

public:
	
	virtual bool UpdateMovementComponent(bool bForce) override;

};
