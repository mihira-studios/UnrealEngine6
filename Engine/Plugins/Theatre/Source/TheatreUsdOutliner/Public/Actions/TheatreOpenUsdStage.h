// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "TheatreUsdAction.h"

class AUsdStageActor;
/**
 * 
 */
class THEATREUSDOUTLINER_API FTheatreOpenUsdStage : public FTheatreUsdAction
{
public:
	FTheatreOpenUsdStage(const FString& InUsdStagePath)
		:UsdStagePath(InUsdStagePath)
	{}

	virtual bool Execute() override;

	inline AUsdStageActor* GetUsdStageActor() const { return UsdStageActor; }

private:
	FString UsdStagePath;
	AUsdStageActor* UsdStageActor = nullptr;
};
