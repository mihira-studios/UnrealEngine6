// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/STheatreMenuCard.h"
#include "Widgets/STheatreDetailTooltip.h"

#include "FTheatreAppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

namespace TheatreMenuCardStyles
{
	constexpr float IconSize = 17.f;

	/** Gutter between a row's icon and its label. */
	constexpr float IconGap = 10.f;

	constexpr float RowPaddingX = 10.f;
	constexpr float RowPaddingY = 6.f;

	/** Corner radius of a row's hover pill. */
	constexpr float RowRadius = 8.f;

	/** Inset around the rows, so a hovered row's highlight floats clear of the card edge. */
	constexpr float CardPadding = 8.f;

	/** Breathing room between rows, so each hover highlight reads as its own pill. */
	constexpr float RowGap = 1.5f;
}

void STheatreMenuCard::Construct(const FArguments& InArgs)
{
	OnEntryClicked = InArgs._OnEntryClicked;
	RowStyle = FTheatreAppStyle::MakeFlatButtonStyle(
		FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"), TheatreMenuCardStyles::RowRadius);

	TSharedRef<SVerticalBox> List = SNew(SVerticalBox);
	for (const FTheatreMenuEntry& Entry : InArgs._Entries)
	{
		List->AddSlot()
			.AutoHeight()
			.Padding(FMargin(0.f, TheatreMenuCardStyles::RowGap))
			[
				MakeRow(Entry)
			];
	}

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Toast.Background"))
		.Padding(FMargin(TheatreMenuCardStyles::CardPadding))
		[
			SNew(SBox)
			.WidthOverride(InArgs._Width)
			[
				List
			]
		]
	];
}

TSharedRef<SWidget> STheatreMenuCard::MakeRow(const FTheatreMenuEntry& Entry)
{
	// A disabled row keeps its place in the list but reads as unavailable: muted icon and label, no hover pill.
	const FLinearColor ContentColor = FTheatreAppStyle::Get().GetColor(
		Entry.bEnabled ? "Theatre.Colours.TextPrimary" : "Theatre.Colours.TextMuted");

	const FSimpleDelegate OnClicked = Entry.OnClicked;
	return SNew(SButton)
		.ButtonStyle(&RowStyle)
		.ContentPadding(FMargin(TheatreMenuCardStyles::RowPaddingX, TheatreMenuCardStyles::RowPaddingY))
		.IsFocusable(false)
		.IsEnabled(Entry.bEnabled)
		.ToolTip(STheatreDetailTooltip::MakeText(Entry.ToolTip))
		.OnClicked_Lambda([this, OnClicked]()
		{
			// Host closes the menu first: the action may open a modal dialog, or rebuild the widget that owns the menu.
			const FSimpleDelegate CloseMenu = OnEntryClicked;
			CloseMenu.ExecuteIfBound();
			OnClicked.ExecuteIfBound();
			return FReply::Handled();
		})
		.Content()
		[
			SNew(SHorizontalBox)

			// Fixed-width gutter, so every label starts at the same x whatever the icon is.
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.f, 0.f, TheatreMenuCardStyles::IconGap, 0.f))
			[
				SNew(SBox)
				.WidthOverride(TheatreMenuCardStyles::IconSize)
				.HeightOverride(TheatreMenuCardStyles::IconSize)
				[
					SNew(SImage)
					.Image(FTheatreAppStyle::Get().GetBrush(Entry.Icon))
					.ColorAndOpacity(FSlateColor(ContentColor))
				]
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Entry.Label)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
				.ColorAndOpacity(FSlateColor(ContentColor))
			]
		];
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION
