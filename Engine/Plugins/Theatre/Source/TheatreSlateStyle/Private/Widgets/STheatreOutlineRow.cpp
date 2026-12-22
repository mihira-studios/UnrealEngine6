// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/STheatreOutlineRow.h"

#include "FTheatreAppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void STheatreOutlineRow::Construct(const FArguments& InArgs)
{
	TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox);

	if (InArgs._Icon)
	{
		const FSlateColor IconColor = InArgs._IconColor.IsSet()
			? InArgs._IconColor.Get()
			: FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"));

		Content->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, 6.f, 0.f)
		[
			SNew(SImage)
			.Image(InArgs._Icon)
			.ColorAndOpacity(IconColor)
			.DesiredSizeOverride(FVector2D(16.f, 16.f))
		];
	}

	TSharedRef<SVerticalBox> LabelBlock = SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STextBlock)
			.Text(InArgs._Label)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
		];
	if (InArgs._Subline.IsSet())
	{
		LabelBlock->AddSlot()
		.AutoHeight()
		.Padding(0.f, 1.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Text(InArgs._Subline)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
		];
	}

	Content->AddSlot()
	.FillWidth(1.f)
	.VAlign(VAlign_Center)
	[
		LabelBlock
	];

	Content->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	[
		InArgs._Trailing.Widget
	];

	ChildSlot
	[
		SNew(SBox)
		.MinDesiredHeight(InArgs._MinHeight.Get(FTheatreAppStyle::Get().GetFloat("Theatre.Outliner.ListItemHeight")))
		[
			Content
		]
	];
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION
