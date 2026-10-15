// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Draws the violet "clip" bar under the Camera Console's own TAKES row -- the console bar's
// equivalent of the real Shot Timeline panel's STimelineSection bar (Theatre.Colours.SectionFill
// fill + Theatre.Timeline.Section.Rim rim + take icon + section name), positioned along the SAME
// frame-to-pixel mapping SCameraTimelineScrubLane's ruler uses (UTheatreTimeline::GetViewRange()),
// so the bar lines up under the ruler's numbers exactly as it does in the real panel. Self-contained
// duplicate of STimelineSection's paint, not a reuse of it -- TheatreCameraConsole must never depend
// on TheatreTimeline.

#include "CoreMinimal.h"
#include "Widgets/SLeafWidget.h"
#include "Misc/FrameNumber.h"
#include "Math/Range.h"
#include "Misc/Optional.h"
#include "Widgets/TheatreTimelineBarTypes.h"

class UTheatreTakeBase;
class UTheatreTimeline;

class THEATRECAMERACONSOLE_API SCameraConsoleTakeClipLane : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraConsoleTakeClipLane) {}
		/** The take whose section(s) this bar visualises. Weak: the take is a UObject owned by the
		 *  shot, not by this widget. Nothing is drawn while unset/stale or the take has no sections
		 *  yet (a just-added, not-yet-recorded take). */
		SLATE_ATTRIBUTE(TWeakObjectPtr<UTheatreTakeBase>, Take)
		/** Moment/beat/wait spans drawn over the lane (Blocking). Unset (default) = none. Painted even
		 *  when Take is unset or has no sections. */
		SLATE_ATTRIBUTE(TArray<FTheatreTimelineBarDecoration>, Decorations)
		/** Same meaning as SCameraTimelineScrubLane::PrePostRoll: hatches the roll outside the shot
		 *  range. Unset (default) = no hatch. */
		SLATE_ATTRIBUTE(TOptional<TRange<FFrameNumber>>, PrePostRoll)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	virtual FVector2D ComputeDesiredSize(float) const override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

	static UTheatreTimeline* GetTimeline();

	TAttribute<TWeakObjectPtr<UTheatreTakeBase>> Take;
	TAttribute<TArray<FTheatreTimelineBarDecoration>> Decorations;
	TAttribute<TOptional<TRange<FFrameNumber>>> PrePostRoll;
};
