// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 28/01/2026

#pragma once

#include "Widgets/Views/STreeView.h"

class UTheatreScene;
class UTheatreTakeBase;
class STimelineTrackArea;

/*
 *Outliner that shows a row for shots in the scene view
 */
class STimelineSceneOutliner : public SCompoundWidget
{
public:
	
	SLATE_BEGIN_ARGS(STimelineSceneOutliner){}

	SLATE_END_ARGS()

	void Construct(FArguments Args, const TSharedPtr<STimelineTrackArea>& TrackArea);

protected:

	TWeakObjectPtr<UTheatreScene> Scene;
	TSharedPtr<STimelineTrackArea> TrackArea;
	
};
