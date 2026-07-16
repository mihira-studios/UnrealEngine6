// Copyright Mihira Visual Labs Pvt Ltd.
// Created by: Srinath Sourirajan
// Created on: 30/10/2025

#pragma once

#include "Containers/ArrayView.h"
#include "TheatreAssetDefinition.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include <USDStageActor.h>


/*
 *This class handles drag and drop operations for the asset library.
 */
class FAssetLibraryDataDragDropOp : public FAssetDragDropOp
{
public:
	DRAG_DROP_OPERATOR_TYPE(FAssetLibraryDataDragDropOp, FAssetDragDropOp)

	static TSharedRef<FAssetLibraryDataDragDropOp> New(TArrayView<TSharedPtr<FTheatreAsset>> InDraggedItems);

	const TArray<TSharedPtr<FTheatreAsset>>& GetDraggedItems() const
	{
		return DraggedItems;
	}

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
	UE::FUsdStage Stage;
};

namespace AssetLibraryDragDropHelpers
{
	/**
	 * Called to provide drag and drop handling when starting a drag event.
	 * @return A drag operation, or null if no drag can be performed.
	 */
	TSharedPtr<FDragDropOperation> CreateDragOperation(TArrayView< TSharedPtr<FTheatreAsset>> InItems);
}
