// Fill out your copyright notice in the Description page of Project Settings.


#include "TimelineObjects/TheatreShots.h"

#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "USDStageActor.h"
#include "EngineUtils.h"
#include "Actors/TheatreActor.h"
#include "TimelineObjects/TheatreAnimTake.h"
#include "TimelineObjects/TheatreTakeBase.h"
#include "USDConversionUtils.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/Paths.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "UObject/SavePackage.h"
#include "Editor.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreStageSettings.h"
#include "TheatreStatics.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreRouteTake.h"
#include "USDStageModule.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdAttribute.h"
#include "UsdWrappers/UsdStage.h"
#include "Usd/TheatreSceneFormat.h"
#include "Sync/TheatreSyncAccess.h"
#include "Usd/TheatreSceneDataSave.h"
#include "Usd/TheatreSceneDataLoad.h"
#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreVCamTake.h"
#include "TimelineObjects/TheatreWaypointTake.h"



TArray<TObjectPtr<UTheatreTakeBase>> UTheatreShots::GetTakesForPrim(const FString& Prim) const
{
	const TArray<TObjectPtr<UTheatreTakeBase>>* RetVal = ActorTakesMap.Find(Prim);
	return RetVal ? *RetVal : TArray<TObjectPtr<UTheatreTakeBase>>();
}

TArray<TObjectPtr<UTheatreTakeBase>> UTheatreShots::GetTakesForCamera(const FString& CameraPrim) const
{
	const TArray<TObjectPtr<UTheatreTakeBase>>* RetVal = CameraTakesMap.Find(CameraPrim);
	return RetVal ? *RetVal : TArray<TObjectPtr<UTheatreTakeBase>>();
}

const TArray<TObjectPtr<UTheatreTakeBase>>* UTheatreShots::FindTakesForPrim(const FString& Prim) const
{
	if (!UsdStageActor) return nullptr;
	
	// BUG FIX: Handling CameraTakesMap as well.
	// An invalid prim (empty path, closed stage, prim removed) makes pxr throw from IsA - the take menu crashed on a click
	// that landed while the shot was closing (2026-10-26). No prim = no camera takes.
	const UE::FUsdStage Stage = UsdStageActor->GetUsdStage();
	if (!Stage || Prim.IsEmpty()) return ActorTakesMap.Find(Prim);
	const UE::FUsdPrim UsdPrim = Stage.GetPrimAtPath(UE::FSdfPath(*Prim));
	if (UsdPrim && UsdPrim.IsA(TEXT("Camera")))
	{
		return CameraTakesMap.Find(Prim);
	}
	return ActorTakesMap.Find(Prim);
}

const TArray<TObjectPtr<UTheatreTakeBase>>* UTheatreShots::FindTakesForCamera(const FString& CameraPrim) const
{
	return CameraTakesMap.Find(CameraPrim);
}

TArray<UTheatreRouteTake*> UTheatreShots::GetRouteTakesForPrim(const FString& Prim) const
{
	TArray<UTheatreRouteTake*> Out;
	for (const TPair<FGuid, TObjectPtr<UTheatreRouteTake>>& Pair : RouteTakes)
	{
		if (Pair.Value && Pair.Value->GetRoutePrimPath() == Prim)
		{
			Out.Add(Pair.Value);
		}
	}
	Out.Sort([](const UTheatreRouteTake& A, const UTheatreRouteTake& B)
	{
		const int32 ByName = A.GetDisplayName().Compare(B.GetDisplayName());
		return ByName != 0 ? ByName < 0 : A.GetTakePath() < B.GetTakePath();
	});
	return Out;
}

void UTheatreShots::PostLoad()
{
	Super::PostLoad();
	GenAnimTakes.Reset();
	RouteTakes.Reset();
}

void UTheatreShots::PostDuplicate(bool bDuplicateForPIE)
{
	Super::PostDuplicate(bDuplicateForPIE);
	GenAnimTakes.Reset();
	RouteTakes.Reset();
	// Runtime links to the source shot's loaded stage; the copy gets its own when it is loaded.
	UsdStageActor = nullptr;
	ShotActors.Reset();
}

void UTheatreShots::RetargetFilePaths(TFunctionRef<FString(const FString&)> Remap)
{
	for (UTheatreTakeBase* Take : ActorTakes)
	{
		if (Take)
		{
			Take->RetargetFilePaths(Remap);
		}
	}
	for (UTheatreTakeBase* Take : CameraTakes)
	{
		if (Take)
		{
			Take->RetargetFilePaths(Remap);
		}
	}
}

TArray<FString> UTheatreShots::GetAnimationTakeFiles() const
{
	TArray<FString> Files;
	for (const TArray<TObjectPtr<UTheatreTakeBase>>* Takes : {&ActorTakes, &CameraTakes})
	{
		for (const UTheatreTakeBase* Take : *Takes)
		{
			if (Take && Take->IsA<UTheatreAnimTake>() && !Take->GetTakeUsdPath().IsEmpty())
			{
				Files.AddUnique(FPaths::ConvertRelativePathToFull(Take->GetTakeUsdPath()));
			}
		}
	}
	return Files;
}

