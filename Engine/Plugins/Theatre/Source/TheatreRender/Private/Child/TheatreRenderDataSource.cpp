// Copyright Epic Games, Inc. All Rights Reserved.
//
// Ported from the spike (render_spike/Plugins/TheatreRenderSpike, UTheatreRenderSpikeDataSource), proven by S5/S7 on cor
// sc_01. File:line citations refer to the UE 5.8.2 source tree at C:\dev\UnrealEngine.

#include "Child/TheatreRenderDataSource.h"

#include "Child/TheatreRenderShotContext.h"
#include "TheatreRender.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "CoreGlobals.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Graph/MovieGraphPipeline.h"
#include "Graph/MovieGraphTimeStepData.h"
#include "HAL/PlatformTime.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "MoviePipelineQueue.h"
#include "MovieRenderPipelineDataTypes.h"
#include "MovieSceneSequencePlayer.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "UObject/UObjectIterator.h"
#include "USDStageActor.h"
#include "UsdWrappers/UsdStage.h"

namespace
{
	using namespace TheatreRender::Child;

	/** Whole display frame -> tick frame number. Exact for integers at 24 -> 24000. */
	FFrameNumber DisplayFrameToTicks(int32 InDisplayFrame)
	{
		return FFrameRate::TransformTime(FFrameTime(FFrameNumber(InDisplayFrame)), GetDisplayRate(), GetTickResolution()).FloorToFrame();
	}

	FString GetPrimLeafName(const FString& InPrimPath)
	{
		int32 LastSlash = INDEX_NONE;
		return InPrimPath.FindLastChar(TEXT('/'), LastSlash) ? InPrimPath.RightChop(LastSlash + 1) : InPrimPath;
	}
}

FFrameRate UTheatreRenderDataSource::GetTickResolution() const
{
	return TheatreRender::Child::GetTickResolution();
}

FFrameRate UTheatreRenderDataSource::GetDisplayRate() const
{
	return TheatreRender::Child::GetDisplayRate();
}

void UTheatreRenderDataSource::CacheDataPreJob(const FMovieGraphInitConfig& InInitConfig)
{
	// Called right after construction (MovieGraphPipeline.cpp:119-125), before UpdateShotList and before the first
	// UpdateFrameMetrics reads the PlayerCameraManager view target for motion blur (MovieGraphCoreTimeStep.cpp:687-716).
	// So the view target is set here.
	UWorld* World = GetPipelineWorld();
	if (!World)
	{
		FailJob(TEXT("Pipeline has no world in its outer chain."));
		return;
	}
	if (!GetActiveShot())
	{
		FailJob(TEXT("No active shot (the shot runner must set it before PIE)."));
		return;
	}

	// Mirrors the stock data source (MovieGraphSequenceDataSource.cpp:29-37).
	bPrevScreenMessagesEnabled = GAreScreenMessagesEnabled;
	GAreScreenMessagesEnabled = false;
	if (UGameViewportClient* Viewport = World->GetGameViewport())
	{
		Viewport->bDisableWorldRendering = !InInitConfig.bRenderViewport;
		bDisabledViewportWorldRendering = true;
	}
	bCachedGlobalState = true;

	if (!ResolveStageActor(World))
	{
		FailJob(TEXT("The PIE world does not hold exactly one loaded AUsdStageActor."));
		return;
	}
	if (CheckNoSequenceEvaluation(TEXT("job start")))
	{
		return;
	}

	ACameraActor* Camera = ResolveCameraActor();
	if (!Camera)
	{
		FailJob(FString::Printf(TEXT("Camera prim '%s' has no generated ACameraActor."), *GetActiveShot()->CameraPrimPath));
		return;
	}

	APlayerController* PlayerController = World->GetFirstPlayerController();
	if (!PlayerController)
	{
		FailJob(TEXT("PIE world has no PlayerController (MRQ dereferences it unchecked, MovieGraphCoreTimeStep.cpp:785)."));
		return;
	}

	PrevViewTarget = PlayerController->GetViewTarget();
	bPrevAutoManageActiveCameraTarget = PlayerController->bAutoManageActiveCameraTarget;
	bCachedPlayerState = true;
	PlayerController->bAutoManageActiveCameraTarget = false;
	EnsureViewTarget(Camera);
}

