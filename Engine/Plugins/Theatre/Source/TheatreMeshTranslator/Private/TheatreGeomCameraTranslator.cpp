// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreGeomCameraTranslator.h"

#if USE_USD_SDK

#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "USDConversionUtils.h"
#include "USDMemory.h"

#include "USDIncludesStart.h"
#include "pxr/usd/usdGeom/camera.h"
#include "USDIncludesEnd.h"

void FTheatreGeomCameraTranslator::UpdateComponents(USceneComponent* SceneComponent)
{
	Super::UpdateComponents(SceneComponent);
	if (!SceneComponent)
	{
		return;
	}

	// The same component resolution as FUsdGeomCameraTranslator::UpdateComponents: the camera component itself,
	// or the root of the ACineCameraActor spawned for a plain Camera prim.
	UCineCameraComponent* CameraComponent = Cast<UCineCameraComponent>(SceneComponent);
	if (!CameraComponent)
	{
		if (ACineCameraActor* CameraActor = Cast<ACineCameraActor>(SceneComponent->GetOwner()))
		{
			if (SceneComponent == CameraActor->GetRootComponent())
			{
				CameraComponent = CameraActor->GetCineCameraComponent();
			}
		}
	}
	if (!CameraComponent)
	{
		return;
	}

	FScopedUsdAllocs UsdAllocs;
	const pxr::UsdGeomCamera GeomCamera{pxr::UsdPrim{GetPrim()}};
	if (!GeomCamera)
	{
		return;
	}
	// 'exposure:fStop', when authored, already set CurrentAperture (ConvertGeomCamera) - leave it.
	if (GeomCamera.GetExposureFStopAttr().HasAuthoredValue())
	{
		return;
	}
	const pxr::UsdAttribute FStopAttr = GeomCamera.GetFStopAttr();
	if (!FStopAttr.HasAuthoredValue())
	{
		return;
	}
	const float FStop = UsdUtils::GetUsdValue<float>(FStopAttr, Context->Time);
	// 0 means "no depth of field" to ConvertGeomCamera (it disables focus); not an aperture to apply.
	if (FStop > 0.f && !FMath::IsNearlyEqual(CameraComponent->CurrentAperture, FStop))
	{
		CameraComponent->SetCurrentAperture(FStop);
	}
}

#endif	  // #if USE_USD_SDK
