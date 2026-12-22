// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 28/01/2026

#include "Widgets/STimelineSceneOutliner.h"

#include "Widgets/STakeRow.h"
#include "Widgets/SBoxPanel.h"

void STimelineSceneOutliner::Construct(FArguments Args, const TSharedPtr<STimelineTrackArea>& InTrackArea)
{
	TrackArea = InTrackArea;
	
	ChildSlot
	[
		SNew(SVerticalBox)
		+SVerticalBox::Slot()
		.AutoHeight()
		// More room below the shots than above: it takes the height the slimmer ruler band gives up.
		.Padding(FMargin(2.f, 5.f, 2.f, 11.f))
		[
			SNew(SOutlinerShotsRow, InTrackArea)		//The scene view has one row: every shot of the scene
		]
	];
}
