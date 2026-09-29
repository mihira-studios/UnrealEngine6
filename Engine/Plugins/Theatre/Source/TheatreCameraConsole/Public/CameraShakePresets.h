// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Data-only registry of camera-shake presets (Viewfinder redesign) -- mirrors
// CameraShotTypeBindings.h's GetShotTypeDefinitions() pattern exactly: a static local array built
// once, keyed by FName Id. Applied by FCameraLiveOperationContext/FCameraTakeRecordingContext's
// ApplyCameraShake, which sets (never adds to) the bound camera's UCineCameraComponent relative
// transform every tick from FMath::PerlinNoise1D -- see that method's own comment for why this is
// applied to the COMPONENT's local transform (untouched by every other system in this plugin)
// rather than added to the ACTOR's world transform, which would accumulate/drift.

#include "CoreMinimal.h"

/** One entry in the camera-shake preset list. Frequency (Hz) controls how fast each axis' Perlin
 *  noise walks; amplitude sets its peak swing (rotation in degrees, location in cm) BEFORE
 *  FCameraConsoleState::CameraShakeIntensity (0-200%) scales it at apply time -- presets differ in
 *  CHARACTER (frequency mix, which axes dominate), intensity scales the whole thing uniformly. */
struct FCameraShakePresetDefinition
{
	FName Id;
	FText DisplayName;

	float YawFrequencyHz = 0.f;
	float YawAmplitudeDeg = 0.f;
	float PitchFrequencyHz = 0.f;
	float PitchAmplitudeDeg = 0.f;
	float RollFrequencyHz = 0.f;
	float RollAmplitudeDeg = 0.f;

	float ForwardFrequencyHz = 0.f;
	float ForwardAmplitudeCm = 0.f;
	float RightFrequencyHz = 0.f;
	float RightAmplitudeCm = 0.f;
	float UpFrequencyHz = 0.f;
	float UpAmplitudeCm = 0.f;
};

/** Static registry -- one fixed set of presets today, same "free function returning a static local
 *  array" shape GetShotTypeDefinitions() already uses for the same reason (no class needed for a
 *  single unchanging list). Add new presets here; the Mode sheet's preset-chip row and the shake
 *  application below both iterate this list, so nothing else needs to change. */
inline const TArray<FCameraShakePresetDefinition>& GetCameraShakePresetDefinitions()
{
	static const TArray<FCameraShakePresetDefinition> Presets = {
		{
			TEXT("HandheldSubtle"), NSLOCTEXT("CameraShakePresets", "ShakeHandheldSubtle", "Handheld – Subtle"),
			/*Yaw*/   0.6f, 0.35f,
			/*Pitch*/ 0.7f, 0.4f,
			/*Roll*/  0.5f, 0.3f,
			/*Fwd*/   0.6f, 0.5f,
			/*Right*/ 0.5f, 0.6f,
			/*Up*/     0.8f, 0.4f,
		},
		{
			TEXT("HandheldHeavy"), NSLOCTEXT("CameraShakePresets", "ShakeHandheldHeavy", "Handheld – Heavy"),
			/*Yaw*/   0.7f, 1.1f,
			/*Pitch*/ 0.8f, 1.3f,
			/*Roll*/  0.6f, 0.9f,
			/*Fwd*/   0.7f, 1.5f,
			/*Right*/ 0.6f, 1.8f,
			/*Up*/     0.9f, 1.4f,
		},
		{
			TEXT("Steadicam"), NSLOCTEXT("CameraShakePresets", "ShakeSteadicam", "Steadicam"),
			/*Yaw*/   0.12f, 0.12f,
			/*Pitch*/ 0.15f, 0.15f,
			/*Roll*/  0.1f, 0.08f,
			/*Fwd*/   0.15f, 0.3f,
			/*Right*/ 0.12f, 0.35f,
			/*Up*/     0.18f, 0.25f,
		},
		{
			TEXT("DroneJitter"), NSLOCTEXT("CameraShakePresets", "ShakeDroneJitter", "Drone / Gimbal Micro-Jitter"),
			/*Yaw*/   3.5f, 0.08f,
			/*Pitch*/ 3.8f, 0.08f,
			/*Roll*/  3.2f, 0.06f,
			/*Fwd*/   3.0f, 0.15f,
			/*Right*/ 3.4f, 0.15f,
			/*Up*/     4.1f, 0.12f,
		},
	};
	return Presets;
}
