// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreViewportService.h"

#include "STheatreChipDock.h"
#include "STheatreViewport.h"
#include "TheatreViewportClient.h"

#include "CollisionQueryParams.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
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

void FTheatreViewportService::SetDockPanelSize(FName Id, float PanelSize)
{
	if (TSharedPtr<STheatreChipDock> Pinned = ChipDock.Pin())
	{
		Pinned->SetPanelSize(Id, PanelSize);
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

TSharedPtr<SWidget> FTheatreViewportService::GetDockBlockingOverlay() const
{
	if (TSharedPtr<STheatreChipDock> Pinned = ChipDock.Pin())
	{
		return Pinned->GetBlockingOverlay();
	}
	return nullptr;
}

void FTheatreViewportService::AddTopmostOverlay(const TSharedRef<SWidget>& InWidget)
{
	if (TSharedPtr<STheatreChipDock> Pinned = ChipDock.Pin())
	{
		Pinned->AddTopmostOverlay(InWidget);
	}
}

void FTheatreViewportService::RemoveTopmostOverlay(const TSharedRef<SWidget>& InWidget)
{
	if (TSharedPtr<STheatreChipDock> Pinned = ChipDock.Pin())
	{
		Pinned->RemoveTopmostOverlay(InWidget);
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

// Compile-time proof that ETheatreGizmoMode (declared in the pxr-free, editor-module-free bus header)
// still matches UE::Widget::EWidgetMode. If Epic reorders that enum this fails to build, instead of
// silently mapping the toolbar's Rotate button onto the wrong gizmo.
static_assert((int32)ETheatreGizmoMode::None == (int32)UE::Widget::WM_None, "ETheatreGizmoMode::None drifted from UE::Widget::WM_None");
static_assert((int32)ETheatreGizmoMode::Translate == (int32)UE::Widget::WM_Translate, "ETheatreGizmoMode::Translate drifted");
static_assert((int32)ETheatreGizmoMode::TranslateRotateZ == (int32)UE::Widget::WM_TranslateRotateZ, "ETheatreGizmoMode::TranslateRotateZ drifted");
static_assert((int32)ETheatreGizmoMode::Mode2D == (int32)UE::Widget::WM_2D, "ETheatreGizmoMode::Mode2D drifted");
static_assert((int32)ETheatreGizmoMode::Rotate == (int32)UE::Widget::WM_Rotate, "ETheatreGizmoMode::Rotate drifted");
static_assert((int32)ETheatreGizmoMode::Scale == (int32)UE::Widget::WM_Scale, "ETheatreGizmoMode::Scale drifted");

int32 FTheatreViewportService::GetGizmoMode() const
{
	if (TSharedPtr<STheatreViewport> Pinned = Viewport.Pin())
	{
		if (TSharedPtr<FTheatreViewportClient> Client = Pinned->GetTheatreViewportClient())
		{
			return (int32)Client->GetWidgetMode();
		}
	}
	return (int32)ETheatreGizmoMode::Translate;
}

void FTheatreViewportService::SetGizmoMode(int32 InMode)
{
	if (TSharedPtr<STheatreViewport> Pinned = Viewport.Pin())
	{
		if (TSharedPtr<FTheatreViewportClient> Client = Pinned->GetTheatreViewportClient())
		{
			Client->SetWidgetMode((UE::Widget::EWidgetMode)InMode);
		}
	}
}

// Same compile-time proof for the gizmo space (ECoordSystem, UnrealWidgetFwd.h).
static_assert((int32)ETheatreGizmoCoordSpace::World == (int32)COORD_World, "ETheatreGizmoCoordSpace::World drifted from COORD_World");
static_assert((int32)ETheatreGizmoCoordSpace::Local == (int32)COORD_Local, "ETheatreGizmoCoordSpace::Local drifted from COORD_Local");

int32 FTheatreViewportService::GetGizmoCoordSpace() const
{
	if (TSharedPtr<STheatreViewport> Pinned = Viewport.Pin())
	{
		if (TSharedPtr<FTheatreViewportClient> Client = Pinned->GetTheatreViewportClient())
		{
			return (int32)Client->GetChosenCoordSpace();
		}
	}
	return (int32)ETheatreGizmoCoordSpace::World;
}

void FTheatreViewportService::SetGizmoCoordSpace(int32 InSpace)
{
	if (TSharedPtr<STheatreViewport> Pinned = Viewport.Pin())
	{
		if (TSharedPtr<FTheatreViewportClient> Client = Pinned->GetTheatreViewportClient())
		{
			Client->SetWidgetCoordSystemSpace(InSpace == (int32)ETheatreGizmoCoordSpace::Local ? COORD_Local : COORD_World);
		}
	}
}

bool FTheatreViewportService::GetViewTransform(FVector& OutLocation, FRotator& OutRotation) const
{
	if (TSharedPtr<STheatreViewport> Pinned = Viewport.Pin())
	{
		if (TSharedPtr<FTheatreViewportClient> Client = Pinned->GetTheatreViewportClient())
		{
			OutLocation = Client->GetViewLocation();
			OutRotation = Client->GetViewRotation();
			return true;
		}
	}
	return false;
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

void FTheatreViewportService::SetGameView(bool bEnable)
{
	// FEditorViewportClient::SetGameView is the same call the stock editor's "G" key drives -- no
	// FTheatreViewportClient override needed, it inherits this directly.
	if (TSharedPtr<STheatreViewport> Pinned = Viewport.Pin())
	{
		if (TSharedPtr<FTheatreViewportClient> Client = Pinned->GetTheatreViewportClient())
		{
			Client->SetGameView(bEnable);
		}
	}
}

void FTheatreViewportService::SetCameraBodiesVisible(bool bVisible)
{
	FTheatreViewportClient::SetCameraBodiesVisible(bVisible);
}

void FTheatreViewportService::SetHelpersVisible(bool bVisible)
{
	FTheatreViewportClient::SetHelpersVisible(bVisible);
}

bool FTheatreViewportService::AreHelpersVisible() const
{
	return FTheatreViewportClient::AreHelpersVisible();
}

bool FTheatreViewportService::IsInGameView() const
{
	if (TSharedPtr<STheatreViewport> Pinned = Viewport.Pin())
	{
		if (TSharedPtr<FTheatreViewportClient> Client = Pinned->GetTheatreViewportClient())
		{
			return Client->IsInGameView();
		}
	}
	return false;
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

void FTheatreViewportService::FocusViewportOnSelection()
{
	if (TSharedPtr<STheatreViewport> Pinned = Viewport.Pin())
	{
		Pinned->FocusOnCurrentSelection();
	}
}

void FTheatreViewportService::RegisterGlobalShortcut(FName Id, FName KeyName, bool bCtrl, bool bShift, bool bAlt,
	FSimpleDelegate OnPressed)
{
	if (TSharedPtr<STheatreChipDock> Pinned = ChipDock.Pin())
	{
		Pinned->RegisterGlobalShortcut(Id, FKey(KeyName), bCtrl, bShift, bAlt, MoveTemp(OnPressed));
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

bool FTheatreViewportService::PickSurface(const FVector2D& ScreenSpacePosition, FHitResult& OutHit) const
{
	// Deliberately a sibling of GetDropWorldLocation, not a change to it (doc 75 §7a OQ5, option A): its three
	// callers keep the forgiving default-plane behaviour, while this one refuses to invent a surface. The
	// deprojection below mirrors GetDropWorldLocation exactly; keep the two in step.
	OutHit = FHitResult();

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
	UWorld* World = Client->GetWorld();
	if (!World)
	{
		return false;
	}

	const FGeometry& Geometry = Pinned->GetCachedGeometry();
	FIntPoint ViewportOrigin, ViewportSize;
	Client->GetViewportDimensions(ViewportOrigin, ViewportSize);

	const FVector2D LocalF = FVector2D(Geometry.AbsoluteToLocal(ScreenSpacePosition)) * Geometry.Scale;
	const int32 LocalX = FMath::FloorToInt(LocalF.X) - ViewportOrigin.X;
	const int32 LocalY = FMath::FloorToInt(LocalF.Y) - ViewportOrigin.Y;

	if (LocalX < 0 || LocalY < 0 || LocalX > ViewportSize.X || LocalY > ViewportSize.Y)
	{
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

	const FViewportCursorLocation Cursor(View, Client.Get(), LocalX, LocalY);
	const FVector RayStart = Cursor.GetOrigin();
	const FVector RayEnd = RayStart + Cursor.GetDirection() * HALF_WORLD_MAX;

	// Visibility CHANNEL trace (not an object-type trace), so components that opt out via channel responses (e.g.
	// GenAnim mark handles, which are ECR_Ignore on all channels) are never picked as a surface; see the S0-D finding
	// on object-type traces. Complex collision, matching GetDropWorldLocation and the USD-imported meshes.
	FCollisionQueryParams Params(SCENE_QUERY_STAT(TheatrePickSurface), /*bTraceComplex*/ true);
	if (!World->LineTraceSingleByChannel(OutHit, RayStart, RayEnd, ECC_Visibility, Params))
	{
		OutHit = FHitResult();
		return false;
	}
	return OutHit.bBlockingHit;
}
