// Fill out your copyright notice in the Description page of Project Settings.


#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreVCamTake.h"

#include "FileHelpers.h"
#include "Actors/TheatreActor.h"
#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreScene.h"
#include "TimelineObjects/TheatreShots.h"
#include "Subsystems/EditorActorSubsystem.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "HAL/FileManager.h"
#include "EngineUtils.h"
#include "USDStageActor.h"
#include "TimelineObjects/TheatreTakeBase.h"
#include "Framework/Application/SlateApplication.h"
#include "TimelineObjects/TimelineUSDHelpers.h"
#include "USDStageActor.h"
#include "Editor.h"
#include "LevelEditorViewport.h"
#include "ITheatreViewportService.h"
#include "TheatreStatics.h"
#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreGenAnimDispatch.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "ObjectTools.h"
#include "TimelineObjects/TheatreVCamTake.h"
#include "Misc/Paths.h"
#include "HAL/IConsoleManager.h"
#include "Dom/JsonObject.h"
#include "Widgets/STheatreToast.h"

#include "CineCameraActor.h"
#include "CineCameraComponent.h"
//#include "LevelEditorViewportClient.h"
//#include "LevelEditorViewport.h"
#include "UsdWrappers/UsdStage.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdPrim.h"
#include "UnrealUSDWrapper.h"
#include "Usd/TheatreSceneFormat.h"
#include "Usd/TheatreSceneDataLoad.h"
#include "Usd/TheatreSceneDataSave.h"
#include "Systems/TheatreShotsFromCatalog.h"


namespace TheatreTimelineShotFolders
{
	/**
	 * A path stored by a shot copied from {SeqDir}/{SourceName}/ to {SeqDir}/{NewName}/ (duplicate, rename): a path into
	 * the source folder points at the same place in the new one, with a shot-named file ({Seq}_{Source}.usda,
	 * {Seq}_{Source}_*) renamed as stagelib.duplicate_shot_files renames it; any other path is returned unchanged.
	 * SeqDir normalized (forward slashes). Shared by CreateDuplicateShotAsset (format 2) and the format-3 apply.
	 */
	FString RetargetIntoShotFolder(const FString& Path, const FString& SeqDir, const FString& SeqName, const FString& SourceName,
		const FString& NewName)
	{
		const FString SourceDir = SeqDir / SourceName;
		const FString NewDir = SeqDir / NewName;
		const FString SourceBase = SeqName + TEXT("_") + SourceName;
		const FString NewBase = SeqName + TEXT("_") + NewName;
		FString Normalized = Path;
		FPaths::NormalizeFilename(Normalized);
		if (!Normalized.StartsWith(SourceDir + TEXT("/"), ESearchCase::IgnoreCase))
		{
			return Path;
		}
		const FString Relative = Normalized.RightChop(SourceDir.Len() + 1);
		FString File = FPaths::GetCleanFilename(Relative);
		if (File.Equals(SourceBase + TEXT(".usda"), ESearchCase::IgnoreCase))
		{
			File = NewBase + TEXT(".usda");
		}
		else if (File.StartsWith(SourceBase + TEXT("_"), ESearchCase::IgnoreCase))
		{
			File = NewBase + File.RightChop(SourceBase.Len());
		}
		const FString Folder = FPaths::GetPath(Relative);
		return Folder.IsEmpty() ? NewDir / File : NewDir / Folder / File;
	}
}

void UTheatreTimeline::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	TimeSliderRange.SetLowerBound(StartFrame);
	TimeSliderRange.SetUpperBound(EndFrame);
}

void UTheatreTimeline::Deinitialize()
{
	InvalidateEvaluations();

	if (AUsdStageActor* Stage = ObservedStageActor.Get())
	{
		Stage->OnPrimChanged.Remove(PrimChangedHandle);
		Stage->OnPreStageChanged.Remove(PreStageChangedHandle);
	}
	PrimChangedHandle.Reset();
	PreStageChangedHandle.Reset();
	ObservedStageActor = nullptr;

	Super::Deinitialize();
}

void UTheatreTimeline::Tick(float DeltaTime)
{
	// Drain results to avoid queue growth
	ProcessEvaluationResults();
	
	if (CurrentPlaybackState == ETheatrePlaybackState::Stopped)
		return;
	
	if (TargetFrameRate <= 0.f)
		return;
	
	const float FixedStep = (1.f / TargetFrameRate) / FMath::Max(PlayRate, KINDA_SMALL_NUMBER);
	TrackedDeltaTime += DeltaTime;

	// Drop frames instead of catching up (lead 2026-11-04: "cap the catch-up loop, drop frames instead"). Every step below
	// re-evaluates the stage, and only the LAST one is ever rendered (the fractional ApplyFrame after the loop overrides it), so
	// stepping through every missed frame bought nothing on screen and spiralled once one step cost more than a frame (~41 ms
	// at 24 fps: the next Tick owed even more steps). Jump to the frame before the one due, then the loop takes one real step.
	// NOT while a capture samples on OnTheatreTimeChanged (waypoint recording holds FrameExactHolds): it needs every frame. Camera
	// and VCam recordings sample once per render frame at OnEndFrame, so they never needed the catch-up.
	// The step after a jump broadcasts (JumpFrom, CurrentFrame): listeners see the whole span that was played.
	FFrameNumber JumpFrom = CurrentFrame;
	const int32 StepsDue = FMath::FloorToInt32(TrackedDeltaTime / FixedStep);
	if (StepsDue > 1 && !NeedsEveryFrame())
	{
		const int32 Skip = FMath::Min(StepsDue - 1, FMath::Max(0, EndFrame.Value - 1 - CurrentFrame.Value));
		CurrentFrame.Value += Skip;
		TrackedDeltaTime = FMath::Max(TrackedDeltaTime - Skip * FixedStep, FixedStep);	// float rounding must not eat the real step
		UE_LOG(LogTemp, Verbose, TEXT("[TheatreTimeline] dropped %d frame(s)"), Skip);
	}

	// Fixed step advancement
	while (TrackedDeltaTime >= FixedStep)
	{
		TrackedDeltaTime -= FixedStep;
		const FFrameNumber PreviousFrame = JumpFrom;
		++CurrentFrame;
		JumpFrom = CurrentFrame;

		// Per explicit user report ("the character animation is appearing a bit behind [the
		// camera] ... very subtle ... however on preview it appears smooth"): the stage MUST land
		// on THIS frame's value BEFORE OnTheatreTimeChanged broadcasts below -- FCameraCaptureWorker
		// ::TimelineTick (bound to that delegate) samples the camera's CURRENT position/rotation for
		// the take, and Follow's own live tracking (FCameraLiveOperationContext::
		// ApplyMovementAndRotation) reads the target's CURRENT bounding box -- both need "current"
		// to mean "as of THIS frame", not "as of whatever the PREVIOUS Tick() call last set" (which
		// is what happened when this SetTime() call only existed after the whole loop, further
		// down). Live preview never showed this: Follow re-reads the target's position every render
		// tick and self-corrects continuously, so a transient one-frame-stale reference never
		// accumulates into anything visible -- but baking that same staleness into a recorded take
		// turns it into a fixed, deterministic one-frame lag that replays identically every time.
		// (FCameraCaptureWorker no longer samples on this broadcast -- it now samples once per render
		// frame at OnEndFrame against GetLastEvaluatedTimeCode(); see FCameraCaptureWorker::SampleCamera.
		// Other OnTheatreTimeChanged listeners, e.g. FVCamCaptureWorker, still rely on this ordering.)
		ApplyFrame(CurrentFrame.Value);

		OnTheatreTimeChanged.Broadcast(PreviousFrame, CurrentFrame);
		if (CurrentFrame >= EndFrame)
		{
			Pause();
			break;
		}
	}

	// Per explicit user report ("camera movement appears smooth but the animated character is
	// jittering [when tracked by Follow/Look Lock]"): CurrentUsdStage->SetTime() used to be called
	// only from INSIDE the while loop above, i.e. only on a whole-frame boundary at the fixed
	// TargetFrameRate (24fps) -- so a USD-driven character's world position only actually changed
	// 24 times a second no matter how fast the viewport rendered. That was invisible with a static
	// camera (nothing to beat against), but Follow/Look Lock re-sample the target's live position
	// every RENDER tick and track it continuously (Follow's own VInterpTo easing, Look Lock's native
	// RInterpTo) -- two independently-updating rates (24fps stepped target vs. every-render-frame
	// tracker) beating against each other reads as jitter, even though each one is individually
	// smooth. Fix: re-evaluate the stage with a CONTINUOUSLY advancing, fractional time code every
	// Tick (this function already runs once per render frame), not just on whole-frame boundaries --
	// USD linearly interpolates a time-sampled attribute between its bracketing keys for any
	// non-integer UsdTimeCode, so the character's position now advances smoothly at render rate
	// instead of stepping at 24fps. CurrentFrame itself, and everything keyed off the discrete
	// OnTheatreTimeChanged broadcast above (recording, the EndFrame/Pause check), is completely
	// unaffected -- only the stage's OWN time-evaluation cadence changes. Goes through ApplyFrame so
	// takes re-apply at CurrentFrame after the stage moves, as on every other path.
	// Skip if EndFrame just paused playback so the stage lands exactly on EndFrame's integer time
	// with no fractional overshoot.
	if (CurrentPlaybackState == ETheatrePlaybackState::Playing)
	{
		const float FractionalFrame = CurrentFrame.Value + (TrackedDeltaTime / FixedStep);
		ApplyFrame(FractionalFrame);
	}
}

bool UTheatreTimeline::NeedsEveryFrame() const
{
	// Only captures that sample on OnTheatreTimeChanged hold this (waypoint). Camera / VCam captures sample per render frame at
	// OnEndFrame against GetLastEvaluatedTimeCode (FVCamCaptureWorker::TimelineTick is a no-op), so they must NOT block dropping:
	// that would bring the catch-up spiral back exactly while an operator records.
	return FrameExactHolds > 0;
}

void UTheatreTimeline::ApplyFrame(float StageTimeCode)
{
	RefreshStageTime(StageTimeCode);

	// Dispatch playback evaluations for baked actors
	DispatchEvaluations(CurrentFrame);
}

void UTheatreTimeline::RefreshStageTime(float TimeCode)
{
	// Per explicit user report ("when Follow is enabled and I hit recording, nothing happens when
	// I play the recording after... I want the timeline to play the animations when I hit
	// recording"): re-evaluates the stage at TimeCode, but shields whichever actor is actively
	// being recorded (if any) from having ITS OWN gamepad-driven pose stomped by this same call,
	// so the recording camera is protected identically on every path, and everything ELSE
	// (characters, other cameras) always animates normally regardless of recording.
	if (!CurrentUsdStage)
	{
		return;
	}
	AActor* RecordingCameraActor = UTheatreCameraTake::GetRecordingCameraActor();
	TOptional<FVector> CachedLocation;
	TOptional<FRotator> CachedRotation;
	// The lens too: re-recording a take OVERWRITES it, and until the new recording commits the OLD take
	// is still composed -- its focusDistance / focal-length samples would otherwise drive the camera
	// every frame, fighting the operator and getting baked into the new take.
	UCineCameraComponent* RecordingCine = RecordingCameraActor ? RecordingCameraActor->FindComponentByClass<UCineCameraComponent>() : nullptr;
	FCameraFocusSettings CachedFocus;
	float CachedFocalLength = 0.f, CachedAperture = 0.f;
	if (RecordingCameraActor)
	{
		CachedLocation = RecordingCameraActor->GetActorLocation();
		CachedRotation = RecordingCameraActor->GetActorRotation();
	}
	if (RecordingCine)
	{
		CachedFocus = RecordingCine->FocusSettings;
		CachedFocalLength = RecordingCine->CurrentFocalLength;
		CachedAperture = RecordingCine->CurrentAperture;
	}

	// With a scene draft, the timeline's frame is shown from where its shot sits in the saved playlist.
	CurrentUsdStage->SetTime(MapSceneDraftTime(TimeCode, ShownSceneDraftGap));
	LastEvaluatedTimeCode = TimeCode;

	if (RecordingCameraActor && CachedLocation.IsSet())
	{
		RecordingCameraActor->SetActorLocation(CachedLocation.GetValue());
		RecordingCameraActor->SetActorRotation(CachedRotation.GetValue());
	}
	if (RecordingCine && IsValid(RecordingCine))
	{
		RecordingCine->FocusSettings = CachedFocus;
		RecordingCine->SetCurrentFocalLength(CachedFocalLength);
		RecordingCine->SetCurrentAperture(CachedAperture);
	}
}

void UTheatreTimeline::Play()
{
	if (CurrentPlaybackState == ETheatrePlaybackState::Playing)
		return;
	
	InvalidateEvaluations();
	
	if (CurrentFrame >= EndFrame)
	{
		SetCurrentTime(StartFrame);
	}
	
	// Start whole: a leftover sub-frame remainder from the previous playback made the first Tick jump a
	// frame early (and the first fractional stage time land between frames).
	TrackedDeltaTime = 0.f;
	CurrentPlaybackState = ETheatrePlaybackState::Playing;
	OnTheatrePlaybackStateChanged.Broadcast(ETheatrePlaybackState::Stopped, CurrentPlaybackState);
	DispatchPlaybackStarted();
}

void UTheatreTimeline::DispatchPlaybackStarted()
{
	// Resolved from the active flag at the moment playback starts, rather than kept as a per-take
	// subscription, so which take records can never disagree with which take is active.
	if (!CurrentShot)
		return;

	for (const FString& Prim : CurrentShot->ShotPrims)
	{
		if (UTheatreTakeBase* Take = CurrentShot->GetActiveTakeForPrim(Prim))
		{
			Take->OnPlaybackStarted();
		}
	}
}

void UTheatreTimeline::Pause()
{
	if (CurrentPlaybackState == ETheatrePlaybackState::Stopped)
		return;
	
	InvalidateEvaluations();
	CurrentPlaybackState = ETheatrePlaybackState::Stopped;
	OnTheatrePlaybackStateChanged.Broadcast(ETheatrePlaybackState::Playing, CurrentPlaybackState);
}

void UTheatreTimeline::Rewind()
{
	Pause();
	SetCurrentTime(StartFrame);
}

void UTheatreTimeline::Stop()
{
	Rewind();
}

void UTheatreTimeline::SetCurrentTime(FFrameNumber InFrame)
{
	if (InFrame == CurrentFrame || CurrentPlaybackState == ETheatrePlaybackState::Playing)
		return;
	
	InvalidateEvaluations();
	FFrameNumber PreviousFrame = CurrentFrame;
	CurrentFrame = InFrame;
	ApplyFrame(CurrentFrame.Value);
	OnTheatreTimeChanged.Broadcast(PreviousFrame, CurrentFrame);
}

void UTheatreTimeline::SetPreviewTake(UTheatreTakeBase* Take)
{
	PreviewTake = Take;
}

void UTheatreTimeline::ReevaluateCurrentFrame()
{
	DispatchEvaluations(CurrentFrame);
}

void UTheatreTimeline::PreviewFrame(FFrameNumber Frame)
{
	if (CurrentPlaybackState == ETheatrePlaybackState::Playing)
		return;

	InvalidateEvaluations();
	bFramePreviewActive = true;
	RefreshStageTime(Frame.Value);
	DispatchEvaluations(Frame);
}

void UTheatreTimeline::ClearFramePreview()
{
	if (!bFramePreviewActive)
		return;

	bFramePreviewActive = false;
	InvalidateEvaluations();
	ApplyFrame(CurrentFrame.Value);
}

UTheatreTakeBase* UTheatreTimeline::GetEvaluatedTakeForPrim(const UTheatreShots* Shot, const FString& Prim) const
{
	UTheatreTakeBase* Preview = PreviewTake.Get();
	if (Preview && Preview->GetParentShot().Get() == Shot && Preview->GetParentPrimPath() == Prim)
	{
		return Preview;
	}

	return Shot ? Shot->GetActiveTakeForPrim(Prim).Get() : nullptr;
}

void UTheatreTimeline::SetStartFrame(FFrameNumber NewStartFrame)
{
	StartFrame = NewStartFrame;
	if (CurrentShot)
	{
		CurrentShot->StartFrame = NewStartFrame;
	}
	else if (CurrentScene)
	{
		CurrentScene->Modify();
		CurrentScene->SetStartFrame(NewStartFrame);
		SaveScenePackage(); // per spin/drag tick: the scene asset only, never USD
	}
}

void UTheatreTimeline::SetEndFrame(FFrameNumber NewEndFrame)
{
	EndFrame = NewEndFrame;
	if (CurrentShot)
	{
		CurrentShot->ShotDuration = (NewEndFrame - CurrentShot->ShotStartFrame).Value / TargetFrameRate;
		CurrentShot->SetEndFrame();
	}
	else if (CurrentScene)
	{
		CurrentScene->Modify();
		CurrentScene->SetEndFrame(NewEndFrame);
		SaveScenePackage(); // per spin/drag tick: the scene asset only, never USD
	}
}

void UTheatreTimeline::SetViewRange(FFrameNumberRange NewRange)
{
	ViewRange = NewRange;
}

void UTheatreTimeline::DispatchEvaluations(FFrameNumber InFrame)
{
	const int64 Epoch = EvaluationEpoch.GetValue();
	TWeakObjectPtr<UTheatreTimeline> WeakThis(this);
	
	if (CurrentScene)
	{
		if (CurrentShot)
		{
			for (const FString& Prim : CurrentShot->ShotPrims)
			{
				if (UTheatreTakeBase* Take = GetEvaluatedTakeForPrim(CurrentShot, Prim))
				{
					Take->Evaluate(InFrame);
				}
			}
		}
		else
		{
			for (UTheatreShots* Shot : CurrentScene->GetShots())
			{
				if (Shot)
				{
					for (const FString& Prim : Shot->ShotPrims)
					{
						if (UTheatreTakeBase* Take = GetEvaluatedTakeForPrim(Shot, Prim))
						{
							Take->Evaluate(InFrame + Shot->ShotStartFrame - Shot->StartFrame);
						}
					}
				}
			}
		}
	}
	// Copy to avoid issues if actors are added/deleted while we dispatch
	// Currently the actor <-> take map is going to be stored on the UShotAsset, so we need to fetch that info
	// from there 
	/*const TArray<TWeakObjectPtr<ATheatreReplayActorBase>> ActorsCopy = ReplayActors;
	for (const TWeakObjectPtr<ATheatreReplayActorBase> WeakActor : ActorsCopy)
	{
		if (!WeakActor.IsValid())
			continue;
		
		ATheatreReplayActorBase* Actor = WeakActor.Get();
		if (!Actor || !Actor->GetIsPlaying() || !Actor->HasBakedPlaybackData())
			continue;
		
		FTheatreActorEvaluationSnapshot Snap;
		Snap.Actor = WeakActor;
		Snap.Frame = InFrame;
		Snap.Epoch = Epoch;
		
		Async(EAsyncExecution::ThreadPool, [WeakThis, Snap]()
		{
			if (!WeakThis.IsValid())
				return;
			
			WeakThis->EvaluateSnapshot(Snap);
		});
	}*/
}

void UTheatreTimeline::EvaluateSnapshot(FTheatreActorEvaluationSnapshot Snapshot)
{
	if (!Snapshot.Actor.IsValid())
		return;
	
	ATheatreActor* Actor = Snapshot.Actor.Get();
	if (!Actor)
		return;
	
	FVector OutLoc = FVector::ZeroVector;
	/*if (!Actor->EvaluatePlaybackAtFrame(Snapshot.Frame, OutLoc))
		return;*/
	
	FTheatreEvaluationResult Result;
	Result.Actor = Snapshot.Actor;
	Result.NewLocation = OutLoc;
	Result.Epoch = Snapshot.Epoch;
	Result.bHasLocation = true;
	EvaluationResults.Enqueue(Result);
	
}

void UTheatreTimeline::ProcessEvaluationResults()
{
	FTheatreEvaluationResult Result;
	const int64 CurrentEpoch = EvaluationEpoch.GetValue();
	
	while (EvaluationResults.Dequeue(Result))
	{
		if (!Result.bHasLocation || Result.Epoch != CurrentEpoch)
			continue;
		
		if (!Result.Actor.IsValid())
			continue;
		
		/*ATheatreActor* Actor = Result.Actor.Get();
		if (!Actor || !Actor->GetIsPlaying())
			continue;
		
		Actor->ApplyPlaybackEvaluation(Result.NewLocation);*/
	}
}

void UTheatreTimeline::InvalidateEvaluations()
{
	EvaluationEpoch.Increment();
	FTheatreEvaluationResult Result;
	while (EvaluationResults.Dequeue(Result))
	{
		// Drain
	}
}

void UTheatreTimeline::AddPrimToCurrentShot(const FString& PrimPath)
{
	if (!GetCurrentShot())
		return;
	
	if (PrimPath.IsEmpty())
		return;
	
	if (GetCurrentShot()->ShotPrims.Contains(PrimPath))
	{
		return;
	}
	
	// Start modifying the shot asset
	GetCurrentShot()->Modify();
	FVector PrimLoc = FVector::ZeroVector;
	FRotator PrimRot = FRotator::ZeroRotator;
	CurrentShot->GetPrimTransforms(PrimPath, PrimLoc, PrimRot);
	UE_LOG(LogTemp, Warning, TEXT("%f %f %f"), PrimLoc.X, PrimLoc.Y, PrimLoc.Z);
	//ATheatreActor* Actor = AddActor(PrimPath, PrimLoc, PrimRot);
	CurrentShot->AddPrimToShot(PrimPath);
	//GetCurrentShot()->AddTheatreActor(Actor);
	
	// The one save (slice C2): the shot's uasset as before, or its USD scene data for a shot built from it.
	CurrentShot->SaveShot();
}

void UTheatreTimeline::OnSectionSelected(const FStructView& Section)
{
	if (!FSlateApplication::Get().GetModifierKeys().IsShiftDown())
	{
		// Silent clear: this function broadcasts once below with the final set. Broadcasting the intermediate
		// EMPTY set made listeners act on "nothing selected" first - the GenAnim card tore itself down (handles,
		// selected mark, in-progress edits) and rebuilt on every plain click, even re-clicking the same bar.
		SelectedSections.Empty();
	}
	
	if (SelectedSections.Contains(Section))
	{
		SelectedSections.Remove(Section);
	}
	else
	{
		SelectedSections.Add(Section);
	}
	
	OnSectionSelectionChanged.Broadcast();
}

const TArray<FStructView>& UTheatreTimeline::GetSelectedSections() const
{
	return SelectedSections;
}

void UTheatreTimeline::ClearSectionSelection()
{
	SelectedSections.Empty();

	// External deselects must broadcast. OnSectionSelected no longer routes through here (its intermediate
	// empty broadcast was NOT harmless - see there).
	OnSectionSelectionChanged.Broadcast();
}

ATheatreActor* UTheatreTimeline::AddActor(const FString& PrimPath, const FVector& Location, const FRotator& Rotation, bool bIsCamera/* = false*/)
{
	// Check if we already have a current shot set
	if (!GetCurrentShot())
		return nullptr;
	
	ATheatreActor* Actor = GetActorForPrim(PrimPath);
	if (Actor)
	{
		Actor->SetActorLocation(Location);
		Actor->SetActorRotation(Rotation);
		Actor->SetIsCamera(bIsCamera);
		
		return Actor;
	}
	
	// Spawned directly into the editor world, NOT via UEditorActorSubsystem::SpawnActorFromClass: that routes through
	// GEditor->AddActor, which wraps every spawn in its own "Add Actor" undo transaction - so a Ctrl+Z after entering a
	// shot deleted Theatre's own character stand-ins one by one (2026-09-26). These actors are managed by Theatre and
	// re-created on shot entry, so their creation must not be undoable. FActorSpawnParameters defaults ObjectFlags to
	// RF_Transactional, so LATER edits to a stand-in (Set Design gizmo moves) stay undoable as before.
	if (UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Actor = EditorWorld->SpawnActor<ATheatreActor>(ATheatreActor::StaticClass(), Location, Rotation, SpawnParams);
		if (Actor)
		{
			Actor->SetLinkedPrim(PrimPath);
			Actor->SetIsCamera(bIsCamera);

			return Actor;
		}
	}
	
	return nullptr;
}

ATheatreActor* UTheatreTimeline::GetActorForPrim(const FString& PrimPath)
{
	for (TActorIterator<ATheatreActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
	{
		ATheatreActor* Actor = *It;
		if (!Actor)
			continue;
		
		if (Actor->GetLinkedPrim() == PrimPath)
			return Actor;
	}
	return nullptr;
}

void UTheatreTimeline::UpdateShotActors()
{
	// CurrentShot = GetCurrentShot();
	if (!CurrentShot)
		return;
	
	for (const FString& PrimPath : CurrentShot->ShotPrims)
	{
		ATheatreActor* Actor = GetActorForPrim(PrimPath);
		if (!Actor)
		{
			FVector PrimLoc = FVector::ZeroVector;
			FRotator PrimRot = FRotator::ZeroRotator;
			CurrentShot->GetPrimTransforms(PrimPath, PrimLoc, PrimRot);
			
			// Let's solve for normal actors first, cameras can come later.
			AddActor(PrimPath, PrimLoc, PrimRot);
		}
		else
		{
			CurrentShot->AddTheatreActor(Actor);
		}
	}
}

bool UTheatreTimeline::LoadScene()
{
	const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
	
	if (SeqName.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("Context hasn't been set properly. Please launch via mvlShell."));
		return false;
	}

	// Slice C2 read half (doc 112 section S4): a sequence whose scene-data sidecar theatre_py reads gets its scene, shots
	// and takes built from USD (transient, READ-ONLY in this build). Without a sidecar - every format-2 scene - this
	// returns null after one file check and the uasset path below runs exactly as before.
	if (GEditor)
	{
		AUsdStageActor* SceneDataStage = nullptr;
		for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
		{
			SceneDataStage = *It;
			break;
		}
		if (SceneDataStage)
		{
			AUsdStageActor* PreviousStage = CurrentUsdStage;
			CurrentUsdStage = SceneDataStage;	 // FindDefaultActiveCamera reads it
			const bool bMayRebuild = !CurrentShot && !bSceneDraftActive;
			if (UTheatreScene* FromUsd = TheatreSceneData::LoadSceneFromUsd(*SceneDataStage, SeqName, CurrentScene, bMayRebuild,
				[this]() { return FindDefaultActiveCamera(); }))
			{
				CurrentScene = FromUsd;
				Shots = CurrentScene->GetShots();
				RecomputeShotStartFrame();
				StartFrame = FFrameNumber(0);
				EndFrame = GetSceneEndFrame();
				SetViewRange(FFrameNumberRange(StartFrame - 50, EndFrame + 50));
				return true;
			}
			CurrentUsdStage = PreviousStage;
		}
	}
	
	// Load by path (e.g., /Game/Data/MyAsset)
	FStringFormatNamedArguments Args;
	Args.Add("SeqName", SeqName);
	
	FString AssetPath = FString::Format(TEXT("/Game/sequences/{SeqName}/{SeqName}_master.{SeqName}_master"), Args);
	FString AssetLongPath = FString::Format(TEXT("/Game/sequences/{SeqName}/{SeqName}_master"), Args);
	UE_LOG(LogTemp, Log, TEXT("AssetPath = %s"), *AssetPath);
	
	CurrentScene = Cast<UTheatreScene>(StaticLoadObject(UTheatreScene::StaticClass(), nullptr, *AssetPath));

	if (!CurrentScene)
	{
		// This indicates that we don't have a Current Scene asset defined.
		// So, let's create one and save it to disk.
		return CreateScene(AssetLongPath);
	}
	
	// Set the CurrentUsdStage
	for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
	{
		CurrentUsdStage = *It;
		break;
	}

	if (!CurrentUsdStage)
	{
		UE_LOG(LogTemp, Error, TEXT("No USD Stage Actor found in scene"));
	}
	
	Shots = CurrentScene->GetShots();

	// The range follows the shots, as EnterSceneMode and every shot edit set it; the asset's stored range is ignored.
	RecomputeShotStartFrame();
	StartFrame = FFrameNumber(0);
	EndFrame = GetSceneEndFrame();

	SetViewRange(FFrameNumberRange(StartFrame - 50, EndFrame + 50));
	
	return true;
}

bool UTheatreTimeline::CreateScene(const FString& SceneAssetPath)
{
	const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
	if (SeqName.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("Context hasn't been set properly. Please launch via mvlShell."));
		return false;
	}
	
	if (!FPackageName::IsValidLongPackageName(SceneAssetPath))
	{
		UE_LOG(LogTemp, Error, TEXT("Package name is not valid: %s"), *SceneAssetPath);
		return false;
	}
	
	UPackage* SceneAsset = CreatePackage(*SceneAssetPath);
	if (!SceneAsset)
	{
		UE_LOG(LogTemp, Error, TEXT("Failed to create package: %s"), *SceneAssetPath);
		return false;
	}
	
	SceneAsset->FullyLoad();
	
	const EObjectFlags Flags = RF_Public | RF_Standalone | RF_Transactional;
	CurrentScene = NewObject<UTheatreScene>(
		SceneAsset,
		UTheatreScene::StaticClass(),
		*(SeqName+"_master"),
		Flags
	);
	
	if (!CurrentScene)
	{
		UE_LOG(LogTemp, Error, TEXT("Failed to create TheatreSceneAsset: %s"), *SceneAssetPath);
		return false;
	}
	CurrentScene->SetSceneName(*(SeqName+"_master"));
	
	SceneAsset->MarkPackageDirty();
	FAssetRegistryModule::AssetCreated(CurrentScene);
	
	FString PackageFilePath = FPackageName::LongPackageNameToFilename(SceneAssetPath, FPackageName::GetAssetPackageExtension());
	
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(PackageFilePath), true);
	
	// Set the CurrentUsdStage
	for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
	{
		CurrentUsdStage = *It;
		break;
	}

	if (!CurrentUsdStage)
	{
		UE_LOG(LogTemp, Error, TEXT("No USD Stage Actor found in scene"));
	}
	
	// Save the package
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = Flags;
	SaveArgs.Error = GError;
	SaveArgs.SaveFlags = SAVE_None;
	
	const bool bSaved = UPackage::SavePackage(
		SceneAsset,
		CurrentScene,
		*PackageFilePath,
		SaveArgs
	);
	
	if (!bSaved)
	{
		UE_LOG(LogTemp, Error, TEXT("Failed to save package: %s"), *PackageFilePath);
	}
	
	return bSaved;
}

void UTheatreTimeline::WriteSceneAsset()
{
	// Slice C2: a scene built from USD scene data stores nothing of its own (its shot list is derived); its shot edits
	// apply through ApplySceneDraftToSceneData, never here. The uasset copy is refreshed by the shot saves and that apply.
	if (TheatreSceneData::FindSceneDataSession(CurrentScene)
		|| TheatreSceneData::RefuseStaleUassetSave(TEXT("UTheatreTimeline::WriteSceneAsset (scene asset)")))
	{
		return;
	}
	CurrentScene->SetSourceSceneDataRevision(FString());	 // not a refresh from USD (doc 112 3.4)
	CurrentScene->MarkPackageDirty();

	TArray<UPackage*> PaksToSave;
	PaksToSave.Add(CurrentScene->GetPackage());
	UEditorLoadingAndSavingUtils::SavePackages(PaksToSave, false);
}

void UTheatreTimeline::SaveScenePackage()
{
	if (TheatreSceneData::FindSceneDataSession(CurrentScene))
	{
		return;	 // slice C2: nothing scene-level is stored for a scene built from USD scene data (see WriteSceneAsset)
	}
	CurrentScene->SetSourceSceneDataRevision(FString());	 // not a refresh from USD (doc 112 3.4)
	CurrentScene->MarkPackageDirty();
	
	TArray<UPackage*> PaksToSave;
	PaksToSave.Add(CurrentScene->GetPackage());
	if (TheatreSceneFormat::RefuseSaveIfReadOnly(TEXT("UTheatreTimeline::SaveScenePackage (scene asset)"))
		|| TheatreSceneData::RefuseStaleUassetSave(TEXT("UTheatreTimeline::SaveScenePackage (scene asset)")))
	{
		return;
	}
	UEditorLoadingAndSavingUtils::SavePackages(PaksToSave, false);
}

void UTheatreTimeline::SaveScene()
{
	if (UTheatreStatics::IsShotDesignMode() && !CurrentShot)
	{
		UE_LOG(LogTemp, Display, TEXT("[save] SaveScene skipped: scene view is view-only."));
		return;
	}

	SaveScenePackage();

	// The same USD save as the viewport toolbar's Save and autosave, in every mode (this used to save only inside a
	// shot, and without flushing the Camera Console's pending lens/settings edits first). SaveStage keeps the shot
	// guard: save_root_layer refuses a scene root in its Shot-mode form, and the sequence-layer sweep skips the root.
	AUsdStageActor* StageToSave = CurrentUsdStage;
	if (!IsValid(StageToSave) && GEditor)
	{
		for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
		{
			StageToSave = *It;
			break;
		}
	}
	if (IsValid(StageToSave))
	{
		UTheatreStatics::SaveStage(StageToSave);
	}
}


bool UTheatreTimeline::IsShotNameFree(const FString& Name) const
{
	return GetShotNameTakenReason(Name).IsEmpty();
}

