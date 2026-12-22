// Copyright Mihira Visual Labs Pvt Ltd.
// Created by: Srinath Sourirajan
// Created on: 30/10/2025

#pragma once

#include "Containers/ArrayView.h"
#include "TheatreAssetDefinition.h"
#include "TheatreStatics.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include <USDStageActor.h>


/*
 *This class handles drag and drop operations for the asset library.
 */
class FAssetLibraryDataDragDropOp : public FAssetDragDropOp
{
public:
	DRAG_DROP_OPERATOR_TYPE(FAssetLibraryDataDragDropOp, FAssetDragDropOp)

	static TSharedRef<FAssetLibraryDataDragDropOp> New(TArrayView<TSharedPtr<FTheatreAsset>> InDraggedItems,
		const FTheatreBlockoutPlacement& InBlockout);

	const TArray<TSharedPtr<FTheatreAsset>>& GetDraggedItems() const
	{
		return DraggedItems;
	}

	/**
	 * Blockout placement for DraggedItems[0], resolved at DRAG START and carried unchanged to the
	 * drop. Captured up front on purpose: the alternative - asking for the tag when the asset lands
	 * - means raising a dialog while the drag still owns mouse capture, which is the exact shape of
	 * the Win32/Slate stuck-mouse-capture bug this plugin has already paid for once. A panel-side
	 * text field raises nothing during the drag at all.
	 */
	FTheatreBlockoutPlacement BlockoutForDrop;

private:
	void Init(TArrayView<TSharedPtr<FTheatreAsset>> InDraggedItems);
	virtual void InitThumbnail() override;
	virtual void OnDrop(bool bDropWasHandled, const FPointerEvent& MouseEvent) override;
	virtual void OnDragged(const class FDragDropEvent& DragDropEvent) override;
	virtual int32 GetTotalCount() const override;
	virtual FText GetFirstItemText() const override;

private:
	FName FolderBrushName;
	FName FolderShadowBrushName;
	FLinearColor FolderColorOverride = FLinearColor::Gray;
	TArray<TSharedPtr<FTheatreAsset>> DraggedItems;
};

namespace AssetLibraryDragDropHelpers
{
	/**
	 * Called to provide drag and drop handling when starting a drag event.
	 * @param InItems   The dragged rows. Only InItems[0] is placed on drop (pre-existing).
	 * @param InBlockout Placement info for InItems[0], captured now because the drop must not raise
	 *                   any UI of its own. Default-construct it for an ordinary catalog drag.
	 * @return A drag operation, or null if no drag can be performed.
	 */
	TSharedPtr<FDragDropOperation> CreateDragOperation(TArrayView< TSharedPtr<FTheatreAsset>> InItems,
		const FTheatreBlockoutPlacement& InBlockout = FTheatreBlockoutPlacement());
}
