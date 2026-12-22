// Copyright Mihira Visual Labs Pvt Ltd.

// Slice C1 (doc 112 S3 / 5.5): the scene uasset -> theatre_uasset_export/1 exporter that feeds the scene-format 2 -> 3
// upgrade. THE CONTRACT is theatre_py's golden file, tests/fixtures/uasset_export_sq78_v1.json (found through
// THEATRE_PY_API, as the editor finds theatre_py): transient UTheatreScene / UTheatreShots / takes holding the same
// content must export to exactly its bytes. Also: the exporter's pure helpers, its repairs of values theatre_py's strict
// reader would refuse for the whole file, the sequence-folder rule, the second-confirmation message, format 3.
// No USD stage, no Python, no package saved.

#include "Usd/TheatreSceneFormat.h"
#include "Usd/TheatreUassetExport.h"
#include "TimelineObjects/TheatreAnimTake.h"
#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreScene.h"
#include "TimelineObjects/TheatreSceneDataTypes.h"
#include "TimelineObjects/TheatreSection.h"
#include "TimelineObjects/TheatreShots.h"
#include "TimelineObjects/TheatreVCamTake.h"
#include "TimelineObjects/TheatreWaypointTake.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"

#include <limits>

namespace TheatreUassetExportTests
{
	const TCHAR* const SeqDir = TEXT("C:/TheatreExportTest/publish/sequences/sq78");
	const TCHAR* const CamA = TEXT("/world/sq78/cameras/cam_a");
	const TCHAR* const CamB = TEXT("/world/sq78/cameras/cam_b");
	const TCHAR* const Crate = TEXT("/world/sq78/prp/crate");
	const TCHAR* const Manny = TEXT("/world/sq78/chr/manny1");

	FString Abs(const TCHAR* Rel)
	{
		return FString(SeqDir) / Rel;
	}

	FGuid Id(int32 N)
	{
		FGuid Out;
		FGuid::Parse(FString::Printf(TEXT("5d1c0a10-0000-4000-8000-%012d"), N), Out);
		return Out;
	}

	FTheatreSceneDataSection Section(int32 N, const TCHAR* Name, int32 Start, int32 End)
	{
		FTheatreSceneDataSection Out;
		Out.Id = Id(N);
		Out.Name = Name;
		Out.StartFrame = Start;
		Out.EndFrame = End;
		return Out;
	}

	/** A take of Class named ObjectName in Shot, filled the way the C2 read path fills one (ApplySceneDataRecord: stored
	 *  state set directly, no USD call). */
	template <typename TTake>
	TTake* MakeTake(UTheatreShots* Shot, const TCHAR* ObjectName, const TCHAR* Name, const TCHAR* Prim, bool bIsCamera, bool bActive,
		const FString& File, TArray<FTheatreSceneDataSection> Sections, TArray<FString> Authored = {})
	{
		TTake* Take = NewObject<TTake>(Shot, FName(ObjectName), RF_Transient);
		FTheatreSceneDataTake Record;
		Record.Name = Name;
		Record.Prim = Prim;
		Record.File = File;
		Record.bFileExists = !File.IsEmpty();
		Record.bActive = bActive;
		Record.Sections = MoveTemp(Sections);
		Record.AuthoredFiles = MoveTemp(Authored);
		Take->ApplySceneDataRecord(Record, Shot, bIsCamera, 24.f);
		return Take;
	}

	/** Section Index of Take, writable (stored state the read path never produces, e.g. a nil id). */
	FTheatreSectionBase* SectionOf(UTheatreTakeBase& Take, int32 Index)
	{
		FStructView View = Take.GetSectionMutable(Index);
		const UScriptStruct* Struct = View.GetScriptStruct();
		return Struct && View.GetMemory() && Struct->IsChildOf(FTheatreSectionBase::StaticStruct())
			? reinterpret_cast<FTheatreSectionBase*>(View.GetMemory())
			: nullptr;
	}

	UTheatreShots* MakeShot(const TCHAR* Name, float Duration, TArray<FString> Prims, const TCHAR* ActiveCamera)
	{
		UTheatreShots* Shot = NewObject<UTheatreShots>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UTheatreShots::StaticClass(), FName(FString(TEXT("UassetExportTest_")) + Name)), RF_Transient);
		Shot->ShotName = FName(Name);
		Shot->ShotStartFrame = FFrameNumber(1001);
		Shot->ShotDuration = Duration;
		Shot->ShotPrims = MoveTemp(Prims);
		Shot->ActiveCamera = ActiveCamera;
		return Shot;
	}

	UTheatreScene* MakeScene(const TArray<TObjectPtr<UTheatreShots>>& Shots)
	{
		UTheatreScene* Scene = NewObject<UTheatreScene>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UTheatreScene::StaticClass(), FName(TEXT("UassetExportTest_sq78_master"))), RF_Transient);
		Scene->SetSceneName(FName(TEXT("sq78_master")));
		Scene->ReplaceShots(Shots);
		return Scene;
	}

	/** The scene the golden file describes (theatre_py tests/fixtures/uasset_export_sq78_v1.json). */
	UTheatreScene* GoldenScene()
	{
		const FString Wp = Abs(TEXT("sh010/takes/crate/waypoint/waypoint_v001/sq78_sh010_crate_waypoint_v001.usda"));
		const FString AnimFile = Abs(TEXT("sh010/takes/crate/anim/anim_v001/sq78_sh010_crate_anim_v001.usda"));

		UTheatreShots* Sh010 = MakeShot(TEXT("sh010"), 2.f, {CamA, CamB, Crate, Manny}, CamA);
		Sh010->ActorTakes.Add(MakeTake<UTheatreWaypointTake>(Sh010, TEXT("TheatreWaypointTake_0"), TEXT("Path 1"), Crate, false, true, Wp,
			{Section(1, TEXT("Waypoint"), 1001, 1048)}, {Wp}));

		// An anim take as the uasset holds one: built like a disk take, then given its stored file and section.
		UTheatreAnimTake* Anim = NewObject<UTheatreAnimTake>(Sh010, FName(TEXT("TheatreAnimTake_0")), RF_Transient);
		FTheatreSceneDataAnimFile AnimSource;
		AnimSource.File = AnimFile;
		AnimSource.Prim = Crate;
		AnimSource.Name = TEXT("Anim 1");
		AnimSource.bActive = false;
		Anim->InitFromDiskReadOnly(AnimSource, Sh010, false);
		Anim->SetTakeFilePath(AnimFile);
		if (FTheatreSectionBase* S = SectionOf(*Anim, 0))
		{
			S->SectionId = Id(2);
			S->Name = FName(TEXT("sq78_sh010_crate_anim_v001"));
			S->StartFrame = FFrameNumber(1001);
			S->EndFrame = FFrameNumber(1048);
		}
		Sh010->ActorTakes.Add(Anim);

		Sh010->CameraTakes.Add(MakeTake<UTheatreCameraTake>(Sh010, TEXT("TheatreCameraTake_0"), TEXT("Take 1"), CamA, true, true,
			Abs(TEXT("sh010/takes/cam_a/niepce/niepce_v001/sq78_sh010_cam_a_niepce_v001.usda")), {Section(3, TEXT("Niepce"), 1001, 1040)}));
		Sh010->CameraTakes.Add(MakeTake<UTheatreCameraTake>(Sh010, TEXT("TheatreCameraTake_1"), TEXT("Take 2"), CamA, true, false,
			Abs(TEXT("sh010/takes/cam_a/controller/controller_v001/sq78_sh010_cam_a_controller_v001.usda")), {Section(4, TEXT("Controller"), 1001, 1048)}));
		// Stored with backslashes: exported with forward slashes.
		Sh010->CameraTakes.Add(MakeTake<UTheatreCameraTake>(Sh010, TEXT("TheatreCameraTake_2"), TEXT("Take 4"), CamA, true, false,
			Abs(TEXT("sh010/takes/cam_a/controller/controller_v009/sq78_sh010_cam_a_controller_v009.usda")).Replace(TEXT("/"), TEXT("\\")),
			{Section(5, TEXT("Controller"), 1010, 1030)}));
		Sh010->CameraTakes.Add(MakeTake<UTheatreCameraTake>(Sh010, TEXT("TheatreCameraTake_3"), TEXT("Empty"), CamA, true, false, FString(), {}));
		Sh010->CameraTakes.Add(MakeTake<UTheatreVCamTake>(Sh010, TEXT("TheatreVCamTake_0"), TEXT("VCam 1"), CamB, true, true,
			Abs(TEXT("sh010/takes/cam_b/vcam/vcam_v001/sq78_sh010_cam_b_vcam_v001.usda")), {Section(6, TEXT("VCam"), 1001, 1048)}));

		UTheatreShots* Sh020 = MakeShot(TEXT("sh020"), 0.96875f, {CamB}, CamB);
		Sh020->CameraTakes.Add(MakeTake<UTheatreCameraTake>(Sh020, TEXT("TheatreCameraTake_0"), TEXT("Odd"), CamB, false, false, FString(), {}));

		UTheatreShots* Sh030 = MakeShot(TEXT("sh030"), 1.f, {CamA}, CamA);
		Sh030->CameraTakes.Add(MakeTake<UTheatreCameraTake>(Sh030, TEXT("TheatreCameraTake_0"), TEXT("Deleted shot take"), CamA, true, false, FString(), {}));

		return MakeScene({Sh010, Sh020, Sh030});
	}

	bool LoadGolden(FAutomationTestBase& Test, const TCHAR* FileName, FString& Out)
	{
		const FString Root = FPlatformMisc::GetEnvironmentVariable(TEXT("THEATRE_PY_API"));
		if (Root.IsEmpty())
		{
			Test.AddError(TEXT("THEATRE_PY_API is not set: the golden export lives in theatre_py (tests/fixtures)."));
			return false;
		}
		const FString Path = FPaths::Combine(Root, TEXT("theatre_py"), TEXT("tests"), TEXT("fixtures"), FileName);
		if (!FFileHelper::LoadFileToString(Out, *Path))
		{
			Test.AddError(FString::Printf(TEXT("cannot read the golden export %s"), *Path));
			return false;
		}
		return true;
	}

	/** Byte comparison, reporting the first differing line. */
	void TestSameText(FAutomationTestBase& Test, const TCHAR* What, const FString& Got, const FString& Want)
	{
		if (Got.Equals(Want, ESearchCase::CaseSensitive))
		{
			return;
		}
		TArray<FString> GotLines, WantLines;
		Got.ParseIntoArray(GotLines, TEXT("\n"), /*CullEmpty*/ false);
		Want.ParseIntoArray(WantLines, TEXT("\n"), /*CullEmpty*/ false);
		for (int32 Line = 0; Line < FMath::Max(GotLines.Num(), WantLines.Num()); ++Line)
		{
			const FString G = GotLines.IsValidIndex(Line) ? GotLines[Line] : TEXT("<end>");
			const FString W = WantLines.IsValidIndex(Line) ? WantLines[Line] : TEXT("<end>");
			if (!G.Equals(W, ESearchCase::CaseSensitive))
			{
				Test.AddError(FString::Printf(TEXT("%s: line %d differs\n  exported: [%s]\n  golden:   [%s]"), What, Line + 1, *G, *W));
				return;
			}
		}
		Test.AddError(FString::Printf(TEXT("%s: differs (line endings or a trailing newline)"), What));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreUassetExportGoldenTest,
	"Theatre.SceneData.UassetExport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreUassetExportGoldenTest::RunTest(const FString&)
{
	using namespace TheatreUassetExportTests;

	FString Golden;
	if (LoadGolden(*this, TEXT("uasset_export_sq78_v1.json"), Golden))
	{
		TArray<FString> Notes;
		int32 NumShots = 0;
		const FString Json = TheatreSceneData::BuildUassetExportJson(GoldenScene(), TEXT("sq78"), SeqDir, &Notes, &NumShots);
		TestSameText(*this, TEXT("golden export"), Json, Golden);
		TestEqual(TEXT("three shots"), NumShots, 3);
		TestEqual(TEXT("nothing repaired"), Notes.Num(), 0);
		for (const FString& Note : Notes)
		{
			AddInfo(Note);
		}
	}

	FString GoldenEmpty;
	if (LoadGolden(*this, TEXT("uasset_export_sq78_empty_v1.json"), GoldenEmpty))
	{
		TestSameText(*this, TEXT("empty scene uasset"), TheatreSceneData::BuildUassetExportJson(MakeScene({}), TEXT("sq78"), SeqDir), GoldenEmpty);
		TestSameText(*this, TEXT("no scene object"), TheatreSceneData::BuildUassetExportJson(nullptr, TEXT("sq78"), SeqDir), GoldenEmpty);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreUassetExportRulesTest,
	"Theatre.SceneData.UassetExportRules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreUassetExportRulesTest::RunTest(const FString&)
{
	using namespace TheatreUassetExportTests;
	using namespace TheatreSceneData;

	// Python's repr(float).
	TestEqual(TEXT("2.0"), FormatPythonFloat(2.0), FString(TEXT("2.0")));
	TestEqual(TEXT("0.96875"), FormatPythonFloat(0.96875), FString(TEXT("0.96875")));
	TestEqual(TEXT("0.1"), FormatPythonFloat(0.1), FString(TEXT("0.1")));
	TestEqual(TEXT("1e-05"), FormatPythonFloat(1e-5), FString(TEXT("1e-05")));
	TestEqual(TEXT("0.0001"), FormatPythonFloat(1e-4), FString(TEXT("0.0001")));
	TestEqual(TEXT("1e+16"), FormatPythonFloat(1e16), FString(TEXT("1e+16")));
	TestEqual(TEXT("1e15 positional"), FormatPythonFloat(1e15), FString(TEXT("1000000000000000.0")));
	TestEqual(TEXT("negative"), FormatPythonFloat(-1.5), FString(TEXT("-1.5")));
	TestEqual(TEXT("zero"), FormatPythonFloat(0.0), FString(TEXT("0.0")));
	TestEqual(TEXT("a C++ float of 100 frames at 24 fps, as a double"), FormatPythonFloat(static_cast<double>(100.f / 24.f)), FString(TEXT("4.166666507720947")));

	// json.dumps(ensure_ascii=False) string escapes.
	FString Controls(TEXT("a\"b\\c\n\t\r"));
	Controls.AppendChar(TCHAR(1));
	TestEqual(TEXT("escapes"), QuotePythonJsonString(Controls),FString(TEXT("\"a\\\"b\\\\c\\n\\t\\r\\u0001\"")));
	TestEqual(TEXT("non-ASCII kept raw"), QuotePythonJsonString(TEXT("caf\u00e9 / x")), FString(TEXT("\"caf\u00e9 / x\"")));

	// Paths: relative to the sequence, forward slashes, the stored case kept; outside stays absolute (theatre_py refuses it).
	TestEqual(TEXT("inside"), ExportFilePath(SeqDir, Abs(TEXT("sh010/Takes/A.usda"))), FString(TEXT("./sh010/Takes/A.usda")));
	TestEqual(TEXT("backslashes, other drive-letter case"),
		ExportFilePath(SeqDir, TEXT("c:\\TheatreExportTest\\publish\\sequences\\SQ78\\sh010\\a.usda")), FString(TEXT("./sh010/a.usda")));
	TestEqual(TEXT("sequence dir given with a trailing slash"), ExportFilePath(FString(SeqDir) + TEXT("/"), Abs(TEXT("sh010/a.usda"))), FString(TEXT("./sh010/a.usda")));
	TestEqual(TEXT("outside"), ExportFilePath(SeqDir, TEXT("D:/cache/a.usda")), FString(TEXT("D:/cache/a.usda")));
	TestEqual(TEXT("a sibling sharing the prefix is outside"),
		ExportFilePath(SeqDir, TEXT("C:/TheatreExportTest/publish/sequences/sq78_old/a.usda")), FString(TEXT("C:/TheatreExportTest/publish/sequences/sq78_old/a.usda")));
	TestEqual(TEXT("empty"), ExportFilePath(SeqDir, TEXT("")), FString());

	// Values theatre_py's strict reader would refuse for the WHOLE file are repaired or left out, each noted.
	UTheatreShots* Shot = MakeShot(TEXT("sh010"), 2.f, {CamA, TEXT("cam_a"), TEXT("/world/bad path")}, TEXT("not/a/prim"));
	Shot->ShotDuration = std::numeric_limits<float>::quiet_NaN();
	Shot->CameraTakes.Add(nullptr);
	Shot->CameraTakes.Add(MakeTake<UTheatreCameraTake>(Shot, TEXT("TheatreCameraTake_0"), TEXT("No prim"), TEXT(""), true, false, FString(), {}));
	UTheatreCameraTake* Repaired = MakeTake<UTheatreCameraTake>(Shot, TEXT("TheatreCameraTake_1"), TEXT("Repaired"), CamA, true, false, FString(),
		{Section(1, TEXT("No id"), 1001, 1010), Section(3, TEXT("A"), 1001, 1010), Section(3, TEXT("Same id"), 1011, 1020),
			Section(9, TEXT("Backwards"), 1020, 1010)});
	if (FTheatreSectionBase* S = SectionOf(*Repaired, 0))
	{
		S->SectionId = FGuid();	   // saved before SectionId existed
	}
	Shot->CameraTakes.Add(Repaired);
	Shot->CameraTakes.Add(Repaired);	   // the same object listed twice
	UTheatreShots* Twin = MakeShot(TEXT("sh010"), 1.f, {}, TEXT(""));	   // a repeated shot name
	UTheatreShots* NoName = MakeShot(TEXT(""), 1.f, {}, TEXT(""));
	NoName->ShotName = NAME_None;
	UTheatreScene* Scene = MakeScene({Shot, nullptr, Twin, NoName});

	TArray<FString> Notes;
	int32 NumShots = 0;
	const FString Json = BuildUassetExportJson(Scene, TEXT("sq78"), SeqDir, &Notes, &NumShots);
	TestEqual(TEXT("one shot exported"), NumShots, 1);
	TestTrue(TEXT("NaN duration exported as 0.0"), Json.Contains(TEXT("\"shot_duration_seconds\": 0.0,")));
	TestTrue(TEXT("the valid ShotPrims entry is kept"), Json.Contains(FString::Printf(TEXT("\"shot_prims\": [\n        \"%s\"\n      ],"), CamA)));
	TestFalse(TEXT("a relative prim is left out"), Json.Contains(TEXT("\"cam_a\"")));
	TestFalse(TEXT("an invalid prim path is left out"), Json.Contains(TEXT("bad path")));
	TestTrue(TEXT("a bad ActiveCamera is exported as null"), Json.Contains(TEXT("\"active_camera\": null,")));
	TestFalse(TEXT("a take with no prim is left out"), Json.Contains(TEXT("No prim")));
	int32 Count = 0;
	for (int32 At = Json.Find(TEXT("\"name\": \"Repaired\"")); At != INDEX_NONE; At = Json.Find(TEXT("\"name\": \"Repaired\""), ESearchCase::CaseSensitive, ESearchDir::FromStart, At + 1))
	{
		++Count;
	}
	TestEqual(TEXT("a take object listed twice is exported once"), Count, 1);
	TestFalse(TEXT("a section ending before it starts is left out"), Json.Contains(TEXT("Backwards")));
	TestFalse(TEXT("no section keeps the nil id"), Json.Contains(TEXT("00000000-0000-0000-0000-000000000000")));
	TestTrue(TEXT("the first holder of an id keeps it"), Json.Contains(Id(3).ToString(EGuidFormats::DigitsWithHyphensLower)));
	TestTrue(TEXT("the repeated id's section is still exported"), Json.Contains(TEXT("Same id")));
	TestTrue(TEXT("every repair is noted"), Notes.Num() >= 10);
	TestEqual(TEXT("repairs are deterministic (same ids on a re-run)"), BuildUassetExportJson(Scene, TEXT("sq78"), SeqDir), Json);

	// The second confirmation's text, out of a Python traceback.
	const FString Traceback = TEXT("stagelib.upgrade_scene_format: Python exception: Traceback (most recent call last):\n  File \"x.py\", line 1\n")
		TEXT("theatre_py.python.stagelib._scene_data_upgrade.UsdOnlyConfirmationRequired: USD_ONLY_CONFIRMATION_REQUIRED: No Theatre timeline data on this machine for shot(s) sh020. Upgrading builds them from USD alone.\n");
	TestEqual(TEXT("the message"), TheatreSceneFormat::ExtractUsdOnlyMessage(Traceback),
		FString(TEXT("No Theatre timeline data on this machine for shot(s) sh020. Upgrading builds them from USD alone.")));
	TestEqual(TEXT("any other failure"), TheatreSceneFormat::ExtractUsdOnlyMessage(TEXT("RuntimeError: could not save master")), FString());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneFormatSequenceDirTest,
	"Theatre.SceneFormat.SequenceDir",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneFormatSequenceDirTest::RunTest(const FString&)
{
	// theatre_py find_sequence_dir's rule (D/master/{D}_master.usda), on real files in the automation transient folder.
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("TheatreSequenceDirTest"));
	const FString Seq = Root / TEXT("publish/sequences/sq78");
	IFileManager::Get().DeleteDirectory(*Root, /*RequireExists*/ false, /*Tree*/ true);
	FFileHelper::SaveStringToFile(TEXT("#usda 1.0\n"), *(Seq / TEXT("master/sq78_master.usda")));
	FFileHelper::SaveStringToFile(TEXT("#usda 1.0\n"), *(Seq / TEXT("sh010/lay/layout/v001/sq78_sh010_lay_v001.usda")));
	FFileHelper::SaveStringToFile(TEXT("#usda 1.0\n"), *(Root / TEXT("elsewhere/master/elsewhere_x.usda")));

	using TheatreSceneData::FindSequenceDir;
	TestEqual(TEXT("from a lay layer"), FindSequenceDir(Seq / TEXT("sh010/lay/layout/v001/sq78_sh010_lay_v001.usda")), Seq);
	TestEqual(TEXT("from master"), FindSequenceDir(Seq / TEXT("master/sq78_master.usda")), Seq);
	TestEqual(TEXT("from the sequence folder itself"), FindSequenceDir(Seq), Seq);
	TestEqual(TEXT("backslashes"), FindSequenceDir((Seq / TEXT("sh010")).Replace(TEXT("/"), TEXT("\\"))), Seq);
	TestEqual(TEXT("not a sequence"), FindSequenceDir(Root / TEXT("elsewhere/master/elsewhere_x.usda")), FString());
	TestEqual(TEXT("empty"), FindSequenceDir(TEXT("")), FString());

	IFileManager::Get().DeleteDirectory(*Root, /*RequireExists*/ false, /*Tree*/ true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreSceneFormatThreeTest,
	"Theatre.SceneFormat.Format3",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreSceneFormatThreeTest::RunTest(const FString&)
{
	using TheatreSceneFormat::ClassifyFormat;
	using TheatreSceneFormat::EFormatRelation;
	constexpr int32 Current = TheatreSceneFormat::CurrentVersion;

	// Slice C1: this build writes format 3 (theatre_py's SCENE_FORMAT_VERSION follows via c1_enable_format3.py).
	TestEqual(TEXT("this build writes scene format 3"), Current, 3);
	TestTrue(TEXT("a format-2 scene is offered the upgrade"), ClassifyFormat(2, Current) == EFormatRelation::Older);
	TestTrue(TEXT("legacy (no stamp) too"), ClassifyFormat(TheatreSceneFormat::LegacyVersion, Current) == EFormatRelation::Older);
	TestTrue(TEXT("format 3 is current: no offer, writable by format"), ClassifyFormat(3, Current) == EFormatRelation::Current);
	// Newer than this build: opened READ-ONLY with a notice (OfferUpgradeIfOlder), never upgraded down, never saved.
	TestTrue(TEXT("format 4 is newer: read-only"), ClassifyFormat(4, Current) == EFormatRelation::Newer);
	TestTrue(TEXT("a non-int / missing master: unknown, never upgraded"), ClassifyFormat(INDEX_NONE, Current) == EFormatRelation::Unknown);
	return true;
}

#endif	  // WITH_DEV_AUTOMATION_TESTS
