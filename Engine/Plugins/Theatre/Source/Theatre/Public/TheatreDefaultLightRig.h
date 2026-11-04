// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

class ULightComponentBase;
#include "UsdWrappers/ForwardDeclarations.h"

/**
 * The scene's default light rig lives in USD: a DistantLight "sun" and a DomeLight "sky" in the sequence master's
 * /world/<scope>/lightrig, made from the template level's DirectionalLight and SkyLight with Unreal's own UnrealToUsd
 * converters (the same ones AUsdStageActor's write-back uses), so they load back as the same lights: intensity,
 * colour, temperature, source angle, shadows and direction.
 *
 * Added once per scene: master's customLayerData gets theatre:defaultLightRig = true, so a sun or sky the user later
 * deletes does not come back. A light of either kind already in the rig is kept and not duplicated. Authored in
 * memory on master (dirty, saved by the next save / autosave / render preflight). While the rig has a light of a kind,
 * the matching template level light is deleted (TheatreLevelEnvironment::SyncLevelLights): one sun, one sky.
 *
 * The dome has no image, so Unreal's sky light captures the scene's sky (the gradient sky sphere), as the level's sky
 * light did.
 */
namespace TheatreDefaultLightRig
{
	struct FResult
	{
		bool bAddedSun = false;
		bool bAddedSky = false;
		/** The rig already had a distant light / a dome, so that one was not added. */
		bool bHadSun = false;
		bool bHadSky = false;
		/** The rig was added before (marker present); nothing was checked or changed. */
		bool bAlreadyDone = false;
		/** Empty on success. */
		FString Error;
	};

	/**
	 * Adds the default rig to the master layer of Stage (the layer-stack entry named *_master.usda) under
	 * /world/<Scope>/lightrig, converting the given level lights (a UDirectionalLightComponent becomes "sun", a
	 * USkyLightComponent "sky"; a kind with no level light is skipped).
	 */
	THEATRE_API FResult AddToMaster(const UE::FUsdStage& Stage, const TArray<ULightComponentBase*>& LevelLights, const FString& Scope,
		bool bIgnoreMarker = false);

	/** The editor's scene: its stage actor, the template level's lights and MVL_SCOPE. Shows a toast when it adds. */
	THEATRE_API FResult AddToEditorScene();

	/**
	 * "Restore default lights" (light menu): the same rig, ignoring the marker - adds "sun" if the rig has no distant
	 * light and "sky" if it has no dome (one dome only) - and puts the gradient sky mesh back (TheatreLevelEnvironment::
	 * EnsureGradientSkyMesh). Says in a toast what it added and what it kept.
	 */
	THEATRE_API FResult RestoreInEditorScene();

	/**
	 * Whether the scene's lights live in USD: master carries the marker (the default rig was added once). Then the
	 * template level's sun and sky light are deleted (TheatreLevelEnvironment::SyncLevelLights) even when the user has
	 * since deleted "sun" or "sky", so a deleted light stays deleted instead of the template's coming back.
	 */
	THEATRE_API bool HasMarker(const UE::FUsdStage& Stage);

	/** Whether the stage's light rig (/world/<scope>/lightrig) already has a DistantLight - the scene's one sun. */
	THEATRE_API bool HasSun(const UE::FUsdStage& Stage);
}
