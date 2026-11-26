// Copyright Mihira Visual Labs Pvt Ltd.
// Created by: Srinath Sourirajan
// Created on: 28/10/2025


#include "Widgets/STheatreAssetItem.h"

#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/IToolTip.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/STheatreDetailTooltip.h"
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
		TArray<FTheatreTooltipRow> Rows;
		for (const FTheatreAssetItemDetail& Detail : Args._DetailRows)
		{
			Rows.Add({Detail.Label, Detail.Value});
		}
		const TSharedRef<STheatreDetailTooltip> SharedTooltip = SNew(STheatreDetailTooltip).Heading(Args._Label).Rows(Rows);
		const TSharedPtr<IToolTip> DetailTooltip = SharedTooltip;
		SetToolTip(DetailTooltip);
	}
}

void STheatreAssetItem::SetIconTexture(UTexture2D* InTexture)
{
	// Same NoDrawType rule as Construct: a brush with no resource draws a white fill, not nothing.
	IconBrush.SetResourceObject(InTexture);
	IconBrush.DrawAs = InTexture ? ESlateBrushDrawType::Image : ESlateBrushDrawType::NoDrawType;
	Invalidate(EInvalidateWidgetReason::Paint);
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION
