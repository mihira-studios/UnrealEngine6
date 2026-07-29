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
	SLATE_BEGIN_ARGS(STimelineSection)
		: _Icon(nullptr)
		{}
		/** Leading type icon brush and tint. Same contract as STheatreOutlineRow: the caller
		 *  resolves these from whatever owns the bar (a take); unset Icon collapses the icon slot. */
		SLATE_ARGUMENT(const FSlateBrush*, Icon)
		SLATE_ATTRIBUTE(FSlateColor, IconColor)
	SLATE_END_ARGS()


	void Construct(const FArguments& Args, FStructView Section);

	virtual FFrameNumber GetStartFrame() const override;
	virtual FFrameNumber GetEndFrame() const override;
	virtual void SetStartFrame(FFrameNumber StartFrame) const override;

	virtual FReply OnPreviewMouseButtonDown(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;

protected:;

	FSlateColor GetBackgroundColour() const;

	/** True while this section is in the timeline's selection set. */
	bool IsSelected() const;

	const FSlateBrush* GetRimBrush() const;

protected:

	FStructView Section;

	const FSlateBrush* Icon = nullptr;
	TAttribute<FSlateColor> IconColor;

};