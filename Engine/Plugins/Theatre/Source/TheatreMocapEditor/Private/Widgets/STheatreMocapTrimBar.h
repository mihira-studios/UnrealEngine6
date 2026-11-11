// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SLeafWidget.h"

DECLARE_DELEGATE_OneParam(FOnMocapTimeChanged, double /*Seconds*/);

/**
 * The Video step's in / out strip (canvas A2): the whole video as a strip, the parts outside in / out dimmed, a violet
 * handle at each end, a white playhead and second ticks under it. Drag a handle to trim, anywhere else to scrub.
 * Review uses it without handles (scrub only, over the solved part).
 */
class STheatreMocapTrimBar : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreMocapTrimBar)
		: _bShowHandles(true)
		, _MinLength(0.2)
	{}
		/** Start of the strip, seconds (0 for the whole video; Review: the in point). */
		SLATE_ATTRIBUTE(double, RangeStart)
		/** End of the strip, seconds. */
		SLATE_ATTRIBUTE(double, RangeEnd)
		SLATE_ATTRIBUTE(double, InTime)
		SLATE_ATTRIBUTE(double, OutTime)
		SLATE_ATTRIBUTE(double, Playhead)
		SLATE_ARGUMENT(bool, bShowHandles)
		/** The shortest selection a handle drag allows, seconds. */
		SLATE_ARGUMENT(double, MinLength)
		SLATE_EVENT(FOnMocapTimeChanged, OnInChanged)
		SLATE_EVENT(FOnMocapTimeChanged, OnOutChanged)
		SLATE_EVENT(FOnMocapTimeChanged, OnScrub)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(200.f, 74.f); }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FCursorReply OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const override;

private:
	enum class EDrag : uint8 { None, In, Out, Scrub };

	static constexpr float StripHeight = 56.f;
	static constexpr float HandleWidth = 10.f;

	double XToTime(const FGeometry& Geometry, float LocalX) const;
	float TimeToX(const FGeometry& Geometry, double Seconds) const;
	EDrag HitTest(const FGeometry& Geometry, float LocalX) const;
	void ApplyDrag(const FGeometry& Geometry, float LocalX);

	TAttribute<double> RangeStart;
	TAttribute<double> RangeEnd;
	TAttribute<double> InTime;
	TAttribute<double> OutTime;
	TAttribute<double> Playhead;
	bool bShowHandles = true;
	double MinLength = 0.2;
	FOnMocapTimeChanged OnInChanged;
	FOnMocapTimeChanged OnOutChanged;
	FOnMocapTimeChanged OnScrub;
	EDrag Drag = EDrag::None;
};
