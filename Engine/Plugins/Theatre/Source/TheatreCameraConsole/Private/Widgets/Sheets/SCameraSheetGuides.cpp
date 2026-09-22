// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/Sheets/SCameraSheetGuides.h"

#include "Widgets/STheatreIconToggleButton.h"
#include "Widgets/Layout/SWrapBox.h"

#define LOCTEXT_NAMESPACE "SCameraSheetGuides"

void SCameraSheetGuides::Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState)
{
	State = InState;

	// Pointer-to-member so the 4 toggles share one lambda shape -- same idiom
	// SCameraConsoleControlStack::MakeLeftPill uses for its own toggles.
	auto MakeToggle = [this](const FText& Label, bool FCameraConsoleState::* Field)
	{
		return SNew(STheatreIconToggleButton)
			.bFlat(true)
			.Width(0.f)
			.Height(36.f)
			// Per explicit user request: rounded rectangle, not an oval pill -- with no override this
			// auto-width, label-only toggle's default CornerRadius (20, clamped to half the 36px
			// height = 18) draws a full stadium.
			.CornerRadius(8.f)
			.Label(Label)
			.bIsToggled(State.IsValid() ? State.Get()->*Field : false)
			.OnToggled_Lambda([this, Field](bool bNewValue)
			{
				if (State.IsValid())
				{
					State.Get()->*Field = bNewValue;
				}
			});
	};

	ChildSlot
	[
		SNew(SWrapBox)
		.UseAllottedSize(true)
		+ SWrapBox::Slot().Padding(3.f)[ MakeToggle(LOCTEXT("Thirds", "Rule of Thirds"), &FCameraConsoleState::bGuideThirds) ]
		+ SWrapBox::Slot().Padding(3.f)[ MakeToggle(LOCTEXT("Phi", "Phi Grid"), &FCameraConsoleState::bGuidePhi) ]
		+ SWrapBox::Slot().Padding(3.f)[ MakeToggle(LOCTEXT("Cross", "Central Cross"), &FCameraConsoleState::bGuideCentralCross) ]
		+ SWrapBox::Slot().Padding(3.f)[ MakeToggle(LOCTEXT("Horizon", "Horizon Level"), &FCameraConsoleState::bGuideHorizonLevel) ]
	];
}

#undef LOCTEXT_NAMESPACE
