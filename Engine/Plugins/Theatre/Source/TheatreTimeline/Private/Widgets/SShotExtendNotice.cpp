// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/SShotExtendNotice.h"

#include "FTheatreAppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBackgroundBlur.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/STheatreOverlayCard.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "TheatreShotExtendNotice"

namespace
{
	constexpr float RevealSeconds = 0.18f;
	constexpr float MaxBlurStrength = 12.f;
	/** Opacity of the panel-tone wash over the blurred view, fully shown. */
	constexpr float WashOpacity = 0.35f;
	/** How far the card rises into place as it fades in. */
	constexpr float CardRise = 8.f;
	constexpr float CardWidth = 320.f;
	constexpr float IconSize = 22.f;
}

void SShotExtendNotice::Construct(const FArguments& InArgs)
{
	RevealCurve = RevealSequence.AddCurve(0.f, RevealSeconds, ECurveEaseFunction::CubicOut);

	const TAttribute<int32> AddedFrames = InArgs._AddedFrames;
	const FText ShotName = InArgs._ShotName;

	ChildSlot
	[
		SNew(SOverlay)
		.Visibility(this, &SShotExtendNotice::GetNoticeVisibility)
		+SOverlay::Slot()
		[
			SNew(SBackgroundBlur)
			.bApplyAlphaToBlur(true)
			.BlurStrength_Lambda([this]() { return MaxBlurStrength * GetReveal(); })
			.Padding(0.f)
			[
				SNew(SBorder)
				.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
				.BorderBackgroundColor_Lambda([this]() -> FSlateColor { return FLinearColor(1.f, 1.f, 1.f, WashOpacity * GetReveal()); })
			]
		]
		+SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SAssignNew(Card, SBox)
			.WidthOverride(CardWidth)
			.RenderTransform_Lambda([this]() -> TOptional<FSlateRenderTransform> { return FSlateRenderTransform(FVector2f(0.f, CardRise * (1.f - GetReveal()))); })
			[
				SNew(STheatreOverlayCard)
				.Padding(FMargin(18.f, 14.f))
				.bContainInput(false)
				[
					SNew(SHorizontalBox)
					+SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Top)
					.Padding(0.f, 2.f, 14.f, 0.f)
					[
						SNew(SImage)
						.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Filmstrip"))
						.DesiredSizeOverride(FVector2D(IconSize, IconSize))
						.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent")))
					]
					+SHorizontalBox::Slot()
					.FillWidth(1.f)
					[
						SNew(SVerticalBox)
						+SVerticalBox::Slot()
						.AutoHeight()
						[
							SNew(STextBlock)
							.Text(FText::Format(LOCTEXT("Title", "Extending {0}"), ShotName))
							.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Heading"))
							.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
						]
						+SVerticalBox::Slot()
						.AutoHeight()
						.Padding(0.f, 2.f, 0.f, 0.f)
						[
							SNew(STextBlock)
							.Text_Lambda([AddedFrames]()
							{
								return FText::Format(LOCTEXT("AddedFrames", "+{0} {0}|plural(one=frame,other=frames)"), AddedFrames.Get(0));
							})
							.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
							.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent")))
						]
						+SVerticalBox::Slot()
						.AutoHeight()
						.Padding(0.f, 8.f, 0.f, 0.f)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("Body", "New frames can't be previewed while you drag. Release to apply the new length; the shot plays them once the scene has updated."))
							.AutoWrapText(true)
							.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
							.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
						]
					]
				]
			]
		]
	];
}

void SShotExtendNotice::SetShown(bool bInShown)
{
	if (bShown == bInShown)
	{
		return;
	}
	bShown = bInShown;
	RevealSequence.PlayRelative(AsShared(), bShown);
}

void SShotExtendNotice::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	if (Card.IsValid())
	{
		Card->SetRenderOpacity(GetReveal());
	}
}

float SShotExtendNotice::GetReveal() const
{
	return RevealCurve.GetLerp();
}

EVisibility SShotExtendNotice::GetNoticeVisibility() const
{
	// Never takes the mouse: the dragged shot block holds the capture for the whole drag.
	return bShown || RevealSequence.IsPlaying() ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
}

#undef LOCTEXT_NAMESPACE
