// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Graph/MovieGraphDataTypes.h"
#include "UObject/WeakObjectPtr.h"

#include "TheatreRenderDataSource.generated.h"

class ACameraActor;
class AUsdStageActor;
class UWorld;

/**
 * Movie Render Graph data source that drives time ONLY through AUsdStageActor::SetTime (doc 57 §5, plan 61 P3.1). Ported
 * from the spike's UTheatreRenderSpikeDataSource, which S5/S7 proved.
 *
 * No LevelSequence is loaded, spawned, played or evaluated. The stage actor's generated helper LevelSequence is never
 * touched; the data source only reads its pointer, to fail the shot if anything plays it (the S3c invariant).
 *
 * Time bases: MRQ root time is SHOT-LOCAL (localRange, 1001-based), so MRQ's {frame_number} is the ADR 59 file frame
 * number. Each incoming time is snapped to a whole frame, mapped local -> stage (stageFirst + (local - localFirst)) and
 * clamped to [stageFirst, stageLast], so nothing outside the shot's own clip window ever reaches the stage.
 */
UCLASS(Transient)
class UTheatreRenderDataSource : public UMovieGraphDataSourceBase
{
	GENERATED_BODY()

public:
	//~ Begin UMovieGraphDataSourceBase
	virtual FFrameRate GetTickResolution() const override;
	virtual FFrameRate GetDisplayRate() const override;
	virtual void SyncDataSourceTime(const FFrameTime& InTime) override;
	virtual void PlayDataSource() override {}
	virtual void PauseDataSource() override {}
	virtual void StopDataSource() override {}
	virtual void JumpDataSource(const FFrameTime& InTimeToJumpTo) override;
	virtual void CacheDataPreJob(const FMovieGraphInitConfig& InInitConfig) override;
	virtual void RestoreCachedDataPostJob() override;
	virtual void UpdateShotList() override;
	virtual void InitializeShot(const TObjectPtr<UMoviePipelineExecutorShot>& InShot, const FFrameTime& InEvalTime) override;
	virtual TArray<UE::MovieGraph::FMinimalCameraInfo> GetCameraInformation(UMoviePipelineExecutorShot* InShot, bool bIncludeSidecar) const override;
	//~ End UMovieGraphDataSourceBase

private:
	UWorld* GetPipelineWorld() const;
	bool ResolveStageActor(UWorld* InWorld);
	ACameraActor* ResolveCameraActor() const;
	void EnsureViewTarget(ACameraActor* InCamera) const;
	void SetStageTime(const FFrameTime& InTimeInTicks, const TCHAR* InCaller);
	/** S3c: fails the job (returns true) if any sequence player is playing or bound to the stage's helper sequence. */
	bool CheckNoSequenceEvaluation(const TCHAR* InContext) const;
	void FailJob(const FString& InReason) const;

	/** Owned by the PIE world; weak so a stage close/reload can never be kept alive by us. */
	TWeakObjectPtr<AUsdStageActor> StageActor;

	/** Re-resolved from the stage on every sync: a value-clip active switch may regenerate the camera actor. */
	mutable TWeakObjectPtr<ACameraActor> CachedCameraActor;
	mutable bool bHasResolvedCameraBefore = false;
	mutable bool bReportedMissingCamera = false;
	mutable bool bSetupFailed = false;

	bool bCachedGlobalState = false;
	bool bPrevScreenMessagesEnabled = true;
	bool bDisabledViewportWorldRendering = false;
	bool bCachedPlayerState = false;
	bool bPrevAutoManageActiveCameraTarget = true;
	TWeakObjectPtr<AActor> PrevViewTarget;
};
