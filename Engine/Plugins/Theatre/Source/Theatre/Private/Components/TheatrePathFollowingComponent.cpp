// Fill out your copyright notice in the Description page of Project Settings.


#include "Components/TheatrePathFollowingComponent.h"


bool UTheatrePathFollowingComponent::UpdateMovementComponent(bool bForce)
{
	if (AActor* Actor = GetOwner())
	{
		SetNavMovementInterface(Actor->FindComponentByInterface<INavMovementInterface>());
		return true;
	}
	return false;
}

