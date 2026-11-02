// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TheatreGhostActor.generated.h"

class UMaterialInterface;
class UMeshComponent;
class USceneComponent;

/** Look of one ghost. Default = the waypoint ghost's cyan, so existing callers are unchanged. */
struct THEATRE_API FTheatreGhostStyle
{
	FLinearColor Colour = FLinearColor(0.16f, 0.65f, 0.80f, 0.35f);
	float CoreBrightness = 0.5f;
	float RimStrength = 5.0f;
	/** True = the viewport can click/drag the ghost's meshes (hit proxies; the actor is selectable). */
	bool bSelectable = false;
};

/**
 * Translucent stand-in built by copying a prim's own mesh components, so the silhouette is the real one rather than a
 * proxy shape. The reusable half of what used to live only in TheatreWaypointEditor (ATheatreWaypointGhost, now a thin
 * subclass); Route's proposal ghosts (BA3b, doc 80b section 8 item 8) and the planned C6 Route handles share it.
 *
 * Transient and short-lived: spawn RF_Transient + bHideFromSceneOutliner, destroy when no longer needed.
 *
 * The copy is of the REFERENCE pose, deliberately: following a live pose would mean ticking an anim instance for a
 * preview, and a ghost answers "where does it land", not "what is it doing when it gets there".
 */
UCLASS()
class THEATRE_API ATheatreGhostActor : public AActor
{
	GENERATED_BODY()

public:
	ATheatreGhostActor();

	/**
	 * Mirror every mesh component of SourceActor onto this ghost.
	 * Returns false when the source has nothing renderable - the caller should then destroy the ghost.
	 */
	bool BuildFrom(const AActor* SourceActor, const FTheatreGhostStyle& Style = FTheatreGhostStyle());

	/**
	 * Mirror the mesh components found on SourceRoot and everything attached beneath it. For a USD stage a prim's
	 * generated component is a COMPONENT of the stage actor, not an actor of its own, so BuildFrom(actor) would copy the
	 * whole stage; this copies just the slot prim's subtree. Meshes keep their transform relative to SourceRoot.
	 */
	bool BuildFromComponentTree(const USceneComponent* SourceRoot, const FTheatreGhostStyle& Style = FTheatreGhostStyle());

	/** Rotation and scale the ghost holds while it follows its handle's position (waypoint ghost's contract). */
	void SetGhostPose(const FRotator& Rotation, const FVector& Scale);

	int32 NumGhostMeshes() const { return GhostComponents.Num(); }

protected:
	/** Ghost look-up: a Theatre material if the project has one, else an engine fallback. */
	static UMaterialInterface* ResolveGhostMaterial();

private:
	void CopyMesh(const UMeshComponent* Source, const FTransform& SourceRoot, UMaterialInterface* GhostMaterial, const FTheatreGhostStyle& Style);

	UPROPERTY()
	TArray<TObjectPtr<UMeshComponent>> GhostComponents;
};
