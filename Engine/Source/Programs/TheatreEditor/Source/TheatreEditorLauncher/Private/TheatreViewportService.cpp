// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreViewportService.h"

#include "STheatreChipDock.h"
#include "STheatreViewport.h"
#include "TheatreViewportClient.h"

#include "CollisionQueryParams.h"
#include "Editor/ObjectPositioning.h"
#include "EditorViewportClient.h"
#include "SceneView.h"
#include "UnrealClient.h"

FTheatreViewportService::FTheatreViewportService(const TSharedRef<STheatreViewport>& InViewport, const TSharedRef<STheatreChipDock>& InChipDock)
	: Viewport(InViewport)
	, ChipDock(InChipDock)
{
}

void FTheatreViewportService::Register()
{
	if (!bRegistered)
	{
		IModularFeatures::Get().RegisterModularFeature(ITheatreViewportService::GetFeatureName(), this);
		bRegistered = true;
	}
}

void FTheatreViewportService::Unregister()
{
	if (bRegistered)
	{
		IModularFeatures::Get().UnregisterModularFeature(ITheatreViewportService::GetFeatureName(), this);
		bRegistered = false;
	}
}

void FTheatreViewportService::AddViewportOverlay(const TSharedRef<SWidget>& InWidget, int32 ZOrder)
{
	if (TSharedPtr<STheatreViewport> Pinned = Viewport.Pin())
	{
		Pinned->AddOverlayWidget(InWidget, ZOrder);
	}
}

void FTheatreViewportService::RemoveViewportOverlay(const TSharedRef<SWidget>& InWidget)
{
	if (TSharedPtr<STheatreViewport> Pinned = Viewport.Pin())
	{
		Pinned->RemoveOverlayWidget(InWidget);
	}
}

void FTheatreViewportService::RegisterDockPanel(const FTheatreDockPanelDesc& Desc, const TSharedRef<SWidget>& PanelContent)
{
	if (TSharedPtr<STheatreChipDock> Pinned = ChipDock.Pin())
	{
		Pinned->AddPanel(Desc, PanelContent);
	}
}

void FTheatreViewportService::UnregisterDockPanel(FName Id)
{
	if (TSharedPtr<STheatreChipDock> Pinned = ChipDock.Pin())
	{
		Pinned->RemovePanel(Id);
	}
}

void FTheatreViewportService::SetDockPanelOpen(FName Id, bool bOpen)
{
	if (TSharedPtr<STheatreChipDock> Pinned = ChipDock.Pin())
	{
		Pinned->SetPanelOpen(Id, bOpen);
	}
}

bool FTheatreViewportService::IsDockPanelOpen(FName Id) const
{
	if (TSharedPtr<STheatreChipDock> Pinned = ChipDock.Pin())
	{
		return Pinned->IsPanelOpen(Id);
	}
	return false;
}

float FTheatreViewportService::GetDockPanelEdgeExtent(FName Id) const
{
	if (TSharedPtr<STheatreChipDock> Pinned = ChipDock.Pin())
	{
		return Pinned->GetPanelEdgeExtent(Id);
	}
	return 0.f;
}

float FTheatreViewportService::GetDockChromeGap() const
{
	if (TSharedPtr<STheatreChipDock> Pinned = ChipDock.Pin())
	{
		return Pinned->GetChromeGap();
	}
	return 0.f;
}

float FTheatreViewportService::GetDockEdgeChromeExtent(ETheatreDockEdge Edge) const
{
	if (TSharedPtr<STheatreChipDock> Pinned = ChipDock.Pin())
	{
		return Pinned->GetEdgeChromeExtent(Edge);
	}
	return 0.f;
}

void FTheatreViewportService::SetDockBlockingOverlay(const TSharedPtr<SWidget>& InWidget)
{
	if (TSharedPtr<STheatreChipDock> Pinned = ChipDock.Pin())
	{
		Pinned->SetBlockingOverlay(InWidget);
	}
}

