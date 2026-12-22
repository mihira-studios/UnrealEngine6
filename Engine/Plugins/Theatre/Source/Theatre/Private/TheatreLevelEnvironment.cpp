// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreLevelEnvironment.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Editor.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/World.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "TheatreDefaultLightRig.h"
#include "TheatreRenderChild.h"
#include "UObject/StrongObjectPtr.h"
#include "USDStageActor.h"
#include "USDInfoCacheObject.h"
#include "Objects/USDInfoCache.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Materials/Material.h"
#include "MaterialDomain.h"
#include "Misc/ConfigCacheIni.h"
#include "Materials/MaterialExpressionCameraVectorWS.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Containers/Ticker.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "TheatreSky.h"
#if WITH_EDITOR
#include "TextureCompiler.h"
#endif
#include "UObject/Package.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace TheatreLevelEnvironment
{
	namespace
	{
		FDelegateHandle MapOpenedHandle;
		// Rooted while the module runs; a weak pointer (not a static TStrongObjectPtr) so nothing touches the object
		// system from a static destructor after it has shut down.
		TWeakObjectPtr<UMaterial> GradientSky;

		/** The HDRI sky material (see GetHdriSkyMaterial); rooted like GradientSky. */
		TWeakObjectPtr<UMaterial> HdriSky;

		/** Worlds whose sky is in time-of-day mode: the atmosphere draws the sky, the sky mesh stays hidden. */
		TSet<TWeakObjectPtr<UWorld>> WorldsInTimeOfDay;

		/** Each world's time-of-day actor (see ApplyTimeOfDay). */
		TMap<TWeakObjectPtr<UWorld>, TWeakObjectPtr<AActor>> TimeOfDayActors;

		/** Stage actors whose sun is checked against their sky on the next tick (DriveSun). */
		TSet<TWeakObjectPtr<AUsdStageActor>> PendingSunDrives;
		FTSTicker::FDelegateHandle SunTicker;

		/** What the sky light's cube is made from. Gradient mode ignores the file and the rotation (it is round). */
		struct FCubeKey
		{
			TheatreSky::EMode Mode = TheatreSky::EMode::Gradient;
			FTheatreSkyGradient Gradient;
			FString File;
			FDateTime FileTime;
			FMatrix44d DomeFromUe = FMatrix44d::Identity;

			bool operator==(const FCubeKey& Other) const
			{
				return Mode == Other.Mode && Gradient == Other.Gradient && File == Other.File && FileTime == Other.FileTime
					&& DomeFromUe.Equals(Other.DomeFromUe, 1e-6);
			}
		};

		/** The loaded HDRI (shrunk to 4K) and its sky-mesh texture, for one file at a time. Texture rooted while held. */
		struct FHdriCache
		{
			FString File;
			FDateTime FileTime;
			TSharedPtr<TheatreSky::FLatLongImage> Image;
			TWeakObjectPtr<UTexture2D> Texture;
			/** The image's sun (TheatreSky::FindSun), and the image without it that the sky light lights from. */
			TheatreSky::FSunEstimate Sun;
			TSharedPtr<TheatreSky::FLatLongImage> LightingImage;
		};
		FHdriCache Hdri;

		/** Loads File into the cache unless it is already there (same path and time stamp). False if it cannot be read. */
		bool CacheHdri(const FString& File)
		{
			const FDateTime FileTime = IFileManager::Get().GetTimeStamp(*File);
			if (Hdri.Image.IsValid() && Hdri.File == File && Hdri.FileTime == FileTime)
			{
				return true;
			}
			TSharedPtr<TheatreSky::FLatLongImage> Image = MakeShared<TheatreSky::FLatLongImage>();
			if (File.IsEmpty() || !TheatreSky::LoadLatLong(File, *Image))
			{
				return false;
			}
			UTexture2D* Texture = TheatreSky::MakeSkyTexture(*Image);
			if (!Texture)
			{
				return false;
			}
#if WITH_EDITOR
			FTextureCompilingManager::Get().FinishCompilation({Texture});
#endif
			Texture->AddToRoot();
			if (UTexture2D* Old = Hdri.Texture.Get())
			{
				Old->RemoveFromRoot();
			}
			Hdri.File = File;
			Hdri.FileTime = FileTime;
			Hdri.Image = Image;
			Hdri.Texture = Texture;
			// The rig sun takes the image's sun (DriveSun), so the sky light must not light with it a second time.
			Hdri.Sun = TheatreSky::FindSun(*Image);
			Hdri.LightingImage = Image;
			if (Hdri.Sun.bFound)
			{
				Hdri.LightingImage = MakeShared<TheatreSky::FLatLongImage>(*Image);
				TheatreSky::PaintOutSun(*Hdri.LightingImage, Hdri.Sun);
			}
			UE_LOG(LogTemp, Display, TEXT("Theatre sky: HDRI sun %s (uv %.3f, %.3f, radius %.1f deg, illuminance %.3f)."),
				Hdri.Sun.bFound ? TEXT("found") : TEXT("not found (overcast)"), Hdri.Sun.UV.X, Hdri.Sun.UV.Y, Hdri.Sun.RadiusDegrees,
				Hdri.Sun.Illuminance);
			UE_LOG(LogTemp, Display, TEXT("Theatre sky: loaded HDRI '%s' (%dx%d)."), *File, Image->Width, Image->Height);
			return true;
		}

		/**
		 * The cube the rig's sky light lights from: built from exactly what the sky shows (the gradient, or the HDRI
		 * seen through the dome's rotation - TheatreSky::ResampleForUnreal), rooted while in use. Rebuilt a moment after
		 * the input stops changing (a colour or rotation drag changes it every frame); the sky mesh follows every frame.
		 */
		TWeakObjectPtr<UTextureCube> SkyCube;
		TOptional<FCubeKey> SkyCubeKey;
		TOptional<FCubeKey> PendingCubeKey;
		double PendingCubeDeadline = 0.0;
		FTSTicker::FDelegateHandle CubeTicker;
		TArray<TWeakObjectPtr<USkyLightComponent>> CubeUsers;
		constexpr int32 GradientCubeWidth = 1024;
		constexpr int32 HdriCubeWidth = 2048;

		void ApplyCube(USkyLightComponent* Sky, UTextureCube* Cube)
		{
			if (!IsValid(Sky) || !Cube)
			{
				return;
			}
			if (Sky->SourceType != ESkyLightSourceType::SLS_SpecifiedCubemap || Sky->Cubemap != Cube || Sky->bLowerHemisphereIsBlack
				|| Sky->bRealTimeCapture || Sky->SourceCubemapAngle != 0.f)
			{
				// Lights from the sky's own image, below the horizon too. The dome's rotation is already in the cube, so
				// no cubemap angle. Not written back to USD: nothing here broadcasts a property change, and the cube
				// carries no import data.
				Sky->SourceType = ESkyLightSourceType::SLS_SpecifiedCubemap;
				Sky->bLowerHemisphereIsBlack = false;
				Sky->bRealTimeCapture = false;
				Sky->SourceCubemapAngle = 0.f;
				Sky->SetCubemap(Cube);
			}
		}

		void BuildCube(const FCubeKey& Key)
		{
			UTextureCube* Cube = nullptr;
			if (Key.Mode == TheatreSky::EMode::Hdri && CacheHdri(Key.File))
			{
				Cube = TheatreSky::MakeCubeFromLatLong(
					TheatreSky::ResampleForUnreal(*Hdri.LightingImage, Key.DomeFromUe, HdriCubeWidth), HdriCubeWidth, HdriCubeWidth / 2);
			}
			else
			{
				Cube = TheatreSky::MakeCubeFromLatLong(
					TheatreSky::MakeLatLong(Key.Gradient, GradientCubeWidth), GradientCubeWidth, GradientCubeWidth / 2);
			}
			if (!Cube)
			{
				return;
			}
#if WITH_EDITOR
			// Built before the sky light processes it; otherwise it would capture the placeholder.
			FTextureCompilingManager::Get().FinishCompilation({Cube});
#endif
			Cube->AddToRoot();
			if (UTextureCube* Old = SkyCube.Get())
			{
				Old->RemoveFromRoot();
			}
			SkyCube = Cube;
			SkyCubeKey = Key;
			for (const TWeakObjectPtr<USkyLightComponent>& User : CubeUsers)
			{
				ApplyCube(User.Get(), Cube);
			}
		}

		void RequestCube(const FCubeKey& Key)
		{
			if (!SkyCube.IsValid())
			{
				BuildCube(Key);	  // the first one at once: the scene must not start unlit
				return;
			}
			PendingCubeKey = Key;
			PendingCubeDeadline = FPlatformTime::Seconds() + 0.25;
			if (CubeTicker.IsValid())
			{
				return;
			}
			CubeTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
			{
				if (!PendingCubeKey.IsSet())
				{
					CubeTicker.Reset();
					return false;
				}
				if (FPlatformTime::Seconds() < PendingCubeDeadline)
				{
					return true;
				}
				const FCubeKey Key = PendingCubeKey.GetValue();
				PendingCubeKey.Reset();
				CubeTicker.Reset();
				BuildCube(Key);
				return false;
			}));
		}

		/** The template's DirectionalLight / SkyLight components (see GetTemplateLights). */
		TArray<TWeakObjectPtr<ULightComponentBase>> TemplateLights;

		/** Detached copies of TemplateLights (see GetTemplateLightDefaults). */
		TArray<TStrongObjectPtr<ULightComponentBase>> TemplateLightDefaults;

		/** The template sky sphere's material: it shows only the Sky Atmosphere, so it is black without one. */
		const TCHAR* AtmosphereSkyMaterialPath = TEXT("/Engine/EngineSky/M_SimpleSkyDome.M_SimpleSkyDome");
		/** The template's sky sphere mesh and scale, for EnsureGradientSkyMesh. */
		const TCHAR* SkySphereMeshPath = TEXT("/Engine/EngineSky/SM_SkySphere.SM_SkySphere");
		constexpr double SkySphereScale = 400.0;

		// Linear luminance (nits; the project uses the extended luminance range); the defaults match a clear sky under the
		// template's 6 lux sun. Parameters from the light rig's dome (TheatreSky); must match TheatreSky::Evaluate. Defaults = FTheatreSkyGradient.
		const TCHAR* GradientSkyHlsl = TEXT(
			"float3 D = -normalize(V);\n"
			"float3 Sky = lerp(Horizon.rgb, Zenith.rgb, pow(saturate(D.z), max(Blend, 0.01)));\n"
			"float3 C = D.z >= 0 ? Sky : lerp(Horizon.rgb, Ground.rgb, saturate(-D.z * 6.0));\n"
			"return C * Tint.rgb;\n");

		// The HDRI's UV for the view direction, through the dome's rotation (rows C0..C2). Must match TheatreSky::DomeUV.
		const TCHAR* HdriSkyHlsl = TEXT(
			"float3 W = -normalize(V);\n"
			"float3 L = normalize(float3(dot(C0.xyz, W), dot(C1.xyz, W), dot(C2.xyz, W)));\n"
			"float Lon = atan2(L.x, L.z);\n"
			"float Lat = asin(clamp(L.y, -1.0, 1.0));\n"
			"return float2(frac(0.5 - Lon / 6.283185307), 0.5 - Lat / 3.141592654);\n");

		void HandleMapOpened(const FString& Filename, bool bAsTemplate)
		{
			if (!bAsTemplate || !GEditor)
			{
				return;
			}
			UWorld* World = GEditor->GetEditorWorldContext().World();
			const int32 Removed = RemoveFogAtmosphereAndClouds(World);
			const int32 SkySlots = ApplyGradientSky(World);
			UE_LOG(LogTemp, Display, TEXT("Theatre: removed %d fog/atmosphere/cloud actor(s) and set the gradient sky on %d sky mesh slot(s) in template level '%s'."),
				Removed, SkySlots, *Filename);

			// The template's own lights, recorded before any stage actor spawns its USD lights into the same world.
			TemplateLights.Reset();
			TemplateLightDefaults.Reset();
			for (TActorIterator<AActor> It(World); It; ++It)
			{
				ULightComponentBase* Light = nullptr;
				if (const ADirectionalLight* Sun = Cast<ADirectionalLight>(*It))
				{
					Light = Sun->GetLightComponent();
				}
				else if (const ASkyLight* Sky = Cast<ASkyLight>(*It))
				{
					Light = Sky->GetLightComponent();
				}
				if (Light)
				{
					TemplateLights.Add(Light);
					TemplateLightDefaults.Emplace(DuplicateObject<ULightComponentBase>(Light, GetTransientPackage()));
				}
			}
		}

		void SyncForStageActor(AUsdStageActor* StageActor)
		{
			if (!IsValid(StageActor))
			{
				return;
			}
			// Only the template lights in the stage actor's own world (the editor world, or the render child's level).
			TArray<ULightComponentBase*> Lights;
			for (ULightComponentBase* Light : GetTemplateLights())
			{
				if (Light->GetWorld() == StageActor->GetWorld())
				{
					Lights.Add(Light);
				}
			}
			const FRigLights Rig = SyncLevelLights(Lights, StageActor->GetUsdStage());

			// Unreal renders one sky light; a second dome is ignored. Said once per change of count.
			static int32 LastWarnedDomes = 0;
			if (Rig.NumDome > 1 && Rig.NumDome != LastWarnedDomes)
			{
				const FString Message = FString::Printf(
					TEXT("The light rig has %d dome lights; only one sky light is used. Keep one dome (\"sky\")."), Rig.NumDome);
				UE_LOG(LogTemp, Warning, TEXT("Theatre: %s"), *Message);
				if (FSlateApplication::IsInitialized() && !TheatreRenderChild::IsRenderChild())
				{
					FNotificationInfo Info(FText::FromString(Message));
					Info.ExpireDuration = 6.f;
					FSlateNotificationManager::Get().AddNotification(Info);
				}
			}
			LastWarnedDomes = Rig.NumDome;

			// One sun too: the light menu refuses a second, but USD written elsewhere (an agent, another app) can hold two.
			static int32 LastWarnedSuns = 0;
			if (Rig.NumDistant > 1 && Rig.NumDistant != LastWarnedSuns)
			{
				const FString Message = FString::Printf(
					TEXT("The light rig has %d distant lights (suns). Keep one (\"sun\")."), Rig.NumDistant);
				UE_LOG(LogTemp, Warning, TEXT("Theatre: %s"), *Message);
				if (FSlateApplication::IsInitialized() && !TheatreRenderChild::IsRenderChild())
				{
					FNotificationInfo Info(FText::FromString(Message));
					Info.ExpireDuration = 6.f;
					FSlateNotificationManager::Get().AddNotification(Info);
				}
			}
			LastWarnedSuns = Rig.NumDistant;

			SyncSky(StageActor);
			// The sun follows the time of day or the HDRI when either changed (a light-rig change, a stage (re)load).
			ScheduleDriveSun(StageActor);
		}

		struct FStageBinding
		{
			FDelegateHandle StageChanged;
			FDelegateHandle PrimChanged;
			FDelegateHandle TimeChanged;
			FDelegateHandle StageLoaded;
		};
		TMap<TWeakObjectPtr<AUsdStageActor>, FStageBinding> StageBindings;
		FDelegateHandle ActorLoadedHandle;
		FDelegateHandle ObjectChangedHandle;

		/**
		 * The rig sun turned by hand (the viewport gizmo, the details panel). AUsdStageActor writes that to USD with its
		 * own notices blocked, so no prim change reaches SyncForStageActor: re-check the sun here, and DriveSun puts it
		 * back where the sky has it.
		 */
		void HandleObjectPropertyChanged(UObject* Object, FPropertyChangedEvent&)
		{
			const UDirectionalLightComponent* Sun = Cast<UDirectionalLightComponent>(Object);
			if (!Sun)
			{
				const AActor* Actor = Cast<AActor>(Object);
				Sun = Actor ? Cast<UDirectionalLightComponent>(Actor->GetRootComponent()) : nullptr;
			}
			if (!Sun || TheatreRenderChild::IsRenderChild())
			{
				return;
			}
			AUsdStageActor* StageActor = TheatreSky::FindStageActor(Sun->GetWorld());
			if (StageActor && StageActor->GetSourcePrimPath(Sun) == TheatreSky::FindRigSun(StageActor->GetUsdStage()))
			{
				ScheduleDriveSun(StageActor);
			}
		}

		void Unbind(AUsdStageActor* StageActor, const FStageBinding& Binding)
		{
			StageActor->OnStageChanged.Remove(Binding.StageChanged);
			StageActor->OnPrimChanged.Remove(Binding.PrimChanged);
			StageActor->OnTimeChanged.Remove(Binding.TimeChanged);
			StageActor->OnStageLoaded.Remove(Binding.StageLoaded);
		}

		void HandleStageActorLoaded(AUsdStageActor* StageActor)
		{
			if (!IsValid(StageActor))
			{
				return;
			}
			const TWeakObjectPtr<AUsdStageActor> Weak(StageActor);
			if (const FStageBinding* Existing = StageBindings.Find(Weak))
			{
				Unbind(StageActor, *Existing);
			}
			FStageBinding Binding;
			Binding.StageChanged = StageActor->OnStageChanged.AddLambda([Weak]() { SyncForStageActor(Weak.Get()); });
			Binding.PrimChanged = StageActor->OnPrimChanged.AddLambda([Weak](const FString& PrimPath, bool bResync)
			{
				// A light added, removed, re-typed or (de)activated under a lightrig, or a structural change above one.
				if (bResync || PrimPath.Contains(TEXT("/lightrig")))
				{
					SyncForStageActor(Weak.Get());
				}
			});
			// Per-shot sky values come from the clips, so they change with the frame.
			Binding.TimeChanged = StageActor->OnTimeChanged.AddLambda([Weak]() { SyncSkyIfChanged(Weak.Get()); });
			// A full (re)load sends no prim notices; the sky light exists only once it has finished.
			Binding.StageLoaded = StageActor->OnStageLoaded.AddLambda([Weak]() { SyncForStageActor(Weak.Get()); });
			StageBindings.Add(Weak, Binding);
			SyncForStageActor(StageActor);
		}
	}

	void Startup()
	{
		MapOpenedHandle = FEditorDelegates::OnMapOpened.AddStatic(&HandleMapOpened);
		ActorLoadedHandle = AUsdStageActor::OnActorLoaded.AddStatic(&HandleStageActorLoaded);
		ObjectChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddStatic(&HandleObjectPropertyChanged);
	}

	void Shutdown()
	{
		FEditorDelegates::OnMapOpened.Remove(MapOpenedHandle);
		MapOpenedHandle.Reset();
		AUsdStageActor::OnActorLoaded.Remove(ActorLoadedHandle);
		ActorLoadedHandle.Reset();
		FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(ObjectChangedHandle);
		ObjectChangedHandle.Reset();
		for (const TPair<TWeakObjectPtr<AUsdStageActor>, FStageBinding>& Pair : StageBindings)
		{
			if (AUsdStageActor* StageActor = Pair.Key.Get())
			{
				Unbind(StageActor, Pair.Value);
			}
		}
		StageBindings.Reset();
		if (SunTicker.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(SunTicker);
			SunTicker.Reset();
		}
		PendingSunDrives.Reset();
		TimeOfDayActors.Reset();
		WorldsInTimeOfDay.Reset();
		TemplateLights.Reset();
		TemplateLightDefaults.Reset();
		if (CubeTicker.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(CubeTicker);
			CubeTicker.Reset();
		}
		if (UTextureCube* Cube = SkyCube.Get())
		{
			Cube->RemoveFromRoot();
		}
		SkyCube.Reset();
		SkyCubeKey.Reset();
		PendingCubeKey.Reset();
		CubeUsers.Reset();
		if (UTexture2D* Texture = Hdri.Texture.Get())
		{
			Texture->RemoveFromRoot();
		}
		Hdri = FHdriCache();
		if (UMaterial* Material = HdriSky.Get())
		{
			Material->RemoveFromRoot();
		}
		HdriSky.Reset();
		if (UMaterial* Material = GradientSky.Get())
		{
			Material->RemoveFromRoot();
		}
		GradientSky.Reset();
	}

	int32 RemoveFogAtmosphereAndClouds(UWorld* World)
	{
		if (!World)
		{
			return 0;
		}

		TArray<AActor*> ToRemove;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			AActor* Actor = *It;
			if (Actor->IsA<ASkyAtmosphere>() || Actor->IsA<AExponentialHeightFog>() || Actor->IsA<AVolumetricCloud>())
			{
				ToRemove.Add(Actor);
			}
		}

		int32 Removed = 0;
		for (AActor* Actor : ToRemove)
		{
			// EditorDestroyActor also clears selection and layer bookkeeping; a game world (PIE) only needs DestroyActor.
			const bool bDestroyed = World->IsGameWorld()
				? World->DestroyActor(Actor)
				: World->EditorDestroyActor(Actor, /*bShouldModifyLevel*/ true);
			Removed += bDestroyed ? 1 : 0;
		}
		return Removed;
	}

	UMaterial* GetGradientSkyMaterial()
	{
		if (GradientSky.IsValid())
		{
			return GradientSky.Get();
		}

		UMaterial* NewMaterial = NewObject<UMaterial>(GetTransientPackage(), TEXT("TheatreGradientSky"), RF_Transient);
		NewMaterial->MaterialDomain = MD_Surface;
		NewMaterial->SetShadingModel(MSM_Unlit);
		NewMaterial->TwoSided = false;
		NewMaterial->bIsSky = true;

		UMaterialExpressionCameraVectorWS* CameraVector = NewObject<UMaterialExpressionCameraVectorWS>(NewMaterial);
		CameraVector->Material = NewMaterial;
		NewMaterial->GetExpressionCollection().AddExpression(CameraVector);

		UMaterialExpressionCustom* Custom = NewObject<UMaterialExpressionCustom>(NewMaterial);
		Custom->Material = NewMaterial;
		Custom->Description = TEXT("Theatre gradient sky");
		Custom->OutputType = CMOT_Float3;
		Custom->Code = GradientSkyHlsl;
		Custom->Inputs.Reset();
		FCustomInput& Input = Custom->Inputs.AddDefaulted_GetRef();
		Input.InputName = TEXT("V");
		Input.Input.Connect(0, CameraVector);

		const FTheatreSkyGradient Defaults;
		auto AddVector = [NewMaterial, Custom](const TCHAR* Name, const FLinearColor& Default)
		{
			UMaterialExpressionVectorParameter* Param = NewObject<UMaterialExpressionVectorParameter>(NewMaterial);
			Param->Material = NewMaterial;
			Param->ParameterName = Name;
			Param->DefaultValue = Default;
			NewMaterial->GetExpressionCollection().AddExpression(Param);
			FCustomInput& ParamInput = Custom->Inputs.AddDefaulted_GetRef();
			ParamInput.InputName = Name;
			ParamInput.Input.Connect(0, Param);
		};
		AddVector(TEXT("Zenith"), Defaults.Zenith);
		AddVector(TEXT("Horizon"), Defaults.Horizon);
		AddVector(TEXT("Ground"), Defaults.Ground);
		AddVector(TEXT("Tint"), FLinearColor::White);
		{
			UMaterialExpressionScalarParameter* Param = NewObject<UMaterialExpressionScalarParameter>(NewMaterial);
			Param->Material = NewMaterial;
			Param->ParameterName = TEXT("Blend");
			Param->DefaultValue = Defaults.Blend;
			NewMaterial->GetExpressionCollection().AddExpression(Param);
			FCustomInput& ParamInput = Custom->Inputs.AddDefaulted_GetRef();
			ParamInput.InputName = TEXT("Blend");
			ParamInput.Input.Connect(0, Param);
		}
		NewMaterial->GetExpressionCollection().AddExpression(Custom);

		NewMaterial->GetEditorOnlyData()->EmissiveColor.Connect(0, Custom);
		NewMaterial->PreEditChange(nullptr);
		NewMaterial->PostEditChange();

		NewMaterial->AddToRoot();
		GradientSky = NewMaterial;
		return NewMaterial;
	}

	int32 ApplyGradientSky(UWorld* World)
	{
		if (!World)
		{
			return 0;
		}
		const FSoftObjectPath AtmosphereSky(AtmosphereSkyMaterialPath);

		int32 Changed = 0;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			TInlineComponentArray<UStaticMeshComponent*> Meshes(*It);
			for (UStaticMeshComponent* Mesh : Meshes)
			{
				for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
				{
					UMaterialInterface* Current = Mesh->GetMaterial(Slot);
					const UMaterial* Base = Current ? Current->GetBaseMaterial() : nullptr;
					if (Base && FSoftObjectPath(Base) == AtmosphereSky)
					{
						Mesh->SetMaterial(Slot, GetGradientSkyMaterial());
						Mesh->CreateDynamicMaterialInstance(Slot, GetGradientSkyMaterial());
						++Changed;
					}
				}
			}
		}
		ApplySkyBackgroundVisibility(World);
		return Changed;
	}

	TArray<ULightComponentBase*> GetTemplateLightDefaults()
	{
		TArray<ULightComponentBase*> Lights;
		for (const TStrongObjectPtr<ULightComponentBase>& Light : TemplateLightDefaults)
		{
			if (Light.IsValid())
			{
				Lights.Add(Light.Get());
			}
		}
		return Lights;
	}

	TArray<ULightComponentBase*> GetTemplateLights()
	{
		TArray<ULightComponentBase*> Lights;
		for (const TWeakObjectPtr<ULightComponentBase>& Light : TemplateLights)
		{
			if (ULightComponentBase* Component = Light.Get())
			{
				Lights.Add(Component);
			}
		}
		return Lights;
	}

	FRigLights CountRigLights(const UE::FUsdStage& Stage)
	{
		FRigLights Rig;
		if (!Stage)
		{
			return Rig;
		}
		// Theatre lights live directly under /world/<scope>/lightrig (add_light, the default rig).
		const UE::FUsdPrim World = Stage.GetPrimAtPath(UE::FSdfPath(TEXT("/world")));
		if (!World)
		{
			return Rig;
		}
		for (const UE::FUsdPrim& Scope : World.GetChildren())
		{
			for (const UE::FUsdPrim& Group : Scope.GetChildren())
			{
				if (Group.GetName() != FName(TEXT("lightrig")))
				{
					continue;
				}
				for (const UE::FUsdPrim& Light : Group.GetChildren())
				{
					if (Light.IsA(FName(TEXT("DistantLight"))))
					{
						++Rig.NumDistant;
					}
					else if (Light.IsA(FName(TEXT("DomeLight"))) || Light.IsA(FName(TEXT("DomeLight_1"))))
					{
						++Rig.NumDome;
					}
				}
			}
		}
		return Rig;
	}

	FRigLights SyncLevelLights(const TArray<ULightComponentBase*>& LevelLights, const UE::FUsdStage& Stage)
	{
		const FRigLights Rig = CountRigLights(Stage);
		const bool bLightsInUsd = TheatreDefaultLightRig::HasMarker(Stage);
		for (ULightComponentBase* Light : LevelLights)
		{
			if (!IsValid(Light))
			{
				continue;
			}
			const bool bReplaced = bLightsInUsd
				|| (Light->IsA<USkyLightComponent>() ? Rig.NumDome > 0 : Light->IsA<UDirectionalLightComponent>() && Rig.NumDistant > 0);
			AActor* Owner = Light->GetOwner();
			if (bReplaced && IsValid(Owner))
			{
				// Deleted, not switched off: the scene has one sun and one sky, the ones in USD. Restore default lights
				// re-adds from GetTemplateLightDefaults. The template level is unsaved, so nothing on disk changes.
				UE_LOG(LogTemp, Display, TEXT("Theatre: deleted the level's %s (the scene's lights are in USD: %d distant, %d dome)."),
					*Owner->GetName(), Rig.NumDistant, Rig.NumDome);
				if (GEditor && Owner->IsSelected())
				{
					GEditor->SelectActor(Owner, /*bInSelected*/ false, /*bNotify*/ true);
				}
				Owner->Destroy();
			}
			else if (!bReplaced && !Light->GetVisibleFlag())
			{
				Light->SetVisibility(true, /*bPropagateToChildren*/ false);
			}
		}
		return Rig;
	}

	bool EnsureGradientSkyMesh(UWorld* World)
	{
		if (!World)
		{
			return false;
		}
		ApplyGradientSky(World);

		UMaterial* Gradient = GetGradientSkyMaterial();
		UStaticMesh* SkySphere = LoadObject<UStaticMesh>(nullptr, SkySphereMeshPath);
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			TInlineComponentArray<UStaticMeshComponent*> Meshes(*It);
			for (UStaticMeshComponent* Mesh : Meshes)
			{
				if (Mesh->GetMaterial(0) && IsTheatreSkyMaterial(Mesh->GetMaterial(0)))
				{
					return false;
				}
				if (SkySphere && Mesh->GetStaticMesh() == SkySphere)
				{
					Mesh->CreateDynamicMaterialInstance(0, Gradient);
					ApplySkyBackgroundVisibility(World);
					return false;
				}
			}
		}
		if (!SkySphere)
		{
			UE_LOG(LogTemp, Warning, TEXT("Theatre: cannot restore the sky mesh: %s did not load."), SkySphereMeshPath);
			return false;
		}

		// Like the template's: the engine sky sphere at x400 around the origin, drawn as sky, casting nothing.
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
		if (!Actor)
		{
			return false;
		}
		Actor->SetActorScale3D(FVector(SkySphereScale));
		UStaticMeshComponent* Mesh = Actor->GetStaticMeshComponent();
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetStaticMesh(SkySphere);
		Mesh->CreateDynamicMaterialInstance(0, Gradient);
		Mesh->SetCastShadow(false);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
#if WITH_EDITOR
		Actor->SetActorLabel(TEXT("SkySphere"));
#endif
		ApplySkyBackgroundVisibility(World);
		UE_LOG(LogTemp, Display, TEXT("Theatre: spawned a gradient sky mesh (none in the level)."));
		return true;
	}

	UMaterial* GetHdriSkyMaterial()
	{
		if (HdriSky.IsValid())
		{
			return HdriSky.Get();
		}

		// Same flags as the gradient sky (unlit, one-sided, Is Sky), so depth, normals and capture treat it the same.
		UMaterial* NewMaterial = NewObject<UMaterial>(GetTransientPackage(), TEXT("TheatreHdriSky"), RF_Transient);
		NewMaterial->MaterialDomain = MD_Surface;
		NewMaterial->SetShadingModel(MSM_Unlit);
		NewMaterial->TwoSided = false;
		NewMaterial->bIsSky = true;

		UMaterialExpressionCameraVectorWS* CameraVector = NewObject<UMaterialExpressionCameraVectorWS>(NewMaterial);
		CameraVector->Material = NewMaterial;
		NewMaterial->GetExpressionCollection().AddExpression(CameraVector);

		UMaterialExpressionCustom* Uv = NewObject<UMaterialExpressionCustom>(NewMaterial);
		Uv->Material = NewMaterial;
		Uv->Description = TEXT("Theatre HDRI sky UV");
		Uv->OutputType = CMOT_Float2;
		Uv->Code = HdriSkyHlsl;
		Uv->Inputs.Reset();
		FCustomInput& Input = Uv->Inputs.AddDefaulted_GetRef();
		Input.InputName = TEXT("V");
		Input.Input.Connect(0, CameraVector);
		const FLinearColor Rows[3] = {FLinearColor(1, 0, 0, 0), FLinearColor(0, 1, 0, 0), FLinearColor(0, 0, 1, 0)};
		for (int32 Row = 0; Row < 3; ++Row)
		{
			UMaterialExpressionVectorParameter* Param = NewObject<UMaterialExpressionVectorParameter>(NewMaterial);
			Param->Material = NewMaterial;
			Param->ParameterName = *FString::Printf(TEXT("C%d"), Row);
			Param->DefaultValue = Rows[Row];
			NewMaterial->GetExpressionCollection().AddExpression(Param);
			FCustomInput& RowInput = Uv->Inputs.AddDefaulted_GetRef();
			RowInput.InputName = *FString::Printf(TEXT("C%d"), Row);
			RowInput.Input.Connect(0, Param);
		}
		NewMaterial->GetExpressionCollection().AddExpression(Uv);

		// A float (linear) default, so the parameter's sampler type matches the HDR textures it will hold.
		TheatreSky::FLatLongImage OnePixel;
		OnePixel.Width = 1;
		OnePixel.Height = 1;
		OnePixel.Pixels = {FLinearColor::Black};
		UTexture2D* Default = TheatreSky::MakeSkyTexture(OnePixel);
#if WITH_EDITOR
		FTextureCompilingManager::Get().FinishCompilation({Default});
#endif
		UMaterialExpressionTextureSampleParameter2D* Image = NewObject<UMaterialExpressionTextureSampleParameter2D>(NewMaterial);
		Image->Material = NewMaterial;
		Image->ParameterName = TEXT("Image");
		Image->Texture = Default;
		Image->SamplerType = SAMPLERTYPE_LinearColor;
		Image->Coordinates.Connect(0, Uv);
		NewMaterial->GetExpressionCollection().AddExpression(Image);

		UMaterialExpressionVectorParameter* Tint = NewObject<UMaterialExpressionVectorParameter>(NewMaterial);
		Tint->Material = NewMaterial;
		Tint->ParameterName = TEXT("Tint");
		Tint->DefaultValue = FLinearColor::White;
		NewMaterial->GetExpressionCollection().AddExpression(Tint);

		UMaterialExpressionMultiply* Multiply = NewObject<UMaterialExpressionMultiply>(NewMaterial);
		Multiply->Material = NewMaterial;
		Multiply->A.Connect(0, Image);
		Multiply->B.Connect(0, Tint);
		NewMaterial->GetExpressionCollection().AddExpression(Multiply);

		NewMaterial->GetEditorOnlyData()->EmissiveColor.Connect(0, Multiply);
		NewMaterial->PreEditChange(nullptr);
		NewMaterial->PostEditChange();

		NewMaterial->AddToRoot();
		HdriSky = NewMaterial;
		return NewMaterial;
	}

	bool IsTheatreSkyMaterial(UMaterialInterface* Material)
	{
		const UMaterial* Base = Material ? Material->GetBaseMaterial() : nullptr;
		return Base && (Base == GradientSky.Get() || Base == HdriSky.Get());
	}

	int32 SetSkyMesh(UWorld* World, const TheatreSky::FState& State, UTexture2D* HdriTexture)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(Theatre::SetSkyMesh);
		if (!World)
		{
			return 0;
		}
		const bool bHdri = State.Mode == TheatreSky::EMode::Hdri && HdriTexture;
		UMaterial* Wanted = bHdri ? GetHdriSkyMaterial() : GetGradientSkyMaterial();
		int32 Updated = 0;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			TInlineComponentArray<UStaticMeshComponent*> Meshes(*It);
			for (UStaticMeshComponent* Mesh : Meshes)
			{
				for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
				{
					UMaterialInterface* Current = Mesh->GetMaterial(Slot);
					if (!IsTheatreSkyMaterial(Current))
					{
						continue;
					}
					UMaterialInstanceDynamic* Instance = Cast<UMaterialInstanceDynamic>(Current);
					if (!Instance || Instance->GetBaseMaterial() != Wanted)
					{
						Instance = Mesh->CreateDynamicMaterialInstance(Slot, Wanted);
					}
					Instance->SetVectorParameterValue(TEXT("Tint"), State.Tint);
					if (bHdri)
					{
						Instance->SetTextureParameterValue(TEXT("Image"), HdriTexture);
						for (int32 Row = 0; Row < 3; ++Row)
						{
							Instance->SetVectorParameterValue(*FString::Printf(TEXT("C%d"), Row),
								FLinearColor(State.DomeFromUe.M[Row][0], State.DomeFromUe.M[Row][1], State.DomeFromUe.M[Row][2], 0.f));
						}
					}
					else
					{
						Instance->SetVectorParameterValue(TEXT("Zenith"), State.Gradient.Zenith);
						Instance->SetVectorParameterValue(TEXT("Horizon"), State.Gradient.Horizon);
						Instance->SetVectorParameterValue(TEXT("Ground"), State.Gradient.Ground);
						Instance->SetScalarParameterValue(TEXT("Blend"), State.Gradient.Blend);
					}
					++Updated;
				}
			}
		}
		ApplySkyBackgroundVisibility(World);
		return Updated;
	}

	bool IsSkyBackgroundShown()
	{
		if (TheatreRenderChild::IsRenderChild())
		{
			return true;
		}
		bool bShow = true;
		if (GConfig)
		{
			GConfig->GetBool(TEXT("Theatre.Viewport"), TEXT("bShowSkyBackground"), bShow, GEditorPerProjectIni);
		}
		return bShow;
	}

	namespace
	{
		/** Worlds whose rig dome is hidden in USD (SyncSky), so the sky is black there - in renders too. */
		TSet<TWeakObjectPtr<UWorld>> WorldsWithHiddenDome;
	}

	int32 ApplySkyBackgroundVisibility(UWorld* World)
	{
		if (!World)
		{
			return 0;
		}
		const bool bBackground = IsSkyBackgroundShown() && !WorldsWithHiddenDome.Contains(World);
		const bool bShow = bBackground && !WorldsInTimeOfDay.Contains(World);
		int32 Changed = 0;
		// The atmosphere and clouds are the sky in time-of-day mode: drawn or not like the sky mesh, still lighting
		// (the sky light's capture keeps them).
		if (AActor* TimeOfDay = FindTimeOfDayActor(World))
		{
			if (USkyAtmosphereComponent* Atmosphere = TimeOfDay->FindComponentByClass<USkyAtmosphereComponent>())
			{
				Atmosphere->SetRenderInMainPass(bBackground);
			}
			if (UVolumetricCloudComponent* Clouds = TimeOfDay->FindComponentByClass<UVolumetricCloudComponent>())
			{
				Clouds->SetRenderInMainPass(bBackground);
			}
		}
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			TInlineComponentArray<UStaticMeshComponent*> Meshes(*It);
			for (UStaticMeshComponent* Mesh : Meshes)
			{
				bool bSky = false;
				for (int32 Slot = 0; Slot < Mesh->GetNumMaterials() && !bSky; ++Slot)
				{
					bSky = IsTheatreSkyMaterial(Mesh->GetMaterial(Slot));
				}
				// The visible flag, as for the level lights: not saved with the scene, not written to USD.
				if (bSky && Mesh->GetVisibleFlag() != bShow)
				{
					Mesh->SetVisibility(bShow);
					++Changed;
				}
			}
		}
		return Changed;
	}

	void SyncSky(AUsdStageActor* StageActor)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(Theatre::SyncSky);
		if (!IsValid(StageActor))
		{
			return;
		}
		const UE::FUsdStage& Stage = StageActor->GetUsdStage();
		const FString DomePath = TheatreSky::FindRigDome(Stage);

		// No dome: the level's sky light (back on, see SyncLevelLights) captures the default gradient as before.
		TheatreSky::FState State;
		if (!DomePath.IsEmpty())
		{
			TheatreSky::ReadState(Stage, DomePath, StageActor->GetTime(), State);
		}
		// A dome hidden in USD (Outliner eye) lights nothing (TheatreLuxLightTranslator) and shows nothing: black behind.
		if (State.bVisible)
		{
			WorldsWithHiddenDome.Remove(StageActor->GetWorld());
		}
		else
		{
			WorldsWithHiddenDome.Add(StageActor->GetWorld());
		}
		const bool bTimeOfDay = !DomePath.IsEmpty() && State.Mode == TheatreSky::EMode::TimeOfDay;
		if (bTimeOfDay)
		{
			WorldsInTimeOfDay.Add(StageActor->GetWorld());
			ApplyTimeOfDay(StageActor->GetWorld(), State.TimeOfDay);
		}
		else
		{
			// HDRI and gradient skies have no atmosphere, clouds or fog.
			WorldsInTimeOfDay.Remove(StageActor->GetWorld());
			RemoveTimeOfDay(StageActor->GetWorld());
		}
		UTexture2D* HdriTexture = nullptr;
		if (State.Mode == TheatreSky::EMode::Hdri)
		{
			if (CacheHdri(State.HdriFile))
			{
				HdriTexture = Hdri.Texture.Get();
			}
			else
			{
				// No readable image: show and light the gradient rather than nothing.
				State.Mode = TheatreSky::EMode::Gradient;
			}
		}
		SetSkyMesh(StageActor->GetWorld(), State, HdriTexture);

		if (DomePath.IsEmpty())
		{
			return;
		}
		// GetGeneratedComponent ensures when the prim is not in the stage actor's info cache yet - which is the case
		// while the stage is still loading (OnStageChanged) or just after a light is added. Ask only once it is; the
		// later translation's own change notice syncs again.
		if (!StageActor->UsdInfoCache || !StageActor->UsdInfoCache->GetInner().ContainsInfoAboutPrim(UE::FSdfPath(*DomePath)))
		{
			return;
		}
		USkyLightComponent* Sky = Cast<USkyLightComponent>(StageActor->GetGeneratedComponent(DomePath));
		if (!Sky)
		{
			return;
		}
		if (bTimeOfDay)
		{
			UseTimeOfDayLights(StageActor, Sky);
			return;
		}
		FCubeKey Key;
		Key.Mode = State.Mode;
		if (State.Mode == TheatreSky::EMode::Hdri)
		{
			Key.File = Hdri.File;
			Key.FileTime = Hdri.FileTime;
			Key.DomeFromUe = State.DomeFromUe;
		}
		else
		{
			Key.Gradient = State.Gradient;
		}

		CubeUsers.RemoveAll([](const TWeakObjectPtr<USkyLightComponent>& User) { return !User.IsValid(); });
		CubeUsers.AddUnique(Sky);
		if (SkyCube.IsValid())
		{
			ApplyCube(Sky, SkyCube.Get());	  // the current cube (the last one until a new one is built)
			if (SkyCubeKey.IsSet() && SkyCubeKey.GetValue() == Key)
			{
				return;
			}
		}
		if (!PendingCubeKey.IsSet() || !(PendingCubeKey.GetValue() == Key))
		{
			RequestCube(Key);
		}
	}

	namespace
	{
		/** What the last time-driven SyncSky applied, per stage actor. */
		struct FSkyStamp
		{
			FString DomePath;
			TheatreSky::FState State;
		};
		TMap<TWeakObjectPtr<AUsdStageActor>, FSkyStamp> LastTimeSyncedSky;

		bool SameSky(const TheatreSky::FState& A, const TheatreSky::FState& B)
		{
			return A.Mode == B.Mode && A.Gradient == B.Gradient && A.TimeOfDay == B.TimeOfDay && A.Tint == B.Tint
				&& A.HdriFile == B.HdriFile && A.DomeFromUe.Equals(B.DomeFromUe, 0.0) && A.bVisible == B.bVisible;
		}
	}

	void SyncSkyIfChanged(AUsdStageActor* StageActor)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(Theatre::SyncSkyIfChanged);
		if (!IsValid(StageActor))
		{
			return;
		}
		const UE::FUsdStage& Stage = StageActor->GetUsdStage();
		FSkyStamp Now;
		Now.DomePath = TheatreSky::FindRigDome(Stage);
		if (!Now.DomePath.IsEmpty())
		{
			TheatreSky::ReadState(Stage, Now.DomePath, StageActor->GetTime(), Now.State);
		}
		const TWeakObjectPtr<AUsdStageActor> Weak(StageActor);
		if (const FSkyStamp* Last = LastTimeSyncedSky.Find(Weak); Last && Last->DomePath == Now.DomePath && SameSky(Last->State, Now.State))
		{
			return;
		}
		for (auto It = LastTimeSyncedSky.CreateIterator(); It; ++It)
		{
			if (!It.Key().IsValid())
			{
				It.RemoveCurrent();
			}
		}
		LastTimeSyncedSky.Add(Weak, MoveTemp(Now));
		SyncSky(StageActor);
	}

	// --- Time of day ----------------------------------------------------------------------------------------------------

	namespace
	{
		const TCHAR* CloudMaterialPath = TEXT("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst.m_SimpleVolumetricCloud_Inst");
		const TCHAR* CloudCoverageParameter = TEXT("Cloud_GlobalCoverage");
		const TCHAR* CloudDensityParameter = TEXT("Cloud_GlobalDensity");

		template <typename T>
		T* AddTimeOfDayComponent(AActor* Actor, const TCHAR* Name)
		{
			T* Component = NewObject<T>(Actor, Name, RF_Transient);
			Component->SetupAttachment(Actor->GetRootComponent());
			Component->RegisterComponent();
			return Component;
		}
	}

	AActor* FindTimeOfDayActor(UWorld* World)
	{
		const TWeakObjectPtr<AActor>* Found = World ? TimeOfDayActors.Find(World) : nullptr;
		AActor* Actor = Found ? Found->Get() : nullptr;
		return IsValid(Actor) ? Actor : nullptr;
	}

	AActor* ApplyTimeOfDay(UWorld* World, const TheatreSky::FTimeOfDay& TimeOfDay)
	{
		if (!World)
		{
			return nullptr;
		}
		AActor* Actor = FindTimeOfDayActor(World);
		if (!Actor)
		{
			// One transient actor for all three, never saved and kept out of the Outliner: the scene's sky lives in USD
			// (the dome), this only shows it.
			FActorSpawnParameters Params;
			Params.ObjectFlags |= RF_Transient;
#if WITH_EDITOR
			Params.bHideFromSceneOutliner = true;
#endif
			Actor = World->SpawnActor<AActor>(Params);
			if (!Actor)
			{
				return nullptr;
			}
			USceneComponent* Root = NewObject<USceneComponent>(Actor, TEXT("Root"), RF_Transient);
			Actor->SetRootComponent(Root);
			Root->RegisterComponent();
			AddTimeOfDayComponent<USkyAtmosphereComponent>(Actor, TEXT("Atmosphere"));
			UVolumetricCloudComponent* Clouds = AddTimeOfDayComponent<UVolumetricCloudComponent>(Actor, TEXT("Clouds"));
			if (UMaterialInterface* CloudMaterial = LoadObject<UMaterialInterface>(nullptr, CloudMaterialPath))
			{
				Clouds->SetMaterial(UMaterialInstanceDynamic::Create(CloudMaterial, Clouds));
			}
			AddTimeOfDayComponent<UExponentialHeightFogComponent>(Actor, TEXT("Fog"));
#if WITH_EDITOR
			Actor->SetActorLabel(TEXT("TheatreTimeOfDay"));
#endif
			TimeOfDayActors.Add(World, Actor);
			UE_LOG(LogTemp, Display, TEXT("Theatre: time-of-day sky on (atmosphere, clouds, fog)."));
		}

		const float Haze = FMath::Clamp(TimeOfDay.Haze, 0.f, 1.f);
		const float Dust = FMath::Clamp(TimeOfDay.Dust, 0.f, 1.f);
		const float CloudAmount = FMath::Clamp(TimeOfDay.Clouds, 0.f, 1.f);
		const float FogAmount = FMath::Clamp(TimeOfDay.Fog, 0.f, 1.f);

		// Haze: more aerosol (Mie) and seen sooner; dust: warm, absorbing aerosol over sandy ground.
		if (USkyAtmosphereComponent* Atmosphere = Actor->FindComponentByClass<USkyAtmosphereComponent>())
		{
			const USkyAtmosphereComponent* Defaults = GetDefault<USkyAtmosphereComponent>();
			Atmosphere->SetMieScatteringScale(Defaults->MieScatteringScale * (1.f + 4.f * Haze + 2.f * Dust));
			Atmosphere->SetMieScattering(FMath::Lerp(Defaults->MieScattering, FLinearColor(1.f, 0.85f, 0.65f), Dust));
			Atmosphere->SetMieAbsorptionScale(Defaults->MieAbsorptionScale * (1.f + 10.f * Dust));
			Atmosphere->SetMieAbsorption(FMath::Lerp(Defaults->MieAbsorption, FLinearColor(0.25f, 0.55f, 1.f), Dust));
			Atmosphere->SetMieExponentialDistribution(Defaults->MieExponentialDistribution * (1.f + 1.25f * Haze));
			Atmosphere->SetAerialPespectiveViewDistanceScale(1.f + 9.f * FMath::Max(Haze, Dust));
			const FLinearColor Ground = FMath::Lerp(FLinearColor(Defaults->GroundAlbedo), FLinearColor(0.78f, 0.66f, 0.5f), Dust);
			Atmosphere->SetGroundAlbedo(Ground.ToFColor(/*bSRGB*/ true));
		}
		if (UVolumetricCloudComponent* Clouds = Actor->FindComponentByClass<UVolumetricCloudComponent>())
		{
			// Coverage alone jumps from no clouds to full-density ones, so the first quarter also fades the density in
			// from 0: small amounts give thin wisps rather than a step.
			Clouds->SetVisibility(CloudAmount > 0.f);
			if (UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(Clouds->GetMaterial()))
			{
				Material->SetScalarParameterValue(CloudCoverageParameter, CloudAmount);
				float BaseDensity = 0.f;
				if (Material->Parent && Material->Parent->GetScalarParameterValue(FHashedMaterialParameterInfo(CloudDensityParameter), BaseDensity))
				{
					Material->SetScalarParameterValue(CloudDensityParameter, BaseDensity * FMath::SmoothStep(0.f, 0.25f, CloudAmount));
				}
			}
		}
		// Fog takes its colour from the atmosphere's light (sky ambient + sun), not a fixed tint, so it follows the hour.
		if (UExponentialHeightFogComponent* Fog = Actor->FindComponentByClass<UExponentialHeightFogComponent>())
		{
			// The 0.002 floor fades in over the first tenth, so fog starts at nothing rather than a step.
			Fog->SetVisibility(FogAmount > 0.f);
			Fog->SetFogDensity(0.002f * FMath::SmoothStep(0.f, 0.1f, FogAmount) + 0.2f * FogAmount * FogAmount);
			Fog->SetFogHeightFalloff(0.2f);
			Fog->SetFogInscatteringColor(FLinearColor::Black);
			Fog->SetSkyAtmosphereAmbientContributionColorScale(FLinearColor::White);
			Fog->SetVolumetricFog(false); // Unreal's default height fog has none
		}
		ApplySkyBackgroundVisibility(World);
		return Actor;
	}

	void RemoveTimeOfDay(UWorld* World)
	{
		if (AActor* Actor = FindTimeOfDayActor(World))
		{
			World->DestroyActor(Actor);
			UE_LOG(LogTemp, Display, TEXT("Theatre: time-of-day sky off."));
		}
		if (World)
		{
			TimeOfDayActors.Remove(World);
		}
	}

	void UseTimeOfDayLights(AUsdStageActor* StageActor, USkyLightComponent* Sky)
	{
		// The sky light captures the atmosphere and clouds as they are drawn, every frame (time and weather move).
		CubeUsers.RemoveAll([Sky](const TWeakObjectPtr<USkyLightComponent>& User) { return !User.IsValid() || User.Get() == Sky; });
		if (IsValid(Sky) && (Sky->SourceType != ESkyLightSourceType::SLS_CapturedScene || !Sky->bRealTimeCapture || Sky->Cubemap))
		{
			// Not written back to USD, as in ApplyCube.
			Sky->SourceType = ESkyLightSourceType::SLS_CapturedScene;
			Sky->bLowerHemisphereIsBlack = true;
			Sky->SourceCubemapAngle = 0.f;
			Sky->Cubemap = nullptr;
			Sky->SetRealTimeCapture(true);
			Sky->MarkRenderStateDirty();
			Sky->SetCaptureIsDirty();
		}

		// The rig sun is the atmosphere's sun: it colours the sky and gets dimmed and reddened by it, and the clouds shade it.
		const FString SunPath = TheatreSky::FindRigSun(StageActor->GetUsdStage());
		if (SunPath.IsEmpty() || !StageActor->UsdInfoCache
			|| !StageActor->UsdInfoCache->GetInner().ContainsInfoAboutPrim(UE::FSdfPath(*SunPath)))
		{
			return;
		}
		if (UDirectionalLightComponent* Sun = Cast<UDirectionalLightComponent>(StageActor->GetGeneratedComponent(SunPath)))
		{
			if (!Sun->bAtmosphereSunLight || Sun->AtmosphereSunLightIndex != 0 || !Sun->bCastCloudShadows)
			{
				Sun->bCastCloudShadows = true;
				Sun->SetAtmosphereSunLightIndex(0);
				Sun->SetAtmosphereSunLight(true);
				Sun->MarkRenderStateDirty();
			}
		}
	}

	bool DriveSun(AUsdStageActor* StageActor)
	{
		if (!IsValid(StageActor) || TheatreRenderChild::IsRenderChild())
		{
			return false;	// a render shows the scene as saved; it never edits it
		}
		const UE::FUsdStage& Stage = StageActor->GetUsdStage();
		const FString DomePath = TheatreSky::FindRigDome(Stage);
		const FString SunPath = TheatreSky::FindRigSun(Stage);
		if (DomePath.IsEmpty() || SunPath.IsEmpty())
		{
			return false;
		}
		TheatreSky::FState State;
		if (!TheatreSky::ReadState(Stage, DomePath, StageActor->GetTime(), State))
		{
			return false;
		}

		FString Key;
		FVector Direction;
		float Intensity = 0.f;
		TOptional<FLinearColor> Color;
		if (State.Mode == TheatreSky::EMode::TimeOfDay)
		{
			Key = TheatreSky::MakeSunKey(State.TimeOfDay);
			Direction = TheatreSky::SunDirection(State.TimeOfDay);
			Intensity = TheatreSky::SunIntensityFor(State.TimeOfDay);
		}
		else if (State.Mode == TheatreSky::EMode::Hdri && CacheHdri(State.HdriFile))
		{
			Key = TheatreSky::MakeHdriSunKey(Hdri.File, Hdri.FileTime, State.DomeFromUe, State.Tint);
			Direction = TheatreSky::DirectionFromDomeUV(Hdri.Sun.UV, State.DomeFromUe);
			// The light the image's sun adds, scaled like the rest of the image (the dome's colour x intensity), so the
			// sun and the sky light keep the balance they have in the photograph.
			const FLinearColor Light = Hdri.Sun.Color * float(Hdri.Sun.Illuminance / FMath::Max(0.2126f * Hdri.Sun.Color.R
				+ 0.7152f * Hdri.Sun.Color.G + 0.0722f * Hdri.Sun.Color.B, 1e-6f)) * State.Tint;
			Intensity = FMath::Max3(Light.R, Light.G, Light.B);
			Color = Intensity > 0.f ? FLinearColor(Light.R / Intensity, Light.G / Intensity, Light.B / Intensity, 1.f) : FLinearColor::White;
		}
		else
		{
			return false;	  // a gradient sky leaves the sun to the user
		}
		// The sky controls the sun: it is rewritten when what drives it changed, and also when it was turned by hand
		// (a hand turn snaps back; Sun Turn and the dome's rotation are the ways to turn it).
		auto Aimed = [&]()
		{
			FVector Current;
			return TheatreSky::ReadSunDirection(Stage, SunPath, StageActor->GetTime(), Current)
				&& FVector::DotProduct(Current, Direction.GetSafeNormal()) > FMath::Cos(FMath::DegreesToRadians(0.05));
		};
		// A sun this cannot aim (a stronger opinion on it, e.g. a shot's own animated sun) is left alone until what drives
		// it changes - rewriting it would only notify, re-drive and rewrite every tick.
		static TMap<TWeakObjectPtr<AUsdStageActor>, FString> UnaimableKeys;
		if (const FString* Unaimable = UnaimableKeys.Find(StageActor); Unaimable && *Unaimable == Key)
		{
			return false;
		}
		if (TheatreSky::ReadSunKey(Stage, DomePath, StageActor->GetTime()) == Key && Aimed())
		{
			return false;	  // already driven by this
		}
		const bool bWritten = TheatreSky::WriteSun(Stage, SunPath, Direction, Intensity, Color.GetPtrOrNull(), DomePath, Key);
		if (bWritten && !Aimed())
		{
			UnaimableKeys.Add(StageActor, Key);
			UE_LOG(LogTemp, Warning, TEXT("Theatre: the sun %s does not take the sky's direction (a stronger opinion on its transform?); left as it is."), *SunPath);
		}
		else
		{
			UnaimableKeys.Remove(StageActor);
		}
		UE_LOG(LogTemp, Display, TEXT("Theatre: sun %s from the %s (direction %s, intensity %.3f)."), bWritten ? TEXT("set") : TEXT("NOT set"),
			State.Mode == TheatreSky::EMode::TimeOfDay ? TEXT("time of day") : TEXT("HDRI"), *Direction.ToString(), Intensity);
		return bWritten;
	}

	void ScheduleDriveSun(AUsdStageActor* StageActor)
	{
		// Not from inside a USD change notice: written on the next tick.
		if (!IsValid(StageActor) || TheatreRenderChild::IsRenderChild())
		{
			return;
		}
		PendingSunDrives.Add(StageActor);
		if (SunTicker.IsValid())
		{
			return;
		}
		SunTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
		{
			const TSet<TWeakObjectPtr<AUsdStageActor>> Pending = MoveTemp(PendingSunDrives);
			PendingSunDrives.Reset();
			SunTicker.Reset();
			for (const TWeakObjectPtr<AUsdStageActor>& StageActor : Pending)
			{
				DriveSun(StageActor.Get());
			}
			return false;
		}));
	}
}
