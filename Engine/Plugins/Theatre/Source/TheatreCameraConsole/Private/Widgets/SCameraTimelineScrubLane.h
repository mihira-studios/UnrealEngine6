// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Numbered frame ruler for the Camera Console's own bottom timeline bar. Rebuilt (per explicit user
// request) to match the real Shot Timeline panel's STimeSlider look -- major/minor ticks, 4-digit
// frame labels, Playback Range start/end markers, and the current-frame playhead (glow + core line
// + readout chip) -- while staying fully self-contained: TheatreCameraConsole must never depend on
// TheatreTimeline, so STimeSlider itself can't be reused. This duplicates STimeSlider's tick-spacing
// and playhead-glow painting (a deliberate, disclosed duplication, not a re-derivation of new
// behaviour), reading/writing UTheatreTimeline directly -- the SAME "poll every paint, no delegate
// subscription" pattern STimeSlider/STheatreMediaPanel already use, since UTheatreTimeline lives in
// the Theatre module (already a public dependency).
//
// No pan/zoom (the console doesn't need it, unlike the real ruler): the visible span is always
// whatever UTheatreTimeline::GetViewRange() currently is; dragging anywhere on the ruler scrubs,
// clamped to [StartFrame, EndFrame] same as STimeSlider::GetTimeAtCursorPosition.

#include "CoreMinimal.h"
#include "Widgets/SLeafWidget.h"

class UTheatreTimeline;

class SCameraTimelineScrubLane : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraTimelineScrubLane) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

private:
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float) const override;

	static UTheatreTimeline* GetTimeline();
	void ScrubToLocalX(const FGeometry& MyGeometry, float LocalX, bool bIsScrubbing) const;

	bool bDragging = false;
};
