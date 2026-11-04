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
		/** Fired when the left (Format & overlays) / right (Lens, motion & shot) pill is collapsed
		 *  via its own leading/trailing toggle button -- lets SCameraConsoleViewfinder close whatever
		 *  floating sheet/scrub field that pill opened, since a collapsed pill's chips (the only way
		 *  to CLOSE a sheet by re-tapping its opener) are no longer on screen to do it. Not fired on
		 *  expand -- a sheet can only ever be opened while its pill is already expanded. */
		SLATE_EVENT(FSimpleDelegate, OnFormatPillCollapsed)
		SLATE_EVENT(FSimpleDelegate, OnLensPillCollapsed)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState);

	/** Re-binds to a different (or the same, freshly reselected) camera's state -- re-syncs each
	 *  toggle's visual state via STheatreIconToggleButton::SetToggled rather than rebuilding the
	 *  widget tree, since bIsToggled is a construction-time-only argument on that widget (see
	 *  MakeLeftPill's comment) and would not otherwise reflect a returning camera's remembered
	 *  toggle values. Called from SCameraConsoleViewfinder::SetCamera. */
	void SetState(TSharedRef<FCameraConsoleState> InState);

	/** Keeps the toggles showing State every frame: State also changes after SetState -- the camera's stored console
	 *  settings are read in a moment later by the persistence tick, and the phone HUD has the same toggles -- and a
	 *  toggle left showing ON over an OFF value makes the first click do nothing visible. */
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	/** Live on-screen width of the left (Format & overlays) / right (Lens, motion & shot) pill --
	 *  read via CachedGeometry, since both pills' widths change with collapse state and content
	 *  (chip text length). Lets SCameraConsoleViewfinder size the floating sheet host / lens scrub
	 *  bar to match whichever pill opened them, per explicit user request ("match the width of the
	 *  menu bar"). Returns 0 before the first paint (harmless transient -- SBox::WidthOverride simply
	 *  falls back to its content's own desired size for that one frame). */
	float GetLeftPillWidth() const { return LeftPillWidget.IsValid() ? LeftPillWidget->GetCachedGeometry().GetLocalSize().X : 0.f; }
	float GetRightPillWidth() const { return RightPillWidget.IsValid() ? RightPillWidget->GetCachedGeometry().GetLocalSize().X : 0.f; }

	/** Live on-screen height of the left/right pill -- same CachedGeometry read as the width getters
	 *  above, used by SCameraConsoleViewfinder::GetSheetBottomClearance so the floating sheet/scrub
	 *  bar sits a small, fixed gap above the pill's ACTUAL height rather than a guessed constant. */
	float GetLeftPillHeight() const { return LeftPillWidget.IsValid() ? LeftPillWidget->GetCachedGeometry().GetLocalSize().Y : 0.f; }
	float GetRightPillHeight() const { return RightPillWidget.IsValid() ? RightPillWidget->GetCachedGeometry().GetLocalSize().Y : 0.f; }

private:
	void SyncTogglesFromState();
	TSharedRef<SWidget> MakeLeftPill();
	TSharedRef<SWidget> MakeRightPill();
	FText GetBodySensorChipText() const;
	FText GetAspectChipText() const;
	FText GetShotChipText() const;
	/** Per explicit user request: the selected shot type's icon (FShotTypeDefinition::IconStyleKey),
	 *  shown in the Shot chip INSTEAD OF GetShotChipText's label. Never null in practice -- every
	 *  registered shot type has an IconStyleKey -- but resolves to nullptr harmlessly (falls back to
	 *  the text label) if a future entry ever forgets to set one. */
	const FSlateBrush* GetShotChipIcon() const;
	/** Per explicit user request: "Mode: M" / "Mode: T" reflecting State->FocusMode, replacing the
	 *  static "Mode" label the chip used to show unconditionally. */
	FText GetModeChipText() const;

	TSharedPtr<FCameraConsoleState> State;
	FOnOpenConsoleSheetRequested OnOpenSheetRequested;
	FOnOpenLensScrubRequested OnOpenScrubRequested;
	FSimpleDelegate OnFormatPillCollapsed;
	FSimpleDelegate OnLensPillCollapsed;

	TSharedPtr<STheatreIconToggleButton> ActionSafeToggle;
	TSharedPtr<STheatreIconToggleButton> TitleSafeToggle;
	TSharedPtr<STheatreIconToggleButton> LetterboxToggle;
	/** Per explicit user request: sits next to LetterboxToggle. Unlike Letterbox (which drives the
	 *  REAL UCineCameraComponent::bConstrainAspectRatio), this only flips FCameraConsoleState::
	 *  bAspectRatioFill, a plain generic MakeToggle -- SCameraFinderFrame reads it live to draw a
	 *  translucent fill over the area outside the ACTIVE delivery-aspect outline. */
	TSharedPtr<STheatreIconToggleButton> AspectFillToggle;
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
