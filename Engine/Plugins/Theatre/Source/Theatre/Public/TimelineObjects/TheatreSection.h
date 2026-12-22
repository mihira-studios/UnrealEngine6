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
	
	/** The animation's length in FRAMES (the shot's frames, both ends included), despite the float type and despite the
	 *  scene-data sidecar's `theatre:section:animationDurationSeconds` (which is SECONDS, as named, and is not written
	 *  for anim takes: they are never registered, doc 115 section 12). Never copy one into the other. Set by AddSection /
	 *  InitFromFile / InitFromDiskReadOnly; 0 = unknown (filled on shot load, UTheatreShots::FillMissingAnimTakeLengths).
	 *  Not renamed: it is persisted in every shot uasset. */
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

	/* When set, the path runs through this waypoint along Direction instead of the automatic tangent. */
	UPROPERTY(EditAnywhere, Category="Section|Waypoints")
	bool bCustomDirection = false;

	/* The path's direction through this waypoint when bCustomDirection is set: along its +X. Roll is ignored. */
	UPROPERTY(EditAnywhere, Category="Section|Waypoints")
	FRotator Direction = FRotator::ZeroRotator;

	/* Set by a shot split: the waypoint where the path was cut, first or last of its part. */
	UPROPERTY()
	bool bBridgePoint = false;

	/* Set by a shot split: the derivative (UE cm per unit span parameter) the span ending here arrives with, in
	 * place of the automatic one. It keeps the shape the waypoints cut away gave the path. A custom direction turns
	 * it and keeps its length. */
	UPROPERTY()
	bool bHasStoredInTangent = false;

	UPROPERTY()
	FVector StoredInTangent = FVector::ZeroVector;

	/* As StoredInTangent, for the span leaving this waypoint. */
	UPROPERTY()
	bool bHasStoredOutTangent = false;

	UPROPERTY()
	FVector StoredOutTangent = FVector::ZeroVector;

	void ClearStoredTangents()
	{
		bHasStoredInTangent = false;
		bHasStoredOutTangent = false;
		StoredInTangent = FVector::ZeroVector;
		StoredOutTangent = FVector::ZeroVector;
	}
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

	/* Rotation offset in the prim's own axes, applied on top of whichever rotation the section
	 * produces: path-facing, the tangent lock, or - with both off - the prim's static rotation. Zero
	 * with both off leaves rotation undriven. */
	UPROPERTY(EditAnywhere, Category="Section|Waypoints")
	FRotator RotationOffset = FRotator::ZeroRotator;

	/* Hold the prim's rotation fixed relative to the path tangent. Mutually exclusive with
	 * bAutoOrient. Toggled through UTheatreWaypointTake so the lock below is taken with it. */
	UPROPERTY(VisibleAnywhere, Category="Section|Waypoints")
	bool bKeepTangentRelative = false;

	/* The prim's rotation relative to the start tangent's frame, captured when bKeepTangentRelative
	 * was turned on. Not user-editable: re-toggling re-captures it from the prim. */
	UPROPERTY()
	FQuat TangentRelativeRotation = FQuat::Identity;

	virtual FLinearColor GetSectionColour() const override { return FColor::FromHex("#2AA5CD"); }
	
};


USTRUCT(BlueprintType)
struct FTheatreCameraSection : public FTheatreTransformSectionBase
{
	GENERATED_BODY()
	
public:
	
	virtual FLinearColor GetSectionColour() const override { return FColor::FromHex("#2AA5CD"); }
	
};