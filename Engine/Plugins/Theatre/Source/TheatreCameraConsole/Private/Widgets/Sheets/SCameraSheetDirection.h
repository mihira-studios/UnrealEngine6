// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Camera Direction sheet (Viewfinder redesign, Phase 3b). 6 drag-scrub rows: Pan/Tilt/Roll
// (rotation, written straight to the actor's rotation) and Dolly/Truck/Pedestal (camera-relative
// position offsets, same "logical offset since this sheet was bound" model the disabled
// SCameraConsolePanel's Pose section used -- see LocationOffset's comment).
//
// Each row has its own revert button (reverts JUST that axis back to whatever it was when this
// sheet was constructed -- i.e. when the console bound to this camera, not some absolute zero).
//
// Each row's drag range is wired to Advanced Settings' Axis Limits (FCameraConsoleState::AxisLimits,
// keyed by the SAME ELogicalParam this sheet's axes map onto): when a limit is enabled, the row's
// min/max SHRINKS to that limit instead of the row's own full default range. This has to be a live
// SCameraScrubStrip MinValue/MaxValue ATTRIBUTE (not a value baked in at Construct), because
// SCameraConsoleSheetHost constructs every sheet once (up front, behind an SWidgetSwitcher) and
// just switches which one is visible -- this sheet's Construct() does NOT re-run each time the
// Direction sheet is reopened, so a plain float captured once would never see a limit changed
// later from the Advanced sheet.

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "CameraConsoleState.h"

class SCameraSheetDirection : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraSheetDirection) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState);

private:
	// 0=Pan(Yaw), 1=Tilt(Pitch), 2=Roll
	float GetRotationComponent(int32 Axis) const;
	void OnRotationChanged(float NewValue, int32 Axis);

	// 0=Dolly (camera-forward), 1=Truck (camera-right), 2=Pedestal (world-up)
	float GetLocationComponent(int32 Axis) const;
	void OnLocationChanged(float NewValue, int32 Axis);

	FReply OnRevertRotation(int32 Axis);
	FReply OnRevertLocation(int32 Axis);

	/** Wraps a SCameraScrubStrip row with its own revert (undo) icon button. */
	TSharedRef<SWidget> MakeRow(TSharedRef<SWidget> ScrubStrip, int32 Axis, bool bIsRotation);

	/** DefaultRange is this row's own full range (e.g. PanRangeDeg) -- returned as -DefaultRange /
	 *  +DefaultRange when Param has no ENABLED Axis Limit; otherwise the limit's own Min/Max. */
	float GetAxisLimitMin(ELogicalParam Param, float DefaultRange) const;
	float GetAxisLimitMax(ELogicalParam Param, float DefaultRange) const;

	TSharedPtr<FCameraConsoleState> State;

	/** Rotation snapshotted the moment this sheet was constructed -- what each Revert button
	 *  restores its axis to. */
	FRotator InitialRotation = FRotator::ZeroRotator;

	/** Logical offset (in metres, matching the design's own units) nudged along each axis's
	 *  direction since this sheet was constructed -- NOT a world-space absolute, since
	 *  Dolly/Truck/Pedestal are camera-relative. Mirrors SCameraConsolePanel::PoseAxisValue's same
	 *  reasoning (a fixed world coordinate has no stable "zero" to scrub from at arbitrary scene
	 *  scale/orientation); resets to 0 each time this sheet is (re)constructed, i.e. each time the
	 *  console re-binds to a camera. Reverting an axis sets it back to 0 for exactly this reason --
	 *  0 IS this axis's "as this sheet found it" value. */
	mutable float LocationOffset[3] = { 0.f, 0.f, 0.f };
};
