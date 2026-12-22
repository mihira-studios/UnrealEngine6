// Copyright Mihira Visual Labs
// Created by Srinath Sourirajan
// Created on 19/02/2026

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "TheatreAudioStatics.generated.h"

// Foley.Event.Jump / Foley.Event.Land are registered from Config/Tags/TheatreFoley.ini, not as native tags: a native tag defined
// in an Editor-type module fires an ensure at every editor start (NativeGameplayTags.cpp:41). Nothing in C++ referenced them.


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
