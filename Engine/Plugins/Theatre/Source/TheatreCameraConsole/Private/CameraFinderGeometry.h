// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Pure fit/aspect math shared by the Camera Console viewfinder's frame layer (SCameraFinderFrame)
// and, in later phases, the Delivery Aspect sheet's preview thumbnails and the tracking reticle --
// one implementation of "fit a box of a given aspect ratio inside another box, centered" and "four
// corner L-tick line segments" rather than duplicating the math at each draw site. No Slate types
// beyond FBox2D/FVector2D, so this has no widget dependency and is trivially testable in isolation.

#include "CoreMinimal.h"
#include "Math/Box2D.h"
#include "CameraConsoleState.h"

namespace CameraFinderGeometry
{
	/** W:H ratio for one of the 7 Delivery Aspect presets (Viewfinder redesign). */
	float GetDeliveryAspectRatio(EDeliveryAspectPreset Preset);

	/** Display name ("2.39:1") and one-line use-case blurb ("Anamorphic scope") for the Delivery
	 *  Aspect sheet's chips, matching the design's ASPECTS table. */
	FText GetDeliveryAspectLabel(EDeliveryAspectPreset Preset);
	FText GetDeliveryAspectUseCase(EDeliveryAspectPreset Preset);

	/** All 7 presets, in the design's own display order. */
	const TArray<EDeliveryAspectPreset>& GetAllDeliveryAspectPresets();

	/** Fits a box of AspectW:AspectH aspect ratio inside OuterBox, centered, sized by whichever
	 *  dimension constrains it (matches the design spec's "letterboxed by whichever dimension is
	 *  constraining" fit): AspectW/AspectH >= OuterBox's own aspect ratio -> fits to OuterBox's full
	 *  width; otherwise fits to its full height. Degenerates to OuterBox itself if AspectH <= 0. */
	FBox2D FitAspectBoxInside(const FBox2D& OuterBox, float AspectW, float AspectH);

	/** InnerBox inset by InsetFraction of OuterBox's own width/height on each side -- e.g. 0.05 for a
	 *  5% action-safe inset. Shared by the Action/Title safe-area draws (each just a different
	 *  InsetFraction of the sensor frame box). */
	FBox2D ComputeInsetBox(const FBox2D& OuterBox, float InsetFraction);

	/** Appends the 4 corner "L" ticks of Box (top-left, top-right, bottom-left, bottom-right) as
	 *  8 two-point line segments (one pair of points per segment: a horizontal arm and a vertical
	 *  arm per corner), each TickLength long, to OutSegments. Shared by the sensor frame, and, in
	 *  later phases, each delivery-aspect outline and the tracking reticle -- draw each appended
	 *  pair with a separate FSlateDrawElement::MakeLines call (2 points each) so the ticks render as
	 *  8 disconnected segments, not one connected outline. */
	void AppendCornerTickLines(const FBox2D& Box, float TickLength, TArray<TPair<FVector2D, FVector2D>>& OutSegments);

	/** Horizontal field of view, in degrees, for a sensor SensorWidthMm wide behind a
	 *  FocalLengthMm lens: 2 * atan(SensorWidthMm / (2 * FocalLengthMm)). Returns 0 if either input
	 *  is non-positive (no lens/sensor data yet). Feeds the Finder HUD readout's "HFOV" field. */
	float ComputeHFOVDegrees(float SensorWidthMm, float FocalLengthMm);

	/**
	 * Near/far depth-of-field limits (in the SAME units as FocusDistance -- this codebase's
	 * UCineCameraComponent::CurrentFocusDistance is in cm, so callers pass/receive cm), via the
	 * standard hyperfocal-distance circle-of-confusion formulas:
	 *   CoC = SensorWidthMm / 1500                         (a common quick approximation -- ~1500
	 *                                                        resolvable points across the sensor's
	 *                                                        width; fine for an on-screen HUD readout,
	 *                                                        not a precision optics tool)
	 *   Hyperfocal = FocalLengthMm^2 / (Aperture * CoC) + FocalLengthMm
	 *   Near = Hyperfocal * FocusDistance / (Hyperfocal + (FocusDistance - FocalLength))
	 *   Far  = Hyperfocal * FocusDistance / (Hyperfocal - (FocusDistance - FocalLength))
	 * OutFarIsInfinite is set true (OutFar left untouched) when FocusDistance is at or beyond the
	 * hyperfocal distance -- everything from Near to infinity is acceptably in focus, same as a real
	 * lens's DOF scale showing no far limit at all past that point. Silently no-ops (leaves both out
	 * params at 0 and OutFarIsInfinite false) if FocalLengthMm, ApertureFStop, SensorWidthMm or
	 * FocusDistance is non-positive -- there is nothing meaningful to compute yet.
	 */
	void ComputeDepthOfFieldRange(float FocalLengthMm, float ApertureFStop, float SensorWidthMm,
		float FocusDistance, float& OutNear, float& OutFar, bool& OutFarIsInfinite);
}
