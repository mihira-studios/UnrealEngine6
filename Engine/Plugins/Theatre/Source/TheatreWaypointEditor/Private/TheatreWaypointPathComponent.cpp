// Copyright Mihira Visual Labs Pvt Ltd

#include "TheatreWaypointPathComponent.h"

#include "PrimitiveSceneProxy.h"
#include "SceneManagement.h"
#include "Engine/Engine.h"

namespace
{
	/** Depth priority that keeps the preview readable when it passes behind set geometry. */
	constexpr uint8 PathDepthPriority = SDPG_Foreground;
	constexpr float PathLineThickness = 2.f;
}

/**
 * Render-thread copy of the path. Points are copied at proxy construction: the game-thread arrays
 * can be edited while a frame is in flight, so the proxy must never reference them.
 */
class FTheatreWaypointPathSceneProxy final : public FPrimitiveSceneProxy
{
public:
	SIZE_T GetTypeHash() const override
	{
		static SIZE_T UniquePointer;
		return reinterpret_cast<SIZE_T>(&UniquePointer);
	}

	explicit FTheatreWaypointPathSceneProxy(const UTheatreWaypointPathComponent* InComponent)
		: FPrimitiveSceneProxy(InComponent)
		, Polyline(InComponent->GetPolyline())
		, Knots(InComponent->GetKnots())
		, LineColour(InComponent->GetLineColour())
		, KnotColour(InComponent->GetKnotColour())
		, KnotMarkerSize(InComponent->GetKnotMarkerSize())
	{
		bWillEverBeLit = false;
	}

	virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views,
		const FSceneViewFamily& ViewFamily, uint32 VisibilityMap,
		FMeshElementCollector& Collector) const override
	{
		for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
		{
			if (!(VisibilityMap & (1 << ViewIndex)))
			{
				continue;
			}

			FPrimitiveDrawInterface* PDI = Collector.GetPDI(ViewIndex);
			if (!PDI)
			{
				continue;
			}

			for (int32 i = 0; i + 1 < Polyline.Num(); ++i)
			{
				PDI->DrawLine(Polyline[i], Polyline[i + 1], LineColour, PathDepthPriority,
					PathLineThickness);
			}

			// Three axis-aligned bars per waypoint: readable from any camera angle without needing
			// a mesh, and cheap enough that a long path costs nothing.
			for (const FVector& Knot : Knots)
			{
				const FVector X(KnotMarkerSize, 0.f, 0.f);
				const FVector Y(0.f, KnotMarkerSize, 0.f);
				const FVector Z(0.f, 0.f, KnotMarkerSize);

				PDI->DrawLine(Knot - X, Knot + X, KnotColour, PathDepthPriority, PathLineThickness);
				PDI->DrawLine(Knot - Y, Knot + Y, KnotColour, PathDepthPriority, PathLineThickness);
				PDI->DrawLine(Knot - Z, Knot + Z, KnotColour, PathDepthPriority, PathLineThickness);
			}
		}
	}

	virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
	{
		FPrimitiveViewRelevance Result;
		Result.bDrawRelevance = IsShown(View);
		Result.bDynamicRelevance = true;
		Result.bShadowRelevance = false;
		Result.bEditorPrimitiveRelevance = UseEditorCompositing(View);
		return Result;
	}

	virtual uint32 GetMemoryFootprint() const override { return sizeof(*this) + GetAllocatedSize(); }

	uint32 GetAllocatedSize() const
	{
		return FPrimitiveSceneProxy::GetAllocatedSize()
			+ Polyline.GetAllocatedSize() + Knots.GetAllocatedSize();
	}

private:
	TArray<FVector> Polyline;
	TArray<FVector> Knots;
	FLinearColor LineColour;
	FLinearColor KnotColour;
	float KnotMarkerSize;
};

UTheatreWaypointPathComponent::UTheatreWaypointPathComponent()
{
	PrimaryComponentTick.bCanEverTick = false;

	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetCastShadow(false);
	bHiddenInGame = true;
	bUseEditorCompositing = true;
	SetGenerateOverlapEvents(false);
}

void UTheatreWaypointPathComponent::SetPath(const TArray<FVector>& InPolyline, const TArray<FVector>& InKnots)
{
	Polyline = InPolyline;
	Knots = InKnots;
	RebuildAndPush();
}

void UTheatreWaypointPathComponent::ClearPath()
{
	Polyline.Reset();
	Knots.Reset();
	RebuildAndPush();
}

void UTheatreWaypointPathComponent::RebuildAndPush()
{
	PointBounds = FBox(ForceInit);
	for (const FVector& P : Polyline)
	{
		PointBounds += P;
	}
	for (const FVector& P : Knots)
	{
		PointBounds += P;
	}

	// Bounds first: a stale bound would let the renderer cull geometry that is now on screen.
	UpdateBounds();
	MarkRenderStateDirty();
}

FBoxSphereBounds UTheatreWaypointPathComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	if (!PointBounds.IsValid)
	{
		return FBoxSphereBounds(LocalToWorld.GetLocation(), FVector::ZeroVector, 0.f);
	}

	// Points are already world space, so the component transform is deliberately not applied.
	// Padded by the marker size so a waypoint cross at the extremity is never culled.
	return FBoxSphereBounds(PointBounds.ExpandBy(KnotMarkerSize));
}

FPrimitiveSceneProxy* UTheatreWaypointPathComponent::CreateSceneProxy()
{
	if (Polyline.Num() < 2 && Knots.Num() == 0)
	{
		return nullptr;
	}

	return new FTheatreWaypointPathSceneProxy(this);
}
