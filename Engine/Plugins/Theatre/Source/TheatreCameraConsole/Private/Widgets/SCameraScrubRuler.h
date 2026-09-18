// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Pure-painter ruler-tick strip for SCameraLensScrubBar, matching the Claude Design's own
// "measuring tape" scrub bar exactly (evenly spaced ticks scrolling under a fixed centre needle,
// a taller/brighter major tick every 5th one). ScrollOffsetPx is a raw, UNCLAMPED accumulation of
// drag pixels (distinct from the bar's actual clamped/stepped value) purely so the tick pattern
// visually scrolls in lockstep with the pointer -- same "pure painter, no state of its own beyond
// what it's told to draw" idiom as SCameraFinderFrame.

#include "CoreMinimal.h"
#include "Widgets/SLeafWidget.h"

class SCameraScrubRuler : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraScrubRuler)
		: _ScrollOffsetPx(0.f)
		{
		}
		SLATE_ATTRIBUTE(float, ScrollOffsetPx)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }

	TAttribute<float> ScrollOffsetPx;
};
