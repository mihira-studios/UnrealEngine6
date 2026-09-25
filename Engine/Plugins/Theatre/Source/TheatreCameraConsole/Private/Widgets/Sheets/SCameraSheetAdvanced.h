// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Advanced Settings sheet (Viewfinder redesign, Phase 3b): per-axis travel limits, and overlay-look
// (opacity/weight/colour for the guide lines). The design spec also had Scale/Rotation rows here;
// removed by request (along with their FCameraConsoleState fields) rather than kept as dead UI.
//
// Axis limits (FCameraConsoleState::AxisLimits) ARE enforced -- see FCameraLiveOperationContext::
// ClampToAxisLimits / FCameraTakeRecordingContext's own copy -- toggled by this sheet's lock icons,
// same idea as the guide overlay's Opacity/Weight/Colour, which are wired live into
// SCameraFinderFrame's guide drawing (see SCameraConsoleViewfinder's attribute bindings). The
// Aspect Ratio Outlines section mirrors Overlay Look's Opacity/Weight/Colour scoped to the delivery-
// aspect boxes instead (also wired into SCameraFinderFrame).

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
	TSharedRef<SWidget> MakeAxisLimitRow(ELogicalParam Param, const FText& Label, float Min, float Max, float Step, const FText& Suffix);

	float GetAxisMagnitude(ELogicalParam Param) const;
	void SetAxisMagnitude(ELogicalParam Param, float NewMagnitude);
	bool GetAxisEnabled(ELogicalParam Param) const;
	FReply OnAxisEnabledToggled(ELogicalParam Param);

	/** ColorField picks which State colour this swatch row writes to -- reused for both the guide
	 *  overlay's "Line colour" row and the aspect-ratio outlines' own. */
	TSharedRef<SWidget> MakeColorSwatch(const FLinearColor& Color, const FText& Name, FLinearColor FCameraConsoleState::* ColorField);
	FReply OnColorSwatchClicked(FLinearColor Color, FLinearColor FCameraConsoleState::* ColorField);

	TSharedPtr<FCameraConsoleState> State;
};
