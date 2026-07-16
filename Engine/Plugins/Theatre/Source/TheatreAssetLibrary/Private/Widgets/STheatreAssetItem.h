// Copyright Mihira Visual Labs Pvt Ltd.
// Created by: Srinath Sourirajan
// Created on: 28/10/2025

#pragma once

#include "Widgets/SCompoundWidget.h"

struct FTheatreAssetDefinition;
struct FTheatreAsset;

class STheatreAssetItem : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreAssetItem)
		{
		}
		SLATE_ARGUMENT(TSharedPtr<FTheatreAsset>, AssetInfo)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);

	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

protected:
	
	TSharedPtr<FTheatreAsset> AssetInfo = nullptr;
};
