// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Guides sheet (Viewfinder redesign, Phase 3) -- multi-select, independent toggles for the 4 guide
// types SCameraFinderFrame already knows how to draw (Phase 2): Rule of Thirds, Phi Grid, Central
// Cross, Horizon Level. Replaces the Phase-2 left-pill "Guides" button's placeholder behavior
// (which only toggled Thirds directly) -- that button now opens this sheet instead.

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "CameraConsoleState.h"

class SCameraSheetGuides : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraSheetGuides) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState);

private:
	TSharedPtr<FCameraConsoleState> State;
};
