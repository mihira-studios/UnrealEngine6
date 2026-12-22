// Fill out your copyright notice in the Description page of Project Settings.


#include "Widgets/STheatreIconToggleButton.h"

#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

namespace TheatreIconToggleButtonPrivate
{
	/** Icon square when Height is auto-sizing and there is no fixed height to derive one from. */
	constexpr float AutoHeightIconSize = 14.f;
}

void STheatreIconToggleButton::Construct(const FArguments& InArgs)
{
	bToggled = InArgs._bIsToggled;
	OnToggled = InArgs._OnToggled;

	const bool bFlat = InArgs._bFlat;
	const float CornerRadius = InArgs._CornerRadius;
	const FLinearColor OffColor = InArgs._DefaultBtnColor;
	const FLinearColor OnColor = InArgs._ToggledColor;
	const bool bAutoWidth = InArgs._Width <= 0.f;
	const bool bAutoHeight = InArgs._Height <= 0.f;

	// Content tint tracks the toggle state: an untoggled flat button has no fill to carry the
	// "inactive" reading, so its label/icon have to. Bound as lambdas rather than set once, so they
	// follow HandleClicked without needing an explicit refresh alongside SetButtonStyle.
	const FSlateColor OnContentColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary"));
	const FSlateColor OffContentColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"));
	auto ContentColor = [this, OnContentColor, OffContentColor]()
	{
		return bToggled ? OnContentColor : OffContentColor;
	};

	OffStyle = bFlat
		? FTheatreAppStyle::MakeFlatButtonStyle(OffColor, CornerRadius)
		: FTheatreAppStyle::MakeRoundedButtonStyle(OffColor, CornerRadius);

	OnStyle = FTheatreAppStyle::MakeRoundedButtonStyle(OnColor, CornerRadius);

	TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox);

	if (InArgs._Icon)
	{
		const float IconSize = bAutoHeight
			? TheatreIconToggleButtonPrivate::AutoHeightIconSize
			: InArgs._Height * 0.75f;

		Content->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(InArgs._Label.IsEmpty() ? FMargin(0.f) : FMargin(0.f, 0.f, 6.f, 0.f))
				[
						SNew(SImage)
						.Image(InArgs._Icon)
						.DesiredSizeOverride(FVector2D(IconSize, IconSize))
						.ColorAndOpacity_Lambda(ContentColor)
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
						.ColorAndOpacity_Lambda(ContentColor)
				];
	}

	// ContentPadding only applies on whichever axis is auto-sizing; a fixed axis keeps its previous
	// zero-padding behaviour (breathing room there comes from centering within the fixed box). Same
	// contract as STheatreIconButton.
	const FMargin EffectiveContentPadding(
		bAutoWidth ? InArgs._ContentPadding.Left : 0.f,
		bAutoHeight ? InArgs._ContentPadding.Top : 0.f,
		bAutoWidth ? InArgs._ContentPadding.Right : 0.f,
		bAutoHeight ? InArgs._ContentPadding.Bottom : 0.f);

	// An auto axis is left UNSET on the SBox rather than overridden to 0 - SBox reads an unset
	// override as "size to content", where 0 would collapse the button.
	ChildSlot
	[
			SNew(SBox)
			.WidthOverride(bAutoWidth ? FOptionalSize() : FOptionalSize(InArgs._Width))
			.HeightOverride(bAutoHeight ? FOptionalSize() : FOptionalSize(InArgs._Height))
			[
					SAssignNew(ButtonRef, SButton)
					.ButtonStyle(GetCurrentStyle())
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					.ContentPadding(EffectiveContentPadding)
					.OnClicked(this, &STheatreIconToggleButton::HandleClicked)
					[ Content ]
			]
	];
}


FReply STheatreIconToggleButton::HandleClicked()
{
	SetToggled(!bToggled, true);
	return FReply::Handled();
}

void STheatreIconToggleButton::SetToggled(bool bInToggled, bool bBroadcast)
{
	if (bToggled == bInToggled)
	{
		return;
	}

	bToggled = bInToggled;
	ButtonRef->SetButtonStyle(GetCurrentStyle());

	// Broadcast last: a handler may tear down whatever owns this widget, so nothing may touch a
	// member after this returns.
	if (bBroadcast)
	{
		OnToggled.ExecuteIfBound(bToggled);
	}
}

const FButtonStyle* STheatreIconToggleButton::GetCurrentStyle() const
{
	return bToggled ? &OnStyle : &OffStyle;
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION
