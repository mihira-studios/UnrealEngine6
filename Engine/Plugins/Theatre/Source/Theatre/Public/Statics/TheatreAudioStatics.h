// Copyright Mihira Visual Labs
// Created by Srinath Sourirajan
// Created on 19/02/2026

#pragma once

#include "CoreMinimal.h"
#include "NativeGameplayTags.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "TheatreAudioStatics.generated.h"


UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_FOLEY_Jump)
UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_FOLEY_Land)


USTRUCT(BlueprintType)
struct FFoleyEventParams
{
	GENERATED_BODY()
	
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Params)
	AActor* EventOwner = nullptr;
	
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Params)
	float Volume = 1.f;
	
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Params)
	float Pitch = 1.f;
	
};


UCLASS()
class THEATRE_API UTheatreAudioStatics : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
	
public:
	
	UFUNCTION(BlueprintCallable, Category = Audio)
	static void PlayFoleyEvent(const FGameplayTag& Event, const FFoleyEventParams& Params);
};
