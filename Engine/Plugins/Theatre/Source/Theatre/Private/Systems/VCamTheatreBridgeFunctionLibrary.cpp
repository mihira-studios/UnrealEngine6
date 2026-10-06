// Fill out your copyright notice in the Description page of Project Settings.


#include "Systems/VCamTheatreBridgeFunctionLibrary.h"

#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreVCamTake.h"
#include "TimelineObjects/TheatreSection.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/STheatreToast.h"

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
	UE_LOG(LogTemp, Log, TEXT("VCam bridge: BeginRecordingToCurrentShot(actor=%s, prim='%s')"),
		SourceCameraActor ? *SourceCameraActor->GetName() : TEXT("<null>"), *CameraPrimPath);

	// The phone records whatever VCam session is live -- that is unambiguous (one at a time) and needs
	// nothing from the caller. The caller's prim path is only a fallback: MvlTakeRecorderModifier's
	// value can be empty or stale, and every failure here used to return false silently, so pressing
	// Record on the phone looked like it did nothing.
	// With a session live, go through the same debounced path as the C++ binding of the HUD's record
	// action (TheatreVCamTake.cpp, VCamDeviceRecord) -- one press may reach Theatre both ways.
	if (UTheatreVCamTake::IsSessionActive())
	{
		return UTheatreVCamTake::HandleDeviceRecordRequest(EVCamRecordRequest::Start, TEXT("bridge BeginRecordingToCurrentShot"));
	}

	UTheatreVCamTake* CameraTake = nullptr;
	if (GEditor && !CameraPrimPath.IsEmpty())
	{
		UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
		UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
		CameraTake = Shot ? Cast<UTheatreVCamTake>(Shot->GetActiveTakeForPrim(CameraPrimPath)) : nullptr;
	}
	if (!CameraTake)
	{
		UE_LOG(LogTemp, Warning, TEXT("VCam bridge: no VCam session and no active VCam take for '%s' - nothing to record."), *CameraPrimPath);
		STheatreToast::Show(FText::FromString(TEXT("VCam Record: no VCam take to record into.")));
		return false;
	}

	// StartCapture logs its own reason when it refuses (timeline playing, already recording, ...).
	return CameraTake->StartCapture();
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

	// Only one VCam capture runs at a time, so stop whichever is armed rather than looking the take
	// up by CameraPrimPath -- callers (MvlTakeRecorderModifier) may pass the "/camera/camera1"
	// default, which silently matched nothing on any other camera.
	// Stops the recording only -- the VCam session (phone stream) stays up for the next take.
	UTheatreVCamTake* CameraTake = UTheatreVCamTake::GetSessionTake();
	if (!CameraTake || !UTheatreVCamTake::IsCaptureArmed())
	{
		UE_LOG(LogTemp, Log, TEXT("VCam bridge: StopRecording - nothing is recording."));
		return;
	}

	// Same debounced path as the C++ binding; during the countdown this cancels it.
	UTheatreVCamTake::HandleDeviceRecordRequest(EVCamRecordRequest::Stop, TEXT("bridge StopRecording"));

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
	// GSession is never populated; the take owns the real state. The countdown counts as recording:
	// the phone's record button should show "recording" as soon as it's pressed, not 5 seconds later
	// (a caller polling this during the countdown would otherwise flip its own state back to idle).
	return UTheatreVCamTake::IsRecording() || UTheatreVCamTake::IsCountingDown();
#else
	return false;
#endif
}
