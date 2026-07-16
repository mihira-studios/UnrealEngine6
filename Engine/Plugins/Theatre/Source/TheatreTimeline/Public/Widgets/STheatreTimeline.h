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

	SLATE_BEGIN_ARGS(STheatreTimeline)
	{}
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
	
};
