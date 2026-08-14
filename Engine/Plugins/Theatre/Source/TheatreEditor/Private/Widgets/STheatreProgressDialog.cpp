// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/STheatreProgressDialog.h"

#include "FTheatreAppStyle.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#include "SlateOptMacros.h"

#define LOCTEXT_NAMESPACE "TheatreProgressDialog"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

namespace
{
	// Card metrics. Fixed width so the dialog does not jitter as the message text changes length -
	// the stock widget does the same for the same reason (SSlowTaskWidget::FixedWidth).
	constexpr float DialogWidth = 460.f;
	constexpr float DialogPadding = 20.f;
	constexpr float BarHeight = 6.f;
	constexpr float BarRadius = 3.f;
	constexpr float RowSpacing = 14.f;

	// DisplayFraction's chase rate: proportional (eases out as it nears the target) plus a floor so a
	// long run of tiny real increments - or a target that stops moving for a beat - still creeps rather
	// than sitting dead still. Tuned to feel brisk, not sluggish: a full 0->1 jump with no floor would
	// take ~1.5s to visually settle from the proportional term alone.
	constexpr float ApproachRatePerSecond = 3.f;
	constexpr float MinCreepPerSecond = 0.05f;
}

void STheatreProgressDialog::Construct(const FArguments& InArgs)
{
	Title = InArgs._Title;
	Message = InArgs._Title;   // show the task name until a real status message arrives

	// Accent fill on the input-default trough, both fully rounded so the bar reads as a capsule
	// rather than the stock square block.
	ProgressStyle = FProgressBarStyle()
		.SetBackgroundImage(FSlateRoundedBoxBrush(FTheatreAppStyle::Get().GetColor("Theatre.Colours.InputDefault"), BarRadius))
		.SetFillImage(FSlateRoundedBoxBrush(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"), BarRadius))
		.SetEnableFillAnimation(false);

	TSharedRef<SVerticalBox> Body = SNew(SVerticalBox)

		// Message + percentage on one line, percentage right-aligned and auto-width so the message
		// takes whatever is left and elides rather than pushing the percentage off the card.
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(this, &STheatreProgressDialog::GetMessageText)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Heading"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(12.f, 0.f, 0.f, 0.f))
			[
				SNew(STextBlock)
				.Text(this, &STheatreProgressDialog::GetPercentText)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(0.f, RowSpacing, 0.f, 0.f))
		[
			SNew(SBox)
			.HeightOverride(BarHeight)
			[
				SNew(SProgressBar)
				.Style(&ProgressStyle)
				.Percent(this, &STheatreProgressDialog::GetProgressFraction)
			]
		]

		// Deepest active sub-task, as a quiet subtitle. Collapsed (not Hidden) when there is none, so
		// the card shrinks instead of leaving a blank line.
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(0.f, RowSpacing * 0.6f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.Visibility(this, &STheatreProgressDialog::GetSubMessageVisibility)
			.Text(this, &STheatreProgressDialog::GetSubMessageText)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
		];

	// Cancel is added ONLY when the slow task asked for it - mirroring the stock behaviour, where the
	// button appears purely because a delegate was bound. A dead Cancel button on a task that cannot
	// be cancelled is worse than none.
	if (InArgs._ShowCancelButton)
	{
		Body->AddSlot()
			.AutoHeight()
			.HAlign(HAlign_Right)
			.Padding(FMargin(0.f, RowSpacing, 0.f, 0.f))
			[
				SNew(STheatreIconButton)
				.Width(0.f)
				.Height(0.f)
				.CornerRadius(6.f)
				.Label(LOCTEXT("CancelTask", "Cancel"))
				.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"))
				.OnClicked_Lambda([Delegate = InArgs._OnCancelClicked]()
				{
					Delegate.ExecuteIfBound();
					return FReply::Handled();
				})
			];
	}

	ChildSlot
	[
		SNew(SBox)
		.WidthOverride(DialogWidth)
		[
			SNew(SBorder)
			// Same card tone as the rest of the floating Theatre chrome, so the dialog reads as part
			// of the app rather than as an engine popup.
			.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Toast.Background"))
			.Padding(FMargin(DialogPadding))
			[
				Body
			]
		]
	];
}

void STheatreProgressDialog::SetProgress(float InFraction, const FText& InMessage, const FText& InSubMessage)
{
	// Only the TARGET moves here. DisplayFraction (what's actually drawn) chases it in Tick().
	Fraction = FMath::Clamp(InFraction, 0.f, 1.f);

	// Ignore empty updates - see the header. Keeps the line stable between real status changes.
	if (!InMessage.IsEmpty())
	{
		Message = InMessage;
	}

	// Assigned unconditionally: an empty sub-message means "no sub-task running", which is real state.
	SubMessage = InSubMessage;
}

void STheatreProgressDialog::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (DisplayFraction < Fraction)
	{
		const float Gap = Fraction - DisplayFraction;
		const float Speed = FMath::Max(Gap * ApproachRatePerSecond, MinCreepPerSecond);
		DisplayFraction = FMath::Min(Fraction, DisplayFraction + Speed * InDeltaTime);
	}
	else
	{
		// Real fraction never decreases within a slow task, but stay exact rather than stuck mid-ease
		// if it ever does (e.g. a fresh SetProgress races the tail of a previous ease).
		DisplayFraction = Fraction;
	}
}

FText STheatreProgressDialog::GetMessageText() const
{
	return Message.IsEmpty() ? Title : Message;
}

FText STheatreProgressDialog::GetSubMessageText() const
{
	return SubMessage;
}

EVisibility STheatreProgressDialog::GetSubMessageVisibility() const
{
	return SubMessage.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
}

FText STheatreProgressDialog::GetPercentText() const
{
	return FText::AsPercent(DisplayFraction);
}

TOptional<float> STheatreProgressDialog::GetProgressFraction() const
{
	return DisplayFraction;
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION

#undef LOCTEXT_NAMESPACE
