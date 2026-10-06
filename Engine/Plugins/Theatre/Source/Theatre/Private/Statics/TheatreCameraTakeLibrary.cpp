// Copyright Mihira Visual Labs

#include "Statics/TheatreCameraTakeLibrary.h"

#include "Editor.h"
#include "HAL/PlatformMisc.h"
#include "Misc/Paths.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreStatics.h"
#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreShots.h"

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
}

bool UTheatreCameraTakeLibrary::GetCurrentShotContext(FString& OutShotName, FString& OutLayoutLayerPath,
	int32& OutStartFrame, int32& OutEndFrame, FString& OutMessage)
{
	UTheatreShots* Shot = TheatreCameraTakeLibrary::CurrentShot();
	if (!Shot)
	{
		OutMessage = TEXT("no shot is entered; enter the shot the camera move belongs to first");
		return false;
	}

	OutShotName = Shot->ShotName.ToString();
	OutLayoutLayerPath = Shot->GetShotLayoutLayerPath();
	OutStartFrame = Shot->ShotStartFrame.Value;
	OutEndFrame = Shot->GetEndFrame().Value;
	if (OutLayoutLayerPath.IsEmpty())
	{
		OutMessage = FString::Printf(TEXT("shot '%s' has no layout (lay) layer in its stage's layer stack"), *OutShotName);
		return false;
	}
	return true;
}

bool UTheatreCameraTakeLibrary::AdoptCameraTake(const FString& ShotName, const FString& PrimPath,
	const FString& TakeFilePath, int32 StartFrame, int32 EndFrame, FString& OutMessage)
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
	if (!Take || !Take->AdoptSection(FName(TEXT("Niepce")), FFrameNumber(StartFrame), FFrameNumber(EndFrame), TakePath))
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
