// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "TheatreMocapJob.h"

class STheatreMocapVideoView;
class SEditableTextBox;

DECLARE_DELEGATE_OneParam(FOnMocapSolveRequested, const FTheatreMocapJobSpec&);

/**
 * Canvas A2, "New mocap take": the Video step. The video with transport, the in / out strip, the selected part in shot
 * frames, the video's facts, who is in it (one or two people), and what Solve will write. Solve hands the spec to
 * the launcher, which runs the checks, saves, pauses and solves.
 */
class STheatreMocapVideoStep : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreMocapVideoStep) {}
		/** Shot, layout path and frame range are read from here; VideoPath / In / Out / People prefill the step. */
		SLATE_ARGUMENT(FTheatreMocapJobSpec, Spec)
		SLATE_ARGUMENT(int32, ShotEndFrame)
		SLATE_EVENT(FOnMocapSolveRequested, OnSolve)
		SLATE_EVENT(FSimpleDelegate, OnCancel)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	/** Opens the file dialog; false if the user cancelled it. */
	bool ChooseVideo();

	/** Console twin (Theatre.Mocap.Video.Solve): presses Solve, exactly as the button. */
	void TwinSolve() { OnSolveClicked(); }

private:
	TSharedRef<SWidget> MakeLeftColumn();
	TSharedRef<SWidget> MakeRightColumn();
	TSharedRef<SWidget> MakeTransportButton(const FString& Glyph, const FString& Tip, TFunction<void()> Action, float Width = 32.f);

	void SetIn(double Seconds);
	void SetOut(double Seconds);
	void StepFrames(int32 Frames);
	double FrameStep() const;
	int32 SelectedShotFrames() const;
	FText SelectedText() const;
	FText WritesText() const;
	bool CanSolve() const;
	FReply OnSolveClicked();

	FTheatreMocapJobSpec Spec;
	int32 ShotEndFrame = 0;
	FOnMocapSolveRequested OnSolve;
	FSimpleDelegate OnCancel;

	TSharedPtr<STheatreMocapVideoView> Video;
	TSharedPtr<SEditableTextBox> InBox;
	TSharedPtr<SEditableTextBox> OutBox;
	double In = 0.0;
	double Out = 0.0;
	bool bRangeReady = false;
	bool bLoop = true;
	FString NextTakeName;
};
