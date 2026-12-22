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

	/** Replace the drawn path. Polyline is the dense curve; Knots are the waypoints themselves. BridgeKnots marks,
	 *  per knot, a Bridge Point (drawn in BridgeKnotColour); empty marks none. */
	void SetPath(const TArray<FVector>& InPolyline, const TArray<FVector>& InKnots, const TArray<bool>& InBridgeKnots = TArray<bool>());

	/** Clear everything currently drawn, tangent included. */
	void ClearPath();

	/**
	 * Draw a tangent arrow at Origin pointing along Direction (unit). Its length and line width are
	 * resolved per view in screen terms, so it reads the same at any distance.
	 */
	void SetTangent(const FVector& Origin, const FVector& Direction);
	void ClearTangent();

	bool HasTangent() const { return bHasTangent; }
	const FVector& GetTangentOrigin() const { return TangentOrigin; }
	const FVector& GetTangentDirection() const { return TangentDirection; }

	const TArray<FVector>& GetPolyline() const { return Polyline; }
	const TArray<FVector>& GetKnots() const { return Knots; }
	const TArray<bool>& GetBridgeKnots() const { return BridgeKnots; }

	/** Half-extent of the cross drawn at each waypoint, in UE cm. */
	float GetKnotMarkerSize() const { return KnotMarkerSize; }

	FLinearColor GetLineColour() const { return LineColour; }
	FLinearColor GetKnotColour() const { return KnotColour; }
	FLinearColor GetBridgeKnotColour() const { return BridgeKnotColour; }
	FLinearColor GetTangentColour() const { return TangentColour; }
	FLinearColor GetTangentOutlineColour() const { return TangentOutlineColour; }

	/** Upper bound on the arrow's world length. Bounds are padded by it so the arrow is never culled. */
	static constexpr float MaxTangentLength = 2000.f;

	// ~UPrimitiveComponent
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	// ~End UPrimitiveComponent

private:
	/** Recompute Bounds from the current points and push the new geometry to the render thread. */
	void RebuildAndPush();

	TArray<FVector> Polyline;
	TArray<FVector> Knots;
	TArray<bool> BridgeKnots;

	/** Union of every drawn point, used for CalcBounds. Invalid while the path is empty. */
	FBox PointBounds = FBox(ForceInit);

	bool bHasTangent = false;
	FVector TangentOrigin = FVector::ZeroVector;
	FVector TangentDirection = FVector::ForwardVector;

	float KnotMarkerSize = 12.f;
	FLinearColor LineColour = FLinearColor(0.16f, 0.65f, 0.80f, 1.f);
	FLinearColor KnotColour = FLinearColor(1.f, 0.78f, 0.25f, 1.f);
	/** A Bridge Point's cross: white, apart from the amber of every other waypoint. */
	FLinearColor BridgeKnotColour = FLinearColor::White;
	/** Magenta core over a near-black outline: the outline carries it on light backgrounds, the core
	 *  on dark ones, and the hue is far from both the path cyan and the knot amber. */
	FLinearColor TangentColour = FLinearColor(1.f, 0.05f, 0.75f, 1.f);
	FLinearColor TangentOutlineColour = FLinearColor(0.005f, 0.005f, 0.005f, 1.f);
};
