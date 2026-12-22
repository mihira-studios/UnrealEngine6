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

	/** Keeps the Local Movement toggle showing State (the gamepad Share button flips it too). */
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	TSharedPtr<class STheatreIconToggleButton> LocalMovementToggle;
	TSharedRef<SWidget> MakeShotCard(const FName& ShotId, const FText& Name, const FText& Description, FName IconStyleKey);
	FReply OnShotCardClicked(FName ShotId);
	FSlateColor GetCardTint(FName ShotId) const;
	TSharedRef<SWidget> BuildBindingTable() const;
	/** Toggles BindingId's membership in State->LockedBindings and rebuilds the table so the icon and
	 *  row styling reflect the new state immediately. Persists across shot-type switches (see
	 *  FCameraConsoleState::LockedBindings) -- never called for a row with an empty BindingId
	 *  (Record, the two speed dials), since those don't get a lock icon in the first place. */
	FReply OnToggleBindingLock(FName BindingId) const;

	// --- Camera Shake (per explicit user request, moved here from the Mode sheet -- "under shot
	// type", below the key-bindings table) -- deliberately INDEPENDENT of which shot type/preset is
	// selected above it: a stylistic layer applied on top of whatever else the camera is doing, not
	// a shot-type-specific behavior. See FCameraLiveOperationContext::ApplyCameraShake for the
	// actual application. ---
	TSharedRef<SWidget> MakeShakePresetChip(const FText& Label, FName PresetId);
	FReply OnShakePresetClicked(FName PresetId);
	FSlateColor GetShakePresetTint(FName PresetId) const;
	void OnShakeEnabledToggled(bool bNewValue);

	// --- Smooth Input (per explicit user request, moved here from Advanced Settings -- below Shake)
	// -- global gamepad-stick dampening, independent of shot type/Manual-Tracking. Each axis group's
	// revert button resets ONLY its own damping-sensitivity slider back to the 6.f default (matches
	// FCameraConsoleState::TranslationDampingSpeed/RotationDampingSpeed's own default), not the
	// enable toggle -- same "revert the dial, not the on/off" precedent as the Look Lock offset
	// revert button in SCameraSheetFocus. ---
	FReply OnRevertTranslationDampingClicked();
	FReply OnRevertRotationDampingClicked();
	/** Same "revert the dial, not the on/off" shape as the two above, for Smooth Focus's own
	 *  FocusDampingSpeed slider (added inline with its toggle per a later explicit user request). */
	FReply OnRevertFocusDampingClicked();

	TSharedPtr<FCameraConsoleState> State;
	/** Swapped via SetContent() when a different shot card is clicked, rather than rebuilding this
	 *  whole sheet -- see OnShotCardClicked. */
	TSharedPtr<class SBox> BindingTableHost;
};
