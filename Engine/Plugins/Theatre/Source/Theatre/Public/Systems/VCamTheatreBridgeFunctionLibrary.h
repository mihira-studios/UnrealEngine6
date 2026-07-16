// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "VCamTheatreBridgeFunctionLibrary.generated.h"

/**
 * Small bridge for re-directing the VCam Record flow into Theatre Camera Takes.
 * 
 * Usage from BP (VCam UI):
 *	- BeginRecordingCurrentToCurrentShot
 *	- TickRecording while active
 *	- StopRecording
 */
UCLASS()
class THEATRE_API UVCamTheatreBridgeFunctionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
	
public:
	/** Start a camera-take section on the current Theatre shot and begin sampling SourceCameraActor transforms. */
	UFUNCTION(BlueprintCallable, Category = "Theatre|VCam Bridge")
	static bool BeginRecordingToCurrentShot(AActor* SourceCameraActor, const FString& CameraPrimPath, bool bStopActiveTakeRecorder = true, bool bPlayTimeline = true);

	/** Sample one frame into the active Theatre camera section. Call while recording is active. */
	UFUNCTION(BlueprintCallable, Category = "Theatre|VCam Bridge")
	static void TickRecording();

	/** Finalize section duration/end frame and optionally save the current shot asset. */
	UFUNCTION(BlueprintCallable, Category = "Theatre|VCam Bridge")
	static void StopRecording(bool bSaveShot = true, const FString& CameraPrimPath=TEXT("/camera/camera1"));

	/** Whether the bridge currently has an active session. */
	UFUNCTION(BlueprintPure, Category = "Theatre|VCam Bridge")
	static bool IsRecording();
};
