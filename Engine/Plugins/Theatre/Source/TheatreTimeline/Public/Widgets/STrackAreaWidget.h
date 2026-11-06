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

	/**
	 * Right-click without a pan over this widget. The track area owns the right mouse button (it pans the view), so it
	 * routes the click here rather than the widget seeing it. Return true if a menu was opened.
	 */
	virtual bool OpenContextMenu(const FVector2D& ScreenPosition) { return false; }

	/** True while the row should trace this widget's outline with a glowing halo (e.g. it is about to be resized). */
	virtual bool ShowsHalo() const { return false; }

	/** Frame range the row outlines faintly behind a drag that is changing this widget's extent; unset otherwise. */
	virtual TOptional<TRange<FFrameNumber>> GetGhostRange() const { return {}; }

	/** Frame range the row shades because it can't be shown yet; unset when there is none. */
	virtual TOptional<TRange<FFrameNumber>> GetPendingRange() const { return {}; }
	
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
