// Copyright Mihira Visual Labs Pvt Ltd.
// Created by: Srinath Sourirajan
// Created on: 28/10/2025


#include "Widgets/STheatreAssetItem.h"
#include "TheatreAssetDefinition.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"
#include "Brushes/SlateDynamicImageBrush.h"


void STheatreAssetItem::Construct(const FArguments& Args)
{
	AssetInfo = Args._AssetInfo;

	ChildSlot
		[
			SNew(SVerticalBox)
				+SVerticalBox::Slot()
				[
					SNew(SImage)
						.Image(AssetInfo.IsValid() ? new FSlateDynamicImageBrush(AssetInfo->AssetPreview, FVector2D(64, 64), TEXT("Icon")) : nullptr)
				]
				+SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(STextBlock)
						.Text(AssetInfo.IsValid() ? FText::FromString(AssetInfo->DisplayName) : NSLOCTEXT("TheatreAssetItem", "TheatreAssetNameInvalid", "Invalid"))
				]
		];
}

FReply STheatreAssetItem::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	return FReply::Unhandled();
}
