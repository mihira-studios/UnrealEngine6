// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class FTheatreMocapJob;

/**
 * Canvas C2, "Solving Mocap v001": shown in a modal window, so Theatre is paused (no engine tick, the viewport stops
 * redrawing and leaves the GPU to the solver) until the solve ends. Stages and the real percentage, elapsed time,
 * Show log, Minimise Theatre, and Cancel and unpause (always one click away; confirms first).
 *
 * The job is polled from this widget's Tick: the core ticker does not run inside a modal loop.
 */
class STheatreMocapSolveScreen : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreMocapSolveScreen) {}
		SLATE_ARGUMENT(TSharedPtr<FTheatreMocapJob>, Job)
		/** "Mocap v001" */
		SLATE_ARGUMENT(FString, TakeDisplayName)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	TSharedRef<SWidget> MakeStage(int32 StageIndex, const FString& Name, const FString& Caption);
	float StageFill(int32 StageIndex) const;
	FReply OnCancelClicked();

	TSharedPtr<FTheatreMocapJob> Job;
	FString TakeDisplayName;
	float Weights[4] = { 0.f, 0.f, 0.f, 0.f };
	double Clock = 0.0;
};
