// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "TheatreSceneDataLibrary.generated.h"

/**
 * Scene-data entry points for theatre_py (`utils/ue_bridge.py`), scene format 3 only (doc 112 section 3.2).
 *
 * At format 3 a take registered from Python (animlib.register_camera_take, Niepce's build_camera_move) is written into
 * the sequence's `{seq}_theatre.usda` sidecar by Python itself; the open timeline learns about it here. A format-2 scene
 * never reaches this: its registration is UTheatreCameraTakeLibrary::AdoptCameraTake, unchanged.
 *
 * Game thread only (every /exec call is already hopped there).
 */
UCLASS()
class THEATRE_API UTheatreSceneDataLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Re-read ShotName's record from the scene-data sidecar into the timeline (TheatreSceneData::ReloadShotByName): its
	 * camera / VCam / waypoint takes become what the sidecar and lay hold (take objects reused by id, else file; new
	 * ones built; ones USD no longer has removed from the timeline - nothing is written to USD), plus its stored props,
	 * active camera, found-on-disk files and the save base, so the next save from the editor neither deletes the new
	 * take nor restores the old state. Then this machine's downgrade uasset is refreshed.
	 *
	 * Returns the message - a refusal starts with "refused: " (nothing changed: not a format-3 scene, the shot is not in
	 * it, unapplied shot edits, a camera take recording), a failure with "error: " (the sidecar could not be read;
	 * nothing changed) - and reports success in bOutReloaded. Not a bool return on purpose: UE Python drops the
	 * out-params of a bool function that returns false, and the reason with them (see
	 * UTheatreCameraTakeLibrary::GetCurrentShotContextRefusal). Python sees (message, reloaded).
	 */
	UFUNCTION(BlueprintCallable, Category = "Theatre|SceneData", meta = (CallInEditor = "true"))
	static FString ReloadShotSceneData(const FString& ShotName, bool& bOutReloaded);
};
