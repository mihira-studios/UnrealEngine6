// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/STheatreBreadcrumb.h"

#include "FTheatreAppStyle.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void STheatreBreadcrumb::Construct(const FArguments& InArgs)
{
	ChildSlot
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STheatreIconButton)
			.Width(20.f)
			.Height(20.f)
			.bFlat(true)
			.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Back"))
			.OnClicked(InArgs._OnBackClicked)
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(6.f, 0.f, 6.f, 0.f)
		[
			SNew(STextBlock)
			.Text(FText::FromString(TEXT("/")))
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(InArgs._CurrentLabel)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
		]
	];
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION
