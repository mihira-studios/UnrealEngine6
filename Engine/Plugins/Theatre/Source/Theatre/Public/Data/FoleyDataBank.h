// Copyright Mihira Visual Labs
// Created by Srinath Sourirajan
// Created on 19/02/2026

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTags.h"
#include "FoleyDataBank.generated.h"


/*
 *Foley bank asset inspired by the Foley bank system in Game Animation Sample Project
 */
UCLASS()
class THEATRE_API UFoleyDataBank : public UPrimaryDataAsset
{
	GENERATED_BODY()
	
protected:
	
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = Assets)
	TMap<FGameplayTag,	USoundBase*> Assets;
	
public:
	
	UFUNCTION(BlueprintCallable, Category = "Foley")
	USoundBase* GetSoundFromFoleyEvent(const FGameplayTag& Event);
	
};
