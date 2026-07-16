// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 21/01/2026

#pragma once

#include "STrackAreaWidget.h"
#include "StructUtils/StructView.h"

struct FTheatreSectionBase;

/*
 *Widget to represent a section of a take in the track atrea
 */
class STimelineSection : public STrackAreaWidget
{
public:
	SLATE_BEGIN_ARGS(STimelineSection){}
	SLATE_END_ARGS()

	
	void Construct(const FArguments& Args, FStructView Section);
	
	virtual FFrameNumber GetStartFrame() const override;
	virtual FFrameNumber GetEndFrame() const override;
	virtual void SetStartFrame(FFrameNumber StartFrame) const override;

	virtual FReply OnPreviewMouseButtonDown(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
	
protected:;
	
	FSlateColor GetBackgroundColour() const;
	
protected:

	FStructView Section;

};
