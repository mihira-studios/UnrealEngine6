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

class UTheatreTimeline;
class UTheatreShots;
class UTheatreTakeBase;
class SBox;
class SMenuAnchor;

class SCameraConsoleTimelineBar : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraConsoleTimelineBar) {}
		SLATE_EVENT(FOnClicked, OnRecordClicked)
		SLATE_ATTRIBUTE(bool, bIsRecording)
		/** The USD prim path of the camera this console is bound to -- drives the TAKES row (active
		 *  take lookup, Add Take) and the take/shot breadcrumb. An attribute, not a one-shot
		 *  argument: this widget is built once (BuildCameraConsolePanel's "build once, SetCamera on
		 *  reopen" pattern) and SCameraConsoleViewfinder::SetCamera can rebind it to a different
		 *  camera on every reopen. */
		SLATE_ATTRIBUTE(FString, CameraPrimPath)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Whether the ruler/TAKES rows below the header are currently shown -- read by
	 *  SCameraConsoleViewfinder so the control-stack pills above this bar can reposition themselves
	 *  to sit just above whichever height this bar is currently occupying, instead of leaving a gap
	 *  sized for the (possibly no-longer-current) expanded height. */
	bool IsExpanded() const { return bExpanded; }

	/** Whether the Take sub-row (name + clip bar) is CURRENTLY drawn -- i.e. GetTakeRowVisibility()'s
	 *  real result (bTakeRowExpanded AND an active take exists), not just the raw toggle bool. The
	 *  camera row's own chevron (OnToggleTakeRowClicked) changes this independently of the header's
	 *  overall Hide (bExpanded/IsExpanded), so SCameraConsoleViewfinder needs both to know this bar's
	 *  actual current height. */
	bool IsTakeRowVisible() const { return GetTakeRowVisibility() == EVisibility::Visible; }

private:
	static UTheatreTimeline* GetTimeline();
	UTheatreShots* GetShot() const;
	UTheatreTakeBase* GetActiveTake() const;

	TSharedRef<SWidget> MakeRecordButton();
	TSharedRef<SWidget> MakeShotPill();
	TSharedRef<SWidget> MakeTakeBreadcrumbSegment();
	TSharedRef<SWidget> MakeTimecodeReadout();
	TSharedRef<SWidget> MakeTakesSection();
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

	FReply OnRewindClicked();
	FReply OnPlayPauseClicked();
	FReply OnStopClicked();
	FReply OnToggleExpandedClicked();
	FReply OnSaveClicked();
	/** The camera row's own dropdown chevron -- independent of the header's overall Hide, this just
	 *  hides the Take sub-row (name + clip bar) below it, leaving the ruler and the camera row
	 *  itself in place. */
	FReply OnToggleTakeRowClicked();

	const FSlateBrush* GetPlayPauseIcon() const;
	const FSlateBrush* GetTakeRowToggleIcon() const;
	const FSlateBrush* GetExpandCollapseIcon() const;

	FText GetShotNameText() const;
	FText GetTakeBreadcrumbText() const;
	FText GetCameraDisplayNameText() const;
	FText GetTimecodeText() const;

	EVisibility GetExpandedContentVisibility() const;
	EVisibility GetTakeRowVisibility() const;

	/** Disables every transport control (and dims the ruler/TAKES row) while a take is actively
	 *  being recorded (UTheatreCameraTake::bIsRecording()) -- FCameraCaptureWorker drives this SAME
	 *  UTheatreTimeline instance directly (Play() on start, Stop() on finish) to advance frames
	 *  while capturing, so clicking this bar's own controls or dragging the ruler mid-take would
	 *  desync playback from the in-progress recording without this guard. */
	bool CanInteractWithTransport() const;

	TSharedPtr<SBox> OuterBox;
	TSharedPtr<SMenuAnchor> TakeSheetAnchor;
	bool bExpanded = true;
	bool bTakeRowExpanded = true;

	FOnClicked OnRecordClicked;
	TAttribute<bool> bIsRecording;
	TAttribute<FString> CameraPrimPath;
};