void UTheatreRenderDataSource::RestoreCachedDataPostJob()
{
	// Export -> Finished (MovieGraphPipeline.cpp:1532), including after a failed CacheDataPreJob: guard on what was cached.
	if (bCachedGlobalState)
	{
		GAreScreenMessagesEnabled = bPrevScreenMessagesEnabled;
		if (bDisabledViewportWorldRendering)
		{
			if (UWorld* World = GetPipelineWorld())
			{
				if (UGameViewportClient* Viewport = World->GetGameViewport())
				{
					Viewport->bDisableWorldRendering = false;
				}
			}
		}
		bCachedGlobalState = false;
	}

	if (bCachedPlayerState)
	{
		if (UWorld* World = GetPipelineWorld())
		{
			if (APlayerController* PlayerController = World->GetFirstPlayerController())
			{
				PlayerController->bAutoManageActiveCameraTarget = bPrevAutoManageActiveCameraTarget;
				if (AActor* Previous = PrevViewTarget.Get())
				{
					PlayerController->SetViewTarget(Previous);
				}
			}
		}
		bCachedPlayerState = false;
	}
}

void UTheatreRenderDataSource::UpdateShotList()
{
	// Called once on the DUPLICATED job (MovieGraphPipeline.cpp:513). Mirrors the field assignments of
	// UMoviePipelineBlueprintLibrary::UpdateJobShotListFromSequence (MoviePipelineBlueprintLibrary.cpp:845-868).
	UMoviePipelineExecutorJob* Job = GetOwningGraph()->GetCurrentJob();
	if (!Job)
	{
		UE_LOG(LogTheatreRender, Error, TEXT("UpdateShotList: pipeline has no current job."));
		return;
	}
	Job->ShotInfo.Reset();

	const FActiveShot* Active = GetActiveShot();
	if (bSetupFailed || !Active)
	{
		// An empty list takes Initialize's "No shots detected" path straight to Finished with bSuccess=false
		// (MovieGraphPipeline.cpp:175-186): the clean failure path, and the finished delegate still fires.
		UE_LOG(LogTheatreRender, Error, TEXT("UpdateShotList: setup failed earlier; registering NO shots so the pipeline shuts down cleanly."));
		return;
	}

	UMoviePipelineExecutorShot* Shot = NewObject<UMoviePipelineExecutorShot>(Job);
	Shot->OuterName = Active->Name;
	Shot->InnerName = GetPrimLeafName(Active->CameraPrimPath);
	Shot->ShotInfo = FMoviePipelineCameraCutInfo();

	// Shot-local frames [first - priming, last] INCLUSIVE -> half-open ticks [first - priming, last + 1) (S-G). The core time
	// step stops when the current frame's upper bound exceeds this range's (MovieGraphCoreTimeStep.cpp:369), so without the
	// +1 the last frame is silently dropped. Priming frames start the range early; SetStageTime clamps them to stageFirst and
	// the runner deletes their files.
	const FFrameNumber LowerTicks = DisplayFrameToTicks(Active->LocalRange.First - PrimingFrames);
	const FFrameNumber UpperTicks = DisplayFrameToTicks(Active->LocalRange.Last + 1);
	Shot->ShotInfo.TotalOutputRangeRoot = TRange<FFrameNumber>(LowerTicks, UpperTicks);
	Shot->ShotInfo.WarmupRangeRoot = TRange<FFrameNumber>::Empty();
	// OuterToInnerTransform stays identity; SubSectionHierarchy null (guarded read, MovieGraphPipeline.cpp:583); no sidecars.
	Job->ShotInfo.Add(Shot);

	UE_LOG(LogTheatreRender, Display,
		TEXT("UpdateShotList: shot '%s' local [%d, %d] (stage [%d, %d]) + %d priming -> TotalOutputRangeRoot ticks [%d, %d) @ %s"),
		*Active->Name, Active->LocalRange.First, Active->LocalRange.Last, Active->StageRange.First, Active->StageRange.Last,
		PrimingFrames, LowerTicks.Value, UpperTicks.Value, *GetTickResolution().ToPrettyText().ToString());
}

void UTheatreRenderDataSource::InitializeShot(const TObjectPtr<UMoviePipelineExecutorShot>& InShot, const FFrameTime& InEvalTime)
{
	// After BeginShotSetup, before FinishShotSetup (MovieGraphCoreTimeStep.cpp:108-137). Same shape as the stock source.
	Super::InitializeShot(InShot, InEvalTime);
	if (CheckNoSequenceEvaluation(TEXT("shot init")))
	{
		return;
	}
	SyncDataSourceTime(InEvalTime);
}

void UTheatreRenderDataSource::SyncDataSourceTime(const FFrameTime& InTime)
{
	SetStageTime(InTime, TEXT("Sync"));
}

