// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreGenAnimPathComponent.h"

#include "Blocking/TheatreMarkStyle.h"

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

	// Every number and colour of the look lives in TheatreMarkStyle.h, shared with choreoGRAPH's route / proposal drawing.
	// This file only supplies the PDI "emit one line" callable.
	void DrawPolylineStyled(FPrimitiveDrawInterface* PDI, const TArray<FVector>& Polyline,
		ETheatreGenAnimPathStyle Style, const FLinearColor& LineColour)
	{
		if (Polyline.Num() < 2)
		{
			return;
		}

		auto Emit = [PDI](const FVector& A, const FVector& B, const FLinearColor& Colour, float Thickness)
		{
			PDI->DrawLine(A, B, Colour, PathDepthPriority, Thickness);
		};

		switch (Style)
		{
		case ETheatreGenAnimPathStyle::Solid:
			TheatreMarkStyle::EmitSolidPolyline(Polyline, LineColour, Emit);
			break;

		case ETheatreGenAnimPathStyle::Templated:
			TheatreMarkStyle::EmitDashedPolyline(Polyline, TheatreMarkStyle::TemplatedColour, Emit);
			break;

		case ETheatreGenAnimPathStyle::Ghost:
			TheatreMarkStyle::EmitDashedPolyline(Polyline, TheatreMarkStyle::GhostDashColour(LineColour), Emit);
			break;

		case ETheatreGenAnimPathStyle::MarksOnly:
		default:
			// No polyline drawn at all - D15/F-7.
			break;
		}
	}

	void DrawMarkDisc(FPrimitiveDrawInterface* PDI, const FTheatreGenAnimPathMark& Mark, float Radius)
	{
		TheatreMarkStyle::EmitMarkDisc(Mark.Location, Mark.Colour, Mark.bSelected, Radius,
			[PDI](const FVector& A, const FVector& B, const FLinearColor& Colour, float Thickness)
			{
				PDI->DrawLine(A, B, Colour, PathDepthPriority, Thickness);
			});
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
				PDI->DrawLine(Line.PointA, Line.PointB, TheatreMarkStyle::ProximityColour, PathDepthPriority, TheatreMarkStyle::ProximityLineThickness);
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
