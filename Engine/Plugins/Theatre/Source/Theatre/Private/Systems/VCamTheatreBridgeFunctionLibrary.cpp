// Fill out your copyright notice in the Description page of Project Settings.


#include "Systems/VCamTheatreBridgeFunctionLibrary.h"

#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreVCamTake.h"
#include "TimelineObjects/TheatreSection.h"
#include "TimelineObjects/TheatreShots.h"

#if WITH_EDITOR
#include "Editor.h"
#include "Recorder/TakeRecorderBlueprintLibrary.h"
#include "Systems/TheatreTimeline.h"
#endif

namespace UE::Theatre::VCamBridge
{
	struct FRecordingSession
	{
		TWeakObjectPtr<AActor> SourceCameraActor;
		TWeakObjectPtr<UTheatreTimeline> Timeline;
		TWeakObjectPtr<UTheatreVCamTake> CameraTake;
		int32 SectionIndex = INDEX_NONE;
		FString PrimPath;
		bool bActive = false;
	};	
	
	static FRecordingSession GSession;
}

bool UVCamTheatreBridgeFunctionLibrary::BeginRecordingToCurrentShot(AActor* SourceCameraActor, const FString& CameraPrimPath,
	bool bStopActiveTakeRecorder, bool bPlayTimeline)
{
#if WITH_EDITOR
	using namespace UE::Theatre::VCamBridge;

	if (!GEditor || !IsValid(SourceCameraActor) || CameraPrimPath.IsEmpty())
	{
		return false;
	}

	UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!Timeline)
	{
		return false;
	}

	UTheatreShots* Shot = Timeline->GetCurrentShot();
	if (!Shot)
	{
		return false;
	}
	
	UTheatreVCamTake* CameraTake = Cast<UTheatreVCamTake>(Shot->GetActiveTakeForPrim(CameraPrimPath));
	if (!CameraTake)
	{
		return false;
	}

	const int32 NewSectionIndex = CameraTake->GetCurrentSectionId();
	UE_LOG(LogTemp, Log, TEXT("New SectionIndex: %d"), NewSectionIndex);
	CameraTake->StartCapture();

	return true;
#else
	return false;
#endif
}

void UVCamTheatreBridgeFunctionLibrary::TickRecording()
{
#if WITH_EDITOR
	using namespace UE::Theatre::VCamBridge;

#endif
}

void UVCamTheatreBridgeFunctionLibrary::StopRecording(bool bSaveShot, const FString& CameraPrimPath)
{
#if WITH_EDITOR
	using namespace UE::Theatre::VCamBridge;

	UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!Timeline)
	{
		return;
	}

	UTheatreShots* Shot = Timeline->GetCurrentShot();
	if (!Shot)
	{
		return;
	}
	
	UTheatreVCamTake* CameraTake = Cast<UTheatreVCamTake>(Shot->GetActiveTakeForPrim(CameraPrimPath));
	if (!CameraTake)
	{
		return;
	}

	const int32 NewSectionIndex = CameraTake->GetCurrentSectionId();
	UE_LOG(LogTemp, Log, TEXT("New SectionIndex: %d"), NewSectionIndex);
	CameraTake->StopCapture();

	if (bSaveShot)
	{
		if (CameraTake)
		{
			if (UTheatreShots* ParentShot = CameraTake->GetParentShot())
			{
				ParentShot->SaveShot();
			}
		}
	}

	//GSession = {};
#endif
}

bool UVCamTheatreBridgeFunctionLibrary::IsRecording()
{
#if WITH_EDITOR
	return UE::Theatre::VCamBridge::GSession.bActive;
#else
	return false;
#endif
}