void UTheatreRenderDataSource::JumpDataSource(const FFrameTime& InTimeToJumpTo)
{
	// The stage has no play state: a jump is another absolute SetTime.
	SetStageTime(InTimeToJumpTo, TEXT("Jump"));
}

void UTheatreRenderDataSource::SetStageTime(const FFrameTime& InTimeInTicks, const TCHAR* InCaller)
{
	AUsdStageActor* Stage = StageActor.Get();
	const FActiveShot* Active = GetActiveShot();
	if (!Stage || !Active)
	{
		FailJob(TEXT("Stage actor or active shot gone mid-render."));
		return;
	}

	const double IncomingLocal = FFrameRate::TransformTime(InTimeInTicks, GetTickResolution(), GetDisplayRate()).AsDecimal();

	// Whole-frame rule (main agent's decision 2026-09-30, proven S5/S7): snap EVERY time before it reaches the stage. The one
	// non-whole sample per shot is the discarded first-frame motion-blur emulation sample, one tick below the first frame's
	// upper bound (MovieGraphCoreTimeStep.cpp:317-340); snapping makes it a zero-velocity no-op.
	const double SnappedLocal = FMath::RoundToDouble(IncomingLocal);
	const double SnapResidual = IncomingLocal - SnappedLocal;

	// Local -> stage, then clamp into the shot's own window: priming frames, warm-up and emulation samples (ahead of
	// localFirst) and any cool-down repeat (past localLast) must never evaluate a neighbouring shot's clip. Cross-cut
	// evaluation is what ghosted spike frame 361 (2026-09-30).
	const int32 LocalFrame = static_cast<int32>(SnappedLocal);
	const int32 UnclampedStage = Active->StageRange.First + (LocalFrame - Active->LocalRange.First);
	const int32 StageFrame = FMath::Clamp(UnclampedStage, Active->StageRange.First, Active->StageRange.Last);

	FShotRunStats& Stats = GetMutableShotStats();
	++Stats.TimeSets;
	if (StageFrame != UnclampedStage)
	{
		++Stats.Clamps;
	}

	const UMovieGraphPipeline* Pipeline = GetOwningGraph();
	const UMovieGraphTimeStepBase* TimeStep = Pipeline ? Pipeline->GetTimeStepInstance() : nullptr;
	// The time step fills CurrentTimeStepData (bDiscardOutput included) BEFORE it syncs the data source
	// (MovieGraphCoreTimeStep.cpp:290/:319/:362 set it, :555 syncs). bDiscardOutput covers warm-up and the emulation sample.
	const bool bHaveTimeData = TimeStep != nullptr;
	const FMovieGraphTimeStepData TimeData = bHaveTimeData ? TimeStep->GetCalculatedTimeData() : FMovieGraphTimeStepData();
	const bool bOutputSample = bHaveTimeData && !TimeData.bDiscardOutput;

	// Priming OUTPUT frames block on shader compilation. With the cor renderer settings (Substrate, ray tracing) the
	// buffer-visualization PPM fallback (beauty + vignette in depth/normal) lasted >= 4 frames: time-based async shader
	// compilation, not a frame count. Flush the render commands so the previous frame's shader requests are queued, then wait
	// for every outstanding job (ShaderCompiler.h:1327). Warm-up samples don't draw the PPM passes, so there is nothing to flush.
	if (LocalFrame < Active->LocalRange.First && bOutputSample && GShaderCompilingManager)
	{
		const double FlushStart = FPlatformTime::Seconds();
		const int32 Outstanding = GShaderCompilingManager->GetNumRemainingJobs();
		FlushRenderingCommands();
		GShaderCompilingManager->FinishAllCompilation();
		++Stats.PrimingFlushes;
		UE_LOG(LogTheatreRender, Display, TEXT("[%s] PRIME local %d: flushed rendering + shader compilation (%d job(s) outstanding) in %.2f s."),
			InCaller, LocalFrame, Outstanding, FPlatformTime::Seconds() - FlushStart);
	}

	if (FMath::Abs(SnapResidual) > SnapLogThreshold)
	{
		++Stats.Snaps;
		if (FMath::Abs(SnapResidual) > FMath::Abs(Stats.MaxSnapResidual))
		{
			Stats.MaxSnapResidual = SnapResidual;
			Stats.MaxSnapResidualAt = IncomingLocal;
		}
		UE_LOG(LogTheatreRender, Display, TEXT("[%s] SNAP incoming local %.6f -> %d (residual %+.6f frame)"), InCaller, IncomingLocal, LocalFrame, SnapResidual);

		// Hard failure: a non-whole OUTPUT sample. With 1 temporal sample every output sample arrives whole (S5/S7), so a
		// non-whole one means the timing model is wrong; stop rather than ship frames rendered at the wrong time. Gated on
		// TemporalSampleCount == 1: with sub-samples, legitimate output samples are fractional.
		if (!bHaveTimeData)
		{
			FailJob(TEXT("No time-step instance: cannot tell output from discarded samples, so a snapped sample cannot be checked."));
			return;
		}
		if (bOutputSample && TimeData.TemporalSampleCount == 1)
		{
			FailJob(FString::Printf(TEXT("Output frame %d reached the stage at non-whole local frame %.6f (residual %+.6f). With 1 temporal ")
				TEXT("sample every output sample must be whole; the timing model is wrong."), TimeData.OutputFrameNumber, IncomingLocal, SnapResidual));
			return;
		}
	}

	// SetTime(float) (USDStageActor.h:281): a whole frame below 2^24 is exact in float. SetTime early-outs on an unchanged
	// value (USDStageActor.cpp:2831-2834); otherwise Refresh -> OnTimeChanged -> AnimatePrims, synchronously.
	Stage->SetTime(static_cast<float>(StageFrame));
	if (Stage->GetTime() != static_cast<float>(StageFrame))
	{
		++Stats.TimeMismatches;
		FailJob(FString::Printf(TEXT("Stage time is %f after SetTime(%d) (doc 57 §5 GetTime assert)."), Stage->GetTime(), StageFrame));
		return;
	}

	if (bOutputSample && LocalFrame >= Active->LocalRange.First)
	{
		Stats.LastOutputLocalFrame = FMath::Max(Stats.LastOutputLocalFrame, LocalFrame);
	}

	if (ACameraActor* Camera = ResolveCameraActor())
	{
		EnsureViewTarget(Camera);
	}

	UE_LOG(LogTheatreRender, Verbose, TEXT("[%s] local %d -> stage %d (output=%s)"), InCaller, LocalFrame, StageFrame, bOutputSample ? TEXT("yes") : TEXT("no"));
}

