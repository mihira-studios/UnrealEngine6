// Copyright Epic Games, Inc. All Rights Reserved.
//
// Ported from the spike's FTheatreRenderSpikeRunner (render_spike/Plugins/TheatreRenderSpike), proven by S5/S7.

#include "Child/TheatreRenderShotRunner.h"

#include "Child/TheatreRenderDataSource.h"
#include "Child/TheatreRenderExrConvention.h"
#include "Child/TheatreRenderGraph.h"
#include "Child/TheatreRenderPngExport.h"
#include "Child/TheatreRenderTags.h"
#include "TheatreRender.h"

#include "Async/ParallelFor.h"
#include "Async/TaskGraphInterfaces.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameModeBase.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphDataTypes.h"
#include "Graph/MovieGraphPipeline.h"
#include "Graph/MovieGraphRenderDataIdentifier.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "IImageWrapperModule.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "MoviePipelineQueue.h"
#include "MovieRenderPipelineDataTypes.h"
#include "PlayInEditorDataTypes.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "USDStageActor.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"

#include <atomic>

namespace
{
	/**
	 * Frames to wait after PostPIEStarted before Initialize(). Multicast delegates broadcast in REVERSE binding order
	 * (MulticastDelegateBase.h:299-300) and every AUsdStageActor binds PostPIEStarted in its constructor
	 * (USDStageActor.cpp:1012), so our handler runs BEFORE the PIE stage actor's OnPostPIEStarted restores transient flags
	 * and runs its first AnimatePrims (:3068-3081). One frame guarantees that has happened (the PIE executor's
	 * InitialDelayFrameCount, MoviePipelinePIEExecutor.cpp:322-346).
	 */
	constexpr int32 DeferredStartFrames = 1;

	/** Shot-local frame number from "{stem}.{frame}.exr", or INDEX_NONE. */
	int32 FrameNumberFromPath(const FString& InPath)
	{
		const FString Base = FPaths::GetBaseFilename(InPath);
		int32 Dot = INDEX_NONE;
		if (!Base.FindLastChar(TEXT('.'), Dot))
		{
			return INDEX_NONE;
		}
		const FString Token = Base.Mid(Dot + 1);
		return Token.IsNumeric() ? FCString::Atoi(*Token) : INDEX_NONE;
	}
}

namespace TheatreRender::Child
{
	FShotRunner::~FShotRunner()
	{
		UnbindAll();
		ResetState();
	}

	void FShotRunner::AddReferencedObjects(FReferenceCollector& Collector)
	{
		Collector.AddReferencedObject(Graph);
		Collector.AddReferencedObject(ExecutorJob);
		Collector.AddReferencedObject(Pipeline);
	}

	bool FShotRunner::Start(const FShotJob& InJob, FString& OutReason)
	{
		if (!GEditor)
		{
			OutReason = TEXT("GEditor is null; the render child must run in editor mode.");
			return false;
		}
		if (bBusy || GEditor->IsPlaySessionInProgress())
		{
			OutReason = TEXT("A shot render or PIE session is already in progress.");
			return false;
		}

		Job = InJob;
		Result = FShotResult();
		bCancelRequested = false;
		AbortReason.Reset();
		bPipelineReportedFinish = false;

		FString GraphError;
		Graph = BuildShotGraph(Job.Shot.Output.Resolution, Job.ExrDir, Job.FileStem, GraphError);
		if (!Graph)
		{
			OutReason = GraphError;
			return false;
		}

		// No Sequence and no Map on the job: that is the point. The pipeline duplicates it (MovieGraphPipeline.cpp:195-206).
		ExecutorJob = NewObject<UMoviePipelineExecutorJob>(GetTransientPackage(), NAME_None, RF_Transient);
		ExecutorJob->JobName = Job.FileStem;
		ExecutorJob->SetGraphPreset(Graph);
		if (!ExecutorJob->IsUsingGraphConfiguration())
		{
			OutReason = TEXT("Job did not switch to Graph configuration after SetGraphPreset.");
			ResetState();
			return false;
		}

		FActiveShot Active;
		Active.Name = Job.Shot.Name;
		Active.StageRange = Job.Shot.StageRange;
		Active.LocalRange = Job.Shot.LocalRange;
		Active.CameraPrimPath = Job.Shot.Camera.RenderPrimPath;
		SetActiveShot(Active);

		// The PIE executor's play settings (MoviePipelinePIEExecutor.cpp:194-201).
		ULevelEditorPlaySettings* PlaySettings = NewObject<ULevelEditorPlaySettings>();
		PlaySettings->SetPlayNetMode(EPlayNetMode::PIE_Standalone);
		PlaySettings->SetPlayNumberOfClients(1);
		PlaySettings->bLaunchSeparateServer = false;
		PlaySettings->SetRunUnderOneProcess(true);
		PlaySettings->LastExecutedPlayModeType = EPlayModeType::PlayMode_InEditorFloating;
		PlaySettings->bUseNonRealtimeAudioDevice = true;

		FRequestPlaySessionParams Params;
		Params.EditorPlaySettings = PlaySettings;

		// The one visible window: PIE's viewport goes into it (CustomPIEWindow), and the pipeline adds MRQ's own preview
		// widget to that viewport (MovieGraphPipeline.cpp:338-352), exactly as the stock PIE executor shows it
		// (MoviePipelinePIEExecutor.cpp:178-205). 1280 wide at the output aspect (the stock default width). It never takes
		// focus, so the lead's editor keeps the keyboard. PIE destroys it on EndPIE; ResetState makes sure.
		if (Job.bShowPreviewWindow && FSlateApplication::IsInitialized())
		{
			const FIntPoint Output = Job.Shot.Output.Resolution;
			const FVector2D ClientSize(1280.0, FMath::RoundToDouble(1280.0 * Output.Y / FMath::Max(Output.X, 1)));
			TSharedRef<SWindow> Window = SNew(SWindow)
				.Title(FText::FromString(FString::Printf(TEXT("Theatre Render - %s"), *Job.FileStem)))
				.ClientSize(ClientSize)
				.AutoCenter(EAutoCenter::PrimaryWorkArea)
				.UseOSWindowBorder(true)
				.FocusWhenFirstShown(false)
				.ActivationPolicy(EWindowActivationPolicy::Never)
				// Never focused, so Windows leaves it BEHIND whatever the lead is using (2026-10-01: "i couldn't see a
				// render window"). Topmost keeps it visible without taking focus; it can still be minimized.
				.IsTopmostWindow(true)
				.HasCloseButton(false)
				.SupportsMaximize(true)
				.SupportsMinimize(true)
				.SizingRule(ESizingRule::UserSized);
			Window->SetAcceptsInput(false);
			FSlateApplication::Get().AddWindow(Window, /*bShowImmediately*/ true);
			PreviewWindow = Window;
			Params.CustomPIEWindow = Window;
		}
		Params.bAllowOnlineSubsystem = false;      // else auth can delay PIE past PostPIEStarted (MoviePipelinePIEExecutor.cpp:207-208)
		Params.GameModeOverride = Job.GameMode;     // MANDATORY no-pawn mode (ADR 58 world.gameMode)

		// Fixed timestep until MRQ installs its own (MoviePipelinePIEExecutor.cpp:218-225); restored in ResetState.
		bPrevUseFixedTimeStep = FApp::UseFixedTimeStep();
		PrevFixedDeltaTime = FApp::GetFixedDeltaTime();
		FApp::SetUseFixedTimeStep(true);
		FApp::SetFixedDeltaTime(GetDisplayRate().AsInterval());
		bChangedFixedTimeStep = true;

		bBusy = true;
		StartSeconds = FPlatformTime::Seconds();
		PostPIEStartedHandle = FEditorDelegates::PostPIEStarted.AddRaw(this, &FShotRunner::OnPostPIEStarted);
		EndPIEHandle = FEditorDelegates::EndPIE.AddRaw(this, &FShotRunner::OnEndPIE);

		UE_LOG(LogTheatreRender, Display, TEXT("Shot '%s': stage [%d, %d] local [%d, %d] camera '%s' %dx%d -> '%s'. Requesting PIE..."),
			*Job.Shot.Name, Job.Shot.StageRange.First, Job.Shot.StageRange.Last, Job.Shot.LocalRange.First, Job.Shot.LocalRange.Last,
			*Job.Shot.Camera.RenderPrimPath, Job.Shot.Output.Resolution.X, Job.Shot.Output.Resolution.Y, *Job.ExrDir);

		GEditor->RequestPlaySession(Params);   // async, next editor tick (EditorEngine.h:1816-1817)
		return true;
	}

	void FShotRunner::Cancel()
	{
		if (!bBusy || bCancelRequested)
		{
			return;
		}
		bCancelRequested = true;
		UE_LOG(LogTheatreRender, Warning, TEXT("Shot '%s': cancel requested."), *Job.Shot.Name);
		if (Pipeline)
		{
			Pipeline->RequestShutdown(/*bIsError*/ true);   // graceful (MoviePipelineInProcessExecutor.cpp:213-214)
		}
		else if (GEditor && GEditor->IsPlaySessionInProgress())
		{
			GEditor->RequestEndPlayMap();
		}
	}

	void FShotRunner::Abort(const FString& InReason)
	{
		if (!bBusy)
		{
			return;
		}
		if (AbortReason.IsEmpty())
		{
			AbortReason = InReason;
		}
		if (Pipeline)
		{
			Pipeline->RequestShutdown(/*bIsError*/ true);
		}
		else if (GEditor && GEditor->IsPlaySessionInProgress())
		{
			GEditor->RequestEndPlayMap();
		}
	}

	void FShotRunner::OnPostPIEStarted(bool /*bIsSimulating*/)
	{
		FEditorDelegates::PostPIEStarted.Remove(PostPIEStartedHandle);
		PostPIEStartedHandle.Reset();

		UWorld* FoundWorld = nullptr;
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (Context.WorldType == EWorldType::PIE)
			{
				FoundWorld = Context.World();
			}
		}
		if (!FoundWorld)
		{
			UE_LOG(LogTheatreRender, Error, TEXT("PostPIEStarted fired but no PIE world was found."));
			GEditor->RequestEndPlayMap();
			return;
		}

