// Copyright Mihira Visual Labs Pvt Ltd
// doc 55 (Phase F) PF2/5.2 - the GenAnimTake timeline bar.

#pragma once

#include "STrackAreaWidget.h"
#include "StructUtils/StructView.h"

class UTheatreGenAnimTake;

/**
 * The single timeline bar for a GenAnimTake (doc 55 PF2). Deliberately NOT STimelineSection:
 * STimelineSection's layout is fixed in its own Construct (STimelineSection.cpp:36-72) and this bar
 * needs custom paint - state hatching, a dashed rim for a predicted range, and a live BAKING progress
 * fill read from the baker at PAINT TIME (PF2b) rather than copied into the projection, so a missed
 * delegate can never leave a stale "BAKING 99%" behind.
 */
class STimelineGenAnimSection : public STrackAreaWidget
{
public:
	SLATE_BEGIN_ARGS(STimelineGenAnimSection) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& Args, UTheatreGenAnimTake* InTake);

	virtual FFrameNumber GetStartFrame() const override;
	virtual FFrameNumber GetEndFrame() const override;
	/** Dragging a GenAnim bar is never allowed - the bar's range is derived (bake record or
	 *  prediction), never authored by dragging it. No-op regardless of what STrackAreaWidget's own
	 *  (already-disabled) drag code would otherwise compute. */
	virtual void SetStartFrame(FFrameNumber StartFrame) const override;

	virtual FReply OnPreviewMouseButtonDown(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

protected:
	/** True while this section's view is in the timeline's selection set (matches
	 *  STimelineSection::IsSelected's own Contains(Section) pattern). */
	bool IsSelected() const;

	/** True while the take this bar belongs to is the one actively baking right now. Re-checked every
	 *  paint (PF2b) - never cached on this widget or on the projection. */
	bool IsBakingThisTake() const;

	/** The take is alive and Section (a view INTO it) is safe to dereference or hand out. */
	bool HasLiveSection() const { return WeakTake.IsValid() && Section.IsValid(); }

private:
	TWeakObjectPtr<UTheatreGenAnimTake> WeakTake;

	/** FStructView over the take's own &BarSection (F-6: address-stable for the take's lifetime) -
	 *  the SAME view used both to read Start/EndFrame here and as the selection key (PF4). */
	FStructView Section;
};
