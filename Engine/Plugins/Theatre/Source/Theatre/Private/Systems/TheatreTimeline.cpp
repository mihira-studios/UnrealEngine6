// Fill out your copyright notice in the Description page of Project Settings.


#include "Systems/TheatreTimeline.h"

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
#include "Misc/Paths.h"

#include "CineCameraActor.h"
#include "CineCameraComponent.h"
//#include "LevelEditorViewportClient.h"
//#include "LevelEditorViewport.h"
#include "UsdWrappers/UsdStage.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdPrim.h"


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
	}
	PrimChangedHandle.Reset();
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

	// Fixed step advancement
	while (TrackedDeltaTime >= FixedStep)
	{
		TrackedDeltaTime -= FixedStep;
		FFrameNumber PreviousFrame = CurrentFrame;
		++CurrentFrame;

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
	if (RecordingCameraActor)
	{
		CachedLocation = RecordingCameraActor->GetActorLocation();
		CachedRotation = RecordingCameraActor->GetActorRotation();
	}

	CurrentUsdStage->SetTime(TimeCode);
	LastEvaluatedTimeCode = TimeCode;

	if (RecordingCameraActor && CachedLocation.IsSet())
	{
		RecordingCameraActor->SetActorLocation(CachedLocation.GetValue());
		RecordingCameraActor->SetActorRotation(CachedRotation.GetValue());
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
		SaveScene();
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
		SaveScene();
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
	
	// Mark the package as dirty and save it.
	CurrentShot->MarkPackageDirty();	
	TArray<UPackage*> PaksToSave;
	PaksToSave.Add(CurrentShot->GetPackage());
	UEditorLoadingAndSavingUtils::SavePackages(PaksToSave, false);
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

	// The range follows the shots, computed as EnterSceneMode and every shot edit do; the asset's stored range is ignored.
	StartFrame = FFrameNumber(0);
	EndFrame = FFrameNumber(0);
	for (UTheatreShots* Shot : Shots)
	{
		if (Shot)
			EndFrame.Value += FMath::CeilToInt(Shot->ShotDuration * TargetFrameRate);
	}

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

void UTheatreTimeline::SaveScene()
{
	CurrentScene->MarkPackageDirty();
	
	TArray<UPackage*> PaksToSave;
	PaksToSave.Add(CurrentScene->GetPackage());
	UEditorLoadingAndSavingUtils::SavePackages(PaksToSave, false);
	
	if (CurrentShot && CurrentUsdStage)
	{
		// CurrentUsdStage->GetUsdStage().GetEditTarget().Save();
		TArray<UE::FSdfLayer> Layers = CurrentUsdStage->GetUsdStage().GetLayerStack();
		
		for (const UE::FSdfLayer& Layer : Layers)
		{
			if (Layer.IsDirty() && !Layer.IsAnonymous())
			{
				bool bSaved = Layer.Save();
				UE_LOG(LogTemp, Log, TEXT("Saved Layer: %s | Success: %d"), *Layer.GetIdentifier(), bSaved);
			}
		}
	}
}


TObjectPtr<UTheatreShots> UTheatreTimeline::CreateShot(const FName& ShotName, float ShotDuration)
{
	//If current scene has a shot of the given name, do nothing
	for (UTheatreShots* Shot : CurrentScene->GetShots())
	{
		if (Shot->ShotName == ShotName)
		{
			return nullptr;
		}
	}
	
	const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
	if (SeqName.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("Context hasn't been set properly. Please launch via mvlShell."));
		return nullptr;
	}
	
	// Load by path (e.g., /Game/sequences/{SequenceName}/{ShotName})
	FStringFormatNamedArguments Args;
	Args.Add("SeqName", SeqName);
	Args.Add("ShotName", ShotName.ToString());
	
	FString ShotAssetPath = FString::Format(TEXT("/Game/sequences/{SeqName}/{SeqName}_{ShotName}"), Args);	
	if (!FPackageName::IsValidLongPackageName(ShotAssetPath))
	{
		UE_LOG(LogTemp, Error, TEXT("Package name is not valid: %s"), *ShotAssetPath);
		return nullptr;
	}
	
	UPackage* ShotAsset = CreatePackage(*ShotAssetPath);
	if (!ShotAsset)
	{
		UE_LOG(LogTemp, Error, TEXT("Failed to create package: %s"), *ShotAssetPath);
		return nullptr;
	}
	
	ShotAsset->FullyLoad();
	
	const EObjectFlags Flags = RF_Public | RF_Standalone | RF_Transactional;
	UTheatreShots* NewShot = NewObject<UTheatreShots>(
		ShotAsset,
		UTheatreShots::StaticClass(),
		*(SeqName+"_"+ShotName.ToString()),
		Flags
	);
	
	if (!NewShot)
	{
		UE_LOG(LogTemp, Error, TEXT("Failed to create Shot: %s"), *ShotAssetPath);
		return nullptr;
	}
	NewShot->ShotDuration = ShotDuration;
	NewShot->ShotName = ShotName;
	
	// Find the first camera in the prim list not named cam_<SeqName>
	// and mark that as the Active Camera
	const FString StagePath = CurrentUsdStage->RootLayer.FilePath;
	TArray<FString> AllPrims = UTheatreStatics::ListPrimsOnStage(StagePath);
	const FString CamPrefix = TEXT("/world/") + SeqName + TEXT("/cameras/");
	const FString ScnCamPath = GetSceneCameraPrimPath(SeqName);
	for (FString Prim : AllPrims)
	{
		if (Prim.StartsWith(CamPrefix) && !Prim.EndsWith(ScnCamPath))
		{
			NewShot->ActiveCamera = Prim;
			break;
		}
	}

	// OnShotLoad → LoadOrCreateShotLayer will switch CurrentUsdStage to the new shot's
	// root layer so it can create the shot's USD file structure. If we're currently in
	// scene mode (no shot loaded), that would evict the scene stage. Save the scene root
	// path now and restore it after OnShotLoad completes.
	const FString SceneRootLayerPath = (CurrentShot == nullptr && CurrentUsdStage)
		? CurrentUsdStage->RootLayer.FilePath : FString();

	// NewShot->OnShotLoad();

	// Restore the scene stage if we were in scene mode before shot creation.
	/*if (!SceneRootLayerPath.IsEmpty() && CurrentUsdStage)
	{
		CurrentUsdStage->SetRootLayer(SceneRootLayerPath);
		CurrentUsdStage->SetStageState(EUsdStageState::OpenedAndLoaded);
	}*/
	
	ShotAsset->MarkPackageDirty();
	FAssetRegistryModule::AssetCreated(NewShot);	
	FString PackageFilePath = FPackageName::LongPackageNameToFilename(ShotAssetPath, FPackageName::GetAssetPackageExtension());
	
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(PackageFilePath), true);
	
	// Save the package
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = Flags;
	SaveArgs.Error = GError;
	SaveArgs.SaveFlags = SAVE_None;
	
	const bool bSaved = UPackage::SavePackage(
		ShotAsset,
		NewShot,
		*PackageFilePath,
		SaveArgs
	);
	
	if (!bSaved)
	{
		UE_LOG(LogTemp, Error, TEXT("Failed to save package: %s"), *PackageFilePath);
	}
	
	CurrentScene->Modify();
	CurrentScene->AddShot(NewShot);
	
	// Extend timeline + scene EndFrame to cover the new shot.
	// Recompute from ShotDuration directly to avoid state StartFrame values
	FFrameNumber NewTotal = 0;
	for (UTheatreShots* Shot : CurrentScene->GetShots())
	{
		NewTotal.Value += FMath::CeilToInt(Shot->ShotDuration * TargetFrameRate);
	}
	EndFrame = NewTotal;
	CurrentScene->SetEndFrame(NewTotal);
	SaveScene();

	// Keep the scene clips file in sync whenever a new shot is added.
	const FString SceneRootPath = CurrentUsdStage->RootLayer.FilePath;
	const float NewShotFrames = (float)FMath::CeilToInt(ShotDuration * TargetFrameRate);
	const float MasterStart   = (float)EndFrame.Value - NewShotFrames;
	const float ShotStartFrame = 1001.f;
	const float ShotEndFrame   = ShotStartFrame + NewShotFrames;
	
	UTheatreStatics::AddShotClip(SceneRootPath, ShotName.ToString(), MasterStart, ShotStartFrame, ShotEndFrame, NewShot->ActiveCamera,
		CurrentScene->GetShotNames());

	return NewShot;
}


bool UTheatreTimeline::MoveShot(UTheatreShots* Shot, int32 NewIndex, FText* OutError)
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
		return Fail(NSLOCTEXT("TheatreTimeline", "MoveShotNoScene", "no scene is loaded."));
	}
	if (CurrentShot)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "MoveShotInShot", "shots can only be reordered in the scene view. Leave the shot first."));
	}
	const FString SceneRootPath = CurrentUsdStage ? CurrentUsdStage->RootLayer.FilePath : FString();
	if (SceneRootPath.IsEmpty())
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "MoveShotNoStage", "no USD stage is loaded."));
	}

	const int32 OldIndex = CurrentScene->GetShots().IndexOfByKey(Shot);
	if (OldIndex == NewIndex)
	{
		return true;
	}
	if (!CurrentScene->MoveShot(Shot, NewIndex))
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "MoveShotBadIndex", "that position is outside the sequence."));
	}
	SaveScene();

	FString PythonError;
	if (!UTheatreStatics::RebuildSceneClips(SceneRootPath, CurrentScene->GetShotNames(), false, &PythonError))
	{
		// The playlist was not written, so put the list back to match it.
		CurrentScene->MoveShot(Shot, OldIndex);
		SaveScene();
		return Fail(FText::Format(NSLOCTEXT("TheatreTimeline", "MoveShotRebuildFailed", "the clip playlist could not be rebuilt ({0})."),
			FText::FromString(PythonError)));
	}
	return true;
}

bool UTheatreTimeline::DeleteShot(UTheatreShots* Shot, FText* OutError)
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
		return Fail(NSLOCTEXT("TheatreTimeline", "DeleteShotNoScene", "no scene is loaded."));
	}
	if (CurrentShot)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DeleteShotInShot", "shots can only be deleted in the scene view. Leave the shot first."));
	}
	const FString SceneRootPath = CurrentUsdStage ? CurrentUsdStage->RootLayer.FilePath : FString();
	if (SceneRootPath.IsEmpty())
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DeleteShotNoStage", "no USD stage is loaded."));
	}

	const FString ShotName = Shot->ShotName.ToString();
	const FFrameNumber OldSceneEnd = CurrentScene->GetEndFrame();

	// 1. Out of the sequence. Scene length recomputed the same way CreateShot does.
	const int32 OldIndex = CurrentScene->RemoveShot(Shot);
	if (OldIndex == INDEX_NONE)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DeleteShotNotInScene", "it is not part of this scene."));
	}
	FFrameNumber NewTotal = 0;
	for (UTheatreShots* Remaining : CurrentScene->GetShots())
	{
		NewTotal.Value += FMath::CeilToInt(Remaining->ShotDuration * TargetFrameRate);
	}
	CurrentScene->SetEndFrame(NewTotal);
	SaveScene();

	// 2. The playlist stops pointing at the shot before any of its files go.
	FString PythonError;
	if (!UTheatreStatics::RebuildSceneClips(SceneRootPath, CurrentScene->GetShotNames(), true, &PythonError))
	{
		CurrentScene->InsertShot(Shot, OldIndex);
		CurrentScene->SetEndFrame(OldSceneEnd);
		SaveScene();
		return Fail(FText::Format(NSLOCTEXT("TheatreTimeline", "DeleteShotRebuildFailed", "the clip playlist could not be rebuilt ({0}). The shot was kept."),
			FText::FromString(PythonError)));
	}
	EndFrame = NewTotal;
	if (SelectedShot == Shot)
	{
		SelectedShot = nullptr;
	}
	Shots.Remove(Shot);

	// 3. The shot's folder on disk.
	TArray<FString> LeftOnDisk;
	{
		TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("scene_root_path"), SceneRootPath);
		Kwargs->SetStringField(TEXT("shot_name"), ShotName);

		TSharedPtr<FJsonValue> Result;
		FString FilesError;
		if (!TheatreGenAnim::CallPython(TEXT("delete_shot_files"), Kwargs, Result, FilesError))
		{
			LeftOnDisk.Add(FString::Printf(TEXT("the shot folder (%s)"), *FilesError));
		}
		else
		{
			const TSharedPtr<FJsonObject>* ResultObject = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* LeftBehind = nullptr;
			if (Result.IsValid() && Result->TryGetObject(ResultObject) && (*ResultObject)->TryGetArrayField(TEXT("left_behind"), LeftBehind))
			{
				for (const TSharedPtr<FJsonValue>& Path : *LeftBehind)
				{
					LeftOnDisk.Add(Path->AsString());
				}
			}
		}
	}

	// 4. The Unreal asset. Forced: the shot is already out of the scene, so anything still pointing at it (e.g. the
	// undo history) is stale and gets cleared rather than blocking the delete.
	const FString AssetPath = Shot->GetPathName();
	if (ObjectTools::ForceDeleteObjects({Shot}, /*ShowConfirmation*/ false) == 0)
	{
		LeftOnDisk.Add(AssetPath);
	}

	if (LeftOnDisk.Num() > 0)
	{
		UE_LOG(LogTemp, Error, TEXT("DeleteShot %s: removed from the sequence, but these were not deleted: %s"),
			*ShotName, *FString::Join(LeftOnDisk, TEXT(", ")));
		return Fail(FText::Format(NSLOCTEXT("TheatreTimeline", "DeleteShotLeftovers", "it was removed from the sequence, but some of its files could not be deleted: {0}"),
			FText::FromString(FString::Join(LeftOnDisk, TEXT(", ")))));
	}
	return true;
}

