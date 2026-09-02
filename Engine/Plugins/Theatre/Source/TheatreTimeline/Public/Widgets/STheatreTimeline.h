// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 14/01/2026

#pragma once

#include "Widgets/SCompoundWidget.h"

class UTheatreShots;
class STimelineOutliner;


/*
 *The timeline bar drawn on top of the track area that provides a reference for frame numbers in the timeline
 */
class THEATRETIMELINE_API STheatreTimeline : public SCompoundWidget
{
public:

	// NOTE: the Media Panel (playback controls) is NOT part of this widget. It used to be passed in as
	// a MediaControls named slot and drawn as an overlay above this widget's top edge, which meant
	// collapsing the Timeline drawer unmounted the controls along with it. It is now a sibling viewport
	// overlay owned by FTheatreEditorModule (see MountMediaPanelOverlay), anchored one chrome gap above
	// whichever bottom-edge occupant is showing. The band it needs above this panel is derived from
	// STheatreMediaPanel::PanelHeight, so there is no size contract to keep in sync here.

	SLATE_BEGIN_ARGS(STheatreTimeline)
	{}
	SLATE_END_ARGS()
	
	void Construct(const FArguments& InArgs);
	void ExitToSceneView();
	
protected:
	
	FText GetTimeText() const;
	TOptional<int> GetPlaybackStartFrameNumber() const;
	TOptional<int> GetPlaybackEndFrameNumber() const;
	
	FReply FilterCameras();
	FReply FilterActors();
	
	FReply OnSceneButtonClicked();
	FReply OnRewindButtonClicked();
	FReply OnStopButtonClicked();
	FReply OnPlayButtonClicked();
	FReply OnSaveButtonClicked();
	FReply OnRefreshButtonClicked();

	/**
	 * Collapses the chip-dock drawer panel this widget is registered as, via the
	 * ITheatreViewportService bus. Bound to the header's "Hide" button in BOTH the scene-view and
	 * shot-view layouts, and it is the only pointer-driven way back to the collapsed state while the
	 * panel is open (its drawer tab is hidden then - see FTheatreDockPanelDesc::bHideChipWhenOpen).
	 * The panel Id is hardcoded rather than referencing FTheatreEditorModule's descriptor to avoid a
	 * TheatreTimeline -> TheatreEditor module dependency (TheatreEditor already depends on
	 * TheatreTimeline, so the reverse would be circular).
	 */
	FReply OnHideClicked();
	
	TSharedRef<SWidget> MakePlaybackControlsWidget();

	FSlateColor GetActorFilterBackgroundColour() const;
	FSlateColor GetCameraFilterBackgroundColour() const;
	
	void BuildWidget();
	
	void OpenShot(UTheatreShots* Shot);
	
	void PrimSelectionChanged(const FString& NewPrimSelection);
	
protected:
	
	bool bIsInShotMode = false;
	TSharedPtr<STimelineOutliner> Outliner;
	FString CurrentPrim;

};
