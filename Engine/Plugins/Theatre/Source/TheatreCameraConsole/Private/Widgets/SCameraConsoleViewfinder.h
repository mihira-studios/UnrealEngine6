// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Root widget of the redesigned Camera Console ("Theatre Viewfinder Minimal" -- Claude Design
// project "Camera settings UI mockups"). Replaces the old right-docked, 3-tab SCameraConsolePanel
// (now disabled, see that file's #if 0 banner comment) with a full-viewport overlay: mounted via
// ITheatreViewportService::SetDockBlockingOverlay from FTheatreCameraConsoleModule::
// OpenConsoleForCamera/BuildCameraConsolePanel, instead of ITheatreViewportService::
// RegisterDockPanel, since a dock panel can never cover the chip strip/edge regions the way the
// design's full-bleed single-screen HUD requires.
//
// Phases 1-3 complete: frame layer, bottom control stack (all pills incl. the Lens pill), the sheet
// host with all 7 sheets, and the floating Lens scrub bar. Phase 4 adds the bottom timeline bar
// (SCameraConsoleTimelineBar) -- see the approved plan,
// C:\Users\rayang\.claude\plans\warm-sauteeing-book.md. Phase 5 (polish: Finder HUD readout text,
// glass styling pass) is not started.
//
// The bottom timeline bar is deliberately abstract/self-contained (transport controls + its own
// simple scrub lane, per the Viewfinder Minimal design) -- NOT a re-implementation of the real Shot
// Timeline panel (STheatreTimeline/STimelineOutliner), which stays open separately, filtered to
// this console's camera, while the console is active (see TheatreEditor's panel-visibility
// coordination + STimelineOutliner's own console poll). The two are independent: this bar's own
// Record button arms a take exactly like the disabled SCameraConsolePanel's Add-Take -> Controller
// -> Arm Take flow did.

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "CameraConsoleState.h"
#include "Widgets/EConsoleSheet.h"
#include "Widgets/EConsoleLensField.h"
#include "Types/SlateStructs.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class UCineCameraComponent;
class SBox;
class SCameraConsoleControlStack;
class SCameraConsoleSheetHost;
class SCameraConsoleTimelineBar;
class SCameraFinderFrame;
class SCameraLensScrubBar;

class SCameraConsoleViewfinder : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraConsoleViewfinder) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Called by FTheatreCameraConsoleModule::OpenConsoleForCamera every time the console is
	 *  (re)opened -- may be the SAME camera re-focused, or a different one. Same contract the
	 *  disabled SCameraConsolePanel::SetCamera had. */
	void SetCamera(AActor* InCameraActor, const FString& InPrimPath, TSharedRef<FCameraConsoleState> InState);

	/** The USD prim path this console instance is currently bound to -- lets
	 *  FTheatreCameraConsoleModule::GetOpenConsoleCameraPrimPath() answer "which camera is the open
	 *  console operating" without any outliner-side widget reaching into camera-console internals. */
	const FString& GetCameraPrimPath() const { return CameraPrimPath; }

	/** The actor this console instance is currently bound to -- lets
	 *  FTheatreCameraConsoleModule::StartOrStopRecording use the CONSOLE's own camera as the sole
	 *  source of truth (recording is gated to "console must be open" -- see that function), rather
	 *  than trusting whatever actor a caller happens to pass in. */
	AActor* GetCameraActor() const { return CameraActor.Get(); }

	/** The lens field (Focal/Stop/Focus) whose ruler is open, or None. With OpenLensField, lets the
	 *  phone HUD's copy of the lens controls open and close the console's ruler in step. */
	EConsoleLensField GetOpenLensField() const;
	/** Opens Field's ruler (None closes it) -- not a toggle. Closes an open sheet, same as a chip click. */
	void OpenLensField(EConsoleLensField Field);

