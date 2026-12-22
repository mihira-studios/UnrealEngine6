// Copyright Epic Games, Inc. All Rights Reserved.

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "TheatreRenderUsdChecks.h"

#if USE_USD_SDK && WITH_DEV_AUTOMATION_TESTS

#include "USDIncludesStart.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/primSpec.h"
#include "USDIncludesEnd.h"

namespace TheatreRenderUsdChecksTests
{
	FString TempDir(const TCHAR* Leaf)
	{
		const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("TheatreRender"), Leaf,
			FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		IFileManager::Get().MakeDirectory(*Dir, true);
		return Dir;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRenderClaimTest, "Theatre.Render.Editor.ClaimVersionDir",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRenderClaimTest::RunTest(const FString& Parameters)
{
	using namespace TheatreRenderUsdChecksTests;
	const FString RenderDir = FPaths::Combine(TempDir(TEXT("claim")), TEXT("sc_01"), TEXT("sh001"));   // created on demand

	FString First, Second, Error;
	TestTrue(TEXT("first claim"), TheatreRender::ClaimVersionDir(RenderDir, TEXT("aaaa"), First, Error));
	TestEqual(TEXT("first is v001"), FPaths::GetCleanFilename(First), FString(TEXT("v001")));
	TestTrue(TEXT("second claim"), TheatreRender::ClaimVersionDir(RenderDir, TEXT("bbbb"), Second, Error));
	TestEqual(TEXT("second is v002"), FPaths::GetCleanFilename(Second), FString(TEXT("v002")));

	// Junk is ignored; the max wins (a gap is not refilled: versions are never reused).
	IFileManager::Get().MakeDirectory(*FPaths::Combine(RenderDir, TEXT("v010")));
	IFileManager::Get().MakeDirectory(*FPaths::Combine(RenderDir, TEXT("vtest")));
	IFileManager::Get().MakeDirectory(*FPaths::Combine(RenderDir, TEXT(".claim-stale")));
	FString Third;
	TestTrue(TEXT("third claim"), TheatreRender::ClaimVersionDir(RenderDir, TEXT("cccc"), Third, Error));
	TestEqual(TEXT("third is v011"), FPaths::GetCleanFilename(Third), FString(TEXT("v011")));

	// No staging dir of ours is left behind on success.
	TestFalse(TEXT("claim dir renamed away"), IFileManager::Get().DirectoryExists(*FPaths::Combine(RenderDir, TEXT(".claim-cccc"))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRenderRootLayerGuardTest, "Theatre.Render.Editor.RootLayerGuard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRenderRootLayerGuardTest::RunTest(const FString& Parameters)
{
	using namespace TheatreRenderUsdChecksTests;
	const FString Path = FPaths::Combine(TempDir(TEXT("rootguard")), TEXT("sc_01_scene.usda"));
	FFileHelper::SaveStringToFile(TEXT("#usda 1.0\n(\n    defaultPrim = \"world\"\n    subLayers = [\n        @master/sc_01_master.usda@\n    ]\n)\n\ndef Scope \"world\"\n{\n}\n"), *Path);

	const pxr::SdfLayerRefPtr Layer = pxr::SdfLayer::FindOrOpen(TCHAR_TO_UTF8(*Path));
	if (!TestTrue(TEXT("layer opens"), Layer != nullptr))
	{
		return false;
	}

	bool bDiffers = true;
	FString Error;
	TestTrue(TEXT("clean layer checks"), TheatreRender::LiveLayerDiffersFromDiskBeyondSubLayers(UTF8_TO_TCHAR(Layer->GetIdentifier().c_str()), bDiffers, Error));
	TestFalse(TEXT("clean layer does not differ"), bDiffers);

	// Exactly what exit_shot does in scene view: insert the clips sublayer in memory, never saved.
	Layer->InsertSubLayerPath("sc_01_scene_clips.usda", 0);
	TestTrue(TEXT("layer is dirty"), Layer->IsDirty());
	TestTrue(TEXT("sublayer-only edit checks"), TheatreRender::LiveLayerDiffersFromDiskBeyondSubLayers(UTF8_TO_TCHAR(Layer->GetIdentifier().c_str()), bDiffers, Error));
	TestFalse(TEXT("a sublayer-only edit does NOT differ"), bDiffers);

	// A real unsaved opinion in the root: must be reported (it would not render).
	pxr::SdfPrimSpec::New(Layer->GetPseudoRoot(), "extra", pxr::SdfSpecifierDef, "Xform");
	TestTrue(TEXT("real edit checks"), TheatreRender::LiveLayerDiffersFromDiskBeyondSubLayers(UTF8_TO_TCHAR(Layer->GetIdentifier().c_str()), bDiffers, Error));
	TestTrue(TEXT("a real edit DOES differ"), bDiffers);

	Layer->Reload(/*force*/ true);   // leave nothing dirty behind
	return true;
}

#endif	  // USE_USD_SDK && WITH_DEV_AUTOMATION_TESTS
