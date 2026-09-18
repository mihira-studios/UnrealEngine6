// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Lens pill (Viewfinder redesign): the design's Focal/Stop/Focus chip group. Each chip just shows
// the live value (via CameraConsoleCameraAccess.h's shared Get*/IsLensFocusTracking helpers) and,
// on click, asks OnOpenScrubRequested to open that field in the floating SCameraLensScrubBar --
// the actual drag/step editing lives there (matching the design's own ruler-style scrub bar, which
// is centred at the bottom of the screen in the SAME slot as the sheet host, not a small popup
// anchored under the chip -- see SCameraConsoleViewfinder's mounting of both).
//
// Has no border/background of its own: it's a fragment mounted INSIDE
// SCameraConsoleControlStack's single combined right-hand panel (Lens chips + Mode + Direction +
// Shot + Advanced gear, all one glass panel with tight 2px gaps), matching the left pill's own
// "one panel for the whole group" look rather than a separate bordered pill per chip cluster.
//
// The Focus chip shows "TRACKING" instead of a distance whenever the live camera's
// FocusSettings.FocusMethod is already Tracking -- SCameraSheetFocus's Focus Lock owns focus
// distance in that mode; manually scrubbing it would just be overwritten next frame.

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "CameraConsoleState.h"
#include "Widgets/EConsoleLensField.h"

DECLARE_DELEGATE_OneParam(FOnOpenLensScrubRequested, EConsoleLensField);

class SCameraLensPill : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraLensPill) {}
		SLATE_EVENT(FOnOpenLensScrubRequested, OnOpenScrubRequested)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState);

	/** Re-binds to a different (or the same, freshly reselected) camera's state -- see
	 *  SCameraConsoleControlStack::SetState's comment for why this exists instead of a rebuild. */
	void SetState(TSharedRef<FCameraConsoleState> InState);

private:
	FText GetFocalChipText() const;
	FText GetStopChipText() const;
	FText GetFocusChipText() const;

	TSharedPtr<FCameraConsoleState> State;
	FOnOpenLensScrubRequested OnOpenScrubRequested;
};