TArray<UE::MovieGraph::FMinimalCameraInfo> UTheatreRenderDataSource::GetCameraInformation(UMoviePipelineExecutorShot* InShot, bool bIncludeSidecar) const
{
	TArray<UE::MovieGraph::FMinimalCameraInfo> OutInfo;
	if (bIncludeSidecar)
	{
		// Contract (MovieGraphDataTypes.h:314-318): one entry per SidecarCameras. v1 registers none.
		if (InShot)
		{
			OutInfo.SetNum(InShot->SidecarCameras.Num());
		}
		return OutInfo;
	}

	// Primary camera: the renderer ensureAlways()s index 0 exists (MovieGraphDefaultRenderer.cpp:603-606).
	UE::MovieGraph::FMinimalCameraInfo MinimalInfo;
	ACameraActor* Camera = ResolveCameraActor();
	UCameraComponent* CameraComponent = Camera ? Camera->GetCameraComponent() : nullptr;
	UWorld* World = GetPipelineWorld();
	if (CameraComponent)
	{
		// The stage camera's component directly, not the PCM cache: always "that camera" even if the view target were lost
		// or the actor regenerated between tick and render. EnsureViewTarget keeps PCM-driven systems in agreement.
		CameraComponent->GetCameraView(World ? World->GetDeltaSeconds() : 0.f, MinimalInfo.ViewInfo);
		MinimalInfo.ViewActor = Camera;
	}
	else
	{
		if (!bReportedMissingCamera)
		{
			bReportedMissingCamera = true;
			FailJob(TEXT("Camera lost during render."));
		}
		if (World)
		{
			if (const APlayerController* PlayerController = World->GetFirstPlayerController())
			{
				if (PlayerController->PlayerCameraManager)
				{
					MinimalInfo.ViewInfo = PlayerController->PlayerCameraManager->GetCameraCacheView();
					MinimalInfo.ViewActor = PlayerController->GetViewTarget();
				}
			}
		}
	}
	OutInfo.Add(MinimalInfo);
	return OutInfo;
}

ACameraActor* UTheatreRenderDataSource::ResolveCameraActor() const
{
	AUsdStageActor* Stage = StageActor.Get();
	const FActiveShot* Active = GetActiveShot();
	if (!Stage || !Active)
	{
		return nullptr;
	}

	// GetGeneratedComponent may return the ACineCameraActor's ROOT component (USDGeomCameraTranslator.cpp:95-106), so resolve
	// through the owner.
	USceneComponent* Component = Stage->GetGeneratedComponent(Active->CameraPrimPath);
	ACameraActor* Camera = Component ? Cast<ACameraActor>(Component->GetOwner()) : nullptr;
	if (Camera != CachedCameraActor.Get())
	{
		if (bHasResolvedCameraBefore)
		{
			UE_LOG(LogTheatreRender, Warning, TEXT("Camera actor for '%s' CHANGED identity: %s -> %s"), *Active->CameraPrimPath,
				CachedCameraActor.IsValid() ? *CachedCameraActor->GetName() : TEXT("<destroyed/none>"), Camera ? *Camera->GetName() : TEXT("<none>"));
		}
		CachedCameraActor = Camera;
	}
	bHasResolvedCameraBefore = bHasResolvedCameraBefore || Camera != nullptr;
	return Camera;
}

void UTheatreRenderDataSource::EnsureViewTarget(ACameraActor* InCamera) const
{
	UWorld* World = GetPipelineWorld();
	APlayerController* PlayerController = World ? World->GetFirstPlayerController() : nullptr;
	if (PlayerController && InCamera && PlayerController->GetViewTarget() != InCamera)
	{
		PlayerController->SetViewTarget(InCamera); // default transition params = no blend
	}
}

UWorld* UTheatreRenderDataSource::GetPipelineWorld() const
{
	const UMovieGraphPipeline* Pipeline = GetOwningGraph();
	return Pipeline ? Pipeline->GetWorld() : nullptr;
}

bool UTheatreRenderDataSource::ResolveStageActor(UWorld* InWorld)
{
	// Exactly one (doc 57 §6 step 4): the child spawned it, and two would make the render ambiguous.
	TArray<AUsdStageActor*> Found;
	for (TActorIterator<AUsdStageActor> It(InWorld); It; ++It)
	{
		Found.Add(*It);
	}
	if (Found.Num() != 1)
	{
		UE_LOG(LogTheatreRender, Error, TEXT("PIE world '%s' holds %d AUsdStageActor(s); the render needs exactly one."), *InWorld->GetName(), Found.Num());
		return false;
	}
	if (!Found[0]->GetUsdStage())
	{
		UE_LOG(LogTheatreRender, Error, TEXT("AUsdStageActor '%s' has no open stage."), *Found[0]->GetName());
		return false;
	}
	StageActor = Found[0];
	return true;
}

bool UTheatreRenderDataSource::CheckNoSequenceEvaluation(const TCHAR* InContext) const
{
	// S3c (plan 61): an ASSERTION. Evaluating the helper pins the clip-driven camera with a keyless transform track
	// (2026-09-30, lead-verified). A player can exist without an ALevelSequenceActor, so scan every live player object.
	const AUsdStageActor* Stage = StageActor.Get();
	const ULevelSequence* HelperSequence = Stage ? Stage->GetLevelSequence() : nullptr;

	int32 NumPlayers = 0;
	for (TObjectIterator<UMovieSceneSequencePlayer> It; It; ++It)
	{
		const UMovieSceneSequencePlayer* Player = *It;
		if (!IsValid(Player) || Player->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
		{
			continue;
		}
		++NumPlayers;
		const UMovieSceneSequence* Sequence = Player->GetSequence();
		const bool bPlaying = Player->IsPlaying();
		const bool bIsHelper = HelperSequence && Sequence == HelperSequence;
		if (bPlaying || bIsHelper)
		{
			FailJob(FString::Printf(TEXT("[%s] S3c invariant violated: sequence player %s (sequence=%s) playing=%s isStageHelper=%s. ")
				TEXT("The stage's helper LevelSequence (or any sequence) must never be evaluated during a render."),
				InContext, *Player->GetPathName(), Sequence ? *Sequence->GetPathName() : TEXT("<none>"),
				bPlaying ? TEXT("YES") : TEXT("no"), bIsHelper ? TEXT("YES") : TEXT("no")));
			return true;
		}
	}
	UE_LOG(LogTheatreRender, Display, TEXT("[%s] S3c: %d sequence player object(s), none playing, none bound to the stage helper."), InContext, NumPlayers);
	return false;
}

void UTheatreRenderDataSource::FailJob(const FString& InReason) const
{
	UE_LOG(LogTheatreRender, Error, TEXT("FAILING SHOT: %s"), *InReason);
	// Sets flags only while Uninitialized/ProducingFrames (MovieGraphPipeline.cpp:1272-1296); the error flag makes
	// FMoviePipelineOutputData::bSuccess false at finish.
	if (UMovieGraphPipeline* Pipeline = GetOwningGraph())
	{
		Pipeline->RequestShutdown(/*bIsError*/ true);
	}
	bSetupFailed = true;
}
