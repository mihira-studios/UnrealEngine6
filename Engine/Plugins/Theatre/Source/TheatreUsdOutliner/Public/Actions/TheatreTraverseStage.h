// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Actions/TheatreUsdAction.h"

class AUsdStageActor;

/**
 * 
 */
class THEATREUSDOUTLINER_API FTheatreTraverseStage : public FTheatreUsdAction
{
public:
	FTheatreTraverseStage(AUsdStageActor* InUsdStageActor)
		:UsdStageActor(InUsdStageActor)
	{}

	virtual bool Execute() override;
private:
	AUsdStageActor* UsdStageActor;
};
