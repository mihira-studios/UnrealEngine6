// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 09/02/2026

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "TimelineUSDHelpers.generated.h"


class UTheatreShots;

UCLASS()
class THEATRE_API UTimelineUSDHelpers : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
	
public:
	
	UFUNCTION(BlueprintCallable, Category = Theatre)
	static void WriteShotToUSD(UTheatreShots* Shot);
	
};
