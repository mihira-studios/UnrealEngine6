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

	UTheatrePathFollowingComponent();

	virtual bool UpdateMovementComponent(bool bForce) override;

	/**
	 * LEAD RULING A5 (2026-09-07): Theatre actors reach the EXACT mark, unlike a game agent.
	 *
	 * Forces bReachTestIncludesAgentRadius and bReachTestIncludesGoalRadius OFF on every request,
	 * whatever the caller passed. See the .cpp for why this is the only place it can be done.
	 */
	virtual FAIRequestID RequestMove(const FAIMoveRequest& RequestData, FNavPathSharedPtr InPath) override;

};
