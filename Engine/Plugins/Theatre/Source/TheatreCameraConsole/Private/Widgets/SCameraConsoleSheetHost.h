// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Exclusive-open host for the Camera Console's sheets (Viewfinder redesign, Phase 3). Owns shared
// sheet chrome (title, hint, close button) and a switcher over the individual sheet widgets so
// "opening one sheet closes any other" is enforced in exactly one place, per the design spec.

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "CameraConsoleState.h"
#include "Widgets/EConsoleSheet.h"

class SWidgetSwitcher;

class SCameraConsoleSheetHost : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraConsoleSheetHost) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState);

	/** Opens Sheet, closing whatever else was open; re-requesting the already-open sheet closes it
	 *  instead (matches the design's "tapping the same opener again closes it"). */
	void ToggleSheet(EConsoleSheet Sheet);
	void CloseSheet();
	EConsoleSheet GetActiveSheet() const { return ActiveSheet; }

	/** Re-binds to a different (or freshly reselected) camera's state. Rebuilds every sheet from
	 *  scratch against the new state and closes whatever was open -- simpler and safer than adding a
	 *  SetState() to each individual sheet widget, several of which (Body & Sensor's search filter,
	 *  for one) hold internal UI state that shouldn't carry over to a different camera anyway. */
	void SetState(TSharedRef<FCameraConsoleState> InState);

private:
	TSharedRef<SWidget> BuildContent();
	FReply OnCloseClicked();
	FText GetTitle() const;
	FText GetHint() const;

	EConsoleSheet ActiveSheet = EConsoleSheet::None;
	TSharedPtr<FCameraConsoleState> State;
	TSharedPtr<SWidgetSwitcher> Switcher;
};
