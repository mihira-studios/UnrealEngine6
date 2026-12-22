// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreLuxLightTranslator.h"

#if USE_USD_SDK

#include "Components/LightComponentBase.h"
#include "Components/SkyLightComponent.h"
#include "USDMemory.h"

#include "USDIncludesStart.h"
#include "pxr/usd/usdGeom/imageable.h"
#include "pxr/usd/usdGeom/tokens.h"
#include "pxr/usd/usdLux/domeLight.h"
#include "pxr/usd/usdLux/domeLight_1.h"
#include "pxr/usd/usdLux/shadowAPI.h"
#include "USDIncludesEnd.h"

void FTheatreLuxLightTranslator::CreateAssets()
{
	FScopedUsdAllocs UsdAllocs;
	const pxr::UsdPrim Prim{GetPrim()};
	// Only the light rig's dome is Theatre's (TheatreSky::FindRigDome); a dome anywhere else keeps the engine path.
	const bool bRigDome = (pxr::UsdLuxDomeLight{Prim} || pxr::UsdLuxDomeLight_1{Prim})
		&& Prim.GetParent() && Prim.GetParent().GetName() == pxr::TfToken("lightrig");
	if (bRigDome)
	{
		return;
	}
	Super::CreateAssets();
}

void FTheatreLuxLightTranslator::UpdateComponents(USceneComponent* SceneComponent)
{
	Super::UpdateComponents(SceneComponent);

	// The same component the engine translator converts: the light component itself (the actor's root).
	ULightComponentBase* LightComponent = Cast<ULightComponentBase>(SceneComponent);
	if (!LightComponent)
	{
		return;
	}

	FScopedUsdAllocs UsdAllocs;
	const pxr::UsdPrim Prim{GetPrim()};

	// Cast Shadows from USD's inputs:shadow:enable (unauthored: on, USD's default), which the engine translator ignores.
	// Not for a sky light: its shadows are left as they are.
	if (!LightComponent->IsA<USkyLightComponent>())
	{
		bool bCastShadows = true;
		if (const pxr::UsdAttribute Attr = pxr::UsdLuxShadowAPI(Prim).GetShadowEnableAttr())
		{
			Attr.Get(&bCastShadows, pxr::UsdTimeCode(Context->Time));
		}
		if (LightComponent->CastShadows != bCastShadows)
		{
			LightComponent->SetCastShadows(bCastShadows);
		}
	}

	const pxr::UsdGeomImageable Imageable{Prim};
	if (!Imageable)
	{
		return;
	}
	const bool bVisible = Imageable.ComputeVisibility(pxr::UsdTimeCode(Context->Time)) != pxr::UsdGeomTokens->invisible;
	if (LightComponent->GetVisibleFlag() != bVisible)
	{
		LightComponent->SetVisibility(bVisible, /*bPropagateToChildren*/ false);
	}
}

#endif	  // #if USE_USD_SDK
