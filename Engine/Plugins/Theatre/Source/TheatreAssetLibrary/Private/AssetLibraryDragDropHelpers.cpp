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
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

namespace TheatreBlockoutDropRefusal
{
	/**
	 * The one terminal-refusal toast every blockout drop rejection uses.
	 *
	 * A TRANSIENT NOTIFICATION, NOT A DIALOG, AND THAT IS LOAD-BEARING. FMessageDialog pumps a
	 * modal nested message loop from inside the drop, while the drag still owns mouse capture -
	 * the exact shape of the Win32/Slate stuck-mouse-capture bug this plugin has already been
	 * bitten by. FSlateNotificationManager::AddNotification only enqueues a widget into the
	 * notification list and returns immediately, so it takes no capture and pumps nothing.
	 *
	 * If a dialog is ever genuinely wanted here instead, it MUST be deferred to the next tick,
	 * after capture has been released - e.g. GEditor->GetTimerManager()->SetTimerForNextTick(...)
	 * - never raised inline from OnDrop.
	 */
	void Show(const FText& Message, const FText& SubText)
	{
		FNotificationInfo Info(Message);
		Info.SubText = SubText;
		Info.ExpireDuration = 6.0f;
		Info.bFireAndForget = true;
		Info.bUseSuccessFailIcons = true;
		Info.bUseThrobber = false;	// nothing is in progress - this is a terminal refusal

		if (TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Notification->SetCompletionState(SNotificationItem::CS_Fail);
		}
	}
}


TSharedRef<FAssetLibraryDataDragDropOp> FAssetLibraryDataDragDropOp::New(TArrayView<TSharedPtr<FTheatreAsset>> InDraggedItems,
	const FTheatreBlockoutPlacement& InBlockout)
{
	TSharedRef<FAssetLibraryDataDragDropOp> Operation = MakeShared<FAssetLibraryDataDragDropOp>();

	Operation->BlockoutForDrop = InBlockout;
	Operation->Init(MoveTemp(InDraggedItems));
	Operation->Construct();

	return Operation;
}

void FAssetLibraryDataDragDropOp::Init(TArrayView<TSharedPtr<FTheatreAsset>> InDraggedItems)
{
	DraggedItems.Append(InDraggedItems.GetData(), InDraggedItems.Num());

	TArray<FAssetData> DraggedAssets;
	TArray<FString> DraggedPackagePaths;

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

	// W15 - BLOCKOUT DROP REFUSALS. Everything a blockout prim is born with is PERMANENT: the tag
	// becomes <tag>_N and is never renamed, and the kit copy lands under the project root. So each
	// of the three preconditions below is a one-way door, and all three refuse rather than author
	// something wrong. None of them is a silent return - the user just dragged something into the
	// viewport and is owed a reason it did not appear (see TheatreBlockoutDropRefusal::Show above
	// for why that reason is a toast and never a modal dialog).
	if (BlockoutForDrop.bIsBlockout)
	{
		if (BlockoutForDrop.Tag.IsEmpty())
		{
			TheatreBlockoutDropRefusal::Show(
				NSLOCTEXT("TheatreAssetLibrary", "BlockoutTagRequired",
					"Enter a blockout tag before placing a blockout primitive."),
				NSLOCTEXT("TheatreAssetLibrary", "BlockoutTagRequiredSub",
					"Blockout prims are named <tag>_1, <tag>_2, ... at placement and are never renamed, so the tag cannot be empty. Nothing was added to the stage."));

			UE_LOG(LogTemp, Warning, TEXT("AssetLibrary: refused blockout drop of '%s' - no blockout tag set."),
				*DraggedItems[0]->DisplayName);
			return;
		}

		// INVALID-TAG REFUSAL. Same one-way door as the empty tag: the tag IS the prim name, and USD
		// prim names must be [A-Za-z_][A-Za-z0-9_]*. Refused, never sanitised - a silently rewritten
		// tag would be baked permanently into a name the user never chose and cannot rename away.
		// UTheatreStatics::IsValidBlockoutTag is the single shared predicate; AddAssetToStage applies
		// the same one as a backstop for callers that never reach this drop path.
		if (!UTheatreStatics::IsValidBlockoutTag(BlockoutForDrop.Tag))
		{
			TheatreBlockoutDropRefusal::Show(
				FText::Format(NSLOCTEXT("TheatreAssetLibrary", "BlockoutTagInvalid",
					"'{0}' is not a valid blockout tag."), FText::FromString(BlockoutForDrop.Tag)),
				NSLOCTEXT("TheatreAssetLibrary", "BlockoutTagInvalidSub",
					"The tag becomes the prim's permanent name, so it may contain only letters, digits and underscores, and cannot start with a digit. Nothing was added to the stage."));

			UE_LOG(LogTemp, Warning, TEXT("AssetLibrary: refused blockout drop of '%s' - tag '%s' is not a valid USD prim name."),
				*DraggedItems[0]->DisplayName, *BlockoutForDrop.Tag);
			return;
		}

		// MISSING-ROOT REFUSAL. The Python side raises on an empty project root, so dispatching
		// anyway only bought the user a traceback in the Output Log. Resolved through the same
		// UTheatreStatics::ResolveBlockoutRootPath that AddAssetToStage uses, so the two can never
		// disagree about whether a root is configured.
		if (UTheatreStatics::ResolveBlockoutRootPath(BlockoutForDrop).IsEmpty())
		{
			TheatreBlockoutDropRefusal::Show(
				NSLOCTEXT("TheatreAssetLibrary", "BlockoutRootRequired",
					"Set a project root before placing a blockout primitive."),
				NSLOCTEXT("TheatreAssetLibrary", "BlockoutRootRequiredSub",
					"Blockout primitives are copied into the project before they are placed, and there is nowhere to copy them to. Set it in Project Settings -> Theatre Stage Settings -> RootPath. Nothing was added to the stage."));

			UE_LOG(LogTemp, Warning, TEXT("AssetLibrary: refused blockout drop of '%s' - Theatre Stage Settings -> RootPath is unset."),
				*DraggedItems[0]->DisplayName);
			return;
		}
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
	// BlockoutForDrop describes DraggedItems[0] and nothing else, matching this call's long-standing
	// [0]-only behaviour (a multi-select drag still silently places only the first item - pre-existing
	// and out of scope here).
	UTheatreStatics::AddAssetToStage(&UsdStageActor, DraggedItems[0]->Type, DraggedItems[0]->Category, DraggedItems[0]->DisplayName, DropLocation,
		BlockoutForDrop);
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
	TSharedPtr<FDragDropOperation> CreateDragOperation(TArrayView<TSharedPtr<FTheatreAsset>> InItems,
		const FTheatreBlockoutPlacement& InBlockout)
	{
		if (InItems.Num() == 0)
		{
			return nullptr;
		}

		TSharedRef<FAssetLibraryDataDragDropOp> DragAndDrop = FAssetLibraryDataDragDropOp::New(InItems, InBlockout);
		return DragAndDrop;
	}

} // namespace AssetLibraryDragDropHelpers
