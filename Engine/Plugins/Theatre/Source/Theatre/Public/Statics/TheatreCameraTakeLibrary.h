// Copyright Mihira Visual Labs

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "TheatreCameraTakeLibrary.generated.h"

/**
 * Camera-take entry points for theatre_py (`utils/ue_bridge.py`), used by `animlib.build_camera_move`.
 *
 * Exists because camera takes are UObjects serialized in the shot package (UTheatreShots::CameraTakes),
 * not discovered from USD: a take file authored from Python alone composes and plays, but never appears
 * in the timeline's take list, so the director cannot see, switch or delete it. AdoptCameraTake is the
 * registration half; the USD half is `animlib.author_camera_move_take`.
 *
 * Game thread only (every /exec call is already hopped there).
 */
UCLASS()
class THEATRE_API UTheatreCameraTakeLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * The shot the editor currently has entered: its name, the `lay` layer takes are sublayered into
	 * (the same one UTheatreCameraTake activates against), and its frame window [ShotStartFrame,
	 * EndFrame]. Returns false (and says why in OutMessage) when no shot is entered or it has no
	 * layout layer.
	 */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Takes", meta = (CallInEditor = "true"))
	static bool GetCurrentShotContext(FString& OutShotName, FString& OutLayoutLayerPath, int32& OutStartFrame,
		int32& OutEndFrame, FString& OutMessage);

	/**
	 * Register an already-authored, already-activated camera take file as a UTheatreCameraTake on the
	 * CURRENT shot, with one section named "Niepce" spanning StartFrame..EndFrame.
	 *
	 * Goes through UTheatreShots::AddTakeForPrim, so the prim's previously active take is deactivated
	 * exactly as when an operator records a new controller take, then UTheatreCameraTake::AdoptSection
	 * (the same commit path a recording finishes with).
	 *
	 * Refused, with nothing changed: ShotName is not the current shot; the take file does not exist;
	 * the span is empty or outside the shot's window; PrimPath is not a camera on the shot's stage, or
	 * is the scene camera (cam_<scope>); the file is already registered on that prim.
	 */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Takes", meta = (CallInEditor = "true"))
	static bool AdoptCameraTake(const FString& ShotName, const FString& PrimPath, const FString& TakeFilePath,
		int32 StartFrame, int32 EndFrame, FString& OutMessage);
};
