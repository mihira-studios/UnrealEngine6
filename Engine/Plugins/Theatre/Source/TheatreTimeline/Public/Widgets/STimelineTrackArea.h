// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 21/01/2026

#pragma once

#include "CoreMinimal.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SWidget.h"
#include "Layout/Children.h"
#include "Widgets/SPanel.h"
#include "Widgets/SCompoundWidget.h"

class STimelineOutliner;
class STakeRow;

DECLARE_MULTICAST_DELEGATE_OneParam(FMouseWheelEventDelegate, const FPointerEvent&);

/*
 *Track area handles arranging all take lanes in the timeline. This goes below the Time slider and helps visualise sections on the timeline
 */
class STimelineTrackArea : public SPanel
{
public:
	SLATE_BEGIN_ARGS(STimelineTrackArea){}
	SLATE_END_ARGS()

	STimelineTrackArea();
	
	void Construct(FArguments Args);

	virtual void OnArrangeChildren( const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren ) const override;
	virtual FVector2D ComputeDesiredSize(float) const override;
	virtual FChildren* GetChildren() override { return &Children; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent ) override;
	virtual FReply OnMouseMove( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent ) override;
	virtual FReply OnMouseWheel( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent ) override;
	
	void AddLane(TSharedPtr<STakeRow> InLane);
	void RemoveLane(const TSharedPtr<STakeRow>& InLane);

private:

	class FTrackAreaSlot
	: public TSlotBase<FTrackAreaSlot>, public TAlignmentWidgetSlotMixin<FTrackAreaSlot>
	{
	public:

		/** Construction from a track lane */
		FTrackAreaSlot(const TSharedPtr<STakeRow>& InSlotContent);

		/** The track lane that we represent. */
		TWeakPtr<STakeRow> TakeLane;
	};

	TPanelChildren<FTrackAreaSlot> Children;
	bool bPanning = false;
	float DistanceDragged = 0;
	FVector2D SoftwareCursorPosition;
	
public:
	
	FMouseWheelEventDelegate OnScrolled;
};
