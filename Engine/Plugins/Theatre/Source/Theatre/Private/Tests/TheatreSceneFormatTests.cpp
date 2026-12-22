// Copyright Mihira Visual Labs Pvt Ltd.

// TheatreSceneFormat::FindSequenceMasterIndex: the "made with an older Theatre. Upgrade it?" offer reads the stamp on
// the sequence's master whatever was opened - the scene root, a shot root, or the scene root with a shot entered - and
// must pick the same master theatre_py's upgrade will (utils/scene_format.find_sequence_dir: D/master/{D}_master.usda).
// Pure: real-path lists only, no USD, no files.

#include "Usd/TheatreSceneFormat.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneFormatMasterResolutionTest,
	"Theatre.SceneFormat.MasterResolution",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneFormatMasterResolutionTest::RunTest(const FString&)
{
	// Through a TArray: braced lists then build owned FStrings (TEXT literals included) before the view is taken.
	const auto Find = [](const TArray<FString>& Paths) { return TheatreSceneFormat::FindSequenceMasterIndex(Paths); };
	const FString Seq = TEXT("C:/projects/cor/publish/sequences/sc_02");
	const FString Master = Seq + TEXT("/master/sc_02_master.usda");

	// The three stacks Theatre opens (root first, strongest first - pxr's GetLayerStack order).
	TestEqual(TEXT("scene root: [scene, master]"),
		Find({ Seq + TEXT("/sc_02_scene.usda"), Master }), 1);
	TestEqual(TEXT("shot root: [shot root, lay, take, edits, master]"),
		Find({
			Seq + TEXT("/sh002/sc_02_sh002.usda"),
			Seq + TEXT("/sh002/lay/layout/v001/sc_02_sh002_lay_v001.usda"),
			Seq + TEXT("/sh002/takes/crate/route/route_v003/sc_02_sh002_crate_route_v003.usda"),
			Seq + TEXT("/sh002/lay/layout/v001/sc_02_sh002_lay_v001_edits.usda"),
			Master }), 4);
	TestEqual(TEXT("scene root, shot entered, Shot Design: [scene, lay, edits, scene_clips, master]"),
		Find({
			Seq + TEXT("/sc_02_scene.usda"),
			Seq + TEXT("/sh002/lay/layout/v001/sc_02_sh002_lay_v001.usda"),
			Seq + TEXT("/sh002/lay/layout/v001/sc_02_sh002_lay_v001_edits.usda"),
			Seq + TEXT("/sc_02_scene_clips.usda"),
			Master }), 4);

	// Windows real paths: backslashes and any case still resolve (theatre_py's is_file() is case-insensitive there).
	TestEqual(TEXT("backslashes + mixed case"),
		Find({ TEXT("C:\\Projects\\COR\\publish\\sequences\\SC_02\\SC_02_scene.usda"),
			TEXT("C:\\Projects\\COR\\publish\\sequences\\SC_02\\Master\\sc_02_MASTER.usda") }), 1);

	// Decoys that a bare "*_master.usda" suffix match would take, stronger than the real master.
	TestEqual(TEXT("a take file named *_master.usda is not master"),
		Find({ Seq + TEXT("/sh002/takes/x/anim_v001/sc_02_sh002_x_master.usda"), Master }), 1);
	TestEqual(TEXT("a backup copy of master is not master (wrong folder)"),
		Find({ Seq + TEXT("/.theatre_backup/20261104T120000Z/sc_02_master.usda"), Master }), 1);
	TestEqual(TEXT("a file in master/ for another sequence name is not master"),
		Find({ Seq + TEXT("/master/sc_01_master.usda"), Master }), 1);
	TestEqual(TEXT("master.usda without the sequence prefix is not master"),
		Find({ Seq + TEXT("/master/_master.usda"), Seq + TEXT("/master/master.usda") }), INDEX_NONE);
	TestEqual(TEXT("an .usd master is not the layout theatre_py upgrades"),
		Find({ Seq + TEXT("/master/sc_02_master.usd") }), INDEX_NONE);

	// Anonymous / in-memory layers have no real path; no sequence at all -> no offer.
	TestEqual(TEXT("anonymous layers skipped"), Find({ FString(), FString(), Master }), 2);
	TestEqual(TEXT("only anonymous layers"), Find({ FString() }), INDEX_NONE);
	TestEqual(TEXT("empty stack"), Find(TArray<FString>()), INDEX_NONE);
	TestEqual(TEXT("a non-Theatre stage"),
		Find({ TEXT("D:/scratch/kitchen.usda"), TEXT("D:/scratch/props.usda") }), INDEX_NONE);
	TestEqual(TEXT("no sequence folder above master/"), Find({ TEXT("/master/_master.usda") }), INDEX_NONE);

	// Two sequences composed together: the strongest one's master (theatre_py find_master_layer's rule too).
	TestEqual(TEXT("two masters: the first"),
		Find({ Seq + TEXT("/sc_02_scene.usda"), Master,
			TEXT("C:/projects/cor/publish/sequences/sc_01/master/sc_01_master.usda") }), 1);

	return true;
}

// Slice A0 (lead 2026-11-11): a stamp NEWER than this build's version opens read-only with a loud notice instead of
// returning silently. Pure rule + pure path containment (what the read-only lock and the save gates key on).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneFormatClassifyTest,
	"Theatre.SceneFormat.ClassifyFormat",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneFormatClassifyTest::RunTest(const FString&)
{
	using TheatreSceneFormat::EFormatRelation;
	using TheatreSceneFormat::ClassifyFormat;

	TestTrue(TEXT("older: 1 vs 2"), ClassifyFormat(1, 2) == EFormatRelation::Older);
	TestTrue(TEXT("current: 2 vs 2"), ClassifyFormat(2, 2) == EFormatRelation::Current);
	TestTrue(TEXT("newer: 3 vs 2"), ClassifyFormat(3, 2) == EFormatRelation::Newer);
	TestTrue(TEXT("newer: far future"), ClassifyFormat(999, 2) == EFormatRelation::Newer);
	TestTrue(TEXT("unknown: INDEX_NONE (no master / non-int stamp)"), ClassifyFormat(INDEX_NONE, 2) == EFormatRelation::Unknown);
	TestTrue(TEXT("legacy 1 is older than 3 too"), ClassifyFormat(TheatreSceneFormat::LegacyVersion, 3) == EFormatRelation::Older);
	TestTrue(TEXT("this build: the live constant"),
		ClassifyFormat(TheatreSceneFormat::CurrentVersion + 1, TheatreSceneFormat::CurrentVersion) == EFormatRelation::Newer);

	const FString Master = TEXT("C:/projects/cor/publish/sequences/sc_02/master/sc_02_master.usda");
	const auto In = [&Master](const TCHAR* Path) { return TheatreSceneFormat::IsPathInSequenceOfMaster(Master, Path); };
	TestTrue(TEXT("the scene root"), In(TEXT("C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda")));
	TestTrue(TEXT("a take under a shot, backslashes + case"), In(TEXT("C:\\Projects\\COR\\publish\\sequences\\SC_02\\sh002\\takes\\x\\a.usda")));
	TestFalse(TEXT("another sequence"), In(TEXT("C:/projects/cor/publish/sequences/sc_03/sc_03_scene.usda")));
	TestFalse(TEXT("a sibling folder sharing the prefix"), In(TEXT("C:/projects/cor/publish/sequences/sc_02_old/sc_02_scene.usda")));
	TestFalse(TEXT("a published asset"), In(TEXT("T:/cor/publish/props/rock/rock.usda")));
	TestFalse(TEXT("empty path"), In(TEXT("")));

	return true;
}

#endif	  // WITH_DEV_AUTOMATION_TESTS
