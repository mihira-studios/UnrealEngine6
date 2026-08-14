// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Styling/SlateTypes.h"
#include "FTheatreAppStyle.h"

class SSlider;

/**
 * Labelled drag slider with a live, independently-editable numeric readout: a top row of
 * [Label ... value box], and a track/fill/thumb control below it -- the shape the reference
 * artifact's `Sld` component uses (ImaginariumCamera-ViewRig.jsx), adapted so the value stays
 * editable (a bare slider with no way to type an exact number would be a regression from what
 * STheatreNumericBox<float> already offered).
 *
 * Internally an engine SSlider (drag/keyboard/controller mechanics) layered over an SProgressBar
 * (the fill visual) -- SSlider alone only paints ONE flat-coloured bar spanning the whole track
 * (see SSlider::OnPaint in Slate); it has no notion of "filled up to the thumb" vs "unfilled past
 * it". STheatreSlider sets the SSlider's own bar fully transparent and lets the SProgressBar
 * underneath (styled "Theatre.Slider.Track") supply the filled segment, so the composite reads as
 * an actual track+fill+thumb slider rather than SSlider's bare single-tone bar. See
 * STheatreSlider.cpp for the composition and FTheatreAppStyle.cpp for the registered
 * "Theatre.Slider" / "Theatre.Slider.Track" styles.
 *
 * Fixed to float (not templated like STheatreNumericBox) -- every current caller (Camera Console's
 * Pose X/Y/Z/Pitch/Yaw/Roll, Lens Focal/Focus/Sensor Shift H/V) is float. Template it later if an
 * int32 caller shows up.
 *
 * NOTE on range: unlike STheatreNumericBox (which can be left unbounded), a slider needs a fixed
 * MinValue/MaxValue to position the thumb -- callers must pick one. See SCameraConsolePanel.cpp's
 * call sites for the specific ranges chosen and their rationale (some of these, e.g. camera
 * position, are genuine judgment calls with no existing precedent in this codebase or the engine's
 * own CineCameraComponent/CineCameraSettings metadata -- disclosed there, not invented silently).
 */
class THEATRESLATESTYLE_API STheatreSlider : public SCompoundWidget
{
public:
	/** Matches STheatreNumericBox<float>::FOnValueChanged's shape exactly (float, fires continuously
	 *  while dragging) so callers swap the widget without touching their handler signatures. */
	DECLARE_DELEGATE_OneParam(FOnValueChanged, float);

	SLATE_BEGIN_ARGS(STheatreSlider)
		: _Label(FText::GetEmpty())
		, _MinValue(0.f)
		, _MaxValue(1.f)
		, _StepSize(1.f)
		, _Width(220.f)
		, _ValueBoxWidth(64.f)
		, _InSliderColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
		{
		}
		SLATE_ARGUMENT(FText, Label)
		SLATE_ATTRIBUTE(float, Value)
		/** Lower bound of the drag range (inclusive). Attribute, not a one-shot argument: a caller
		 *  whose value can be re-centered live (e.g. a position slider tracking a moving actor) needs
		 *  this re-evaluated every layout pass, the same live-query idiom used everywhere else in this
		 *  codebase, not snapshotted once at construction. */
		SLATE_ATTRIBUTE(float, MinValue)
		/** Upper bound of the drag range (inclusive). See MinValue. */
		SLATE_ATTRIBUTE(float, MaxValue)
		/** Keyboard/controller nav increment. Has NO effect on mouse-drag precision -- dragging is
		 *  continuous, matching STheatreNumericBox's own unrestricted typed entry. */
		SLATE_ARGUMENT(float, StepSize)
		/** Overall widget width (label row + track row both fill this). */
		SLATE_ARGUMENT(float, Width)
		/** Width of the inline editable-value box next to the label. */
		SLATE_ARGUMENT(float, ValueBoxWidth)
		/** The Slider Color */
		SLATE_ARGUMENT(FLinearColor, InSliderColor)
		SLATE_EVENT(FOnValueChanged, OnValueChanged)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	/** Normalized [0,1] fill fraction fed to the SProgressBar; MinValue==MaxValue degenerates to 0
	 *  rather than dividing by zero. */
	TOptional<float> GetFillFraction() const;

	// SSlider's own MinValue/MaxValue are plain SLATE_ARGUMENT floats (Slate/Public/Widgets/Input/
	// SSlider.h), not attributes -- there is no way to bind them live through its FArguments. Its
	// public SetMinAndMaxValues(float, float) is the only live-update path, so this widget ticks and
	// pushes the (possibly re-centering) attribute values onto the inner SSlider every frame instead.
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	TSharedPtr<SSlider> InnerSlider;

	TAttribute<float> Value;
	FOnValueChanged OnValueChanged;
	TAttribute<float> MinValue;
	TAttribute<float> MaxValue;
	FLinearColor SliderColor;
};
