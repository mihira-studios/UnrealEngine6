// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Guid.h"
#include "TheatreSection.generated.h"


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

	/* Remaining cine intrinsics captured per frame alongside the transform, in
	   UE units (mm for lens and sensor dimensions, f-number for Aperture).
	   Populated by UTheatreStatics::CaptureCineIntrinsics, transposed into USD
	   attribute tracks by UTheatreStatics::BuildCameraIntrinsicTracks.

	   WHY THESE EXIST. TheatreCameraConsole drives CurrentFocalLength and
	   Filmback.SensorHorizontal/VerticalOffset per tick on the live actor
	   (FCameraLiveOperationContext.cpp:388,404,410), but FTransformInfo carried
	   only Location/Rotation/FocusDistance -- so an operator's zoom or lens
	   shift during a take was captured nowhere, written nowhere, and raised
	   nothing. The take played back the move at whatever focal length the
	   camera happened to hold when the take was loaded.

	   All default to 0: with no UCineCameraComponent present nothing is
	   captured, the resulting track is constant, and save_animation discards it
	   rather than authoring a flat track that would shadow master's static
	   value inside the value clip for the life of the take.

	   Additive UPROPERTYs with defaults -- shot data saved before this change
	   deserializes with these zeroed, which reads identically to "not
	   captured". */
	UPROPERTY(EditAnywhere, Category="Section")
	float FocalLength = 0.f;

	UPROPERTY(EditAnywhere, Category="Section")
	float Aperture = 0.f;

	UPROPERTY(EditAnywhere, Category="Section")
	float SensorWidth = 0.f;

	UPROPERTY(EditAnywhere, Category="Section")
	float SensorHeight = 0.f;

	UPROPERTY(EditAnywhere, Category="Section")
	float SensorHorizontalOffset = 0.f;

	UPROPERTY(EditAnywhere, Category="Section")
	float SensorVerticalOffset = 0.f;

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


/**
 * One authored waypoint on a waypoint take's path.
 *
 * Value data only: the path is rebuilt from these, never from actors in the level. Waypoint
 * handles are transient editing actors spawned from this array, so nothing here may reference one.
 */
USTRUCT(BlueprintType)
struct FTheatreWaypoint
{
	GENERATED_BODY()

	/* World position, UE cm. */
	UPROPERTY(EditAnywhere, Category="Section|Waypoints")
	FVector Location = FVector::ZeroVector;

	/* Seconds spent travelling to the next waypoint. Ignored on the last waypoint. */
	UPROPERTY(EditAnywhere, Category="Section|Waypoints")
	float TravelTimeToNext = 1.f;

	/* Seconds held at this waypoint once it is reached. */
	UPROPERTY(EditAnywhere, Category="Section|Waypoints")
	float WaitTime = 0.f;
};


USTRUCT(BlueprintType)
struct FTheatreWaypointSection : public FTheatreTransformSectionBase
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, Category="Section|Waypoints")
	TArray<FTheatreWaypoint> Waypoints;
	
	UPROPERTY(EditAnywhere, Category="Section|Waypoints")
	TMap<FFrameNumber, FBoneTransformMap> BoneTransforms;

	/* Face the prim along the path as it travels. Off by default: the take otherwise starts
	 * overriding the orientation that composes from master on shots already authored. */
	UPROPERTY(EditAnywhere, Category="Section|Waypoints")
	bool bAutoOrient = false;

	/* Correction applied in the prim's own axes on top of the path-facing rotation, for assets whose
	 * forward is not +X or whose up is not +Z. */
	UPROPERTY(EditAnywhere, Category="Section|Waypoints")
	FRotator RotationOffset = FRotator::ZeroRotator;

	virtual FLinearColor GetSectionColour() const override { return FColor::FromHex("#2AA5CD"); }
	
};


USTRUCT(BlueprintType)
struct FTheatreCameraSection : public FTheatreTransformSectionBase
{
	GENERATED_BODY()
	
public:
	
	virtual FLinearColor GetSectionColour() const override { return FColor::FromHex("#2AA5CD"); }
	
};