FText UTheatreTimeline::GetShotNameTakenReason(const FString& Name) const
{
	const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
	FString SceneRootPath = CurrentUsdStage ? CurrentUsdStage->RootLayer.FilePath : FString();
	FPaths::NormalizeFilename(SceneRootPath);
	const FString AssetPath = FString::Printf(TEXT("/Game/sequences/%s/%s_%s"), *SeqName, *SeqName, *Name);
	const FText NameText = FText::FromString(Name);

	auto Named = [&Name](const UTheatreShots* Shot) { return Shot && Shot->ShotName.ToString() == Name; };
	if (CurrentScene && CurrentScene->GetShots().ContainsByPredicate(Named))
	{
		return NSLOCTEXT("TheatreTimeline", "ShotNameInScene", "A shot with this name already exists");
	}
	if (const TObjectPtr<UTheatreShots>* Saved = DraftSavedShots.FindByPredicate(Named))
	{
		const bool bRenamed = DraftRenames.Array().ContainsByPredicate([this, Saved](const UTheatreShots* StandIn)
		{
			const TObjectPtr<UTheatreShots>* Source = DraftSourceOf.Find(StandIn);
			return Source && *Source == *Saved;
		});
		return bRenamed
			? FText::Format(NSLOCTEXT("TheatreTimeline", "ShotNameRenamedInDraft", "{0} is renamed in your unapplied scene edits. Its old name is free once you apply them."), NameText)
			: FText::Format(NSLOCTEXT("TheatreTimeline", "ShotNameDeletedInDraft", "{0} is deleted in your unapplied scene edits. Its files stay on disk, so its name can't be used again."), NameText);
	}
	// Scene format 3 (doc 117 risk 10): the sidecar keys a shot by its sanitised name, so "sh010-1" and "sh010_1" cannot
	// both have a record - refused here, before Apply copies any file.
	const bool bSceneData = TheatreSceneData::FindSceneDataSession(CurrentScene) != nullptr;
	if (bSceneData)
	{
		const FString Leaf = TheatreSceneData::SanitisedShotLeaf(Name);
		auto Clashes = [&Name, &Leaf](const UTheatreShots* Shot)
		{
			return Shot && Shot->ShotName.ToString() != Name && TheatreSceneData::SanitisedShotLeaf(Shot->ShotName.ToString()) == Leaf;
		};
		const TObjectPtr<UTheatreShots>* Clash = CurrentScene->GetShots().FindByPredicate(Clashes);
		if (!Clash)
		{
			Clash = DraftSavedShots.FindByPredicate(Clashes);
		}
		if (Clash)
		{
			return FText::Format(NSLOCTEXT("TheatreTimeline", "ShotNameSanitisedClash", "{0} is stored under the same key as the shot {1} ('-' and '_' count as the same). Pick another name."),
				NameText, FText::FromName((*Clash)->ShotName));
		}
	}
	const FString Folder = SceneRootPath.IsEmpty() ? FString() : FPaths::GetPath(SceneRootPath) / Name;
	if (!Folder.IsEmpty() && IFileManager::Get().DirectoryExists(*Folder))
	{
		// A folder holding a shot root is a shot that left the sequence: Delete keeps its files.
		const bool bShotFolder = !SeqName.IsEmpty() && IFileManager::Get().FileExists(*(Folder / FString::Printf(TEXT("%s_%s.usda"), *SeqName, *Name)));
		return bShotFolder
			? FText::Format(NSLOCTEXT("TheatreTimeline", "ShotNameDeletedShot", "{0} was the name of a shot that has been deleted. Its files are still on disk, so the name can't be used again."), NameText)
			: FText::Format(NSLOCTEXT("TheatreTimeline", "ShotNameFolder", "The sequence folder already has a folder named {0}."), NameText);
	}
	// Scene format 3: this machine's /Game shot assets are only a copy for older builds and are not synced, so they
	// never decide whether a name is free (doc 117 risk 12: the same scene would accept a name on one machine only).
	if (!bSceneData && (FPackageName::DoesPackageExist(AssetPath) || FindPackage(nullptr, *AssetPath)))
	{
		return FText::Format(NSLOCTEXT("TheatreTimeline", "ShotNameAsset", "A shot asset named {0} already exists."), NameText);
	}
	return FText::GetEmpty();
}

FText UTheatreTimeline::GetShotNameFormatProblem(const FString& Name)
{
	if (Name.IsEmpty())
	{
		return NSLOCTEXT("TheatreTimeline", "ShotNameEmpty", "Enter a name.");
	}
	const TCHAR First = Name[0];
	if (!((First >= TEXT('A') && First <= TEXT('Z')) || (First >= TEXT('a') && First <= TEXT('z'))))
	{
		return NSLOCTEXT("TheatreTimeline", "ShotNameFirstChar", "Start with a letter (A-Z or a-z).");
	}
	for (const TCHAR Char : Name)
	{
		if (!FChar::IsAlnum(Char) && Char != TEXT('-') && Char != TEXT('_'))
		{
			return NSLOCTEXT("TheatreTimeline", "RenameInvalidName", "Use letters, digits, '-' and '_' only.");
		}
	}
	return FText::GetEmpty();
}

FString UTheatreTimeline::FindDefaultActiveCamera() const
{
	const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
	if (!CurrentUsdStage || SeqName.IsEmpty())
	{
		return FString();
	}
	const FString CamPrefix = TEXT("/world/") + SeqName + TEXT("/cameras/");
	const FString ScnCamPath = GetSceneCameraPrimPath(SeqName);
	const UE::FUsdStage& CamStage = CurrentUsdStage->GetUsdStage();
	for (const FString& Prim : UTheatreStatics::ListPrimsOnStage(CurrentUsdStage->RootLayer.FilePath))
	{
		// A real camera only: a deleted camera can leave a bare `over` under cameras/.
		const UE::FUsdPrim CamPrim = CamStage ? CamStage.GetPrimAtPath(UE::FSdfPath(*Prim)) : UE::FUsdPrim();
		if (Prim.StartsWith(CamPrefix) && !Prim.EndsWith(ScnCamPath) && CamPrim && CamPrim.IsA(TEXT("Camera")))
		{
			return Prim;
		}
	}
	return FString();
}

UTheatreShots* UTheatreTimeline::CreateNewShotAsset(const UTheatreShots* Draft, FText& OutError)
{
	const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
	const FString SceneRootPath = CurrentUsdStage ? CurrentUsdStage->RootLayer.FilePath : FString();
	const FString ShotName = Draft->ShotName.ToString();
	const FString ShotAssetPath = FString::Printf(TEXT("/Game/sequences/%s/%s_%s"), *SeqName, *SeqName, *ShotName);
	if (SeqName.IsEmpty() || SceneRootPath.IsEmpty() || !FPackageName::IsValidLongPackageName(ShotAssetPath))
	{
		OutError = FText::Format(NSLOCTEXT("TheatreTimeline", "NewShotNoContext", "{0}: no project context, USD stage or valid asset path."),
			FText::FromString(ShotName));
		return nullptr;
	}

	auto DeleteCreatedFiles = [&SceneRootPath, &ShotName]()
	{
		TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("scene_root_path"), SceneRootPath);
		Kwargs->SetStringField(TEXT("shot_name"), ShotName);
		TSharedPtr<FJsonValue> Result;
		FString Error;
		TheatreGenAnim::CallPython(TEXT("delete_shot_files"), Kwargs, Result, Error);
	};

	// 1. USD: the shot root, layout and edits layers, its clip and camera bake (create_shot via add_shot_clip). The
	// playlist is rebuilt once by ApplySceneDraft.
	const float ShotStart = static_cast<float>(Draft->ShotStartFrame.Value);
	FString PythonError;
	if (!UTheatreStatics::UpdateShotClip(SceneRootPath, ShotName, ShotStart, ShotStart + Draft->GetFrameCount() - 1,
		Draft->ActiveCamera, /*bUpdatePlaylist*/ false, &PythonError))
	{
		DeleteCreatedFiles();
		OutError = FText::Format(NSLOCTEXT("TheatreTimeline", "NewShotFilesFailed", "{0}: its files could not be created ({1})."),
			FText::FromString(ShotName), FText::FromString(PythonError));
		return nullptr;
	}

	// 2. The asset.
	UPackage* ShotAsset = CreatePackage(*ShotAssetPath);
	if (!ShotAsset)
	{
		DeleteCreatedFiles();
		OutError = FText::Format(NSLOCTEXT("TheatreTimeline", "NewShotNoPackage", "{0}: its asset package could not be created."),
			FText::FromString(ShotName));
		return nullptr;
	}
	ShotAsset->FullyLoad();

	const EObjectFlags Flags = RF_Public | RF_Standalone | RF_Transactional;
	UTheatreShots* NewShot = NewObject<UTheatreShots>(ShotAsset, UTheatreShots::StaticClass(), *(SeqName + TEXT("_") + ShotName), Flags);
	if (!NewShot)
	{
		DeleteCreatedFiles();
		OutError = FText::Format(NSLOCTEXT("TheatreTimeline", "NewShotNoAsset", "{0}: its asset could not be created."),
			FText::FromString(ShotName));
		return nullptr;
	}
	NewShot->ShotName = Draft->ShotName;
	NewShot->ActiveCamera = Draft->ActiveCamera;
	NewShot->UsdStagePath = Draft->UsdStagePath;
	NewShot->SetFrameCount(Draft->GetFrameCount());

	ShotAsset->MarkPackageDirty();
	FAssetRegistryModule::AssetCreated(NewShot);
	const FString PackageFilePath = FPackageName::LongPackageNameToFilename(ShotAssetPath, FPackageName::GetAssetPackageExtension());
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(PackageFilePath), true);
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = Flags;
	SaveArgs.Error = GError;
	SaveArgs.SaveFlags = SAVE_None;
	if (!UPackage::SavePackage(ShotAsset, NewShot, *PackageFilePath, SaveArgs))
	{
		ObjectTools::ForceDeleteObjects({NewShot}, /*ShowConfirmation*/ false);
		DeleteCreatedFiles();
		OutError = FText::Format(NSLOCTEXT("TheatreTimeline", "NewShotSaveFailed", "{0}: its asset could not be saved."),
			FText::FromString(ShotName));
		return nullptr;
	}
	return NewShot;
}

UTheatreShots* UTheatreTimeline::DraftAddShot(const FName& ShotName, float DurationSeconds, FText* OutError, const FString* KnownDefaultCamera)
{
	auto Fail = [OutError](const FText& Reason) -> UTheatreShots*
	{
		if (OutError)
		{
			*OutError = Reason;
		}
		return nullptr;
	};

	if (!CurrentScene)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DraftEditNoScene", "no scene is loaded."));
	}
	if (FText Why; TheatreSceneData::RefuseShotStructureEdit(CurrentScene, &Why))
	{
		return Fail(Why);
	}
	if (CurrentShot)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DraftEditInShot", "shots can only be edited in the scene view. Leave the shot first."));
	}
	if (!ShotName.IsNone())
	{
		const FText FormatProblem = GetShotNameFormatProblem(ShotName.ToString());
		if (!FormatProblem.IsEmpty())
		{
			return Fail(FormatProblem);
		}
	}
	if (ShotName.IsNone() || !IsShotNameFree(ShotName.ToString()))
	{
		return Fail(FText::Format(NSLOCTEXT("TheatreTimeline", "DraftAddNameTaken", "the name {0} is already used by a shot, a shot folder or a shot asset."),
			FText::FromName(ShotName)));
	}

	UTheatreShots* NewShot = NewObject<UTheatreShots>(GetTransientPackage(), NAME_None, RF_Transient);
	NewShot->ShotName = ShotName;
	// Whole frames only, so the stored length, the USD end frame and every later reader agree.
	NewShot->SetFrameCount(FMath::Max(2, FMath::RoundToInt(DurationSeconds * TargetFrameRate) + 1));
	// FindDefaultActiveCamera lists the whole stage; a batch (shots from the catalog) passes the one answer in.
	NewShot->ActiveCamera = KnownDefaultCamera ? *KnownDefaultCamera : FindDefaultActiveCamera();

	BeginSceneDraft();
	TArray<TObjectPtr<UTheatreShots>> DraftShots = CurrentScene->GetShots();
	DraftShots.Add(NewShot);
	CurrentScene->ReplaceShots(DraftShots);
	DraftNewShots.Add(NewShot);
	OnSceneDraftEdited();
	return NewShot;
}

UTheatreShots* UTheatreTimeline::DraftAddCatalogShot(const FName& ShotName, int32 FrameCount, const FString& CatalogShotId, FText* OutError,
	const FString* KnownDefaultCamera)
{
	auto Fail = [OutError](const FText& Reason) -> UTheatreShots*
	{
		if (OutError)
		{
			*OutError = Reason;
		}
		return nullptr;
	};
	// The uuid lives in the shot's scene-data record; a format-2 scene has none, so it would be silently lost there.
	if (!CurrentScene || !TheatreSceneData::FindSceneDataSession(CurrentScene))
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "CatalogShotNotSceneData", "shots from the catalog can only be created on a scene whose timeline is stored in USD (scene format 3)."));
	}
	if (FrameCount < 2)
	{
		return Fail(FText::Format(NSLOCTEXT("TheatreTimeline", "CatalogShotTooShort", "{0} would be {1} frame(s) long; a shot needs at least 2."),
			FText::FromName(ShotName), FText::AsNumber(FrameCount)));
	}
	if (CatalogShotId.IsEmpty())
	{
		return Fail(FText::Format(NSLOCTEXT("TheatreTimeline", "CatalogShotNoId", "{0} has no catalog shot id."), FText::FromName(ShotName)));
	}
	// DraftAddShot stores round(seconds x fps) + 1 frames (both ends included), so FrameCount frames = (FrameCount - 1) / fps
	// seconds - the Theatre.Shot.Create conversion (TheatreShotsFromCatalog::DraftSecondsForFrames).
	UTheatreShots* NewShot = DraftAddShot(ShotName, TheatreShotsFromCatalog::DraftSecondsForFrames(FrameCount, TargetFrameRate), OutError,
		KnownDefaultCamera);
	if (!NewShot)
	{
		return nullptr;
	}
	if (NewShot->GetFrameCount() != FrameCount)
	{
		// Never a silently different length: take the shot back out of the draft and refuse.
		const int32 Got = NewShot->GetFrameCount();
		DraftDeleteShot(NewShot);
		return Fail(FText::Format(NSLOCTEXT("TheatreTimeline", "CatalogShotFrames", "{0}: asked for {1} frames, the draft made {2}."),
			FText::FromName(ShotName), FText::AsNumber(FrameCount), FText::AsNumber(Got)));
	}
	DraftCatalogShotIds.Add(FObjectKey(NewShot), CatalogShotId);
	return NewShot;
}

TOptional<int32> UTheatreTimeline::GetSavedFrameCount(const UTheatreShots* Shot) const
{
	const int32* Count = bSceneDraftActive ? DraftSavedFrameCounts.Find(Shot) : nullptr;
	return Count ? TOptional<int32>(*Count) : TOptional<int32>();
}

void UTheatreTimeline::BeginSceneDraft()
{
	if (bSceneDraftActive || !CurrentScene)
		return;

	RecomputeShotStartFrame();
	DraftSavedShots = CurrentScene->GetShots();
	DraftSavedFrameCounts.Reset();
	DraftSavedStarts.Reset();
	for (const UTheatreShots* Shot : DraftSavedShots)
	{
		if (Shot)
		{
			DraftSavedFrameCounts.Add(Shot, Shot->GetFrameCount());
			DraftSavedStarts.Add(Shot, Shot->StartFrame);
		}
	}
	bSceneDraftActive = true;
}

void UTheatreTimeline::EndSceneDraft()
{
	bSceneDraftActive = false;
	DraftSavedShots.Reset();
	DraftSavedFrameCounts.Reset();
	DraftSavedStarts.Reset();
	DraftSourceOf.Reset();
	DraftNewShots.Reset();
	DraftRenames.Reset();
	DraftSplitOffsets.Reset();
	DraftCatalogShotIds.Reset();
}

int32 UTheatreTimeline::GetSceneDraftEditCount() const
{
	if (!bSceneDraftActive || !CurrentScene)
	{
		return 0;
	}

	int32 Changes = 0;
	TArray<const UTheatreShots*> DraftSaved;
	for (const UTheatreShots* Shot : CurrentScene->GetShots())
	{
		if (!Shot)
		{
			continue;
		}
		if (DraftSourceOf.Contains(Shot) || DraftNewShots.Contains(Shot))
		{
			++Changes;
			continue;
		}
		const int32* SavedCount = DraftSavedFrameCounts.Find(Shot);
		// A split's first part: its new length is counted with its second half.
		if (SavedCount && *SavedCount != Shot->GetFrameCount() && !IsDraftSplit(Shot))
		{
			++Changes;
		}
		DraftSaved.Add(Shot);
	}

	// Saved shots that left the list (a renamed one is counted by its stand-in above), and their order.
	TArray<const UTheatreShots*> SavedStillThere;
	for (const UTheatreShots* Shot : DraftSavedShots)
	{
		if (!Shot)
		{
			continue;
		}
		if (DraftSaved.Contains(Shot))
		{
			SavedStillThere.Add(Shot);
			continue;
		}
		const bool bRenamed = DraftRenames.Array().ContainsByPredicate([this, Shot](const UTheatreShots* StandIn)
		{
			const TObjectPtr<UTheatreShots>* Source = DraftSourceOf.Find(StandIn);
			return Source && Source->Get() == Shot;
		});
		if (!bRenamed)
		{
			++Changes;
		}
	}
	if (DraftSaved != SavedStillThere)
	{
		++Changes;
	}
	return Changes;
}

void UTheatreTimeline::OnSceneDraftEdited()
{
	// Everything put back by hand: there is nothing left to apply.
	if (GetSceneDraftEditCount() == 0)
	{
		CurrentScene->ReplaceShots(DraftSavedShots);
		EndSceneDraft();
	}
	RecomputeShotStartFrame();
	EndFrame = GetSceneEndFrame();
	if (CurrentFrame > EndFrame)
	{
		CurrentFrame = EndFrame;
	}
	if (CurrentPlaybackState != ETheatrePlaybackState::Playing)
	{
		// The frame under the playhead may now belong to another shot.
		InvalidateEvaluations();
		ApplyFrame(CurrentFrame.Value);
	}
	OnSceneDraftChanged.Broadcast();
}

int32 UTheatreTimeline::GetPlayableFrameCount(const UTheatreShots* Shot) const
{
	if (!bSceneDraftActive)
	{
		return Shot ? Shot->GetFrameCount() : 0;
	}
	const TObjectPtr<UTheatreShots>* Source = DraftSourceOf.Find(Shot);
	// A split's second half plays its source from the cut on.
	return FMath::Max(DraftSavedFrameCounts.FindRef(Source ? Source->Get() : Shot) - DraftSplitOffsets.FindRef(Shot), 0);
}

bool UTheatreTimeline::IsDraftSplit(const UTheatreShots* Shot) const
{
	if (!bSceneDraftActive || !Shot)
	{
		return false;
	}
	if (DraftSplitOffsets.Contains(Shot))
	{
		return true;
	}
	for (const TPair<const UTheatreShots*, int32>& Split : DraftSplitOffsets)
	{
		const TObjectPtr<UTheatreShots>* Source = DraftSourceOf.Find(Split.Key);
		if (Source && Source->Get() == Shot)
		{
			return true;
		}
	}
	return false;
}

bool UTheatreTimeline::IsDraftMoved(const UTheatreShots* Shot) const
{
	if (!bSceneDraftActive || !CurrentScene || !DraftSavedFrameCounts.Contains(Shot))
	{
		return false;
	}
	// Compare its place among the saved shots that are in both lists, so deletes and new shots don't count as moves.
	TArray<const UTheatreShots*> DraftOrder;
	for (const UTheatreShots* Draft : CurrentScene->GetShots())
	{
		if (Draft && DraftSavedShots.Contains(Draft))
		{
			DraftOrder.Add(Draft);
		}
	}
	TArray<const UTheatreShots*> SavedOrder;
	for (const UTheatreShots* Saved : DraftSavedShots)
	{
		if (Saved && DraftOrder.Contains(Saved))
		{
			SavedOrder.Add(Saved);
		}
	}
	return DraftOrder.IndexOfByKey(Shot) != SavedOrder.IndexOfByKey(Shot);
}

void UTheatreTimeline::SetResizePreviewLength(UTheatreShots* Shot, TOptional<int32> FrameCount)
{
	ResizePreviewShot = FrameCount.IsSet() ? Shot : nullptr;
	ResizePreviewFrameCount = FrameCount.Get(0);
}

float UTheatreTimeline::MapSceneDraftTime(float TimeCode, TOptional<FTheatreSceneDraftGap>& OutGap) const
{
	OutGap.Reset();
	const UTheatreShots* Resized = ResizePreviewShot.Get();
	if (CurrentShot || !CurrentScene)
		return TimeCode;

	if (!bSceneDraftActive && !Resized)
	{
		// The playlist jumps from a shot's last frame to the next shot's first one stage frame later, and USD
		// blends a clip's times linearly across that frame: a fractional time on a shot's last frame would show
		// that shot running backwards to its first frame. Hold the last frame instead.
		const int32 WholeFrame = FMath::FloorToInt(TimeCode);
		if (static_cast<float>(WholeFrame) != TimeCode)
		{
			for (const UTheatreShots* Shot : CurrentScene->GetShots())
			{
				if (Shot && WholeFrame == Shot->StartFrame.Value + Shot->GetFrameCount() - 1)
				{
					return static_cast<float>(WholeFrame);
				}
			}
		}
		return TimeCode;
	}

	// Without a draft the saved state is the shots as they are.
	auto SavedStartOf = [this](const UTheatreShots* Shot) -> TOptional<int32>
	{
		if (!bSceneDraftActive)
		{
			return Shot->StartFrame.Value;
		}
		const FFrameNumber* Start = DraftSavedStarts.Find(Shot);
		return Start ? TOptional<int32>(Start->Value) : TOptional<int32>();
	};

	const int32 Frame = FMath::FloorToInt(TimeCode);
	const float Fraction = TimeCode - Frame;
	// A pending new shot has nothing in the playlist: it holds the last frame shown before it.
	float LastShown = 0.f;
	for (const UTheatreShots* Shot : CurrentScene->GetShots())
	{
		if (!Shot)
			continue;

		// A pending copy plays the saved shot it copies.
		const TObjectPtr<UTheatreShots>* Source = bSceneDraftActive ? DraftSourceOf.Find(Shot) : nullptr;
		const UTheatreShots* Shown = Source ? Source->Get() : Shot;
		TOptional<int32> SavedStart = SavedStartOf(Shown);
		// A split's second half starts that many frames into the saved shot.
		if (SavedStart.IsSet() && bSceneDraftActive)
		{
			SavedStart = SavedStart.GetValue() + DraftSplitOffsets.FindRef(Shot);
		}
		const int32 SavedCount = GetPlayableFrameCount(Shot);
		const int32 Count = Shot == Resized ? ResizePreviewFrameCount : Shot->GetFrameCount();

		const int32 Offset = Frame - Shot->StartFrame.Value;
		if (Offset < 0 || Offset >= Count)
		{
			if (SavedStart.IsSet() && SavedCount > 0 && Offset >= 0)
			{
				LastShown = static_cast<float>(SavedStart.GetValue() + FMath::Min(Count, SavedCount) - 1);
			}
			continue;
		}

		if (!SavedStart.IsSet() || SavedCount <= 0)
		{
			OutGap = FTheatreSceneDraftGap{const_cast<UTheatreShots*>(Shot), true, Count};
			return LastShown;
		}

		// Frames past the saved length aren't in the playlist yet: hold on the last one there is.
		if (Offset >= SavedCount)
		{
			OutGap = FTheatreSceneDraftGap{const_cast<UTheatreShots*>(Shot), false, Count - SavedCount};
			return static_cast<float>(SavedStart.GetValue() + SavedCount - 1);
		}
		return static_cast<float>(SavedStart.GetValue() + Offset) + (Offset == SavedCount - 1 ? 0.f : Fraction);
	}
	return TimeCode;
}

bool UTheatreTimeline::DraftMoveShot(UTheatreShots* Shot, int32 NewIndex, FText* OutError)
{
	auto Fail = [OutError](const FText& Reason)
	{
		if (OutError)
		{
			*OutError = Reason;
		}
		return false;
	};

	if (!CurrentScene || !Shot)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DraftEditNoScene", "no scene is loaded."));
	}
	if (FText Why; TheatreSceneData::RefuseShotStructureEdit(CurrentScene, &Why))
	{
		return Fail(Why);
	}
	if (CurrentShot)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DraftEditInShot", "shots can only be edited in the scene view. Leave the shot first."));
	}
	TArray<TObjectPtr<UTheatreShots>> DraftShots = CurrentScene->GetShots();
	const int32 OldIndex = DraftShots.IndexOfByKey(Shot);
	if (OldIndex == INDEX_NONE)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DraftEditNotInScene", "it is not part of this scene."));
	}
	if (NewIndex < 0 || NewIndex >= DraftShots.Num())
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DraftMoveBadIndex", "that position is outside the sequence."));
	}
	if (OldIndex == NewIndex)
	{
		return true;
	}

	BeginSceneDraft();
	DraftShots.RemoveAt(OldIndex);
	DraftShots.Insert(Shot, NewIndex);
	CurrentScene->ReplaceShots(DraftShots);
	OnSceneDraftEdited();
	return true;
}

bool UTheatreTimeline::DraftDeleteShot(UTheatreShots* Shot, FText* OutError)
{
	auto Fail = [OutError](const FText& Reason)
	{
		if (OutError)
		{
			*OutError = Reason;
		}
		return false;
	};

	if (!CurrentScene || !Shot)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DraftEditNoScene", "no scene is loaded."));
	}
	if (FText Why; TheatreSceneData::RefuseShotStructureEdit(CurrentScene, &Why))
	{
		return Fail(Why);
	}
	if (CurrentShot)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DraftEditInShot", "shots can only be edited in the scene view. Leave the shot first."));
	}
	TArray<TObjectPtr<UTheatreShots>> DraftShots = CurrentScene->GetShots();
	if (DraftShots.Remove(Shot) == 0)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DraftEditNotInScene", "it is not part of this scene."));
	}

	BeginSceneDraft();
	CurrentScene->ReplaceShots(DraftShots);
	// A pending copy or new shot just goes: it has nothing on disk. Deleting a rename stand-in deletes the shot it
	// renames, which left the list with it.
	DraftSourceOf.Remove(Shot);
	DraftNewShots.Remove(Shot);
	DraftRenames.Remove(Shot);
	DraftSplitOffsets.Remove(Shot);
	if (SelectedShot == Shot)
	{
		SelectedShot = nullptr;
	}
	OnSceneDraftEdited();
	return true;
}

bool UTheatreTimeline::DraftResizeShot(UTheatreShots* Shot, int32 NewFrameCount, FText* OutError)
{
	auto Fail = [OutError](const FText& Reason)
	{
		if (OutError)
		{
			*OutError = Reason;
		}
		return false;
	};

	if (!CurrentScene || !Shot)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DraftEditNoScene", "no scene is loaded."));
	}
	if (FText Why; TheatreSceneData::RefuseShotStructureEdit(CurrentScene, &Why))
	{
		return Fail(Why);
	}
	if (CurrentShot)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DraftEditInShot", "shots can only be edited in the scene view. Leave the shot first."));
	}
	if (!CurrentScene->GetShots().Contains(Shot))
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DraftEditNotInScene", "it is not part of this scene."));
	}
	// The playlist needs a shot's end after its start (stagelib._clip_layout).
	if (NewFrameCount < 2)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DraftResizeTooShort", "a shot needs at least two frames."));
	}
	if (NewFrameCount == Shot->GetFrameCount())
	{
		return true;
	}

	BeginSceneDraft();
	// In memory only: no Modify(), so the shot asset isn't marked for saving until the draft is applied.
	Shot->SetFrameCount(NewFrameCount);
	OnSceneDraftEdited();
	return true;
}

void UTheatreTimeline::DeleteShotFilesAndAsset(UTheatreShots* Shot, const FString& SceneRootPath, TArray<FString>& OutLeftBehind)
{
	const FString ShotName = Shot->ShotName.ToString();
	// The shot's folder on disk.
	{
		TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("scene_root_path"), SceneRootPath);
		Kwargs->SetStringField(TEXT("shot_name"), ShotName);

		TSharedPtr<FJsonValue> Result;
		FString FilesError;
		if (!TheatreGenAnim::CallPython(TEXT("delete_shot_files"), Kwargs, Result, FilesError))
		{
			OutLeftBehind.Add(FString::Printf(TEXT("the shot folder (%s)"), *FilesError));
		}
		else
		{
			const TSharedPtr<FJsonObject>* ResultObject = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* LeftBehind = nullptr;
			if (Result.IsValid() && Result->TryGetObject(ResultObject) && (*ResultObject)->TryGetArrayField(TEXT("left_behind"), LeftBehind))
			{
				for (const TSharedPtr<FJsonValue>& Path : *LeftBehind)
				{
					OutLeftBehind.Add(Path->AsString());
				}
			}
		}
	}

	// The Unreal asset. Forced: the shot is already out of the scene, so anything still pointing at it (e.g. the
	// undo history) is stale and gets cleared rather than blocking the delete.
	const FString AssetPath = Shot->GetPathName();
	if (ObjectTools::ForceDeleteObjects({Shot}, /*ShowConfirmation*/ false) == 0)
	{
		OutLeftBehind.Add(AssetPath);
	}
}

UTheatreShots* UTheatreTimeline::CreateDuplicateShotAsset(UTheatreShots* Source, const FString& NewName, int32 FrameCount, FText& OutError, int32 SplitOffset)
{
	const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
	FString SceneRootPath = CurrentUsdStage ? CurrentUsdStage->RootLayer.FilePath : FString();
	if (SeqName.IsEmpty() || SceneRootPath.IsEmpty() || !Source)
	{
		OutError = NSLOCTEXT("TheatreTimeline", "DuplicateShotNoContext", "no project context or USD stage.");
		return nullptr;
	}
	FPaths::NormalizeFilename(SceneRootPath);
	const FString SeqDir = FPaths::GetPath(SceneRootPath);
	const FString SourceName = Source->ShotName.ToString();
	auto AssetPathFor = [&SeqName](const FString& Name)
	{
		return FString::Printf(TEXT("/Game/sequences/%s/%s_%s"), *SeqName, *SeqName, *Name);
	};

	auto DeleteCopiedFiles = [&SceneRootPath, &NewName]()
	{
		TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("scene_root_path"), SceneRootPath);
		Kwargs->SetStringField(TEXT("shot_name"), NewName);
		TSharedPtr<FJsonValue> Result;
		FString Error;
		TheatreGenAnim::CallPython(TEXT("delete_shot_files"), Kwargs, Result, Error);
	};

	// 1. Mirror the shot folder on disk; for a split's second half, with every frame moved to start at the cut.
	{
		TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("scene_root_path"), SceneRootPath);
		Kwargs->SetStringField(TEXT("src_shot"), SourceName);
		Kwargs->SetStringField(TEXT("dst_shot"), NewName);
		if (SplitOffset > 0)
		{
			Kwargs->SetNumberField(TEXT("cut_frame"), Source->ShotStartFrame.Value + SplitOffset);
			// Animation take files move through their take's offset, linked now or not: never renumbered.
			TArray<TSharedPtr<FJsonValue>> KeepFiles;
			for (const FString& File : Source->GetAnimationTakeFiles())
			{
				KeepFiles.Add(MakeShared<FJsonValueString>(File));
			}
			Kwargs->SetArrayField(TEXT("keep_files"), KeepFiles);
		}
		TSharedPtr<FJsonValue> Result;
		FString FilesError;
		if (!TheatreGenAnim::CallPython(SplitOffset > 0 ? TEXT("split_shot_files") : TEXT("duplicate_shot_files"), Kwargs, Result, FilesError))
		{
			OutError = FText::Format(NSLOCTEXT("TheatreTimeline", "DuplicateShotFilesFailed", "its files could not be copied ({0})."),
				FText::FromString(FilesError));
			return nullptr;
		}
	}

	// 2. The shot asset, with every stored path into the source folder re-pointed at the mirrored file.
	const FString AssetPath = AssetPathFor(NewName);
	UPackage* Package = CreatePackage(*AssetPath);
	if (!Package)
	{
		DeleteCopiedFiles();
		OutError = NSLOCTEXT("TheatreTimeline", "DuplicateShotNoPackage", "its asset package could not be created.");
		return nullptr;
	}
	Package->FullyLoad();

	const EObjectFlags Flags = RF_Public | RF_Standalone | RF_Transactional;
	UTheatreShots* NewShot = DuplicateObject<UTheatreShots>(Source, Package, *(SeqName + TEXT("_") + NewName));
	if (!NewShot)
	{
		DeleteCopiedFiles();
		OutError = NSLOCTEXT("TheatreTimeline", "DuplicateShotNoAsset", "its asset could not be copied.");
		return nullptr;
	}
	NewShot->SetFlags(Flags);
	NewShot->ShotName = FName(NewName);
	NewShot->SetFrameCount(FrameCount);

	const FString NewDir = SeqDir / NewName;
	NewShot->RetargetFilePaths([&](const FString& Path) -> FString
	{
		return TheatreTimelineShotFolders::RetargetIntoShotFolder(Path, SeqDir, SeqName, SourceName, NewName);
	});
	if (SplitOffset > 0)
	{
		NewShot->ApplySplitToTakes(SplitOffset, /*bSecondPart*/ true, NewDir);
	}

	Package->MarkPackageDirty();
	FAssetRegistryModule::AssetCreated(NewShot);
	const FString PackageFilePath = FPackageName::LongPackageNameToFilename(AssetPath, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = Flags;
	SaveArgs.Error = GError;
	SaveArgs.SaveFlags = SAVE_None;
	if (!UPackage::SavePackage(Package, NewShot, *PackageFilePath, SaveArgs))
	{
		ObjectTools::ForceDeleteObjects({NewShot}, /*ShowConfirmation*/ false);
		DeleteCopiedFiles();
		OutError = NSLOCTEXT("TheatreTimeline", "DuplicateShotSaveFailed", "its asset could not be saved.");
		return nullptr;
	}

	return NewShot;
}

bool UTheatreTimeline::CanRenameShot(const UTheatreShots* Shot, const FString& NewName, FText* OutReason) const
{
	auto Refuse = [OutReason](const FText& Reason)
	{
		if (OutReason)
		{
			*OutReason = Reason;
		}
		return false;
	};

	if (!Shot)
	{
		return Refuse(NSLOCTEXT("TheatreTimeline", "RenameNoShot", "no shot."));
	}
	if (Shot->ShotName.ToString() == NewName)
	{
		return true;
	}
	// Back to its saved name: that cancels the rename, whatever the saved name looks like.
	const TObjectPtr<UTheatreShots>* Source = DraftRenames.Contains(Shot) ? DraftSourceOf.Find(Shot) : nullptr;
	if (Source && (*Source)->ShotName.ToString() == NewName)
	{
		return true;
	}
	const FText FormatProblem = GetShotNameFormatProblem(NewName);
	if (!FormatProblem.IsEmpty())
	{
		return Refuse(FormatProblem);
	}
	if (!IsShotNameFree(NewName))
	{
		return Refuse(NSLOCTEXT("TheatreTimeline", "RenameNameTaken", "A shot, a shot folder or a shot asset already uses this name."));
	}
	return true;
}

UTheatreShots* UTheatreTimeline::DraftRenameShot(UTheatreShots* Shot, const FString& NewName, FText* OutError)
{
	auto Fail = [OutError](const FText& Reason) -> UTheatreShots*
	{
		if (OutError)
		{
			*OutError = Reason;
		}
		return nullptr;
	};

	if (!CurrentScene || !Shot)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DraftEditNoScene", "no scene is loaded."));
	}
	if (FText Why; TheatreSceneData::RefuseShotStructureEdit(CurrentScene, &Why))
	{
		return Fail(Why);
	}
	if (CurrentShot)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DraftEditInShot", "shots can only be edited in the scene view. Leave the shot first."));
	}
	TArray<TObjectPtr<UTheatreShots>> DraftShots = CurrentScene->GetShots();
	const int32 Index = DraftShots.IndexOfByKey(Shot);
	if (Index == INDEX_NONE)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DraftEditNotInScene", "it is not part of this scene."));
	}
	if (Shot->ShotName.ToString() == NewName)
	{
		return Shot;
	}
	FText Reason;
	if (!CanRenameShot(Shot, NewName, &Reason))
	{
		return Fail(Reason);
	}

	// A rename stand-in renamed back to its saved name: the saved shot returns in its place.
	const TObjectPtr<UTheatreShots>* Source = DraftRenames.Contains(Shot) ? DraftSourceOf.Find(Shot) : nullptr;
	if (Source && (*Source)->ShotName.ToString() == NewName)
	{
		UTheatreShots* Saved = *Source;
		Saved->SetFrameCount(Shot->GetFrameCount());
		DraftShots[Index] = Saved;
		DraftSourceOf.Remove(Shot);
		DraftRenames.Remove(Shot);
		CurrentScene->ReplaceShots(DraftShots);
		if (SelectedShot == Shot)
		{
			SelectedShot = Saved;
		}
		OnSceneDraftEdited();
		return Saved;
	}

	// A shot not on disk yet (a copy, a new shot or a rename stand-in) just takes the name.
	if (DraftSourceOf.Contains(Shot) || DraftNewShots.Contains(Shot))
	{
		Shot->ShotName = FName(NewName);
		OnSceneDraftEdited();
		return Shot;
	}

	BeginSceneDraft();
	UTheatreShots* StandIn = DuplicateObject<UTheatreShots>(Shot, GetTransientPackage());
	StandIn->ClearFlags(RF_Public | RF_Standalone);
	StandIn->SetFlags(RF_Transient);
	StandIn->ShotName = FName(NewName);
	DraftSourceOf.Add(StandIn, Shot);
	DraftRenames.Add(StandIn);
	// The saved shot leaves the list with its draft length on the stand-in; Discard restores its saved length.
	DraftShots[Index] = StandIn;
	CurrentScene->ReplaceShots(DraftShots);
	if (SelectedShot == Shot)
	{
		SelectedShot = StandIn;
	}
	OnSceneDraftEdited();
	return StandIn;
}

UTheatreShots* UTheatreTimeline::DraftDuplicateShot(UTheatreShots* Shot, FText* OutError)
{
	auto Fail = [OutError](const FText& Reason) -> UTheatreShots*
	{
		if (OutError)
		{
			*OutError = Reason;
		}
		return nullptr;
	};

	if (!CurrentScene || !Shot)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DraftEditNoScene", "no scene is loaded."));
	}
	if (FText Why; TheatreSceneData::RefuseShotStructureEdit(CurrentScene, &Why))
	{
		return Fail(Why);
	}
	if (CurrentShot)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DraftEditInShot", "shots can only be edited in the scene view. Leave the shot first."));
	}
	const int32 SourceIndex = CurrentScene->GetShots().IndexOfByKey(Shot);
	if (SourceIndex == INDEX_NONE)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DraftEditNotInScene", "it is not part of this scene."));
	}

	// "<name>-<n>", the lowest n not taken by a draft or saved shot, a shot folder or a shot asset.
	BeginSceneDraft();
	const FString SourceName = Shot->ShotName.ToString();
	FString NewName;
	for (int32 Suffix = 1; NewName.IsEmpty(); ++Suffix)
	{
		const FString Candidate = FString::Printf(TEXT("%s-%d"), *SourceName, Suffix);
		if (IsShotNameFree(Candidate))
		{
			NewName = Candidate;
		}
	}

	UTheatreShots* Copy = DuplicateObject<UTheatreShots>(Shot, GetTransientPackage());
	Copy->ClearFlags(RF_Public | RF_Standalone);
	Copy->SetFlags(RF_Transient);
	Copy->ShotName = FName(NewName);

	// A copy of a pending copy copies the same saved shot; a copy of a pending new shot is another new shot.
	if (const TObjectPtr<UTheatreShots>* Source = DraftSourceOf.Find(Shot))
	{
		DraftSourceOf.Add(Copy, *Source);
		// A copy of a pending second half starts at the same cut.
		if (const int32* SplitOffset = DraftSplitOffsets.Find(Shot))
		{
			DraftSplitOffsets.Add(Copy, *SplitOffset);
		}
	}
	else if (DraftNewShots.Contains(Shot))
	{
		DraftNewShots.Add(Copy);
	}
	else
	{
		DraftSourceOf.Add(Copy, Shot);
	}

	TArray<TObjectPtr<UTheatreShots>> DraftShots = CurrentScene->GetShots();
	DraftShots.Insert(Copy, SourceIndex + 1);
	CurrentScene->ReplaceShots(DraftShots);
	OnSceneDraftEdited();
	return Copy;
}

bool UTheatreTimeline::CanSplitShot(const UTheatreShots* Shot, FFrameNumber CutFrame, FText* OutReason) const
{
	auto Refuse = [OutReason](const FText& Reason)
	{
		if (OutReason)
		{
			*OutReason = Reason;
		}
		return false;
	};

	if (!CurrentScene || !Shot)
	{
		return Refuse(NSLOCTEXT("TheatreTimeline", "DraftEditNoScene", "no scene is loaded."));
	}
	// Scene format 3: split is out of v1 (doc 117; beta decision 2026-11-19); every other scene as before.
	if (FText Why; TheatreSceneData::RefuseShotSplit(CurrentScene, &Why))
	{
		return Refuse(Why);
	}
	if (CurrentShot)
	{
		return Refuse(NSLOCTEXT("TheatreTimeline", "DraftEditInShot", "shots can only be edited in the scene view. Leave the shot first."));
	}
	if (!CurrentScene->GetShots().Contains(Shot))
	{
		return Refuse(NSLOCTEXT("TheatreTimeline", "DraftEditNotInScene", "it is not part of this scene."));
	}
	if (bSceneDraftActive)
	{
		if (DraftSourceOf.Contains(Shot) || DraftNewShots.Contains(Shot))
		{
			return Refuse(NSLOCTEXT("TheatreTimeline", "SplitNotSaved", "This shot isn't saved yet. Apply your scene edits first."));
		}
		const int32* SavedCount = DraftSavedFrameCounts.Find(Shot);
		if (SavedCount && *SavedCount != Shot->GetFrameCount())
		{
			return Refuse(NSLOCTEXT("TheatreTimeline", "SplitResized", "This shot has an unapplied length change. Apply or discard your scene edits first."));
		}
		if (IsDraftMoved(Shot))
		{
			return Refuse(NSLOCTEXT("TheatreTimeline", "SplitMoved", "This shot has an unapplied move. Apply or discard your scene edits first."));
		}
	}

	const int32 Count = Shot->GetFrameCount();
	const int32 FirstPart = (CutFrame - Shot->ShotStartFrame).Value;
	if (FirstPart < 0 || FirstPart >= Count)
	{
		return Refuse(NSLOCTEXT("TheatreTimeline", "SplitPlayheadOutside", "Put the playhead inside this shot, on the frame the second part should start with."));
	}
	// The playlist needs a shot's end after its start (stagelib._clip_layout).
	if (FirstPart < 2 || Count - FirstPart < 2)
	{
		return Refuse(NSLOCTEXT("TheatreTimeline", "SplitTooShort", "Both parts need at least two frames. Move the playhead further from the shot's start or end."));
	}
	return true;
}

UTheatreShots* UTheatreTimeline::DraftSplitShot(UTheatreShots* Shot, FFrameNumber CutFrame, FText* OutError)
{
	FText Reason;
	if (!CanSplitShot(Shot, CutFrame, &Reason))
	{
		if (OutError)
		{
			*OutError = Reason;
		}
		return nullptr;
	}

	BeginSceneDraft();
	const FString SourceName = Shot->ShotName.ToString();
	FString NewName;
	for (int32 Suffix = 1; NewName.IsEmpty(); ++Suffix)
	{
		const FString Candidate = FString::Printf(TEXT("%s-s%d"), *SourceName, Suffix);
		if (IsShotNameFree(Candidate))
		{
			NewName = Candidate;
		}
	}

	const int32 Count = Shot->GetFrameCount();
	const int32 FirstPart = (CutFrame - Shot->ShotStartFrame).Value;

	UTheatreShots* SecondHalf = DuplicateObject<UTheatreShots>(Shot, GetTransientPackage());
	SecondHalf->ClearFlags(RF_Public | RF_Standalone);
	SecondHalf->SetFlags(RF_Transient);
	SecondHalf->ShotName = FName(NewName);
	SecondHalf->SetFrameCount(Count - FirstPart);
	DraftSourceOf.Add(SecondHalf, Shot);
	DraftSplitOffsets.Add(SecondHalf, FirstPart);

	// In memory only, like a resize: no Modify(), so the shot asset isn't marked for saving until the draft is applied.
	Shot->SetFrameCount(FirstPart);

	TArray<TObjectPtr<UTheatreShots>> DraftShots = CurrentScene->GetShots();
	DraftShots.Insert(SecondHalf, DraftShots.IndexOfByKey(Shot) + 1);
	CurrentScene->ReplaceShots(DraftShots);
	OnSceneDraftEdited();
	return SecondHalf;
}

bool UTheatreTimeline::ApplySceneDraft(FText* OutError)
{
	if (!bSceneDraftActive)
	{
		return true;
	}
	// Read-only scene (newer format, or show sync: not checked out by this user, slice D1): shot add / delete / rename /
	// duplicate / move / resize write folders, layers and uassets. Refused before any of it; the draft is kept.
	if (TheatreSceneFormat::RefuseSaveIfReadOnly(TEXT("UTheatreTimeline::ApplySceneDraft (shot edits)")))
	{
		if (OutError)
		{
			*OutError = NSLOCTEXT("TheatreTimeline", "ApplyDraftReadOnly", "this scene is open READ-ONLY, so shot edits cannot be applied. The edits are still pending.");
		}
		return false;
	}
	// Beta blocker 2: a scene whose timeline is stored in USD (scene format 3) writes its draft through the sidecar.
	// Every other scene (format 2) takes the path below, unchanged.
	if (TheatreSceneData::FindSceneDataSession(CurrentScene))
	{
		return ApplySceneDraftToSceneData(OutError);
	}
	const FString SceneRootPath = CurrentUsdStage ? CurrentUsdStage->RootLayer.FilePath : FString();
	if (!CurrentScene || SceneRootPath.IsEmpty())
	{
		if (OutError)
		{
			*OutError = NSLOCTEXT("TheatreTimeline", "ApplyDraftNoStage", "no scene or USD stage is loaded. The edits are still pending.");
		}
		return false;
	}

	TArray<FString> Failures;
	// The draft list as it gets written: pending stand-ins are swapped for the real shots as they are created.
	TArray<TObjectPtr<UTheatreShots>> DraftShots = CurrentScene->GetShots();
	TArray<UTheatreShots*> Created;
	// Each created shot's stand-in and the saved shot a copy copies, to restore if the playlist can't be written.
	TMap<UTheatreShots*, TPair<UTheatreShots*, UTheatreShots*>> CreatedFrom;
	// Created shots that rename a saved shot, and the saved shots they rename.
	TSet<UTheatreShots*> CreatedRenames;
	TSet<UTheatreShots*> RenamedSources;
	// Created second halves of splits and their offsets, to restore with their stand-ins.
	TMap<UTheatreShots*, int32> CreatedSplitOffsets;
	// Saved shots whose second half was created, and where they were cut: their takes are cut too when step 2
	// writes their shorter length.
	TMap<UTheatreShots*, int32> SplitSources;
	for (const UTheatreShots* Draft : DraftShots)
	{
		const TObjectPtr<UTheatreShots>* Source = DraftRenames.Contains(Draft) ? DraftSourceOf.Find(Draft) : nullptr;
		if (Source)
		{
			RenamedSources.Add(Source->Get());
		}
	}
	bool bStopped = false;
	bool bContentChanged = false;

	// 1. Pending copies and new shots: their folders and assets. A copy starts at the saved length of the shot it
	// copies (step 2 then gives it its draft length).
	for (int32 Index = 0; Index < DraftShots.Num() && !bStopped; ++Index)
	{
		UTheatreShots* Pending = DraftShots[Index];
		const TObjectPtr<UTheatreShots>* Source = Pending ? DraftSourceOf.Find(Pending) : nullptr;
		if (!Source && !(Pending && DraftNewShots.Contains(Pending)))
		{
			continue;
		}

		FText Error;
		const int32 SourceSavedCount = Source ? DraftSavedFrameCounts.FindRef(Source->Get()) : 0;
		const int32 SplitOffset = DraftSplitOffsets.FindRef(Pending);
		UTheatreShots* Real = Source
			? CreateDuplicateShotAsset(*Source, Pending->ShotName.ToString(), SourceSavedCount, Error, SplitOffset)
			: CreateNewShotAsset(Pending, Error);
		if (!Real)
		{
			Failures.Add(FString::Printf(TEXT("%s: %s"), *Pending->ShotName.ToString(), *Error.ToString()));
			bStopped = true;
			break;
		}
		// What its files hold; a copy then takes its draft length in memory, which step 2 writes.
		DraftSavedFrameCounts.Add(Real, Source ? SourceSavedCount : Real->GetFrameCount());
		if (Source)
		{
			Real->SetFrameCount(Pending->GetFrameCount());
		}
		CreatedFrom.Add(Real, {Pending, Source ? Source->Get() : nullptr});
		if (DraftRenames.Remove(Pending) > 0)
		{
			CreatedRenames.Add(Real);
		}
		if (SplitOffset > 0)
		{
			CreatedSplitOffsets.Add(Real, SplitOffset);
			SplitSources.Add(Source->Get(), SplitOffset);
		}
		DraftSourceOf.Remove(Pending);
		DraftNewShots.Remove(Pending);
		DraftSplitOffsets.Remove(Pending);
		if (SelectedShot == Pending)
		{
			SelectedShot = Real;
		}
		DraftShots[Index] = Real;
		Created.Add(Real);
		bContentChanged = true;
	}

	// 2. Each written shot whose length differs from its files: its own files only (time codes, clip, camera bake);
	// the playlist comes once, below. A failure stops here, and that shot and everything after it stay in the draft.
	for (UTheatreShots* Shot : DraftShots)
	{
		if (bStopped)
		{
			break;
		}
		int32* SavedCount = Shot ? DraftSavedFrameCounts.Find(Shot) : nullptr;
		if (!SavedCount || *SavedCount == Shot->GetFrameCount())
		{
			continue;
		}

		const FString ShotName = Shot->ShotName.ToString();
		const float ShotStart = static_cast<float>(Shot->ShotStartFrame.Value);
		FString Error;
		if (!UTheatreStatics::UpdateShotClip(SceneRootPath, ShotName, ShotStart, ShotStart + Shot->GetFrameCount() - 1,
			Shot->ActiveCamera, /*bUpdatePlaylist*/ false, &Error))
		{
			// add_shot_clip can stop part way (time codes written, clip not), so put this shot's files back.
			FString RestoreError;
			if (!UTheatreStatics::UpdateShotClip(SceneRootPath, ShotName, ShotStart, ShotStart + *SavedCount - 1,
				Shot->ActiveCamera, /*bUpdatePlaylist*/ false, &RestoreError))
			{
				UE_LOG(LogTemp, Error, TEXT("ApplySceneDraft %s: restoring the saved length failed too: %s"), *ShotName, *RestoreError);
			}
			Failures.Add(FString::Printf(TEXT("%s: its files could not be updated (%s)"), *ShotName, *Error));
			bStopped = true;
			break;
		}
		if (const int32* CutOffset = SplitSources.Find(Shot))
		{
			Shot->ApplySplitToTakes(*CutOffset, /*bSecondPart*/ false, FPaths::GetPath(SceneRootPath) / ShotName);
		}
		Shot->SaveShot();
		*SavedCount = Shot->GetFrameCount();
		bContentChanged = true;
	}

	// 3. One playlist rebuild. After a stop, the moves and deletes are still pending: it keeps the saved order, with
	// each created shot after the shot it follows in the draft, and whatever lengths were written, so the playlist
	// always matches the shot files.
	TArray<TObjectPtr<UTheatreShots>> WrittenShots;
	if (bStopped)
	{
		WrittenShots = DraftSavedShots;
		for (UTheatreShots* Real : Created)
		{
			// A finished rename takes the place of the shot it renames.
			if (CreatedRenames.Contains(Real))
			{
				const int32 Renamed = WrittenShots.IndexOfByKey(CreatedFrom.FindRef(Real).Value);
				if (Renamed != INDEX_NONE)
				{
					WrittenShots[Renamed] = Real;
					continue;
				}
			}
			int32 InsertAt = 0;
			for (int32 Index = DraftShots.IndexOfByKey(Real) - 1; Index >= 0; --Index)
			{
				const int32 Found = WrittenShots.IndexOfByKey(DraftShots[Index]);
				if (Found != INDEX_NONE)
				{
					InsertAt = Found + 1;
					break;
				}
			}
			WrittenShots.Insert(Real, InsertAt);
		}
	}
	else
	{
		WrittenShots = DraftShots;
	}

	TArray<UTheatreShots*> Removed;
	if (!bStopped)
	{
		for (UTheatreShots* Shot : DraftSavedShots)
		{
			if (Shot && !DraftShots.Contains(Shot))
			{
				Removed.Add(Shot);
			}
		}
	}
	TArray<FString> WrittenNames;
	for (const UTheatreShots* Shot : WrittenShots)
	{
		if (Shot)
		{
			WrittenNames.Add(Shot->ShotName.ToString());
		}
	}

	bool bPlaylistWritten = true;
	// After a stop with nothing written, the playlist already matches the saved state.
	if (!bStopped || bContentChanged)
	{
		FString PythonError;
		bPlaylistWritten = UTheatreStatics::RebuildSceneClips(SceneRootPath, WrittenNames, bContentChanged || Removed.Num() > 0, &PythonError);
		if (!bPlaylistWritten)
		{
			Failures.Add(FString::Printf(TEXT("the clip playlist could not be rebuilt (%s)"), *PythonError));
		}
	}

	if (!bStopped && bPlaylistWritten)
	{
		// 4. The scene asset, then the removed shots' assets: the playlist no longer points at them. They are deleted
		// while DraftSavedShots still references them, so nothing can collect them between deletes.
		CurrentScene->ReplaceShots(DraftShots);
		RecomputeShotStartFrame();
		CurrentScene->SetEndFrame(GetSceneEndFrame());
		WriteSceneAsset();

		for (UTheatreShots* Shot : Removed)
		{
			if (SelectedShot == Shot)
			{
				SelectedShot = nullptr;
			}
			Shots.Remove(Shot);
			// A renamed shot's old folder and asset both go: its files now live under the new name. A deleted shot
			// loses only its Unreal asset; its USD folder stays on disk exactly as it was.
			if (RenamedSources.Contains(Shot))
			{
				const FString OldName = Shot->ShotName.ToString();
				TArray<FString> LeftBehind;
				DeleteShotFilesAndAsset(Shot, SceneRootPath, LeftBehind);
				if (LeftBehind.Num() > 0)
				{
					Failures.Add(FString::Printf(TEXT("%s was renamed, but these old files were not removed: %s"),
						*OldName, *FString::Join(LeftBehind, TEXT(", "))));
				}
				continue;
			}
			const FString AssetPath = Shot->GetPathName();
			if (ObjectTools::ForceDeleteObjects({Shot}, /*ShowConfirmation*/ false) == 0)
			{
				Failures.Add(FString::Printf(TEXT("%s was removed from the sequence, but its asset could not be deleted"), *AssetPath));
			}
		}
		EndSceneDraft();
	}
	else if (bPlaylistWritten)
	{
		// Stopped part way. The saved state moved on to what was written; the remaining edits now start from it.
		int32 SavedStart = 0;
		for (const UTheatreShots* Shot : WrittenShots)
		{
			if (const int32* SavedCount = Shot ? DraftSavedFrameCounts.Find(Shot) : nullptr)
			{
				DraftSavedStarts.Add(Shot, FFrameNumber(SavedStart));
				SavedStart += *SavedCount;
			}
		}
		CurrentScene->ReplaceShots(WrittenShots);
		CurrentScene->SetEndFrame(FFrameNumber(FMath::Max(SavedStart - 1, 0)));
		WriteSceneAsset();
		CurrentScene->ReplaceShots(DraftShots);

		// Finished renames: the old shots are out of the playlist now, and their old folders and assets go.
		for (UTheatreShots* Real : CreatedRenames)
		{
			UTheatreShots* Old = CreatedFrom.FindRef(Real).Value;
			if (Old && !WrittenShots.Contains(Old))
			{
				Shots.Remove(Old);
				const FString OldName = Old->ShotName.ToString();
				TArray<FString> LeftBehind;
				DeleteShotFilesAndAsset(Old, SceneRootPath, LeftBehind);
				if (LeftBehind.Num() > 0)
				{
					Failures.Add(FString::Printf(TEXT("%s was renamed, but these old files were not removed: %s"),
						*OldName, *FString::Join(LeftBehind, TEXT(", "))));
				}
			}
		}
		DraftSavedShots = WrittenShots;
	}
	else
	{
		// The playlist couldn't be written: the shots created for it would be on disk but in no playlist, so they go,
		// and their stand-ins come back into the draft.
		for (UTheatreShots* Real : Created)
		{
			const TPair<UTheatreShots*, UTheatreShots*> From = CreatedFrom.FindRef(Real);
			const int32 Index = DraftShots.IndexOfByKey(Real);
			if (Index != INDEX_NONE)
			{
				DraftShots[Index] = From.Key;
			}
			if (From.Value)
			{
				DraftSourceOf.Add(From.Key, From.Value);
				if (CreatedRenames.Contains(Real))
				{
					DraftRenames.Add(From.Key);
				}
				if (const int32* SplitOffset = CreatedSplitOffsets.Find(Real))
				{
					DraftSplitOffsets.Add(From.Key, *SplitOffset);
				}
			}
			else
			{
				DraftNewShots.Add(From.Key);
			}
			if (SelectedShot == Real)
			{
				SelectedShot = From.Key;
			}
			DraftSavedFrameCounts.Remove(Real);
			TArray<FString> LeftBehind;
			DeleteShotFilesAndAsset(Real, SceneRootPath, LeftBehind);
		}
		CurrentScene->ReplaceShots(DraftShots);
	}

	RecomputeShotStartFrame();
	EndFrame = GetSceneEndFrame();
	if (CurrentFrame > EndFrame)
	{
		CurrentFrame = EndFrame;
	}
	InvalidateEvaluations();
	ApplyFrame(CurrentFrame.Value);

	// The playlist rebuild resyncs the stage, which replaces cam_<scope>'s actor: follow the new one.
	if (SceneModeTimeHandle.IsValid() && UTheatreStatics::IsShotDesignMode() && !PossessedSceneCameraActor.IsValid())
	{
		PossessedSceneCameraActor = FindSceneCameraActor();
		SwitchViewportToActor(PossessedSceneCameraActor.Get());
	}
	OnSceneDraftChanged.Broadcast();

	if (Failures.Num() > 0)
	{
		const FString Joined = FString::Join(Failures, TEXT("; "));
		UE_LOG(LogTemp, Error, TEXT("ApplySceneDraft: %s"), *Joined);
		if (OutError)
		{
			*OutError = FText::FromString(Joined);
		}
		return false;
	}
	return true;
}

bool UTheatreTimeline::ApplySceneDraftToSceneData(FText* OutError)
{
	using namespace TheatreSceneData;
	auto Fail = [OutError](const FString& Why)
	{
		UE_LOG(LogTemp, Error, TEXT("ApplySceneDraft (scene data): %s"), *Why);
		if (OutError)
		{
			*OutError = FText::FromString(Why);
		}
		return false;
	};

	FSceneDataSession* Session = FindSceneDataSession(CurrentScene);
	FString SceneRootPath = CurrentUsdStage ? CurrentUsdStage->RootLayer.FilePath : FString();
	FPaths::NormalizeFilename(SceneRootPath);
	if (!Session || SceneRootPath.IsEmpty())
	{
		return Fail(TEXT("no scene or USD stage is loaded. The edits are still pending."));
	}
	if (FText Why; RefuseShotStructureEdit(CurrentScene, &Why))
	{
		return Fail(Why.ToString() + TEXT(" The edits are still pending."));
	}

	// The draft as PlanShotStructureApply reads it.
	TArray<TObjectPtr<UTheatreShots>> DraftShots = CurrentScene->GetShots();
	TArray<FString> SavedOrder;
	for (const UTheatreShots* Shot : DraftSavedShots)
	{
		if (Shot)
		{
			SavedOrder.Add(Shot->ShotName.ToString());
		}
	}
	TArray<FDraftShot> Draft;
	for (const UTheatreShots* Shot : DraftShots)
	{
		if (!Shot)
		{
			continue;
		}
		FDraftShot& Entry = Draft.AddDefaulted_GetRef();
		Entry.Name = Shot->ShotName.ToString();
		Entry.FrameCount = Shot->GetFrameCount();
		Entry.ShotStartFrame = Shot->ShotStartFrame.Value;
		Entry.ActiveCamera = Shot->ActiveCamera;
		const TObjectPtr<UTheatreShots>* Source = DraftSourceOf.Find(Shot);
		if (Source && *Source)
		{
			Entry.Kind = DraftSplitOffsets.Contains(Shot) ? EDraftShotKind::Split
				: DraftRenames.Contains(Shot) ? EDraftShotKind::Rename : EDraftShotKind::Copy;
			Entry.Source = (*Source)->ShotName.ToString();
			Entry.SavedFrameCount = DraftSavedFrameCounts.FindRef(Source->Get());
		}
		else if (DraftNewShots.Contains(Shot))
		{
			Entry.Kind = EDraftShotKind::New;
			Entry.CatalogShotId = DraftCatalogShotIds.FindRef(FObjectKey(Shot));	 // doc 136; empty for a manual Add Shot
		}
		else
		{
			const int32* SavedCount = DraftSavedFrameCounts.Find(Shot);
			Entry.SavedFrameCount = SavedCount ? *SavedCount : Entry.FrameCount;
		}
	}
	const FShotStructurePlan Plan = PlanShotStructureApply(SavedOrder, Draft);
	if (!Plan.Refused.IsEmpty())
	{
		return Fail(Plan.Refused + TEXT(". The edits are still pending."));
	}
	for (const FShotStep& Step : Plan.BeforeCommit)
	{
		UE_LOG(LogTemp, Log, TEXT("ApplySceneDraft (scene data) plan: %s"), *Step.ToString());
	}
	UE_LOG(LogTemp, Log, TEXT("ApplySceneDraft (scene data) plan: playlist [%s] (manifest %s)"), *FString::Join(Plan.Playlist, TEXT(", ")),
		Plan.bRegenerateManifest ? TEXT("rebuilt") : TEXT("kept"));
	for (const FShotStep& Step : Plan.AfterCommit)
	{
		UE_LOG(LogTemp, Log, TEXT("ApplySceneDraft (scene data) plan, after the playlist: %s"), *Step.ToString());
	}

	// 1. Additive steps. All or nothing: a failure undoes, in reverse, every step already done, and the draft stays.
	TArray<const FShotStep*> Done;
	FString LastRevision;
	TMap<FString, TPair<TMap<FGuid, FGuid>, TMap<FGuid, FGuid>>> CopiedIds;	 // copy -> (take ids, section ids)
	auto Rollback = [&]()
	{
		TArray<FString> UndoFailures;
		for (int32 Index = Done.Num() - 1; Index >= 0; --Index)
		{
			FString UndoError;
			if (!UndoShotStep(*Session, SceneRootPath, *Done[Index], UndoError))
			{
				UndoFailures.Add(FString::Printf(TEXT("undoing \"%s\": %s"), *Done[Index]->ToString(), *UndoError));
			}
		}
		Done.Reset();
		return UndoFailures.Num() > 0
			? FString::Printf(TEXT(" Some of it could not be undone (%s); see the Output Log."), *FString::Join(UndoFailures, TEXT("; ")))
			: FString();
	};
	for (const FShotStep& Step : Plan.BeforeCommit)
	{
		FString Revision, StepError;
		TMap<FGuid, FGuid> TakeIds, SectionIds;
		if (!RunShotStep(*Session, SceneRootPath, Step, Revision, TakeIds, SectionIds, StepError))
		{
			const FString Undo = Rollback();
			return Fail(FString::Printf(TEXT("%s failed (%s). Nothing was applied; the edits are still pending.%s"), *Step.ToString(), *StepError, *Undo));
		}
		Done.Add(&Step);
		if (!Revision.IsEmpty())
		{
			LastRevision = Revision;
		}
		if (Step.Kind == EShotStepKind::CopyRecord)
		{
			CopiedIds.Add(Step.Shot, TPair<TMap<FGuid, FGuid>, TMap<FGuid, FGuid>>(MoveTemp(TakeIds), MoveTemp(SectionIds)));
		}
	}

	// 2. The commit point: the playlist.
	FString PlaylistError;
	if (!UTheatreStatics::RebuildSceneClips(SceneRootPath, Plan.Playlist, Plan.bRegenerateManifest, &PlaylistError))
	{
		FString Undo = Rollback();
		// rebuild_scene_clips may have stopped part way: put the saved playlist back over the restored files.
		FString RestoreError;
		if (!UTheatreStatics::RebuildSceneClips(SceneRootPath, SavedOrder, Plan.bRegenerateManifest, &RestoreError))
		{
			Undo += FString::Printf(TEXT(" The saved playlist could not be rewritten either (%s): run Theatre.RebuildSceneClips."), *RestoreError);
		}
		return Fail(FString::Printf(TEXT("the clip playlist could not be rebuilt (%s). Nothing was applied; the edits are still pending.%s"), *PlaylistError, *Undo));
	}

	// 3. Committed. The draft's in-memory shots are the scene's now: a created shot keeps its draft object (transient, as
	// every shot built from scene data), its paths re-pointed and its take ids carried before it is re-read.
	TArray<FString> Failures;
	const FString SeqDir = FPaths::GetPath(SceneRootPath);
	TArray<UTheatreShots*> Created;
	TArray<const UTheatreShots*> Changed;
	for (UTheatreShots* Shot : DraftShots)
	{
		if (!Shot)
		{
			continue;
		}
		const TObjectPtr<UTheatreShots>* Source = DraftSourceOf.Find(Shot);
		if ((Source && *Source) || DraftNewShots.Contains(Shot))
		{
			Shot->ClearFlags(RF_Transient);
			Shot->SetFlags(RF_Transactional);
			if (Source && *Source)
			{
				const FString SourceName = (*Source)->ShotName.ToString();
				const FString NewName = Shot->ShotName.ToString();
				const FString SeqName = Session->SequenceName;
				Shot->RetargetFilePaths([&](const FString& Path) -> FString
				{
					return TheatreTimelineShotFolders::RetargetIntoShotFolder(Path, SeqDir, SeqName, SourceName, NewName);
				});
				if (DraftRenames.Contains(Shot))
				{
					CarrySceneDataIds(**Source, *Shot, /*TakeIdMap: keep (rename)*/ nullptr, nullptr);
				}
				else
				{
					const TPair<TMap<FGuid, FGuid>, TMap<FGuid, FGuid>>* Ids = CopiedIds.Find(NewName);
					const TMap<FGuid, FGuid> NoIds;
					CarrySceneDataIds(**Source, *Shot, Ids ? &Ids->Key : &NoIds, Ids ? &Ids->Value : nullptr);
				}
			}
			Created.Add(Shot);
			Changed.Add(Shot);
		}
		else if (const int32* SavedCount = DraftSavedFrameCounts.Find(Shot); SavedCount && *SavedCount != Shot->GetFrameCount())
		{
			Changed.Add(Shot);
		}
	}
	TArray<UTheatreShots*> Removed;
	for (UTheatreShots* Shot : DraftSavedShots)
	{
		if (Shot && !DraftShots.Contains(Shot))
		{
			Removed.Add(Shot);
		}
	}
	for (UTheatreShots* Shot : Removed)
	{
		if (SelectedShot == Shot)
		{
			SelectedShot = nullptr;
		}
		Shots.Remove(Shot);
	}
	CurrentScene->ReplaceShots(DraftShots);
	RecomputeShotStartFrame();
	CurrentScene->SetEndFrame(GetSceneEndFrame());

	// 4. Deletions: records of removed shots, renamed shots' old folders. Failures are reported; the edit stands.
	for (const FShotStep& Step : Plan.AfterCommit)
	{
		if (Step.Kind == EShotStepKind::DeleteShotUasset)
		{
			continue;	 // after the uasset refresh (step 6): the refreshed scene uasset no longer lists them
		}
		FString Revision, StepError;
		TMap<FGuid, FGuid> Unused, UnusedSections;
		if (!RunShotStep(*Session, SceneRootPath, Step, Revision, Unused, UnusedSections, StepError))
		{
			Failures.Add(FString::Printf(TEXT("%s: %s"), *Step.ToString(), *StepError));
		}
		else if (!Revision.IsEmpty())
		{
			LastRevision = Revision;
		}
	}

	// 5. Every created shot re-read from the sidecar: its ids, paths, active takes, found-on-disk files and save base
	// are what USD holds now. Before that, the session's revision follows this apply's own writes.
	if (!LastRevision.IsEmpty())
	{
		NoteSidecarWritten(LastRevision);
	}
	if (Created.Num() > 0)
	{
		FString ReloadError;
		if (!ReloadShotsFromSceneData(*Session, Created, ReloadError))
		{
			// The ids carried above keep the next save coherent; the next scene load rebuilds everything from USD.
			ForgetLoadedScene();
			Failures.Add(FString::Printf(TEXT("the new shots were written, but the timeline could not re-read them (%s); enter any shot and leave it (or restart Theatre) to load them from USD"), *ReloadError));
		}
	}

	// 6. This machine's copy for older builds: changed shots and the scene, then the uassets of shots that left.
	FString RefreshError;
	if (!RefreshUassetsAfterChange(*Session, Changed, Session->SidecarRevision, RefreshError))
	{
		Failures.Add(FString::Printf(TEXT("saved to USD, but the uasset copy for older Theatre builds was not refreshed (%s)"), *RefreshError));
	}
	for (const FShotStep& Step : Plan.AfterCommit)
	{
		FString StepError;
		if (Step.Kind == EShotStepKind::DeleteShotUasset && !DeleteShotUasset(*Session, Step.Shot, StepError))
		{
			Failures.Add(StepError);
		}
	}

	EndSceneDraft();
	RecomputeShotStartFrame();
	EndFrame = GetSceneEndFrame();
	if (CurrentFrame > EndFrame)
	{
		CurrentFrame = EndFrame;
	}
	InvalidateEvaluations();
	ApplyFrame(CurrentFrame.Value);

	// The playlist rebuild resyncs the stage, which replaces cam_<scope>'s actor: follow the new one (as at format 2).
	if (SceneModeTimeHandle.IsValid() && UTheatreStatics::IsShotDesignMode() && !PossessedSceneCameraActor.IsValid())
	{
		PossessedSceneCameraActor = FindSceneCameraActor();
		SwitchViewportToActor(PossessedSceneCameraActor.Get());
	}
	OnSceneDraftChanged.Broadcast();

	UE_LOG(LogTemp, Log, TEXT("ApplySceneDraft (scene data): %d step(s) before the playlist, playlist [%s], %d after; %d shot(s) created, %d removed."),
		Plan.BeforeCommit.Num(), *FString::Join(Plan.Playlist, TEXT(", ")), Plan.AfterCommit.Num(), Created.Num(), Removed.Num());
	if (Failures.Num() > 0)
	{
		const FString Joined = FString::Join(Failures, TEXT("; "));
		UE_LOG(LogTemp, Error, TEXT("ApplySceneDraft (scene data): applied, with problems: %s"), *Joined);
		if (OutError)
		{
			*OutError = FText::FromString(Joined);
		}
		return false;
	}
	return true;
}

void UTheatreTimeline::DiscardSceneDraft()
{
	if (!bSceneDraftActive || !CurrentScene)
	{
		return;
	}

	for (UTheatreShots* Shot : DraftSavedShots)
	{
		const int32* SavedCount = Shot ? DraftSavedFrameCounts.Find(Shot) : nullptr;
		if (SavedCount && *SavedCount != Shot->GetFrameCount())
		{
			Shot->SetFrameCount(*SavedCount);
		}
	}
	CurrentScene->ReplaceShots(DraftSavedShots);
	if (SelectedShot && !DraftSavedShots.Contains(SelectedShot))
	{
		SelectedShot = nullptr;
	}
	EndSceneDraft();

	RecomputeShotStartFrame();
	EndFrame = GetSceneEndFrame();
	if (CurrentFrame > EndFrame)
	{
		CurrentFrame = EndFrame;
	}
	InvalidateEvaluations();
	ApplyFrame(CurrentFrame.Value);
	OnSceneDraftChanged.Broadcast();
}

UTheatreShots* UTheatreTimeline::LoadShot(const FName& ShotName)
{
	FText DraftReason;
	if (bSceneDraftActive && !CanLeaveCurrentShot(&DraftReason))
	{
		UE_LOG(LogTemp, Warning, TEXT("LoadShot %s refused: %s"), *ShotName.ToString(), *DraftReason.ToString());
		return nullptr;
	}

	if (!CurrentScene && !LoadScene())
	{
		UE_LOG(LogTemp, Error, TEXT("The current scene hasn't been set."));
		return nullptr;
	}
	
	for (UTheatreShots* Shot : CurrentScene->GetShots())
	{
		if (Shot->ShotName == ShotName)
		{
			if (CurrentShot && CurrentShot != Shot)
			{
				FText Reason;
				if (!CanLeaveCurrentShot(&Reason))
				{
					UE_LOG(LogTemp, Warning, TEXT("LoadShot %s refused: %s"), *ShotName.ToString(), *Reason.ToString());
					return nullptr;
				}
				// Leaving the previous shot: its shot-scoped runtime must not outlive it.
				CurrentShot->OnShotUnload();
			}
			CurrentShot = Shot;

			// Resolve the loaded stage actor first — we need its root path
			// for the EnterShot dispatch below.
			for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
			{
				CurrentUsdStage = *It;
				break;
			}

			if (CurrentUsdStage)
			{
				const FString StagePath = CurrentUsdStage->RootLayer.FilePath;
				if (!StagePath.IsEmpty())
				{
					UTheatreStatics::EnterShot(StagePath, ShotName.ToString());
				}
			}
			else
			{
				UE_LOG(LogTemp, Error, TEXT("LoadShot: no UsdStageActor in level"));
			}

			// OnShotLoad runs the shot's per-load setup (UsdStageActor wiring,
			// EndFrame computation, takes map). Its legacy load-the-USD path
			// has been removed; composition is handled by EnterShot above.
			CurrentShot->OnShotLoad();

			// Auto-populate any chr/camera prims that exist on stage but aren't
			// in this shot yet. Safe to run on every load — new prims added since
			// the shot was created get picked up, existing ones are left untouched.
			SyncMissingPrimsToShot();

			// Keep listening for resyncs on this stage so newly created cameras/
			// characters get synced into the shot live, not just on next shot-open.
			EnsureBoundToStage(CurrentUsdStage);

			// Per explicit user request: default every camera's Focus Method/Distance to something
			// editable (Manual, 250m) unless USD already has a prior save -- called here, not from
			// OnShotLoad, since by this point SyncMissingPrimsToShot has already run and this shot's
			// camera actors are guaranteed to exist (same point STimelineOutliner's own OnShotLoaded-
			// broadcast camera-pilot logic already relies on being safe). Runs before the broadcast so
			// any listener that pilots/reads a camera off this event sees the corrected value already.
			CurrentShot->FixUpDegenerateCameraFocusDistances();

			// Anim takes saved with no length (file-dialog takes before 2026-11-13) read it from their file, in memory.
			CurrentShot->FillMissingAnimTakeLengths();

			OnShotLoaded.Broadcast(Shot);
			UTheatreStatics::RefreshCameraBodyVisibility();	// bodies show inside a shot (lead 2026-11-04)
			if (CurrentUsdStage)
			{
				UpdateShotActors();
			}
			CurrentFrame = Shot->ShotStartFrame;
			StartFrame   = Shot->ShotStartFrame;
			EndFrame     = Shot->GetEndFrame();

			SetViewRange(FFrameNumberRange(StartFrame - 50, EndFrame + 50));
			return Shot;
		}
	}

	UE_LOG(LogTemp, Error, TEXT("Failed to load Shot: %s"), *ShotName.ToString());
	return nullptr;
}

void UTheatreTimeline::SyncMissingPrimsToShot()
{
	if (!CurrentShot || !CurrentUsdStage)
	{
		return;
	}

	const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
	if (SeqName.IsEmpty())
	{
		return;
	}

	const FString StagePath = CurrentUsdStage->RootLayer.FilePath;
	const FString ChrPrefix = TEXT("/world/") + SeqName + TEXT("/chr/");
	const FString CamPrefix = TEXT("/world/") + SeqName + TEXT("/cameras/");
	const FString ScnCamPath = GetSceneCameraPrimPath(SeqName);

	TArray<FString> AllPrims = UTheatreStatics::ListPrimsOnStage(StagePath);
	TArray<FString> MissingPrims;
	for (const FString& PrimPath : AllPrims)
	{
		const bool bIsChrSlot = PrimPath.StartsWith(ChrPrefix)
			&& !PrimPath.Mid(ChrPrefix.Len()).Contains(TEXT("/"));
		const bool bIsCamSlot = PrimPath.StartsWith(CamPrefix)
			&& !PrimPath.Mid(CamPrefix.Len()).Contains(TEXT("/")) && !PrimPath.EndsWith(ScnCamPath);

		if (bIsChrSlot || bIsCamSlot)
			MissingPrims.Add(PrimPath);
	}

	if (MissingPrims.Num() > 0)
	{
		const TArray<FString> Before = CurrentShot->ShotPrims;
		CurrentShot->PopulateInitialPrims(MissingPrims);
		// Slice C2: a shot built from USD scene data is written only when the list changed (this runs on every shot
		// load; a sidecar write per load would be a new revision per load). The uasset path saves as before.
		if (!TheatreSceneData::IsSceneDataShot(CurrentShot) || CurrentShot->ShotPrims != Before)
		{
			CurrentShot->SaveShot();
		}
	}
}

void UTheatreTimeline::EnsureBoundToStage(AUsdStageActor* StageActor)
{
	if (!StageActor || ObservedStageActor.Get() == StageActor)
	{
		return; // already bound to this stage (or nothing to bind)
	}

	if (AUsdStageActor* Previous = ObservedStageActor.Get())
	{
		Previous->OnPrimChanged.Remove(PrimChangedHandle);
		Previous->OnPreStageChanged.Remove(PreStageChangedHandle);
	}

	PrimChangedHandle = StageActor->OnPrimChanged.AddUObject(this, &UTheatreTimeline::OnUsdPrimChanged);
	PreStageChangedHandle = StageActor->OnPreStageChanged.AddUObject(this, &UTheatreTimeline::OnObservedStagePreChanged);
	ObservedStageActor = StageActor;
}

void UTheatreTimeline::OnObservedStagePreChanged()
{
	// OnPreStageChanged fires inside SetRootLayer / CloseUsdStage after UnloadUsdStage, while the pxr stage is
	// still open - the last moment exit_shot can run against it. Theatre never isolates layers, the other
	// broadcaster (USDStageActor.cpp IsolateLayer).
	LeaveShotBeforeStageChange(TEXT("the USD stage is closing or changing"));
}

bool UTheatreTimeline::ExitCurrentShot(const FString& StagePath, FString* OutError)
{
	const UTheatreShots* Shot = CurrentShot;
	if (!Shot)
	{
		if (OutError)
		{
			*OutError = TEXT("no shot is entered");
		}
		return false;
	}

	const float Fps = GetTargetFrameRate();
	const float MasterStart = (float)Shot->StartFrame.Value;
	const float ShotStart = (float)Shot->ShotStartFrame.Value;
	const float ShotEnd = ShotStart + Shot->ShotDuration * Fps;
	return UTheatreStatics::ExitShot(StagePath, Shot->ShotName.ToString(), MasterStart, ShotStart, ShotEnd, Shot->ActiveCamera,
		CurrentScene ? CurrentScene->GetShotNames() : TArray<FString>(), OutError);
}

bool UTheatreTimeline::RefreshCurrentShotClip(FString* OutError)
{
	const UTheatreShots* Shot = CurrentShot;
	AUsdStageActor* StageActor = ObservedStageActor.IsValid() ? ObservedStageActor.Get() : CurrentUsdStage;
	if (!Shot || !StageActor || !StageActor->GetUsdStage())
	{
		if (OutError)
		{
			*OutError = !Shot ? TEXT("no shot is entered") : TEXT("no open stage");
		}
		return false;
	}
	// Same path ExitToSceneView hands ExitShot.
	const FString StagePath = StageActor->RootLayer.FilePath;
	const FString ShotName = Shot->ShotName.ToString();

	// 1. The shot's edits to disk (the viewport Save: in a shot, save_root_layer resolves to the edits layer).
	SaveScene();

	// 2. Re-flatten the clip + bake the active camera, then rebuild the playlist, exactly as exit_shot does with shot_order.
	const float Fps = GetTargetFrameRate();
	const float ShotStart = (float)Shot->ShotStartFrame.Value;
	const float ShotEnd = ShotStart + Shot->ShotDuration * Fps;
	if (!UTheatreStatics::UpdateShotClip(StagePath, ShotName, ShotStart, ShotEnd, Shot->ActiveCamera, /*bUpdatePlaylist*/ false, OutError))
	{
		return false;
	}
	TArray<FString> ShotOrder = CurrentScene ? CurrentScene->GetShotNames() : TArray<FString>();
	if (!ShotOrder.Contains(ShotName))
	{
		ShotOrder = { ShotName };
	}
	if (!UTheatreStatics::RebuildSceneClips(StagePath, ShotOrder, /*bRegenerateManifest*/ true, OutError))
	{
		return false;
	}
	UE_LOG(LogTemp, Display, TEXT("[render] %s: edits saved and clip re-flattened for a render from inside the shot."), *ShotName);
	return true;
}

bool UTheatreTimeline::LeaveShotBeforeStageChange(const TCHAR* Why)
{
	UTheatreShots* Shot = CurrentShot;
	if (!Shot || bLeavingShotForStageChange || ShotLeftDuringExit.Get() == Shot)
	{
		return true;
	}
	TGuardValue<bool> ReentryGuard(bLeavingShotForStageChange, true);

	AUsdStageActor* StageActor = ObservedStageActor.IsValid() ? ObservedStageActor.Get() : CurrentUsdStage;
	if (!StageActor || !StageActor->GetUsdStage())
	{
		UE_LOG(LogTemp, Warning, TEXT("[shot-guard] %s while inside %s, but no open stage is left to exit it on."),
			Why, *Shot->ShotName.ToString());
		return false;
	}
	// Same path ExitToSceneView hands ExitShot (STheatreTimeline.cpp).
	const FString StagePath = StageActor->RootLayer.FilePath;
	const FString ShotName = Shot->ShotName.ToString();

	// The stage is going away: drop the notices exit_shot's sublayer swap raises instead of rebuilding every
	// generated component for a composition nobody will see. Python / pxr still see every change.
	FScopedBlockNoticeListening BlockRebuild(StageActor);

	bool bExited = false;
	FString Error;
	FText CannotLeaveReason;
	if (!CanLeaveCurrentShot(&CannotLeaveReason))
	{
		Error = CannotLeaveReason.ToString();
	}
	else
	{
		bExited = ExitCurrentShot(StagePath, &Error);
	}

	if (bExited)
	{
		UE_LOG(LogTemp, Display, TEXT("[shot-guard] %s while inside %s: left the shot first (edits saved, clip updated, scene root back to its scene form)."),
			Why, *ShotName);
	}
	else
	{
		UE_LOG(LogTemp, Error, TEXT("[shot-guard] %s while inside %s: could not leave the shot (%s). Its edits / clip may not be saved; removing its layout from the scene root in memory."),
			Why, *ShotName, *Error);
	}
	// Either way, finish at the root's Set Design form ([master], what is on disk): exit_shot_design drops
	// scene_clips and - the fallback - any shot lay exit_shot did not get to. Anything that saves the root on
	// the way out (the USD stage editor's close prompt, when enabled) then writes nothing new.
	UTheatreStatics::ExitShotDesign(StagePath);

	if (IsEngineExitRequested())
	{
		ShotLeftDuringExit = Shot;
	}
	else
	{
		UnloadShot();
	}
	return bExited;
}

void UTheatreTimeline::LeaveShotForEditorShutdown()
{
	LeaveShotBeforeStageChange(TEXT("the editor is closing"));
}

void UTheatreTimeline::OnUsdPrimChanged(const FString& PrimPath, bool bResync)
{
	// Only resyncs can mean a new prim appeared; info-only changes can't add prims.
	if (!bResync || !CurrentShot)
	{
		return;
	}

	const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
	if (SeqName.IsEmpty())
	{
		return;
	}

	const FString ChrPrefix = TEXT("/world/") + SeqName + TEXT("/chr/");
	const FString CamPrefix = TEXT("/world/") + SeqName + TEXT("/cameras/");

	FString MatchedPrefix, Rest;
	if (PrimPath.StartsWith(ChrPrefix))
	{
		MatchedPrefix = ChrPrefix;
		Rest = PrimPath.Mid(ChrPrefix.Len());
	}
	else if (PrimPath.StartsWith(CamPrefix))
	{
		MatchedPrefix = CamPrefix;
		Rest = PrimPath.Mid(CamPrefix.Len());
	}
	else
	{
		// Resync is unrelated to chr/cameras (e.g. a prop, or an env prim) - cheap
		// bail, no stage query. This is the common case for most resyncs.
		return;
	}

	// Reduce to the top-level slot name, e.g. "char1" out of "char1/root/Animation".
	// Recording/activating a take resyncs deep under a slot that's already in the
	// shot, so this is what makes that the overwhelmingly common case here.
	FString SlotName = Rest;
	int32 SlashIndex;
	if (Rest.FindChar(TEXT('/'), SlashIndex))
	{
		SlotName = Rest.Left(SlashIndex);
	}

	if (!SlotName.IsEmpty() && CurrentShot->ShotPrims.Contains(MatchedPrefix + SlotName))
	{
		// Already tracked - this resync is almost certainly a take recording/activation
		// on a prim already in the shot, not a new camera/character. Skip the stage query.
		return;
	}

	// Either a genuinely new slot, or the resync collapsed all the way up to the bare
	// chr/cameras scope itself (SlotName empty) - either way, fall through to the same
	// scan-and-diff shot-open already relies on.
	SyncMissingPrimsToShot();
}

bool UTheatreTimeline::BufferShot()
{
	return true;
}

bool UTheatreTimeline::UnloadShot()
{
	UTheatreShots* UnloadedShot = CurrentShot;
	CurrentShot = nullptr;
	if (UnloadedShot)
	{
		if (!UnloadedShot->ActiveCamera.IsEmpty())
		{
			LastShotCameraPrim = UnloadedShot->ActiveCamera;
		}
		// Shot-scoped runtime (GenAnim notice subscription, take projection) goes with the shot - previously
		// never called, so an exited shot kept refreshing from USD notices in scene view / set design.
		UnloadedShot->OnShotUnload();
		OnShotUnloaded.Broadcast(UnloadedShot);
		UTheatreStatics::RefreshCameraBodyVisibility();	// back in the scene view: hidden in Shot Design
	}
	return true;
}

bool UTheatreTimeline::CanLeaveCurrentShot(FText* OutReason) const
{
	if (bSceneDraftActive)
	{
		if (OutReason)
		{
			*OutReason = FText::Format(
				NSLOCTEXT("TheatreTimeline", "CannotLeaveSceneDraft", "{0} unapplied scene {0}|plural(one=edit,other=edits). Apply or discard them first."),
				GetSceneDraftEditCount());
		}
		return false;
	}
	if (!CurrentShot)
	{
		return true;
	}
	// Never mid-recording: a countdown would fire into the previous shot's take, and a running capture
	// would keep sampling / commit against a shot that is no longer loaded.
	if (UTheatreCameraTake::bIsRecording() || UTheatreCameraTake::bIsCountingDown()
		|| UTheatreVCamTake::IsRecording() || UTheatreVCamTake::IsCountingDown())
	{
		if (OutReason)
		{
			*OutReason = NSLOCTEXT("TheatreTimeline", "CannotLeaveShotRecording", "A take is recording. Stop or cancel the recording before leaving the shot.");
		}
		return false;
	}
	const UTheatreGenAnimBaker* Baker = GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>() : nullptr;
	if (Baker && Baker->IsBaking())
	{
		if (OutReason)
		{
			*OutReason = FText::Format(
				NSLOCTEXT("TheatreTimeline", "CannotLeaveShotBaking", "A character bake is running ({0}). Wait for it to finish, or cancel it, before leaving the shot."),
				FText::FromString(FPaths::GetBaseFilename(Baker->GetActiveTakePath())));
		}
		return false;
	}
	return true;
}

void UTheatreTimeline::RecomputeShotStartFrame()
{
	if (!CurrentScene)
		return;
	
	int32 Accumulated = 0;
	for (UTheatreShots* Shot : CurrentScene->GetShots())
	{
		if (!Shot)
			continue;
		
		Shot->StartFrame = FFrameNumber(Accumulated);
		Accumulated += Shot->GetFrameCount();
	}
}

FFrameNumber UTheatreTimeline::GetSceneEndFrame() const
{
	int32 FrameCount = 0;
	if (CurrentScene)
	{
		for (const UTheatreShots* Shot : CurrentScene->GetShots())
		{
			if (Shot)
			{
				FrameCount += Shot->GetFrameCount();
			}
		}
	}
	return FFrameNumber(FMath::Max(FrameCount - 1, 0));
}

UTheatreShots* UTheatreTimeline::GetShotForMasterFrame(FFrameNumber Frame) const
{
	if (!CurrentScene)
		return nullptr;
	
	for (UTheatreShots* Shot : CurrentScene->GetShots())
	{
		if (!Shot)
			continue;
		
		const FFrameNumber ShotEnd = Shot->StartFrame + Shot->GetFrameCount();
		if (Frame >= Shot->StartFrame && Frame < ShotEnd)
			return Shot;
	}
	
	return nullptr;
}

void UTheatreTimeline::EnterSceneMode(const FString& SceneStagePath)
{
	if (!CurrentScene)
		return;
	
	// Recompute in-memory shot start offsets
	RecomputeShotStartFrame();
	
	// Find the cache / USDStageActor
	SceneStageActor = nullptr;
	for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
	{
		SceneStageActor = *It;
		CurrentUsdStage = *It;
		break;
	}
	
	if (!SceneStageActor)
	{
		UE_LOG(LogTemp, Error, TEXT("EnterSceneMode: no UsdStageActor found"));
		return;
	}
	
	// Point the stage actor at the scene .usda only if it's not already
	// pointing there. The persistent-stage flow (post-OpenStage) leaves
	// RootLayer.FilePath == SceneStagePath, so the property-changed reload
	// path is unnecessary — and triggering it would defeat the surgical
	// sublayer mutations done by ExitShot on the way back to scene mode.
	if (SceneStageActor->RootLayer.FilePath != SceneStagePath)
	{
		SceneStageActor->Modify();
		SceneStageActor->RootLayer.FilePath = SceneStagePath;
		FProperty* Prop = FindFieldChecked<FProperty>(
			AUsdStageActor::StaticClass(),
			GET_MEMBER_NAME_CHECKED(AUsdStageActor, RootLayer));
		FPropertyChangedEvent PropEvent(Prop);
		SceneStageActor->PostEditChangeProperty(PropEvent);
	}
	
	StartFrame = FFrameNumber(0);
	EndFrame = GetSceneEndFrame();
	SetViewRange(FFrameNumberRange(FFrameNumber(-50), EndFrame + FFrameNumber(50)));
	SetCurrentTime(StartFrame);
	
	// Possess cam_<scope>'s OWN generated actor directly -- it already carries
	// whichever shot's ActiveCamera was baked into the composed clip (see
	// animlib._bake_active_camera_to_clip), transform AND intrinsics both, so
	// there is nothing left for this function to copy manually.
	AActor* SceneCamActor = FindSceneCameraActor();
	if (!SceneCamActor)
	{
		UE_LOG(LogTemp, Warning, TEXT("EnterSceneMode: cam_<scope> has no generated "
			"camera actor yet on %s -- viewport left unpossessed."), *SceneStagePath);
	}
	PossessedSceneCameraActor = SceneCamActor;
	SwitchViewportToActor(SceneCamActor);

	if (SceneModeTimeHandle.IsValid())
		OnTheatreTimeChanged.Remove(SceneModeTimeHandle);

	SceneModeTimeHandle = OnTheatreTimeChanged.AddUObject(this, &UTheatreTimeline::OnSceneModeFrameChanged);
}

void UTheatreTimeline::ExitSceneMode()
{
	if (SceneModeTimeHandle.IsValid())
	{
		OnTheatreTimeChanged.Remove(SceneModeTimeHandle);
		SceneModeTimeHandle.Reset();
	}

	SwitchViewportToActor(nullptr);
	PossessedSceneCameraActor = nullptr;
	SceneStageActor = nullptr;
}

void UTheatreTimeline::OnSceneModeFrameChanged(FFrameNumber OldFrame, FFrameNumber NewFrame)
{
	if (!IsValid(SceneStageActor))
		return;

	// cam_<scope>'s transform/intrinsics update themselves as CurrentUsdStage->
	// SetTime() has already re-evaluated the composed stage before this
	// broadcast -- nothing to copy here. This only guards against a value-clip
	// active-switch destroying/regenerating cam_<scope>'s actor out from under
	// an already-possessed pointer; unverified whether that actually happens
	// in practice (flag for manual QA across a shot boundary in scene mode),
	// but the check is one IsValid() in the common case, so it costs nothing
	// to keep either way.
	if (PossessedSceneCameraActor.IsValid())
		return;

	AActor* SceneCamActor = FindSceneCameraActor();
	PossessedSceneCameraActor = SceneCamActor;
	SwitchViewportToActor(SceneCamActor);
}

AActor* UTheatreTimeline::FindSceneCameraActor() const
{
	if (!IsValid(SceneStageActor))
		return nullptr;

	const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
	if (SeqName.IsEmpty())
		return nullptr;

	const FString CamScopePath = GetSceneCameraPrimPath(SeqName);
	// GetGeneratedComponent, NOT GetGeneratedAssets -- the latter is for shared
	// content assets (UStaticMesh, USkeletalMesh, ...), not per-instance spawned
	// scene actors. GetGeneratedComponent is the API UTheatreShots::GetActiveCameraActor
	// already uses successfully for the identical prim-path-to-live-camera lookup.
	if (USceneComponent* Comp = SceneStageActor->GetGeneratedComponent(CamScopePath))
	{
		// Cast, not a blind GetOwner(): GetGeneratedComponent's own doc notes it
		// "may correspond to a parent prim, if the prim at PrimPath was collapsed"
		// -- the cast fails closed if collapse ever hands back a non-camera owner.
		return Cast<ACameraActor>(Comp->GetOwner());
	}
	return nullptr;
}

namespace
{
	/** Re-flatten and re-key one shot's clip from its saved edits, with the values ExitToSceneView hands exit_shot. */
	bool AddShotClipFor(const FString& StagePath, const UTheatreShots& Shot, float Fps, FString& OutError)
	{
		const float ShotStart = (float)Shot.ShotStartFrame.Value;
		TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("scene_root_path"), StagePath);
		Kwargs->SetStringField(TEXT("shot_name"), Shot.ShotName.ToString());
		Kwargs->SetNumberField(TEXT("master_start"), (float)Shot.StartFrame.Value);
		Kwargs->SetNumberField(TEXT("shot_start"), ShotStart);
		Kwargs->SetNumberField(TEXT("shot_end"), ShotStart + Shot.ShotDuration * Fps);
		Kwargs->SetStringField(TEXT("shot_cam"), Shot.ActiveCamera);

		FString ResultOrError;
		if (!UTheatreStatics::TheatreExecutePythonCmdJson(TEXT("add_shot_clip"), Kwargs, ResultOrError))
		{
			OutError = FString::Printf(TEXT("shot %s: %s"), *Shot.ShotName.ToString(), *ResultOrError);
			return false;
		}
		return true;
	}
}

int32 UTheatreTimeline::RebuildSceneClips(FString& OutError)
{
	if (GetCurrentShot())
	{
		OutError = TEXT("leave the shot first (leaving it rebuilds its clip)");
		return -1;
	}
	if (!CurrentScene)
	{
		OutError = TEXT("no scene loaded");
		return -1;
	}
	AUsdStageActor* StageActor = IsValid(SceneStageActor) ? SceneStageActor.Get() : CurrentUsdStage;
	if (!IsValid(StageActor) && GEditor)
	{
		for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
		{
			StageActor = *It;
			break;
		}
	}
	if (!IsValid(StageActor) || StageActor->RootLayer.FilePath.IsEmpty())
	{
		OutError = TEXT("no USD stage actor loaded");
		return -1;
	}
	// 4.0.1: refused on a scene that keeps its shots in USD (scene format 3; doc 117 risk 9). The one shared gate.
	if (TheatreSceneData::RefuseUassetShotTool(TEXT("Theatre.RebuildSceneClips"), StageActor->RootLayer.FilePath, &OutError))
	{
		return -1;
	}

	// The same values ExitToSceneView hands exit_shot for each shot.
	const FString StagePath = StageActor->RootLayer.FilePath;
	const float Fps = GetTargetFrameRate();
	int32 Rebuilt = 0;
	for (UTheatreShots* Shot : CurrentScene->GetShots())
	{
		if (!Shot)
		{
			continue;
		}
		if (!AddShotClipFor(StagePath, *Shot, Fps, OutError))
		{
			return -1;
		}
		++Rebuilt;
	}
	return Rebuilt;
}

static FAutoConsoleCommand GTheatreRebuildSceneClipsCmd(
	TEXT("Theatre.RebuildSceneClips"),
	TEXT("Re-flatten and re-key every shot's clip from its saved edits, as leaving each shot does. Run outside a shot."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		if (!TSS)
		{
			return;
		}
		FString Error;
		const int32 Rebuilt = TSS->RebuildSceneClips(Error);
		const FString Message = Rebuilt >= 0
			? FString::Printf(TEXT("Rebuilt the clips of %d shot(s)."), Rebuilt)
			: FString::Printf(TEXT("Rebuild clips failed: %s"), *Error);
		UE_LOG(LogTemp, Display, TEXT("Theatre.RebuildSceneClips: %s"), *Message);
		STheatreToast::Show(FText::FromString(Message), 5.f);
	}));

static FAutoConsoleCommand GTheatreRepairShotCamerasCmd(
	TEXT("Theatre.RepairShotCameras"),
	TEXT("Theatre.RepairShotCameras <scene .usda> [camera prim]: for every shot asset of the scene's sequence, drop the cameras that no ")
	TEXT("longer exist (and their camera takes), list the real ones, point a shot's camera at a real one (the given one first), then ")
	TEXT("rebuild every shot's clip. Run outside a shot."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		if (!TSS || Args.Num() < 1)
		{
			UE_LOG(LogTemp, Error, TEXT("Theatre.RepairShotCameras: usage <scene .usda> [camera prim]"));
			return;
		}
		if (TSS->GetCurrentShot())
		{
			UE_LOG(LogTemp, Error, TEXT("Theatre.RepairShotCameras: leave the shot first"));
			return;
		}

		FString StagePath = Args[0];
		FPaths::NormalizeFilename(StagePath);
		// 4.0.1: it walks /Game shot uassets - refused on a scene that keeps its shots in USD (scene format 3).
		if (TheatreSceneData::RefuseUassetShotTool(TEXT("Theatre.RepairShotCameras"), StagePath))
		{
			return;
		}
		const FString SeqName = FPaths::GetCleanFilename(FPaths::GetPath(StagePath));
		const FString PreferredCamera = Args.IsValidIndex(1) ? Args[1] : FString();

		// The cameras master defines, read off the scene's own composition (not a shot's).
		const UE::FUsdStage Stage = UnrealUSDWrapper::OpenStage(*StagePath, EUsdInitialLoadSet::LoadNone, /*bUseStageCache*/ false);
		const FString CamerasScope = FString::Printf(TEXT("/world/%s/cameras"), *SeqName);
		const FString SceneCamera = FString::Printf(TEXT("%s/cam_%s"), *CamerasScope, *SeqName);	// GetSceneCameraPrimPath
		const UE::FUsdPrim CamerasPrim = Stage ? Stage.GetPrimAtPath(UE::FSdfPath(*CamerasScope)) : UE::FUsdPrim();
		if (!CamerasPrim)
		{
			UE_LOG(LogTemp, Error, TEXT("Theatre.RepairShotCameras: no %s on %s"), *CamerasScope, *StagePath);
			return;
		}
		TArray<FString> RealCameras;
		for (const UE::FUsdPrim& Child : CamerasPrim.GetChildren())
		{
			const FString Path = Child.GetPrimPath().GetString();
			if (Child.IsA(TEXT("Camera")) && Path != SceneCamera)
			{
				RealCameras.Add(Path);
			}
		}

		const FString ShotFolder = FString::Printf(TEXT("/Game/sequences/%s"), *SeqName);
		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		AssetRegistry.ScanPathsSynchronous({ShotFolder}, /*bForceRescan*/ true);
		TArray<FAssetData> Assets;
		AssetRegistry.GetAssetsByPath(FName(*ShotFolder), Assets, /*bRecursive*/ false);

		const float Fps = TSS->GetTargetFrameRate();
		int32 Changed = 0;
		int32 Rebuilt = 0;
		for (const FAssetData& Asset : Assets)
		{
			UTheatreShots* Shot = Cast<UTheatreShots>(Asset.GetAsset());
			if (!Shot)
			{
				continue;
			}
			Changed += Shot->RepairCameras(CamerasScope + TEXT("/"), RealCameras, PreferredCamera) ? 1 : 0;
			FString Error;
			if (!AddShotClipFor(StagePath, *Shot, Fps, Error))
			{
				UE_LOG(LogTemp, Error, TEXT("Theatre.RepairShotCameras: rebuild clip failed: %s"), *Error);
				continue;
			}
			++Rebuilt;
		}
		UE_LOG(LogTemp, Display, TEXT("Theatre.RepairShotCameras: cameras [%s]; repaired %d shot(s), rebuilt %d clip(s)."),
			*FString::Join(RealCameras, TEXT(", ")), Changed, Rebuilt);
	}));

AActor* UTheatreTimeline::PilotLastShotCamera()
{
	AUsdStageActor* StageActor = IsValid(SceneStageActor) ? SceneStageActor.Get() : CurrentUsdStage;
	if (!IsValid(StageActor) && GEditor)
	{
		for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
		{
			StageActor = *It;
			break;
		}
	}
	if (!IsValid(StageActor))
	{
		return nullptr;
	}

	auto CameraActorAt = [StageActor](const FString& PrimPath) -> AActor*
	{
		USceneComponent* Comp = PrimPath.IsEmpty() ? nullptr : StageActor->GetGeneratedComponent(PrimPath);
		return Comp ? Cast<ACameraActor>(Comp->GetOwner()) : nullptr;
	};

	FString PrimPath = LastShotCameraPrim;
	AActor* CameraActor = CameraActorAt(PrimPath);
	if (!CameraActor)
	{
		// No camera chosen yet (or it was deleted): the first camera of the scope, skipping cam_<scope> -- the scene
		// camera, which only means something while the scene clips compose.
		const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
		const UE::FUsdStage& Stage = StageActor->GetUsdStage();
		if (Stage && !SeqName.IsEmpty())
		{
			const FString SceneCamPath = GetSceneCameraPrimPath(SeqName);
			const UE::FUsdPrim Cameras = Stage.GetPrimAtPath(UE::FSdfPath(*FString::Printf(TEXT("/world/%s/cameras"), *SeqName)));
			for (const UE::FUsdPrim& Child : Cameras ? Cameras.GetChildren() : TArray<UE::FUsdPrim>())
			{
				const FString ChildPath = Child.GetPrimPath().GetString();
				if (ChildPath == SceneCamPath || !Child.IsActive())
				{
					continue;
				}
				// A camera slot may be the Camera prim itself or an Xform wrapping one; GetGeneratedComponent
				// resolves either to the generated camera.
				if (AActor* Found = CameraActorAt(ChildPath))
				{
					PrimPath = ChildPath;
					CameraActor = Found;
					break;
				}
			}
		}
	}
	if (!CameraActor)
	{
		UE_LOG(LogTemp, Warning, TEXT("PilotLastShotCamera: no camera to put on the viewport."));
		return nullptr;
	}

	// The scene-mode frame check re-pilots only when this is invalid, so it must not swap the camera back.
	PossessedSceneCameraActor = CameraActor;
	if (UTheatreVCamTake::IsSessionActive())
	{
		// An armed VCam holds the viewport; take it once the session ends (same rule as the timeline outliner).
		UTheatreVCamTake::SetPilotAfterSession(CameraActor);
	}
	else
	{
		SwitchViewportToActor(CameraActor);
	}
	UE_LOG(LogTemp, Log, TEXT("PilotLastShotCamera: viewport on %s."), *PrimPath);
	return CameraActor;
}

FString UTheatreTimeline::GetSceneCameraPrimPath(const FString& SeqName)
{
	return FString::Printf(TEXT("/world/%s/cameras/cam_%s"), *SeqName, *SeqName);
}

void UTheatreTimeline::SwitchViewportToActor(AActor* Actor)
{
	// PATH B: drive the shell viewport to follow the actor through the viewport-handle bus,
	// instead of the Level Editor's perspective viewport client (absent in Theatre.exe).
	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		ViewportService->SetPilotActor(Actor);
	}
}
