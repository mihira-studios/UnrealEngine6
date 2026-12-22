// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Live HUD overlay: binding readout (six fixed-order physical-channel rows + "Held: ..." strip +
// TRACKING/MANUAL line) and the four guide layers (Doc 17). Mounted via
// ITheatreViewportService::AddViewportOverlay/RemoveViewportOverlay from
// FCameraLiveOperationContext::OnActivated/OnDeactivated -- NOT SViewportStatusMessage/STheatreToast,
// both verified dead in the Theatre.exe shell (Doc 14 §0b, Doc 17 §1).
//
// Module-owned singleton (FTheatreCameraConsoleModule::GetOrCreateHudOverlay): created once and
// reused across camera selections; SetState() repoints it at whichever camera's
// FCameraConsoleState is currently resident.

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "CameraConsoleState.h"
#include "SCameraGuideLayer.h"

class STextBlock;
class SBorder;

class SCameraHudOverlay : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraHudOverlay) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Repoints this (reused) HUD instance at a different camera's state. Also resets the idle-fade
	 *  timer so the readout starts bright on a fresh camera selection. */
	void SetState(TSharedPtr<FCameraConsoleState> InState);

	// --- Guides (Doc 16 §5.5's toggle set lives on the console panel; the HUD just paints
	// whatever was last set -- it holds no USD/store state of its own). ---
	void SetGuideGridMode(ECameraGuideGridMode Mode);
	void SetGuideSafeAreas(bool bEnabled);
	void SetGuideAspectMattes(bool bEnabled, float AspectRatio);

	/** Called whenever the resident context's Assignment/HeldParams change, to reset the
	 *  idle-fade timer (Doc 17 §1.2: opacity ~70%, dropping to ~25% after 3s of no rebind). */
	void NotifyBindingsChanged();

private:
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	FText GetChannelAssignedLabel(EPhysicalChannel Channel) const;
	FText GetHeldStripText() const;
	FText GetTrackingLineText() const;
	FSlateColor GetTrackingLineColor() const;
	float GetReadoutOpacity() const { return CurrentOpacity; }

	TSharedPtr<FCameraConsoleState> State;
	TSharedPtr<SCameraGuideLayer> GuideLayer;
	// RenderOpacity has no declarative FArguments slot (SWidget::SetRenderOpacity is imperative-only)
	// -- held so Tick() can push the idle-fade value onto it directly.
	TSharedPtr<SBorder> ReadoutBorder;

	ECameraGuideGridMode GuideGridMode = ECameraGuideGridMode::None;
	bool bGuideSafeAreas = false;
	bool bGuideAspectMattes = false;
	float GuideAspectRatio = 1.78f;

	// Idle-dim fade (Doc 17 §1.2). Implementation note: a plain time-tracked lerp rather than a
	// literal FCurveSequence instance -- functionally equivalent (fades after 3s idle, same
	// opacity endpoints), simpler to reason about here; disclosed as an implementation-time
	// simplification in .crew/RUN-STATE-taskB.md, not a behavior change.
	double LastBindingsChangeTime = 0.0;
	float CurrentOpacity = 0.7f;
};