void UTheatreShots::ApplySplitToTakes(int32 CutOffset, bool bSecondPart, const FString& ShotFolder)
{
	for (UTheatreTakeBase* Take : ActorTakes)
	{
		if (Take)
		{
			Take->OnShotSplit(CutOffset, bSecondPart, ShotFolder);
		}
	}
	for (UTheatreTakeBase* Take : CameraTakes)
	{
		if (Take)
		{
			Take->OnShotSplit(CutOffset, bSecondPart, ShotFolder);
		}
	}
}

void UTheatreShots::OnShotLoad()
{
	SetUsdStageActor();
	SetEndFrame();
	BuildTakesMap();
	// LoadOrCreateShotLayer + SetAsEditLayer are intentionally NOT called here.
	// Shot-mode composition (sublayer the shot's lay layer above master, set
	// the shot's edits layer as edit target) is handled by
	// UTheatreStatics::EnterShot, dispatched from UTheatreTimeline::LoadShot.
	// Calling either of the legacy helpers here would re-run the SetRootLayer
	// reload dance and undo EnterShot's surgical sublayer mutation.
	/*UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	TSS->OnTheatreTimeChanged.AddSP(this, &UTheatreShots::OnTimeChanged);*/

	// doc 53 Phase C (P4.C): projects every GenAnimTake from USD, subscribes to the stage actor's
	// prim-changed notice for a coalesced reconcile, and drops any legacy ActorTakes/CameraTakes
	// GenAnimTake entries (D16(14): USD wins). Must run AFTER SetUsdStageActor above -- it needs the
	// stage actor to bind the notice.
	TheatreGenAnim::OnShotLoaded(this);

	// doc 75 C1: the Route take projection (querylib.get_shot_direction), same lifecycle as GenAnim's above.
	TheatreRoute::OnShotLoaded(this);
}

void UTheatreShots::OnShotUnload()
{
	TheatreGenAnim::OnShotUnloaded(this);
	TheatreRoute::OnShotUnloaded(this);
}

void UTheatreShots::FillMissingAnimTakeLengths()
{
	int32 Filled = 0;
	for (const TArray<TObjectPtr<UTheatreTakeBase>>* List : {&ActorTakes, &CameraTakes})
	{
		for (UTheatreTakeBase* Take : *List)
		{
			if (UTheatreAnimTake* Anim = Cast<UTheatreAnimTake>(Take))
			{
				Filled += Anim->FillMissingLengthFromFile() ? 1 : 0;
			}
		}
	}
	if (Filled > 0)
	{
		UE_LOG(LogTemp, Log, TEXT("UTheatreShots::FillMissingAnimTakeLengths: %s: %d anim take length(s) read from their files (in memory; the shot is not marked dirty)."),
			*ShotName.ToString(), Filled);
	}
}

