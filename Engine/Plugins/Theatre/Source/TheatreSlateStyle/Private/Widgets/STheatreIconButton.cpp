// Fill out your copyright notice in the Description page of Project Settings.


#include "Widgets/STheatreIconButton.h"

#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void STheatreIconButton::Construct(const FArguments& InArgs)
{
	const bool isFlat = InArgs._bFlat;
	const FLinearColor defColor = InArgs._DefaultBtnColor;
	// Clamp to half the smaller side: a radius larger than that renders as a malformed
	// (pentagon-like) rounded box in Slate, so cap it to a clean pill/circle instead.
	const float cornerRadius = FMath::Min(InArgs._CornerRadius, FMath::Min(InArgs._Width, InArgs._Height) * 0.5f);

	ComputedButtonStyle = isFlat
		? FTheatreAppStyle::MakeFlatButtonStyle(defColor, cornerRadius)
		: FTheatreAppStyle::MakeRoundedButtonStyle(defColor, cornerRadius);

	const FButtonStyle* Style = InArgs._ButtonStyle ? InArgs._ButtonStyle : &ComputedButtonStyle;

	TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox);

	if (InArgs._Icon.IsSet())
	{
		const float IconSize = InArgs._IconSize > 0.f ? InArgs._IconSize : InArgs._Height * 0.75f;
		Content->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(InArgs._Label.IsEmpty() ? FMargin(0.f) : FMargin(0.f, 0.f, 6.f, 0.f))
			[
				SNew(SImage)
				.Image(InArgs._Icon)
				.ColorAndOpacity(InArgs._IconColor)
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
			SNew(SButton)
			.ButtonStyle(Style)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.IsFocusable(InArgs._IsFocusable)
			.OnClicked(InArgs._OnClicked)
			[ Content ]
		]
	];
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION
