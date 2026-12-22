// Fill out your copyright notice in the Description page of Project Settings.


#include "Widgets/STheatreIconButton.h"

#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"
#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void STheatreIconButton::Construct(const FArguments& InArgs)
{
	const bool isFlat = InArgs._bFlat;
	const FLinearColor defColor = InArgs._DefaultBtnColor;

	const bool bAutoWidth = InArgs._Width <= 0.f;
	const bool bAutoHeight = InArgs._Height <= 0.f;
	const bool bHasIcon = InArgs._Icon.IsSet();
	const bool bHasLabel = !InArgs._Label.IsEmpty();
	const FSlateFontInfo LabelFont = FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label");

	// A fixed Height drives the icon's default size (Height * 0.75); with no fixed Height to
	// derive from, fall back to a sane small-icon size instead of collapsing to zero.
	const float IconSize = InArgs._IconSize > 0.f ? InArgs._IconSize : (InArgs._Height > 0.f ? InArgs._Height * 0.75f : 16.f);

	// Estimate the button's own content footprint even when auto-sizing, so the corner radius
	// (below) can still be clamped safely instead of clamping against an unset (0) dimension.
	// The label measurement uses FSlateFontMeasure so it matches what the STextBlock below will
	// actually render, rather than guessing at a per-character width.
	FVector2D ContentSize(0.f, 0.f);
	if (bHasIcon)
	{
		ContentSize.X += IconSize;
		ContentSize.Y = FMath::Max(ContentSize.Y, IconSize);
	}
	if (bHasLabel)
	{
		const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const FVector2D TextSize = FontMeasure->Measure(InArgs._Label, LabelFont);
		ContentSize.X += (bHasIcon ? 6.f : 0.f) + TextSize.X;
		ContentSize.Y = FMath::Max(ContentSize.Y, TextSize.Y);
	}

	const float EffectiveWidth = bAutoWidth ? ContentSize.X + InArgs._ContentPadding.Left + InArgs._ContentPadding.Right : InArgs._Width;
	const float EffectiveHeight = bAutoHeight ? ContentSize.Y + InArgs._ContentPadding.Top + InArgs._ContentPadding.Bottom : InArgs._Height;

	// Clamp to half the smaller side: a radius larger than that renders as a malformed
	// (pentagon-like) rounded box in Slate, so cap it to a clean pill/circle instead.
	const float cornerRadius = FMath::Min(InArgs._CornerRadius, FMath::Min(EffectiveWidth, EffectiveHeight) * 0.5f);

	ComputedButtonStyle = isFlat
		? FTheatreAppStyle::MakeFlatButtonStyle(defColor, cornerRadius)
		: FTheatreAppStyle::MakeRoundedButtonStyle(defColor, cornerRadius);

	const FButtonStyle* Style = InArgs._ButtonStyle ? InArgs._ButtonStyle : &ComputedButtonStyle;

	TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox);

	if (bHasIcon)
	{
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

	if (bHasLabel)
	{
		Content->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(InArgs._Label)
			.Font(LabelFont)
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
		];
	}

	// ContentPadding only applies on whichever axis is auto-sizing; a fixed axis keeps its
	// current zero-padding behaviour (breathing room there comes from centering within the
	// fixed box, same as before this widget supported auto-sizing).
	const FMargin EffectiveContentPadding(
		bAutoWidth ? InArgs._ContentPadding.Left : 0.f,
		bAutoHeight ? InArgs._ContentPadding.Top : 0.f,
		bAutoWidth ? InArgs._ContentPadding.Right : 0.f,
		bAutoHeight ? InArgs._ContentPadding.Bottom : 0.f);

	ChildSlot
	[
		SNew(SBox)
		.WidthOverride(bAutoWidth ? FOptionalSize() : FOptionalSize(InArgs._Width))
		.HeightOverride(bAutoHeight ? FOptionalSize() : FOptionalSize(InArgs._Height))
		[
			SNew(SButton)
			.ButtonStyle(Style)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.ContentPadding(EffectiveContentPadding)
			.IsFocusable(InArgs._IsFocusable)
			.OnClicked(InArgs._OnClicked)
			[ Content ]
		]
	];
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION
