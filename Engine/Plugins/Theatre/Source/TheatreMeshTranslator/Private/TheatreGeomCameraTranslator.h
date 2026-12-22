// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#if USE_USD_SDK

#include "CoreMinimal.h"
#include "USDGeomCameraTranslator.h"

/**
 * The engine camera translator, plus the camera's aperture from USD 'fStop'.
 *
 * UsdToUnreal::ConvertGeomCamera reads 'fStop' only into PostProcessSettings.DepthOfFieldFstop, which
 * UCineCameraComponent::GetCameraView replaces with CurrentAperture - so a saved aperture never reached the image
 * and the camera stayed at its default f/2.8 after every reload. CurrentAperture is filled only from
 * 'exposure:fStop', which also switches the camera to manual exposure, so Theatre authors 'fStop' and applies it
 * here instead.
 *
 * Every path that loads a camera from USD runs UpdateComponents: CreateComponents (stage open, resync), prim
 * changes, and stage-time changes for animated camera prims (scrub, playback, the render child's SetTime).
 *
 * Registered on the "UsdGeomCamera" stack, whose only other entry is the engine's FUsdGeomCameraTranslator (the
 * registry uses the top entry only), and derived from it, so everything else it does is unchanged.
 */
class FTheatreGeomCameraTranslator : public FUsdGeomCameraTranslator
{
public:
	using Super = FUsdGeomCameraTranslator;
	using FUsdGeomCameraTranslator::FUsdGeomCameraTranslator;

	virtual void UpdateComponents(USceneComponent* SceneComponent) override;
};

#endif	  // #if USE_USD_SDK
