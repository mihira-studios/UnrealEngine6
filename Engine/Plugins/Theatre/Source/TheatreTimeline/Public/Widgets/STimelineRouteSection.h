// Copyright Mihira Visual Labs Pvt Ltd
// The Route take's main-timeline bar: parity with STimelineGenAnimSection (doc 55 PF2/5.2).

#pragma once

#include "STrackAreaWidget.h"
#include "StructUtils/StructView.h"

class UTheatreRouteTake;

/**
 * The single main-timeline bar for a UTheatreRouteTake. A sibling of STimelineGenAnimSection, NOT a shared base: the two take
 * classes share no state enum, bar struct or range rule, and the GenAnim bar must stay byte-for-byte as it is. Same shape:
 * custom paint, a derived range (never dragged), click = timeline selection, a live progress fill read from the baker at PAINT
 * time.
 *
 * Range: a recorded take spans its RECORDED frames (the bake record's start / end frame - for a Route cache that includes the 5 s
 * of pre-shot frames it stores). A take with no recorded range draws a DASHED placeholder over the shot's own frames
 * [shot start, shot start + shot length), with its state.
 *
 * Badge (first that applies): SIMULATING n% / BAKING n% while the baker runs this take; "Simulated, not recorded" while a kept
 * Play preview of it is showing (UTheatreGenAnimBaker::HasRoutePreview - the choreoGRAPH bar's words); else the take's own badge
 * (UTheatreRouteTake::GetBadgeText: FRESH / STALE / NEVER_BAKED / ... / "BAKE CODE CHANGED" / "SOLVER CHANGED").
 */
class STimelineRouteSection : public STrackAreaWidget
{
public:
	SLATE_BEGIN_ARGS(STimelineRouteSection) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& Args, UTheatreRouteTake* InTake);

	virtual FFrameNumber GetStartFrame() const override;
	virtual FFrameNumber GetEndFrame() const override;
	/** A Route bar's range is derived (the bake record, or the shot for the placeholder) - never dragged. No-op. */
	virtual void SetStartFrame(FFrameNumber StartFrame) const override;

	virtual FReply OnPreviewMouseButtonDown(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

protected:
	bool IsSelected() const;
	/** True while the baker is running THIS take (a bake or a simulate-only Play). Re-checked every paint, never cached. */
	bool IsBakingThisTake() const;
	bool HasLiveSection() const { return WeakTake.IsValid() && Section.IsValid(); }
	/** The take has a recorded frame range (else the bar is the shot-long placeholder). */
	bool IsRecorded() const;

private:
	TWeakObjectPtr<UTheatreRouteTake> WeakTake;

	/** FStructView over the take's own BarSection (address-stable for the take's lifetime): the selection key. */
	FStructView Section;
};
