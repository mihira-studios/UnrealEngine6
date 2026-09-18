// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Delivery Aspect sheet (Viewfinder redesign, Phase 3) -- a NEW concept, nothing like it existed in
// the disabled SCameraConsolePanel. Multi-select from the 7 presets in CameraFinderGeometry; the
// last-tapped selection becomes "active" (amber outline in SCameraFinderFrame), others stay
// "selected" (violet outline). Untapping the active one falls back to the last remaining selection,
// matching the design's toggleAspect() behavior exactly.

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "CameraConsoleState.h"

class SCameraSheetDeliveryAspect : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraSheetDeliveryAspect) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState);

private:
	TSharedRef<SWidget> MakeAspectChip(EDeliveryAspectPreset Preset);
	FReply OnChipClicked(EDeliveryAspectPreset Preset);
	FSlateColor GetChipTint(EDeliveryAspectPreset Preset) const;

	/** Toggles Preset in/out of State->SelectedDeliveryAspects and updates ActiveDeliveryAspectIndex
	 *  (see this class's banner comment). */
	void ToggleAspect(EDeliveryAspectPreset Preset);

	TSharedPtr<FCameraConsoleState> State;
};
