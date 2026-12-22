// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 28/01/2026

#pragma once

#include "STrackAreaWidget.h"

class UTheatreShots;
class SMenuAnchor;

/** A shot block being dragged: the frame under its centre, and whether it was just released. */
DECLARE_DELEGATE_ThreeParams(FOnShotDragged, UTheatreShots* /*Shot*/, FFrameNumber /*CentreFrame*/, bool /*bDropped*/);
DECLARE_DELEGATE_OneParam(FOnShotDragCancelled, UTheatreShots* /*Shot*/);
/** Move the shot by Delta places in the sequence (-1 earlier, +1 later). */
DECLARE_DELEGATE_TwoParams(FOnShotMoveRequested, UTheatreShots* /*Shot*/, int32 /*Delta*/);
DECLARE_DELEGATE_OneParam(FOnShotDeleteRequested, UTheatreShots* /*Shot*/);
DECLARE_DELEGATE_OneParam(FOnShotDuplicateRequested, UTheatreShots* /*Shot*/);
DECLARE_DELEGATE_OneParam(FOnShotRenameRequested, UTheatreShots* /*Shot*/);
/** Split the shot at the timeline's playhead. */
DECLARE_DELEGATE_OneParam(FOnShotSplitRequested, UTheatreShots* /*Shot*/);
/** The shot block's end edge was dragged and released: the shot's new length in frames. */
DECLARE_DELEGATE_TwoParams(FOnShotResized, UTheatreShots* /*Shot*/, int32 /*NewFrameCount*/);

/*
 *A widget that represents the Shot in the track area in the scene view
 */
class STimelineShotSection : public STrackAreaWidget
{
public:
	SLATE_BEGIN_ARGS(STimelineShotSection)
		: _bCanMoveEarlier(false)
		, _bCanMoveLater(false)
		{}
		SLATE_ARGUMENT(FFrameNumber, Start)
		SLATE_ARGUMENT(FFrameNumber, End)
		SLATE_ARGUMENT(bool, bCanMoveEarlier)
		SLATE_ARGUMENT(bool, bCanMoveLater)
		SLATE_EVENT(FOnShotDragged, OnDragged)
		SLATE_EVENT(FOnShotDragCancelled, OnDragCancelled)
		SLATE_EVENT(FOnShotMoveRequested, OnMoveRequested)
		SLATE_EVENT(FOnShotDeleteRequested, OnDeleteRequested)
		SLATE_EVENT(FOnShotDuplicateRequested, OnDuplicateRequested)
		SLATE_EVENT(FOnShotRenameRequested, OnRenameRequested)
		SLATE_EVENT(FOnShotSplitRequested, OnSplitRequested)
		SLATE_EVENT(FOnShotResized, OnResized)
	SLATE_END_ARGS()

	void Construct(FArguments Args, UTheatreShots* Shot);
	virtual ~STimelineShotSection() override;

	/** Offset by the drag, so the row lays the block out under the cursor while it is moved or resized. */
	virtual FFrameNumber GetStartFrame() const override { return StartFrame + DragOffset; }
	virtual FFrameNumber GetEndFrame() const override { return EndFrame + DragOffset + ResizeOffset; }
	virtual void SetStartFrame(FFrameNumber InFrame) const override {}

	virtual FReply OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnPreviewMouseButtonDown(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
	virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;
	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;
	virtual FCursorReply OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const override;

	/** Glows while the end edge is under the cursor (the resize cursor is showing) and while it is dragged. */
	virtual bool ShowsHalo() const override;
	/** The block's extent before the resize drag, while one is under way. */
	virtual TOptional<TRange<FFrameNumber>> GetGhostRange() const override;
	/** The frames the saved clip playlist has nothing for (scene draft): past the saved length, or all of a new shot. */
	virtual TOptional<TRange<FFrameNumber>> GetPendingRange() const override;

	virtual bool OpenContextMenu(const FVector2D& ScreenPosition) override;

	/** The bar, then film perforations along its top and bottom edge (Theatre.Timeline.Reel.*). */
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

protected:

	FSlateColor GetBackgroundColour() const;

	/** True while this shot is the timeline's selected shot. */
	bool IsSelected() const;

	const FSlateBrush* GetRimBrush() const;

	/** Hover details: the shot's length, its own and scene frame ranges, its camera and any unapplied length change.
	 *  The block is rebuilt after every scene edit, so it is built once. */
	TSharedPtr<IToolTip> MakeShotToolTip() const;

	/** ShotToolTip, or none while the block's context menu is open. */
	TSharedPtr<IToolTip> GetShotToolTip() const;

	TSharedPtr<IToolTip> ShotToolTip;

private:
	/** True when ScreenPosition is in the grab zone at the block's end edge. Only the end edge resizes: a resize only
	 *  ever changes the shot's end frame. */
	bool IsOverEndEdge(const FGeometry& MyGeometry, const FVector2D& ScreenPosition) const;

	/** The shot's length in frames once the resize drag is released. */
	int32 GetResizedFrameCount() const;

	/** Pills naming this shot's unapplied scene edits (New, Copy, Split, Resized, Moved); empty when it has none. */
	TSharedRef<SWidget> MakeDraftBadges() const;

	/** Frame under the cursor, measured in the row this block is laid out in. */
	TOptional<FFrameNumber> FrameUnderCursor(const FVector2D& ScreenPosition) const;

	FFrameNumber GetCentreFrame() const;

	void EndDrag(bool bCancelled);

	TSharedRef<SWidget> MakeContextMenu();

	/** The shot's first scene frame, and the frame after its last (the block covers its last frame fully). */
	FFrameNumber StartFrame = 1;
	FFrameNumber EndFrame = 100;

	TWeakObjectPtr<UTheatreShots> WeakShot;

	bool bCanMoveEarlier = false;
	bool bCanMoveLater = false;
	FOnShotDragged OnDragged;
	FOnShotDragCancelled OnDragCancelled;
	FOnShotMoveRequested OnMoveRequested;
	FOnShotDeleteRequested OnDeleteRequested;
	FOnShotDuplicateRequested OnDuplicateRequested;
	FOnShotRenameRequested OnRenameRequested;
	FOnShotSplitRequested OnSplitRequested;
	FOnShotResized OnResized;

	/** Frames the block is shifted by while dragged; zero otherwise. */
	FFrameNumber DragOffset = 0;
	FFrameNumber DragAnchorFrame = 0;

	/** The current press grabbed the end edge, so a drag resizes instead of moving. */
	bool bResizePress = false;
	/** Frames the end edge is shifted by while resized; zero otherwise. */
	FFrameNumber ResizeOffset = 0;
	/** The frame the viewport is showing for the resize drag, so it is only re-posed when the edge crosses a frame. */
	TOptional<FFrameNumber> PreviewedFrame;
	/** The cursor is over the end edge's grab zone with no button held. */
	bool bHoveringEndEdge = false;

	TSharedPtr<SMenuAnchor> ContextMenuAnchor;
	/** Where the context menu opens, in this widget's local space. */
	FVector2D ContextMenuPosition = FVector2D::ZeroVector;

};
