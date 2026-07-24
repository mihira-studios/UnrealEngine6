// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/STheatreHeaderTitle.h"

#include "FTheatreAppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void STheatreHeaderTitle::Construct(const FArguments& InArgs)
{
	SubtitleAttribute = InArgs._Subtitle;

	TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox);

	if (InArgs._Icon)
	{
		Content->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, 6.f, 0.f)
		[
			SNew(SImage)
			.Image(InArgs._Icon)
			.ColorAndOpacity(InArgs._IconColor)
			.DesiredSizeOverride(FVector2D(16.f, 16.f))
		];
	}

	Content->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	[
		SNew(STextBlock)
		.Text(InArgs._Title)
		.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Heading"))
		.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
	];

	Content->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	.Padding(6.f, 0.f, 6.f, 0.f)
	[
		SNew(STextBlock)
		.Text(FText::FromString(TEXT("·")))
		.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
		.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
		.Visibility(this, &STheatreHeaderTitle::GetSubtitleVisibility)
	];

	Content->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	[
		SNew(STextBlock)
		.Text(SubtitleAttribute)
		.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
		.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
		.Visibility(this, &STheatreHeaderTitle::GetSubtitleVisibility)
	];

	ChildSlot
	[
		Content
	];
}

EVisibility STheatreHeaderTitle::GetSubtitleVisibility() const
{
	return SubtitleAttribute.Get().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION