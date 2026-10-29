// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreDefaultLightRig.h"

#include "TheatreLevelEnvironment.h"
#include "TheatreSky.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Misc/ITransaction.h"
#include "USDStageActor.h"
#include "UsdWrappers/UsdStage.h"
#include "Widgets/Notifications/SNotificationList.h"

#if USE_USD_SDK

#include "USDLightConversion.h"
#include "USDMemory.h"
#include "USDPrimConversion.h"
#include "USDTypesConversion.h"

#include "USDIncludesStart.h"
#include "pxr/base/tf/stringUtils.h"
#include "pxr/base/vt/dictionary.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/editContext.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usdLux/distantLight.h"
#include "pxr/usd/usdLux/lightAPI.h"
#include "pxr/usd/usdLux/domeLight.h"
#include "pxr/usd/usdLux/domeLight_1.h"
#include "pxr/usd/usdGeom/xformable.h"
#include "pxr/base/gf/matrix4d.h"
#include "USDIncludesEnd.h"

#endif	  // USE_USD_SDK

DEFINE_LOG_CATEGORY_STATIC(LogTheatreDefaultLightRig, Log, All);

namespace TheatreDefaultLightRig
{
#if USE_USD_SDK
	namespace
	{
		const char* MarkerKey = "theatre:defaultLightRig";

		pxr::SdfLayerHandle FindMasterLayer(const pxr::UsdStageRefPtr& Stage)
		{
			for (const pxr::SdfLayerHandle& Layer : Stage->GetLayerStack(/*includeSessionLayers*/ false))
			{
				if (Layer && pxr::TfStringEndsWith(Layer->GetIdentifier(), "_master.usda"))
				{
					return Layer;
				}
			}
			return pxr::SdfLayerHandle();
		}

		/** Name, or name1, name2... when a prim of that name (any type) is already in the rig. */
		pxr::SdfPath FreePath(const pxr::UsdStageRefPtr& Stage, const pxr::SdfPath& Rig, const std::string& Name)
		{
			pxr::SdfPath Path = Rig.AppendChild(pxr::TfToken(Name));
			for (int32 Index = 1; Stage->GetPrimAtPath(Path); ++Index)
			{
				Path = Rig.AppendChild(pxr::TfToken(Name + std::to_string(Index)));
			}
			return Path;
		}
	}
#endif	  // USE_USD_SDK

	FResult AddToMaster(const UE::FUsdStage& Stage, const TArray<ULightComponentBase*>& LevelLights, const FString& Scope,
		bool bIgnoreMarker)
	{
		FResult Result;
#if USE_USD_SDK
		if (!Stage || Scope.IsEmpty())
		{
			Result.Error = TEXT("no stage or no scope");
			return Result;
		}

		FScopedUsdAllocs UsdAllocs;
		UE::FUsdStage StageRef = Stage;	  // the wrapper converts to pxr only from a non-const reference
		const pxr::UsdStageRefPtr PxrStage{StageRef};
		const pxr::SdfLayerHandle Master = FindMasterLayer(PxrStage);
		if (!Master)
		{
			Result.Error = TEXT("the stage has no *_master.usda layer");
			return Result;
		}

		pxr::VtDictionary LayerData = Master->GetCustomLayerData();
		if (!bIgnoreMarker && LayerData.count(MarkerKey) > 0)
		{
			Result.bAlreadyDone = true;
			return Result;
		}

		const pxr::SdfPath Rig(UnrealToUsd::ConvertString(*FString::Printf(TEXT("/world/%s/lightrig"), *Scope)).Get());
		bool bHasDistant = false;
		bool bHasDome = false;
		if (const pxr::UsdPrim RigPrim = PxrStage->GetPrimAtPath(Rig))
		{
			for (const pxr::UsdPrim& Light : RigPrim.GetChildren())
			{
				bHasDistant |= Light.IsA<pxr::UsdLuxDistantLight>();
				bHasDome |= Light.IsA<pxr::UsdLuxDomeLight>() || Light.IsA<pxr::UsdLuxDomeLight_1>();
			}
		}
		Result.bHadSun = bHasDistant;
		Result.bHadSky = bHasDome;

		const UDirectionalLightComponent* Sun = nullptr;
		const USkyLightComponent* Sky = nullptr;
		for (const ULightComponentBase* Light : LevelLights)
		{
			if (!Sun)
			{
				Sun = Cast<UDirectionalLightComponent>(Light);
			}
			if (!Sky)
			{
				Sky = Cast<USkyLightComponent>(Light);
			}
		}

		{
			// Not undoable: the rig is part of the scene, not a user edit (and no caller's transaction may record it).
			TGuardValue<ITransaction*> SuppressUndo(GUndo, nullptr);
			pxr::UsdEditContext EditContext(PxrStage, pxr::UsdEditTarget(Master));

			if (Sun && !bHasDistant)
			{
				pxr::UsdPrim Prim = pxr::UsdLuxDistantLight::Define(PxrStage, FreePath(PxrStage, Rig, "sun")).GetPrim();
				UnrealToUsd::ConvertLightComponent(*Sun, Prim);
				UnrealToUsd::ConvertDirectionalLightComponent(*Sun, Prim);
				UnrealToUsd::ConvertSceneComponent(PxrStage, Sun, Prim);
				// Unreal reads a distant light's intensity as lux (illuminance) whatever this says; USD reads it as the
				// sun disc's radiance unless normalized, so Blender/Karma showed a 0.74-degree sun ~200x too dim. With
				// normalize on, intensity is the sun's total light in every app. Write-back never touches it.
				pxr::UsdLuxLightAPI(Prim).CreateNormalizeAttr().Set(true);
				Result.bAddedSun = true;
			}
			if (Sky && !bHasDome)
			{
				pxr::UsdPrim Prim = pxr::UsdLuxDomeLight::Define(PxrStage, FreePath(PxrStage, Rig, "sky")).GetPrim();
				UnrealToUsd::ConvertLightComponent(*Sky, Prim);
				UnrealToUsd::ConvertSkyLightComponent(*Sky, Prim);
				UnrealToUsd::ConvertSceneComponent(PxrStage, Sky, Prim);
				// No rotation: the sky light's own transform means nothing to Unreal, but in USD it turns the dome's image
				// (Houdini and Theatre alike), so a new sky starts facing USD's default way. Rotate it to aim an HDRI.
				{
					pxr::UsdGeomXformable Xformable(Prim);
					Xformable.ClearXformOpOrder();
					Xformable.AddTransformOp().Set(pxr::GfMatrix4d(1.0));
				}
				TheatreSky::WriteMode(Stage, UsdToUnreal::ConvertPath(Prim.GetPath()), TheatreSky::EMode::Gradient);
				// The gradient it shows, as inputs on the dome (editable in the property bar, per shot too).
				TheatreSky::WriteGradient(Stage, UsdToUnreal::ConvertPath(Prim.GetPath()), FTheatreSkyGradient());
				TheatreSky::EnsureVisibleToCamera(Stage, UsdToUnreal::ConvertPath(Prim.GetPath()));
				Result.bAddedSky = true;
			}

			LayerData[MarkerKey] = pxr::VtValue(true);
			Master->SetCustomLayerData(LayerData);
		}

		UE_LOG(LogTheatreDefaultLightRig, Display, TEXT("Default light rig in '%s' under %s: sun %s, sky %s."),
			*UsdToUnreal::ConvertString(Master->GetIdentifier()), *UsdToUnreal::ConvertString(Rig.GetString()),
			Result.bAddedSun ? TEXT("added") : bHasDistant ? TEXT("kept (rig has a distant light)") : TEXT("skipped (no level sun)"),
			Result.bAddedSky ? TEXT("added") : bHasDome ? TEXT("kept (rig has a dome light)") : TEXT("skipped (no level sky light)"));
#else
		Result.Error = TEXT("USD SDK not available");
#endif	  // USE_USD_SDK
		return Result;
	}

	namespace
	{
		FResult AddInEditor(bool bRestore)
		{
			FResult Result;
			UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
			AUsdStageActor* StageActor = nullptr;
			if (World)
			{
				for (TActorIterator<AUsdStageActor> It(World); It; ++It)
				{
					StageActor = *It;
					break;
				}
			}
			if (!StageActor)
			{
				Result.Error = TEXT("no USD stage actor in the editor world");
				return Result;
			}

			// Values from the copies taken when the template loaded: the template's own lights are deleted once the rig
			// has its sun and sky, and Restore still needs them.
			const TArray<ULightComponentBase*> Defaults = TheatreLevelEnvironment::GetTemplateLightDefaults();
			Result = AddToMaster(StageActor->GetUsdStage(), Defaults, FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE")),
				/*bIgnoreMarker*/ bRestore);
			if (!Result.Error.IsEmpty())
			{
				UE_LOG(LogTheatreDefaultLightRig, Warning, TEXT("Default light rig not added: %s."), *Result.Error);
				return Result;
			}

			TheatreLevelEnvironment::SyncLevelLights(TheatreLevelEnvironment::GetTemplateLights(), StageActor->GetUsdStage());

			// Other apps see the sky through the dome's image: bake the gradient for a rig dome that has none yet.
			const FString DomePath = TheatreSky::FindRigDome(StageActor->GetUsdStage());
			if (!DomePath.IsEmpty() && !TheatreSky::HasTexture(StageActor->GetUsdStage(), DomePath))
			{
				TheatreSky::BakeMasterGradient(StageActor->GetUsdStage(), DomePath);
			}
			// Rigs made before Karma needed it (the sky came out black in Houdini) get it on open.
			if (!DomePath.IsEmpty() && TheatreSky::EnsureVisibleToCamera(StageActor->GetUsdStage(), DomePath))
			{
				UE_LOG(LogTheatreDefaultLightRig, Display, TEXT("Made %s visible to camera in Karma; save to keep it."), *DomePath);
			}
			const bool bSkyMeshAdded = bRestore && TheatreLevelEnvironment::EnsureGradientSkyMesh(World);

			if (!FSlateApplication::IsInitialized())
			{
				return Result;
			}
			FString Message;
			if (bRestore)
			{
				TArray<FString> Added;
				TArray<FString> Kept;
				(Result.bAddedSun ? Added : Kept).Add(Result.bAddedSun ? TEXT("sun") : TEXT("sun (the rig already has a distant light)"));
				(Result.bAddedSky ? Added : Kept).Add(Result.bAddedSky ? TEXT("sky") : TEXT("sky (the rig already has its one dome)"));
				(bSkyMeshAdded ? Added : Kept).Add(bSkyMeshAdded ? TEXT("sky mesh") : TEXT("sky mesh (already there, gradient applied)"));
				Message = Added.Num() > 0
					? FString::Printf(TEXT("Restored: %s."), *FString::Join(Added, TEXT(", ")))
					: FString(TEXT("Nothing to restore."));
				if (Kept.Num() > 0)
				{
					Message += FString::Printf(TEXT(" Kept: %s."), *FString::Join(Kept, TEXT(", ")));
				}
			}
			else if (Result.bAddedSun || Result.bAddedSky)
			{
				const FString Added = Result.bAddedSun && Result.bAddedSky ? TEXT("'sun' and 'sky'")
					: Result.bAddedSun ? TEXT("'sun'") : TEXT("'sky'");
				Message = FString::Printf(TEXT("Added %s to the light rig. The level's default lights now live in USD; save to keep them."), *Added);
			}
			if (!Message.IsEmpty())
			{
				FNotificationInfo Info(FText::FromString(Message));
				Info.ExpireDuration = 6.f;
				FSlateNotificationManager::Get().AddNotification(Info);
			}
			return Result;
		}
	}

	FResult AddToEditorScene()
	{
		return AddInEditor(/*bRestore*/ false);
	}

	FResult RestoreInEditorScene()
	{
		return AddInEditor(/*bRestore*/ true);
	}

	bool HasMarker(const UE::FUsdStage& Stage)
	{
#if USE_USD_SDK
		if (!Stage)
		{
			return false;
		}
		FScopedUsdAllocs UsdAllocs;
		UE::FUsdStage StageRef = Stage;	  // the wrapper converts to pxr only from a non-const reference
		const pxr::SdfLayerHandle Master = FindMasterLayer(pxr::UsdStageRefPtr{StageRef});
		return Master && Master->GetCustomLayerData().count(MarkerKey) > 0;
#else
		return false;
#endif
	}

	bool HasSun(const UE::FUsdStage& Stage)
	{
		return TheatreLevelEnvironment::CountRigLights(Stage).NumDistant > 0;
	}
}
