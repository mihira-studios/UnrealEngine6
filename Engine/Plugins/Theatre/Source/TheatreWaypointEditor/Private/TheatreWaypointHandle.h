// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TheatreWaypointHandle.generated.h"

class UTheatreWaypointTake;
class UStaticMeshComponent;

/**
 * Transient editing handle for one authored waypoint.
 *
 * Spawned from the take's waypoint array when a waypoint section is being edited and destroyed when
 * it is not - the array is the source of truth, never this actor. Existing only while editing is
 * what lets the take persist waypoints as value data; a take that stored actor references lost them
 * on reload, because actors do not survive with the shot asset.
 *
 * It exists as an actor purely to borrow the editor's selection and transform gizmo. Dragging it
 * writes straight back through the take's mutators, which rebuild the curve.
 */
UCLASS()
class ATheatreWaypointHandle : public AActor
{
	GENERATED_BODY()

public:
	ATheatreWaypointHandle();

	/** Bind this handle to the waypoint it represents. */
	void InitialiseHandle(UTheatreWaypointTake* InTake, int32 InSectionIndex, int32 InWaypointIndex);

	int32 GetSectionIndex() const { return SectionIndex; }
	int32 GetWaypointIndex() const { return WaypointIndex; }
	UTheatreWaypointTake* GetOwningTake() const { return OwningTake.Get(); }

	/**
	 * Push this handle's current location, and its rotation when the user turned it, back into the
	 * take. A turned handle sets the waypoint's custom direction.
	 *
	 * Called from two places because the two hosts report a drag differently: the stock editor
	 * calls PostEditMove, while the standalone shell's ITF gizmo never does - it broadcasts a
	 * component property change from FTheatreViewportClient::EndGizmoManipulationAndWriteBack
	 * instead, which the subsystem listens for. Both take mutators early-out on an unchanged value,
	 * so being called twice costs nothing.
	 */
	void CommitTransform(bool bFinished);

	/**
	 * Turn the handle to the path's direction through its waypoint, without committing anything.
	 * The rotation shown is what a later commit compares against, so only a user's turn counts.
	 */
	void ShowDirection(const FRotator& Rotation);

#if WITH_EDITOR
	virtual void PostEditMove(bool bFinished) override;
#endif

private:
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Marker;

	TWeakObjectPtr<UTheatreWaypointTake> OwningTake;
	int32 SectionIndex = INDEX_NONE;
	int32 WaypointIndex = INDEX_NONE;

	/** The rotation last shown by ShowDirection or committed. Anything else is the user's turn. */
	FRotator ShownRotation = FRotator::ZeroRotator;
};