UTheatreShots* UTheatreTimeline::DuplicateShot(UTheatreShots* Shot, FText* OutError)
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
		return Fail(NSLOCTEXT("TheatreTimeline", "DuplicateShotNoScene", "no scene is loaded."));
	}
	if (CurrentShot)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DuplicateShotInShot", "shots can only be duplicated in the scene view. Leave the shot first."));
	}
	FString SceneRootPath = CurrentUsdStage ? CurrentUsdStage->RootLayer.FilePath : FString();
	if (SceneRootPath.IsEmpty())
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DuplicateShotNoStage", "no USD stage is loaded."));
	}
	const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
	if (SeqName.IsEmpty())
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DuplicateShotNoContext", "the project context is not set. Please launch via mvlShell."));
	}
	const int32 SourceIndex = CurrentScene->GetShots().IndexOfByKey(Shot);
	if (SourceIndex == INDEX_NONE)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "DuplicateShotNotInScene", "it is not part of this scene."));
	}

	FPaths::NormalizeFilename(SceneRootPath);
	const FString SeqDir = FPaths::GetPath(SceneRootPath);
	const FString SourceName = Shot->ShotName.ToString();
	auto AssetPathFor = [&SeqName](const FString& Name)
	{
		return FString::Printf(TEXT("/Game/sequences/%s/%s_%s"), *SeqName, *SeqName, *Name);
	};

	// "<name>-<n>", the lowest n not taken by a shot, a shot folder or a shot asset.
	const TArray<FString> TakenNames = CurrentScene->GetShotNames();
	FString NewName;
	for (int32 Suffix = 1; NewName.IsEmpty(); ++Suffix)
	{
		const FString Candidate = FString::Printf(TEXT("%s-%d"), *SourceName, Suffix);
		if (!TakenNames.Contains(Candidate)
			&& !IFileManager::Get().DirectoryExists(*(SeqDir / Candidate))
			&& !FPackageName::DoesPackageExist(AssetPathFor(Candidate))
			&& !FindPackage(nullptr, *AssetPathFor(Candidate)))
		{
			NewName = Candidate;
		}
	}

	auto DeleteCopiedFiles = [&SceneRootPath, &NewName]()
	{
		TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("scene_root_path"), SceneRootPath);
		Kwargs->SetStringField(TEXT("shot_name"), NewName);
		TSharedPtr<FJsonValue> Result;
		FString Error;
		TheatreGenAnim::CallPython(TEXT("delete_shot_files"), Kwargs, Result, Error);
	};

	// 1. Mirror the shot folder on disk.
	{
		TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("scene_root_path"), SceneRootPath);
		Kwargs->SetStringField(TEXT("src_shot"), SourceName);
		Kwargs->SetStringField(TEXT("dst_shot"), NewName);
		TSharedPtr<FJsonValue> Result;
		FString FilesError;
		if (!TheatreGenAnim::CallPython(TEXT("duplicate_shot_files"), Kwargs, Result, FilesError))
		{
			return Fail(FText::Format(NSLOCTEXT("TheatreTimeline", "DuplicateShotFilesFailed", "its files could not be copied ({0})."),
				FText::FromString(FilesError)));
		}
	}

	// 2. The shot asset, with every stored path into the source folder re-pointed at the mirrored file.
	const FString AssetPath = AssetPathFor(NewName);
	UPackage* Package = CreatePackage(*AssetPath);
	if (!Package)
	{
		DeleteCopiedFiles();
		return Fail(NSLOCTEXT("TheatreTimeline", "DuplicateShotNoPackage", "its asset package could not be created."));
	}
	Package->FullyLoad();

	const EObjectFlags Flags = RF_Public | RF_Standalone | RF_Transactional;
	UTheatreShots* NewShot = DuplicateObject<UTheatreShots>(Shot, Package, *(SeqName + TEXT("_") + NewName));
	if (!NewShot)
	{
		DeleteCopiedFiles();
		return Fail(NSLOCTEXT("TheatreTimeline", "DuplicateShotNoAsset", "its asset could not be copied."));
	}
	NewShot->SetFlags(Flags);
	NewShot->ShotName = FName(NewName);

	const FString SourceDir = SeqDir / SourceName;
	const FString NewDir = SeqDir / NewName;
	const FString SourceBase = SeqName + TEXT("_") + SourceName;
	const FString NewBase = SeqName + TEXT("_") + NewName;
	NewShot->RetargetFilePaths([&](const FString& Path) -> FString
	{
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
	});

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
		return Fail(NSLOCTEXT("TheatreTimeline", "DuplicateShotSaveFailed", "its asset could not be saved."));
	}

	// 3. Into the sequence right after the source, then the playlist. Same clip content, so no manifest rebuild.
	const FFrameNumber OldSceneEnd = CurrentScene->GetEndFrame();
	CurrentScene->InsertShot(NewShot, SourceIndex + 1);
	FFrameNumber NewTotal = 0;
	for (UTheatreShots* SceneShot : CurrentScene->GetShots())
	{
		NewTotal.Value += FMath::CeilToInt(SceneShot->ShotDuration * TargetFrameRate);
	}
	CurrentScene->SetEndFrame(NewTotal);
	SaveScene();

	FString PythonError;
	if (!UTheatreStatics::RebuildSceneClips(SceneRootPath, CurrentScene->GetShotNames(), false, &PythonError))
	{
		CurrentScene->RemoveShot(NewShot);
		CurrentScene->SetEndFrame(OldSceneEnd);
		SaveScene();
		ObjectTools::ForceDeleteObjects({NewShot}, /*ShowConfirmation*/ false);
		DeleteCopiedFiles();
		return Fail(FText::Format(NSLOCTEXT("TheatreTimeline", "DuplicateShotRebuildFailed", "the clip playlist could not be rebuilt ({0}). Nothing was kept."),
			FText::FromString(PythonError)));
	}
	EndFrame = NewTotal;
	return NewShot;
}

bool UTheatreTimeline::ResizeShot(UTheatreShots* Shot, int32 NewFrameCount, FText* OutError)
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
		return Fail(NSLOCTEXT("TheatreTimeline", "ResizeShotNoScene", "no scene is loaded."));
	}
	if (CurrentShot)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "ResizeShotInShot", "shots can only be resized in the scene view. Leave the shot first."));
	}
	const FString SceneRootPath = CurrentUsdStage ? CurrentUsdStage->RootLayer.FilePath : FString();
	if (SceneRootPath.IsEmpty())
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "ResizeShotNoStage", "no USD stage is loaded."));
	}
	if (!CurrentScene->GetShots().Contains(Shot))
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "ResizeShotNotInScene", "it is not part of this scene."));
	}
	if (NewFrameCount < 1)
	{
		return Fail(NSLOCTEXT("TheatreTimeline", "ResizeShotTooShort", "a shot needs at least one frame."));
	}

	const int32 OldFrameCount = FMath::CeilToInt(Shot->ShotDuration * TargetFrameRate);
	if (NewFrameCount == OldFrameCount)
	{
		return true;
	}

	// 1. USD: same end formula CreateShot uses (ShotStartFrame + frame count).
	const FString ShotName = Shot->ShotName.ToString();
	const float ShotStart = (float)Shot->ShotStartFrame.Value;
	const TArray<FString> ShotOrder = CurrentScene->GetShotNames();
	FString PythonError;
	if (!UTheatreStatics::UpdateShotClip(SceneRootPath, ShotName, ShotStart, ShotStart + NewFrameCount, Shot->ActiveCamera, ShotOrder, &PythonError))
	{
		// add_shot_clip can stop part way (time codes written, clip or playlist not), so put the old length back.
		FString RestoreError;
		if (!UTheatreStatics::UpdateShotClip(SceneRootPath, ShotName, ShotStart, ShotStart + OldFrameCount, Shot->ActiveCamera, ShotOrder, &RestoreError))
		{
			UE_LOG(LogTemp, Error, TEXT("ResizeShot %s: restoring the old length failed too: %s"), *ShotName, *RestoreError);
		}
		return Fail(FText::Format(NSLOCTEXT("TheatreTimeline", "ResizeShotUsdFailed", "its USD files could not be updated ({0})."),
			FText::FromString(PythonError)));
	}

	// 2. Shot asset.
	Shot->Modify();
	Shot->ShotDuration = NewFrameCount / TargetFrameRate;
	Shot->SetEndFrame();
	Shot->SaveShot();

	// 3. Scene length.
	FFrameNumber NewTotal = 0;
	for (UTheatreShots* SceneShot : CurrentScene->GetShots())
	{
		NewTotal.Value += FMath::CeilToInt(SceneShot->ShotDuration * TargetFrameRate);
	}
	CurrentScene->Modify();
	CurrentScene->SetEndFrame(NewTotal);
	SaveScene();
	EndFrame = NewTotal;
	return true;
}

UTheatreShots* UTheatreTimeline::LoadShot(const FName& ShotName)
{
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

			OnShotLoaded.Broadcast(Shot);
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
		CurrentShot->PopulateInitialPrims(MissingPrims);
		CurrentShot->MarkPackageDirty();
		TArray<UPackage*> PkgsToSave = { CurrentShot->GetPackage() };
		UEditorLoadingAndSavingUtils::SavePackages(PkgsToSave, false);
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
	}

	PrimChangedHandle = StageActor->OnPrimChanged.AddUObject(this, &UTheatreTimeline::OnUsdPrimChanged);
	ObservedStageActor = StageActor;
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
		// Shot-scoped runtime (GenAnim notice subscription, take projection) goes with the shot - previously
		// never called, so an exited shot kept refreshing from USD notices in scene view / set design.
		UnloadedShot->OnShotUnload();
		OnShotUnloaded.Broadcast(UnloadedShot);
	}
	return true;
}

bool UTheatreTimeline::CanLeaveCurrentShot(FText* OutReason) const
{
	if (!CurrentShot)
	{
		return true;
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
		Accumulated += FMath::CeilToInt(Shot->ShotDuration * TargetFrameRate);
	}
}

UTheatreShots* UTheatreTimeline::GetShotForMasterFrame(FFrameNumber Frame) const
{
	if (!CurrentScene)
		return nullptr;
	
	for (UTheatreShots* Shot : CurrentScene->GetShots())
	{
		if (!Shot)
			continue;
		
		const FFrameNumber ShotEnd = Shot->StartFrame + FFrameNumber(FMath::CeilToInt(Shot->ShotDuration * TargetFrameRate));
		if (Frame >= Shot->ShotStartFrame && Frame < ShotEnd)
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
	FFrameNumber NewTotal = 0;
	for (UTheatreShots* Shot : CurrentScene->GetShots())
	{
		if (Shot)
			NewTotal.Value += FMath::CeilToInt(Shot->ShotDuration * TargetFrameRate);
	}
	EndFrame = NewTotal;
	SetViewRange(FFrameNumberRange(FFrameNumber(-50), NewTotal+FFrameNumber(50)));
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
