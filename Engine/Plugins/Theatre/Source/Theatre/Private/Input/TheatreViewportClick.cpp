// Copyright Mihira Visual Labs Pvt Ltd.

#include "Input/TheatreViewportClick.h"

#include "ITheatreViewportService.h"

#include "Editor.h"
#include "Editor/ObjectPositioning.h"
#include "EditorViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "LevelEditor.h"
#include "LevelEditorViewport.h"
#include "Modules/ModuleManager.h"
#include "SLevelViewport.h"
#include "SceneView.h"
#include "Slate/SceneViewport.h"

namespace TheatreViewportClick
{
	bool IsCursorOverViewport(const FVector2D& ScreenPosition)
	{
		FSlateApplication& SlateApp = FSlateApplication::Get();

		const FWidgetPath WidgetPath = SlateApp.LocateWindowUnderMouse(
			ScreenPosition, SlateApp.GetInteractiveTopLevelWindows());
		if (!WidgetPath.IsValid() || WidgetPath.Widgets.Num() == 0)
		{
			return false;
		}

		static const FName ViewportWidgetType(TEXT("SViewport"));
		return WidgetPath.Widgets.Last().Widget->GetType() == ViewportWidgetType;
	}

	bool ResolveWorldLocation(const FVector2D& ScreenPosition, FVector& OutLocation)
	{
		// Standalone shell: the launcher owns the viewport and exposes deprojection over the bus.
		if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
		{
			return ViewportService->GetDropWorldLocation(ScreenPosition, OutLocation);
		}

		// Stock editor: no bus, so go through the level viewport directly.
		FLevelEditorModule* LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor");
		TSharedPtr<SLevelViewport> LevelViewport = LevelEditorModule
			? LevelEditorModule->GetFirstActiveLevelViewport()
			: nullptr;
		if (!LevelViewport.IsValid())
		{
			return false;
		}

		FIntPoint ViewportOrigin, ViewportSize;
		LevelViewport->GetLevelViewportClient().GetViewportDimensions(ViewportOrigin, ViewportSize);

		const FGeometry& Geometry = LevelViewport->GetCachedGeometry();
		FIntPoint LocalMousePos = FVector2f(
			Geometry.AbsoluteToLocal(ScreenPosition) * Geometry.Scale).IntPoint();
		LocalMousePos -= ViewportOrigin;

		FSceneViewFamilyContext ViewFamily(FSceneViewFamily::ConstructionValues(
			LevelViewport->GetActiveViewport(),
			LevelViewport->GetViewportClient()->GetScene(),
			LevelViewport->GetViewportClient()->EngineShowFlags)
			.SetRealtimeUpdate(LevelViewport->GetViewportClient()->IsRealtime()));

		FSceneView* View = LevelViewport->GetViewportClient()->CalcSceneView(&ViewFamily);
		if (!View)
		{
			return false;
		}

		const FViewportCursorLocation Cursor(View, LevelViewport->GetViewportClient().Get(),
			LocalMousePos.X, LocalMousePos.Y);

		const UE::Positioning::FObjectPositioningTraceResult TraceResult =
			UE::Positioning::TraceWorldForPositionWithDefault(Cursor, *View, nullptr);

		OutLocation = TraceResult.Location;
		return true;
	}
}
