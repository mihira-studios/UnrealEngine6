// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 14/01/2026

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Widgets/Layout/SScrollBar.h"

/*Widget that represents the timeline. Gives controls to change current playback point, playback start and end ranges*/
class STimeSlider : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_OneParam( FOnRangeChanged, TRange<FFrameNumber> )
	DECLARE_DELEGATE_TwoParams( FOnScrubPositionChanged, FFrameNumber, bool )

	SLATE_BEGIN_ARGS(STimeSlider)
		: _MirrorLabels( false )
		, _AllowZoom (true)
		, _AllowPan (true)
		, _CursorSize(0.f)
		, _ClampRangeHighlightColor(FLinearColor(30.f/255,30.f/255, 30.f/255,1.0f))
		, _ClampRangeHighlightSize(1.0f)
		, _DesiredSize(FVector2f(100.f,22.f))
	{}
		/* If we should mirror the labels on the timeline */
		SLATE_ATTRIBUTE( bool, MirrorLabels )
    
    	/** If we are allowed to zoom */
    	SLATE_ATTRIBUTE(bool, AllowZoom);
	
    	/** If we are allowed to pan */
    	SLATE_ATTRIBUTE(bool, AllowPan);
    
    	/** Cursor range for data like histogram graphs, etc. */
    	SLATE_ATTRIBUTE(float, CursorSize);
	
    	/** Color overlay for active range */
		SLATE_ATTRIBUTE(FLinearColor, ClampRangeHighlightColor);

		/** Size of clamp range overlay 0.0 for none 1.0 for the height of the slider */
		SLATE_ATTRIBUTE(float, ClampRangeHighlightSize);

		/* Widget desired size */
		SLATE_ARGUMENT(FVector2f, DesiredSize);
    
	
		/** Called when the scrub position changes */
		SLATE_EVENT(FOnScrubPositionChanged, OnScrubPositionChanged);
	
		/** Called right before the scrubber begins to move */
		SLATE_EVENT(FSimpleDelegate, OnBeginScrubberMovement);
	
		/** Called right after the scrubber handle is released by the user */
		SLATE_EVENT(FSimpleDelegate, OnEndScrubberMovement);
	
    	/** Called when the view range changes */
    	SLATE_EVENT(FOnRangeChanged, OnViewRangeChanged);

		// Called when playback range is changed
    	SLATE_EVENT(FOnRangeChanged, OnPlaybackRangeChanged);
     
	SLATE_END_ARGS()


	/**
	 * Construct the widget
	 * 
	 * @param InArgs   A declaration from which to construct the widget
	 */
	void Construct( const FArguments& InArgs );
	
	bool IsPanning() { return bPanning; }
	

	struct FScrubberMetrics
	{
		/** The extents of the current frame that the scrubber is on, in pixels */
		TRange<float> FrameExtentsPx;
		/** The pixel range that the scrubber handle (thumb) occupies */
		TRange<float> HandleRangePx;
	};
	
	/** Utility struct for converting between scrub range space and local/absolute screen space */
	struct FScrubRangeToScreen
	{
		FVector2f WidgetSize;
	
		TRange<FFrameNumber> ViewInput;
		FFrameNumber ViewInputRange;
		float PixelsPerInput;
	
		FScrubRangeToScreen(TRange<FFrameNumber> InViewInput, const UE::Slate::FDeprecateVector2DParameter& InWidgetSize )
		{
			WidgetSize = InWidgetSize;
	
			ViewInput = InViewInput;
			ViewInputRange = ViewInput.Size<FFrameNumber>();
			PixelsPerInput = ViewInputRange.Value > 0.0 ? static_cast<float>(static_cast<double>(WidgetSize.X) / ViewInputRange.Value) : 0.f;
		}
	
		/** Local Widget Space -> Curve Input domain. */
		FFrameNumber LocalXToInput(const float ScreenX) const
		{
			const float LocalX = ScreenX;
			return FFrameNumber(static_cast<int>(LocalX/PixelsPerInput)) + ViewInput.GetLowerBoundValue();
		}
	
		/** Curve Input domain -> local Widget Space */
		float InputToLocalX(const FFrameNumber Input) const
		{
			return (Input - ViewInput.GetLowerBoundValue()).Value * PixelsPerInput;
		}
	};

	/**
	 * Paints the playhead - a soft halo behind a crisp core line - between TopY and BottomY in the
	 * given geometry's local space. Static because the ruler draws its own segment and the track
	 * area continues the same line below; both must glow identically.
	 */
	static void DrawPlayhead(
		FSlateWindowElementList& OutDrawElements,
		int32 LayerId,
		const FGeometry& AllottedGeometry,
		float LocalX,
		float TopY,
		float BottomY,
		ESlateDrawEffect DrawEffects);

protected:
	
	struct FDrawTickArgs
    {
    	/** Geometry of the area */
    	FGeometry AllottedGeometry;
    	/** Clipping rect of the area */
    	FSlateRect ClippingRect;
    	/** Color of each major tick */
    	FLinearColor TickColor;
    	/** Color of the short sub-division marks between major ticks */
    	FLinearColor MinorTickColor;
    	/** Color of the time label drawn beside a major tick */
    	FLinearColor LabelColor;
    	/** Offset in Y where to start the tick */
    	float TickOffset;
    	/** Height in of major ticks */
    	float MajorTickHeight;
    	/** Start layer for elements */
    	int32 StartLayer;
    	/** Draw effects to apply */
    	ESlateDrawEffect DrawEffects;
    	/** Whether or not to only draw major ticks */
    	bool bOnlyDrawMajorTicks;
    	/** Whether or not to mirror labels */
    	bool bMirrorLabels;
    };

	// SWidget interface
	virtual FVector2D ComputeDesiredSize(float) const override;
	virtual int32 OnPaint( const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled ) const override;
	virtual FReply OnPreviewMouseButtonDown( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent ) override;
	virtual FReply OnMouseButtonUp( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent ) override;
	virtual FReply OnMouseMove( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent ) override;
	virtual FReply OnMouseWheel( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent ) override;
	
	int32 OnPaintTimeSlider( bool bMirrorLabels, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled ) const;
	
	/**
	 * Draws time tick marks
	 *
	 * @param OutDrawElements	List to add draw elements to
	 * @param RangeToScreen		Time range to screen space converter
	 * @param InArgs			Parameters for drawing the tick lines
	 */
	void DrawTicks( FSlateWindowElementList& OutDrawElements, const FScrubRangeToScreen& RangeToScreen, FDrawTickArgs& InArgs ) const;

	FFrameNumber GetTimeAtCursorPosition(const FGeometry& MyGeometry, FVector2D ScreenSpacePosition) const;
	
	/**
	 * Call this method when the user's interaction has changed the scrub position
	 *
	 * @param NewValue				Value resulting from the user's interaction
	 * @param bIsScrubbing			True if done via scrubbing, false if just releasing scrubbing
	 */
	void CommitScrubPosition( FFrameNumber NewValue, bool bIsScrubbing ) const;

private:
	
	void SetPlaybackRangeStart(FFrameNumber NewStart);
	void SetPlaybackRangeEnd(FFrameNumber NewEnd);

	bool HitTestRangeStart(const FScrubRangeToScreen& RangeToScreen, const TRange<FFrameNumber>& Range, float HitPixel) const;
	bool HitTestRangeEnd(const FScrubRangeToScreen& RangeToScreen, const TRange<FFrameNumber>& Range, float HitPixel) const;
	FScrubberMetrics GetHitTestScrubPixelMetrics(const FScrubRangeToScreen& RangeToScreen) const;
	FScrubberMetrics GetScrubPixelMetrics(FFrameNumber ScrubTime,
															 const FScrubRangeToScreen& RangeToScreen,
															 float DilationPixels) const;
	void SetTimeRange(FFrameNumber NewViewOutputMin, FFrameNumber NewViewOutputMax) const;
	void SetClampRange(FFrameNumber MinValue, FFrameNumber MaxValue) const;

protected:

	TAttribute<double> TimeSnapInterval;
	TAttribute<bool> AllowZoom;
	TAttribute<bool> AllowPan;
	TAttribute<float> CursorSize;
	TAttribute<FLinearColor> ClampRangeHighlightColor;
	TAttribute<float> ClampRangeHighlightSize;
	TAttribute<bool> MirrorLabels;
	
	FOnScrubPositionChanged OnScrubPositionChanged;
	FOnRangeChanged OnViewRangeChanged;
	FOnRangeChanged OnPlaybackRangeChanged;

	/** Rounded pill behind the current-time readout that rides the playhead */
	const FSlateBrush* PlayheadChip;
	/** Brush for drawing cursor background to visualize cursor size */
	const FSlateBrush* CursorBackground;

	/** Mouse down position range */
	TOptional<FVector2D> MouseDownPosition[2];
	
	/** Playback range when the mouse is first pressed down */
	FFrameNumberRange MouseDownPlaybackRange;
	
	/** If we are dragging a scrubber or dragging to set the time range */
	enum DragType
	{
		DRAG_SCRUBBING_TIME,
		DRAG_PLAYBACK_START,
		DRAG_PLAYBACK_END,
		DRAG_NONE
	};
	
	DragType MouseDragType;
	
	/** Total mouse delta during dragging **/
	float DistanceDragged;

	/** If we are currently panning the panel */
	bool bPanning;
	/***/
	TSharedPtr<SScrollBar> Scrollbar;
	FVector2f SoftwareCursorPosition;
	FVector2f DesiredSize;
};