private:
	/** Exit button (top-right, X icon) -- leaves camera-console mode via
	 *  FTheatreCameraConsoleModule::CloseConsole(), which clears the blocking overlay and lets
	 *  WatchForConsoleClose's existing recording-guarded restore run. */
	FReply OnExitClicked();

	/** Record button -- arms a take exactly like the disabled SCameraConsolePanel's Add-Take ->
	 *  Controller -> Arm Take flow (simplest path: no lock configuration). See the .cpp for why
	 *  there is deliberately no "click again to stop" path yet. */
	FReply OnRecordClicked();

	/** sensorW / sensorH off the bound camera's live UCineCameraComponent::Filmback -- feeds
	 *  SCameraFinderFrame's SensorAspectRatio attribute. Falls back to 16:9 if no camera is bound. */
	float GetSensorAspectRatio() const;
	UCineCameraComponent* GetCineCameraComponent() const;
	bool IsRecordingNow() const;

	/** Phase 5 (Finder HUD readout): SENS/HFOV/DOF/FOCUS/SHOT, computed live off the bound camera's
	 *  UCineCameraComponent (sensor/focal length/aperture/focus distance) and State->SelectedShotType,
	 *  via CameraFinderGeometry's HFOV/DOF math. Empty text (and EVisibility::Collapsed from
	 *  GetFinderHudVisibility) if no camera is bound yet. */
	FText GetFinderHudReadoutText() const;
	/** Gated on both a camera being bound AND the left pill's Finder HUD toggle
	 *  (FCameraConsoleState::bFinderHudEnabled) -- that toggle previously had no reader at all. */
	EVisibility GetFinderHudVisibility() const;

	/** Per explicit user request ("can you make an overlay custom debug"): a plain numeric readout
	 *  of Look Lock's actual live state -- the offset sliders' cm values, the world-space distance
	 *  to the aim point, and current focal length -- as a SCREEN-SPACE Slate overlay rather than a
	 *  3D world-space debug draw. The engine's own bDrawDebugLookAtTrackingPosition box
	 *  (Advanced Settings' "Look-at point" toggle) is drawn AT the aim point, which is exactly where
	 *  the piloted camera is looking -- dead-center in its own frame, likely buried in the subject's
	 *  own mesh, so it proves nothing when viewed through the very camera it's diagnosing. This text
	 *  proves the same numbers directly, independent of camera angle, distance, or occlusion. */
	FText GetLookLockDebugReadoutText() const;
	/** Gated on the SAME Advanced Settings toggle (bDebugLookAtPointEnabled) as the 3D box, plus
	 *  Look Lock actually being on with a valid target -- there's nothing meaningful to print
	 *  otherwise. */
	EVisibility GetLookLockDebugVisibility() const;

	/** How far off the bottom edge the control-stack pills (and, offset further, the sheet host/lens
	 *  scrub bar) sit -- large enough to clear the timeline bar's CURRENT height, which changes when
	 *  its own Hide button collapses it down to just its header. Re-evaluated every layout pass via
	 *  Padding_Lambda, so toggling that Hide button repositions everything above it immediately
	 *  instead of leaving a gap (or an overlap) sized for whichever height was current when this
	 *  overlay was first built. */
	float GetControlStackBottomClearance() const;
	float GetSheetBottomClearance() const;
	/** SOverlay's slot Padding only accepts a plain FMargin or a TAttribute<FMargin> bound via
	 *  CreateSP -- unlike some other slot types in this codebase, it has no _Lambda sugar -- so
	 *  these wrap the two clearance floats above into the FMargin each slot actually binds to. */
	FMargin GetControlStackMargin() const { return FMargin(16.f, 0.f, 16.f, GetControlStackBottomClearance()); }
	FMargin GetSheetMargin() const { return FMargin(16.f, 0.f, 16.f, GetSheetBottomClearance()); }

	/** True for the 3 sheets opened from the LEFT (Format & overlays) pill; false for the 4 opened
	 *  from the RIGHT (Lens, motion & shot) pill -- per explicit user request, the floating sheet now
	 *  sits directly above whichever pill opened it, at that pill's own width, instead of always
	 *  floating bottom-centre. */
	static bool IsLeftSheet(EConsoleSheet Sheet);

	/** SheetHost's own DesiredWidth attribute -- matches the currently-open sheet's own side (left/
	 *  right pill). Bound onto SheetHost itself, NOT onto the wrapping SheetHostBox -- see that box's
	 *  own construction comment for why a WidthOverride placed there is inert. Reactive (bound via
	 *  TAttribute), unlike the HAlign flip below which SBox only exposes as an imperative setter.
	 *  FOptionalSize (not a plain float) since that's SBox::WidthOverride's exact attribute value
	 *  type. */
	FOptionalSize GetSheetHostWidth() const;
	/** LensScrubBar's own DesiredWidth attribute -- always the right pill's width, since the
	 *  Lens-pill fields (Focal/Stop/Focus) only ever open from the right pill. Bound onto
	 *  LensScrubBar itself, not the wrapping SBox -- see GetSheetHostWidth's comment for why. */
	FOptionalSize GetLensScrubBarWidth() const;

	TWeakObjectPtr<AActor> CameraActor;
	FString CameraPrimPath;
	TSharedPtr<FCameraConsoleState> State;

	void OnOpenSheetRequested(EConsoleSheet Sheet);
	/** Mutually exclusive with sheets -- opening a Lens-pill scrub field closes any open sheet, and
	 *  vice versa (OnOpenSheetRequested), since both are mounted in the same bottom slot. */
	void OnOpenLensScrubRequested(EConsoleLensField Field);

	/** Wired to SCameraConsoleControlStack's OnFormatPillCollapsed/OnLensPillCollapsed -- a collapsed
	 *  pill hides the chips that would otherwise let the operator re-tap a sheet/field opener to
	 *  close it, so the floating sheet host / lens scrub bar that pill opened must close itself
	 *  instead of being left stranded on screen with no visible way to dismiss it. */
	void OnFormatPillCollapsed();
	void OnLensPillCollapsed();

	TSharedPtr<SCameraFinderFrame> FinderFrame;
	TSharedPtr<SCameraConsoleControlStack> ControlStack;
	TSharedPtr<SCameraConsoleSheetHost> SheetHost;
	/** Wraps SheetHost so its HAlign (SBox::SetHAlign -- an imperative setter, not an attribute) can
	 *  be flipped left/right in OnOpenSheetRequested to match whichever pill opened the active sheet. */
	TSharedPtr<SBox> SheetHostBox;
	TSharedPtr<SCameraLensScrubBar> LensScrubBar;
	TSharedPtr<SCameraConsoleTimelineBar> TimelineBar;

	/** Per explicit user request ("hide as in remove it - it should not appear at all"): whether the
	 *  WHOLE timeline bar widget is present at all, not just whether its ruler/TAKES rows are
	 *  expanded (SCameraConsoleTimelineBar::IsExpanded/SetExpanded, a separate, narrower concern that
	 *  only matters once the bar is already shown). Set once in SetCamera, the "console is opening
	 *  for this camera" moment: Set Design -> false. Shot Design, no shot loaded -> false. Shot
	 *  Design, shot loaded -> true. Collapsed (not just invisible) via EVisibility::Collapsed, so it
	 *  takes no layout space when absent. */
	bool bTimelineBarShown = false;

	EVisibility GetTimelineBarVisibility() const { return bTimelineBarShown ? EVisibility::Visible : EVisibility::Collapsed; }
};
