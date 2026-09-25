// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/STheatreMediaPanel.h"

#include "Editor.h"
#include "FTheatreAppStyle.h"
#include "Systems/TheatreTimeline.h"
#include "Systems/TheatreTimelineTransportHelpers.h"
#include "Styling/AppStyle.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreIconToggleButton.h"
#include "Widgets/STheatreOverlayCard.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBox.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void STheatreMediaPanel::Construct(const FArguments& InArgs)
{
	SetCanTick(true); // TEMPORARY diagnostic (click-through investigation): remove once resolved.

	// Play/Pause is the one prominent, highlighted control in the reference — a white
	// rounded-square button with a dark icon on top, unlike Rewind/Stop's plain flat icons.
	PlayPauseButtonStyle = FTheatreAppStyle::MakeRoundedButtonStyle(FLinearColor::White, 8.f);

	ChildSlot
	[
		// Optional fixed width (0 = hug content); the host sets this to the Outliner card
		// width so the two left-edge panels line up. Height is PINNED to the declared PanelHeight so
		// the chrome positioning this panel can do exact arithmetic against it (see PanelHeight).
		//
		// The card's default corner radius is the shared floating-card 12.f, which matches the
		// reference's rounded rectangle better than a full pill - this panel deliberately is not a
		// stadium, unlike the agent chat pill.
		SNew(STheatreOverlayCard)
		.Width(InArgs._Width)
		.Height(PanelHeight)
		.Padding(FMargin(10.f, 6.f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f, 0.f)
			[
				SNew(STheatreIconButton)
				.Width(32.f)
				.Height(32.f)
				.bFlat(true)
				.IsFocusable(false)
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Rewind"))
				.OnClicked(this, &STheatreMediaPanel::OnRewindClicked)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.f, 0.f)
			[
				SNew(SButton)
				.ButtonStyle(&PlayPauseButtonStyle)
				.ContentPadding(0.f)
				.IsFocusable(false)
				.OnClicked(this, &STheatreMediaPanel::OnPlayPauseClicked)
				[
					SNew(SBox)
					.WidthOverride(40.f)
					.HeightOverride(40.f)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(SImage)
						.Image(this, &STheatreMediaPanel::GetPlayPauseIcon)
						.ColorAndOpacity(FLinearColor::Black)
						.DesiredSizeOverride(FVector2D(22.f, 22.f))
					]
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f, 0.f)
			[
				SNew(STheatreIconButton)
				.Width(32.f)
				.Height(32.f)
				.bFlat(true)
				.IsFocusable(false)
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Stop"))
				.OnClicked(this, &STheatreMediaPanel::OnStopClicked)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f, 0.f)
			[
				// UI-only (see the "record" comment on OnRecordClicked/the header) -- toggled purely
				// for a visible pressed state, matches the design's red record dot/square, but nothing
				// downstream reacts to it yet.
				SNew(STheatreIconToggleButton)
				.Width(32.f)
				.Height(32.f)
				.bFlat(true)
				.CornerRadius(16.f)
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Record"))
				.ToggledColor(FLinearColor(FColor::FromHex(TEXT("#FF2F4D"))))
				.OnToggled(this, &STheatreMediaPanel::OnRecordClicked)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(10.f, 4.f)
			[
				SNew(SSeparator)
				.Orientation(Orient_Vertical)
				.Thickness(1.f)
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.f, 0.f, 6.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(this, &STheatreMediaPanel::GetTimestampText)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(this, &STheatreMediaPanel::GetFPSText)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent")))
			]
		]
	];
}

FReply STheatreMediaPanel::OnPlayPauseClicked()
{
	// TEMPORARY diagnostic (click-through investigation): proves whether the click is even
	// reaching this handler at all. Remove once resolved.
	UE_LOG(LogTemp, Warning, TEXT("[media-panel-diag] OnPlayPauseClicked fired"));
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		if (TSS->GetCurrentPlaybackState() == ETheatrePlaybackState::Playing)
		{
			TSS->Pause();
		}
		else
		{
			TSS->Play();
		}
	}

	return FReply::Handled();
}

FReply STheatreMediaPanel::OnRewindClicked()
{
	UE_LOG(LogTemp, Warning, TEXT("[media-panel-diag] OnRewindClicked fired"));
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		TSS->Rewind();
	}

	return FReply::Handled();
}

FReply STheatreMediaPanel::OnStopClicked()
{
	UE_LOG(LogTemp, Warning, TEXT("[media-panel-diag] OnStopClicked fired"));
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		TSS->Stop();
	}

	return FReply::Handled();
}

void STheatreMediaPanel::OnRecordClicked(bool bToggled)
{
	UE_LOG(LogTemp, Warning, TEXT("[media-panel-diag] OnRecordClicked fired (bToggled=%d)"), bToggled ? 1 : 0);
	bRecordArmed = bToggled;
}

const FSlateBrush* STheatreMediaPanel::GetPlayPauseIcon() const
{
	return TheatreTimelineTransportHelpers::GetPlayPauseIcon(GEditor->GetEditorSubsystem<UTheatreTimeline>());
}

FText STheatreMediaPanel::GetTimestampText() const
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!TSS)
	{
		return FText::FromString(TEXT("00:00:00:00"));
	}
	return TheatreTimelineTransportHelpers::FormatTimecode(TSS->GetCurrentFrame().Value, TSS->GetTargetFrameRate());
}

FText STheatreMediaPanel::GetFPSText() const
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	return TheatreTimelineTransportHelpers::FormatFPS(TSS ? TSS->GetTargetFrameRate() : 0.f);
}

// TEMPORARY diagnostics (click-through investigation): remove all three once resolved.
void STheatreMediaPanel::OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UE_LOG(LogTemp, Warning, TEXT("[media-panel-diag] OnMouseEnter fired at screen pos %s"),
		*MouseEvent.GetScreenSpacePosition().ToString());
	SCompoundWidget::OnMouseEnter(MyGeometry, MouseEvent);
}

void STheatreMediaPanel::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	UE_LOG(LogTemp, Warning, TEXT("[media-panel-diag] OnMouseLeave fired"));
	SCompoundWidget::OnMouseLeave(MouseEvent);
}

void STheatreMediaPanel::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// Throttled to once every 3 seconds so this doesn't flood the log; logs this widget's own
	// on-screen rect (absolute position + size) and whether Slate currently considers it hovered,
	// so it can be compared against where the user is actually clicking.
	if (InCurrentTime - LastDiagLogTime >= 3.0)
	{
		LastDiagLogTime = InCurrentTime;
		const FVector2D AbsPos = AllottedGeometry.GetAbsolutePosition();
		const FVector2D AbsSize = AllottedGeometry.GetAbsoluteSize();
		UE_LOG(LogTemp, Warning,
			TEXT("[media-panel-diag] Tick: absPos=%s absSize=%s IsHovered=%d IsEnabled=%d"),
			*AbsPos.ToString(), *AbsSize.ToString(), IsHovered() ? 1 : 0, IsEnabled() ? 1 : 0);
	}
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION
