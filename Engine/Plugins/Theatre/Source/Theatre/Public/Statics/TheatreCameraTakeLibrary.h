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

	/**
	 * AdoptCameraTake with the section named SectionName instead of "Niepce" (doc 93 K5: choreoGRAPH's recorded camera
	 * moves are "choreoGRAPH" takes). Same path, same refusals. Returns the message (a refusal starts with "refused: ")
	 * and reports success in bOutAdopted -- not a bool return, so the refusal reaches theatre_py (see
	 * GetCurrentShotContextRefusal).
	 */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Takes", meta = (CallInEditor = "true"))
	static FString AdoptCameraTakeNamed(const FString& ShotName, const FString& PrimPath, const FString& TakeFilePath,
		int32 StartFrame, int32 EndFrame, const FString& SectionName, bool& bOutAdopted);

	/**
	 * Remove a REGISTERED camera take from the CURRENT shot's take list through UTheatreShots::RemoveTake (its sublayer is
	 * deactivated; the file stays on disk; a sibling inherits activation only if the removed take was active). Used by
	 * theatre_py's record_route_kinematic_take to drop a camera's PREVIOUS choreoGRAPH take after recording a new one
	 * (doc 93 D8), so the take list does not grow by one row per Record.
	 *
	 * Refused (nothing changed): ShotName is not the current shot; PrimPath is the scene camera; a camera take is recording
	 * or counting down; the take is Blocking-owned; TakeFilePath is not registered on PrimPath (message starts
	 * "refused: not registered:"). Returns the message and reports success in bOutRemoved.
	 */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Takes", meta = (CallInEditor = "true"))
	static FString RemoveCameraTake(const FString& ShotName, const FString& PrimPath, const FString& TakeFilePath,
		bool& bOutRemoved);

	/**
	 * Why GetCurrentShotContext would refuse right now, or "" when a shot with a layout layer is entered.
	 * Exists because UE Python drops a bool UFUNCTION's out-params when it returns false, so
	 * GetCurrentShotContext's OutMessage never reaches theatre_py (`ue_bridge._bool_and_outs`).
	 */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Takes", meta = (CallInEditor = "true"))
	static FString GetCurrentShotContextRefusal();

	/**
	 * Set a REGISTERED camera take active or inactive on the CURRENT shot, through
	 * UTheatreCameraTake::SetTakeActiveState, so the layout sublayer, the clip flatten and the timeline
	 * row agree. Activating goes through UTheatreShots::ActivateTakeForPrim when the take is inactive (the
	 * camera's other active take is deactivated first, as a timeline click does); re-applying the current
	 * state calls SetTakeActiveState directly so a row whose USD side was changed from Python is re-synced.
	 * The shot package is saved and OnTakesMapUpdated broadcast.
	 *
	 * Refused (nothing changed): ShotName is not the current shot; PrimPath is the scene camera
	 * (cam_<scope>); a camera take is recording or counting down; TakeFilePath is not a take registered
	 * on PrimPath (incl. a take sublayered by Python but never registered -- fallback: theatre_py
	 * animlib.remove_camera_take_sublayer); the take is Blocking-owned.
	 *
	 * Returns the message (a refusal starts with "refused: ") and reports success in bOutApplied. Not a
	 * bool return on purpose: UE Python would drop the message on a refusal (see above).
	 */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Takes", meta = (CallInEditor = "true"))
	static FString SetCameraTakeActive(const FString& ShotName, const FString& PrimPath, const FString& TakeFilePath,
		bool bActive, bool& bOutApplied);

	/**
	 * A take file was renamed on disk: point every take in a shot package that records OldPath at NewPath, then
	 * save the package. For `.crew/scripts/rename_misnamed_takes.py`; the USD half (the file, the lay sublayer
	 * entries) is the caller's.
	 *
	 * ShotPackagePath is the shot's long package name (/Game/sequences/sc_01/sc_01_sh001), its object path, or
	 * its .uasset filename. The package is loaded if it is not already. Walks UTheatreShots::ActorTakes and
	 * CameraTakes (the only takes serialized into the package; the GenAnim and Route projections are transient)
	 * and rewrites, per take: TakeFilePath (every UTheatreTakeBase), UTheatreWaypointTake::AuthoredTakePaths
	 * (private - this is the only way to reach it from Python), UTheatreAnimTake::LastImportedTakeFilePath.
	 * Paths compare normalized (full path, forward slashes, case-insensitive). NewPath is NOT required to exist
	 * yet, so a caller can retarget first and rename second, and undo by calling again with the paths swapped.
	 *
	 * Refused (nothing changed): the shot is the one currently entered; a camera take is recording or counting
	 * down; the package cannot be loaded or holds no UTheatreShots. If the save fails the in-memory change is
	 * reverted and the result starts with "error: ".
	 *
	 * Returns the message (a refusal starts with "refused: ", a failure with "error: ") and reports whether
	 * anything was retargeted AND saved in bOutChanged. Not a bool return on purpose: UE Python would drop the
	 * message on a refusal (see GetCurrentShotContextRefusal). Python sees (message, changed).
	 */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Takes", meta = (CallInEditor = "true"))
	static FString RetargetTakeFile(const FString& ShotPackagePath, const FString& OldPath, const FString& NewPath,
		bool& bOutChanged);
};
