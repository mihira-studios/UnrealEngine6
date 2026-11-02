// Copyright Mihira Visual Labs Pvt Ltd.

// FTheatreGeomCameraTranslator: a camera's aperture (UCineCameraComponent::CurrentAperture) comes from USD 'fStop'.
//
// Drives the translator the registry hands out for a Camera prim (FUsdSchemaTranslatorRegistry, the same lookup
// AUsdStageActor uses), against a real stage, so the registration and the behaviour are both proven by execution:
//   1. fStop authored              -> CurrentAperture == fStop (the stock translator leaves the f/2.8 default).
//   2. exposure:fStop also authored -> CurrentAperture == exposure:fStop (engine behaviour, untouched).
//   3. fStop time-sampled           -> UpdateComponents at a later time code applies that time's value (scrub,
//                                      playback, the render child's SetTime).
//   4. fStop == 0 / not authored    -> CurrentAperture left alone.

#include "TheatreGeomCameraTranslator.h"

#if USE_USD_SDK && WITH_DEV_AUTOMATION_TESTS

#include "USDGeomCameraTranslator.h"

#include "Objects/USDInfoCache.h"
#include "Objects/USDPrimLinkCache.h"
#include "Objects/USDSchemaTranslator.h"
#include "UnrealUSDWrapper.h"
#include "USDAssetCache3.h"
#include "USDInfoCacheObject.h"
#include "USDPrimLinkCacheObject.h"

#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdGeomBBoxCache.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"
#include "UsdWrappers/UsdTyped.h"

#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace TheatreGeomCameraTranslatorTestsImpl
{
	const TCHAR* CamerasBody =
		TEXT("def Xform \"root\"\n")
		TEXT("{\n")
		TEXT("    def Camera \"cam_fstop\"\n")
		TEXT("    {\n")
		TEXT("        float fStop = 5.6\n")
		TEXT("    }\n")
		TEXT("    def Camera \"cam_exposure\"\n")
		TEXT("    {\n")
		TEXT("        float fStop = 5.6\n")
		TEXT("        float exposure:fStop = 4\n")
		TEXT("    }\n")
		TEXT("    def Camera \"cam_anim\"\n")
		TEXT("    {\n")
		TEXT("        float fStop.timeSamples = {\n")
		TEXT("            0: 2,\n")
		TEXT("            10: 8,\n")
		TEXT("        }\n")
		TEXT("    }\n")
		TEXT("    def Camera \"cam_zero\"\n")
		TEXT("    {\n")
		TEXT("        float fStop = 0\n")
		TEXT("    }\n")
		TEXT("    def Camera \"cam_none\"\n")
		TEXT("    {\n")
		TEXT("    }\n")
		TEXT("}\n");

	struct FHarness
	{
		UWorld* World = nullptr;
		TStrongObjectPtr<UUsdAssetCache3> AssetCache;
		TStrongObjectPtr<UUsdInfoCache> InfoCache;
		TStrongObjectPtr<UUsdPrimLinkCache> LinkCache;
		UE::FUsdStage Stage;
		TSharedPtr<FUsdSchemaTranslationContext> Ctx;

		void Teardown()
		{
			Ctx.Reset();
			if ((bool)Stage)
			{
				UnrealUSDWrapper::EraseStageFromCache(Stage);
				Stage = UE::FUsdStage();
			}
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

	bool BuildHarness(FHarness& H, FAutomationTestBase& Test)
	{
		const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("TheatreCameraXlatTests")));
		IFileManager::Get().MakeDirectory(*Dir, /*Tree*/ true);
		const FString Path = FPaths::Combine(Dir, FString::Printf(TEXT("cameras_%s.usda"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		FString Content = TEXT("#usda 1.0\n(\n    defaultPrim = \"root\"\n    metersPerUnit = 0.01\n    upAxis = \"Z\"\n)\n\n");
		Content += CamerasBody;
		if (!FFileHelper::SaveStringToFile(Content, *Path))
		{
			Test.AddError(TEXT("Failed to write the fixture"));
			return false;
		}

		H.World = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/ false);
		H.Stage = UnrealUSDWrapper::OpenStage(*Path, EUsdInitialLoadSet::LoadAll, /*bUseStageCache*/ false, /*bForceReloadLayersFromDisk*/ true);
		if (!H.World || !H.Stage)
		{
			Test.AddError(TEXT("Failed to create the test world or open the stage"));
			return false;
		}

		H.AssetCache.Reset(NewObject<UUsdAssetCache3>());
		H.AssetCache->AssetDirectory.Path = GetTransientPackage()->GetPathName();
		H.InfoCache.Reset(NewObject<UUsdInfoCache>(GetTransientPackage(), NAME_None, RF_Transient));
		H.LinkCache.Reset(NewObject<UUsdPrimLinkCache>(GetTransientPackage(), NAME_None, RF_Transient));

		const EUsdPurpose Purposes = EUsdPurpose::Proxy | EUsdPurpose::Render | EUsdPurpose::Guide;
		H.Ctx = MakeShared<FUsdSchemaTranslationContext>(H.Stage, *H.AssetCache);
		H.Ctx->Level = H.World->GetCurrentLevel();
		H.Ctx->ObjectFlags = RF_Transient;
		H.Ctx->Time = 0.0f;
		H.Ctx->PurposesToLoad = Purposes;
		H.Ctx->UsdInfoCache = &H.InfoCache->GetInner();
		H.Ctx->PrimLinkCache = &H.LinkCache->GetInner();
		H.Ctx->BBoxCache = MakeShared<UE::FUsdGeomBBoxCache>(0.0f, Purposes, /*bUseExtentsHint*/ true, /*bIgnoreVisibility*/ false);
		H.Ctx->UsdInfoCache->RebuildCacheForSubtrees({UE::FSdfPath::AbsoluteRootPath()}, *H.Ctx);
		return true;
	}

	UCineCameraComponent* CameraOf(USceneComponent* Component)
	{
		if (UCineCameraComponent* Cine = Cast<UCineCameraComponent>(Component))
		{
			return Cine;
		}
		ACineCameraActor* Actor = Component ? Cast<ACineCameraActor>(Component->GetOwner()) : nullptr;
		return Actor ? Actor->GetCineCameraComponent() : nullptr;
	}

	/** Creates the components for PrimPath through the registry's translator (Theatre's when it is registered) or,
	 *  with bStock, the engine's own FUsdGeomCameraTranslator. Returns the camera and the translator used. */
	UCineCameraComponent* Create(FHarness& H, const TCHAR* PrimPath, bool bStock, TSharedPtr<FUsdSchemaTranslator>& OutTranslator)
	{
		const UE::FUsdTyped Typed(H.Stage.GetPrimAtPath(UE::FSdfPath(PrimPath)));
		OutTranslator = bStock
			? StaticCastSharedRef<FUsdSchemaTranslator>(MakeShared<FUsdGeomCameraTranslator>(H.Ctx.ToSharedRef(), Typed))
			: FUsdSchemaTranslatorRegistry::Get().CreateTranslatorForSchema(H.Ctx.ToSharedRef(), Typed);
		return OutTranslator ? CameraOf(OutTranslator->CreateComponents()) : nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreCameraXlatApertureTest,
	"Theatre.MeshTranslator.Functional.CameraAperture",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreCameraXlatApertureTest::RunTest(const FString&)
{
	using namespace TheatreGeomCameraTranslatorTestsImpl;

	FHarness H;
	if (!BuildHarness(H, *this))
	{
		H.Teardown();
		return false;
	}
	const float DefaultAperture = GetDefault<UCineCameraComponent>()->CurrentAperture;
	AddInfo(FString::Printf(TEXT("UCineCameraComponent default aperture: f/%.2f"), DefaultAperture));
	if (FMath::IsNearlyEqual(DefaultAperture, 5.6f) || FMath::IsNearlyEqual(DefaultAperture, 4.f) || FMath::IsNearlyEqual(DefaultAperture, 8.f))
	{
		AddError(TEXT("The default aperture equals a fixture value; the test cannot tell them apart."));
	}

	TSharedPtr<FUsdSchemaTranslator> Translator;

	// The bug, on the stock translator: fStop never reaches the aperture.
	{
		UCineCameraComponent* Stock = Create(H, TEXT("/root/cam_fstop"), /*bStock*/ true, Translator);
		if (TestNotNull(TEXT("stock: camera created"), Stock))
		{
			TestEqual(TEXT("stock: fStop 5.6 leaves the default aperture (the reported reset)"), Stock->CurrentAperture, DefaultAperture);
		}
	}

	// 1. The registry's translator applies fStop.
	if (UCineCameraComponent* Cine = Create(H, TEXT("/root/cam_fstop"), /*bStock*/ false, Translator))
	{
		TestEqual(TEXT("fStop 5.6 -> aperture 5.6"), Cine->CurrentAperture, 5.6f, 1e-4f);
	}
	else
	{
		AddError(TEXT("registry: no camera created for /root/cam_fstop"));
	}

	// 2. exposure:fStop keeps priority.
	if (UCineCameraComponent* Cine = Create(H, TEXT("/root/cam_exposure"), /*bStock*/ false, Translator))
	{
		TestEqual(TEXT("exposure:fStop 4 wins over fStop 5.6"), Cine->CurrentAperture, 4.f, 1e-4f);
	}

	// 3. Time-sampled fStop follows the time code UpdateComponents runs at.
	if (UCineCameraComponent* Cine = Create(H, TEXT("/root/cam_anim"), /*bStock*/ false, Translator))
	{
		TestEqual(TEXT("animated fStop at t=0 -> 2"), Cine->CurrentAperture, 2.f, 1e-4f);
		H.Ctx->Time = 10.0f;
		Translator->UpdateComponents(Cine->GetOwner()->GetRootComponent());
		TestEqual(TEXT("animated fStop at t=10 -> 8"), Cine->CurrentAperture, 8.f, 1e-4f);
		H.Ctx->Time = 0.0f;
	}

	// 4. Nothing to apply.
	if (UCineCameraComponent* Cine = Create(H, TEXT("/root/cam_zero"), /*bStock*/ false, Translator))
	{
		TestEqual(TEXT("fStop 0 leaves the aperture"), Cine->CurrentAperture, DefaultAperture);
	}
	if (UCineCameraComponent* Cine = Create(H, TEXT("/root/cam_none"), /*bStock*/ false, Translator))
	{
		TestEqual(TEXT("no fStop leaves the aperture"), Cine->CurrentAperture, DefaultAperture);
	}

	H.Teardown();
	return true;
}

#endif	  // #if USE_USD_SDK && WITH_DEV_AUTOMATION_TESTS
