// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Bottom control stack for the redesigned Camera Console (Viewfinder redesign). PHASE 3 adds the
// Body & Sensor chip, Aspect chip, and turns "Guides" from Phase 2's placeholder (which toggled
// Thirds directly) into a proper sheet opener -- all three now request a sheet via
// OnOpenSheetRequested rather than owning any sheet UI themselves (that lives in
// SCameraConsoleSheetHost, mounted as a sibling overlay by SCameraConsoleViewfinder). Phase 3b adds
// the right-side Mode/Direction/Shot/gear sheet openers. The Lens pill (Focal/Stop/Focus chips)
// is now mounted in front of Mode/Direction -- see SCameraLensPill. Clicking a chip requests
// OnOpenScrubRequested, forwarded up to SCameraConsoleViewfinder, which opens the shared floating
// SCameraLensScrubBar (mounted in the same slot as the sheet host, not owned by this widget). The
// bottom timeline bar is still a later phase -- this widget grows in place rather than being
// replaced. NO Record button of its own any more -- that moved to SCameraConsoleTimelineBar
// (right next to Stop, matching the design's current layout); SCameraConsoleViewfinder wires that
// one directly instead.

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "CameraConsoleState.h"
#include "Framework/SlateDelegates.h"
#include "Widgets/EConsoleSheet.h"
#include "Widgets/SCameraLensPill.h"

class STheatreIconToggleButton;

DECLARE_DELEGATE_OneParam(FOnOpenConsoleSheetRequested, EConsoleSheet);

class SCameraConsoleControlStack : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraConsoleControlStack) {}
		SLATE_EVENT(FOnOpenConsoleSheetRequested, OnOpenSheetRequested)
		SLATE_EVENT(FOnOpenLensScrubRequested, OnOpenScrubRequested)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState);

	/** Re-binds to a different (or the same, freshly reselected) camera's state -- re-syncs each
	 *  toggle's visual state via STheatreIconToggleButton::SetToggled rather than rebuilding the
	 *  widget tree, since bIsToggled is a construction-time-only argument on that widget (see
	 *  MakeLeftPill's comment) and would not otherwise reflect a returning camera's remembered
	 *  toggle values. Called from SCameraConsoleViewfinder::SetCamera. */
	void SetState(TSharedRef<FCameraConsoleState> InState);

	/** Live on-screen width of the left (Format & overlays) / right (Lens, motion & shot) pill --
	 *  read via CachedGeometry, since both pills' widths change with collapse state and content
	 *  (chip text length). Lets SCameraConsoleViewfinder size the floating sheet host / lens scrub
	 *  bar to match whichever pill opened them, per explicit user request ("match the width of the
	 *  menu bar"). Returns 0 before the first paint (harmless transient -- SBox::WidthOverride simply
	 *  falls back to its content's own desired size for that one frame). */
	float GetLeftPillWidth() const { return LeftPillWidget.IsValid() ? LeftPillWidget->GetCachedGeometry().GetLocalSize().X : 0.f; }
	float GetRightPillWidth() const { return RightPillWidget.IsValid() ? RightPillWidget->GetCachedGeometry().GetLocalSize().X : 0.f; }

private:
	TSharedRef<SWidget> MakeLeftPill();
	TSharedRef<SWidget> MakeRightPill();
	FText GetBodySensorChipText() const;
	FText GetAspectChipText() const;
	FText GetShotChipText() const;

	TSharedPtr<FCameraConsoleState> State;
	FOnOpenConsoleSheetRequested OnOpenSheetRequested;
	FOnOpenLensScrubRequested OnOpenScrubRequested;

	TSharedPtr<STheatreIconToggleButton> ActionSafeToggle;
	TSharedPtr<STheatreIconToggleButton> TitleSafeToggle;
	TSharedPtr<STheatreIconToggleButton> LetterboxToggle;
	TSharedPtr<STheatreIconToggleButton> FinderHudToggle;

	TSharedPtr<SCameraLensPill> LensPill;

	/** The two pills themselves -- held so GetLeftPillWidth/GetRightPillWidth can measure them. */
	TSharedPtr<SWidget> LeftPillWidget;
	TSharedPtr<SWidget> RightPillWidget;

	/** Collapse state for the left (Format & overlays) and right (Lens, motion & shot) panels --
	 *  matches the design's own exp.format/exp.lens toggles exactly. Each panel's own leading/
	 *  trailing toggle button stays visible regardless; only the REST of that panel's content
	 *  collapses (contributing zero desired size, so the panel's glass background shrinks to hug
	 *  just the toggle button -- same fix as SCameraConsoleTimelineBar's collapse). */
	bool bFormatExpanded = true;
	bool bLensExpanded = true;
};
