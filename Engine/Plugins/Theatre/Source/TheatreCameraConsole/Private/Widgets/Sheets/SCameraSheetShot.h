// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Shot sheet (Viewfinder redesign, Phase 3b): 3 shot-type preset cards + the key-binding table for
// whichever is selected. Backed by CameraShotTypeBindings.h's GetShotTypeDefinitions(), built back
// in Phase 1 -- per the earlier scoping decision, this is UI + state only (State->SelectedShotType),
// no actual gamepad axis rewiring yet.

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "CameraConsoleState.h"

class SCameraSheetShot : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraSheetShot) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState);

private:
	TSharedRef<SWidget> MakeShotCard(const FName& ShotId, const FText& Name, const FText& Description);
	FReply OnShotCardClicked(FName ShotId);
	FSlateColor GetCardTint(FName ShotId) const;
	TSharedRef<SWidget> BuildBindingTable() const;
	/** Toggles BindingId's membership in State->LockedBindings and rebuilds the table so the icon and
	 *  row styling reflect the new state immediately. Persists across shot-type switches (see
	 *  FCameraConsoleState::LockedBindings) -- never called for a row with an empty BindingId
	 *  (Record, the two speed dials), since those don't get a lock icon in the first place. */
	FReply OnToggleBindingLock(FName BindingId) const;

	TSharedPtr<FCameraConsoleState> State;
	/** Swapped via SetContent() when a different shot card is clicked, rather than rebuilding this
	 *  whole sheet -- see OnShotCardClicked. */
	TSharedPtr<class SBox> BindingTableHost;
};
