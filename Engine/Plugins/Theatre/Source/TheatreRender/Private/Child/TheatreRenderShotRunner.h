// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Child/TheatreRenderShotContext.h"
#include "TheatreRenderManifest.h"
#include "Templates/SubclassOf.h"
#include "UObject/GCObject.h"
#include "UObject/WeakObjectPtr.h"

class AGameModeBase;
class SWindow;
class UMovieGraphConfig;
class UMovieGraphPipeline;
class UMoviePipelineExecutorJob;
class UWorld;
struct FMoviePipelineOutputData;

namespace TheatreRender::Child
{
	/** One shot to render, fully resolved by the child driver. */
	struct FShotJob
	{
		FTheatreRenderManifestShot Shot;
		/** Absolute v### directory (ADR 59). */
		FString OutputDir;
		/** Absolute {OutputDir}/exr. */
		FString ExrDir;
		/** {seq}_{shot}_v### (ADR 59 file stem). */
		FString FileStem;
		/** preset.imageFormat "png": after the EXR rewrite, every layer goes to {OutputDir}/png/{layer}/ and the EXRs are deleted. */
		bool bExportPng = false;
		/** Absolute {OutputDir}/png. */
		FString PngDir;
		/** preset.passes: the passes delivered (beauty | depth | normal | mattes); the rest are dropped from every frame. */
		TSet<FString> Passes;
		TSubclassOf<AGameModeBase> GameMode;
		/** Show MRQ's own render preview in one window (lead, 2026-10-01: "like the MRQ shows the render window"). */
		bool bShowPreviewWindow = true;
	};

	struct FShotResult
	{
		bool bSuccess = false;
		bool bCancelled = false;
		FString Reason;
		/** Frames kept (after priming deletion), all rewritten to the Theatre convention (and, for PNG, exported). */
		int32 FilesKept = 0;
		/** PNG files written (preset.imageFormat "png"); 0 for EXR. */
		int32 PngFilesWritten = 0;
		int32 PrimingFilesDeleted = 0;
		int32 ConventionRewrites = 0;
		FShotRunStats Stats;
		double RenderSeconds = 0.0;
		FString FirstFile;
		FString LastFile;
	};

	/**
	 * Renders ONE shot: PIE -> UMovieGraphPipeline with UTheatreRenderDataSource -> post-process outputs -> end PIE.
	 * Ported from the spike's FTheatreRenderSpikeRunner (loosely modelled on UMoviePipelinePIEExecutor,
	 * MoviePipelinePIEExecutor.cpp:97-557). One PIE session per shot, as the stock PIE executor does per job.
	 *
	 * FGCObject: nothing else references the job, graph or pipeline (delegate bindings are weak), so without this GC would
	 * collect them mid-render.
	 */
	class FShotRunner : public FGCObject
	{
	public:
		virtual ~FShotRunner() override;

		/** Builds the graph and job, makes the shot active, requests PIE. False + OutReason if it could not start. */
		bool Start(const FShotJob& InJob, FString& OutReason);

		/** Graceful cancel: RequestShutdown on the pipeline, or end PIE if it has not started yet. */
		void Cancel();

		/** Fail the running shot from outside (never-save violation, timeout). */
		void Abort(const FString& InReason);

		bool IsBusy() const { return bBusy; }
		bool IsPlaySessionUp() const { return PIEWorld.IsValid(); }

		/** The one window the child leaves visible (the PIE viewport carrying MRQ's preview widget), or null. */
		TSharedPtr<SWindow> GetPreviewWindow() const { return PreviewWindow.Pin(); }

		/** Fired once per Start, after PIE has ended and the runner is idle. */
		TFunction<void(const FShotResult&)> OnFinished;

		//~ Begin FGCObject
		virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		virtual FString GetReferencerName() const override { return TEXT("TheatreRender::Child::FShotRunner"); }
		//~ End FGCObject

	private:
		void OnPostPIEStarted(bool bIsSimulating);
		void OnBeginFrameDeferredStart();
		void StartPipeline(UWorld* InPIEWorld);
		void OnPipelineFinished(FMoviePipelineOutputData InOutputData);
		void OnEndPIE(bool bIsSimulating);
		void UnbindAll();
		void ResetState();

		FShotJob Job;
		FShotResult Result;

		TObjectPtr<UMovieGraphConfig> Graph;
		TObjectPtr<UMoviePipelineExecutorJob> ExecutorJob;
		TObjectPtr<UMovieGraphPipeline> Pipeline;
		TWeakObjectPtr<UWorld> PIEWorld;
		TWeakPtr<SWindow> PreviewWindow;

		FDelegateHandle PostPIEStartedHandle;
		FDelegateHandle EndPIEHandle;
		FDelegateHandle BeginFrameHandle;
		FDelegateHandle PipelineFinishedHandle;

		int32 DeferredStartFramesRemaining = 0;
		double StartSeconds = 0.0;
		bool bBusy = false;
		bool bPipelineReportedFinish = false;
		bool bEndingPIE = false;
		bool bCancelRequested = false;
		FString AbortReason;

		bool bChangedFixedTimeStep = false;
		bool bPrevUseFixedTimeStep = false;
		double PrevFixedDeltaTime = 0.0;
	};
}
