// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Advanced Settings sheet (Viewfinder redesign, Phase 3b): per-axis travel limits, and overlay-look
// (opacity/weight/colour for the guide lines). The design spec also had Scale/Rotation rows here;
// removed by request (along with their FCameraConsoleState fields) rather than kept as dead UI.
//
// SCOPE NOTE: axis limits are NOT enforced anywhere yet -- like the Shot sheet's key bindings, they
// exist only as UI + state (FCameraConsoleState::AxisLimits) pending the real gamepad-rewiring pass
// (same decision already made for the Shot sheet). Overlay-look Opacity/Weight/Colour ARE wired
// live into SCameraFinderFrame's guide drawing (see SCameraConsoleViewfinder's attribute bindings).

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "CameraConsoleState.h"

class SCameraSheetAdvanced : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraSheetAdvanced) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState);

private:
	/** Movement/rotation speed rows -- expose the SAME GearIndex/RotationGearIndex dials the D-Pad
	 *  already steps (see FCameraConsoleState's comments), as the real GearSpeeds multiplier value
	 *  rather than a bare 0-4 index, so the reading here always matches what "Room"/"Wide"/etc. on the
	 *  D-Pad actually means. Dragging snaps to the nearest of the 5 fixed gear values (GetGearSpeedValue/
	 *  SetGearSpeedValue) rather than introducing a second, independent continuous speed concept that
	 *  could drift out of sync with the D-Pad's discrete one. */
	TSharedRef<SWidget> MakeGearSpeedRow(const FText& Label, int32 FCameraConsoleState::* GearField);
	float GetGearSpeedValue(int32 FCameraConsoleState::* GearField) const;
	void SetGearSpeedValue(int32 FCameraConsoleState::* GearField, float RawValue);

	TSharedRef<SWidget> MakeAxisLimitRow(ELogicalParam Param, const FText& Label, float Min, float Max, float Step, const FText& Suffix);

	float GetAxisMagnitude(ELogicalParam Param) const;
	void SetAxisMagnitude(ELogicalParam Param, float NewMagnitude);
	bool GetAxisEnabled(ELogicalParam Param) const;
	FReply OnAxisEnabledToggled(ELogicalParam Param);

	TSharedRef<SWidget> MakeColorSwatch(const FLinearColor& Color, const FText& Name);
	FReply OnColorSwatchClicked(FLinearColor Color);

	TSharedPtr<FCameraConsoleState> State;
};
