// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 28/01/2026

#pragma once

#include "STrackAreaWidget.h"

class UTheatreShots;

/*
 *A widget that represents the Shot in the track area in the scene view
 */
class STimelineShotSection : public STrackAreaWidget
{
public:
	SLATE_BEGIN_ARGS(STimelineShotSection){}
		SLATE_ARGUMENT(FFrameNumber, Start)
		SLATE_ARGUMENT(FFrameNumber, End)

	SLATE_END_ARGS()

	void Construct(FArguments Args, UTheatreShots* Shot);

	virtual FFrameNumber GetStartFrame() const override { return StartFrame; }
	virtual FFrameNumber GetEndFrame() const override { return EndFrame; }
	virtual void SetStartFrame(FFrameNumber InFrame) const override {}

	virtual FReply OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnPreviewMouseButtonDown(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;

protected:

	FSlateColor GetBackgroundColour() const;

	/** True while this shot is the timeline's selected shot. */
	bool IsSelected() const;

	const FSlateBrush* GetRimBrush() const;

private:
	FFrameNumber StartFrame = 1;
	FFrameNumber EndFrame = 100;

	TWeakObjectPtr<UTheatreShots> WeakShot;

};