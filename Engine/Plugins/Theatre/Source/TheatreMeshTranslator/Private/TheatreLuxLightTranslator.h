// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#if USE_USD_SDK

#include "CoreMinimal.h"
#include "USDLuxLightTranslator.h"

/**
 * The engine light translator, plus: a light that USD makes invisible at the current time stops lighting the
 * editor viewport.
 *
 * UsdToUnreal::ConvertXformable maps USD visibility to bHiddenInGame only. A non-game (editor) world ignores that
 * flag (USceneComponent::ShouldRender reads it only when World->UsesGameHiddenFlags()), and
 * ULightComponent::CreateRenderState_Concurrent adds the light whenever ShouldRender() holds - so a light hidden in
 * USD (a shot-only light outside its shot, a light hidden with the Outliner eye) kept lighting the editor, in Game
 * View too, while the render (PIE, a game world) turned it off. This also sets the component's visible flag
 * (SetVisibility, which ShouldRender honours everywhere) from the same ComputeVisibility(time).
 *
 * bVisible is never written back to USD: UnrealToUsd::ConvertSceneComponent authors visibility from the component's
 * Invisible/Inherited tags and bHiddenInGame only. SetVisibility does not propagate to children, so the light's
 * editor sprite stays visible and the light stays selectable.
 *
 * Every path that loads a light runs UpdateComponents (CreateComponents, prim changes, and stage-time changes for
 * prims with animated visibility on themselves or an ancestor - AUsdStageActor's PrimsToAnimate). Registered on the
 * engine light translator's two stacks ("UsdLuxBoundableLightBase", "UsdLuxNonboundableLightBase"; the registry
 * uses the top entry only) and derived from it, so everything else it does is unchanged.
 */
class FTheatreLuxLightTranslator : public FUsdLuxLightTranslator
{
public:
	using Super = FUsdLuxLightTranslator;
	using FUsdLuxLightTranslator::FUsdLuxLightTranslator;

	/**
	 * Skipped for the light rig's dome (a DomeLight directly under a lightrig): Theatre owns the dome's image (TheatreSky / TheatreLevelEnvironment::SyncSky loads it,
	 * in USD's orientation, .exr included, and builds the sky light's cube and the visible sky from it). The engine's
	 * own load would read the same file again - an 8K HDRI as a second full-size texture - and, for an .hdr, hand the
	 * sky light a cube in Unreal's lat-long orientation (half a turn from USD's). Other lights have no assets here.
	 */
	virtual void CreateAssets() override;

	virtual void UpdateComponents(USceneComponent* SceneComponent) override;
};

#endif	  // #if USE_USD_SDK