void FTheatreViewportService::RegisterActionChip(FName Id, const FText& Label, const FSlateBrush* Icon, ETheatreDockEdge ChipEdge,
	int32 ChipOrder, float ChipWidth, float ChipHeight, FSimpleDelegate OnClicked)
{
	if (TSharedPtr<STheatreChipDock> Pinned = ChipDock.Pin())
	{
		Pinned->AddActionChip(Id, ChipEdge, ChipOrder, Label, Icon, MoveTemp(OnClicked), ChipWidth, ChipHeight);
	}
}

void FTheatreViewportService::SetPilotActor(AActor* InActor)
{
	if (TSharedPtr<STheatreViewport> Pinned = Viewport.Pin())
	{
		if (TSharedPtr<FTheatreViewportClient> Client = Pinned->GetTheatreViewportClient())
		{
			Client->SetPilotActor(InActor);
		}
	}
}

void FTheatreViewportService::ClearPilotActor()
{
	if (TSharedPtr<STheatreViewport> Pinned = Viewport.Pin())
	{
		if (TSharedPtr<FTheatreViewportClient> Client = Pinned->GetTheatreViewportClient())
		{
			Client->ClearPilotActor();
		}
	}
}

AActor* FTheatreViewportService::GetPilotActor() const
{
	if (TSharedPtr<STheatreViewport> Pinned = Viewport.Pin())
	{
		if (TSharedPtr<FTheatreViewportClient> Client = Pinned->GetTheatreViewportClient())
		{
			return Client->GetPilotActor();
		}
	}
	return nullptr;
}

void FTheatreViewportService::FrameActor(AActor* InActor)
{
	if (TSharedPtr<STheatreViewport> Pinned = Viewport.Pin())
	{
		if (TSharedPtr<FTheatreViewportClient> Client = Pinned->GetTheatreViewportClient())
		{
			Client->FrameActor(InActor);
		}
	}
}

bool FTheatreViewportService::GetDropWorldLocation(const FVector2D& ScreenSpacePosition, FVector& OutWorldLocation) const
{
	TSharedPtr<STheatreViewport> Pinned = Viewport.Pin();
	if (!Pinned.IsValid())
	{
		return false;
	}
	TSharedPtr<FTheatreViewportClient> Client = Pinned->GetTheatreViewportClient();
	if (!Client.IsValid() || Client->Viewport == nullptr)
	{
		return false;
	}

	// Absolute screen position -> viewport-local pixel (mirrors the level-editor drop path:
	// AbsoluteToLocal * DPIScale, then offset by the viewport origin within the widget).
	const FGeometry& Geometry = Pinned->GetCachedGeometry();
	FIntPoint ViewportOrigin, ViewportSize;
	Client->GetViewportDimensions(ViewportOrigin, ViewportSize);

	const FVector2D LocalF = FVector2D(Geometry.AbsoluteToLocal(ScreenSpacePosition)) * Geometry.Scale;
	const int32 LocalX = FMath::FloorToInt(LocalF.X) - ViewportOrigin.X;
	const int32 LocalY = FMath::FloorToInt(LocalF.Y) - ViewportOrigin.Y;

	if (LocalX < 0 || LocalY < 0 || LocalX > ViewportSize.X || LocalY > ViewportSize.Y)
	{
		// Cursor is outside the render surface.
		return false;
	}

	FSceneViewFamilyContext ViewFamily(FSceneViewFamily::ConstructionValues(
		Client->Viewport,
		Client->GetScene(),
		Client->EngineShowFlags)
		.SetRealtimeUpdate(Client->IsRealtime()));

	FSceneView* View = Client->CalcSceneView(&ViewFamily);
	if (!View)
	{
		return false;
	}

	FViewportCursorLocation Cursor(View, Client.Get(), LocalX, LocalY);

	FCollisionQueryParams CollisionQueryParams(SCENE_QUERY_STAT(TheatreDropTrace), /*bTraceComplex*/ true);
	const UE::Positioning::FObjectPositioningTraceResult TraceResult =
		UE::Positioning::TraceWorldForPositionWithDefault(Cursor, *View, &CollisionQueryParams);

	OutWorldLocation = TraceResult.Location;
	return true;
}
