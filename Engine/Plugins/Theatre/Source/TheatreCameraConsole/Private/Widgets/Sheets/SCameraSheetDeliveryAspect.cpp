// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/Sheets/SCameraSheetDeliveryAspect.h"

#include "CameraFinderGeometry.h"
#include "FTheatreAppStyle.h"
#include "Styling/AppStyle.h"

#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCameraSheetDeliveryAspect"

void SCameraSheetDeliveryAspect::Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState)
{
	State = InState;

	TSharedRef<SWrapBox> Chips = SNew(SWrapBox).UseAllottedSize(true);
	for (const EDeliveryAspectPreset Preset : CameraFinderGeometry::GetAllDeliveryAspectPresets())
	{
		Chips->AddSlot().Padding(3.f)[ MakeAspectChip(Preset) ];
	}

	ChildSlot
	[
		Chips
	];
}

TSharedRef<SWidget> SCameraSheetDeliveryAspect::MakeAspectChip(EDeliveryAspectPreset Preset)
{
	static const FSlateBrush ChipBrush = FTheatreAppStyle::MakeRoundedBrush(FLinearColor::White, 11.f);

	return SNew(SButton)
		.ButtonStyle(FAppStyle::Get(), "NoBorder")
		.ContentPadding(0.f)
		.Cursor(EMouseCursor::Default)
		.OnClicked(this, &SCameraSheetDeliveryAspect::OnChipClicked, Preset)
		[
			SNew(SBorder)
			.BorderImage(&ChipBrush)
			.BorderBackgroundColor_Lambda([this, Preset]() { return GetChipTint(Preset); })
			.Padding(FMargin(11.f, 8.f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Text(CameraFinderGeometry::GetDeliveryAspectLabel(Preset))
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Text(CameraFinderGeometry::GetDeliveryAspectUseCase(Preset))
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
				]
			]
		];
}

FReply SCameraSheetDeliveryAspect::OnChipClicked(EDeliveryAspectPreset Preset)
{
	ToggleAspect(Preset);
	return FReply::Handled();
}

FSlateColor SCameraSheetDeliveryAspect::GetChipTint(EDeliveryAspectPreset Preset) const
{
	if (!State.IsValid())
	{
		return FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.04f));
	}
	const int32 Index = State->SelectedDeliveryAspects.IndexOfByKey(Preset);
	if (Index == INDEX_NONE)
	{
		return FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.04f)); // unselected
	}
	if (Index == State->ActiveDeliveryAspectIndex)
	{
		return FSlateColor(FLinearColor(0.91f, 0.7f, 0.51f, 0.35f)); // amber, active
	}
	return FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent").CopyWithNewOpacity(0.3f)); // violet, selected
}

void SCameraSheetDeliveryAspect::ToggleAspect(EDeliveryAspectPreset Preset)
{
	if (!State.IsValid())
	{
		return;
	}

	TArray<EDeliveryAspectPreset>& Aspects = State->SelectedDeliveryAspects;
	const int32 ExistingIndex = Aspects.IndexOfByKey(Preset);
	const bool bWasOn = ExistingIndex != INDEX_NONE;

	if (bWasOn)
	{
		const bool bWasActive = State->ActiveDeliveryAspectIndex == ExistingIndex;
		Aspects.RemoveAt(ExistingIndex);
		if (bWasActive)
		{
			// Fall back to the last remaining selection (or none), matching the design's
			// toggleAspect(): "untapping the active one falls back to the last remaining".
			State->ActiveDeliveryAspectIndex = Aspects.Num() > 0 ? Aspects.Num() - 1 : INDEX_NONE;
		}
		else if (State->ActiveDeliveryAspectIndex > ExistingIndex)
		{
			// An earlier element was removed -- shift the active index down so it still points at
			// the same preset it did before.
			--State->ActiveDeliveryAspectIndex;
		}
	}
	else
	{
		Aspects.Add(Preset);
		State->ActiveDeliveryAspectIndex = Aspects.Num() - 1; // newly tapped becomes active
	}
}

#undef LOCTEXT_NAMESPACE
