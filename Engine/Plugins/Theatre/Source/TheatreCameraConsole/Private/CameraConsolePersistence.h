// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Saving the Camera Console's state as soon as it changes (no Commit Pose / Save needed), split three ways:
//
//   * Lens (focal length, f-stop, focus distance, sensor) -> the camera prim in USD, through the same
//     primlib.set_camera_intrinsics the old Commit Pose used. Lands in the stage's edit target: master in Set Design
//     (every shot), the shot's edits layer in a shot (that shot only; keyed into its clip on shot exit).
//   * Per-camera console choices (focus mode, locks, tracking target, delivery aspects, guides, letterbox, shot type,
//     locked bindings, body/sensor names, camera shake) -> JSON in `custom string theatre:cameraConsole` on the camera
//     prim, in master (primlib.set_camera_console_settings).
//   * Operator preferences (speeds, dead zones, smoothing, axis limits, overlay looks) -> the user's editor settings
//     (EditorPerProjectUserSettings.ini), shared by every camera.
//
// The module's persistence ticker (FTheatreCameraConsoleModule::TickConsolePersistence) diffs these against what was
// last saved and writes after a short idle, never while a take is recording.

#include "CoreMinimal.h"

class AUsdStageActor;
class UCineCameraComponent;
struct FCameraConsoleState;

namespace CameraConsolePersistence
{
	/** The lens values the console can change, in UE units (mm, f-number, cm). */
	struct FLensValues
	{
		float FocalLengthMm = 0.f;
		float FStop = 0.f;
		float FocusDistanceCm = 0.f;
		float SensorWidthMm = 0.f;
		float SensorHeightMm = 0.f;

		static FLensValues Capture(const UCineCameraComponent& Cine);
		bool NearlyEquals(const FLensValues& Other) const;

		/** set_camera_intrinsics kwargs for every value that differs from Base (focus left out when bSkipFocus). */
		TMap<FString, float> DiffAsIntrinsics(const FLensValues& Base, bool bSkipFocus) const;
	};

	FString CameraSettingsToJson(const FCameraConsoleState& State);
	void ApplyCameraSettingsJson(FCameraConsoleState& State, const FString& Json);

	FString OperatorSettingsToJson(const FCameraConsoleState& State);
	void ApplyOperatorSettingsJson(FCameraConsoleState& State, const FString& Json);

	/** Operator preferences from / to the user's editor settings. Empty when never saved. */
	FString LoadOperatorSettings();
	void SaveOperatorSettings(const FString& Json);

	/** The camera's stored console settings (theatre:cameraConsole), or empty when none are authored. */
	FString ReadCameraSettings(AUsdStageActor& StageActor, const FString& PrimPath);

	/** Writes theatre:cameraConsole on the camera in master. The stage actor ignores the change (no re-read of the
	 *  camera from USD, which would snap the live camera back to its USD pose). */
	bool WriteCameraSettings(AUsdStageActor& StageActor, const FString& PrimPath, const FString& Json);

	/** Writes the given intrinsics into the stage's edit target, same notice blocking as WriteCameraSettings. */
	bool WriteLens(AUsdStageActor& StageActor, const FString& PrimPath, const TMap<FString, float>& Intrinsics);
}
