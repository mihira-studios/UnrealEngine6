// Copyright Mihira Visual Labs Pvt Ltd.
// Created by: Srinath Sourirajan
// Created on: 28/10/2025


#include "Widgets/STheatreAssetItem.h"

#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/IToolTip.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SToolTip.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"
#include "Engine/Texture2D.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

namespace TheatreAssetItemPrivate
{
	/** Ring width. Applied as the outer border's padding, so it is reserved whether or not the ring
	 *  is drawn - the card must not shift on selection. */
	constexpr float RingThickness = 1.5f;

	/** Inset between the card edge and its contents. */
	constexpr float CardPadding = 6.f;

	/** Gap between the thumbnail plate and the label block. */
	constexpr float LabelTopGap = 6.f;

	/**
	 * Width the tooltip heading wraps at. Without it a long name makes the tooltip as wide as the
	 * name is, which for the very names this tooltip exists to reveal is the worst case.
	 */
	constexpr float TooltipHeadingWrapAt = 260.f;

	/** Gutter between a tooltip row's label column and its value column. */
	constexpr float TooltipColumnGap = 14.f;
}

void STheatreAssetItem::Construct(const FArguments& Args)
{
	using namespace TheatreAssetItemPrivate;

	IsSelectedAttr = Args._IsSelected;

	const float CardRadius = Args._CornerRadius;
	// Plate corners nest inside the card's, same idea as the toggle switch's segment inset.
	const float PlateRadius = FMath::Max(0.f, CardRadius - 2.f);

	const FLinearColor PanelBackground = FTheatreAppStyle::Get().GetColor("Theatre.Colours.PanelBackground");
	const FLinearColor CardSurface = FTheatreAppStyle::Get().GetColor("Theatre.Colours.CardSurface");

	SelectedRingBrush = FTheatreAppStyle::MakeRoundedBrush(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"), CardRadius);
	UnselectedRingBrush = FTheatreAppStyle::MakeTransparentBrush(CardRadius);

	// Card sits between the panel it floats on and the plate it holds, so the three surfaces read as
	// distinct depths. Derived from the two tokens rather than a third hex, to keep the palette single-sourced.
	CardBrush = FTheatreAppStyle::MakeRoundedBrush(FTheatreAppStyle::Blend(PanelBackground, CardSurface, 0.5f), CardRadius);
	PlateBrush = FTheatreAppStyle::MakeRoundedBrush(CardSurface, PlateRadius);

	// FSlateBrush defaults DrawAs to Image; with no ResourceObject that silently draws a flat WHITE
	// fill instead of nothing (a well-known Slate gotcha). NoBrush is the explicit "draw nothing"
	// state for the no-thumbnail-yet case, leaving the bare plate visible.
	IconBrush.SetResourceObject(Args._IconTexture);
	IconBrush.ImageSize = FVector2D(Args._IconSize, Args._IconSize);
	IconBrush.DrawAs = Args._IconTexture ? ESlateBrushDrawType::Image : ESlateBrushDrawType::NoDrawType;

	TSharedRef<SVerticalBox> LabelBlock = SNew(SVerticalBox);

	LabelBlock->AddSlot()
		.AutoHeight()
		[
			SNew(STextBlock)
			.Text(Args._Label)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
			// Names routinely outrun the tile width; ellipsis keeps a long one from forcing the tile
			// wider than the column the grid derived for it.
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
		];

	if (!Args._Subline.IsEmpty())
	{
		LabelBlock->AddSlot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(Args._Subline)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			];
	}

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage_Lambda([this]() { return IsSelectedAttr.Get() ? &SelectedRingBrush : &UnselectedRingBrush; })
		.Padding(RingThickness)
		[
			SNew(SBorder)
			.BorderImage(&CardBrush)
			.Padding(CardPadding)
			[
				SNew(SVerticalBox)

				// Plate takes the residual height. The tile's authored aspect (see
				// STheatreAssetLibrary's AssetTileAspect) leaves roughly a square once the label
				// block below has taken what it needs, so the plate stays square-ish at any
				// derived column width without hardcoding a size.
				+ SVerticalBox::Slot()
				.FillHeight(1.f)
				[
					SNew(SBorder)
					.BorderImage(&PlateBrush)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					.Padding(0.f)
					[
						SNew(SImage)
						.Image(&IconBrush)
					]
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Left)
				.Padding(2.f, LabelTopGap, 2.f, 0.f)
				[
					LabelBlock
				]
			]
		]
	];

	if (Args._DetailRows.Num() > 0)
	{
		// Bound to an IToolTip local first: SetToolTip only takes TAttribute<TSharedPtr<IToolTip>>, and
		// handing it the TSharedRef<SToolTip> directly would need two chained user-defined conversions,
		// which is one more than an implicit conversion sequence allows.
		const TSharedPtr<IToolTip> DetailTooltip = BuildDetailTooltip(Args._Label, Args._DetailRows);
		SetToolTip(DetailTooltip);
	}
}

TSharedRef<SToolTip> STheatreAssetItem::BuildDetailTooltip(const FText& Heading, const TArray<FTheatreAssetItemDetail>& Rows) const
{
	using namespace TheatreAssetItemPrivate;

	TSharedRef<SGridPanel> RowGrid = SNew(SGridPanel);

	// Grid rather than a stack of horizontal boxes so the value column lines up across rows instead
	// of sitting at a different offset per row depending on its label's width.
	int32 RowIndex = 0;
	for (const FTheatreAssetItemDetail& Row : Rows)
	{
		RowGrid->AddSlot(0, RowIndex)
			.Padding(0.f, 0.f, TooltipColumnGap, 2.f)
			[
				SNew(STextBlock)
				.Text(Row.Label)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
			];

		RowGrid->AddSlot(1, RowIndex)
			.Padding(0.f, 0.f, 0.f, 2.f)
			[
				SNew(STextBlock)
				.Text(Row.Value)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
			];

		++RowIndex;
	}

	TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);

	if (!Heading.IsEmpty())
	{
		Body->AddSlot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 6.f)
			[
				SNew(STextBlock)
				.Text(Heading)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
				// Deliberately no OverflowPolicy here - the card's label ellipsizes, and showing the
				// name whole is half the point of this tooltip.
				.WrapTextAt(TooltipHeadingWrapAt)
			];
	}

	Body->AddSlot()
		.AutoHeight()
		[
			RowGrid
		];

	// Theatre.Toast.Background is the plugin's floating-overlay card tone (and carries its own corner
	// radius), which is exactly what a tooltip is - reusing it keeps hover chrome and the toast on one
	// surface instead of leaving the engine's ToolTip.Background showing through.
	return SNew(SToolTip)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Toast.Background"))
		.TextMargin(FMargin(12.f, 10.f))
		[
			Body
		];
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION
