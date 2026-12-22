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

class UTheatreScene;
class UTheatreShots;
class STrackAreaWidget;
class UTheatreTakeBase;
class STimelineSection;
class STimelineTrackArea;
class SOutlinerTakeRow;

/*
 *This widget is the track row drawn on the track area for each row on the outliner.
 *This is a generic widget that can hold sections within. It is upto the outliner row widgets to decide what sections are added.
 */
class STakeRow : public SPanel
{
public:
	SLATE_BEGIN_ARGS(STakeRow){}
	SLATE_END_ARGS()

	STakeRow();
	virtual ~STakeRow() override;
	
	void Construct(FArguments Args, const TSharedPtr<SWidget>& OutlinerRow);

	virtual void OnArrangeChildren( const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren ) const override;
	virtual FVector2D ComputeDesiredSize(float) const override;
	virtual FChildren* GetChildren() override { return &Children; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

	float GetVerticalPosition() const;

	void AddSection(TSharedRef<STrackAreaWidget> Section);
	void RemoveSection(const TSharedRef<STrackAreaWidget>& Section);
	void ClearAllSections();

	/** The topmost visible section under ScreenPosition, if any. */
	TSharedPtr<STrackAreaWidget> FindSectionAt(const FVector2D& ScreenPosition) const;

	/** Draw a vertical drop line at Frame (e.g. while dragging a section); unset hides it. */
	void SetInsertionMarker(TOptional<FFrameNumber> Frame) { InsertionMarker = Frame; }
	
private:

	/*Slot class*/
	struct FSlot : public TSlotBase<FSlot>
	{
		FSlot(const TSharedPtr<STrackAreaWidget>& Widget);
		virtual ~FSlot() override;

		TSharedRef<STrackAreaWidget> Widget;
	};

	/** All the widgets in the panel */
	TPanelChildren<FSlot> Children;

	TWeakPtr<SWidget> OutlinerRow;
	mutable bool bWasRecentlyDrawn = false;
	TOptional<FFrameNumber> InsertionMarker;
	
};

/*
 *Outliner row drawn for each take in a prim
 */
class SOutlinerTakeRow : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SOutlinerTakeRow){}
		SLATE_ARGUMENT(FSimpleDelegate, OnTakeDeleted)
	SLATE_END_ARGS()

	virtual ~SOutlinerTakeRow() override;
	void Construct(FArguments Args, UTheatreTakeBase* Take, TSharedPtr<STimelineTrackArea> TrackArea);
	
	TSharedPtr<STakeRow> GetTakeRow();

	UTheatreTakeBase* GetTakeObject() const { return WeakTake.Get(); }

protected:
	
	FReply DeleteTake();
	FSimpleDelegate OnTakeDeleted;
	
	const FSlateBrush* GetActiveIcon() const;
	FReply ActivateTake() const;
	
	FReply AddSection() const;
	
protected:

	TWeakObjectPtr<UTheatreTakeBase> WeakTake;
	
private:
	
	TSharedPtr<STakeRow> TakeRow;
	
};

/**
 * The Outliner row drawn in the scene view that adds shots to the track area
 */
class SOutlinerShotsRow : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SOutlinerShotsRow){}
	SLATE_END_ARGS()

	virtual ~SOutlinerShotsRow() override;
	void Construct(FArguments Args, TSharedPtr<STimelineTrackArea> TrackArea);

	TSharedPtr<STakeRow> GetTakeRow();

	UTheatreScene* GetSceneObject() const { return WeakScene.Get(); }
	
	void RefreshRow();

protected:

	FReply AddShot();

	/** A shot block is being dragged (bDropped false) or was released (true) with its centre at CentreFrame. */
	void OnShotDragged(UTheatreShots* Shot, FFrameNumber CentreFrame, bool bDropped);
	void OnShotDragCancelled(UTheatreShots* Shot);
	void OnShotMoveRequested(UTheatreShots* Shot, int32 Delta);

	/** Ask for confirmation, then delete the shot (files, asset, playlist entry); a failure is reported as a toast. */
	void OnShotDeleteRequested(UTheatreShots* Shot);

	/** Duplicate the shot right after itself; a failure is reported as a toast. */
	void OnShotDuplicateRequested(UTheatreShots* Shot);

	/** Open the rename dialog for the shot; the rename is a scene-draft edit. */
	void OnShotRenameRequested(UTheatreShots* Shot);

	/** Split the shot at the playhead in the scene draft; a failure is reported as a toast. */
	void OnShotSplitRequested(UTheatreShots* Shot);

	/** Give the shot its new length; a failure is reported as a toast. */
	void OnShotResized(UTheatreShots* Shot, int32 NewFrameCount);

	void ShowFailureToast(const FText& Message) const;

	/**
	 * Where Shot would land if dropped with its centre at CentreFrame: its index in the sequence once moved, counted
	 * among the other shots. OutMarkerFrame is the boundary to draw the drop line on.
	 */
	int32 GetDropIndex(const UTheatreShots* Shot, FFrameNumber CentreFrame, FFrameNumber& OutMarkerFrame) const;

	/** Move Shot to NewIndex in the sequence, rebuild the playlist, and redraw; a failure is reported as a toast. */
	void MoveShotTo(UTheatreShots* Shot, int32 NewIndex);

protected:

	TWeakObjectPtr<UTheatreScene> WeakScene;

private:

	/** A shot block as last laid out by RefreshRow, in sequence order. */
	struct FDrawnShot
	{
		TWeakObjectPtr<UTheatreShots> Shot;
		FFrameNumber Start;
		/** The frame after the shot's last: where the next block starts. */
		FFrameNumber End;
	};
	TArray<FDrawnShot> DrawnShots;

	FDelegateHandle SceneDraftChangedHandle;

	TSharedPtr<STakeRow> TakeRow;

};