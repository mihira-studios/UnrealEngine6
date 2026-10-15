// Copyright Mihira Visual Labs Pvt Ltd.

#include "STheatreBlockingTopBar.h"

#include "Blocking/TheatreBlockingMode.h"

#include "Editor.h"
#include "FTheatreAppStyle.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/STheatreIconButton.h"

#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "STheatreBlockingTopBar"

void STheatreBlockingTopBar::Construct(const FArguments& /*InArgs*/)
{
	const ISlateStyle& Style = FTheatreAppStyle::Get();

	BadgeBrush = FTheatreAppStyle::MakeRoundedBrush(Style.GetColor("Theatre.Colours.Accent"), 8.f);

	ChildSlot
	[
		SNew(SBox)
		.HeightOverride(BarHeight)
		[
			SNew(SBorder)
			// Same floating-card tone as the viewport toolbar and Media Panel, so the top bar reads as chrome of the
			// same system.
			.BorderImage(Style.GetBrush("Theatre.Toast.Background"))
			.Padding(FMargin(8.f, 0.f))
			// Overlay chrome answers the cursor query itself (see STheatreViewportToolbar) or the gizmo cursor leaks.
			.Cursor(EMouseCursor::Default)
			.VAlign(VAlign_Center)
			[
				SNew(SHorizontalBox)

				// Mode badge.
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SBorder)
					.BorderImage(&BadgeBrush)
					.Padding(FMargin(10.f, 3.f))
					[
						SNew(STextBlock)
						.Text(LOCTEXT("ModeBadge", "choreoGRAPH"))
						.Font(Style.GetFontStyle("Theatre.Font.Label"))
						.ColorAndOpacity(FSlateColor(Style.GetColor("Theatre.Colours.TextPrimary")))
					]
				]

				// Shot pill (same brush the timeline bar's shot pill uses).
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(FMargin(8.f, 0.f, 0.f, 0.f))
				[
					SNew(SBorder)
					.BorderImage(Style.GetBrush("Theatre.Breadcrumb.CurrentPill"))
					.Padding(FMargin(10.f, 4.f))
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(FMargin(0.f, 0.f, 6.f, 0.f))
						[
							SNew(SImage)
							.Image(Style.GetBrush("Theatre.Icons.Filmstrip"))
							.ColorAndOpacity(FSlateColor(Style.GetColor("Theatre.Colours.TextPrimary")))
							.DesiredSizeOverride(FVector2D(14.f, 14.f))
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text(this, &STheatreBlockingTopBar::GetShotNameText)
							.Font(Style.GetFontStyle("Theatre.Font.Label"))
							.ColorAndOpacity(FSlateColor(Style.GetColor("Theatre.Colours.TextPrimary")))
						]
					]
				]

				// Close (Esc): the only way out besides Esc itself (Q14).
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(FMargin(12.f, 0.f, 0.f, 0.f))
				[
					SNew(STheatreIconButton)
					.bFlat(true)
					.CornerRadius(8.f)
					.Width(0.f)   // auto-size to icon + label
					.Height(28.f)
					.Label(LOCTEXT("CloseLabel", "Close (Esc)"))
					.Icon(Style.GetBrush("Theatre.Icons.Close"))
					.IconSize(14.f)
					// Non-focusable like every control mounted over the viewport: a focus grab would steal the keyboard
					// from the viewport (F / gizmo shortcuts) and from the chip dock's Esc routing.
					.IsFocusable(false)
					.ToolTipText(LOCTEXT("CloseTooltip", "Leave choreoGRAPH and restore the previous layout"))
					.OnClicked_Lambda([]()
					{
						if (FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
						{
							Mode->RequestExit(ETheatreBlockingExitReason::User);
						}
						return FReply::Handled();
					})
				]
			]
		]
	];
}

FText STheatreBlockingTopBar::GetShotNameText() const
{
	const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	const UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
	return Shot ? FText::FromName(Shot->ShotName) : FText::GetEmpty();
}

#undef LOCTEXT_NAMESPACE