void UTheatreShots::FixUpDegenerateCameraFocusDistances()
{
	// See this method's declaration comment (TheatreShots.h) for the full reasoning and for why this
	// is called from UTheatreTimeline::LoadShot rather than from OnShotLoad -- calling it from inside
	// OnShotLoad (an earlier version of this fix did) ran too early, before this shot's camera actors
	// were guaranteed to exist post-resync, and caused instability.
	//
	// Per explicit user request, the gate is "does this camera have NO RECORDED TAKE" (Theatre's own
	// CameraTakesMap bookkeeping via FindTakesForCamera, checking each take's own TakeFilePath), not
	// "is USD's focusDistance attribute unauthored" (an earlier version checked HasAuthoredValue()
	// instead). The two are NOT equivalent, and the USD check was unreliable: deleting a Controller/
	// VCam take only DEACTIVATES its USD sublayer (RemoveTake -> RemoveAnimationPayload ->
	// UTheatreStatics::DeactivateTake) -- it does not evict it (see RemoveTake's own investigation
	// notes) -- so a deleted take's baked focusDistance data (every frame recorded as 0, per the
	// CurrentFocusDistance capture bug fixed separately) can remain composed/authored even after the
	// take is gone from Theatre's own take list. Checking the take list directly sidesteps that USD
	// composition uncertainty entirely.
	//
	// "Has a take" alone is NOT enough, though: AddTakeForPrim creates the take object immediately,
	// with an empty TakeFilePath, well before any actual recording happens -- per explicit user
	// report, opening the Camera Console right after adding a fresh take still showed 0, because
	// merely having a take OBJECT (Takes->Num() > 0) was enough to skip this default even though it
	// had no real USD data yet. Only a take with a non-empty TakeFilePath (i.e. it has actually been
	// recorded at least once) should block the default.
	if (!UsdStageActor)
	{
		return;
	}

	for (const FString& PrimPath : ShotPrims)
	{
		if (!UTheatreStatics::IsCameraPrim(PrimPath, UsdStageActor))
		{
			continue;
		}

		const TArray<TObjectPtr<UTheatreTakeBase>>* Takes = FindTakesForCamera(PrimPath);
		bool bHasRecordedTake = false;
		if (Takes)
		{
			for (const TObjectPtr<UTheatreTakeBase>& Take : *Takes)
			{
				if (Take && !Take->GetTakeFilePath().IsEmpty())
				{
					bHasRecordedTake = true;
					break;
				}
			}
		}
		if (bHasRecordedTake)
		{
			continue;
		}

		// The Camera Console now saves focus to USD (CameraConsolePersistence.h): a composed focus above 0 is a real,
		// saved value, not the 0 this sweep exists to repair. Leave it - flattening it to 250 m here would also be
		// saved back over it by the console. (A deleted take's baked 0s still compose as 0 and are still repaired.)
		if (const UE::FUsdStage& UsdStage = UsdStageActor->GetUsdStage())
		{
			const UE::FUsdPrim CameraPrim = UsdStage.GetPrimAtPath(UE::FSdfPath(*PrimPath));
			if (CameraPrim && UsdUtils::GetAttributeValue<float>(CameraPrim, TEXT("focusDistance"), UsdStageActor->GetTime()) > 0.f)
			{
				continue;
			}
		}

		USceneComponent* GenComp = UsdStageActor->GetGeneratedComponent(PrimPath);
		ACineCameraActor* CineActor = GenComp ? Cast<ACineCameraActor>(GenComp->GetOwner()) : nullptr;
		UCineCameraComponent* CineComp = CineActor ? CineActor->GetCineCameraComponent() : nullptr;
		if (CineComp)
		{
			// Per explicit user request: a manually-dialed Focus Distance is remembered for the
			// current session (UTheatreTimeline::ManualFocusDistanceOverridesCm), no USD save
			// required -- if the operator has already touched this camera this session, restore
			// THAT value instead of flattening it back to the 250m default every time this sweep
			// re-runs (shot load, camera switch).
			float ManualFocusDistanceCm = 250.f * 100.f; // 250m, in cm -- fallback if never touched
			if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
			{
				if (const TOptional<float> Remembered = Timeline->GetRememberedManualFocusDistance(PrimPath); Remembered.IsSet())
				{
					ManualFocusDistanceCm = Remembered.GetValue();
				}
			}

			CineComp->FocusSettings.FocusMethod = ECameraFocusMethod::Manual;
			CineComp->FocusSettings.ManualFocusDistance = ManualFocusDistanceCm;
		}
	}
}

void UTheatreShots::AddPrimToShot(const FString& PrimPath)
{
	if (ShotPrims.Contains(PrimPath))
		return;

	ShotPrims.Add(PrimPath);
	OnPrimAdded.Broadcast(FName(PrimPath));

	BuildTakesMap();
}

void UTheatreShots::PopulateInitialPrims(const TArray<FString>& PrimPaths)
{
	for (const FString& PrimPath : PrimPaths)
	{
		if (!ShotPrims.Contains(PrimPath))
		{
			ShotPrims.Add(PrimPath);
			OnPrimAdded.Broadcast(FName(PrimPath));
		}
	}
	BuildTakesMap();
}

void UTheatreShots::GetPrimTransforms(const FString& PrimPath, FVector& OutLocation, FRotator& OutRotation)
{
	if (UsdStageActor)
	{
		// If we have a valid USD stage, get the generated component which was
		// generated by the USD plugin
		if (USceneComponent* GenComp = UsdStageActor->GetGeneratedComponent(PrimPath))
		{
			// If we get the component, fetch it's owner and set the OutLocation
			// and OutRotation to the actor's location and rotation
			if (AActor* Owner = GenComp->GetOwner())
			{
				OutLocation = Owner->GetActorLocation();
				OutRotation = Owner->GetActorRotation();
			}
		}
	}
}

UTheatreTakeBase* UTheatreShots::AddTakeForPrim(const FString& PrimPath, TSubclassOf<UTheatreTakeBase> TakeType, bool bIsCamera)
{
	Modify();
	
	UTheatreTakeBase* NewTake = NewObject<UTheatreTakeBase>(this, TakeType);
	NewTake->Modify();
	NewTake->SetParentPrimPath(PrimPath);
	NewTake->SetParentShot(this);
	NewTake->SetIsCamera(bIsCamera);
	if (bIsCamera)
	{
		// Kicks in *ONLY* for VCam
		CameraTakes.Add(NewTake);
	}
	else
	{
		ActorTakes.Add(NewTake);
	}
	
	BuildTakesMap();

	ActivateTakeForPrim(NewTake, PrimPath);
	NewTake->OnAddedToShot();

	// UsdStageActor is only set by OnShotLoad; a shot that was never loaded has none.
	if (ActiveCamera.IsEmpty() && UsdStageActor)
	{
		const UE::FUsdPrim UsdPrim = UsdStageActor->GetUsdStage().GetPrimAtPath(UE::FSdfPath(*PrimPath));
		if (UsdPrim.IsA(TEXT("Camera")))
		{
			ActiveCamera = PrimPath;
		}
	}

	SaveShot();
	return NewTake;
}

void UTheatreShots::RemoveTake(UTheatreTakeBase* Take)
{
	if (Take && Take->IsReadOnlyTake())
	{
		// Doc 115 section 15.4: shown from files Theatre only reads; removing it would hand activation to a sibling.
		UE_LOG(LogTemp, Warning, TEXT("UTheatreShots::RemoveTake: '%s' on %s is read-only (shown from disk); not removed."),
			*Take->GetTakeName().ToString(), *Take->GetParentPrimPath());
		return;
	}
	Modify();	
	Take->RemoveAnimationPayload();
	if (ActorTakes.Contains(Take))
	{
		ActorTakes.Remove(Take);	
		BuildTakesMap();
	} // BUG FIX: Handle Camera Takes
	else if (CameraTakes.Contains(Take))
	{
		CameraTakes.Remove(Take);
		BuildTakesMap();
	}
	SaveShot();
	
	if (Take->IsTakeActive())
	{
		//Set the first active take for this prim as active
		TArray<TObjectPtr<UTheatreTakeBase>> Takes =  Take->GetIsCamera() ? GetTakesForCamera(Take->GetParentPrimPath()) : GetTakesForPrim(Take->GetParentPrimPath());
		if (Takes.IsValidIndex(0))
		{
			ActivateTakeForPrim(Takes[0], Take->GetParentPrimPath());
		}
	}

	// After the hand-off above, so a sibling still inherits activation from the take being removed.
	Take->OnRemovedFromShot();
}

void UTheatreShots::SaveShot()
{
	// Slice C2 save half: a shot built from the scene-data sidecar saves to USD first, then refreshes its uasset.
	if (TheatreSceneData::IsSceneDataShot(this))
	{
		TheatreSceneData::SaveShot(*this);
		return;
	}
	// A uasset save outside the scene-data path is not a refresh from USD: drop the stamp (doc 112 3.4), as an older build
	// re-saving the package would. Empty for every format-2 shot, so nothing changes there.
	SourceSceneDataRevision.Reset();
	MarkPackageDirty();
	TArray<UPackage*> PaksToSave;
	PaksToSave.Add(GetPackage());
	if (TheatreSceneFormat::RefuseSaveIfReadOnly(TEXT("UTheatreShots::SaveShot (shot asset)"))
		|| TheatreSceneData::RefuseStaleUassetSave(TEXT("UTheatreShots::SaveShot (shot asset)")))
	{
		return;
	}
	UEditorLoadingAndSavingUtils::SavePackages(PaksToSave, false);
}

UTheatreTakeBase* UTheatreShots::AddFoundOnDiskTake(int32 Index)
{
	if (!FoundOnDiskTakes.IsValidIndex(Index) || !TheatreSceneData::IsSceneDataShot(this))
	{
		UE_LOG(LogTemp, Warning, TEXT("UTheatreShots::AddFoundOnDiskTake: shot %s has no found-on-disk take %d (or is not built from scene data)."),
			*ShotName.ToString(), Index);
		return nullptr;
	}
	const TheatreSceneData::FSceneDataSession* Session = TheatreSceneData::FindSceneDataSessionForShot(this);
	if (!Session || !Session->bSaveAllowed || TheatreSceneFormat::IsStageReadOnly(UsdStageActor.Get()))
	{
		UE_LOG(LogTemp, Warning, TEXT("UTheatreShots::AddFoundOnDiskTake: shot %s cannot be saved now (%s); nothing added."),
			*ShotName.ToString(), Session ? *Session->SaveRefusedWhy.ToString() : TEXT("read-only"));
		return nullptr;
	}
	const FTheatreFoundTakeFile Found = FoundOnDiskTakes[Index];
	UClass* TakeClass = nullptr;
	switch (Found.Type)
	{
	case ETheatreSceneDataTakeType::Camera:   TakeClass = UTheatreCameraTake::StaticClass(); break;
	case ETheatreSceneDataTakeType::VCam:     TakeClass = UTheatreVCamTake::StaticClass(); break;
	case ETheatreSceneDataTakeType::Waypoint: TakeClass = UTheatreWaypointTake::StaticClass(); break;
	case ETheatreSceneDataTakeType::Anim:     break;	 // never registered (doc 115 section 12); never listed either
	}
	if (!TakeClass || Found.Prim.IsEmpty())
	{
		UE_LOG(LogTemp, Warning, TEXT("UTheatreShots::AddFoundOnDiskTake: %s cannot be added (type or prim unknown)."), *Found.RelativeFile);
		return nullptr;
	}

	// The record the read path builds for an unregistered sublayered file (doc 115 section 14 item 9): named after its
	// version folder, one section spanning the shot. theatre_py assigns the id at the save below.
	FTheatreSceneDataTake Record;
	Record.Type = Found.Type;
	Record.Name = Found.Version.IsEmpty() ? FPaths::GetBaseFilename(Found.File) : Found.Version;
	Record.Prim = Found.Prim;
	Record.File = Found.File;
	Record.bFileExists = true;
	Record.bActive = false;
	Record.bRegistered = false;
	FTheatreSceneDataSection& Section = Record.Sections.AddDefaulted_GetRef();
	Section.Id = FGuid::NewGuid();
	Section.Name = Record.Name;
	Section.StartFrame = ShotStartFrame.Value;
	Section.EndFrame = ShotStartFrame.Value + FMath::Max(GetFrameCount(), 1) - 1;

	const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	const float FrameRate = Timeline && Timeline->GetTargetFrameRate() > 0.f ? Timeline->GetTargetFrameRate() : 24.f;
	const bool bCameraList = Found.Type == ETheatreSceneDataTakeType::Camera || Found.Type == ETheatreSceneDataTakeType::VCam
		|| UTheatreStatics::IsCameraPrim(Found.Prim, UsdStageActor.Get());

	Modify();
	UTheatreTakeBase* Take = NewObject<UTheatreTakeBase>(this, TakeClass, MakeUniqueObjectName(this, TakeClass), RF_Transactional);
	Take->ApplySceneDataRecord(Record, this, bCameraList, FrameRate);
	(bCameraList ? CameraTakes : ActorTakes).Add(Take);
	ShotPrims.AddUnique(Found.Prim);
	FoundOnDiskTakes.RemoveAt(Index);
	BuildTakesMap();
	// Activating sublayers the file in lay and saves (ActivateTakeForPrim -> SaveShot); the save registers the take.
	ActivateTakeForPrim(Take, Found.Prim);
	if (!Take->IsTakeActive())
	{
		SaveShot();
	}
	OnTakesMapUpdated.Broadcast();
	UE_LOG(LogTemp, Log, TEXT("UTheatreShots::AddFoundOnDiskTake: %s added to shot %s as '%s'."), *Found.RelativeFile, *ShotName.ToString(), *Record.Name);
	return Take;
}

void UTheatreShots::ActivateTakeForPrim(UTheatreTakeBase* Take, const FString& PrimPath)
{
	if (!PrimPath.IsEmpty() && !Take->IsTakeActive())
	{
		// A READ-ONLY SCENE (newer format, or show sync not checked out): refuse here, before anything changes. Switching
		// rewrites lay's sublayers (theatre_py activate_take / deactivate_take) and saves the shot; theatre_py's write
		// guard refused both with a SequenceReadOnlyError, logged as two LogPython tracebacks, AFTER the C++ take state had
		// already flipped (so the row showed a take USD never switched to), then SaveShot refused (lead 2026-11-24).
		const FString Refused = TheatreSync::RefuseTakeSwitchIfReadOnly(UsdStageActor.Get(), GetShotLayoutLayerPath(),
			FString::Printf(TEXT("switching %s to take '%s' in shot %s"), *PrimPath, *Take->GetTakeName().ToString(), *ShotName.ToString()));
		if (!Refused.IsEmpty())
		{
			UE_LOG(LogTemp, Warning, TEXT("%s"), *Refused);
			return;
		}

		// A read-only take (shown from disk, doc 115 section 15.4) is activated and switched away from like any other
		// (fix 2026-11-13, lead): that only swaps lay's payload, never the take file. Was refused both ways, so a prim
		// whose active take was a read-only DCC take could not be switched at all. Removing one is still refused
		// (RemoveTake), as is every edit of its file or sections (UTheatreAnimTake::RefuseIfDiskReadOnly).
		if (UTheatreTakeBase* CurrentActiveTake = GetActiveTakeForPrim(PrimPath))
		{
			CurrentActiveTake->SetTakeActiveState(false);
		}
		Take->SetTakeActiveState(true);
		SaveShot();
	}
}

void UTheatreShots::SetActiveCameraActor(const FString& CameraPrim)
{
	//If already the active camera, do nothing
	if (ActiveCamera == CameraPrim) return;

	// BUG FIX: this used to require CameraPrim to already have a recorded Take (a loop over
	// ActorTakes/CameraTakes), so a camera with no take yet could never become active no matter
	// how many times it was clicked/selected. ShotPrims is the shot's actual prim membership list
	// (populated independently of whether any Take object exists for a prim -- see BuildTakesMap,
	// which seeds ActorTakesMap/CameraTakesMap with an empty array per ShotPrims entry before any
	// Take is ever added) and is what EnforceActiveCameraVisibility/CreatePrimRowWidget already
	// treat as the authoritative "is this camera part of this shot" check.
	if (!ShotPrims.Contains(CameraPrim))
	{
		return;
	}

	// ShotPrims can outlive the camera itself: a deleted camera leaves a bare `over` in the shot's edits, and the
	// shot's exit would then have no camera to bake. Only a real Camera prim can become the active one.
	if (UsdStageActor)
	{
		const UE::FUsdPrim UsdPrim = UsdStageActor->GetUsdStage().GetPrimAtPath(UE::FSdfPath(*CameraPrim));
		if (!UsdPrim || !UsdPrim.IsA(TEXT("Camera")))
		{
			UE_LOG(LogTemp, Warning, TEXT("SetActiveCameraActor: %s is not a camera on the stage; active camera unchanged."), *CameraPrim);
			return;
		}
	}

	ActiveCamera = CameraPrim;
}

bool UTheatreShots::RepairCameras(const FString& CamerasScope, const TArray<FString>& RealCameras, const FString& PreferredCamera)
{
	auto IsMissingCamera = [&](const FString& Prim) { return Prim.StartsWith(CamerasScope) && !RealCameras.Contains(Prim); };

	TArray<FString> NewPrims = ShotPrims;
	const int32 DroppedPrims = NewPrims.RemoveAll(IsMissingCamera);
	int32 AddedPrims = 0;
	for (const FString& Camera : RealCameras)
	{
		if (!NewPrims.Contains(Camera))
		{
			NewPrims.Add(Camera);
			++AddedPrims;
		}
	}

	// Removed from the shot only: their take files stay on disk, and the shot's USD no longer layers them in.
	TArray<TObjectPtr<UTheatreTakeBase>> NewCameraTakes = CameraTakes;
	const int32 DroppedTakes = NewCameraTakes.RemoveAll([&](const TObjectPtr<UTheatreTakeBase>& Take)
	{
		return !Take || IsMissingCamera(Take->GetParentPrimPath());
	});

	FString NewActiveCamera = ActiveCamera;
	if (!RealCameras.Contains(NewActiveCamera))
	{
		NewActiveCamera = RealCameras.Contains(PreferredCamera) ? PreferredCamera : (RealCameras.Num() > 0 ? RealCameras[0] : FString());
	}

	if (DroppedPrims == 0 && AddedPrims == 0 && DroppedTakes == 0 && NewActiveCamera == ActiveCamera)
	{
		return false;
	}

	Modify();
	ShotPrims = MoveTemp(NewPrims);
	CameraTakes = MoveTemp(NewCameraTakes);
	UE_LOG(LogTemp, Display, TEXT("RepairCameras %s: dropped %d missing camera(s) and %d camera take(s), added %d camera(s), active camera %s -> %s"),
		*ShotName.ToString(), DroppedPrims, DroppedTakes, AddedPrims, *ActiveCamera, *NewActiveCamera);
	ActiveCamera = NewActiveCamera;
	BuildTakesMap();
	SaveShot();
	return true;
}

const FString& UTheatreShots::GetActiveCamera() const
{
	return ActiveCamera;
}

ACameraActor* UTheatreShots::GetActiveCameraActor() const
{
	if (USceneComponent* Comp = UsdStageActor ? UsdStageActor->GetGeneratedComponent(ActiveCamera) : nullptr)
	{
		return Cast<ACameraActor>(Comp->GetOwner());
	}
	return nullptr;
}

/*void UTheatreShots::OnTimeChanged(FFrameNumber PrevFrame, FFrameNumber NewFrame)
{
	UsdStageActor->SetTime(NewFrame.Value);
}*/

void UTheatreShots::BuildTakesMap()
{
	ActorTakesMap.Reset();
	CameraTakesMap.Reset();
	
	for (const FString& PrimPath : ShotPrims)
	{
		// BUG FIX: All prims were getting added to the ActorTakesMap, even if they were Camera Prims
		if (UTheatreStatics::IsCameraPrim(PrimPath, UsdStageActor))
		{
			CameraTakesMap.Add(PrimPath);
		}
		else
		{
			ActorTakesMap.Add(PrimPath);
		}
	}
	
	//TODO:: Add camera takes
	
	for (UTheatreTakeBase* Take : ActorTakes)
	{
		if (!Take) continue;
		if (Take->GetParentPrimPath() == "" || Take->GetParentPrimPath().IsEmpty()) continue;
		
		ActorTakesMap.FindOrAdd(Take->GetParentPrimPath()).Add(Take);
	}
	
	for (UTheatreTakeBase* Take : CameraTakes)
	{
		if (!Take) continue;
		if (Take->GetParentPrimPath() == "" || Take->GetParentPrimPath().IsEmpty()) continue;
		
		CameraTakesMap.FindOrAdd(Take->GetParentPrimPath()).Add(Take);
	}
	
	OnTakesMapUpdated.Broadcast();
}

void UTheatreShots::LoadOrCreateShotLayer()
{
	if (!UsdStageActor)
		return;

	// Get the project root from the Theatre Settings 
	const UTheatreStageSettings* StageSettings = GetDefault<UTheatreStageSettings>();
	const FString ProjRoot = StageSettings->RootPath.Path;
	
	// All layer creation/configuration is handled in Python (create_shot.py).
	// Pass shot name and frame range; Python builds the layer stack on disk and
	// returns the shot root .usda path which we hand to SetRootLayer.
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(ProjRoot));
	Args.Add(FPythonArg::From(ShotName.ToString()));
	Args.Add(FPythonArg::From(ShotStartFrame.Value));
	Args.Add(FPythonArg::From(EndFrame.Value));

	FString ShotLayerPath = UTheatreStatics::TheatreExecutePythonCmd(
		TEXT("create_shot"), Args, TMap<FString, FPythonArg>());

	// EvaluateStatement wraps string results in single quotes — strip them.
	// Also accept double-quote wrapping in case the dispatcher format changes.
	if ((ShotLayerPath.StartsWith(TEXT("'")) && ShotLayerPath.EndsWith(TEXT("'"))) ||
		(ShotLayerPath.StartsWith(TEXT("\"")) && ShotLayerPath.EndsWith(TEXT("\""))))
	{
		ShotLayerPath = ShotLayerPath.Mid(1, ShotLayerPath.Len() - 2);
	}

	// Python repr escapes backslashes (C:\foo → C:\\foo). Normalize to forward
	// slashes so SetRootLayer gets a path the OS and USD can actually open.
	FPaths::NormalizeFilename(ShotLayerPath);

	if (ShotLayerPath.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("create_shot returned empty path for shot '%s'"), *ShotName.ToString());
		return;
	}

	UsdStagePath = ShotLayerPath;

	// Save whatever stage is currently open before switching
	UsdStageActor->GetUsdStage().GetRootLayer().Save();

	// Load the newly created shot stage into the actor
	UsdStageActor->SetRootLayer(UsdStagePath);
	UsdStageActor->SetStageState(EUsdStageState::OpenedAndLoaded);
}

void UTheatreShots::SetAsEditLayer()
{
	if (!UsdStageActor)
	{
		UE_LOG(LogTemp, Error, TEXT("USD Stage Actor not found."));
		return;
	}

	UE::FUsdStage Stage = UsdStageActor->GetUsdStage();
	if (!Stage)
	{
		UE_LOG(LogTemp, Error, TEXT("USD Stage not set."));
		return;
	}

	// Scan the live layer stack for the _edits layer and set it as the edit target.
	//
	// IMPORTANT: do NOT convert Stage to pxr::UsdStageRefPtr and call
	// GetLayerStack() on it. That returns a std::vector<pxr::SdfLayerRefPtr>
	// whose buffer is allocated by pxr's allocator. When the temporary vector
	// is destroyed on the UE module side, std::vector::~vector() calls
	// ::operator delete — overridden in UE modules to mimalloc — which crashes
	// trying to free pxr-heap memory (EXCEPTION_ACCESS_VIOLATION in mi_free_generic).
	//
	// Instead, use UE's wrapper: GetLayerStack() returns TArray<UE::FSdfLayer>
	// which is allocated and freed entirely within UE's allocator.
	for (const UE::FSdfLayer& Layer : Stage.GetLayerStack())
	{
		if (Layer.GetIdentifier().EndsWith(TEXT("_edits.usda")))
		{
			Stage.SetEditTarget(Layer);
			return;
		}
	}

	UE_LOG(LogTemp, Warning, TEXT("SetAsEditLayer: no _edits layer found in stage '%s'. Edit target unchanged."), *UsdStagePath);
}

void UTheatreShots::CloseLayer()
{
}

void UTheatreShots::SaveLayer()
{
}

void UTheatreShots::SetUsdStageActor()
{
	AUsdStageActor* UsdStage = nullptr;
	for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
	{
		UsdStage = *It;
		break;
	}

	if (!UsdStage)
	{
		UE_LOG(LogTemp, Error, TEXT("No USD Stage Actor found in scene"));
		return;
	}
	
	if (!UsdStagePath.IsEmpty() && UsdStage->RootLayer.FilePath != UsdStagePath)
	{
		// In case we already are linked to stage, and this doesn't match up with
		// the stage loaded in the scene. Switch out the RootLayer to the UsdStagePath
		UE_LOG(LogTemp, Warning, TEXT("Incorrect USD Stage found in scene. Expected: %s | Got: %s"), *UsdStagePath, *UsdStage->RootLayer.FilePath);
		
		// Save whatever is already loaded in.
		UsdStage->GetUsdStage().GetRootLayer().Save();
		
		// Open the new Stage here.
		UsdStage->SetRootLayer(UsdStagePath);
		UsdStage->SetStageState(EUsdStageState::OpenedAndLoaded);
		UsdStage->GetOrOpenUsdStage();
	}
	
	UsdStageActor = UsdStage;
	// UsdStagePath = UsdStageActor->RootLayer.FilePath;
}

TObjectPtr<UTheatreTakeBase> UTheatreShots::GetActiveTakeForPrim(const FString& PrimPath) const
{
	if (!PrimPath.IsEmpty())
	{
		if (ActorTakesMap.Contains(PrimPath))
		{
			TArray<TObjectPtr<UTheatreTakeBase>> ActTks = ActorTakesMap[PrimPath];
			for (UTheatreTakeBase* Take : ActTks)
			{
				if (Take->IsTakeActive())
				{
					return Take;
				}
			}
		}
		else if (CameraTakesMap.Contains(PrimPath))
		{
			TArray<TObjectPtr<UTheatreTakeBase>> CamTks = CameraTakesMap[PrimPath];
			for (UTheatreTakeBase* Take : CamTks)
			{
				if (Take->IsTakeActive())
				{
					return Take;
				}
			}
		}
	}
	
	return nullptr;
}

bool UTheatreShots::IsTakeActive(const FString& PrimPath, const FName& TakeName) const
{
	TObjectPtr<UTheatreTakeBase> Take = GetActiveTakeForPrim(PrimPath);
	if (Take && Take->GetTakeName() == TakeName)
	{
		return true;
	}
	
	return false;
}

namespace
{
	float GetShotFrameRate()
	{
		const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		return Timeline ? Timeline->GetTargetFrameRate() : 24.f;
	}
}

int32 UTheatreShots::GetFrameCount() const
{
	// ShotDuration is end minus start in seconds; the shot plays both of those frames.
	return FMath::Max(0, FMath::RoundToInt(ShotDuration * GetShotFrameRate())) + 1;
}

void UTheatreShots::SetFrameCount(int32 Count)
{
	ShotDuration = FMath::Max(Count - 1, 0) / GetShotFrameRate();
	SetEndFrame();
}

void UTheatreShots::SetEndFrame()
{
	EndFrame = ShotStartFrame + GetFrameCount() - 1;
}

void UTheatreShots::AddTheatreActor(ATheatreActor* Actor)
{
	// Add the actor in only if it doesn't exist.
	if (ShotActors.Contains(Actor))
		return;
	
	ShotActors.AddUnique(Actor);
}

ACineCameraActor* UTheatreShots::GetActiveCameraActor(const FString& PrimPath)
{
	TArray<FString> CamPrims;
	CameraTakesMap.GetKeys(CamPrims);
	
	if (UsdStageActor)
	{
		TArray<UObject*> SpawnedObjects;
		for (TActorIterator<ACineCameraActor> It(UsdStageActor->GetWorld()); It; ++It)
		{
			ACineCameraActor* CamActor = *It;
			if (!IsValid(CamActor)) continue;
			
			const FString SourcePrim = UsdStageActor->GetSourcePrimPath(CamActor);
			if (SourcePrim == PrimPath)
				return CamActor;
		}
	}
	return nullptr;
}

FString UTheatreShots::GetShotLayoutLayerPath() const
{
	if (!UsdStageActor)
		return TEXT("");

	const UE::FUsdStage Stage = UsdStageActor->GetUsdStage();
	if (!Stage)
		return TEXT("");

	// THIS shot's lay, matched by name - never "the first lay in the stack". A stack can briefly hold another
	// shot's lay (a scene root saved in Shot-mode form, 2026-10-23); taking the first one wrote takes into it.
	// Layout layers are {seq}_{shot}_lay_v###.usda (UTheatreStatics::GetShotLayBaseName, the _edits layer never
	// matches). {seq} is the scene root's directory name (stagelib._shot_root_guard.is_scene_root); when the root
	// is not a scene root (a shot root) fall back to "...<_shot>" so the shot's own lay is still found.
	const FString Shot = ShotName.ToString();
	const FString RootPath = Stage.GetRootLayer().GetRealPath().Replace(TEXT("\\"), TEXT("/"));
	const FString ExactBase = FPaths::GetCleanFilename(FPaths::GetPath(RootPath)) + TEXT("_") + Shot;
	const FString SuffixBase = TEXT("_") + Shot;

	FString SuffixMatch;
	for (const UE::FSdfLayer& Layer : Stage.GetLayerStack(false))
	{
		const FString Base = UTheatreStatics::GetShotLayBaseName(Layer.GetIdentifier());
		if (Base.IsEmpty())
			continue;
		if (Base.Equals(ExactBase, ESearchCase::IgnoreCase))
			return Layer.GetRealPath();
		if (SuffixMatch.IsEmpty() && Base.EndsWith(SuffixBase, ESearchCase::IgnoreCase))
			SuffixMatch = Layer.GetRealPath();
	}

	return SuffixMatch;
}
