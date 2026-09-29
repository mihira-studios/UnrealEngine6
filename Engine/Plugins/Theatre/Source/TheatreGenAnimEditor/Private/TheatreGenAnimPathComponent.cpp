// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreGenAnimPathComponent.h"

#include "PrimitiveSceneProxy.h"
#include "SceneManagement.h"
#include "Engine/Engine.h"

// Copy-adapted from Source/TheatreWaypointEditor/Private/TheatreWaypointPathComponent.cpp (PF1):
// same SDPG_Foreground / FPrimitiveSceneProxy shape, extended to draw several takes' worth of
// styled entries (solid / templated-dashed / ghost-dim / marks-only) plus proximity lines instead
// of one polyline + knot set.

namespace
{
	constexpr uint8 PathDepthPriority = SDPG_Foreground;
	constexpr float SolidLineThickness = 3.f;
	constexpr float TemplatedLineThickness = 2.f;
	constexpr float ProximityLineThickness = 2.5f;

	/** Dash / gap length in UE cm for Templated and Ghost styles. */
	constexpr float DashLengthCm = 40.f;
	constexpr float GapLengthCm = 25.f;

	const FLinearColor TemplatedColour = FLinearColor(FColor::FromHex(TEXT("#C9CDD6")));
	const FLinearColor ProximityColour = FLinearColor(FColor::FromHex(TEXT("#FF6B6B")));
	const FLinearColor SelectedMarkOutline = FLinearColor::White;

	/** Number of segments used to approximate a mark's ground-disc ring. */
	constexpr int32 DiscSegments = 20;

	void DrawPolylineStyled(FPrimitiveDrawInterface* PDI, const TArray<FVector>& Polyline,
		ETheatreGenAnimPathStyle Style, const FLinearColor& LineColour)
	{
		if (Polyline.Num() < 2)
		{
			return;
		}

		switch (Style)
		{
		case ETheatreGenAnimPathStyle::Solid:
			for (int32 i = 0; i + 1 < Polyline.Num(); ++i)
			{
				PDI->DrawLine(Polyline[i], Polyline[i + 1], LineColour, PathDepthPriority, SolidLineThickness);
			}
			break;

		case ETheatreGenAnimPathStyle::Templated:
		case ETheatreGenAnimPathStyle::Ghost:
			{
				// Manual dash/gap stipple: walk the polyline by arc length and alternate visible/blank
				// runs, since FPrimitiveDrawInterface has no native dashed-line primitive.
				const FLinearColor Colour = (Style == ETheatreGenAnimPathStyle::Templated)
					? TemplatedColour
					: LineColour.CopyWithNewOpacity(LineColour.A * 0.55f);

				bool bDrawing = true;
				float Remaining = DashLengthCm;
				for (int32 i = 0; i + 1 < Polyline.Num(); ++i)
				{
					FVector Segment = Polyline[i + 1] - Polyline[i];
					float SegmentLength = Segment.Size();
					if (SegmentLength <= KINDA_SMALL_NUMBER)
					{
						continue;
					}
					const FVector Direction = Segment / SegmentLength;
					FVector Cursor = Polyline[i];

					while (SegmentLength > KINDA_SMALL_NUMBER)
					{
						const float Step = FMath::Min(Remaining, SegmentLength);
						const FVector Next = Cursor + Direction * Step;
						if (bDrawing)
						{
							PDI->DrawLine(Cursor, Next, Colour, PathDepthPriority, TemplatedLineThickness);
						}
						Cursor = Next;
						SegmentLength -= Step;
						Remaining -= Step;
						if (Remaining <= KINDA_SMALL_NUMBER)
						{
							bDrawing = !bDrawing;
							Remaining = bDrawing ? DashLengthCm : GapLengthCm;
						}
					}
				}
			}
			break;

		case ETheatreGenAnimPathStyle::MarksOnly:
		default:
			// No polyline drawn at all - D15/F-7.
			break;
		}
	}

	void DrawMarkDisc(FPrimitiveDrawInterface* PDI, const FTheatreGenAnimPathMark& Mark, float Radius)
	{
		// A flat ring on the ground plane (Z held constant at the mark's own height), readable from
		// any camera angle without needing a mesh - mirrors the knot-cross approach in
		// TheatreWaypointPathComponent but as a circle, matching the mock's mark discs (F-7).
		FVector Prev = Mark.Location + FVector(Radius, 0.f, 0.f);
		for (int32 i = 1; i <= DiscSegments; ++i)
		{
			const float Angle = (2.f * PI) * (static_cast<float>(i) / DiscSegments);
			const FVector Next = Mark.Location + FVector(Radius * FMath::Cos(Angle), Radius * FMath::Sin(Angle), 0.f);
			PDI->DrawLine(Prev, Next, Mark.Colour, PathDepthPriority, 2.f);
			Prev = Next;
		}

		if (Mark.bSelected)
		{
			const float OutlineRadius = Radius * 1.25f;
			FVector PrevOutline = Mark.Location + FVector(OutlineRadius, 0.f, 0.f);
			for (int32 i = 1; i <= DiscSegments; ++i)
			{
				const float Angle = (2.f * PI) * (static_cast<float>(i) / DiscSegments);
				const FVector NextOutline = Mark.Location + FVector(OutlineRadius * FMath::Cos(Angle), OutlineRadius * FMath::Sin(Angle), 0.f);
				PDI->DrawLine(PrevOutline, NextOutline, SelectedMarkOutline, PathDepthPriority, 1.5f);
				PrevOutline = NextOutline;
			}
		}
	}
}

