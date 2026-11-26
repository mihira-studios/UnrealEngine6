// Copyright Mihira Visual Labs Pvt Ltd.

// TheatreDefaultLightRig + TheatreLevelEnvironment::SyncLevelLights, against a real scene/master layer pair:
//   1. the template's sun and sky light become "sun" (DistantLight) and "sky" (DomeLight) in master, with the marker;
//   2. they translate back (the same registry translator AUsdStageActor uses) to the same lights: intensity, colour,
//      source angle and the sun's direction; the dome, having no image, stays a captured-scene sky light;
//   3. a second call does nothing (marker), and a deleted sun is not re-added;
//   4. the level lights switch off while the rig has their kind and back on when it does not; domes are counted.
// Also: "Hide sky" hides the sky mesh and leaves the sky light alone (3d); a hidden dome reads hidden (3e); step 4 now
// deletes the template lights instead of switching them off (one sun, one sky).

#include "TheatreDefaultLightRig.h"
#include "TheatreLevelEnvironment.h"
#include "TheatreSky.h"
#include "Usd/TheatreSceneFormat.h"

#if USE_USD_SDK && WITH_DEV_AUTOMATION_TESTS

#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "Statics/TheatreStageRefreshLibrary.h"
#include "Engine/SkyLight.h"
#include "Engine/TextureCube.h"
#include "TextureCompiler.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Objects/USDInfoCache.h"
#include "Objects/USDPrimLinkCache.h"
#include "Objects/USDSchemaTranslator.h"
#include "UnrealUSDWrapper.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "USDAssetCache3.h"
#include "USDInfoCacheObject.h"
#include "USDPrimLinkCacheObject.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/SdfPrimSpec.h"
#include "UsdWrappers/UsdGeomBBoxCache.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"
#include "UsdWrappers/UsdTyped.h"
#include "USDMemory.h"
#include "Engine/Texture2D.h"
#include "TextureResource.h"

#include "USDIncludesStart.h"
#include "pxr/base/gf/matrix4d.h"
#include "pxr/base/gf/rotation.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usdGeom/imageable.h"
#include "pxr/usd/usdGeom/xformable.h"
#include "pxr/usd/usdLux/lightAPI.h"
#include "USDIncludesEnd.h"

namespace TheatreDefaultLightRigTestsImpl
{
	const TCHAR* Header = TEXT("#usda 1.0\n(\n    metersPerUnit = 1\n    upAxis = \"Y\"\n)\n\n");

	struct FHarness
	{
		UWorld* World = nullptr;
		UE::FUsdStage Stage;
		UE::FSdfLayer Master;
		UDirectionalLightComponent* Sun = nullptr;
		USkyLightComponent* Sky = nullptr;
		TStrongObjectPtr<UUsdAssetCache3> AssetCache;
		TStrongObjectPtr<UUsdInfoCache> InfoCache;
		TStrongObjectPtr<UUsdPrimLinkCache> LinkCache;

		void Teardown()
		{
			if ((bool)Stage)
			{
				UnrealUSDWrapper::EraseStageFromCache(Stage);
				Stage = UE::FUsdStage();
			}
			Master = UE::FSdfLayer();
			AssetCache.Reset();
			InfoCache.Reset();
			LinkCache.Reset();
			if (World)
			{
				World->DestroyWorld(false);
				World = nullptr;
			}
		}
	};

	bool Build(FHarness& H, FAutomationTestBase& Test)
	{
		const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("TheatreLightRigTests"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		IFileManager::Get().MakeDirectory(*Dir, /*Tree*/ true);
		const FString MasterPath = FPaths::Combine(Dir, TEXT("t_master.usda"));
		const FString ScenePath = FPaths::Combine(Dir, TEXT("t_scene.usda"));
		const FString MasterText = FString(Header)
			+ TEXT("def Scope \"world\"\n{\n    def Scope \"sq01\"\n    {\n        def \"lightrig\"\n        {\n")
			+ TEXT("            def SphereLight \"sphere1\"\n            {\n            }\n        }\n    }\n}\n");
		const FString SceneText = TEXT("#usda 1.0\n(\n    metersPerUnit = 1\n    subLayers = [@./t_master.usda@]\n    upAxis = \"Y\"\n)\n");
		if (!FFileHelper::SaveStringToFile(MasterText, *MasterPath) || !FFileHelper::SaveStringToFile(SceneText, *ScenePath))
		{
			Test.AddError(TEXT("Failed to write the fixture"));
			return false;
		}

		H.Stage = UnrealUSDWrapper::OpenStage(*ScenePath, EUsdInitialLoadSet::LoadAll, /*bUseStageCache*/ false, /*bForceReloadLayersFromDisk*/ true);
		H.Master = UE::FSdfLayer::FindOrOpen(*MasterPath);
		H.World = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/ false);
		if (!H.Stage || !H.Master || !H.World)
		{
			Test.AddError(TEXT("Failed to open the stage or create the world"));
			return false;
		}

		ADirectionalLight* SunActor = H.World->SpawnActor<ADirectionalLight>(FVector::ZeroVector, FRotator(-40.f, 30.f, 0.f));
		ASkyLight* SkyActor = H.World->SpawnActor<ASkyLight>();
		H.Sun = Cast<UDirectionalLightComponent>(SunActor->GetLightComponent());
		H.Sky = SkyActor->GetLightComponent();
		H.Sun->SetIntensity(6.f);
		H.Sun->SetLightColor(FLinearColor(1.f, 0.9f, 0.8f));
		H.Sun->LightSourceAngle = 1.5f;
		H.Sky->SetIntensity(1.3f);

		H.AssetCache.Reset(NewObject<UUsdAssetCache3>());
		H.AssetCache->AssetDirectory.Path = GetTransientPackage()->GetPathName();
		H.InfoCache.Reset(NewObject<UUsdInfoCache>(GetTransientPackage(), NAME_None, RF_Transient));
		H.LinkCache.Reset(NewObject<UUsdPrimLinkCache>(GetTransientPackage(), NAME_None, RF_Transient));
		return true;
	}

	/** Translates PrimPath with the registry's translator (what AUsdStageActor uses) and returns its light component. */
	template <typename T>
	T* Translate(FHarness& H, const TCHAR* PrimPath, TSharedPtr<FUsdSchemaTranslator>& OutTranslator)
	{
		const EUsdPurpose Purposes = EUsdPurpose::Proxy | EUsdPurpose::Render | EUsdPurpose::Guide;
		TSharedRef<FUsdSchemaTranslationContext> Ctx = MakeShared<FUsdSchemaTranslationContext>(H.Stage, *H.AssetCache);
		Ctx->Level = H.World->GetCurrentLevel();
		Ctx->ObjectFlags = RF_Transient;
		Ctx->Time = 0.0f;
		Ctx->PurposesToLoad = Purposes;
		Ctx->UsdInfoCache = &H.InfoCache->GetInner();
		Ctx->PrimLinkCache = &H.LinkCache->GetInner();
		Ctx->BBoxCache = MakeShared<UE::FUsdGeomBBoxCache>(0.0f, Purposes, /*bUseExtentsHint*/ true, /*bIgnoreVisibility*/ false);
		Ctx->UsdInfoCache->RebuildCacheForSubtrees({UE::FSdfPath::AbsoluteRootPath()}, *Ctx);

		const UE::FUsdTyped Typed(H.Stage.GetPrimAtPath(UE::FSdfPath(PrimPath)));
		OutTranslator = FUsdSchemaTranslatorRegistry::Get().CreateTranslatorForSchema(Ctx, Typed);
		return OutTranslator ? Cast<T>(OutTranslator->CreateComponents()) : nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreDefaultLightRigTest,
	"Theatre.Level.DefaultLightRig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreDefaultLightRigTest::RunTest(const FString&)
{
	using namespace TheatreDefaultLightRigTestsImpl;

	FHarness H;
	if (!Build(H, *this))
	{
		H.Teardown();
		return false;
	}
	const TArray<ULightComponentBase*> LevelLights = {H.Sun, H.Sky};
	H.Stage.SetEditTarget(H.Master);	  // Set Design: later removals/additions below edit master, like the user would

	// 1. Added to master.
	const TheatreDefaultLightRig::FResult First = TheatreDefaultLightRig::AddToMaster(H.Stage, LevelLights, TEXT("sq01"));
	TestTrue(TEXT("no error"), First.Error.IsEmpty());
	TestTrue(TEXT("sun added"), First.bAddedSun);
	TestTrue(TEXT("sky added"), First.bAddedSky);
	TestTrue(TEXT("sun is a DistantLight"), H.Stage.GetPrimAtPath(UE::FSdfPath(TEXT("/world/sq01/lightrig/sun"))).IsA(FName(TEXT("DistantLight"))));
	TestTrue(TEXT("sky is a DomeLight"), H.Stage.GetPrimAtPath(UE::FSdfPath(TEXT("/world/sq01/lightrig/sky"))).IsA(FName(TEXT("DomeLight"))));
	TestTrue(TEXT("sun authored in master"), (bool)H.Master.GetPrimAtPath(UE::FSdfPath(TEXT("/world/sq01/lightrig/sun"))));
	TestTrue(TEXT("sky authored in master"), (bool)H.Master.GetPrimAtPath(UE::FSdfPath(TEXT("/world/sq01/lightrig/sky"))));
	{
		// Other apps read a distant light's intensity as the sun's total light only when normalized (see AddToMaster).
		FScopedUsdAllocs Allocs;
		pxr::UsdStageRefPtr PxrStage{H.Stage};
		bool bNormalize = false;
		pxr::UsdLuxLightAPI(PxrStage->GetPrimAtPath(pxr::SdfPath("/world/sq01/lightrig/sun"))).GetNormalizeAttr().Get(&bNormalize);
		TestTrue(TEXT("sun is normalized"), bNormalize);
		TestTrue(TEXT("normalize authored in master"), H.Master.HasSpec(UE::FSdfPath(TEXT("/world/sq01/lightrig/sun.inputs:normalize"))));

		// Karma shows the dome as the background only with renderlightgeo on (see EnsureVisibleToCamera).
		const pxr::UsdPrim SkyPrim = PxrStage->GetPrimAtPath(pxr::SdfPath("/world/sq01/lightrig/sky"));
		const pxr::TfToken RenderLightGeo("inputs:karma:light:renderlightgeo");
		bool bVisible = false;
		SkyPrim.GetAttribute(RenderLightGeo).Get(&bVisible);
		TestTrue(TEXT("sky is visible to camera in Karma"), bVisible);
		TestTrue(TEXT("renderlightgeo authored in master"), H.Master.HasSpec(UE::FSdfPath(TEXT("/world/sq01/lightrig/sky.inputs:karma:light:renderlightgeo"))));
		TestFalse(TEXT("an authored opinion is kept"), TheatreSky::EnsureVisibleToCamera(H.Stage, TEXT("/world/sq01/lightrig/sky")));
	}
	{
		FTheatreSkyGradient Gradient;
		TestTrue(TEXT("new sky has the gradient inputs"), TheatreSky::ReadGradient(H.Stage, TEXT("/world/sq01/lightrig/sky"), 0.0, Gradient));
		TestTrue(TEXT("new sky's gradient is the default"), Gradient == FTheatreSkyGradient());
		TestTrue(TEXT("zenith input authored in master"),
			H.Master.HasSpec(UE::FSdfPath(*(FString(TEXT("/world/sq01/lightrig/sky.")) + TheatreSky::ZenithAttr))));
	}

	// 2. Round trip through the stage actor's translator.
	TSharedPtr<FUsdSchemaTranslator> Translator;
	if (UDirectionalLightComponent* Sun = Translate<UDirectionalLightComponent>(H, TEXT("/world/sq01/lightrig/sun"), Translator))
	{
		TestEqual(TEXT("sun intensity (lux)"), Sun->Intensity, 6.f, 1e-4f);
		TestEqual(TEXT("sun source angle"), Sun->LightSourceAngle, 1.5f, 1e-4f);
		TestTrue(TEXT("sun colour"), Sun->LightColor == H.Sun->LightColor);
		const FVector Expected = H.Sun->GetForwardVector();
		const FVector Actual = Sun->GetForwardVector();
		TestTrue(FString::Printf(TEXT("sun direction (expected %s, got %s)"), *Expected.ToString(), *Actual.ToString()),
			Expected.Equals(Actual, 1e-3));
	}
	else
	{
		AddError(TEXT("sun did not translate to a directional light"));
	}
	if (USkyLightComponent* Sky = Translate<USkyLightComponent>(H, TEXT("/world/sq01/lightrig/sky"), Translator))
	{
		TestEqual(TEXT("sky intensity"), Sky->Intensity, 1.3f, 1e-4f);
		TestTrue(TEXT("sky captures the scene (no image)"), Sky->SourceType == ESkyLightSourceType::SLS_CapturedScene);
	}
	else
	{
		AddError(TEXT("sky did not translate to a sky light"));
	}

	// 3. Once only.
	const TheatreDefaultLightRig::FResult Second = TheatreDefaultLightRig::AddToMaster(H.Stage, LevelLights, TEXT("sq01"));
	TestTrue(TEXT("second call: marker"), Second.bAlreadyDone);
	TestFalse(TEXT("second call adds nothing"), Second.bAddedSun || Second.bAddedSky);
	H.Stage.RemovePrim(UE::FSdfPath(TEXT("/world/sq01/lightrig/sun")));
	const TheatreDefaultLightRig::FResult Third = TheatreDefaultLightRig::AddToMaster(H.Stage, LevelLights, TEXT("sq01"));
	TestTrue(TEXT("deleted sun is not re-added"), Third.bAlreadyDone && !Third.bAddedSun);
	TestFalse(TEXT("sun stays deleted"), (bool)H.Stage.GetPrimAtPath(UE::FSdfPath(TEXT("/world/sq01/lightrig/sun"))));

	// 3b. Restore (light menu) ignores the marker: the deleted sun comes back, the existing dome is kept.
	const TheatreDefaultLightRig::FResult Restored = TheatreDefaultLightRig::AddToMaster(H.Stage, LevelLights, TEXT("sq01"), /*bIgnoreMarker*/ true);
	TestTrue(TEXT("restore re-adds the sun"), Restored.bAddedSun && !Restored.bHadSun);
	TestTrue(TEXT("restore keeps the one dome"), !Restored.bAddedSky && Restored.bHadSky);
	TestFalse(TEXT("restore does not make a second dome"), (bool)H.Stage.GetPrimAtPath(UE::FSdfPath(TEXT("/world/sq01/lightrig/sky1"))));
	H.Stage.RemovePrim(UE::FSdfPath(TEXT("/world/sq01/lightrig/sun")));

	// 3c. Sky mesh: spawned once when the level has none, then found (and given the gradient) instead.
	TestTrue(TEXT("sky mesh spawned in a level without one"), TheatreLevelEnvironment::EnsureGradientSkyMesh(H.World));
	TestFalse(TEXT("sky mesh not spawned twice"), TheatreLevelEnvironment::EnsureGradientSkyMesh(H.World));

	// 3d. Hide sky (viewport top bar): the sky mesh goes, the sky light stays. The user's own choice is put back after.
	{
		UStaticMeshComponent* SkyMesh = nullptr;
		for (TActorIterator<AStaticMeshActor> It(H.World); It && !SkyMesh; ++It)
		{
			UStaticMeshComponent* Mesh = It->GetStaticMeshComponent();
			if (Mesh && TheatreLevelEnvironment::IsTheatreSkyMaterial(Mesh->GetMaterial(0)))
			{
				SkyMesh = Mesh;
			}
		}
		TestNotNull(TEXT("sky mesh found"), SkyMesh);
		const bool bUserShowsSky = UTheatreStageRefreshLibrary::IsShowingSky();
		const bool bSkyLightOn = H.Sky->GetVisibleFlag();

		UTheatreStageRefreshLibrary::SetShowSky(false);
		TheatreLevelEnvironment::ApplySkyBackgroundVisibility(H.World);
		TestFalse(TEXT("hide sky: preference off"), UTheatreStageRefreshLibrary::IsShowingSky());
		TestTrue(TEXT("hide sky: sky mesh hidden"), SkyMesh && !SkyMesh->GetVisibleFlag());
		TestEqual(TEXT("hide sky: sky light untouched"), H.Sky->GetVisibleFlag(), bSkyLightOn);
		TestEqual(TEXT("hide sky: nothing left to change"), TheatreLevelEnvironment::ApplySkyBackgroundVisibility(H.World), 0);

		UTheatreStageRefreshLibrary::SetShowSky(true);
		TheatreLevelEnvironment::ApplySkyBackgroundVisibility(H.World);
		TestTrue(TEXT("show sky: sky mesh back"), SkyMesh && SkyMesh->GetVisibleFlag());

		UTheatreStageRefreshLibrary::SetShowSky(bUserShowsSky);
		TheatreLevelEnvironment::ApplySkyBackgroundVisibility(H.World);
	}

	// 3e. A dome hidden in USD (Outliner eye) reads as hidden, so SyncSky leaves the sky black.
	{
		const FString DomePath = TEXT("/world/sq01/lightrig/sky");
		TheatreSky::FState State;
		TestTrue(TEXT("dome state read"), TheatreSky::ReadState(H.Stage, DomePath, 0.0, State));
		TestTrue(TEXT("dome visible by default"), State.bVisible);
		FScopedUsdAllocs UsdAllocs;
		pxr::UsdStageRefPtr PxrStage{H.Stage};
		pxr::UsdGeomImageable Dome(PxrStage->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*DomePath))));
		Dome.MakeInvisible();
		TheatreSky::ReadState(H.Stage, DomePath, 0.0, State);
		TestFalse(TEXT("hidden dome reads hidden"), State.bVisible);
		Dome.MakeVisible();
		TheatreSky::ReadState(H.Stage, DomePath, 0.0, State);
		TestTrue(TEXT("shown again"), State.bVisible);
	}

	// 4. One sun, one sky: a template level light is deleted once the rig has its kind, or once the scene's lights live in
	//    USD (master's marker) - then a sun deleted from the rig stays deleted. Without the marker it stays as a fallback.
	AActor* const SunActor = H.Sun->GetOwner();
	AActor* const SkyActor = H.Sky->GetOwner();
	{
		FScopedUsdAllocs Allocs;
		pxr::SdfLayerRefPtr MasterLayer{H.Master};
		pxr::VtDictionary Data = MasterLayer->GetCustomLayerData();
		Data.erase("theatre:defaultLightRig");
		MasterLayer->SetCustomLayerData(Data);
	}
	TestFalse(TEXT("no marker"), TheatreDefaultLightRig::HasMarker(H.Stage));
	TheatreLevelEnvironment::FRigLights Rig = TheatreLevelEnvironment::SyncLevelLights(LevelLights, H.Stage);
	TestEqual(TEXT("rig: no distant after delete"), Rig.NumDistant, 0);
	TestEqual(TEXT("rig: one dome"), Rig.NumDome, 1);
	TestTrue(TEXT("no marker, no sun in the rig: the level sun stays, on"), IsValid(SunActor) && H.Sun->GetVisibleFlag());
	TestFalse(TEXT("rig has a dome: the level sky light is deleted"), IsValid(SkyActor));
	TestFalse(TEXT("HasSun: no"), TheatreDefaultLightRig::HasSun(H.Stage));

	{
		FScopedUsdAllocs Allocs;
		pxr::SdfLayerRefPtr MasterLayer{H.Master};
		pxr::VtDictionary Data = MasterLayer->GetCustomLayerData();
		Data["theatre:defaultLightRig"] = pxr::VtValue(true);
		MasterLayer->SetCustomLayerData(Data);
	}
	TestTrue(TEXT("marker back"), TheatreDefaultLightRig::HasMarker(H.Stage));
	Rig = TheatreLevelEnvironment::SyncLevelLights(LevelLights, H.Stage);
	TestFalse(TEXT("lights in USD: the level sun is deleted though the rig has none (a deleted sun stays deleted)"), IsValid(SunActor));

	H.Stage.DefinePrim(UE::FSdfPath(TEXT("/world/sq01/lightrig/key")), TEXT("DistantLight"));
	H.Stage.DefinePrim(UE::FSdfPath(TEXT("/world/sq01/lightrig/dome2")), TEXT("DomeLight"));
	Rig = TheatreLevelEnvironment::SyncLevelLights(LevelLights, H.Stage);
	TestEqual(TEXT("rig: distant of any name counts"), Rig.NumDistant, 1);
	TestEqual(TEXT("rig: two domes counted"), Rig.NumDome, 2);
	TestTrue(TEXT("HasSun: yes"), TheatreDefaultLightRig::HasSun(H.Stage));

	H.Teardown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSkyGradientTest,
	"Theatre.Level.SkyGradient",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSkyGradientTest::RunTest(const FString&)
{
	using namespace TheatreDefaultLightRigTestsImpl;

	// The gradient itself: straight up is the zenith, the horizon is the horizon, straight down is the ground.
	FTheatreSkyGradient Gradient;
	Gradient.Zenith = FLinearColor(0.f, 0.f, 1.f);
	Gradient.Horizon = FLinearColor(1.f, 1.f, 1.f);
	Gradient.Ground = FLinearColor(0.2f, 0.1f, 0.f);
	Gradient.Blend = 1.f;
	TestTrue(TEXT("up = zenith"), TheatreSky::Evaluate(Gradient, 1.f).Equals(Gradient.Zenith));
	TestTrue(TEXT("level = horizon"), TheatreSky::Evaluate(Gradient, 0.f).Equals(Gradient.Horizon));
	TestTrue(TEXT("down = ground"), TheatreSky::Evaluate(Gradient, -1.f).Equals(Gradient.Ground));
	const TArray<FLinearColor> LatLong = TheatreSky::MakeLatLong(Gradient, 64);
	TestEqual(TEXT("lat-long size"), LatLong.Num(), 64 * 32);
	TestTrue(TEXT("top row near zenith"), LatLong[0].Equals(Gradient.Zenith, 0.05f));
	TestTrue(TEXT("bottom row near ground"), LatLong.Last().Equals(Gradient.Ground, 0.05f));

	// Cube from the lat-long (what the sky light lights from).
	if (UTextureCube* Cube = TheatreSky::MakeCubeFromLatLong(LatLong, 64, 32))
	{
		FTextureCompilingManager::Get().FinishCompilation({Cube});
		// Without a renderer (-nullrhi) the texture build leaves no platform data to measure.
		if (FApp::CanEverRender())
		{
			TestTrue(TEXT("cube built"), Cube->GetSizeX() > 0);
		}
#if WITH_EDITORONLY_DATA
		TestNull(TEXT("cube has no import data (never written back as a texture path)"), Cube->AssetImportData.Get());
#endif
	}
	else
	{
		AddError(TEXT("no cube"));
	}

	// USD round trip, and the bake for other apps.
	FHarness H;
	if (!Build(H, *this))
	{
		H.Teardown();
		return false;
	}
	H.Stage.SetEditTarget(H.Master);
	const TArray<ULightComponentBase*> LevelLights = {H.Sun, H.Sky};
	TheatreDefaultLightRig::AddToMaster(H.Stage, LevelLights, TEXT("sq01"));
	const FString Dome = TheatreSky::FindRigDome(H.Stage);
	TestEqual(TEXT("rig dome found"), Dome, FString(TEXT("/world/sq01/lightrig/sky")));

	TestTrue(TEXT("write gradient"), TheatreSky::WriteGradient(H.Stage, Dome, Gradient));
	FTheatreSkyGradient Read;
	TestTrue(TEXT("read gradient"), TheatreSky::ReadGradient(H.Stage, Dome, 0.0, Read));
	TestTrue(TEXT("gradient round trip"), Read == Gradient);

	TestFalse(TEXT("no image before the bake"), TheatreSky::HasTexture(H.Stage, Dome));
	const FString Baked = TheatreSky::BakeMasterGradient(H.Stage, Dome);
	TestTrue(TEXT("baked file exists"), !Baked.IsEmpty() && FPaths::FileExists(Baked));
	TestTrue(TEXT("baked next to master"), Baked.EndsWith(TEXT("/lights/sky_gradient.exr")));
	TestTrue(TEXT("dome points at the bake"), TheatreSky::HasTexture(H.Stage, Dome));

	FLinearColor Tint = TheatreSky::ReadTint(H.Stage, Dome, 0.0);
	TestTrue(TEXT("tint = intensity x colour"), Tint.Equals(FLinearColor(1.3f, 1.3f, 1.3f), 0.01f));

	H.Teardown();
	return true;
}

namespace TheatreDefaultLightRigTestsImpl
{
	/** The engine's long-lat lookup (TextureCompressorModule.cpp LookupLongLat after TransformSideToWorldSpace). */
	FVector2D EngineLongLatUV(const FVector& UeDirection)
	{
		const FVector D(UeDirection.X, UeDirection.Z, UeDirection.Y);
		return FVector2D((1.0 + FMath::Atan2(D.X, -D.Z) / UE_DOUBLE_PI) * 0.5, FMath::Acos(FMath::Clamp(D.Y, -1.0, 1.0)) / UE_DOUBLE_PI);
	}

	/** A lat-long whose colour says which quarter of longitude (USD u, centred on 0, .25, .5, .75) a pixel is in, darker toward the bottom. */
	TheatreSky::FLatLongImage QuarterImage(int32 Width)
	{
		const FLinearColor Quarters[4] = {FLinearColor(1, 0, 0), FLinearColor(0, 1, 0), FLinearColor(0, 0, 1), FLinearColor(1, 1, 0)};
		TheatreSky::FLatLongImage Image;
		Image.Width = Width;
		Image.Height = Width / 2;
		Image.Pixels.SetNum(Image.Width * Image.Height);
		for (int32 Y = 0; Y < Image.Height; ++Y)
		{
			for (int32 X = 0; X < Image.Width; ++X)
			{
				FLinearColor Color = Quarters[((X * 4 + Image.Width / 2) / Image.Width) % 4] * (1.f - 0.5f * float(Y) / Image.Height);
				Color.A = 1.f;
				Image.Pixels[Y * Image.Width + X] = Color;
			}
		}
		return Image;
	}

	/** The colour of a quarter: which quarter u falls in. */
	int32 Quarter(double U)
	{
		return int32(FMath::Frac(U + 0.125) * 4.0) % 4;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSkyOrientationTest,
	"Theatre.Level.SkyOrientation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSkyOrientationTest::RunTest(const FString&)
{
	using namespace TheatreDefaultLightRigTestsImpl;

	// 1. UeLatLongDirection is the exact inverse of the engine's long-lat lookup.
	for (const FVector2D UV : {FVector2D(0.1, 0.3), FVector2D(0.5, 0.5), FVector2D(0.8, 0.7), FVector2D(0.33, 0.9)})
	{
		const FVector2D Back = EngineLongLatUV(TheatreSky::UeLatLongDirection(UV.X, UV.Y));
		TestTrue(FString::Printf(TEXT("engine lookup inverts (%s -> %s)"), *UV.ToString(), *Back.ToString()), Back.Equals(UV, 1e-6));
	}

	// 2. USD convention on a Y-up stage with no rotation: Unreal +Y is USD +Z (longitude 0, u 0.5), Unreal +X is USD +X
	//    (longitude pi/2, u 0.25), Unreal up is the top row. ("Identity" = an unrotated dome, not the identity matrix.)
	const FMatrix44d Identity = TheatreSky::FState().DomeFromUe;
	TestTrue(TEXT("UE +Y -> u 0.5 v 0.5"), TheatreSky::DomeUV(FVector(0, 1, 0), Identity).Equals(FVector2D(0.5, 0.5), 1e-6));
	TestTrue(TEXT("UE +X -> u 0.25"), FMath::IsNearlyEqual(TheatreSky::DomeUV(FVector(1, 0, 0), Identity).X, 0.25, 1e-6));
	TestTrue(TEXT("UE up -> v 0"), FMath::IsNearlyEqual(TheatreSky::DomeUV(FVector(0, 0, 1), Identity).Y, 0.0, 1e-6));

	// 3. Resampled for Unreal: what the engine reads for a direction is what USD shows there.
	const TheatreSky::FLatLongImage Src = QuarterImage(256);
	const TArray<FLinearColor> Unreal = TheatreSky::ResampleForUnreal(Src, Identity, 256);
	for (const FVector Direction : {FVector(1, 0, 0), FVector(0, 1, 0), FVector(-1, 0, 0), FVector(0, -1, 0), FVector(0.6, -0.3, 0.2)})
	{
		const FVector D = Direction.GetSafeNormal();
		const FVector2D EngineUV = EngineLongLatUV(D);
		const int32 X = FMath::Clamp(int32(EngineUV.X * 256), 0, 255);
		const int32 Y = FMath::Clamp(int32(EngineUV.Y * 128), 0, 127);
		const FLinearColor Expected = Src.Sample(TheatreSky::DomeUV(D, Identity));
		TestTrue(FString::Printf(TEXT("resampled pixel for %s"), *D.ToString()), Unreal[Y * 256 + X].Equals(Expected, 0.08f));
	}

	// 4. The cube the sky light lights from: its +X face centre is Unreal +X (needs a renderer to build platform data).
	if (FApp::CanEverRender())
	{
		if (UTextureCube* Cube = TheatreSky::MakeCubeFromLatLong(Unreal, 256, 128))
		{
			FTextureCompilingManager::Get().FinishCompilation({Cube});
			FTexturePlatformData* Data = Cube->GetPlatformData();
			if (TestNotNull(TEXT("cube platform data"), Data) && Data->Mips.Num() > 0 && Data->PixelFormat == PF_FloatRGBA)
			{
				const int32 Size = Data->Mips[0].SizeX;
				const FFloat16Color* Texels = static_cast<const FFloat16Color*>(Data->Mips[0].BulkData.LockReadOnly());
				// Face order +X, -X, +Y, -Y, +Z, -Z in Unreal's world (the engine's face transform).
				const FVector Faces[4] = {FVector(1, 0, 0), FVector(-1, 0, 0), FVector(0, 1, 0), FVector(0, -1, 0)};
				for (int32 Face = 0; Face < 4; ++Face)
				{
					const FFloat16Color& Texel = Texels[Face * Size * Size + (Size / 2) * Size + Size / 2];
					const FLinearColor Got(Texel.R.GetFloat(), Texel.G.GetFloat(), Texel.B.GetFloat());
					const int32 Expected = Quarter(TheatreSky::DomeUV(Faces[Face], Identity).X);
					const FLinearColor Want = Src.Sample(TheatreSky::DomeUV(Faces[Face], Identity));
					TestTrue(FString::Printf(TEXT("cube face %d shows USD quarter %d (got %s)"), Face, Expected, *Got.ToString()),
						Got.Equals(Want, 0.1f));
				}
				Data->Mips[0].BulkData.Unlock();
			}
			else
			{
				AddInfo(TEXT("cube is not uncompressed float; face check skipped"));
			}
		}
	}

	// 5. A rotated dome: 90 degrees about USD +Y turns local +Z (longitude 0) to USD +X, i.e. Unreal +X.
	FHarness H;
	if (!Build(H, *this))
	{
		H.Teardown();
		return false;
	}
	H.Stage.SetEditTarget(H.Master);
	TheatreDefaultLightRig::AddToMaster(H.Stage, {H.Sun, H.Sky}, TEXT("sq01"));
	const FString Dome = TEXT("/world/sq01/lightrig/sky");
	TheatreSky::FState State;
	TestTrue(TEXT("state"), TheatreSky::ReadState(H.Stage, Dome, 0.0, State));
	TestTrue(TEXT("new sky: no rotation"), State.DomeFromUe.Equals(TheatreSky::FState().DomeFromUe, 1e-6));
	TestTrue(TEXT("new sky: gradient mode"), State.Mode == TheatreSky::EMode::Gradient);
	{
		FScopedUsdAllocs Allocs;
		pxr::UsdStageRefPtr PxrStage{H.Stage};
		pxr::UsdGeomXformable Xformable(PxrStage->GetPrimAtPath(pxr::SdfPath("/world/sq01/lightrig/sky")));
		pxr::GfMatrix4d Rotation(1.0);
		Rotation.SetRotate(pxr::GfRotation(pxr::GfVec3d(0, 1, 0), 90.0));
		Xformable.ClearXformOpOrder();
		Xformable.AddTransformOp().Set(Rotation);
	}
	TheatreSky::ReadState(H.Stage, Dome, 0.0, State);
	TestTrue(TEXT("rotated dome: UE +X is its longitude 0"),
		FMath::IsNearlyEqual(TheatreSky::DomeUV(FVector(1, 0, 0), State.DomeFromUe).X, 0.5, 1e-4));

	// 6. HDRI: EXR written and read back, shrunk on request; mode and image round trip; other apps get the image.
	const FString HdriFile = FPaths::Combine(FPaths::GetPath(H.Master.GetRealPath()), TEXT("lights"), TEXT("test_sky.exr"));
	TestTrue(TEXT("write test HDRI"), TheatreSky::WriteExr(Src.Pixels, Src.Width, Src.Height, HdriFile));
	TheatreSky::FLatLongImage Loaded;
	TestTrue(TEXT("load HDRI"), TheatreSky::LoadLatLong(HdriFile, Loaded));
	TestTrue(TEXT("loaded size"), Loaded.Width == 256 && Loaded.Height == 128);
	TestTrue(TEXT("loaded pixels"), Loaded.Pixels[10].Equals(Src.Pixels[10], 1e-3f));
	TheatreSky::FLatLongImage Small;
	TestTrue(TEXT("load shrunk"), TheatreSky::LoadLatLong(HdriFile, Small, 128) && Small.Width == 128 && Small.Height == 64);

	TestTrue(TEXT("write HDRI"), TheatreSky::WriteHdri(H.Stage, Dome, HdriFile));
	TestTrue(TEXT("write mode"), TheatreSky::WriteMode(H.Stage, Dome, TheatreSky::EMode::Hdri));
	TheatreSky::ReadState(H.Stage, Dome, 0.0, State);
	TestTrue(TEXT("mode hdri"), State.Mode == TheatreSky::EMode::Hdri);
	TestTrue(FString::Printf(TEXT("hdri resolves (%s)"), *State.HdriFile), FPaths::IsSamePath(State.HdriFile, HdriFile));
	const FString Used = TheatreSky::UpdateMasterTexture(H.Stage, Dome);
	TestEqual(TEXT("other apps get the HDRI, relative to master"), Used, FString(TEXT("./lights/test_sky.exr")));

	TheatreSky::WriteMode(H.Stage, Dome, TheatreSky::EMode::Gradient);
	TestTrue(TEXT("back to gradient: the bake"), TheatreSky::UpdateMasterTexture(H.Stage, Dome).EndsWith(TEXT("sky_gradient.exr")));
	TheatreSky::WriteHdri(H.Stage, Dome, FString());
	TheatreSky::ReadState(H.Stage, Dome, 0.0, State);
	TestTrue(TEXT("cleared HDRI"), State.HdriFile.IsEmpty());

	H.Teardown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSyncReadOnlySkyBakeTest,
	"Theatre.Sync.ReadOnlyScene.SkyBakeWritesNothing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSyncReadOnlySkyBakeTest::RunTest(const FString&)
{
	// Opening a scene bakes the rig dome's gradient image next to master (AddToEditorScene). On a READ-ONLY sequence
	// (newer format or show sync) that file would be an untracked write into a tree the user may not change: the bake
	// must write nothing there, and must still write for a writable one.
	using namespace TheatreDefaultLightRigTestsImpl;
	FHarness H;
	if (!Build(H, *this))
	{
		H.Teardown();
		return false;
	}
	H.Stage.SetEditTarget(H.Master);
	const TArray<ULightComponentBase*> LevelLights = {H.Sun, H.Sky};
	TheatreDefaultLightRig::AddToMaster(H.Stage, LevelLights, TEXT("sq01"));
	const FString Dome = TheatreSky::FindRigDome(H.Stage);
	TestFalse(TEXT("rig dome found"), Dome.IsEmpty());

	const FString SequenceDir = FPaths::GetPath(H.Master.GetRealPath());
	const FString ImageDir = FPaths::Combine(SequenceDir, TEXT("lights"));
	TestFalse(TEXT("fixture: writable before it is marked"), TheatreSceneFormat::IsPathInReadOnlySequence(H.Master.GetRealPath()));

	TheatreSceneFormat::SetSequenceReadOnlyForTests(SequenceDir, true);
	TestTrue(TEXT("read-only now"), TheatreSceneFormat::IsPathInReadOnlySequence(H.Master.GetRealPath()));
	const FString Skipped = TheatreSky::BakeMasterGradient(H.Stage, Dome);
	TestTrue(TEXT("read-only: no bake"), Skipped.IsEmpty());
	TestFalse(TEXT("read-only: no lights/ folder written"), IFileManager::Get().DirectoryExists(*ImageDir));
	TestFalse(TEXT("read-only: dome not pointed at a file"), TheatreSky::HasTexture(H.Stage, Dome));
	TheatreSceneFormat::SetSequenceReadOnlyForTests(SequenceDir, false);

	const FString Baked = TheatreSky::BakeMasterGradient(H.Stage, Dome);
	TestTrue(TEXT("writable: baked as before"), !Baked.IsEmpty() && FPaths::FileExists(Baked));

	H.Teardown();
	return true;
}

#endif	  // USE_USD_SDK && WITH_DEV_AUTOMATION_TESTS
