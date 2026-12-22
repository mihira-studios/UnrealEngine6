// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Bottom timeline bar for the Camera Console. Rebuilt (per explicit user request, then re-styled to
// match a follow-up reference screenshot of just the header) to match the real Shot Timeline
// panel's look -- a header (transport cluster, "sh001 / Take01" pill breadcrumb, timecode readout)
// over a numbered frame ruler and a "TAKES" row showing the bound camera + its active take's clip
// bar -- while staying fully self-contained: TheatreCameraConsole must never depend on
// TheatreTimeline (see that module's own Build.cs comment), so STimeSlider/STimelineOutliner/
// STakeRow/STimelineSection can't be reused directly. Every data source used here (UTheatreTimeline,
// UTheatreShots, UTheatreTakeBase) lives in the Theatre module, already a public dependency, so this
// re-derives the same look from that same data instead of duplicating the real panel's state.
//
// Shared chrome IS reused where it already lives in TheatreSlateStyle (not TheatreTimeline):
// STheatreHeader, STheatreOutlineRow, STheatreSubHeaderStrip -- the very same atoms STheatreTimeline
// itself is built from. The header's shot/take breadcrumb is NOT STheatreBreadcrumb -- that widget
// always draws a back-chevron + parent label, which the reference header doesn't have -- so it's a
// small bespoke pill built directly in MakeShotPill/the header's take segment.

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Framework/SlateDelegates.h"
#include "Templates/SubclassOf.h"
#include "UObject/WeakObjectPtr.h"
#include "Misc/FrameNumber.h"
#include "Math/Range.h"
#include "Containers/Array.h"
#include "Misc/Optional.h"
#include "TimelineObjects/TheatreTakeBase.h"
#include "Widgets/TheatreTimelineBarTypes.h"

class UTheatreTimeline;
class UTheatreShots;
class SBox;
class SMenuAnchor;

class THEATRECAMERACONSOLE_API SCameraConsoleTimelineBar : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraConsoleTimelineBar)
		: _AddTakeClass(nullptr)
		, _bIsCamera(true)
		, _bShowTakeCrumb(true)
	{}
		SLATE_EVENT(FOnClicked, OnRecordClicked)
		SLATE_ATTRIBUTE(bool, bIsRecording)
		/** The USD prim path whose active take drives the header crumb, the take sheet, Add Take and
		 *  (until U1b) the single TAKES row. Camera Console passes its bound camera. An attribute, not
		 *  a one-shot argument: this widget is built once (BuildCameraConsolePanel's "build once,
		 *  SetCamera on reopen" pattern) and SCameraConsoleViewfinder::SetCamera can rebind it to a
		 *  different camera on every reopen. (Was CameraPrimPath; doc 66 §9A.4.) */
		SLATE_ATTRIBUTE(FString, CrumbPrimPath)
		/** Rows of the TAKES section, one painted row per entry (multi-row stack, scroll cap
		 *  TheatreTimelineBar::MaxVisibleRows). Unset or empty = the single camera row from CrumbPrimPath. */
		SLATE_ATTRIBUTE(TArray<FTheatreTimelineBarRow>, Rows)
		/** Doc 92 P2: what Play does when the timeline is NOT playing. Unbound (default) = UTheatreTimeline::Play(), today.
		 *  Pause while playing is never routed here. Blocking binds it to "simulate the dirty take, then play". */
		SLATE_EVENT(FOnClicked, OnPlayClicked)
		/** Take class created by the take sheet's Add Take "Controller" button. Null (default) = UTheatreCameraTake. The
		 *  "VCam" button always creates a UTheatreVCamTake. */
		SLATE_ARGUMENT(TSubclassOf<UTheatreTakeBase>, AddTakeClass)
		/** Passed as bIsCamera to UTheatreShots::AddTakeForPrim. Default true (camera take). */
		SLATE_ARGUMENT(bool, bIsCamera)
		/** Whether the header shows the "/ Take" crumb and its take sheet. Default true (Camera Console). Blocking passes false:
		 *  it sets no CrumbPrimPath (its rows are per cast member and the tray switches takes), so the sheet would have no prim. */
		SLATE_ARGUMENT(bool, bShowTakeCrumb)
		/** When set and true, transport/ruler/TAKES are disabled. Unset (default) = the Camera Console's
		 *  own rule: locked while a camera/VCam take records or counts down. Record stays live. */
		SLATE_ATTRIBUTE(bool, bTransportLocked)
		/** Optional bake range [first - pre-roll, last + post-roll] for the pre/post-roll hatch. STORED
		 *  ONLY in U1a (U1b paints it). Unset = no hatch (today). */
		SLATE_ATTRIBUTE(TOptional<TRange<FFrameNumber>>, PrePostRoll)
		/** Whether the header Save button is enabled. Unset = enabled (today). */
		SLATE_ATTRIBUTE(bool, SaveEnabled)
		/** Doc 92 P3: a line of status in the header (e.g. "Simulating manny1 (2 of 3) - 41% - Esc to cancel"). Unset / empty = nothing
		 *  is drawn (the Camera Console, today). */
		SLATE_ATTRIBUTE(FText, StatusText)
		/** Doc 92 P3: a progress bar beside StatusText, 0..1. Unset = no bar. Only drawn while StatusText is non-empty. */
		SLATE_ATTRIBUTE(TOptional<float>, Progress)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Whether the ruler/TAKES rows below the header are currently shown -- read by
	 *  SCameraConsoleViewfinder so the control-stack pills above this bar can reposition themselves
	 *  to sit just above whichever height this bar is currently occupying, instead of leaving a gap
	 *  sized for the (possibly no-longer-current) expanded height. */
	bool IsExpanded() const { return bExpanded; }

	/** Per explicit user request: sets the ruler/TAKES rows' shown/hidden state -- called from
	 *  SCameraConsoleViewfinder::SetCamera (the "console is (re)opening for this camera" moment, per
	 *  this class's own "build once, SetCamera on reopen" header comment) with a value computed from
	 *  how the console was entered: Set Design -> hidden; Shot Design with no shot loaded -> hidden;
	 *  Shot Design with a shot loaded -> shown. A one-shot reset of the initial state each time the
	 *  console opens, not a live binding -- the operator's own Hide/Show toggle still works normally
	 *  afterward for the rest of that session. */
	void SetExpanded(bool bInExpanded) { bExpanded = bInExpanded; }

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	static UTheatreTimeline* GetTimeline();
	UTheatreShots* GetShot() const;
	UTheatreTakeBase* GetActiveTake() const;

	TSharedRef<SWidget> MakeRecordButton();
	TSharedRef<SWidget> MakeShotPill();
	TSharedRef<SWidget> MakeTakeBreadcrumbSegment();
	TSharedRef<SWidget> MakeTimecodeReadout();
	TSharedRef<SWidget> MakeTakesSection();
	/** One TAKES row (label cell 30% + clip lane 70%). bMultiRow=false builds today's single camera row
	 *  unchanged; true fixes the row height (so the scroll cap is exact) and honours bSelected. */
	TSharedRef<SWidget> MakeTakeRow(int32 RowIndex, bool bMultiRow);
	/** (Re)fills RowsHost for the current row count. */
	void RebuildRows();
	int32 GetDesiredRowCount() const;
	/** Rows[Index].PrimPath, or CrumbPrimPath while Rows is empty. */
	FString GetRowPrimPath(int32 Index) const;
	UTheatreTakeBase* GetActiveTakeForPrim(const FString& PrimPath) const;
	/** The take row Index draws: Rows[Index].Take when set (doc 92 P1, even if null), else GetActiveTakeForPrim. */
	UTheatreTakeBase* GetRowTake(int32 Index) const;
	FText GetRowLabelText(int32 Index) const;
	FText GetPrimDisplayNameText(const FString& PrimPath) const;
	/** Bespoke reactive Hide/Show toggle, NOT STheatreHeader's own built-in Hide button --
	 *  HideLabel/HideIcon are fixed SLATE_ARGUMENTs on that shared widget (every other consumer's
	 *  Hide always reads "Hide", since it collapses into a drawer chip rather than toggling back via
	 *  the same button), so it could never flip to "Show" once clicked. This one can. */
	TSharedRef<SWidget> MakeHideShowToggle();

	/** Popup content for TakeSheetAnchor -- lists every take UTheatreShots::GetTakesForCamera has for
	 *  this console's camera; clicking one activates it (UTheatreShots::ActivateTakeForPrim), which
	 *  updates this bar's own breadcrumb AND the real Shot Timeline panel's header breadcrumb/take
	 *  dropdown, since both just poll the SAME UTheatreShots object. */
	TSharedRef<SWidget> MakeTakeSheetContent();
	FReply OnTakeBreadcrumbClicked();
	FReply OnTakeRowSelected(TWeakObjectPtr<UTheatreTakeBase> Take);

	/** Per explicit user request: Add Take/Delete Take, directly inside the take-sheet dropdown
	 *  rather than only on the real Shot Timeline panel's own outliner row. Add creates a Controller
	 *  take (UTheatreCameraTake, gamepad) or -- by later request -- a VCam take (UTheatreVCamTake,
	 *  phone); the two camera take types this console records. Both close and
	 *  reopen TakeSheetAnchor afterward (RefreshTakeSheet) to force MakeTakeSheetContent to rebuild
	 *  against the shot's now-changed take list -- the dropdown has no list-view binding to refresh
	 *  in place, since it's plain Slate rebuilt fresh each time the anchor opens. */
	FReply OnAddTakeClicked(bool bVCam);
	FReply OnDeleteTakeClicked(TWeakObjectPtr<UTheatreTakeBase> Take);
	void RefreshTakeSheet();

	FReply OnRewindClicked();
	FReply OnPlayPauseClicked();
	FReply OnStopClicked();
	FReply OnToggleExpandedClicked();
	FReply OnSaveClicked();

	const FSlateBrush* GetPlayPauseIcon() const;
	const FSlateBrush* GetExpandCollapseIcon() const;

	FText GetShotNameText() const;
	FText GetTakeBreadcrumbText() const;
	FText GetCameraDisplayNameText() const;
	FText GetTimecodeText() const;

	EVisibility GetExpandedContentVisibility() const;

	/** Disables every transport control (and dims the ruler/TAKES row) while a take is actively
	 *  being recorded (UTheatreCameraTake::bIsRecording()) -- FCameraCaptureWorker drives this SAME
	 *  UTheatreTimeline instance directly (Play() on start, Stop() on finish) to advance frames
	 *  while capturing, so clicking this bar's own controls or dragging the ruler mid-take would
	 *  desync playback from the in-progress recording without this guard. */
	bool CanInteractWithTransport() const;

	TSharedPtr<SBox> OuterBox;
	/** Holds the TAKES rows; content swapped by RebuildRows when the row count changes. */
	TSharedPtr<SBox> RowsHost;
	int32 BuiltRowCount = -1;
	TSharedPtr<SMenuAnchor> TakeSheetAnchor;
	bool bExpanded = true;

	FOnClicked OnRecordClicked;
	FOnClicked OnPlayClicked;
	TAttribute<bool> bIsRecording;
	TAttribute<FString> CrumbPrimPath;

	// Doc 66 §9A.4 seam.
	TAttribute<TArray<FTheatreTimelineBarRow>> Rows;
	TSubclassOf<UTheatreTakeBase> AddTakeClass;
	bool bIsCamera = true;
	TAttribute<bool> bTransportLocked;
	TAttribute<TOptional<TRange<FFrameNumber>>> PrePostRoll;
	TAttribute<bool> SaveEnabled;
	TAttribute<FText> StatusText;
	TAttribute<TOptional<float>> Progress;
};
