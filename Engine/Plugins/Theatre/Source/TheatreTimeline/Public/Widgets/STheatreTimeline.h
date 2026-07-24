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

	/** How far the MediaControls slot floats above Timeline's own top edge (Slate units).
	 *  Shared with TheatreEditor.cpp's MakeTimelineDockDesc, which reports it as extra
	 *  overflow so the chip dock reserves space for it above the bottom lane too. */
	static constexpr float MediaControlsTopOverflow = 64.f;

	/** Negative left offset applied to the MediaControls slot to cancel out the 8px inset
	 *  STheatreChipDock::WrapPanelForDisplay adds around Timeline's content when bWrapInStrip
	 *  is set, so MediaControls lines up with the outer card edge (matching Outliner) instead
	 *  of Timeline's own inset content origin. */
	static constexpr float MediaControlsLeftInsetOffset = -8.f;

	SLATE_BEGIN_ARGS(STheatreTimeline)
	{}
		// Floats above the Shot View header's top-left corner, pinned to Timeline's own bounds
		// (so it tracks Timeline's collapsed/expanded height) instead of the window's. Content
		// is supplied by the caller so this module has no dependency on whatever it is
		// (currently STheatreMediaPanel, owned by the TheatreEditor module).
		SLATE_NAMED_SLOT(FArguments, MediaControls)
	SLATE_END_ARGS()
	
	void Construct(const FArguments& InArgs);
	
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
	TSharedPtr<SWidget> MediaControls;
	
};
