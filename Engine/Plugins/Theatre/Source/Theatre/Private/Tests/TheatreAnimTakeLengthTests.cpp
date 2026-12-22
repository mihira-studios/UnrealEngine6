// Copyright Mihira Visual Labs Pvt Ltd.

// Fix 2026-11-13 (doc 115 section 16): an anim take's length is read from its file by ONE rule,
// querylib.get_anim_file_length (theatre_py utils/scene_data.anim_file_time_range, the rule get_scene_data uses for DCC
// anim takes). Needs the editor's Python (THEATRE_PY_API set): writes two tiny .usda files to the automation transient
// directory and reads them back. The rule's edge cases (rate scaling, time samples, unreadable files) are covered by
// theatre_py tests/test_scene_data.py.

#include "TimelineObjects/TheatreAnimTake.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreAnimTakeLengthFromFileTest,
	"Theatre.AnimTake.LengthFromFile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreAnimTakeLengthFromFileTest::RunTest(const FString&)
{
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("TheatreAnimTakeLength")));
	const FString Ranged = FPaths::Combine(Dir, TEXT("sq91_sh010_crate_anim_v001.usda"));
	const FString Static = FPaths::Combine(Dir, TEXT("static.usda"));
	const bool bWrote =
		FFileHelper::SaveStringToFile(TEXT("#usda 1.0\n(\n    startTimeCode = 1001\n    endTimeCode = 1040\n    timeCodesPerSecond = 24\n)\n\ndef \"Animation\"\n{\n}\n"), *Ranged)
		&& FFileHelper::SaveStringToFile(TEXT("#usda 1.0\n\ndef \"Animation\"\n{\n}\n"), *Static);
	if (!TestTrue(TEXT("test files written"), bWrote))
	{
		return false;
	}

	const TOptional<int32> Frames = UTheatreAnimTake::ReadAnimFileFrames(Ranged, FString());
	TestTrue(TEXT("a file with a time range has a length"), Frames.IsSet());
	TestEqual(TEXT("1001..1040 = 40 frames, both ends included (as get_scene_data's dcc_anim_takes)"), Frames.Get(-1), 40);
	TestFalse(TEXT("a file with no time range has none (the take shows 0)"), UTheatreAnimTake::ReadAnimFileFrames(Static, FString()).IsSet());
	TestFalse(TEXT("no file, no Python call"), UTheatreAnimTake::ReadAnimFileFrames(FString(), FString()).IsSet());

	IFileManager::Get().DeleteDirectory(*Dir, /*RequireExists*/ false, /*Tree*/ true);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
