// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/STheatreBreadcrumb.h"

#include "FTheatreAppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"

#include "SlateOptMacros.h"

namespace
{
	// Themed flat style for the auto-width back button (chevron + parent label), so the
	// hover fill hugs the content instead of a fixed-width box. Sourced from FTheatreAppStyle.
	const FButtonStyle& BackButtonStyle()
	{
		static const FButtonStyle Style = FTheatreAppStyle::MakeFlatButtonStyle(
			FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"), 6.f);
		return Style;
	}
}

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
			SNew(SButton)
			.ButtonStyle(&BackButtonStyle())
			.ContentPadding(FMargin(6.f, 3.f))
			.OnClicked(InArgs._OnBackClicked)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.f, 0.f, InArgs._BackLabel.IsEmpty() ? 0.f : 4.f, 0.f)
				[
					SNew(SImage)
					.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.ChevronLeft"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
					.DesiredSizeOverride(FVector2D(14.f, 14.f))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Visibility(InArgs._BackLabel.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
					.Text(InArgs._BackLabel)
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
				]
			]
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
			SNew(SBorder)
			.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Breadcrumb.CurrentPill"))
			.Padding(FMargin(10.f, 4.f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.f, 0.f, 6.f, 0.f)
				[
					SNew(SImage)
					.Image(InArgs._CurrentIcon)
					.Visibility(InArgs._CurrentIcon ? EVisibility::Visible : EVisibility::Collapsed)
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
					.DesiredSizeOverride(FVector2D(14.f, 14.f))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(InArgs._CurrentLabel)
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
				]
			]
		]
	];
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION
