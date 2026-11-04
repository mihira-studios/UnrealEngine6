// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Reusable drag-scrub row (Viewfinder redesign, Phase 3b): label + a draggable value box + minus/
// plus steppers. Used 6x in the Direction sheet (Pan/Tilt/Roll/Dolly/Truck/Pedestal) and, in a later
// phase, by the Focal/Stop/Focus lens-chip scrub-strip -- same drag math, different presentation
// context (inline row here; a floating panel there), so this widget models the ROW layout/
// interaction and a later pass can wrap it differently for the floating case rather than forking it.
//
// Drag math matches the design spec: pointer-move delta in pixels maps to value at
// (Max-Min)/320 per px, clamped to [Min,Max]; values with StepSize < 1 round to 1 decimal, others
// round to the nearest integer. Steppers apply exactly one StepSize per click.
//
// KNOWN SIMPLIFICATION: the whole row (not just the value box) captures the drag, so dragging from
// over the label text also scrubs the value -- the design's own spec only makes the value box
// draggable. Accepted for now: low risk (this sheet has no other clickable content sharing the row
// besides the steppers, which consume their own clicks first), avoids a nested custom hit-region.

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

DECLARE_DELEGATE_OneParam(FOnScrubValueChanged, float);

class SCameraScrubStrip : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraScrubStrip)
		: _MinValue(0.f)
		, _MaxValue(1.f)
		, _StepSize(1.f)
		, _StepperMultiplier(1.f)
		{
		}
		SLATE_ARGUMENT(FText, Label)
		/** Short axis tag shown between the label and the value box, e.g. "Rot Z". Optional. */
		SLATE_ARGUMENT(FText, AxisTag)
		/** Appended after the formatted numeric value, e.g. "°" or " m". Optional. */
		SLATE_ARGUMENT(FText, Suffix)
		/** Attributes (not construction-time-only) so a range can shrink/grow live without rebuilding
		 *  this widget -- e.g. SCameraSheetDirection's rows re-read Advanced Settings' Axis Limits
		 *  every time, even though this widget itself is constructed once per camera bind. Plain float
		 *  literals still work unchanged (TAttribute has an implicit value constructor). */
		SLATE_ATTRIBUTE(float, MinValue)
		SLATE_ATTRIBUTE(float, MaxValue)
		SLATE_ARGUMENT(float, StepSize)
		/** Stepper buttons apply StepSize * StepperMultiplier per click (design: 5x for Focus). */
		SLATE_ARGUMENT(float, StepperMultiplier)
		SLATE_ATTRIBUTE(float, Value)
		SLATE_EVENT(FOnScrubValueChanged, OnValueChanged)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

private:
	float RoundToStep(float InValue) const;
	void CommitValue(float NewValue);
	FReply OnDecrementClicked();
	FReply OnIncrementClicked();
	FText GetFormattedValue() const;

	FText Label;
	FText AxisTag;
	FText Suffix;
	TAttribute<float> MinValue;
	TAttribute<float> MaxValue;
	float StepSize = 1.f;
	float StepperMultiplier = 1.f;
	TAttribute<float> Value;
	FOnScrubValueChanged OnValueChanged;

	bool bDragging = false;
	/** The drag's unrounded value: a mouse move is often worth less than one rounding step, so stepping from the
	 *  rounded Value each move would round straight back and a slow drag would never move. */
	float DragValue = 0.f;
};
