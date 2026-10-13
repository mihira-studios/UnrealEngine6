// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Frame-layer painter for the redesigned Camera Console ("Theatre Viewfinder Minimal" -- Claude
// Design project "Camera settings UI mockups"). Draws the sensor frame, the four independently-
// stackable composition guides, and the two safe-area outlines, all measured against the sensor
// frame's own fitted box (CameraFinderGeometry::FitAspectBoxInside), which is in turn fit inside
// this widget's own live OnPaint geometry -- Slate re-measures every layout pass, so no
// ResizeObserver/poll equivalent is needed here, unlike the HTML design spec this reimplements.
//
// Deliberately does NOT draw a letterbox mask: the design spec's "letterbox" is a Slate-drawn mask
// over a plain 2D image with no camera concept of its own, but this engine already has a REAL
// pillarbox/letterbox mechanism -- UCameraComponent::bConstrainAspectRatio (true by default for a
// UCineCameraComponent) -- which the piloted viewport renders natively. A second, Slate-drawn mask
// on top of that would either paint black-on-already-black (invisible, no-op) or, once the real
// toggle can turn the native constraint off, paint an incorrect mask over a now-uncropped render.
// SCameraConsoleControlStack's Letterbox button drives bConstrainAspectRatio directly instead; see
// FCameraConsoleState::bLetterbox's comment.
//
// Same "pure painter, no state of its own beyond what it's told to draw" idiom as the existing
// SCameraGuideLayer, which this widget does NOT touch or replace: SCameraGuideLayer keeps serving
// the legacy per-selection HUD (SCameraHudOverlay) exactly as before; see
// FCameraLiveOperationContext::OnActivated's console-open guard, which is what actually stops the
// two from double-drawing for the same camera.
//
// Delivery-aspect outlines (Phase 3): for each selected preset, a box fit inside the sensor frame
// to that aspect ratio -- the ACTIVE one (last tapped, tracked by index into the selection array)
// draws amber-solid, the rest violet-dashed (Slate has no native dashed-line primitive, so "dashed"
// here means a thinner/more transparent solid line -- a Phase 5 polish item if a truer dash is
// wanted). Outline only, never a mask.
//
// NOT part of this pass: the tracking reticle (needs the Focus sheet's target/lock state, Phase 3b)
// -- adds cleanly later as another SLATE_ATTRIBUTE + OnPaint draw call, without reshaping this widget.

#include "CoreMinimal.h"
#include "Widgets/SLeafWidget.h"
#include "CameraConsoleState.h"

class SCameraFinderFrame : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraFinderFrame)
		: _SensorAspectRatio(1.78f)
		, _bGuideThirds(false)
		, _bGuidePhi(false)
		, _bGuideCentralCross(false)
		, _bGuideHorizonLevel(false)
		, _bActionSafe(false)
		, _bTitleSafe(false)
		, _LineScale(1.f)
		{
		}
		/** sensorW / sensorH -- drives the sensor frame's fitted box. Defaults to 1.78 (16:9) only
		 *  for the case where no camera is bound yet; SCameraConsoleViewfinder always supplies the
		 *  live value once a camera is set. */
		SLATE_ATTRIBUTE(float, SensorAspectRatio)
		SLATE_ATTRIBUTE(bool, bGuideThirds)
		SLATE_ATTRIBUTE(bool, bGuidePhi)
		SLATE_ATTRIBUTE(bool, bGuideCentralCross)
		SLATE_ATTRIBUTE(bool, bGuideHorizonLevel)
		SLATE_ATTRIBUTE(bool, bActionSafe)
		SLATE_ATTRIBUTE(bool, bTitleSafe)
		/** Multiplies the guide and safe-area line thickness (the VCam phone HUD's copy draws them
		 *  thicker -- they're viewed shrunk on a phone screen). 1 = the console's own look. */
		SLATE_ARGUMENT(float, LineScale)
		SLATE_ATTRIBUTE(TArray<EDeliveryAspectPreset>, SelectedDeliveryAspects)
		/** Index into SelectedDeliveryAspects, or INDEX_NONE. */
		SLATE_ATTRIBUTE(int32, ActiveDeliveryAspectIndex)
		/** Advanced Settings sheet's overlay-look controls (Phase 3b) -- Opacity/Weight/Colour are
		 *  applied to the 4 composition guides (Thirds/Phi/Cross/Horizon) only, not the sensor
		 *  frame/safe-areas/aspect outlines, matching the design's own "how guides draw" scoping.
		 *  Scale/Rotation are NOT applied here yet -- see this file's header comment. */
		SLATE_ATTRIBUTE(float, GuideOpacityPercent)
		SLATE_ATTRIBUTE(float, GuideWeightPx)
		SLATE_ATTRIBUTE(FLinearColor, GuideColorOverride)
		/** Per explicit user request: the same Opacity/Weight/Colour idea as the guide controls
		 *  above, but scoped to the delivery-aspect outlines instead. Applied to the INACTIVE
		 *  outlines' colour/opacity and to both active/inactive outlines' base weight (the active
		 *  one keeps its own +1px bump over this weight, and its own fixed amber tint, so it still
		 *  reads as "the one currently framing" regardless of what colour is picked here). */
		SLATE_ATTRIBUTE(float, AspectRatioOpacityPercent)
		SLATE_ATTRIBUTE(float, AspectRatioWeightPx)
		SLATE_ATTRIBUTE(FLinearColor, AspectRatioColorOverride)
		/** Per explicit user request: translucent fill over the area OUTSIDE the ACTIVE delivery-
		 *  aspect outline (toggled by SCameraConsoleControlStack's button next to Letterbox) --
		 *  a PREVIEW mask, independent of Letterbox's real camera-constraint crop. No-ops if there
		 *  is no active delivery aspect selected. */
		SLATE_ATTRIBUTE(bool, bAspectRatioFill)
		/** Per explicit user request ("make the aspect ratio outer film a tat bit more transparent
		 *  ... give a settings in advanced settings for the opacity"): percent, 0-100, replaces the
		 *  fill's own previously-hardcoded 60% alpha. Advanced Settings sheet. */
		SLATE_ATTRIBUTE(float, AspectRatioFillOpacityPercent)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }

	TAttribute<float> SensorAspectRatio;
	TAttribute<bool> bGuideThirds;
	TAttribute<bool> bGuidePhi;
	TAttribute<bool> bGuideCentralCross;
	TAttribute<bool> bGuideHorizonLevel;
	TAttribute<bool> bActionSafe;
	TAttribute<bool> bTitleSafe;
	TAttribute<TArray<EDeliveryAspectPreset>> SelectedDeliveryAspects;
	TAttribute<int32> ActiveDeliveryAspectIndex;
	TAttribute<float> GuideOpacityPercent;
	TAttribute<float> GuideWeightPx;
	TAttribute<FLinearColor> GuideColorOverride;
	TAttribute<float> AspectRatioOpacityPercent;
	TAttribute<float> AspectRatioWeightPx;
	TAttribute<FLinearColor> AspectRatioColorOverride;
	TAttribute<bool> bAspectRatioFill;
	TAttribute<float> AspectRatioFillOpacityPercent;
	float LineScale = 1.f;
};
