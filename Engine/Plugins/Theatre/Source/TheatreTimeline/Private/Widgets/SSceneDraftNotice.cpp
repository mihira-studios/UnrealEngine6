// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/SSceneDraftNotice.h"

#include "Editor.h"
#include "FTheatreAppStyle.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBackgroundBlur.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/STheatreOverlayCard.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "TheatreSceneDraftNotice"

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

void SSceneDraftNotice::Construct(const FArguments& InArgs)
{
	RevealCurve = RevealSequence.AddCurve(0.f, RevealSeconds, ECurveEaseFunction::CubicOut);

	// Mounted over the whole viewport, above the toolbar and media panel overlays: the widget itself must never take
	// the mouse, or it blocks them (and the viewport's cursor shows through) even while its content is collapsed.
	SetVisibility(EVisibility::HitTestInvisible);

	ChildSlot
	[
		SNew(SOverlay)
		.Visibility(this, &SSceneDraftNotice::GetNoticeVisibility)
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
							.Text(this, &SSceneDraftNotice::GetTitle)
							.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Heading"))
							.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
						]
						+SVerticalBox::Slot()
						.AutoHeight()
						.Padding(0.f, 2.f, 0.f, 0.f)
						[
							SNew(STextBlock)
							.Text(this, &SSceneDraftNotice::GetFrames)
							.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
							.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent")))
						]
						+SVerticalBox::Slot()
						.AutoHeight()
						.Padding(0.f, 8.f, 0.f, 0.f)
						[
							SNew(STextBlock)
							.Text(this, &SSceneDraftNotice::GetBody)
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

void SSceneDraftNotice::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	const UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	const TOptional<FTheatreSceneDraftGap>* Gap = TSS ? &TSS->GetShownSceneDraftGap() : nullptr;
	const bool bGap = Gap && Gap->IsSet() && Gap->GetValue().Shot.IsValid();
	if (bGap)
	{
		ShotName = FText::FromName(Gap->GetValue().Shot->ShotName);
		bNewShot = Gap->GetValue().bNewShot;
		Frames = Gap->GetValue().Frames;
	}
	if (bGap != bShown)
	{
		bShown = bGap;
		RevealSequence.PlayRelative(AsShared(), bShown);
	}

	if (Card.IsValid())
	{
		Card->SetRenderOpacity(GetReveal());
	}
}

float SSceneDraftNotice::GetReveal() const
{
	return RevealCurve.GetLerp();
}

EVisibility SSceneDraftNotice::GetNoticeVisibility() const
{
	// Never takes the mouse: playback, scrubbing and a dragged shot end all go on underneath it.
	return bShown || RevealSequence.IsPlaying() ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
}

FText SSceneDraftNotice::GetTitle() const
{
	return bNewShot
		? FText::Format(LOCTEXT("TitleNew", "New shot {0}"), ShotName)
		: FText::Format(LOCTEXT("TitleExtended", "Extending {0}"), ShotName);
}

FText SSceneDraftNotice::GetFrames() const
{
	return bNewShot
		? FText::Format(LOCTEXT("FramesNew", "{0} {0}|plural(one=frame,other=frames)"), Frames)
		: FText::Format(LOCTEXT("FramesAdded", "+{0} {0}|plural(one=frame,other=frames)"), Frames);
}

FText SSceneDraftNotice::GetBody() const
{
	return bNewShot
		? LOCTEXT("BodyNew", "This shot has nothing to show yet. It plays once you apply your scene edits.")
		: LOCTEXT("BodyExtended", "New frames can't be previewed yet. They play once you apply your scene edits.");
}

#undef LOCTEXT_NAMESPACE
