// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "UsdWrappers/ForwardDeclarations.h"
#include "TheatreAssetLibraryStatics.generated.h"


class AUsdStageActor;
struct FTheatreAssetDefinition;


UCLASS()
class THEATREASSETLIBRARY_API UTheatreAssetLibraryStatics : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
	
public:

	static void AddUSDStage(const AUsdStageActor& StageActor, const FTheatreAssetDefinition& StageToAdd, const FTransform& SpawnTransform);
	
};
