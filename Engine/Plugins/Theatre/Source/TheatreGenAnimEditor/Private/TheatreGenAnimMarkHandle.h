// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TheatreGenAnimMarkHandle.generated.h"

class UTheatreGenAnimTake;
class UStaticMeshComponent;

/**
 * Transient editing handle for one authored GenAnim mark.
 *
 * Copy-adapted from Source/TheatreWaypointEditor/Private/TheatreWaypointHandle.h/.cpp (PF1) - same
 * shape (a mesh actor that borrows the editor's selection + transform gizmo), keyed by MARK NAME
 * rather than a waypoint index, because marks are named ("m001", ...) and reordered, not indexed.
 *
 * Exists only while its take's card is open (doc 55 S9 / D15): spawned by
 * UTheatreGenAnimEditorSubsystem::RebuildHandles with SpawnParams.ObjectFlags = RF_Transient
 * (assignment, not |=, PF5) so it carries no RF_Transactional - a transactional handle would give
 * Ctrl+Z a "Move Actor" step that moves the handle without moving the mark (doc 55 PF5).
 *
 * The mark array (USD, via the projection) is the only durable state; this actor is never written
 * back to as a stage transform (no UsdPrimTwin/component write, no set_prim_transform - doc 53 S4.1).
 */
UCLASS()
class ATheatreGenAnimMarkHandle : public AActor
{
	GENERATED_BODY()

public:
	ATheatreGenAnimMarkHandle();

	/** Bind this handle to the mark it represents. */
	void InitialiseHandle(UTheatreGenAnimTake* InTake, const FString& InMarkName);

	const FString& GetMarkName() const { return MarkName; }
	UTheatreGenAnimTake* GetOwningTake() const { return OwningTake.Get(); }

	/**
	 * Push this handle's current location back into the mark via TheatreGenAnim::Edit::SetMark.
	 *
	 * Called from two places because the two hosts report a drag differently (see
	 * TheatreWaypointHandle::CommitLocation, whose comment this mirrors): the stock editor calls
	 * PostEditMove(true) on drag end, while the standalone shell's ITF gizmo never does - it
	 * broadcasts a component property change on drag end instead, which the subsystem listens for
	 * and forwards here. Commits EXACTLY ONCE per drag (doc 55 PF5) - this is only ever called with
	 * the drag already finished, never per mouse-move.
	 */
	void CommitLocation();

#if WITH_EDITOR
	virtual void PostEditMove(bool bFinished) override;
#endif

private:
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Marker;

	TWeakObjectPtr<UTheatreGenAnimTake> OwningTake;
	FString MarkName;
};
