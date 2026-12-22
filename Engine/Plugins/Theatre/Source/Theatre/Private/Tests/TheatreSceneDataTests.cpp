// Copyright Mihira Visual Labs Pvt Ltd.

// Slice C2, read half (doc 112 section S4; research doc 116 c2-read-path): the pure rules that turn
// querylib.get_scene_data's JSON into the timeline model and compare it with what this machine's uassets hold. No
// UObject, no USD, no files - TheatreSceneData.h only. The JSON below has the shape theatre_py's
// utils/scene_data.scene_data returns (tests/test_scene_data.py builds the same sequence).

#include "Usd/TheatreSceneData.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "TimelineObjects/TheatreAnimTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "UObject/Package.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace TheatreSceneDataTests
{
	const TCHAR* const SeqDir = TEXT("C:/projects/cor/publish/sequences/sq91");
	const TCHAR* const Cam = TEXT("/world/sq91/cameras/cam_a");
	const TCHAR* const Crate = TEXT("/world/sq91/prp/crate");

	// sh020 first (clip order), sh010: a registered recorded take (active), an empty registered take, a registered anim
	// take (never built), a registered take of an unknown type (skipped), an unregistered sublayered camera file, an
	// unregistered sublayered "route" file typed anim (never built), two found-on-disk files (one anim-typed), three
	// DCC anim files (one payloaded = active, one with no time range, one whose prim is unknown). sh030: a shot folder
	// with no window, as an older theatre_py still listed it (doc 115 section 15.1: not a shot). sh010 stores its
	// permanent shot id; sh020 none (not an error).
	const TCHAR* const SceneJson = TEXT(R"JSON({
		"sequence": "sq91", "sequence_dir": "C:/projects/cor/publish/sequences/sq91", "scene_format": 3, "writable": false,
		"registry_source": "sidecar",
		"sidecar": {"file": "./sq91_theatre.usda", "version": 1, "revision": "rev-1", "source": "uassets"},
		"start_frame": 0, "end_frame": 70, "shot_list_source": "clips",
		"shots": [
			{"name": "sh020", "window": [0, 23], "start_frame": 0, "shot_start_frame": 1001, "shot_end_frame": 1024,
			 "duration_frames": 23, "fps": 24.0, "active_take_files": [], "shot_prims": null, "active_camera": null,
			 "takes": [], "unregistered_active": [], "found_on_disk": [], "dismissed": []},
			{"name": "sh010", "id": "5a5a5a5a-0000-4000-8000-000000000010", "window": [24, 71], "start_frame": 24,
			 "shot_start_frame": 1001, "shot_end_frame": 1048, "duration_frames": 47, "fps": 24.0,
			 "active_take_files": ["./sh010/takes/cam_a/niepce/niepce_v001/sq91_sh010_cam_a_niepce_v001.usda"],
			 "shot_prims": ["/world/sq91/cameras/cam_a", "/world/sq91/prp/crate"],
			 "active_camera": "/world/sq91/cameras/cam_a",
			 "takes": [
				{"id": "11111111-2222-3333-4444-555555555555", "type": "camera", "name": "Take 1",
				 "prim": "/world/sq91/cameras/cam_a",
				 "file": "./sh010/takes/cam_a/niepce/niepce_v001/sq91_sh010_cam_a_niepce_v001.usda",
				 "sections": [{"id": "aaaaaaaa-0000-0000-0000-000000000001", "name": "Niepce", "start_frame": 1001, "end_frame": 1040}],
				 "active": true, "file_exists": true},
				{"id": "99999999-0000-0000-0000-000000000000", "type": "camera", "name": "Empty",
				 "prim": "/world/sq91/cameras/cam_a", "file": null, "sections": [], "active": false, "file_exists": false},
				{"id": "22222222-0000-0000-0000-000000000000", "type": "waypoint", "name": "Path",
				 "prim": "/world/sq91/prp/crate", "file": null, "sections": [],
				 "authored_files": ["./sh010/takes/crate/waypoint/waypoint_v001/sq91_sh010_crate_waypoint_v001.usda"],
				 "waypoint_payload": "{\"sections\": []}", "waypoint_payload_version": 1, "active": false, "file_exists": false},
				{"id": "33333333-0000-0000-0000-000000000000", "type": "anim", "name": "Mocap",
				 "prim": "/world/sq91/prp/crate", "file": null, "sections": [], "active": false, "file_exists": false},
				{"id": "44444444-0000-0000-0000-000000000000", "type": "bogus", "name": "Odd",
				 "prim": "/world/sq91/prp/crate", "file": null, "sections": [], "active": false, "file_exists": false}
			 ],
			 "unregistered_active": [
				{"file": "./sh010/takes/cam_a/controller/controller_v003/sq91_sh010_cam_a_controller_v003.usda",
				 "prim_name": "cam_a", "prim": "/world/sq91/cameras/cam_a", "prefix": "controller",
				 "version": "controller_v003", "type": "camera", "active": true},
				{"file": "./sh010/takes/crate/route/route_v001/sq91_sh010_crate_route_v001.usda",
				 "prim_name": "crate", "prim": "/world/sq91/prp/crate", "prefix": "route", "version": "route_v001",
				 "type": "anim", "active": true}
			 ],
			 "found_on_disk": [
				{"file": "./sh010/takes/cam_a/niepce/niepce_v002/sq91_sh010_cam_a_niepce_v002.usda",
				 "prim_name": "cam_a", "prim": "/world/sq91/cameras/cam_a", "prefix": "niepce", "version": "niepce_v002",
				 "type": "camera", "active": false},
				{"file": "./sh010/takes/crate/anim/anim_v001/sq91_sh010_crate_anim_v001.usda",
				 "prim_name": "crate", "prim": "/world/sq91/prp/crate", "prefix": "anim", "version": "anim_v001",
				 "type": "anim", "active": false}
			 ],
			 "dcc_anim_takes": [
				{"file": "./sh010/takes/crate/anim/v001/sq91_sh010_crate_anim_v001.usda", "prim_name": "crate",
				 "prim": "/world/sq91/prp/crate", "version": "v001", "name": "sq91_sh010_crate_anim_v001", "active": true,
				 "start_time_code": 1001.0, "end_time_code": 1040.0, "time_codes_per_second": 24.0, "frames": 40},
				{"file": "./sh010/takes/crate/anim/v002/sq91_sh010_crate_anim_v002.usda", "prim_name": "crate",
				 "prim": "/world/sq91/prp/crate", "version": "v002", "name": "sq91_sh010_crate_anim_v002", "active": false,
				 "start_time_code": null, "end_time_code": null, "time_codes_per_second": null, "frames": null},
				{"file": "./sh010/takes/ghost1/anim/v001/sq91_sh010_ghost1_anim_v001.usda", "prim_name": "ghost1",
				 "prim": null, "version": "v001", "name": "sq91_sh010_ghost1_anim_v001", "active": false,
				 "start_time_code": 1001.0, "end_time_code": 1010.0, "time_codes_per_second": 24.0, "frames": 10}
			 ],
			 "dismissed": []},
			{"name": "sh030", "window": null, "start_frame": null, "shot_start_frame": 1001, "shot_end_frame": 1030,
			 "duration_frames": 29, "fps": 24.0, "active_take_files": [], "shot_prims": null, "active_camera": null,
			 "takes": [], "unregistered_active": [], "found_on_disk": [], "dismissed": []}
		],
		"problems": [{"code": "FORMAT_NEWER", "message": "newer"}, {"code": "SIDECAR_PREVIEW", "message": "preview"}]
	})JSON");

	TSharedPtr<FJsonObject> ParseJson(const FString& Text)
	{
		TSharedPtr<FJsonObject> Out;
		const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Text);
		return FJsonSerializer::Deserialize(Reader, Out) ? Out : nullptr;
	}

	FString Abs(const TCHAR* Relative)
	{
		return FString(SeqDir) / Relative;
	}

	const TheatreSceneData::FShotModel* FindModel(const TArray<TheatreSceneData::FShotModel>& Models, const TCHAR* Name)
	{
		return Models.FindByPredicate([Name](const TheatreSceneData::FShotModel& M) { return M.Name == Name; });
	}

	/** A uasset snapshot identical to sh010's USD model (registered + unregistered takes, anim takes excluded). */
	TheatreSceneData::FShotSnapshot SnapshotLike(const TheatreSceneData::FShotModel& Model)
	{
		TheatreSceneData::FShotSnapshot Out;
		Out.Name = Model.Name;
		Out.ShotStartFrame = Model.ShotStartFrame;
		Out.FrameCount = Model.FrameCount;
		Out.ShotPrims = Model.ShotPrims;
		Out.ActiveCamera = Model.ActiveCamera;
		for (const FTheatreSceneDataTake& Take : Model.Takes)
		{
			TheatreSceneData::FTakeSnapshot& Snap = Out.Takes.AddDefaulted_GetRef();
			Snap.Type = Take.Type;
			Snap.Name = Take.Name;
			Snap.Prim = Take.Prim;
			Snap.File = Take.File;
			Snap.bActive = Take.bActive;
			Snap.Sections = Take.Sections;
		}
		return Out;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataPathsTest,
	"Theatre.SceneData.Paths",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataPathsTest::RunTest(const FString&)
{
	using namespace TheatreSceneData;
	const FString Dir = TheatreSceneDataTests::SeqDir;

	TestEqual(TEXT("./ relative to the sequence"), ResolveSequencePath(Dir, TEXT("./sh010/takes/a.usda")), Dir + TEXT("/sh010/takes/a.usda"));
	TestEqual(TEXT("bare relative"), ResolveSequencePath(Dir, TEXT("sh010/a.usda")), Dir + TEXT("/sh010/a.usda"));
	TestEqual(TEXT("absolute kept"), ResolveSequencePath(Dir, TEXT("D:/other/a.usda")), FString(TEXT("D:/other/a.usda")));
	TestEqual(TEXT("backslashes normalised"), ResolveSequencePath(TEXT("C:\\p\\sq91"), TEXT(".\\sh010\\a.usda")), FString(TEXT("C:/p/sq91/sh010/a.usda")));
	TestEqual(TEXT(".. collapsed"), ResolveSequencePath(Dir, TEXT("./sh010/../sh020/a.usda")), Dir + TEXT("/sh020/a.usda"));
	TestEqual(TEXT("empty stays empty (a never-recorded take)"), ResolveSequencePath(Dir, FString()), FString());

	TestEqual(TEXT("path key ignores case and slashes"), PathKey(TEXT("C:\\Projects\\SQ91\\A.usda")), PathKey(TEXT("c:/projects/sq91/a.usda")));
	TestNotEqual(TEXT("path key keeps different files apart"), PathKey(TEXT("C:/p/a.usda")), PathKey(TEXT("C:/p/b.usda")));

	for (const ETheatreSceneDataTakeType Type : {ETheatreSceneDataTakeType::Camera, ETheatreSceneDataTakeType::VCam,
		ETheatreSceneDataTakeType::Anim, ETheatreSceneDataTakeType::Waypoint})
	{
		ETheatreSceneDataTakeType Parsed = Type == ETheatreSceneDataTakeType::Camera ? ETheatreSceneDataTakeType::Waypoint : ETheatreSceneDataTakeType::Camera;
		TestTrue(FString::Printf(TEXT("token %s parses"), TakeTypeToken(Type)), ParseTakeType(TakeTypeToken(Type), Parsed) && Parsed == Type);
	}
	ETheatreSceneDataTakeType Ignored = ETheatreSceneDataTakeType::Camera;
	TestFalse(TEXT("tokens are exact (doc 112 allowedTokens)"), ParseTakeType(TEXT("Camera"), Ignored));
	TestFalse(TEXT("GenAnim / Route are never registry types"), ParseTakeType(TEXT("route"), Ignored));

	// Registry ids are canonical lower-case UUIDs (theatre_py str(uuid.UUID)); they must survive FGuid unchanged so the
	// save half writes back the same id.
	const FString Id = TEXT("9f8e7d6c-1234-5678-9abc-def012345678");
	FGuid Guid;
	TestTrue(TEXT("uuid parses as FGuid"), FGuid::Parse(Id, Guid));
	TestEqual(TEXT("uuid round-trips"), Guid.ToString(EGuidFormats::DigitsWithHyphensLower), Id);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataParseTest,
	"Theatre.SceneData.Parse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataParseTest::RunTest(const FString&)
{
	using namespace TheatreSceneData;
	using namespace TheatreSceneDataTests;
	const TSharedPtr<FJsonObject> Root = ParseJson(SceneJson);
	if (!TestNotNull(TEXT("fixture JSON parses"), Root.Get()))
	{
		return false;
	}
	FSceneData Data;
	FString Error;
	if (!TestTrue(TEXT("scene data parses"), ParseSceneData(*Root, Data, Error)))
	{
		AddError(Error);
		return false;
	}
	TestTrue(TEXT("registry from the sidecar"), Data.UsesSidecar());
	TestEqual(TEXT("format"), Data.SceneFormat.Get(0), 3);
	TestFalse(TEXT("not writable"), Data.bWritable);
	TestEqual(TEXT("revision"), Data.SidecarRevision, FString(TEXT("rev-1")));
	TestEqual(TEXT("source"), Data.SidecarSource, FString(TEXT("uassets")));
	TestTrue(TEXT("shot list from the clips layer"), Data.bShotListFromClips);
	if (!TestEqual(TEXT("three shots parsed (sh030 is dropped by the mapping, not the parse)"), Data.Shots.Num(), 3))
	{
		return false;
	}
	TestEqual(TEXT("clip order kept: sh020 first"), Data.Shots[0].Name, FString(TEXT("sh020")));

	const FShotData& Sh020 = Data.Shots[0];
	TestFalse(TEXT("null shot_prims = not stored"), Sh020.bShotPrimsStored);
	TestTrue(TEXT("null active_camera = empty"), Sh020.ActiveCamera.IsEmpty());
	TestFalse(TEXT("no shot id stored = invalid, not an error"), Sh020.Id.IsValid());
	TestTrue(TEXT("sh020 has a window"), Sh020.bHasWindow);
	TestFalse(TEXT("sh030 has no window"), Data.Shots[2].bHasWindow);

	const FShotData& Sh010 = Data.Shots[1];
	TestEqual(TEXT("shot id parsed"), Sh010.Id.ToString(EGuidFormats::DigitsWithHyphensLower), FString(TEXT("5a5a5a5a-0000-4000-8000-000000000010")));
	TestTrue(TEXT("shot_prims stored"), Sh010.bShotPrimsStored);
	TestEqual(TEXT("shot_prims"), Sh010.ShotPrims, TArray<FString>({Cam, Crate}));
	TestEqual(TEXT("frames"), Sh010.DurationFrames.Get(-1), 47);
	TestEqual(TEXT("four usable registry takes (the bogus type skipped)"), Sh010.Takes.Num(), 4);
	TestTrue(TEXT("the skipped take is a problem"), Data.Problems.ContainsByPredicate([](const FProblem& P) { return P.Code == TEXT("TAKE_SKIPPED"); }));
	TestEqual(TEXT("python problems kept"), Data.Problems.Num(), 3);

	const FTheatreSceneDataTake& Take1 = Sh010.Takes[0];
	TestEqual(TEXT("take id"), Take1.Id.ToString(EGuidFormats::DigitsWithHyphensLower), FString(TEXT("11111111-2222-3333-4444-555555555555")));
	TestEqual(TEXT("take file made absolute"), Take1.File, Abs(TEXT("sh010/takes/cam_a/niepce/niepce_v001/sq91_sh010_cam_a_niepce_v001.usda")));
	TestTrue(TEXT("active and on disk"), Take1.bActive && Take1.bFileExists && Take1.bRegistered);
	if (TestEqual(TEXT("one section"), Take1.Sections.Num(), 1))
	{
		TestEqual(TEXT("section start"), Take1.Sections[0].StartFrame, 1001);
		TestEqual(TEXT("section end"), Take1.Sections[0].EndFrame, 1040);
		TestEqual(TEXT("section name"), Take1.Sections[0].Name, FString(TEXT("Niepce")));
		TestTrue(TEXT("section id parsed"), Take1.Sections[0].Id.IsValid());
	}
	TestTrue(TEXT("empty take: no file"), Sh010.Takes[1].File.IsEmpty() && !Sh010.Takes[1].bActive);

	const FTheatreSceneDataTake& Path = Sh010.Takes[2];
	TestEqual(TEXT("waypoint authored files absolute"), Path.AuthoredFiles,
		TArray<FString>({Abs(TEXT("sh010/takes/crate/waypoint/waypoint_v001/sq91_sh010_crate_waypoint_v001.usda"))}));
	TestEqual(TEXT("waypoint payload carried as text"), Path.WaypointPayload, FString(TEXT("{\"sections\": []}")));
	TestEqual(TEXT("waypoint payload version"), Path.WaypointPayloadVersion, 1);

	TestEqual(TEXT("both sublayered files parsed"), Sh010.UnregisteredActive.Num(), 2);
	const FTheatreSceneDataTake& Controller = Sh010.UnregisteredActive[0];
	TestTrue(TEXT("unregistered: not registered, active, no id"), !Controller.bRegistered && Controller.bActive && !Controller.Id.IsValid());
	TestEqual(TEXT("unregistered: named after its version folder"), Controller.Name, FString(TEXT("controller_v003")));
	TestEqual(TEXT("found on disk"), Sh010.FoundOnDisk.Num(), 2);
	TestEqual(TEXT("found on disk keeps its relative path"), Sh010.FoundOnDisk[0].RelativeFile,
		FString(TEXT("./sh010/takes/cam_a/niepce/niepce_v002/sq91_sh010_cam_a_niepce_v002.usda")));

	if (TestEqual(TEXT("three DCC anim files parsed"), Sh010.DccAnimTakes.Num(), 3))
	{
		const FTheatreSceneDataAnimFile& V1 = Sh010.DccAnimTakes[0];
		TestEqual(TEXT("DCC anim file made absolute"), V1.File, Abs(TEXT("sh010/takes/crate/anim/v001/sq91_sh010_crate_anim_v001.usda")));
		TestTrue(TEXT("payloaded = active"), V1.bActive);
		TestEqual(TEXT("frames read from the file"), V1.Frames.Get(-1), 40);
		TestEqual(TEXT("named after the file"), V1.Name, FString(TEXT("sq91_sh010_crate_anim_v001")));
		TestFalse(TEXT("no time range = frames unset"), Sh010.DccAnimTakes[1].Frames.IsSet());
		TestTrue(TEXT("unknown prim parsed as empty"), Sh010.DccAnimTakes[2].Prim.IsEmpty());
	}

	// Not the documented shape: refused, never half-read.
	FSceneData Bad;
	TestFalse(TEXT("no shots list is refused"), ParseSceneData(*ParseJson(TEXT(R"({"sequence_dir": "C:/x"})")), Bad, Error));
	TestFalse(TEXT("no sequence_dir is refused"), ParseSceneData(*ParseJson(TEXT(R"({"shots": []})")), Bad, Error));
	TestFalse(TEXT("a nameless shot is refused"), ParseSceneData(*ParseJson(TEXT(R"({"sequence_dir": "C:/x", "shots": [{}]})")), Bad, Error));

	FSceneData NoSidecar;
	TestTrue(TEXT("format-2 answer parses"), ParseSceneData(*ParseJson(TEXT(R"({"sequence_dir": "C:/x", "registry_source": "none", "scene_format": 2, "shots": []})")), NoSidecar, Error));
	TestFalse(TEXT("registry_source none = not from the sidecar"), NoSidecar.UsesSidecar());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataShotListTest,
	"Theatre.SceneData.ShotList",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataShotListTest::RunTest(const FString&)
{
	using namespace TheatreSceneData;
	using namespace TheatreSceneDataTests;
	// Doc 115 section 15.1 (doc 112 section 1): with a clips layer, a shot folder with no window is not a shot.
	FSceneData Data;
	FString Error;
	if (!ParseSceneData(*ParseJson(SceneJson), Data, Error))
	{
		AddError(Error);
		return false;
	}
	TArray<FProblem> Notes;
	const TArray<FShotModel> Models = BuildShotModels(Data, Notes);
	TestEqual(TEXT("the windowless folder is not a shot"), Models.Num(), 2);
	TestNull(TEXT("sh030 not built"), FindModel(Models, TEXT("sh030")));
	TestTrue(TEXT("and it is noted"), Notes.ContainsByPredicate([](const FProblem& P) { return P.Code == TEXT("SHOT_FOLDER_NOT_IN_SCENE") && P.Shot == TEXT("sh030"); }));
	if (const FShotModel* Sh010 = FindModel(Models, TEXT("sh010")))
	{
		TestEqual(TEXT("the shot id reaches the model"), Sh010->Id.ToString(EGuidFormats::DigitsWithHyphensLower), FString(TEXT("5a5a5a5a-0000-4000-8000-000000000010")));
	}

	const auto ShotsOf = [this](const TCHAR* Json, int32& OutDropped)
	{
		FSceneData D;
		FString E;
		TArray<FProblem> N;
		TArray<FString> Names;
		OutDropped = 0;
		if (!ParseSceneData(*ParseJson(Json), D, E))
		{
			AddError(E);
			return Names;
		}
		for (const FShotModel& M : BuildShotModels(D, N))
		{
			Names.Add(M.Name);
		}
		OutDropped = N.FilterByPredicate([](const FProblem& P) { return P.Code == TEXT("SHOT_FOLDER_NOT_IN_SCENE"); }).Num();
		return Names;
	};
	int32 Dropped = 0;
	TestEqual(TEXT("no clips layer: the folders are the shots"),
		ShotsOf(TEXT(R"({"sequence_dir": "C:/x", "shot_list_source": "folders", "shots": [{"name": "sh010", "window": null}, {"name": "sh020", "window": null}]})"), Dropped),
		TArray<FString>({TEXT("sh010"), TEXT("sh020")}));
	TestEqual(TEXT("nothing dropped"), Dropped, 0);
	TestEqual(TEXT("an older theatre_py (no shot_list_source) with windows: inferred from the clips layer"),
		ShotsOf(TEXT(R"({"sequence_dir": "C:/x", "shots": [{"name": "sh010", "window": [0, 47]}, {"name": "sh030", "window": null}]})"), Dropped),
		TArray<FString>({TEXT("sh010")}));
	TestEqual(TEXT("one dropped"), Dropped, 1);
	TestEqual(TEXT("an older theatre_py with no window anywhere: the folders"),
		ShotsOf(TEXT(R"({"sequence_dir": "C:/x", "shots": [{"name": "sh010", "window": null}]})"), Dropped),
		TArray<FString>({TEXT("sh010")}));
	TestEqual(TEXT("a clips layer with no window at all: no shots"),
		ShotsOf(TEXT(R"({"sequence_dir": "C:/x", "shot_list_source": "clips", "shots": [{"name": "sh010", "window": null}]})"), Dropped).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataDccAnimTest,
	"Theatre.SceneData.DccAnimTakes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataDccAnimTest::RunTest(const FString&)
{
	using namespace TheatreSceneData;
	using namespace TheatreSceneDataTests;
	// Doc 115 section 15.4: DCC anim takes on disk are shown read-only where this machine's uasset does not hold them.
	FSceneData Data;
	FString Error;
	if (!ParseSceneData(*ParseJson(SceneJson), Data, Error))
	{
		AddError(Error);
		return false;
	}
	TArray<FProblem> Notes;
	const TArray<FShotModel> Models = BuildShotModels(Data, Notes);
	const FShotModel* Sh010 = FindModel(Models, TEXT("sh010"));
	if (!TestNotNull(TEXT("sh010"), Sh010) || !TestEqual(TEXT("the file with no known prim is skipped"), Sh010->DccAnimTakes.Num(), 2))
	{
		return false;
	}
	TestFalse(TEXT("never a registry / discovery anim take"), Sh010->Takes.ContainsByPredicate([](const FTheatreSceneDataTake& T) { return T.Type == ETheatreSceneDataTakeType::Anim; }));

	TestEqual(TEXT("no uasset (a downloaded scene): every DCC anim take is shown"), DccAnimTakesToShow(Sh010->DccAnimTakes, {}).Num(), 2);
	const FString V1Upper = Abs(TEXT("sh010/takes/crate/anim/v001/sq91_sh010_crate_anim_v001.usda")).ToUpper().Replace(TEXT("/"), TEXT("\\"));
	const TArray<FTheatreSceneDataAnimFile> Shown = DccAnimTakesToShow(Sh010->DccAnimTakes, {V1Upper, TEXT("D:/maya/exports/elsewhere.usda")});
	if (TestEqual(TEXT("the uasset's own file keeps today's take; the other is shown from disk"), Shown.Num(), 1))
	{
		TestEqual(TEXT("it is v002"), Shown[0].Version, FString(TEXT("v002")));
	}

	// The read-only take itself (UObjects in the transient package; no USD, no Python: every refusal returns first).
	UTheatreShots* Shot = NewObject<UTheatreShots>(GetTransientPackage(), NAME_None, RF_Transient);
	Shot->ShotStartFrame = FFrameNumber(1001);
	Shot->SetFrameCount(48);
	UTheatreAnimTake* Take = NewObject<UTheatreAnimTake>(Shot, NAME_None, RF_Transient);
	Take->InitFromDiskReadOnly(Sh010->DccAnimTakes[0], Shot, false);
	Shot->ActorTakes.Add(Take);
	TestTrue(TEXT("read-only"), Take->IsReadOnlyTake());
	TestTrue(TEXT("active as USD composes it"), Take->IsTakeActive());
	TestEqual(TEXT("prim"), Take->GetParentPrimPath(), FString(Crate));
	TestEqual(TEXT("file"), Take->GetTakeUsdPath(), Sh010->DccAnimTakes[0].File);
	TestEqual(TEXT("take length in FRAMES from the file"), Take->GetTakeLength(), 40);
	TestEqual(TEXT("one section"), Take->GetNumSections(), 1);
	Take->ForEachSection([this, Shot](const FTheatreSectionBase& Section)
	{
		TestEqual(TEXT("section starts with the shot"), Section.StartFrame.Value, 1001);
		TestEqual(TEXT("section ends with the shot"), Section.EndFrame.Value, Shot->GetEndFrame().Value);
		TestTrue(TEXT("section id"), Section.SectionId.IsValid());
	});

	// Editing the take itself is refused: each refusal logs one warning naming the take as read-only.
	AddExpectedMessagePlain(TEXT("read-only"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
	TestEqual(TEXT("adding a section refused"), Take->AddSection(), static_cast<int32>(INDEX_NONE));
	Shot->RemoveTake(Take);
	TestTrue(TEXT("removal refused"), Shot->ActorTakes.Contains(Take));
	TestFalse(TEXT("fill-on-load never touches a disk take (its length came from the file)"), Take->FillMissingLengthFromFile());
	UTheatreAnimTake* Inactive = NewObject<UTheatreAnimTake>(Shot, NAME_None, RF_Transient);
	Inactive->InitFromDiskReadOnly(Sh010->DccAnimTakes[1], Shot, false);
	Shot->ActorTakes.Add(Inactive);
	TestFalse(TEXT("v002 is not payloaded: inactive"), Inactive->IsTakeActive());
	TestEqual(TEXT("no time range in the file: length 0"), Inactive->GetTakeLength(), 0);

	// Fix 2026-11-13 (lead): (de)activating a read-only disk take is allowed - it only swaps lay's payload - so the prim
	// can be switched off it and back. This shot has no stage (no lay layer), so nothing is authored: one warning each.
	// (Through UTheatreShots::ActivateTakeForPrim the same calls run, then SaveShot, which this transient shot skips.)
	AddExpectedMessagePlain(TEXT("the shot has no layout layer open"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 4);
	Take->SetTakeActiveState(false);
	TestFalse(TEXT("deactivating a read-only take is allowed"), Take->IsTakeActive());
	Inactive->SetTakeActiveState(true);
	TestTrue(TEXT("activating a read-only take is allowed"), Inactive->IsTakeActive());
	Inactive->SetTakeActiveState(false);
	Take->SetTakeActiveState(true);
	TestTrue(TEXT("and back"), Take->IsTakeActive() && !Inactive->IsTakeActive());
	TestTrue(TEXT("still read-only"), Take->IsReadOnlyTake() && Inactive->IsReadOnlyTake());
	TestEqual(TEXT("its file is unchanged"), Take->GetTakeUsdPath(), Sh010->DccAnimTakes[0].File);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataMappingTest,
	"Theatre.SceneData.Mapping",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataMappingTest::RunTest(const FString&)
{
	using namespace TheatreSceneData;
	using namespace TheatreSceneDataTests;
	FSceneData Data;
	FString Error;
	if (!ParseSceneData(*ParseJson(SceneJson), Data, Error))
	{
		AddError(Error);
		return false;
	}
	TArray<FProblem> Notes;
	const TArray<FShotModel> Models = BuildShotModels(Data, Notes);
	const FShotModel* Sh010 = FindModel(Models, TEXT("sh010"));
	const FShotModel* Sh020 = FindModel(Models, TEXT("sh020"));
	if (!TestNotNull(TEXT("sh010"), Sh010) || !TestNotNull(TEXT("sh020"), Sh020))
	{
		return false;
	}
	TestEqual(TEXT("order kept"), Models[0].Name, FString(TEXT("sh020")));

	// Frames: the shot root's end is the last frame played, so the inclusive count is end - start + 1.
	TestEqual(TEXT("sh010 plays 1001..1048 = 48 frames"), Sh010->FrameCount, 48);
	TestEqual(TEXT("sh010 first frame"), Sh010->ShotStartFrame, 1001);
	TestEqual(TEXT("sh020 plays 24 frames"), Sh020->FrameCount, 24);
	TestTrue(TEXT("sh020 stores no active camera (builder applies CreateShot's rule)"), Sh020->ActiveCamera.IsEmpty());

	// Anim takes never come from the registry (doc 115 section 12), nor from discovery (DCC anim takes are separate).
	TestFalse(TEXT("no anim take built"), Sh010->Takes.ContainsByPredicate([](const FTheatreSceneDataTake& T) { return T.Type == ETheatreSceneDataTakeType::Anim; }));
	TestTrue(TEXT("the registry anim entry is noted"), Notes.ContainsByPredicate([](const FProblem& P) { return P.Code == TEXT("ANIM_TAKE_NOT_MODELLED"); }));
	TestEqual(TEXT("3 registered + 1 unregistered camera"), Sh010->Takes.Num(), 4);
	TestEqual(TEXT("found on disk without the anim-typed file"), Sh010->FoundOnDisk.Num(), 1);

	const FTheatreSceneDataTake* Controller = Sh010->Takes.FindByPredicate([](const FTheatreSceneDataTake& T) { return T.Name == TEXT("controller_v003"); });
	if (TestNotNull(TEXT("unregistered camera file shown as a take"), Controller) && TestEqual(TEXT("one section"), Controller->Sections.Num(), 1))
	{
		TestTrue(TEXT("active, unregistered"), Controller->bActive && !Controller->bRegistered);
		TestEqual(TEXT("section spans the shot: start"), Controller->Sections[0].StartFrame, 1001);
		TestEqual(TEXT("section spans the shot: end"), Controller->Sections[0].EndFrame, 1048);
		TestTrue(TEXT("section has a stable id"), Controller->Sections[0].Id.IsValid());
		TArray<FProblem> Again;
		const TArray<FShotModel> Rebuilt = BuildShotModels(Data, Again);
		const FTheatreSceneDataTake* Same = FindModel(Rebuilt, TEXT("sh010"))->Takes.FindByPredicate([](const FTheatreSceneDataTake& T) { return T.Name == TEXT("controller_v003"); });
		TestEqual(TEXT("the id is deterministic"), Same->Sections[0].Id, Controller->Sections[0].Id);
	}

	// Display-active rule: cam_a has a sublayered take, so its empty take stays inactive; the crate's waypoint take
	// has no file and the crate nothing active, so it shows active.
	const FTheatreSceneDataTake* Empty = Sh010->Takes.FindByPredicate([](const FTheatreSceneDataTake& T) { return T.Name == TEXT("Empty"); });
	const FTheatreSceneDataTake* Path = Sh010->Takes.FindByPredicate([](const FTheatreSceneDataTake& T) { return T.Name == TEXT("Path"); });
	TestTrue(TEXT("empty take on a prim with an active take stays inactive"), Empty && !Empty->bActive);
	TestTrue(TEXT("newest empty take of a prim with nothing active shows active"), Path && Path->bActive);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataDisplayActiveTest,
	"Theatre.SceneData.DisplayActive",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataDisplayActiveTest::RunTest(const FString&)
{
	using namespace TheatreSceneData;
	const auto Make = [](const TCHAR* Prim, const TCHAR* Name, const TCHAR* File, bool bActive)
	{
		FTheatreSceneDataTake Take;
		Take.Prim = Prim;
		Take.Name = Name;
		Take.File = File;
		Take.bActive = bActive;
		return Take;
	};
	TArray<FTheatreSceneDataTake> Takes = {
		Make(TEXT("/a"), TEXT("a-old-empty"), TEXT(""), false),
		Make(TEXT("/a"), TEXT("a-new-empty"), TEXT(""), false),
		Make(TEXT("/b"), TEXT("b-recorded-inactive"), TEXT("C:/b1.usda"), false),
		Make(TEXT("/c"), TEXT("c-active"), TEXT("C:/c1.usda"), true),
		Make(TEXT("/c"), TEXT("c-empty"), TEXT(""), false),
	};
	ResolveDisplayedActive(Takes);
	TestFalse(TEXT("older empty take stays inactive"), Takes[0].bActive);
	TestTrue(TEXT("the newest empty take shows active"), Takes[1].bActive);
	TestFalse(TEXT("a recorded take that is not sublayered is never shown active"), Takes[2].bActive);
	TestTrue(TEXT("a sublayered take stays active"), Takes[3].bActive);
	TestFalse(TEXT("a prim with an active take gets no second one"), Takes[4].bActive);

	TArray<FTheatreSceneDataTake> Unregistered = {Make(TEXT("/d"), TEXT("d-empty-unregistered"), TEXT(""), false)};
	Unregistered[0].bRegistered = false;
	ResolveDisplayedActive(Unregistered);
	TestFalse(TEXT("only registered takes are shown active by the rule"), Unregistered[0].bActive);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataDiffTest,
	"Theatre.SceneData.Diff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataDiffTest::RunTest(const FString&)
{
	using namespace TheatreSceneData;
	using namespace TheatreSceneDataTests;
	FSceneData Data;
	FString Error;
	if (!ParseSceneData(*ParseJson(SceneJson), Data, Error))
	{
		AddError(Error);
		return false;
	}
	TArray<FProblem> Notes;
	const TArray<FShotModel> Models = BuildShotModels(Data, Notes);
	const FShotModel& Sh010 = *FindModel(Models, TEXT("sh010"));
	const FShotModel& Sh020 = *FindModel(Models, TEXT("sh020"));
	const FShotSnapshot Same010 = SnapshotLike(Sh010);
	const FShotSnapshot Same020 = SnapshotLike(Sh020);

	TestEqual(TEXT("identical: no differences"), DiffShots(Models, {Same020, Same010}).Num(), 0);
	TestEqual(TEXT("shot order is not compared"), DiffShots(Models, {Same010, Same020}).Num(), 0);

	{
		FShotSnapshot Old = Same010;
		Old.Takes.Add({ETheatreSceneDataTakeType::Anim, TEXT("Mocap"), Crate, TEXT("C:/m.usda"), true, {}});
		TestEqual(TEXT("anim takes are never compared"), DiffShots(Models, {Same020, Old}).Num(), 0);
	}
	{
		FShotSnapshot Old = Same010;
		Old.Takes[0].Name = TEXT("Take 3");
		Old.Takes[0].File = Old.Takes[0].File.ToUpper().Replace(TEXT("/"), TEXT("\\"));
		const TArray<FDifference> Diffs = DiffShots(Models, {Same020, Old});
		if (TestEqual(TEXT("a renamed take (matched by file, any case / slashes) is one difference"), Diffs.Num(), 1))
		{
			TestTrue(TEXT("it is the name"), Diffs[0].What.EndsWith(TEXT(": name")));
			TestEqual(TEXT("USD value"), Diffs[0].Usd, FString(TEXT("Take 1")));
			TestEqual(TEXT("uasset value"), Diffs[0].Uasset, FString(TEXT("Take 3")));
			TestEqual(TEXT("shot"), Diffs[0].Shot, FString(TEXT("sh010")));
		}
	}
	{
		FShotSnapshot Old = Same010;
		Old.Takes[0].bActive = false;
		Old.Takes[0].Sections[0].EndFrame = 1030;
		const TArray<FDifference> Diffs = DiffShots(Models, {Same020, Old});
		TestEqual(TEXT("active state and sections differ"), Diffs.Num(), 2);
		TestTrue(TEXT("active"), Diffs.ContainsByPredicate([](const FDifference& D) { return D.What.EndsWith(TEXT(": active")); }));
		TestTrue(TEXT("sections"), Diffs.ContainsByPredicate([](const FDifference& D) { return D.What.EndsWith(TEXT(": sections")); }));
	}
	{
		FShotSnapshot Old = Same010;
		Old.Takes.RemoveAt(1);	 // "Empty" only in USD
		Old.Takes.Add({ETheatreSceneDataTakeType::VCam, TEXT("Phone"), Cam, TEXT("C:/v.usda"), false, {}});	 // only here
		const TArray<FDifference> Diffs = DiffShots(Models, {Same020, Old});
		TestEqual(TEXT("one take each side only"), Diffs.Num(), 2);
		TestTrue(TEXT("only in USD"), Diffs.ContainsByPredicate([](const FDifference& D) { return D.Usd == TEXT("present") && D.What.Contains(TEXT("'Empty'")); }));
		TestTrue(TEXT("only in the uasset"), Diffs.ContainsByPredicate([](const FDifference& D) { return D.Uasset == TEXT("present") && D.What.Contains(TEXT("'Phone'")); }));
	}
	{
		FShotSnapshot Old = Same010;
		Old.FrameCount = 47;
		Old.ActiveCamera = TEXT("/world/sq91/cameras/cam_b");
		Old.ShotPrims = {Cam};
		const TArray<FDifference> Diffs = DiffShots(Models, {Same020, Old});
		TestEqual(TEXT("length, active camera and prims differ"), Diffs.Num(), 3);
		TestTrue(TEXT("prims: only-in-USD listed"), Diffs.ContainsByPredicate([](const FDifference& D) { return D.What == TEXT("prims in the shot") && D.Usd == Crate; }));
	}
	{
		// sh020 stores neither ShotPrims nor an active camera: whatever the uasset holds there is not a difference.
		FShotSnapshot Old = Same020;
		Old.ActiveCamera = TEXT("/world/sq91/cameras/cam_b");
		Old.ShotPrims = {Cam, Crate};
		TestEqual(TEXT("unstored fields are not compared"), DiffShots(Models, {Old, Same010}).Num(), 0);
	}
	{
		FShotSnapshot Extra;
		Extra.Name = TEXT("sh030");
		const TArray<FDifference> Diffs = DiffShots(Models, {Same010, Extra});
		TestEqual(TEXT("a shot only in the uasset, and one only in USD"), Diffs.Num(), 2);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneDataDivergenceTest,
	"Theatre.SceneData.Divergence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneDataDivergenceTest::RunTest(const FString&)
{
	using namespace TheatreSceneData;
	// Doc 112 section 3.4's table.
	TestTrue(TEXT("no uasset on this machine: nothing to say (AC6)"), ClassifyDivergence(false, TOptional<FString>(), TEXT("r1")) == EDivergence::None);
	TestTrue(TEXT("no stamp: an older build wrote it -> compare and warn"), ClassifyDivergence(true, TOptional<FString>(), TEXT("r1")) == EDivergence::Warn);
	TestTrue(TEXT("stamp == sidecar revision: in step"), ClassifyDivergence(true, FString(TEXT("r1")), TEXT("r1")) == EDivergence::InStep);
	TestTrue(TEXT("stamp != sidecar revision: newer USD checked in, silent (AC7)"), ClassifyDivergence(true, FString(TEXT("r0")), TEXT("r1")) == EDivergence::Silent);
	TestTrue(TEXT("no uasset wins over any stamp"), ClassifyDivergence(false, FString(TEXT("r0")), TEXT("r1")) == EDivergence::None);
	return true;
}

#endif	  // WITH_DEV_AUTOMATION_TESTS
