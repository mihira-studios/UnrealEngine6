// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 28/01/2026

#pragma once
#include "Widgets/SCompoundWidget.h"

/*
 *The base class for all widgets that go in the track area. This handles drag drop for all track area widgets
 */
class STrackAreaWidget : public SCompoundWidget
{
public:

	virtual FFrameNumber GetStartFrame() const = 0;
	virtual FFrameNumber GetEndFrame() const = 0;
	virtual FFrameNumber GetSectionLength() const;
	virtual void SetStartFrame(FFrameNumber StartFrame) const = 0;
	
	virtual FReply OnPreviewMouseButtonDown( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent ) override;
	virtual FReply OnMouseButtonUp( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent ) override;
	virtual FReply OnMouseMove( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent ) override;

protected:

	/** Bar fill shared by every kind of section bar: the neutral section surface, blended toward
	 *  the accent while selected. Type colour lives in the bar's icon, not its fill. */
	static FSlateColor GetSectionFillColour(bool bSelected);

	/** Matching edge for the fill above; brighter while selected. */
	static const FSlateBrush* GetSectionRimBrush(bool bSelected);

		
	bool bIsDraggingMouse = false;
	float DistanceDragged = 0.0f;
	FVector2D MouseDownPosition[2];
	FFrameNumber DragStartFrame;
	
};