		PIEWorld = FoundWorld;
		DeferredStartFramesRemaining = DeferredStartFrames;
		BeginFrameHandle = FCoreDelegates::OnBeginFrame.AddRaw(this, &FShotRunner::OnBeginFrameDeferredStart);
	}

	void FShotRunner::OnBeginFrameDeferredStart()
	{
		if (--DeferredStartFramesRemaining > 0)
		{
			return;
		}
		FCoreDelegates::OnBeginFrame.Remove(BeginFrameHandle);   // safe during broadcast (MulticastDelegateBase.h:295-312)
		BeginFrameHandle.Reset();

		UWorld* World = PIEWorld.Get();
		if (!World || bCancelRequested || !AbortReason.IsEmpty())
		{
			GEditor->RequestEndPlayMap();
			return;
		}
		StartPipeline(World);
	}

	void FShotRunner::StartPipeline(UWorld* InPIEWorld)
	{
		// The world must be in the pipeline's outer chain (MovieGraphPipeline.cpp:91; MoviePipelinePIEExecutor.cpp:301).
		Pipeline = NewObject<UMovieGraphPipeline>(InPIEWorld, UMovieGraphPipeline::StaticClass(), NAME_None, RF_Transient);
		PipelineFinishedHandle = Pipeline->OnMoviePipelineWorkFinished().AddRaw(this, &FShotRunner::OnPipelineFinished);

		// Only the data source is replaced (defaults: MovieGraphDataTypes.cpp:11-17, bRenderViewport = false).
		FMovieGraphInitConfig InitConfig;
		InitConfig.DataSourceClass = UTheatreRenderDataSource::StaticClass();

		// On a setup failure Initialize runs straight to Finished and fires OnPipelineFinished synchronously
		// (MovieGraphPipeline.cpp:175-186). Nothing after this line may assume the render is running.
		UMovieGraphPipeline* LocalPipeline = Pipeline;
		LocalPipeline->Initialize(ExecutorJob, InitConfig);
	}

	void FShotRunner::OnPipelineFinished(FMoviePipelineOutputData InOutputData)
	{
		bPipelineReportedFinish = true;
		if (Pipeline)
		{
			Pipeline->OnMoviePipelineWorkFinished().Remove(PipelineFinishedHandle);
		}
		PipelineFinishedHandle.Reset();

		Result.Stats = GetMutableShotStats();
		Result.RenderSeconds = FPlatformTime::Seconds() - StartSeconds;

		// Collect every file MRQ wrote; delete the priming frames' (ADR 59 carve-out: this run's own files, own v###, before
		// the marker). Priming frames are numbered below localRange.first.
		TArray<FString> Kept;
		TArray<FString> Failures;
		for (const FMovieGraphRenderOutputData& ShotData : InOutputData.GraphData)
		{
			for (const TPair<FMovieGraphRenderDataIdentifier, FMovieGraphRenderLayerOutputData>& Layer : ShotData.RenderLayerData)
			{
				for (const FString& Path : Layer.Value.FilePaths)
				{
					const int32 Frame = FrameNumberFromPath(Path);
					if (Frame != INDEX_NONE && Frame < Job.Shot.LocalRange.First)
					{
						if (IFileManager::Get().Delete(*Path, /*bRequireExists*/ false, /*bEvenReadOnly*/ true))
						{
							++Result.PrimingFilesDeleted;
						}
						else
						{
							Failures.Add(FString::Printf(TEXT("could not delete priming frame %s"), *Path));
						}
						continue;
					}
					Kept.AddUnique(Path);
				}
			}
		}
		Kept.Sort();

		// Colour tags (ADR 65), read from the stage this shot rendered (PIE is still up). They feed the per-colour matte layers and the
		// theatre/tags header in the rewrite below, and {v###}/render.usda. A tag problem never fails the shot: the beauty and
		// the mattes are still right, only the colour metadata would be missing.
		FShotTags Tags;
		{
			AUsdStageActor* StageActor = nullptr;
			if (UWorld* World = PIEWorld.Get())
			{
				for (TActorIterator<AUsdStageActor> It(World); It; ++It)
				{
					StageActor = *It;
					break;
				}
			}
			FString TagError;
			if (!StageActor)
			{
				UE_LOG(LogTheatreRender, Warning, TEXT("Shot '%s': no USD stage actor in the PIE world; no colour tags."), *Job.Shot.Name);
			}
			else if (!CollectShotTags(*StageActor, Tags, TagError))
			{
				UE_LOG(LogTheatreRender, Warning, TEXT("Shot '%s': colour tags skipped: %s"), *Job.Shot.Name, *TagError);
			}
			else if (!WriteRenderUsda(FPaths::Combine(Job.OutputDir, TEXT("render.usda")), Job.Shot.Name, Tags, TagError))
			{
				UE_LOG(LogTheatreRender, Warning, TEXT("Shot '%s': %s"), *Job.Shot.Name, *TagError);
			}
		}

		// EXR conventions ("5. yes and yes"), parallel across frames (about 37 ms/frame vs 540 single-threaded, 2026-10-01).
		// Any failure fails the shot: a frame left in MRQ's raw layout would break comp scripts.
		const double ConventionStart = FPlatformTime::Seconds();
		std::atomic<int32> Converted{0};
		FCriticalSection FailureLock;
		FString TagColourSkipped;	// first reason a frame got no tagColour part; one warning per shot
		FDepthRange ShotDepth;		// the depth_preview / depth PNG scaling: one range for the whole shot, so it does not flicker
		// Each frame is fully decoded, rebuilt and re-encoded in memory: beauty (8) + depth (4) + normal (16) + three
		// Cryptomatte parts (48, read then dropped) + depth_preview (6) + matte layers (8 each) bytes per pixel, held twice while writing. Bound the frames in flight
		// to half the free physical memory so a 4K shot on a many-core node cannot exhaust it.
		const int64 FrameBytes = FMath::Max<int64>(1, int64(Job.Shot.Output.Resolution.X) * int64(Job.Shot.Output.Resolution.Y) * 168);
		const int64 Budget = int64(FPlatformMemory::GetStats().AvailablePhysical / 2);
		const int32 MaxWorkers = FMath::Max(1, FTaskGraphInterface::Get().GetNumWorkerThreads() + 1);
		const int32 InFlight = int32(FMath::Clamp<int64>(Budget / FrameBytes, 1, MaxWorkers));
		// The shot's depth range first (depth part only), so every frame's depth_preview uses the same scale.
		ParallelFor(Kept.Num(), [&](int32 Index)
		{
			if (!Kept[Index].EndsWith(TEXT(".exr")))
			{
				return;
			}
			FDepthRange FrameDepth;
			FString Error;
			const bool bScanned = ScanExrDepthRange(Kept[Index], FrameDepth, Error);
			FScopeLock Lock(&FailureLock);
			if (bScanned)
			{
				ShotDepth.Add(FrameDepth);
			}
			else
			{
				UE_LOG(LogTheatreRender, Warning, TEXT("Shot '%s': depth scan: %s"), *Job.Shot.Name, *Error);
			}
		});
		for (int32 Start = 0; Start < Kept.Num(); Start += InFlight)
		{
			ParallelFor(FMath::Min(InFlight, Kept.Num() - Start), [&](int32 Local)
			{
				const int32 Index = Start + Local;
				if (!Kept[Index].EndsWith(TEXT(".exr")))
				{
					return;
				}
				FString Error;
				FString Skipped;
				if (RewriteExrToTheatreConvention(Kept[Index], &Tags, Error, &Skipped, &ShotDepth, &Job.Passes))
				{
					++Converted;
				}
				else
				{
					FScopeLock Lock(&FailureLock);
					Failures.Add(Error);
				}
				if (!Skipped.IsEmpty())
				{
					FScopeLock Lock(&FailureLock);
					if (TagColourSkipped.IsEmpty())
					{
						TagColourSkipped = FString::Printf(TEXT("%s: %s"), *FPaths::GetCleanFilename(Kept[Index]), *Skipped);
					}
				}
			});
		}
		if (!TagColourSkipped.IsEmpty())
		{
			// Not a failure: beauty and the mattes are fine. But a shot missing its tag mattes must not pass silently.
			UE_LOG(LogTheatreRender, Warning, TEXT("Shot '%s': no tag matte layers written (first: %s)."), *Job.Shot.Name, *TagColourSkipped);
		}
		Result.ConventionRewrites = Converted.load();
		Result.FilesKept = Kept.Num();
		if (Kept.Num() > 0)
		{
			Result.FirstFile = Kept[0];
			Result.LastFile = Kept.Last();
		}
		UE_LOG(LogTheatreRender, Display, TEXT("Shot '%s': %d file(s) kept, %d priming deleted, %d rewritten to the Theatre convention in %.2f s."),
			*Job.Shot.Name, Kept.Num(), Result.PrimingFilesDeleted, Result.ConventionRewrites, FPlatformTime::Seconds() - ConventionStart);

		// PNG (preset.imageFormat "png"): every layer of every frame becomes its own PNG under png/{layer}/, then the EXR,
		// now only an intermediate, is deleted. Only after a clean rewrite: a frame that failed it stays as EXR for diagnosis.
		if (Job.bExportPng && Failures.IsEmpty() && !Kept.IsEmpty())
		{
			const double PngStart = FPlatformTime::Seconds();
			FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));	// game thread; the workers only look it up

			// Tag layer -> its colour as authored (sRGB), so the PNG matte is exactly the palette swatch.
			TMap<FString, FColor> LayerColours;
			for (const TPair<FString, FRenderTag>& Pair : Tags.Tagged)
			{
				LayerColours.Add(Pair.Value.Layer, FColor::FromHex(Pair.Value.Hex));
			}

			FString DepthError;
			if ((Job.Passes.IsEmpty() || Job.Passes.Contains(TEXT("depth"))) && !WritePngDepthRange(Job.PngDir, ShotDepth, DepthError))
			{
				Failures.Add(DepthError);
			}
			std::atomic<int32> PngFiles{0};
			TArray<FString> PngFirstLast;
			PngFirstLast.SetNum(Kept.Num());
			for (int32 Start = 0; Start < Kept.Num(); Start += InFlight)
			{
				ParallelFor(FMath::Min(InFlight, Kept.Num() - Start), [&](int32 Local)
				{
					const int32 Index = Start + Local;
					if (!Kept[Index].EndsWith(TEXT(".exr")))
					{
						return;
					}
					TArray<FString> Files;
					FString Error;
					if (!ExportExrLayersToPng(Kept[Index], Job.PngDir, ShotDepth, LayerColours, Files, Error))
					{
						FScopeLock Lock(&FailureLock);
						Failures.Add(Error);
						return;
					}
					PngFiles += Files.Num();
					const FString* Beauty = Files.FindByPredicate([](const FString& File) { return File.Contains(TEXT("/beauty/")); });
					PngFirstLast[Index] = Beauty ? *Beauty : (Files.IsEmpty() ? FString() : Files[0]);	// no beauty when it was not selected
					if (!IFileManager::Get().Delete(*Kept[Index], /*bRequireExists*/ false, /*bEvenReadOnly*/ true))
					{
						FScopeLock Lock(&FailureLock);
						Failures.Add(FString::Printf(TEXT("could not delete the intermediate %s"), *Kept[Index]));
					}
				});
			}
			Result.PngFilesWritten = PngFiles.load();
			if (Failures.IsEmpty())
			{
				IFileManager::Get().DeleteDirectory(*Job.ExrDir, /*bRequireExists*/ false, /*bTree*/ false);	// empty by now
				Result.FirstFile = PngFirstLast[0];
				Result.LastFile = PngFirstLast.Last();
			}
			UE_LOG(LogTheatreRender, Display, TEXT("Shot '%s': %d PNG file(s) written to '%s' in %.2f s (depth %s)."), *Job.Shot.Name,
				Result.PngFilesWritten, *Job.PngDir, FPlatformTime::Seconds() - PngStart,
				ShotDepth.IsEmpty() ? TEXT("empty") : *FString::Printf(TEXT("%.1f..%.1f cm"), ShotDepth.Near, ShotDepth.Far));
		}

		// One EXR per frame (multi-layer): anything else is a short or padded render.
		const int32 Expected = Job.Shot.LocalRange.Num();
		if (InOutputData.bSuccess && Kept.Num() != Expected)
		{
			Failures.Add(FString::Printf(TEXT("expected %d frame file(s) (local %d..%d), found %d"), Expected,
				Job.Shot.LocalRange.First, Job.Shot.LocalRange.Last, Kept.Num()));
		}

		Result.bCancelled = bCancelRequested;
		Result.bSuccess = InOutputData.bSuccess && Failures.IsEmpty() && !bCancelRequested && AbortReason.IsEmpty();
		if (bCancelRequested)
		{
			Result.Reason = TEXT("cancelled (cancel.request)");
		}
		else if (!AbortReason.IsEmpty())
		{
			Result.Reason = AbortReason;
		}
		else if (!InOutputData.bSuccess)
		{
			Result.Reason = TEXT("pipeline reported bSuccess=false (see LogTheatreRender / LogMovieRenderPipeline)");
		}
		else if (!Failures.IsEmpty())
		{
			Result.Reason = FString::Printf(TEXT("%d post-render failure(s): %s"), Failures.Num(), *Failures[0]);
		}
		for (const FString& Failure : Failures)
		{
			UE_LOG(LogTheatreRender, Error, TEXT("Shot '%s': %s"), *Job.Shot.Name, *Failure);
		}

		// The pipeline already shut itself down (MoviePipelineBase.h:63-70). End PIE next; drop the pipeline in OnEndPIE.
		if (!bEndingPIE)
		{
			GEditor->RequestEndPlayMap();
		}
	}

	void FShotRunner::OnEndPIE(bool /*bIsSimulating*/)
	{
		TGuardValue<bool> EndingPIEGuard(bEndingPIE, true);

		if (Pipeline && Pipeline->GetPipelineState() != EMovieRenderPipelineState::Finished)
		{
			// PIE ended mid-render: flush what's done (MoviePipelinePIEExecutor.cpp:513-520).
			UE_LOG(LogTheatreRender, Warning, TEXT("PIE ended while the pipeline was still active; stalling for full shutdown."));
			Pipeline->Shutdown(/*bIsError*/ true);
		}
		if (!bPipelineReportedFinish)
		{
			Result.bSuccess = false;
			Result.bCancelled = bCancelRequested;
			Result.Reason = bCancelRequested ? FString(TEXT("cancelled before the pipeline started"))
				: !AbortReason.IsEmpty() ? AbortReason
				: FString(TEXT("PIE ended without the pipeline reporting completion"));
			Result.Stats = GetMutableShotStats();
			Result.RenderSeconds = FPlatformTime::Seconds() - StartSeconds;
		}

		const FShotResult Finished = Result;
		// Drop the PIE-outered pipeline now or it leaks the PIE world across GC (MoviePipelinePIEExecutor.cpp:534-536).
		ResetState();
		if (OnFinished)
		{
			OnFinished(Finished);   // inside the EndPIE broadcast: the driver only records and acts on its next tick
		}
	}

	void FShotRunner::UnbindAll()
	{
		if (PostPIEStartedHandle.IsValid())
		{
			FEditorDelegates::PostPIEStarted.Remove(PostPIEStartedHandle);
			PostPIEStartedHandle.Reset();
		}
		if (EndPIEHandle.IsValid())
		{
			FEditorDelegates::EndPIE.Remove(EndPIEHandle);
			EndPIEHandle.Reset();
		}
		if (BeginFrameHandle.IsValid())
		{
			FCoreDelegates::OnBeginFrame.Remove(BeginFrameHandle);
			BeginFrameHandle.Reset();
		}
		if (PipelineFinishedHandle.IsValid())
		{
			if (Pipeline)
			{
				Pipeline->OnMoviePipelineWorkFinished().Remove(PipelineFinishedHandle);
			}
			PipelineFinishedHandle.Reset();
		}
	}

	void FShotRunner::ResetState()
	{
		UnbindAll();
		if (bChangedFixedTimeStep)
		{
			FApp::SetUseFixedTimeStep(bPrevUseFixedTimeStep);
			FApp::SetFixedDeltaTime(PrevFixedDeltaTime);
			bChangedFixedTimeStep = false;
		}
		ClearActiveShot();
		if (const TSharedPtr<SWindow> Window = PreviewWindow.Pin(); Window && FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef());
		}
		PreviewWindow.Reset();
		Pipeline = nullptr;
		ExecutorJob = nullptr;
		Graph = nullptr;
		PIEWorld.Reset();
		DeferredStartFramesRemaining = 0;
		bBusy = false;
	}
}
