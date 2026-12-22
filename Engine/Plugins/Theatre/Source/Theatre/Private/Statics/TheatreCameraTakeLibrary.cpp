// Copyright Mihira Visual Labs

#include "Statics/TheatreCameraTakeLibrary.h"

#include "Editor.h"
#include "HAL/PlatformMisc.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreStatics.h"
#include "TimelineObjects/TheatreAnimTake.h"
#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "TimelineObjects/TheatreVCamTake.h"
#include "TimelineObjects/TheatreWaypointTake.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

namespace TheatreCameraTakeLibrary
{
	UTheatreShots* CurrentShot()
	{
		const UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		return TSS ? TSS->GetCurrentShot() : nullptr;
	}

	FString NormalizedPath(const FString& Path)
	{
		FString Out = FPaths::ConvertRelativePathToFull(Path);
		FPaths::NormalizeFilename(Out);
		return Out;
	}

	/** GetCurrentShotContext's refusal for Shot, or "" when it would succeed. */
	FString ShotContextRefusal(const UTheatreShots* Shot)
	{
		if (!Shot)
		{
			return TEXT("no shot is entered; enter the shot the camera move belongs to first");
		}
		if (Shot->GetShotLayoutLayerPath().IsEmpty())
		{
			return FString::Printf(TEXT("shot '%s' has no layout (lay) layer in its stage's layer stack"),
				*Shot->ShotName.ToString());
		}
		return FString();
	}

	/** /world/<s>/cameras/cam_<s> by shape, or ending in /cam_<MVL_SCOPE>. Either is the scene camera. */
	bool IsSceneCamera(const FString& PrimPath)
	{
		TArray<FString> Parts;
		PrimPath.ParseIntoArray(Parts, TEXT("/"), true);
		if (Parts.Num() == 4 && Parts[0] == TEXT("world") && Parts[2] == TEXT("cameras")
			&& Parts[3] == TEXT("cam_") + Parts[1])
		{
			return true;
		}
		const FString Scope = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
		return !Scope.IsEmpty() && PrimPath.EndsWith(TEXT("/cam_") + Scope);
	}

	/** AdoptCameraTake's body (unchanged), with the section name a parameter. */
	bool Adopt(const FString& ShotName, const FString& PrimPath, const FString& TakeFilePath, int32 StartFrame, int32 EndFrame,
		FName SectionName, FString& OutMessage);
}

bool UTheatreCameraTakeLibrary::GetCurrentShotContext(FString& OutShotName, FString& OutLayoutLayerPath,
	int32& OutStartFrame, int32& OutEndFrame, FString& OutMessage)
{
	UTheatreShots* Shot = TheatreCameraTakeLibrary::CurrentShot();
	OutMessage = TheatreCameraTakeLibrary::ShotContextRefusal(Shot);
	if (!Shot)
	{
		return false;
	}

	OutShotName = Shot->ShotName.ToString();
	OutLayoutLayerPath = Shot->GetShotLayoutLayerPath();
	OutStartFrame = Shot->ShotStartFrame.Value;
	OutEndFrame = Shot->GetEndFrame().Value;
	return OutMessage.IsEmpty();
}

FString UTheatreCameraTakeLibrary::GetCurrentShotContextRefusal()
{
	return TheatreCameraTakeLibrary::ShotContextRefusal(TheatreCameraTakeLibrary::CurrentShot());
}

bool UTheatreCameraTakeLibrary::AdoptCameraTake(const FString& ShotName, const FString& PrimPath,
	const FString& TakeFilePath, int32 StartFrame, int32 EndFrame, FString& OutMessage)
{
	// Doc 93 K5: the body moved verbatim into TheatreCameraTakeLibrary::Adopt so AdoptCameraTakeNamed shares it; this
	// entry keeps the "Niepce" section, so build_camera_move's takes are unchanged.
	return TheatreCameraTakeLibrary::Adopt(ShotName, PrimPath, TakeFilePath, StartFrame, EndFrame, FName(TEXT("Niepce")), OutMessage);
}

FString UTheatreCameraTakeLibrary::AdoptCameraTakeNamed(const FString& ShotName, const FString& PrimPath,
	const FString& TakeFilePath, int32 StartFrame, int32 EndFrame, const FString& SectionName, bool& bOutAdopted)
{
	bOutAdopted = false;
	if (SectionName.TrimStartAndEnd().IsEmpty())
	{
		return TEXT("refused: the section name is empty; nothing changed");
	}
	FString Message;
	if (!TheatreCameraTakeLibrary::Adopt(ShotName, PrimPath, TakeFilePath, StartFrame, EndFrame, FName(*SectionName), Message))
	{
		return FString::Printf(TEXT("refused: %s"), *Message);
	}
	bOutAdopted = true;
	return FString::Printf(TEXT("%s is a '%s' take on %s"), *TakeFilePath, *SectionName, *PrimPath);
}

FString UTheatreCameraTakeLibrary::RemoveCameraTake(const FString& ShotName, const FString& PrimPath, const FString& TakeFilePath,
	bool& bOutRemoved)
{
	bOutRemoved = false;
	UTheatreShots* Shot = TheatreCameraTakeLibrary::CurrentShot();
	if (!Shot || Shot->ShotName.ToString() != ShotName)
	{
		return FString::Printf(TEXT("refused: shot '%s' is not the entered shot (%s); nothing changed"), *ShotName,
			Shot ? *Shot->ShotName.ToString() : TEXT("none"));
	}
	if (TheatreCameraTakeLibrary::IsSceneCamera(PrimPath))
	{
		return FString::Printf(TEXT("refused: %s is the scene camera (cam_<scope>); it never has takes; nothing changed"), *PrimPath);
	}
	if (UTheatreCameraTake::bIsRecording() || UTheatreCameraTake::bIsCountingDown()
		|| UTheatreVCamTake::IsRecording() || UTheatreVCamTake::IsCountingDown())
	{
		return TEXT("refused: a camera take is recording (or counting down); nothing changed");
	}
	const FString TakePath = TheatreCameraTakeLibrary::NormalizedPath(TakeFilePath);
	UTheatreTakeBase* Take = nullptr;
	if (!TakeFilePath.IsEmpty())
	{
		if (const TArray<TObjectPtr<UTheatreTakeBase>>* Existing = Shot->FindTakesForCamera(PrimPath))
		{
			for (const TObjectPtr<UTheatreTakeBase>& Candidate : *Existing)
			{
				if (Candidate && !Candidate->GetTakeFilePath().IsEmpty()
					&& TheatreCameraTakeLibrary::NormalizedPath(Candidate->GetTakeFilePath()).Equals(TakePath, ESearchCase::IgnoreCase))
				{
					Take = Candidate.Get();
					break;
				}
			}
		}
	}
	if (!Take)
	{
		// The exact prefix theatre_py's record_route_kinematic_take treats as "nothing to remove" (not a warning).
		return FString::Printf(TEXT("refused: not registered: %s is not a take on %s in shot '%s'; nothing changed"),
			*TakeFilePath, *PrimPath, *ShotName);
	}
	if (Take->IsBlockingOwned())
	{
		return FString::Printf(TEXT("refused: %s is a Blocking-owned take; nothing changed"), *Take->GetTakeName().ToString());
	}
	const FString Name = Take->GetTakeName().ToString();
	// UTheatreShots::RemoveTake: deactivates the take's sublayer (the file stays on disk), drops the row, saves the shot,
	// and hands activation to a sibling only if the removed take was the active one.
	Shot->RemoveTake(Take);
	Shot->OnTakesMapUpdated.Broadcast();
	bOutRemoved = true;
	return FString::Printf(TEXT("take %s (%s) removed from %s"), *Name, *TakeFilePath, *PrimPath);
}

bool TheatreCameraTakeLibrary::Adopt(const FString& ShotName, const FString& PrimPath, const FString& TakeFilePath,
	int32 StartFrame, int32 EndFrame, FName SectionName, FString& OutMessage)
{
	UTheatreShots* Shot = TheatreCameraTakeLibrary::CurrentShot();
	if (!Shot || Shot->ShotName.ToString() != ShotName)
	{
		OutMessage = FString::Printf(TEXT("shot '%s' is not the entered shot (%s)"), *ShotName,
			Shot ? *Shot->ShotName.ToString() : TEXT("none"));
		return false;
	}

	const FString TakePath = TheatreCameraTakeLibrary::NormalizedPath(TakeFilePath);
	if (TakeFilePath.IsEmpty() || !FPaths::FileExists(TakePath))
	{
		OutMessage = FString::Printf(TEXT("take file '%s' does not exist"), *TakeFilePath);
		return false;
	}

	const int32 ShotStart = Shot->ShotStartFrame.Value;
	const int32 ShotEnd = Shot->GetEndFrame().Value;
	if (StartFrame >= EndFrame || StartFrame < ShotStart || EndFrame > ShotEnd)
	{
		OutMessage = FString::Printf(TEXT("frames %d..%d are not a span inside shot '%s' (%d..%d)"),
			StartFrame, EndFrame, *ShotName, ShotStart, ShotEnd);
		return false;
	}

	const FString Scope = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
	if (!Scope.IsEmpty() && PrimPath.EndsWith(TEXT("/cam_") + Scope))
	{
		OutMessage = FString::Printf(TEXT("%s is the scene camera (cam_<scope>); it never gets a take"), *PrimPath);
		return false;
	}

	// Also the guard against filing the prim under ActorTakesMap: BuildTakesMap uses this same predicate,
	// and a camera take under a prim filed as an actor is invisible to GetActiveTakeForPrim.
	if (!Shot->GetUsdStageActor() || !UTheatreStatics::IsCameraPrim(PrimPath, Shot->GetUsdStageActor()))
	{
		OutMessage = FString::Printf(TEXT("%s is not a camera on shot '%s''s stage"), *PrimPath, *ShotName);
		return false;
	}

	if (const TArray<TObjectPtr<UTheatreTakeBase>>* Existing = Shot->FindTakesForCamera(PrimPath))
	{
		for (const TObjectPtr<UTheatreTakeBase>& Take : *Existing)
		{
			if (Take && !Take->GetTakeFilePath().IsEmpty()
				&& TheatreCameraTakeLibrary::NormalizedPath(Take->GetTakeFilePath()).Equals(TakePath, ESearchCase::IgnoreCase))
			{
				OutMessage = FString::Printf(TEXT("%s is already registered as a take on %s"), *TakeFilePath, *PrimPath);
				return false;
			}
		}
	}

	// A camera the agent just created may not be in ShotPrims yet (OnUsdPrimChanged adds it on the stage
	// actor's resync, which need not have run). Idempotent.
	Shot->AddPrimToShot(PrimPath);

	UTheatreCameraTake* Take = Cast<UTheatreCameraTake>(
		Shot->AddTakeForPrim(PrimPath, UTheatreCameraTake::StaticClass(), true));
	if (!Take || !Take->AdoptSection(SectionName, FFrameNumber(StartFrame), FFrameNumber(EndFrame), TakePath))
	{
		if (Take)
		{
			Shot->RemoveTake(Take); // hands activation back to the previous take, as a delete does
		}
		OutMessage = FString::Printf(TEXT("could not create a camera take on %s"), *PrimPath);
		return false;
	}
	return true;
}

FString UTheatreCameraTakeLibrary::SetCameraTakeActive(const FString& ShotName, const FString& PrimPath,
	const FString& TakeFilePath, bool bActive, bool& bOutApplied)
{
	bOutApplied = false;
	UTheatreShots* Shot = TheatreCameraTakeLibrary::CurrentShot();
	if (!Shot || Shot->ShotName.ToString() != ShotName)
	{
		return FString::Printf(TEXT("refused: shot '%s' is not the entered shot (%s); nothing changed"), *ShotName,
			Shot ? *Shot->ShotName.ToString() : TEXT("none"));
	}
	if (TheatreCameraTakeLibrary::IsSceneCamera(PrimPath))
	{
		return FString::Printf(TEXT("refused: %s is the scene camera (cam_<scope>); it never has takes; nothing changed"),
			*PrimPath);
	}
	if (UTheatreCameraTake::bIsRecording() || UTheatreCameraTake::bIsCountingDown()
		|| UTheatreVCamTake::IsRecording() || UTheatreVCamTake::IsCountingDown())
	{
		return TEXT("refused: a camera take is recording (or counting down); nothing changed");
	}

	// Registered = a UTheatreTakeBase in the camera's take list whose TakeFilePath is this file. Matched by
	// normalized full path, case-insensitive, exactly as AdoptCameraTake's duplicate check.
	const FString TakePath = TheatreCameraTakeLibrary::NormalizedPath(TakeFilePath);
	UTheatreTakeBase* Take = nullptr;
	if (!TakeFilePath.IsEmpty())
	{
		if (const TArray<TObjectPtr<UTheatreTakeBase>>* Existing = Shot->FindTakesForCamera(PrimPath))
		{
			for (const TObjectPtr<UTheatreTakeBase>& Candidate : *Existing)
			{
				if (Candidate && !Candidate->GetTakeFilePath().IsEmpty()
					&& TheatreCameraTakeLibrary::NormalizedPath(Candidate->GetTakeFilePath()).Equals(TakePath, ESearchCase::IgnoreCase))
				{
					Take = Candidate.Get();
					break;
				}
			}
		}
	}
	if (!Take)
	{
		// Open lead decision (M5): refuse vs register-first. Refusing until ruled.
		return FString::Printf(TEXT("refused: %s is not a take registered on %s in shot '%s' (sublayered by Python but "
			"never registered on the timeline?); nothing changed. Fallback: animlib.remove_camera_take_sublayer"),
			*TakeFilePath, *PrimPath, *ShotName);
	}
	if (Take->IsBlockingOwned())
	{
		return FString::Printf(TEXT("refused: %s is a Blocking-owned take; it is switched in Blocking only; nothing changed"),
			*Take->GetTakeName().ToString());
	}

	FString Handover;
	if (bActive && !Take->IsTakeActive())
	{
		// The timeline's own path (a take-row click): deactivates the camera's current active take first,
		// keeping one active registered take per camera, then SetTakeActiveState(true) + SaveShot.
		if (UTheatreTakeBase* Previous = Shot->GetActiveTakeForPrim(PrimPath))
		{
			Handover = FString::Printf(TEXT("; take %s was deactivated"), *Previous->GetTakeName().ToString());
		}
		Shot->ActivateTakeForPrim(Take, PrimPath);
	}
	else
	{
		// Turning off, or re-applying the current state. SetTakeActiveState flips bIsTakeActive FIRST (so the
		// row reads the new state) and then (de)activates the USD sublayer; both USD calls are idempotent.
		Take->SetTakeActiveState(bActive);
	}
	Shot->SaveShot();
	Shot->OnTakesMapUpdated.Broadcast();

	if (Take->IsTakeActive() != bActive)
	{
		return FString::Printf(TEXT("error: take %s on %s did not end up %s (timeline row reads %s); the USD side may have changed; see the Theatre log"),
			*Take->GetTakeName().ToString(), *PrimPath, bActive ? TEXT("active") : TEXT("inactive"),
			Take->IsTakeActive() ? TEXT("active") : TEXT("inactive"));
	}
	bOutApplied = true;
	return FString::Printf(TEXT("take %s on %s is %s%s"), *Take->GetTakeName().ToString(), *PrimPath,
		bActive ? TEXT("active") : TEXT("inactive"), *Handover);
}

namespace TheatreCameraTakeLibrary
{
	/** Every record of OldPath in one take -> NewPath. True if the take changed. Callable with the paths swapped to undo. */
	bool RetargetTake(UTheatreTakeBase* Take, const FString& OldPath, const FString& NewPath)
	{
		if (!Take)
		{
			return false;
		}

		bool bTouched = false;
		if (UTheatreWaypointTake* Waypoint = Cast<UTheatreWaypointTake>(Take))
		{
			// Also rewrites TakeFilePath (it is the same file, and the trail is private to the class).
			bTouched = Waypoint->RetargetAuthoredTakePath(OldPath, NewPath);
		}
		else if (!Take->GetTakeFilePath().IsEmpty()
			&& NormalizedPath(Take->GetTakeFilePath()).Equals(NormalizedPath(OldPath), ESearchCase::IgnoreCase))
		{
			Take->Modify();
			Take->SetTakeFilePath(NewPath);
			Take->MarkPackageDirty();
			bTouched = true;
		}

		if (UTheatreAnimTake* Anim = Cast<UTheatreAnimTake>(Take))
		{
			bTouched |= Anim->RetargetLastImportedTakeFilePath(OldPath, NewPath);
		}
		return bTouched;
	}

	int32 RetargetShot(UTheatreShots* Shot, const FString& OldPath, const FString& NewPath)
	{
		int32 Count = 0;
		for (const TArray<TObjectPtr<UTheatreTakeBase>>* Takes : { &Shot->ActorTakes, &Shot->CameraTakes })
		{
			for (const TObjectPtr<UTheatreTakeBase>& Take : *Takes)
			{
				Count += RetargetTake(Take, OldPath, NewPath) ? 1 : 0;
			}
		}
		return Count;
	}

