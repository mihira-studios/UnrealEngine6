// Fill out your copyright notice in the Description page of Project Settings.


#include "Widgets/STheatreToggleSwitch.h"

#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void STheatreToggleSwitch::Construct(const FArguments& InArgs)
{
	bRightActive = InArgs._bRightActive;
	OnSwitched = InArgs._OnSwitched;

	const float CornerRadius = InArgs._CornerRadius;
	// Inset the segment corners slightly so the active fill nests inside the pill's rounded rim.
	const float SegmentRadius = FMath::Max(0.f, CornerRadius - 2.f);

	// Active = accent-filled rounded segment (matches the mockup). Inactive = flat/transparent so the
	// pill background shows through; hovering the inactive side previews the accent at low opacity.
	ActiveStyle = FTheatreAppStyle::MakeRoundedButtonStyle(InArgs._ActiveColor, SegmentRadius);
	InactiveStyle = FTheatreAppStyle::MakeFlatButtonStyle(InArgs._ActiveColor.CopyWithNewOpacity(0.25f), SegmentRadius);

	// Rounded pill behind both segments.
	PillBrush = FTheatreAppStyle::MakeRoundedBrush(InArgs._InactiveColor, CornerRadius);

	ChildSlot
	[
		SNew(SBox)
		.HeightOverride(InArgs._Height)
		[
			SNew(SBorder)
			.BorderImage(&PillBrush)
			.Padding(FMargin(2.f))
			.VAlign(VAlign_Fill)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SBox)
					.WidthOverride(InArgs._SegmentWidth)
					[
						SAssignNew(LeftButton, SButton)
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Center)
						.IsFocusable(InArgs._IsFocusable)
						.OnClicked_Lambda([this]() { return HandleSegmentClicked(false); })
						[ MakeSegmentContent(InArgs._LeftLabel, InArgs._LeftIcon, InArgs._Height) ]
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SBox)
					.WidthOverride(InArgs._SegmentWidth)
					[
						SAssignNew(RightButton, SButton)
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Center)
						.IsFocusable(InArgs._IsFocusable)
						.OnClicked_Lambda([this]() { return HandleSegmentClicked(true); })
						[ MakeSegmentContent(InArgs._RightLabel, InArgs._RightIcon, InArgs._Height) ]
					]
				]
			]
		]
	];

	ApplyStyles();
}

TSharedRef<SWidget> STheatreToggleSwitch::MakeSegmentContent(const FText& Label, const FSlateBrush* Icon, float InHeight) const
{
	TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox);

	if (Icon)
	{
		const float IconSize = InHeight * 0.5f;
		Content->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(Label.IsEmpty() ? FMargin(0.f) : FMargin(0.f, 0.f, 6.f, 0.f))
			[
				SNew(SImage)
				.Image(Icon)
				.DesiredSizeOverride(FVector2D(IconSize, IconSize))
			];
	}

	if (!Label.IsEmpty())
	{
		Content->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Label)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
			];
	}

	return Content;
}

void STheatreToggleSwitch::ApplyStyles()
{
	if (LeftButton.IsValid())
	{
		LeftButton->SetButtonStyle(bRightActive ? &InactiveStyle : &ActiveStyle);
	}
	if (RightButton.IsValid())
	{
		RightButton->SetButtonStyle(bRightActive ? &ActiveStyle : &InactiveStyle);
	}
}

FReply STheatreToggleSwitch::HandleSegmentClicked(bool bRight)
{
	SetRightActive(bRight, /*bBroadcast*/ true);
	return FReply::Handled();
}

void STheatreToggleSwitch::SetRightActive(bool bInRightActive, bool bBroadcast)
{
	// Clicking the already-active side is a no-op: exactly one side is active, and we must not
	// re-fire the delegate (which would re-run the caller's mode transition redundantly).
	if (bRightActive == bInRightActive)
	{
		return;
	}

	bRightActive = bInRightActive;
	ApplyStyles();

	if (bBroadcast)
	{
		OnSwitched.ExecuteIfBound(bRightActive);
	}
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION
