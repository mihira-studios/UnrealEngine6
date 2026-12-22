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

	/** Tangent arrow line widths, in screen pixels. */
	constexpr float TangentCoreThickness = 3.f;
	constexpr float TangentOutlineThickness = 7.f;

	/** Arrow length as a fraction of the camera distance (perspective) or the ortho view width,
	 *  which holds it at a roughly constant share of the screen. */
	constexpr float TangentLengthPerDistance = 0.15f;
	constexpr float TangentLengthPerOrthoWidth = 0.08f;
	constexpr float TangentMinLength = 10.f;

	/** How far behind the knot the arrow's tail reaches, as a fraction of its forward length. A tail
	 *  makes it read as a line through the waypoint rather than a pointer starting at it. */
	constexpr float TangentTailFraction = 0.5f;
	constexpr float TangentHeadFraction = 0.22f;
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
		, BridgeKnots(InComponent->GetBridgeKnots())
		, LineColour(InComponent->GetLineColour())
		, KnotColour(InComponent->GetKnotColour())
		, BridgeKnotColour(InComponent->GetBridgeKnotColour())
		, KnotMarkerSize(InComponent->GetKnotMarkerSize())
		, bHasTangent(InComponent->HasTangent())
		, TangentOrigin(InComponent->GetTangentOrigin())
		, TangentDirection(InComponent->GetTangentDirection())
		, TangentColour(InComponent->GetTangentColour())
		, TangentOutlineColour(InComponent->GetTangentOutlineColour())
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
			for (int32 k = 0; k < Knots.Num(); ++k)
			{
				const FVector& Knot = Knots[k];
				const FLinearColor& Colour = BridgeKnots.IsValidIndex(k) && BridgeKnots[k] ? BridgeKnotColour : KnotColour;
				const FVector X(KnotMarkerSize, 0.f, 0.f);
				const FVector Y(0.f, KnotMarkerSize, 0.f);
				const FVector Z(0.f, 0.f, KnotMarkerSize);

				PDI->DrawLine(Knot - X, Knot + X, Colour, PathDepthPriority, PathLineThickness);
				PDI->DrawLine(Knot - Y, Knot + Y, Colour, PathDepthPriority, PathLineThickness);
				PDI->DrawLine(Knot - Z, Knot + Z, Colour, PathDepthPriority, PathLineThickness);
			}

			if (bHasTangent)
			{
				DrawTangent(PDI, *Views[ViewIndex]);
			}
		}
	}

	/**
	 * Outlined arrow along the tangent. Drawn last and in the foreground group, so it sits over the
	 * path, the knots, the ghost and any set geometry behind it.
	 *
	 * The core is not separated from its outline by depth bias - both are the same quads in the same
	 * pass, and a rasterizer bias there is left to the depth function to honour. Instead every core
	 * point is pulled a little way toward the camera along its own view ray, which moves it in front
	 * without moving it on screen.
	 */
	void DrawTangent(FPrimitiveDrawInterface* PDI, const FSceneView& View) const
	{
		const bool bPerspective = View.IsPerspectiveProjection();
		const FVector ViewOrigin = View.ViewMatrices.GetViewOrigin();
		const FVector ViewDirection = View.GetViewDirection();

		float Length;
		if (bPerspective)
		{
			Length = TangentLengthPerDistance * FVector::Dist(ViewOrigin, TangentOrigin);
		}
		else
		{
			const float OrthoWidth = 2.f / FMath::Max(View.ViewMatrices.GetProjectionMatrix().M[0][0], UE_SMALL_NUMBER);
			Length = TangentLengthPerOrthoWidth * OrthoWidth;
		}
		Length = FMath::Clamp(Length, TangentMinLength, UTheatreWaypointPathComponent::MaxTangentLength);

		const FVector Tip = TangentOrigin + TangentDirection * Length;
		const FVector Tail = TangentOrigin - TangentDirection * (Length * TangentTailFraction);

		// Head barbs in the plane facing the camera, so the arrowhead never collapses edge-on.
		const FVector ToCamera = bPerspective ? (ViewOrigin - Tip).GetSafeNormal() : -ViewDirection;
		FVector Side = FVector::CrossProduct(TangentDirection, ToCamera).GetSafeNormal();
		if (Side.IsNearlyZero())
		{
			FVector Unused;
			TangentDirection.FindBestAxisVectors(Side, Unused);
		}

		const float HeadLength = Length * TangentHeadFraction;
		const FVector HeadBase = Tip - TangentDirection * HeadLength;
		const FVector BarbA = HeadBase + Side * (HeadLength * 0.55f);
		const FVector BarbB = HeadBase - Side * (HeadLength * 0.55f);

		const float Nudge = FMath::Max(0.5f, Length * 0.02f);
		auto TowardCamera = [&](const FVector& P)
		{
			const FVector Toward = bPerspective ? (ViewOrigin - P).GetSafeNormal() : -ViewDirection;
			return P + Toward * Nudge;
		};

		// Line caps are flat, so each outline segment runs slightly past both ends to frame the core.
		const float Overrun = Length * 0.025f;

		// All outlines, then all cores: a later outline would otherwise paint over an earlier core
		// where the barbs meet the shaft.
		const FVector Segments[3][2] = { { Tail, Tip }, { Tip, BarbA }, { Tip, BarbB } };
		for (const auto& Segment : Segments)
		{
			const FVector Along = (Segment[1] - Segment[0]).GetSafeNormal();
			PDI->DrawLine(Segment[0] - Along * Overrun, Segment[1] + Along * Overrun, TangentOutlineColour,
				PathDepthPriority, TangentOutlineThickness, 0.f, true);
		}
		for (const auto& Segment : Segments)
		{
			PDI->DrawLine(TowardCamera(Segment[0]), TowardCamera(Segment[1]), TangentColour,
				PathDepthPriority, TangentCoreThickness, 0.f, true);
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
			+ Polyline.GetAllocatedSize() + Knots.GetAllocatedSize() + BridgeKnots.GetAllocatedSize();
	}

private:
	TArray<FVector> Polyline;
	TArray<FVector> Knots;
	TArray<bool> BridgeKnots;
	FLinearColor LineColour;
	FLinearColor KnotColour;
	FLinearColor BridgeKnotColour;
	float KnotMarkerSize;
	bool bHasTangent;
	FVector TangentOrigin;
	FVector TangentDirection;
	FLinearColor TangentColour;
	FLinearColor TangentOutlineColour;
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

void UTheatreWaypointPathComponent::SetPath(const TArray<FVector>& InPolyline, const TArray<FVector>& InKnots, const TArray<bool>& InBridgeKnots)
{
	Polyline = InPolyline;
	Knots = InKnots;
	BridgeKnots = InBridgeKnots;
	RebuildAndPush();
}

void UTheatreWaypointPathComponent::ClearPath()
{
	Polyline.Reset();
	Knots.Reset();
	BridgeKnots.Reset();
	bHasTangent = false;
	RebuildAndPush();
}

void UTheatreWaypointPathComponent::SetTangent(const FVector& Origin, const FVector& Direction)
{
	if (bHasTangent && TangentOrigin.Equals(Origin) && TangentDirection.Equals(Direction))
	{
		return;
	}

	bHasTangent = true;
	TangentOrigin = Origin;
	TangentDirection = Direction.GetSafeNormal();
	RebuildAndPush();
}

void UTheatreWaypointPathComponent::ClearTangent()
{
	if (!bHasTangent)
	{
		return;
	}

	bHasTangent = false;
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
	if (bHasTangent)
	{
		// The arrow's length is only known per view, so bound it by its ceiling.
		PointBounds += FBox::BuildAABB(TangentOrigin, FVector(MaxTangentLength));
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
