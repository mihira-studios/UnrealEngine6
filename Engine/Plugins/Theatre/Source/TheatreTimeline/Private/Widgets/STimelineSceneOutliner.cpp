// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 28/01/2026

#include "Widgets/STimelineSceneOutliner.h"

#include "Widgets/STakeRow.h"
#include "Widgets/Layout/SScrollBox.h"

void STimelineSceneOutliner::Construct(FArguments Args, const TSharedPtr<STimelineTrackArea>& InTrackArea)
{
	TrackArea = InTrackArea;
	
	ChildSlot
	[
		SNew(SScrollBox)
		+SScrollBox::Slot()
		.Padding(2, 5)
		[
			SNew(SOutlinerShotsRow, InTrackArea)		//Just one row for all shots right now
		]
	];
}
