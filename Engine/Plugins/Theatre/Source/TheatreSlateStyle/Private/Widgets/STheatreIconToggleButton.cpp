// Fill out your copyright notice in the Description page of Project Settings.


#include "Widgets/STheatreIconToggleButton.h"

#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void STheatreIconToggleButton::Construct(const FArguments& InArgs)
{
	bToggled = InArgs._bIsToggled;
	OnToggled = InArgs._OnToggled;

	const bool bFlat = InArgs._bFlat;
	const float CornerRadius = InArgs._CornerRadius;
	const FLinearColor OffColor = InArgs._DefaultBtnColor;
	const FLinearColor OnColor = InArgs._ToggledColor;

	OffStyle = bFlat
		? FTheatreAppStyle::MakeFlatButtonStyle(OffColor, CornerRadius)
		: FTheatreAppStyle::MakeRoundedButtonStyle(OffColor, CornerRadius);

	OnStyle = FTheatreAppStyle::MakeRoundedButtonStyle(OnColor, CornerRadius);

	TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox);

	if (InArgs._Icon)
	{
		const float IconSize = InArgs._Height * 0.75f;
		Content->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(InArgs._Label.IsEmpty() ? FMargin(0.f) : FMargin(0.f, 0.f, 6.f, 0.f))
				[
						SNew(SImage)
						.Image(InArgs._Icon)
						.DesiredSizeOverride(FVector2D(IconSize, IconSize))
				];
	}

	if (!InArgs._Label.IsEmpty())
	{
		Content->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
						SNew(STextBlock)
						.Text(InArgs._Label)
						.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
						.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
				];
	}

	ChildSlot
	[
			SNew(SBox)
			.WidthOverride(InArgs._Width)
			.HeightOverride(InArgs._Height)
			[
					SAssignNew(ButtonRef, SButton)
					.ButtonStyle(GetCurrentStyle())
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					.OnClicked(this, &STheatreIconToggleButton::HandleClicked)
					[ Content ]
			]
	];
}


FReply STheatreIconToggleButton::HandleClicked()
{
	bToggled = !bToggled;
	ButtonRef->SetButtonStyle(GetCurrentStyle());
	OnToggled.ExecuteIfBound(bToggled);
	return FReply::Handled();
}

const FButtonStyle* STheatreIconToggleButton::GetCurrentStyle() const
{
	return bToggled ? &OnStyle : &OffStyle;
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION
