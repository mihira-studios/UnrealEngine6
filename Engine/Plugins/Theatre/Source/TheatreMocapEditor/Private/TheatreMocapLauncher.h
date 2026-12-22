// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "ITheatreMocapLauncher.h"
#include "TheatreMocapJob.h"

class UTheatreShots;

/**
 * The Solve Mocap flow (TTR-670, design canvas "Theatre Mocap Take"). One solve at a time.
 *
 * Every screen and card is the same fixed-size panel INSIDE Theatre's UI (FTheatreMocapPanelHost, the viewport
 * service's topmost overlay) - never a separate window (user, 2026-11-05).
 *
 *   Solve Mocap button -> A2 Video
 *     Solve -> checks before the pause (cards): GPU >= 12 GB (hard stop), the GPU-use warning, ~25 GB free memory;
 *              then the shot is saved (no pause without a save)
 *           -> C2 Solving: blocking panel, Theatre paused (viewports stop redrawing, playback stopped)
 *           -> success: A5 Review (non-blocking, left of the viewport); failure: a C4 card, Theatre resumed.
 */
class FTheatreMocapLauncher : public ITheatreMocapLauncher
{
public:
	virtual ~FTheatreMocapLauncher() override;

	//~ Begin ITheatreMocapLauncher
	virtual bool CanSolve(FText& OutReason) const override;
	virtual void OpenSolveMocap(UTheatreShots& Shot) override;
	//~ End ITheatreMocapLauncher

	/** Console twin (Theatre.Mocap.Solve): solve Video for the current shot; skips A2 and the soft checks. */
	void SolveForCurrentShot(const FString& VideoPath, int32 People, double InSeconds, double OutSeconds);

	/** Console twin (Theatre.Mocap.Open): opens A2 for the current shot with the video (and in / out, people) filled in. */
	void OpenWithVideo(const FString& VideoPath, int32 People, double InSeconds, double OutSeconds);

	/** Console twin (Theatre.Mocap.Cancel). */
	void CancelRunning();

	/** Console twin (Theatre.Mocap.Review <take folder>): reopens Review for a take written earlier. */
	void OpenReviewFromFolder(const FString& TakeDir);

	/** The open Review, or null (console twins Theatre.Mocap.Review.Play / .Target / .Apply / .Export). */
	TSharedPtr<class STheatreMocapReview> GetOpenReview() const { return ReviewWidget.Pin(); }

	/** The open Video step, or null (console twin Theatre.Mocap.Video.Solve). */
	TSharedPtr<class STheatreMocapVideoStep> GetOpenVideoStep() const { return VideoWidget.Pin(); }

private:
	FTheatreMocapJobSpec MakeSpec(UTheatreShots& Shot) const;
	void OpenVideoStep(const FTheatreMocapJobSpec& Spec);
	void CloseVideoStep();

	/** The checks before the pause, one card after the other; OnPassed runs if the user went on through all of them. */
	void RunPreflight(const FTheatreMocapJobSpec& Spec, bool bInteractive, TFunction<void()> OnPassed, TFunction<void()> OnBack);
	/** Saves the shot; false (and a card) when something is still unsaved afterwards. */
	bool SaveShotBeforePause(const FTheatreMocapJobSpec& Spec);

	void RunSolve(FTheatreMocapJobSpec Spec, bool bInteractive);
	void StartSolve(const FTheatreMocapJobSpec& Spec);
	void OnSolveFinished(const FTheatreMocapResult& Result, FTheatreMocapJobSpec Spec);
	void HandleFailure(const FTheatreMocapResult& Result, const FTheatreMocapJobSpec& Spec);
	void OpenReview(const FTheatreMocapResult& Result, const FTheatreMocapJobSpec& Spec, double SolveSeconds);
	void CloseReview();

	/** The pause: every level viewport stops redrawing (a realtime override) and the timeline stops. */
	void PauseTheatre();
	void ResumeTheatre();

	UTheatreShots* GetCurrentShot() const;
	void DeferToNextTick(TFunction<void()> Work);

	TSharedPtr<FTheatreMocapJob> Job;
	int32 VideoToken = 0;
	int32 SolveToken = 0;
	int32 ReviewToken = 0;
	/** The open Review's job folder: its out\ is deleted when Review closes (FTheatreMocapJob::DeleteJobOutput). */
	FString ReviewJobDir;
	TWeakPtr<class STheatreMocapReview> ReviewWidget;
	TWeakPtr<class STheatreMocapVideoStep> VideoWidget;
	bool bSolveFlowActive = false;
	bool bPaused = false;
	FTSTicker::FDelegateHandle DeferredHandle;
};
