// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/STheatreAutoSaveToast.h"

#include "FTheatreAppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreOverlayCard.h"
#include "Widgets/Text/STextBlock.h"

#include "SlateOptMacros.h"

#define LOCTEXT_NAMESPACE "TheatreAutoSaveToast"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

namespace AutoSaveToastStyles
{
	constexpr float IconSize = 16.f;

	/** Gutter between the icon and the message. */
	constexpr float IconGap = 10.f;

	/** Gap between the message and the buttons, and between the two buttons. */
	constexpr float MessageGap = 16.f;
	constexpr float ButtonGap = 6.f;

	constexpr float ButtonHeight = 24.f;
	constexpr float ButtonRadius = 8.f;

	/**
	 * Auto-width buttons (Width 0) with explicit content padding rather than a fixed width: "Skip" and
	 * "Save Now" differ enough in length that one width would leave one of them badly padded.
	 */
	const FMargin ButtonPadding(12.f, 2.f);

	constexpr float CardPaddingX = 14.f;
	constexpr float CardPaddingY = 10.f;
}	 // namespace

void STheatreAutoSaveToast::Construct(const FArguments& InArgs)
{
	Mode = InArgs._Mode;
	SecondsRemaining = InArgs._SecondsRemaining;
	OnSaveNow = InArgs._OnSaveNow;
	OnSkip = InArgs._OnSkip;

	// Both button slots are built once and visibility-swapped with the mode, rather than the content
	// being rebuilt on each state change: the card is mounted for the whole session and only toggles
	// between two fixed states, so there is nothing to rebuild.
	//
	// The visibility lives on a WRAPPING SBox, not on the buttons: STheatreIconButton::Construct does
	// not forward base SWidget named args, so .Visibility() on it compiles and is then silently
	// dropped - the same trap the viewport toolbar hit with .ToolTipText().
	auto ButtonsVisibility = [this]()
	{
		return GetMode() == EMode::Countdown ? EVisibility::Visible : EVisibility::Collapsed;
	};

	ChildSlot
	[
		SNew(STheatreOverlayCard)
		.Padding(FMargin(AutoSaveToastStyles::CardPaddingX, AutoSaveToastStyles::CardPaddingY))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.f, 0.f, AutoSaveToastStyles::IconGap, 0.f))
			[
				SNew(SBox)
				.WidthOverride(AutoSaveToastStyles::IconSize)
				.HeightOverride(AutoSaveToastStyles::IconSize)
				[
					SNew(SImage)
					.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Save"))
					// Accent while the clock is running (something is about to happen), settling to the
					// ordinary text tone once it has - the confirmation should not keep drawing the eye.
					.ColorAndOpacity_Lambda([this]()
					{
						return FSlateColor(GetMode() == EMode::Countdown
							? FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent")
							: FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary"));
					})
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
				.Text_Lambda([this]()
				{
					if (GetMode() == EMode::Saved)
					{
						return LOCTEXT("AutoSaveDone", "Stage saved");
					}

					// Clamped at 0 rather than allowed to show a negative: the countdown holds at zero
					// while the save waits for the user to stop dragging.
					const int32 Seconds = FMath::Max(0, SecondsRemaining.Get(0));
					return FText::Format(LOCTEXT("AutoSaveCountdown", "Autosaving in {0}s"), FText::AsNumber(Seconds));
				})
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(AutoSaveToastStyles::MessageGap, 0.f, 0.f, 0.f))
			[
				SNew(SBox)
				.Visibility_Lambda(ButtonsVisibility)
				[
					SNew(STheatreIconButton)
					.bFlat(true)
					.CornerRadius(AutoSaveToastStyles::ButtonRadius)
					.Width(0.f)
					.Height(AutoSaveToastStyles::ButtonHeight)
					.ContentPadding(AutoSaveToastStyles::ButtonPadding)
					.Label(LOCTEXT("AutoSaveSkip", "Skip"))
					// Non-focusable, like every other control mounted over the viewport: taking Slate
					// keyboard focus here would kill the viewport's F / P / gizmo shortcuts.
					.IsFocusable(false)
					.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"))
					.OnClicked_Lambda([this]()
					{
						OnSkip.ExecuteIfBound();
						return FReply::Handled();
					})
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(AutoSaveToastStyles::ButtonGap, 0.f, 0.f, 0.f))
			[
				SNew(SBox)
				.Visibility_Lambda(ButtonsVisibility)
				[
					SNew(STheatreIconButton)
					// NOT flat, and accent-filled: of the two escapes this is the one that agrees with
					// what the card is about to do anyway, so it reads as the primary action.
					.bFlat(false)
					.CornerRadius(AutoSaveToastStyles::ButtonRadius)
					.Width(0.f)
					.Height(AutoSaveToastStyles::ButtonHeight)
					.ContentPadding(AutoSaveToastStyles::ButtonPadding)
					.Label(LOCTEXT("AutoSaveNow", "Save Now"))
					.IsFocusable(false)
					.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
					.OnClicked_Lambda([this]()
					{
						OnSaveNow.ExecuteIfBound();
						return FReply::Handled();
					})
				]
			]
		]
	];
}

STheatreAutoSaveToast::EMode STheatreAutoSaveToast::GetMode() const
{
	return Mode.Get(EMode::Countdown);
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION

#undef LOCTEXT_NAMESPACE
