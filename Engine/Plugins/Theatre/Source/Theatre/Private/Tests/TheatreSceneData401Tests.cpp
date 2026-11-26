// Copyright Mihira Visual Labs Pvt Ltd.

// Theatre 4.0.1 scene-data fixes, the pure rules: the format-3 refusal of the uasset-walking shot tools
// (Theatre.RebuildSceneClips / Theatre.RepairShotCameras), the repeat-save guard, the uasset stamp after an upgrade
// (which differences mean "this machine's uasset holds something USD lacks") and unnamed take names ("None" read as
// empty). No UObject, no USD, no Python. theatre_py's side: tests/test_scene_data_4_0_1.py.

#include "Usd/TheatreSceneData.h"
#include "Usd/TheatreSceneDataSave.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace TheatreSceneData401Tests
{
	const TCHAR* const Cam = TEXT("/world/sq91/cameras/cam_a");
	const TCHAR* const Crate = TEXT("/world/sq91/prp/crate");
	const TCHAR* const TakeFile = TEXT("C:/p/sq91/sh010/takes/cam_a/niepce/niepce_v001/sq91_sh010_cam_a_niepce_v001.usda");
	const TCHAR* const ImportFile = TEXT("C:/p/sq91/sh010/takes/cam_a/import/import_v001/sq91_sh010_cam_a_import_v001.usda");

	FTheatreSceneDataTake Take(const TCHAR* Name, const TCHAR* Prim, const TCHAR* File, bool bActive)
	{
		FTheatreSceneDataTake Out;
		Out.Type = ETheatreSceneDataTakeType::Camera;
		Out.Name = Name;
		Out.Prim = Prim;
		Out.File = File;
		Out.bFileExists = File[0] != 0;
		Out.bActive = bActive;
		return Out;
	}

	/** sh010 as USD holds it right after a 2 -> 3 upgrade: the uasset's take + one the upgrade registered from lay. */
	TheatreSceneData::FShotModel UpgradedModel()
	{
		TheatreSceneData::FShotModel Model;
		Model.Name = TEXT("sh010");
		Model.ShotStartFrame = 1001;
		Model.FrameCount = 48;
		Model.bShotPrimsStored = true;
		Model.ShotPrims = {Cam};
		Model.ActiveCamera = Cam;
		Model.Takes.Add(Take(TEXT("Take 1"), Cam, TakeFile, false));
		Model.Takes.Add(Take(TEXT("import_v001"), Cam, ImportFile, true));	 // registered by the upgrade from lay
		return Model;
	}

	/** This machine's (stamp-less) uasset for sh010: the take it always had, not the one the upgrade found in lay. */
	TheatreSceneData::FShotSnapshot OlderUasset()
	{
		TheatreSceneData::FShotSnapshot Old;
		Old.Name = TEXT("sh010");
		Old.ShotStartFrame = 1001;
		Old.FrameCount = 48;
		Old.ShotPrims = {Cam};
		Old.ActiveCamera = Cam;
		TheatreSceneData::FTakeSnapshot& Snap = Old.Takes.AddDefaulted_GetRef();
		Snap.Type = ETheatreSceneDataTakeType::Camera;
		Snap.Name = TEXT("Take 1");
		Snap.Prim = Cam;
		Snap.File = TakeFile;
		Snap.bActive = false;
		return Old;
	}

	TArray<TheatreSceneData::FDifference> UassetOnly(const TArray<TheatreSceneData::FDifference>& All)
	{
		return All.FilterByPredicate([](const TheatreSceneData::FDifference& D) { return D.bUassetOnly; });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataUassetShotToolsTest,
	"Theatre.SceneData.Save.UassetShotTools",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataUassetShotToolsTest::RunTest(const FString&)
{
	using namespace TheatreSceneData;
	// Format 2 must be byte-identical: allowed. Unknown (no master / not an int): allowed, as before.
	TestFalse(TEXT("legacy (1): allowed"), RefusesUassetShotTool(1));
	TestFalse(TEXT("format 2: allowed"), RefusesUassetShotTool(2));
	TestFalse(TEXT("unreadable stamp: allowed"), RefusesUassetShotTool(INDEX_NONE));
	TestTrue(TEXT("format 3: refused"), RefusesUassetShotTool(3));
	TestTrue(TEXT("newer: refused"), RefusesUassetShotTool(4));

	const FString Why = UassetShotToolRefusal(TEXT("Theatre.RepairShotCameras"), TEXT("sc_02"));
	TestTrue(TEXT("names the tool"), Why.StartsWith(TEXT("Theatre.RepairShotCameras is not available on sc_02")));
	TestTrue(TEXT("names where the shots are"), Why.Contains(TEXT("this scene keeps its shots in sc_02_theatre.usda")));
	TestTrue(TEXT("says why"), Why.Contains(TEXT("could put a deleted or renamed shot back")));
	TestTrue(TEXT("says nothing changed"), Why.Contains(TEXT("Nothing was changed")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataRepeatSaveTest,
	"Theatre.SceneData.Save.RepeatSave",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataRepeatSaveTest::RunTest(const FString&)
{
	using namespace TheatreSceneData;
	const FString Request = TEXT("{\"shot\":\"sh010\",\"record\":{\"takes\":[]}}");
	TestFalse(TEXT("no save yet: saved"), IsRepeatSave(Request, 10, FString(), 0));
	TestTrue(TEXT("identical request, same frame: skipped"), IsRepeatSave(Request, 10, Request, 10));
	TestFalse(TEXT("identical request, next frame: saved"), IsRepeatSave(Request, 11, Request, 10));
	TestFalse(TEXT("another request, same frame: saved"), IsRepeatSave(TEXT("{\"shot\":\"sh020\"}"), 10, Request, 10));
	TestFalse(TEXT("compared case-sensitively (a renamed take 'a' -> 'A' is a change)"),
		IsRepeatSave(TEXT("{\"name\":\"a\"}"), 10, TEXT("{\"name\":\"A\"}"), 10));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataUpgradeStampTest,
	"Theatre.SceneData.Save.UpgradeStamp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataUpgradeStampTest::RunTest(const FString&)
{
	using namespace TheatreSceneData;
	using namespace TheatreSceneData401Tests;
	const FShotModel Model = UpgradedModel();

	// The 4.0.0 symptom: a take the upgrade registered from lay is a difference in a stamp-less package (it warned and
	// held the refresh), but the uasset holds nothing USD lacks: it may be refreshed and stamped.
	{
		TMap<FString, FString> NoStamps;
		NoStamps.Add(TEXT("sh010"), FString());
		const TArray<FDifference> Reported = DifferencesToReport(DiffShots({Model}, {OlderUasset()}), FString(), NoStamps, TEXT("rev-1"));
		TestEqual(TEXT("one difference: the take only USD has"), Reported.Num(), 1);
		TestFalse(TEXT("it is not uasset-only"), Reported.Num() == 1 && Reported[0].bUassetOnly);
		TestTrue(TEXT("the uassets may be stamped"), MayStampUassetsAfterUpgrade(UassetOnly(Reported)));
		// Once stamped with the sidecar revision the same difference is never reported again.
		TMap<FString, FString> Stamped;
		Stamped.Add(TEXT("sh010"), TEXT("rev-1"));
		TestEqual(TEXT("stamped: nothing reported"),
			DifferencesToReport(DiffShots({Model}, {OlderUasset()}), TEXT("rev-1"), Stamped, TEXT("rev-1")).Num(), 0);
	}
	// What the uasset holds and USD lacks keeps it unstamped (left for "Import from older Theatre").
	{
		FShotSnapshot Old = OlderUasset();
		FTakeSnapshot& Refused = Old.Takes.AddDefaulted_GetRef();	 // e.g. a take the upgrade refused
		Refused.Type = ETheatreSceneDataTakeType::Camera;
		Refused.Name = TEXT("Phone");
		Refused.Prim = Cam;
		Refused.File = TEXT("C:/elsewhere/phone.usda");
		const TArray<FDifference> Only = UassetOnly(DiffShots({Model}, {Old}));
		TestEqual(TEXT("a take only the uasset has"), Only.Num(), 1);
		TestFalse(TEXT("not stamped"), MayStampUassetsAfterUpgrade(Only));
	}
	{
		FShotSnapshot Extra;
		Extra.Name = TEXT("sh030");
		TestEqual(TEXT("a shot only the uasset has"), UassetOnly(DiffShots({Model}, {OlderUasset(), Extra})).Num(), 1);
	}
	{
		FShotSnapshot Old = OlderUasset();
		Old.ShotPrims = {Cam, Crate};
		TestEqual(TEXT("ShotPrims only the uasset has"), UassetOnly(DiffShots({Model}, {Old})).Num(), 1);
		FShotModel More = Model;
		More.ShotPrims = {Cam, Crate};
		TestEqual(TEXT("ShotPrims only USD has: not uasset-only"), UassetOnly(DiffShots({More}, {OlderUasset()})).Num(), 0);
	}
	{
		FShotSnapshot Old = OlderUasset();
		Old.ActiveCamera = TEXT("/world/sq91/cameras/cam_b");
		Old.Takes[0].bActive = true;
		TestEqual(TEXT("values USD decides (camera, active state) are not uasset-only"), UassetOnly(DiffShots({Model}, {Old})).Num(), 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataTakeNamesTest,
	"Theatre.SceneData.TakeNames",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataTakeNamesTest::RunTest(const FString&)
{
	using namespace TheatreSceneData;
	using namespace TheatreSceneData401Tests;
	TestEqual(TEXT("\"None\" reads as empty"), TakeNameFromStored(TEXT("None")), FString());
	TestEqual(TEXT("any case (FName's None)"), TakeNameFromStored(TEXT("none")), FString());
	TestEqual(TEXT("empty stays empty"), TakeNameFromStored(FString()), FString());
	TestEqual(TEXT("a name is kept"), TakeNameFromStored(TEXT("Take 1")), FString(TEXT("Take 1")));
	TestEqual(TEXT("only the whole word"), TakeNameFromStored(TEXT("Nonesuch")), FString(TEXT("Nonesuch")));

	// get_scene_data reports the stored "None": parsed as empty.
	const TCHAR* const Json = TEXT(R"JSON({
		"sequence": "sq91", "sequence_dir": "C:/p/sq91", "scene_format": 3, "writable": true, "registry_source": "sidecar",
		"sidecar": {"file": "./sq91_theatre.usda", "version": 1, "revision": "rev-1", "source": "uassets"},
		"start_frame": 0, "end_frame": 47, "shot_list_source": "clips",
		"shots": [{"name": "sh010", "window": [0, 47], "start_frame": 0, "shot_start_frame": 1001, "shot_end_frame": 1048,
			"duration_frames": 47, "fps": 24.0, "active_take_files": [], "shot_prims": null, "active_camera": null,
			"takes": [{"id": "11111111-2222-3333-4444-555555555555", "type": "camera", "name": "None",
				"prim": "/world/sq91/cameras/cam_a", "file": null, "sections": [], "active": false, "file_exists": false}],
			"unregistered_active": [], "found_on_disk": [], "dismissed": []}],
		"problems": []
	})JSON");
	TSharedPtr<FJsonObject> Root;
	FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Json), Root);
	FSceneData Data;
	FString Error;
	if (!TestTrue(TEXT("parsed"), Root.IsValid() && ParseSceneData(*Root, Data, Error)))
	{
		AddError(Error);
		return false;
	}
	TestTrue(TEXT("the stored \"None\" is parsed as an empty name"),
		Data.Shots.Num() == 1 && Data.Shots[0].Takes.Num() == 1 && Data.Shots[0].Takes[0].Name.IsEmpty());

	// The diff: USD's "" (or a raw "None") against the uasset's FName::ToString "None" is the same name, matched and equal.
	for (const TCHAR* UsdName : {TEXT(""), TEXT("None")})
	{
		FShotModel Model = UpgradedModel();
		Model.Takes = {Take(UsdName, Cam, TEXT(""), false)};	 // no file: matched by prim + type + name
		FShotSnapshot Old = OlderUasset();
		Old.Takes[0].Name = TEXT("None");
		Old.Takes[0].File.Reset();
		TestEqual(*FString::Printf(TEXT("USD '%s' vs the uasset's 'None': no difference"), UsdName), DiffShots({Model}, {Old}).Num(), 0);
	}
	return true;
}

#endif	  // WITH_DEV_AUTOMATION_TESTS
