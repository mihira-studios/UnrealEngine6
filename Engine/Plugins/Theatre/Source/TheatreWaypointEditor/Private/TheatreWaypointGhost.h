// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TheatreWaypointGhost.generated.h"

class UMaterialInterface;
class UMeshComponent;

/**
 * Translucent stand-in showing how the driven prim will sit at the waypoint being adjusted.
 *
 * Built by copying the prim's own mesh components, so the silhouette is the real one rather than a
 * proxy shape. Transient and short-lived: spawned when a single waypoint handle is selected,
 * destroyed the moment it is not.
 *
 * FOLLOWS ITS HANDLE BY ATTACHMENT, NOT BY TICKING. The root is attached to the handle with
 * SetAbsolute(location=relative, rotation=absolute, scale=absolute), so dragging the handle moves
 * the ghost for free while its own orientation and size stay whatever the pose says. That split is
 * also the seam for the planned full-transform waypoints: today the rotation and scale come from
 * the live prim, and when waypoints carry their own they are simply passed to SetGhostPose instead.
 */
UCLASS()
class ATheatreWaypointGhost : public AActor
{
	GENERATED_BODY()

public:
	ATheatreWaypointGhost();

	/**
	 * Mirror SourceActor's mesh components onto this ghost.
	 *
	 * Returns false when the source has nothing renderable - the caller should then destroy the
	 * ghost rather than leave an empty actor in the level.
	 */
	bool BuildFrom(const AActor* SourceActor);

	/** Rotation and scale the ghost holds while it follows its handle's position. */
	void SetGhostPose(const FRotator& Rotation, const FVector& Scale);

private:
	/** Ghost look-up: a Theatre material if the project has one, else an engine fallback. */
	static UMaterialInterface* ResolveGhostMaterial();

	UPROPERTY()
	TArray<TObjectPtr<UMeshComponent>> GhostComponents;
};