	/** Long package name from a long package name, an object path or a .uasset filename; "" if it is none of them. */
	FString ToLongPackageName(const FString& Path)
	{
		if (Path.IsEmpty())
		{
			return FString();
		}
		if (FPaths::GetExtension(Path).Equals(TEXT("uasset"), ESearchCase::IgnoreCase))
		{
			FString LongName;
			return FPackageName::TryConvertFilenameToLongPackageName(Path, LongName) ? LongName : FString();
		}
		const FString PackageName = FPackageName::ObjectPathToPackageName(Path);
		return FPackageName::IsValidLongPackageName(PackageName) ? PackageName : FString();
	}
}

FString UTheatreCameraTakeLibrary::RetargetTakeFile(const FString& ShotPackagePath, const FString& OldPath,
	const FString& NewPath, bool& bOutChanged)
{
	bOutChanged = false;
	if (OldPath.IsEmpty() || NewPath.IsEmpty())
	{
		return TEXT("refused: OldPath and NewPath must both be given; nothing changed");
	}

	const FString PackageName = TheatreCameraTakeLibrary::ToLongPackageName(ShotPackagePath);
	if (PackageName.IsEmpty())
	{
		return FString::Printf(TEXT("refused: '%s' is not a package path (/Game/..., an object path or a .uasset file); nothing changed"),
			*ShotPackagePath);
	}

	// Recording gate first, as SetCameraTakeActive: a recording commits into the entered shot's takes.
	if (UTheatreCameraTake::bIsRecording() || UTheatreCameraTake::bIsCountingDown()
		|| UTheatreVCamTake::IsRecording() || UTheatreVCamTake::IsCountingDown())
	{
		return TEXT("refused: a camera take is recording (or counting down); nothing changed");
	}

	UPackage* Package = LoadPackage(nullptr, *PackageName, LOAD_None);
	if (!Package)
	{
		return FString::Printf(TEXT("refused: could not load package %s; nothing changed"), *PackageName);
	}
	UTheatreShots* Shot = nullptr;
	ForEachObjectWithPackage(Package, [&Shot](UObject* Object)
	{
		Shot = Cast<UTheatreShots>(Object);
		return Shot == nullptr; // keep walking until a shot is found
	}, EGetObjectsFlags::None); // top-level objects only (UObjectHash.h:211 takes EGetObjectsFlags, not bool)
	if (!Shot)
	{
		return FString::Printf(TEXT("refused: package %s holds no UTheatreShots; nothing changed"), *PackageName);
	}

	// The entered shot has live take objects driving the stage; rewriting its paths under it is exactly what
	// the caller must not do (and an entered shot's USD layers are open, so the rename itself is unsafe too).
	// LoadPackage returned the already-loaded object if there was one, so this is an identity check.
	const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	if (Shot == TheatreCameraTakeLibrary::CurrentShot() || (Timeline && Timeline->bIsRecording))
	{
		return FString::Printf(TEXT("refused: shot '%s' is currently entered (or a section is recording); leave it first; nothing changed"),
			*Shot->ShotName.ToString());
	}

	// Stored spelling matches AdoptCameraTake's: full path, forward slashes.
	const FString OldNorm = TheatreCameraTakeLibrary::NormalizedPath(OldPath);
	const FString NewNorm = TheatreCameraTakeLibrary::NormalizedPath(NewPath);

	const int32 Count = TheatreCameraTakeLibrary::RetargetShot(Shot, OldNorm, NewNorm);
	if (Count == 0)
	{
		return FString::Printf(TEXT("no take in %s records %s; nothing changed"), *PackageName, *OldNorm);
	}

	Shot->SaveShot();
	if (Package->IsDirty())
	{
		// SavePackages reports nothing; a still-dirty package after it means the write did not happen
		// (read-only file, source control). Put memory back so it does not disagree with the disk.
		TheatreCameraTakeLibrary::RetargetShot(Shot, NewNorm, OldNorm);
		return FString::Printf(TEXT("error: %s was retargeted in memory but the package did not save (read-only / not checked out?); "
			"reverted in memory; see the Theatre log"), *PackageName);
	}

	bOutChanged = true;
	return FString::Printf(TEXT("retargeted %d take(s) in %s: %s -> %s; package saved"), Count, *PackageName,
		*FPaths::GetCleanFilename(OldNorm), *FPaths::GetCleanFilename(NewNorm));
}
