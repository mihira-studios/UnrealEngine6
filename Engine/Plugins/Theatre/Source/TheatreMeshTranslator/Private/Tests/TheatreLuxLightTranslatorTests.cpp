// Copyright Mihira Visual Labs Pvt Ltd.

// FTheatreLuxLightTranslator: a light USD makes invisible stops lighting the editor (its component's visible flag
// follows ComputeVisibility at the current time; the engine only sets bHiddenInGame, which an editor world ignores).
//
// Drives the translator the registry hands out for a light prim (FUsdSchemaTranslatorRegistry, the same lookup
// AUsdStageActor uses), against a real stage:
//   1. stock translator, invisible light  -> visible flag stays on (the reported bug: it still lights the editor).
//   2. visible / invisible / under an invisible parent / a dome (non-boundable) light -> flag follows USD.
//   3. visibility time-sampled            -> UpdateComponents at a later time code applies that time's value
//                                            (a shot-only light switched on by its shot's clip in scene view).

#include "TheatreLuxLightTranslator.h"

#if USE_USD_SDK && WITH_DEV_AUTOMATION_TESTS

#include "USDLuxLightTranslator.h"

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

#include "Components/LightComponentBase.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace TheatreLuxLightTranslatorTestsImpl
{
	const TCHAR* LightsBody =
		TEXT("def Xform \"root\"\n")
		TEXT("{\n")
		TEXT("    def SphereLight \"on\"\n")
		TEXT("    {\n")
		TEXT("    }\n")
		TEXT("    def SphereLight \"off\"\n")
		TEXT("    {\n")
		TEXT("        token visibility = \"invisible\"\n")
		TEXT("    }\n")
		TEXT("    def Scope \"hiddenrig\"\n")
		TEXT("    {\n")
		TEXT("        token visibility = \"invisible\"\n")
		TEXT("        def RectLight \"child\"\n")
		TEXT("        {\n")
		TEXT("        }\n")
		TEXT("    }\n")
		TEXT("    def DomeLight \"dome\"\n")
		TEXT("    {\n")
		TEXT("        token visibility = \"invisible\"\n")
		TEXT("    }\n")
		TEXT("    def SphereLight \"anim\"\n")
		TEXT("    {\n")
		TEXT("        token visibility.timeSamples = {\n")
		TEXT("            0: \"invisible\",\n")
		TEXT("            10: \"inherited\",\n")
		TEXT("        }\n")
		TEXT("    }\n")
		TEXT("    def SphereLight \"noshadow\" (\n")
		TEXT("        prepend apiSchemas = [\"ShadowAPI\"]\n")
		TEXT("    )\n")
		TEXT("    {\n")
		TEXT("        bool inputs:shadow:enable = 0\n")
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
		const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("TheatreLightXlatTests")));
		IFileManager::Get().MakeDirectory(*Dir, /*Tree*/ true);
		const FString Path = FPaths::Combine(Dir, FString::Printf(TEXT("lights_%s.usda"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		FString Content = TEXT("#usda 1.0\n(\n    defaultPrim = \"root\"\n    metersPerUnit = 0.01\n    upAxis = \"Z\"\n)\n\n");
		Content += LightsBody;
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

	/** Creates the components for PrimPath through the registry's translator (Theatre's when it is registered) or,
	 *  with bStock, the engine's own FUsdLuxLightTranslator. Returns the light component and the translator used. */
	ULightComponentBase* Create(FHarness& H, const TCHAR* PrimPath, bool bStock, TSharedPtr<FUsdSchemaTranslator>& OutTranslator)
	{
		const UE::FUsdTyped Typed(H.Stage.GetPrimAtPath(UE::FSdfPath(PrimPath)));
		OutTranslator = bStock
			? StaticCastSharedRef<FUsdSchemaTranslator>(MakeShared<FUsdLuxLightTranslator>(H.Ctx.ToSharedRef(), Typed))
			: FUsdSchemaTranslatorRegistry::Get().CreateTranslatorForSchema(H.Ctx.ToSharedRef(), Typed);
		return OutTranslator ? Cast<ULightComponentBase>(OutTranslator->CreateComponents()) : nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreLightXlatVisibilityTest,
	"Theatre.MeshTranslator.Functional.LightVisibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreLightXlatVisibilityTest::RunTest(const FString&)
{
	using namespace TheatreLuxLightTranslatorTestsImpl;

	FHarness H;
	if (!BuildHarness(H, *this))
	{
		H.Teardown();
		return false;
	}

	TSharedPtr<FUsdSchemaTranslator> Translator;

	// 1. The bug, on the stock translator: hidden in game only, still rendered in an editor world.
	if (ULightComponentBase* Stock = Create(H, TEXT("/root/off"), /*bStock*/ true, Translator))
	{
		TestTrue(TEXT("stock: invisible light is hidden in game"), Stock->bHiddenInGame);
		TestTrue(TEXT("stock: invisible light keeps its visible flag (still lights the editor)"), Stock->GetVisibleFlag());
	}
	else
	{
		AddError(TEXT("stock: no light created for /root/off"));
	}

	// 2. The registry's translator.
	struct FCase { const TCHAR* Path; bool bVisible; };
	for (const FCase& Case : {FCase{TEXT("/root/on"), true}, FCase{TEXT("/root/off"), false},
							  FCase{TEXT("/root/hiddenrig/child"), false}, FCase{TEXT("/root/dome"), false}})
	{
		ULightComponentBase* Light = Create(H, Case.Path, /*bStock*/ false, Translator);
		if (!TestNotNull(FString::Printf(TEXT("registry: light created for %s"), Case.Path), Light))
		{
			continue;
		}
		TestEqual(FString::Printf(TEXT("%s visible flag"), Case.Path), Light->GetVisibleFlag(), Case.bVisible);
	}

	// 3. Time-sampled visibility follows the time code UpdateComponents runs at.
	if (ULightComponentBase* Light = Create(H, TEXT("/root/anim"), /*bStock*/ false, Translator))
	{
		TestFalse(TEXT("animated visibility at t=0 -> off"), Light->GetVisibleFlag());
		H.Ctx->Time = 10.0f;
		Translator->UpdateComponents(Light);
		TestTrue(TEXT("animated visibility at t=10 -> on"), Light->GetVisibleFlag());
		H.Ctx->Time = 0.0f;
		Translator->UpdateComponents(Light);
		TestFalse(TEXT("animated visibility back at t=0 -> off"), Light->GetVisibleFlag());
	}

	// 4. Cast Shadows follows inputs:shadow:enable; unauthored casts (USD's default).
	if (ULightComponentBase* Light = Create(H, TEXT("/root/noshadow"), /*bStock*/ false, Translator))
	{
		TestFalse(TEXT("shadow:enable = 0 -> no shadows"), Light->CastShadows);
	}
	if (ULightComponentBase* Light = Create(H, TEXT("/root/on"), /*bStock*/ false, Translator))
	{
		TestTrue(TEXT("unauthored shadow:enable -> shadows"), Light->CastShadows);
	}

	H.Teardown();
	return true;
}

#endif	  // #if USE_USD_SDK && WITH_DEV_AUTOMATION_TESTS
