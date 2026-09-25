// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Components/PrimitiveComponent.h"
#include "TheatreWaypointPathComponent.generated.h"

/**
 * Draws a waypoint path: the dense curve polyline plus a marker at each waypoint.
 *
 * A real primitive with a scene proxy rather than a component visualizer, because visualizers are
 * drawn by the level editor's viewport client and the standalone Theatre shell never calls into
 * that path - the preview would be invisible there. A primitive renders through the ordinary scene
 * renderer in both hosts.
 *
 * Points are supplied in WORLD space and the component is expected to sit at the origin; the path
 * follows authored waypoints, which do not move with any actor.
 */
UCLASS()
class UTheatreWaypointPathComponent : public UPrimitiveComponent
{
	GENERATED_BODY()

public:
	UTheatreWaypointPathComponent();

	/** Replace the drawn path. Polyline is the dense curve; Knots are the waypoints themselves. */
	void SetPath(const TArray<FVector>& InPolyline, const TArray<FVector>& InKnots);

	/** Clear everything currently drawn. */
	void ClearPath();

	const TArray<FVector>& GetPolyline() const { return Polyline; }
	const TArray<FVector>& GetKnots() const { return Knots; }

	/** Half-extent of the cross drawn at each waypoint, in UE cm. */
	float GetKnotMarkerSize() const { return KnotMarkerSize; }

	FLinearColor GetLineColour() const { return LineColour; }
	FLinearColor GetKnotColour() const { return KnotColour; }

	// ~UPrimitiveComponent
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	// ~End UPrimitiveComponent

private:
	/** Recompute Bounds from the current points and push the new geometry to the render thread. */
	void RebuildAndPush();

	TArray<FVector> Polyline;
	TArray<FVector> Knots;

	/** Union of every drawn point, used for CalcBounds. Invalid while the path is empty. */
	FBox PointBounds = FBox(ForceInit);

	float KnotMarkerSize = 12.f;
	FLinearColor LineColour = FLinearColor(0.16f, 0.65f, 0.80f, 1.f);
	FLinearColor KnotColour = FLinearColor(1.f, 0.78f, 0.25f, 1.f);
};
