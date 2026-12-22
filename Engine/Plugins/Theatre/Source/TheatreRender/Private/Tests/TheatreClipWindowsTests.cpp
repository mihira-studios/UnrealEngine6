// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "TheatreClipWindows.h"

#if USE_USD_SDK && WITH_DEV_AUTOMATION_TESTS

// Plan 61 P2.2 / P2.3 / P2.4 against fixture clips layers. Run with "Automation RunTests Theatre.Render".

namespace TheatreClipWindowsTests
{
	/** A clips layer in the exact shape update_master_clips / add_shot_clip author. */
	FString ClipsLayerText(const FString& Active, const FString& AssetPaths, const FString& Times)
	{
		return FString::Printf(TEXT(
			"#usda 1.0\n"
			"\n"
			"def \"world\" (\n"
			"    clips = {\n"
			"        dictionary set1 = {\n"
			"            double2[] active = [%s]\n"
			"            asset[] assetPaths = [%s]\n"
			"            asset manifestAssetPath = @./sc_01_scene_manifest.usda@\n"
			"            string primPath = \"/world\"\n"
			"            double2[] times = [%s]\n"
			"        }\n"
			"    }\n"
			"    clipSets = [\"set1\"]\n"
			")\n"
			"{\n"
			"}\n"), *Active, *AssetPaths, *Times);
	}

	/** Writes the fixture under the automation transient dir; returns its absolute path. */
	FString WriteFixture(const FString& Name, const FString& Text)
	{
		const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("TheatreRender"), Name));
		FFileHelper::SaveStringToFile(Text, *Path);
		return Path;
	}

	// cor sc_01_scene_clips.usda, verbatim (2026-10-01).
	const TCHAR* CorActive = TEXT("(0, 0), (361, 1), (602, 2), (843, 3), (964, 4)");
	const TCHAR* CorAssets = TEXT("@./sh001/clip/sc_01_sh001_clip.usda@, @./sh002/clip/sc_01_sh002_clip.usda@, @./sh003/clip/sc_01_sh003_clip.usda@, @./sh004/clip/sc_01_sh004_clip.usda@, @./sh005/clip/sc_01_sh005_clip.usda@");
	const TCHAR* CorTimes = TEXT("(0, 1001), (360, 1361), (361, 1001), (601, 1241), (602, 1001), (842, 1241), (843, 1001), (963, 1121), (964, 1001), (1084, 1121)");

	bool AnyErrorContains(const TArray<FString>& Errors, const TCHAR* Needle)
	{
		return Errors.ContainsByPredicate([Needle](const FString& Error) { return Error.Contains(Needle); });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreClipWindowsCorTest, "Theatre.Render.ClipWindows.CorShape",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreClipWindowsCorTest::RunTest(const FString& Parameters)
{
	using namespace TheatreClipWindowsTests;
	const FString Path = WriteFixture(TEXT("cor_scene_clips.usda"), ClipsLayerText(CorActive, CorAssets, CorTimes));

	TArray<FTheatreClipWindow> Windows;
	TArray<FString> Errors;
	if (!TestTrue(TEXT("cor clips resolve"), TheatreRender::ReadClipWindows(Path, TEXT("/world"), TEXT("set1"), Windows, Errors)))
	{
		for (const FString& Error : Errors)
		{
			AddError(Error);
		}
		return false;
	}
	TestEqual(TEXT("five windows"), Windows.Num(), 5);
	if (Windows.Num() != 5)
	{
		return false;
	}

	// P2.3 (n+1): sh001 = stage 0..360 = 361 frames (local 1001..1361); sh004 = 843..963 = 121 frames (local 1001..1121).
	TestEqual(TEXT("sh001 name"), Windows[0].ShotName, FString(TEXT("sh001")));
	TestEqual(TEXT("sh001 stage first"), Windows[0].StageRange.First, 0);
	TestEqual(TEXT("sh001 stage last"), Windows[0].StageRange.Last, 360);
	TestEqual(TEXT("sh001 local first"), Windows[0].LocalRange.First, 1001);
	TestEqual(TEXT("sh001 local last"), Windows[0].LocalRange.Last, 1361);
	TestEqual(TEXT("sh001 361 frames"), Windows[0].StageRange.Num(), 361);
	TestEqual(TEXT("sh004 stage first"), Windows[3].StageRange.First, 843);
	TestEqual(TEXT("sh004 stage last"), Windows[3].StageRange.Last, 963);
	TestEqual(TEXT("sh004 121 frames"), Windows[3].StageRange.Num(), 121);
	TestEqual(TEXT("sh004 local last"), Windows[3].LocalRange.Last, 1121);

	// Resolver sanity value only, NOT a render range: the contiguous windows' union is the scene, 0..1084 = 1085 frames.
	TestEqual(TEXT("union starts at 0"), Windows[0].StageRange.First, 0);
	TestEqual(TEXT("union ends at 1084"), Windows.Last().StageRange.Last, 1084);
	int32 Total = 0;
	for (const FTheatreClipWindow& Window : Windows)
	{
		Total += Window.StageRange.Num();
	}
	TestEqual(TEXT("union is 1085 frames"), Total, 1085);

	// Match by resolved path.
	const FString Sh003 = FPaths::Combine(FPaths::GetPath(Path), TEXT("sh003/clip/sc_01_sh003_clip.usda"));
	const FTheatreClipWindow* Found = TheatreRender::FindClipWindowByResolvedPath(Windows, Sh003);
	TestTrue(TEXT("sh003 found by resolved path"), Found != nullptr && Found->Index == 2);

	// P2.4 / V13.
	FString Error;
	FTheatreRenderFrameRange Range;
	Range.First = 361; Range.Last = 601;
	TestTrue(TEXT("[361, 601] passes"), TheatreRender::ValidateShotWindowRange(Windows, Range, Error));
	Range.First = 350; Range.Last = 370;
	TestFalse(TEXT("[350, 370] across the 361 cut refuses"), TheatreRender::ValidateShotWindowRange(Windows, Range, Error));
	TestTrue(TEXT("cross-cut error names sh001 and sh002"), Error.Contains(TEXT("sh001")) && Error.Contains(TEXT("sh002")));
	Range.First = 0; Range.Last = 359;
	TestFalse(TEXT("[0, 359] sub-range refuses"), TheatreRender::ValidateShotWindowRange(Windows, Range, Error));
	Range.First = 0; Range.Last = 1084;
	TestFalse(TEXT("[0, 1084] whole scene refuses"), TheatreRender::ValidateShotWindowRange(Windows, Range, Error));
	TestTrue(TEXT("whole-scene error names sh005"), Error.Contains(TEXT("sh005")));

	// Child re-derivation.
	FTheatreRenderManifestShot Shot;
	Shot.Name = TEXT("sh004");
	Shot.Clip.AssetPath = TEXT("./sh004/clip/sc_01_sh004_clip.usda");
	Shot.Clip.Index = 3;
	Shot.StageRange.First = 843; Shot.StageRange.Last = 963;
	Shot.LocalRange.First = 1001; Shot.LocalRange.Last = 1121;
	TestTrue(TEXT("matching manifest shot passes"), TheatreRender::CheckShotAgainstWindows(Shot, Windows, Error));
	Shot.StageRange.Last = 962;
	Shot.LocalRange.Last = 1120;
	TestFalse(TEXT("tampered range refuses"), TheatreRender::CheckShotAgainstWindows(Shot, Windows, Error));
	Shot.StageRange.Last = 963;
	Shot.LocalRange.Last = 1121;
	Shot.Clip.Index = 0;
	TestFalse(TEXT("wrong clip index refuses"), TheatreRender::CheckShotAgainstWindows(Shot, Windows, Error));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreClipWindowsReorderedTest, "Theatre.Render.ClipWindows.ReorderedAssetPaths",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreClipWindowsReorderedTest::RunTest(const FString& Parameters)
{
	using namespace TheatreClipWindowsTests;
	// assetPaths lists sh002 first, but sh001 plays first: the index comes from active, never from list position.
	const FString Path = WriteFixture(TEXT("reordered_scene_clips.usda"), ClipsLayerText(
		TEXT("(0, 1), (361, 0)"),
		TEXT("@./sh002/clip/sc_01_sh002_clip.usda@, @./sh001/clip/sc_01_sh001_clip.usda@"),
		TEXT("(0, 1001), (360, 1361), (361, 1001), (601, 1241)")));

	TArray<FTheatreClipWindow> Windows;
	TArray<FString> Errors;
	TestTrue(TEXT("reordered clips resolve"), TheatreRender::ReadClipWindows(Path, TEXT("/world"), TEXT("set1"), Windows, Errors));
	if (Windows.Num() == 2)
	{
		TestEqual(TEXT("first window is sh001"), Windows[0].ShotName, FString(TEXT("sh001")));
		TestEqual(TEXT("sh001 is assetPaths[1]"), Windows[0].Index, 1);
		TestEqual(TEXT("sh002 is assetPaths[0]"), Windows[1].Index, 0);
		TestEqual(TEXT("sh002 stage first"), Windows[1].StageRange.First, 361);
	}
	else
	{
		AddError(FString::Printf(TEXT("expected 2 windows, got %d"), Windows.Num()));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreClipWindowsRefusalsTest, "Theatre.Render.ClipWindows.Refusals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreClipWindowsRefusalsTest::RunTest(const FString& Parameters)
{
	using namespace TheatreClipWindowsTests;
	const TCHAR* TwoAssets = TEXT("@./sh001/clip/sc_01_sh001_clip.usda@, @./sh002/clip/sc_01_sh002_clip.usda@");

	struct FCase
	{
		const TCHAR* Name;
		const TCHAR* Active;
		const TCHAR* Times;
		const TCHAR* ExpectedFragment;
	};
	const FCase Cases[] =
	{
		// A 5.1 s shot: ExitShot passes the raw float, so local end 1123.4 (doc 57 §4). Refused, never rounded.
		{ TEXT("fractional shot end"), TEXT("(0, 0), (361, 1)"), TEXT("(0, 1001), (360, 1361), (361, 1001), (601, 1123.4)"), TEXT("not integral") },
		// A duplicated boundary pair.
		{ TEXT("duplicate times pair"), TEXT("(0, 0), (361, 1)"), TEXT("(0, 1001), (360, 1361), (360, 1361), (361, 1001), (601, 1241)"), TEXT("does not increase") },
		// A hole between windows.
		{ TEXT("hole between windows"), TEXT("(0, 0), (362, 1)"), TEXT("(0, 1001), (360, 1361), (362, 1001), (602, 1241)"), TEXT("contiguous") },
		// Slope != 1 (a retimed clip).
		{ TEXT("slope not 1"), TEXT("(0, 0), (361, 1)"), TEXT("(0, 1001), (360, 1300), (361, 1001), (601, 1241)"), TEXT("slope is not 1") },
		// A clip that never plays.
		{ TEXT("asset never active"), TEXT("(0, 0)"), TEXT("(0, 1001), (360, 1361)"), TEXT("never active") },
		// An index outside assetPaths.
		{ TEXT("index out of range"), TEXT("(0, 0), (361, 5)"), TEXT("(0, 1001), (360, 1361), (361, 1001), (601, 1241)"), TEXT("outside assetPaths") },
		// A window with a third pair (a retime knot inside the shot).
		{ TEXT("three pairs in a window"), TEXT("(0, 0), (361, 1)"), TEXT("(0, 1001), (100, 1101), (360, 1361), (361, 1001), (601, 1241)"), TEXT("exactly 2") },
	};

	for (const FCase& Case : Cases)
	{
		const FString Path = WriteFixture(FString::Printf(TEXT("refuse_%s.usda"), *FString(Case.Name).Replace(TEXT(" "), TEXT("_"))),
			ClipsLayerText(Case.Active, TwoAssets, Case.Times));
		TArray<FTheatreClipWindow> Windows;
		TArray<FString> Errors;
		const bool bOk = TheatreRender::ReadClipWindows(Path, TEXT("/world"), TEXT("set1"), Windows, Errors);
		TestFalse(FString::Printf(TEXT("%s refuses"), Case.Name), bOk);
		TestTrue(FString::Printf(TEXT("%s names the problem ('%s'); got: %s"), Case.Name, Case.ExpectedFragment, *FString::Join(Errors, TEXT(" | "))),
			AnyErrorContains(Errors, Case.ExpectedFragment));
		TestEqual(FString::Printf(TEXT("%s returns no windows"), Case.Name), Windows.Num(), 0);
	}

	// Missing clip set / prim.
	const FString Good = WriteFixture(TEXT("refuse_good.usda"), ClipsLayerText(CorActive, CorAssets, CorTimes));
	TArray<FTheatreClipWindow> Windows;
	TArray<FString> Errors;
	TestFalse(TEXT("unknown clip set refuses"), TheatreRender::ReadClipWindows(Good, TEXT("/world"), TEXT("set2"), Windows, Errors));
	TestTrue(TEXT("names the clip set"), AnyErrorContains(Errors, TEXT("no clip set 'set2'")));
	Errors.Reset();
	TestFalse(TEXT("unknown prim refuses"), TheatreRender::ReadClipWindows(Good, TEXT("/nope"), TEXT("set1"), Windows, Errors));
	Errors.Reset();
	TestFalse(TEXT("missing file refuses"), TheatreRender::ReadClipWindows(Good + TEXT(".missing"), TEXT("/world"), TEXT("set1"), Windows, Errors));

	// V8 rates: the cor scene root authors 24 / 24; an unauthored layer falls back to 24.
	double Tcps = 0.0, Fps = 0.0;
	FString RateError;
	TestTrue(TEXT("rates readable"), TheatreRender::ReadLayerTimeRates(Good, Tcps, Fps, RateError));
	TestEqual(TEXT("unauthored TCPS falls back to 24"), Tcps, 24.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreClipWindowsLiveCorTest, "Theatre.Render.ClipWindows.LiveCorProject",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreClipWindowsLiveCorTest::RunTest(const FString& Parameters)
{
	// The real cor sc_01 layers, read-only. Skipped (not failed) on machines without the project.
	const FString SeqDir = TEXT("C:/projects/cor/publish/sequences/sc_01");
	const FString Clips = SeqDir / TEXT("sc_01_scene_clips.usda");
	if (!FPaths::FileExists(Clips))
	{
		AddInfo(FString::Printf(TEXT("Skipped: %s not on this machine."), *Clips));
		return true;
	}

	TArray<FTheatreClipWindow> Windows;
	TArray<FString> Errors;
	TestTrue(TEXT("live cor clips resolve"), TheatreRender::ReadClipWindows(Clips, TEXT("/world"), TEXT("set1"), Windows, Errors));
	for (const FString& Error : Errors)
	{
		AddError(Error);
	}
	for (const FTheatreClipWindow& Window : Windows)
	{
		AddInfo(FString::Printf(TEXT("%s index %d stage [%d, %d] local [%d, %d] %s"), *Window.ShotName, Window.Index,
			Window.StageRange.First, Window.StageRange.Last, Window.LocalRange.First, Window.LocalRange.Last, *Window.ResolvedAssetPath));
		TestTrue(FString::Printf(TEXT("%s clip file exists"), *Window.ShotName), FPaths::FileExists(Window.ResolvedAssetPath));
	}

	double Tcps = 0.0, Fps = 0.0;
	FString RateError;
	TestTrue(TEXT("scene root rates readable"), TheatreRender::ReadLayerTimeRates(SeqDir / TEXT("sc_01_scene.usda"), Tcps, Fps, RateError));
	TestEqual(TEXT("scene root TCPS 24"), Tcps, 24.0);
	TestEqual(TEXT("scene root FPS 24"), Fps, 24.0);
	return true;
}

#endif	  // USE_USD_SDK && WITH_DEV_AUTOMATION_TESTS
