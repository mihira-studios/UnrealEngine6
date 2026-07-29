// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/STheatreMediaPanel.h"

#include "Editor.h"
#include "FTheatreAppStyle.h"
#include "Systems/TheatreTimeline.h"
#include "Styling/AppStyle.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBox.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void STheatreMediaPanel::Construct(const FArguments& InArgs)
{
	// Play/Pause is the one prominent, highlighted control in the reference — a white
	// rounded-square button with a dark icon on top, unlike Rewind/Stop's plain flat icons.
	PlayPauseButtonStyle = FTheatreAppStyle::MakeRoundedButtonStyle(FLinearColor::White, 8.f);

	ChildSlot
	[
		// Optional fixed width (0 = hug content); the host sets this to the Outliner card
		// width so the two left-edge panels line up. Height is PINNED to the declared PanelHeight so
		// the chrome positioning this panel can do exact arithmetic against it (see PanelHeight).
		SNew(SBox)
		.WidthOverride(InArgs._Width > 0.f ? FOptionalSize(InArgs._Width) : FOptionalSize())
		.HeightOverride(PanelHeight)
		[
			SNew(SBorder)
		// Same brush as the toast notification background (same dark tone was already
		// being hand-duplicated here) — single-sourced, and its 12.f corner radius also
		// matches the reference's rounded-rectangle shape better than a full pill.
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Toast.Background"))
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
		]
	];
}

FReply STheatreMediaPanel::OnPlayPauseClicked()
{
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
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		TSS->Rewind();
	}

	return FReply::Handled();
}

FReply STheatreMediaPanel::OnStopClicked()
{
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		TSS->Stop();
	}

	return FReply::Handled();
}

const FSlateBrush* STheatreMediaPanel::GetPlayPauseIcon() const
{
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		if (TSS->GetCurrentPlaybackState() == ETheatrePlaybackState::Playing)
		{
			return FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Pause");
		}
	}

	return FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Play");
}

FText STheatreMediaPanel::GetTimestampText() const
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!TSS)
	{
		return FText::FromString(TEXT("00:00:00:00"));
	}

	const float FrameRate = TSS->GetTargetFrameRate();
	const int32 CurrentFrame = TSS->GetCurrentFrame().Value;
	const int32 WholeFrameRate = FMath::Max(1, FMath::RoundToInt(FrameRate));
	const float TotalSeconds = FrameRate > 0.f ? CurrentFrame / FrameRate : 0.f;

	const int32 Hours = FMath::FloorToInt(TotalSeconds / 3600.f);
	const int32 Minutes = FMath::FloorToInt(TotalSeconds / 60.f) % 60;
	const int32 Seconds = FMath::FloorToInt(TotalSeconds) % 60;
	const int32 Frames = CurrentFrame % WholeFrameRate;

	return FText::FromString(FString::Printf(TEXT("%02d:%02d:%02d:%02d"), Hours, Minutes, Seconds, Frames));
}

FText STheatreMediaPanel::GetFPSText() const
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	const float FrameRate = TSS ? TSS->GetTargetFrameRate() : 0.f;

	return FText::FromString(FString::Printf(TEXT("%.0ffps"), FrameRate));
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION