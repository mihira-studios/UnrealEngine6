// Copyright Mihira Visual Labs Pvt Ltd.
// Created by: Srinath Sourirajan
// Created on: 30/10/2025


#include "AssetLibraryDragDropHelpers.h"
#include "TheatreAssetDefinition.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "AssetThumbnail.h"
#include "ITheatreViewportService.h"
#include "Objects/USDSchemaTranslator.h"
#include <USDStageModule.h>
#include <USDClassesModule.h>
#include "UsdConversionBlueprintLibrary.h"
#include "UsdWrappers/SdfPrimSpec.h"
#include "UsdWrappers/UsdPrim.h"
#include "USDAssetCache3.h"
#include "Objects/USDPrimLinkCache.h"

#include "USDIncludesStart.h"
#include "pxr/usd/usd/primRange.h"
#include "USDIncludesEnd.h"

#include "TheatreAssetLibrarySettings.h"
#include "StaticMeshDescription.h"
#include <TheatreAssetLibraryStatics.h>
#include <Editor/ObjectPositioning.h>
#include "Layout/WidgetPath.h"
#include "Framework/Application/SlateApplication.h"
#include "SceneView.h"
#include "Modules/ModuleManager.h"
#include "USDStageModule.h"
#include "Engine/Texture2D.h"
#include "TheatreStatics.h"


TSharedRef<FAssetLibraryDataDragDropOp> FAssetLibraryDataDragDropOp::New(TArrayView<TSharedPtr<FTheatreAsset>> InDraggedItems)
{
	TSharedRef<FAssetLibraryDataDragDropOp> Operation = MakeShared<FAssetLibraryDataDragDropOp>();

	Operation->Init(MoveTemp(InDraggedItems));
	Operation->Construct();

	return Operation;
}

void FAssetLibraryDataDragDropOp::Init(TArrayView<TSharedPtr<FTheatreAsset>> InDraggedItems)
{
	DraggedItems.Append(InDraggedItems.GetData(), InDraggedItems.Num());

	TArray<FAssetData> DraggedAssets;
	TArray<FString> DraggedPackagePaths;

	Stage = UnrealUSDWrapper::OpenStage(*DraggedItems[0]->SourceFile.FilePath, EUsdInitialLoadSet::LoadAll, false, false);

	FAssetDragDropOp::Init(MoveTemp(DraggedAssets), MoveTemp(DraggedPackagePaths), nullptr);
}

void FAssetLibraryDataDragDropOp::InitThumbnail()
{
	if (DraggedItems.Num() > 0 && ThumbnailSize > 0)
	{
		AssetThumbnail = MakeShared<FAssetThumbnail>(DraggedItems[0]->AssetPreview, 64.f, 64.f, UThumbnailManager::Get().GetSharedThumbnailPool());
		if (AssetThumbnail)
		{
			// Request the texture then tick the pool once to render the thumbnail
			AssetThumbnail->GetViewportRenderTargetTexture();
		}
	}
}

void FAssetLibraryDataDragDropOp::OnDrop(bool bDropWasHandled, const FPointerEvent& MouseEvent)
{
	FWidgetPath WidgetPath = FSlateApplication::Get().LocateWindowUnderMouse(
		MouseEvent.GetScreenSpacePosition(), FSlateApplication::Get().GetInteractiveTopLevelWindows());
	if (!WidgetPath.IsValid())
	{
		return;
	}

	// Was the asset dropped on the Theatre viewport? Detect by widget type name so the plugin
	// never links the launcher's STheatreViewport type (repointed from "SLevelViewport" now
	// that the shell hosts its own viewport instead of the Level Editor's).
	TSharedPtr<SWidget> Widget = WidgetPath.Widgets.Last().Widget.ToSharedPtr();
	while (Widget.IsValid() && Widget->GetType() != TEXT("STheatreViewport"))
	{
		Widget = Widget->GetParentWidget();
	}
	if (!Widget.IsValid())
	{
		return;
	}

	// Resolve the drop world-location through the viewport-handle bus (the launcher owns the
	// scene-view + trace; the real placement path - CalcSceneView / FViewportCursorLocation /
	// TraceWorldForPositionWithDefault - is portable and lives on the launcher side now).
	ITheatreViewportService* ViewportService = GetTheatreViewportService();
	if (!ViewportService)
	{
		return;
	}
	FVector DropLocation = FVector::ZeroVector;
	if (!ViewportService->GetDropWorldLocation(MouseEvent.GetScreenSpacePosition(), DropLocation))
	{
		return;
	}

	IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("USDStage"));
	AUsdStageActor& UsdStageActor = UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
	//TODO:: Make transform relative to the Stage Actor
	UTheatreStatics::AddAssetToStage(&UsdStageActor, DraggedItems[0]->Type, DraggedItems[0]->Category, DraggedItems[0]->DisplayName, DropLocation);
}

void FAssetLibraryDataDragDropOp::OnDragged(const FDragDropEvent& DragDropEvent)
{
	// The in-viewport ghost-preview (DropObjectsAtCoordinates / UpdateDropPreviewActors) was a
	// FLevelEditorViewportClient-only feature; with the shell's own FTheatreViewportClient it is
	// dropped cleanly. The drag decorator (the cursor thumbnail) still tracks the cursor via the
	// base op, and the drop itself places the asset at the world position under the cursor.
	FAssetDragDropOp::OnDragged(DragDropEvent);
}

int32 FAssetLibraryDataDragDropOp::GetTotalCount() const
{
	return DraggedItems.Num();
}

FText FAssetLibraryDataDragDropOp::GetFirstItemText() const
{
	if (DraggedItems.Num() > 0)
	{
		return FText::FromString(DraggedItems[0]->DisplayName);
	}

	return FText::GetEmpty();
}


namespace AssetLibraryDragDropHelpers
{
	TSharedPtr<FDragDropOperation> CreateDragOperation(TArrayView<TSharedPtr<FTheatreAsset>> InItems)
	{
		if (InItems.Num() == 0)
		{
			return nullptr;
		}

		TSharedRef<FAssetLibraryDataDragDropOp> DragAndDrop = FAssetLibraryDataDragDropOp::New(InItems);
		return DragAndDrop;
	}

} // namespace AssetLibraryDragDropHelpers