/**
 * Render-thread copy of every entry. Copied at proxy construction (game-thread arrays can be
 * edited while a frame is in flight, so the proxy must never reference them directly).
 */
class FTheatreGenAnimPathSceneProxy final : public FPrimitiveSceneProxy
{
public:
	SIZE_T GetTypeHash() const override
	{
		static SIZE_T UniquePointer;
		return reinterpret_cast<SIZE_T>(&UniquePointer);
	}

	explicit FTheatreGenAnimPathSceneProxy(const UTheatreGenAnimPathComponent* InComponent)
		: FPrimitiveSceneProxy(InComponent)
		, Entries(InComponent->GetEntries())
		, ProximityLines(InComponent->GetProximityLines())
		, MarkDiscRadius(InComponent->GetMarkDiscRadius())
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

			for (const FTheatreGenAnimPathEntry& Entry : Entries)
			{
				DrawPolylineStyled(PDI, Entry.Polyline, Entry.Style, Entry.LineColour);
				for (const FTheatreGenAnimPathMark& Mark : Entry.Marks)
				{
					DrawMarkDisc(PDI, Mark, MarkDiscRadius);
				}
			}

			for (const FTheatreGenAnimProximityLine& Line : ProximityLines)
			{
				PDI->DrawLine(Line.PointA, Line.PointB, ProximityColour, PathDepthPriority, ProximityLineThickness);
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
		return FPrimitiveSceneProxy::GetAllocatedSize() + Entries.GetAllocatedSize() + ProximityLines.GetAllocatedSize();
	}

private:
	TArray<FTheatreGenAnimPathEntry> Entries;
	TArray<FTheatreGenAnimProximityLine> ProximityLines;
	float MarkDiscRadius;
};

UTheatreGenAnimPathComponent::UTheatreGenAnimPathComponent()
{
	PrimaryComponentTick.bCanEverTick = false;

	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetCastShadow(false);
	bHiddenInGame = true;
	bUseEditorCompositing = true;
	SetGenerateOverlapEvents(false);
	// Never selectable: a selected preview actor could be copied/duplicated (a plain AActor has no ShouldExport
	// override) into a real, saved actor that draws nothing but lives on outside the shot.
	bSelectable = false;
}

void UTheatreGenAnimPathComponent::SetEntries(const TArray<FTheatreGenAnimPathEntry>& InEntries)
{
	Entries = InEntries;
	RebuildAndPush();
}

void UTheatreGenAnimPathComponent::SetProximityLines(const TArray<FTheatreGenAnimProximityLine>& InLines)
{
	ProximityLines = InLines;
	RebuildAndPush();
}

void UTheatreGenAnimPathComponent::ClearAll()
{
	Entries.Reset();
	ProximityLines.Reset();
	RebuildAndPush();
}

void UTheatreGenAnimPathComponent::RebuildAndPush()
{
	PointBounds = FBox(ForceInit);
	for (const FTheatreGenAnimPathEntry& Entry : Entries)
	{
		for (const FVector& P : Entry.Polyline)
		{
			PointBounds += P;
		}
		for (const FTheatreGenAnimPathMark& Mark : Entry.Marks)
		{
			PointBounds += Mark.Location;
		}
	}
	for (const FTheatreGenAnimProximityLine& Line : ProximityLines)
	{
		PointBounds += Line.PointA;
		PointBounds += Line.PointB;
	}

	// Bounds first: a stale bound would let the renderer cull geometry that is now on screen.
	UpdateBounds();
	MarkRenderStateDirty();
}

FBoxSphereBounds UTheatreGenAnimPathComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	if (!PointBounds.IsValid)
	{
		return FBoxSphereBounds(LocalToWorld.GetLocation(), FVector::ZeroVector, 0.f);
	}

	// Points are already world space, so the component transform is deliberately not applied.
	return FBoxSphereBounds(PointBounds.ExpandBy(MarkDiscRadius * 1.5f));
}

FPrimitiveSceneProxy* UTheatreGenAnimPathComponent::CreateSceneProxy()
{
	if (Entries.Num() == 0 && ProximityLines.Num() == 0)
	{
		return nullptr;
	}

	return new FTheatreGenAnimPathSceneProxy(this);
}
