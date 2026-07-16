// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Guid.h"
#include "TheatreSection.generated.h"


class ATheatreWaypoint;

/**
 *  
 */
USTRUCT(BlueprintType)
struct FTheatreSectionBase
{
	GENERATED_BODY()
	
	virtual ~FTheatreSectionBase () = default;

public:
	/** Stable identity for this section, assigned on creation. Used to re-resolve the
	 *  section safely instead of caching a raw FStructView into the (reallocatable) array. */
	UPROPERTY()
	FGuid SectionId;

	UPROPERTY(EditAnywhere, Category="Section")
	FName Name = NAME_None;
	
	UPROPERTY(EditAnywhere, Category="Section")
	float SectionLength = 0.f;
	
	UPROPERTY(EditAnywhere, Category="Section")
	FFrameNumber StartFrame;
	
	UPROPERTY(EditAnywhere, Category="Section")
	FFrameNumber EndFrame;
  
	virtual FLinearColor GetSectionColour() const { return FLinearColor::Blue; }
  
};


USTRUCT(BlueprintType)
struct FTheatreAnimationSection : public FTheatreSectionBase
{
	GENERATED_BODY()
	
public:
	UPROPERTY(EditAnywhere, Category="Section|Animation")
	FString AnimationFilePath;
	
	UPROPERTY(EditAnywhere, Category="Section|Animation")
	FName AnimationName;
	
	UPROPERTY(EditAnywhere, Category="Section|Animation")
	float AnimationDuration;	
	
	virtual FLinearColor GetSectionColour() const override { return FColor::FromHex("#F76FAB"); }
	
};


USTRUCT(BlueprintType)
struct FTransformInfo
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, Category="Section")
	FVector Location;

	UPROPERTY(EditAnywhere, Category="Section")
	FRotator Rotation;

	/* Cine-camera focus plane distance (UE cm) captured at this frame. */
	UPROPERTY(EditAnywhere, Category="Section")
	float FocusDistance = 0.f;

};


USTRUCT(BlueprintType)
struct FTheatreTransformSectionBase : public FTheatreSectionBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Section|CachedData")
	TMap<FFrameNumber, FTransformInfo> Transforms;
	
};


USTRUCT(BlueprintType)
struct FBoneTransformMap
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, Category="Bones")
	TMap<FName, FTransform> BoneTransforms;
};


USTRUCT(BlueprintType)
struct FTheatreWaypointSection : public FTheatreTransformSectionBase
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, Category="Section|Waypoints")
	TArray<TSoftObjectPtr<ATheatreWaypoint>> Waypoints;
	
	UPROPERTY(EditAnywhere, Category="Section|Waypoints")
	TMap<FFrameNumber, FBoneTransformMap> BoneTransforms;
	
	virtual FLinearColor GetSectionColour() const override { return FColor::FromHex("#2AA5CD"); }
	
};


USTRUCT(BlueprintType)
struct FTheatreCameraSection : public FTheatreTransformSectionBase
{
	GENERATED_BODY()
	
public:
	
	virtual FLinearColor GetSectionColour() const override { return FColor::FromHex("#2AA5CD"); }
	
};