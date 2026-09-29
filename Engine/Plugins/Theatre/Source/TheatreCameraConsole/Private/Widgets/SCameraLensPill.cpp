// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/SCameraLensPill.h"

#include "CameraConsoleCameraAccess.h"
#include "FTheatreAppStyle.h"
#include "Styling/AppStyle.h"

#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCameraLensPill"

namespace
{
	// Same reactive-chip idiom as SCameraConsoleControlStack's MakeReactiveChipButton: a raw
	// SButton+SBorder+STextBlock, since STheatreIconButton's Label is construction-time-only and
	// can't show a live, changing value.
	TSharedRef<SWidget> MakeLensChip(const FText& KeyLabel, TAttribute<FText> ValueText, FOnClicked OnClicked, TAttribute<bool> IsEnabledAttr = TAttribute<bool>(true))
	{
		// Per explicit user request: rounded rectangle, not an oval pill -- 15px on a 32px-tall chip
		// draws nearly a full stadium; matches SCameraConsoleControlStack's own MakeReactiveChipButton.
		static const FSlateBrush ChipBrush = FTheatreAppStyle::MakeRoundedBrush(FLinearColor(1.f, 1.f, 1.f, 0.06f), 8.f);
		return SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "NoBorder")
			.ContentPadding(0.f)
			.Cursor(EMouseCursor::Default)
			.IsEnabled(IsEnabledAttr)
			.OnClicked(OnClicked)
			[
				SNew(SBox)
				.HeightOverride(32.f)
				.VAlign(VAlign_Fill)
				[
					SNew(SBorder)
					.BorderImage(&ChipBrush)
					.Padding(FMargin(11.f, 0.f))
					.VAlign(VAlign_Center)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(STextBlock)
							.Text(KeyLabel)
							.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
							.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
						]
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(STextBlock)
							.Text(ValueText)
							.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
						]
					]
				]
			];
	}
}

void SCameraLensPill::Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState)
{
	State = InState;
	OnOpenScrubRequested = InArgs._OnOpenScrubRequested;

	// No border/background of its own -- this is mounted as a fragment INSIDE
	// SCameraConsoleControlStack's single combined right-hand panel (Lens chips + Mode + Direction +
	// Shot + Advanced gear), matching the design's left pill: one glass panel for the whole group,
	// not one per chip cluster.
	ChildSlot
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth()
		[
			MakeLensChip(LOCTEXT("Focal", "FOCAL"),
				TAttribute<FText>::CreateSP(this, &SCameraLensPill::GetFocalChipText),
				FOnClicked::CreateLambda([this]() { OnOpenScrubRequested.ExecuteIfBound(EConsoleLensField::Focal); return FReply::Handled(); }))
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(2.f, 0.f, 0.f, 0.f)
		[
			MakeLensChip(LOCTEXT("Stop", "STOP"),
				TAttribute<FText>::CreateSP(this, &SCameraLensPill::GetStopChipText),
				FOnClicked::CreateLambda([this]() { OnOpenScrubRequested.ExecuteIfBound(EConsoleLensField::Stop); return FReply::Handled(); }))
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(2.f, 0.f, 0.f, 0.f)
		[
			MakeLensChip(LOCTEXT("Focus", "FOCUS"),
				TAttribute<FText>::CreateSP(this, &SCameraLensPill::GetFocusChipText),
				FOnClicked::CreateLambda([this]() { OnOpenScrubRequested.ExecuteIfBound(EConsoleLensField::Focus); return FReply::Handled(); }),
				TAttribute<bool>::CreateLambda([this]() { return State.IsValid() && !IsLensFocusTracking(*State); }))
		]
	];
}

void SCameraLensPill::SetState(TSharedRef<FCameraConsoleState> InState)
{
	State = InState;
}

FText SCameraLensPill::GetFocalChipText() const
{
	if (!State.IsValid())
	{
		return FText::GetEmpty();
	}
	return FText::FromString(FString::Printf(TEXT("%.0fmm"), GetLensFocalLength(*State)));
}

FText SCameraLensPill::GetStopChipText() const
{
	if (!State.IsValid())
	{
		return FText::GetEmpty();
	}
	return FText::FromString(FString::Printf(TEXT("f/%.1f"), GetLensAperture(*State)));
}

FText SCameraLensPill::GetFocusChipText() const
{
	if (!State.IsValid())
	{
		return FText::GetEmpty();
	}
	if (IsLensFocusTracking(*State))
	{
		return LOCTEXT("FocusTracking", "TRACKING");
	}
	return FText::FromString(FString::Printf(TEXT("%.1fm"), GetLensFocusDistanceMetres(*State)));
}

#undef LOCTEXT_NAMESPACE
