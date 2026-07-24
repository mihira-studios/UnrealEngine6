// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/STheatreSubHeaderStrip.h"

#include "FTheatreAppStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void STheatreSubHeaderStrip::Construct(const FArguments& InArgs)
{
	ChildSlot
	[
		SNew(SBox)
		.Padding(FMargin(0.f, InArgs._VerticalPadding))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(InArgs._Title)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				InArgs._Trailing.Widget
			]
		]
	];
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION
