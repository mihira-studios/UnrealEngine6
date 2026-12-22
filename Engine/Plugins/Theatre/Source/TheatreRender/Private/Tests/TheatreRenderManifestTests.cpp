// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "TheatreRenderManifest.h"

#if WITH_DEV_AUTOMATION_TESTS

// Plan 61 P2.1: round-trip; unknown field; wrong version; missing field; wrong type; path escape; plus the v1 semantic
// rules. Run with "Automation RunTests Theatre.Render".

namespace TheatreRenderManifestTests
{
	/** A valid v1 manifest for cor sc_01 sh004 (stage 843..963, 121 frames, 1920 x 804). */
	FTheatreRenderManifest MakeCorSh004()
	{
		FTheatreRenderManifest M;
		M.RenderId = TEXT("7c0e2f1a-0000-4000-8000-000000000001");
		M.Writer.Tool = TEXT("Theatre");
		M.Writer.PluginVersion = TEXT("1.0");
		M.Writer.EngineBuild = TEXT("5.8.2-test");
		M.Writer.WrittenUtc = TEXT("2026-10-01T10:00:00Z");
		M.Project.RootPath = TEXT("C:/projects");
		M.Project.Proj = TEXT("cor");
		M.Project.Scope = TEXT("sc_01");
		M.World.Map = TEXT("/Engine/Maps/Templates/Template_Default");
		M.World.GameMode = TEXT("/Script/TheatreRender.TheatreRenderGameMode");
		M.Stage.RootLayer = TEXT("cor/publish/sequences/sc_01/sc_01_scene.usda");
		M.Stage.ClipsLayer = TEXT("cor/publish/sequences/sc_01/sc_01_scene_clips.usda");
		M.Stage.ClipSet = TEXT("set1");
		M.Stage.ClipPrimPath = TEXT("/world");
		M.Stage.SavedLayers = { TEXT("cor/publish/sequences/sc_01/master/sc_01_master.usda") };
		M.StageActor.Purposes = { TEXT("default"), TEXT("proxy") };
		M.StageActor.MaterialPurpose = TEXT("full");
		M.StageActor.RenderContext = TEXT("");
		M.StageActor.InitialLoadSet = TEXT("loadAll");
		M.StageActor.InterpolationType = TEXT("linear");
		M.StageActor.KindsToCollapse = { TEXT("component") };
		M.StageActor.NaniteTriangleThreshold = MAX_int32;
		M.StageActor.SubdivisionLevel = 0;
		M.StageActor.GeometryCacheImport = TEXT("never");
		M.StageActor.RootMotionHandling = TEXT("noAdditionalRootMotion");
		M.Preset.Id = TheatreRender::PresetIdV1;
		M.Preset.Movie = TEXT("none");
		M.Preset.bMotionBlur = false;
		M.Preset.ToneCurve = TEXT("disabled");
		M.Preset.BeautyLayerName = TEXT("beauty");
		M.Preset.DepthChannels = TEXT("Z");
		M.Preset.ImageFormat = TEXT("exr");
		M.Preset.Passes = TheatreRender::AllPasses();

		FTheatreRenderManifestShot& S = M.Shots.AddDefaulted_GetRef();
		S.Name = TEXT("sh004");
		S.ShotDir = TEXT("cor/publish/sequences/sc_01/sh004");
		S.Clip.AssetPath = TEXT("./sh004/clip/sc_01_sh004_clip.usda");
		S.Clip.Index = 3;
		S.StageRange.First = 843;
		S.StageRange.Last = 963;
		S.LocalRange.First = 1001;
		S.LocalRange.Last = 1121;
		S.Camera.RenderPrimPath = TEXT("/world/sc_01/cameras/cam_sc_01");
		S.Camera.SourceActiveCamera = TEXT("/world/sc_01/cameras/camera1");
		S.OutputDir = TEXT("cor/renders/sc_01/sh004/v001");
		S.Output.Resolution = FIntPoint(1920, 804);
		S.Output.ResolutionPolicy.Mode = TEXT("fitWidth");
		S.Output.ResolutionPolicy.Anchor = 1920;
		S.Output.ResolutionPolicy.bRoundToEven = true;
		S.Output.ResolutionPolicy.FilmbackAspect = 24.89 / 10.41;
		return M;
	}

	TSharedPtr<FJsonObject> ToJsonObject(const FString& Text)
	{
		TSharedPtr<FJsonObject> Object;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Object);
		return Object;
	}

	FString ToText(const TSharedPtr<FJsonObject>& Object)
	{
		FString Text;
		FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Text));
		return Text;
	}

	TSharedPtr<FJsonObject> Shot0(const TSharedPtr<FJsonObject>& Root)
	{
		return Root->GetArrayField(TEXT("shots"))[0]->AsObject();
	}

	/** Parses Text and expects failure with an error containing Fragment. */
	bool ExpectRefusal(FAutomationTestBase& Test, const TCHAR* What, const FString& Text, const TCHAR* Fragment)
	{
		FTheatreRenderManifest Parsed;
		TArray<FString> Errors;
		const bool bOk = TheatreRender::ParseManifest(Text, Parsed, Errors);
		const bool bNamed = Errors.ContainsByPredicate([Fragment](const FString& Error) { return Error.Contains(Fragment); });
		Test.TestFalse(FString::Printf(TEXT("%s refuses"), What), bOk);
		Test.TestTrue(FString::Printf(TEXT("%s names '%s'; got: %s"), What, Fragment, *FString::Join(Errors, TEXT(" | "))), bNamed);
		return !bOk && bNamed;
	}

	/** Mutates a valid manifest's JSON, then expects a refusal naming Fragment. */
	void ExpectMutationRefused(FAutomationTestBase& Test, const TCHAR* What, TFunctionRef<void(const TSharedPtr<FJsonObject>&)> Mutate,
		const TCHAR* Fragment)
	{
		const TSharedPtr<FJsonObject> Root = ToJsonObject(TheatreRender::WriteManifest(MakeCorSh004()));
		Mutate(Root);
		ExpectRefusal(Test, What, ToText(Root), Fragment);
	}

	/** Mutates the struct, then expects ValidateManifest to fail naming Fragment. */
	void ExpectInvalid(FAutomationTestBase& Test, const TCHAR* What, TFunctionRef<void(FTheatreRenderManifest&)> Mutate, const TCHAR* Fragment)
	{
		FTheatreRenderManifest M = MakeCorSh004();
		Mutate(M);
		ExpectRefusal(Test, What, TheatreRender::WriteManifest(M), Fragment);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRenderManifestRoundTripTest, "Theatre.Render.Manifest.RoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRenderManifestRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace TheatreRenderManifestTests;
	const FTheatreRenderManifest Original = MakeCorSh004();
	const FString First = TheatreRender::WriteManifest(Original);

	FTheatreRenderManifest Parsed;
	TArray<FString> Errors;
	if (!TestTrue(TEXT("valid manifest parses"), TheatreRender::ParseManifest(First, Parsed, Errors)))
	{
		for (const FString& Error : Errors)
		{
			AddError(Error);
		}
		return false;
	}
	const FString Second = TheatreRender::WriteManifest(Parsed);
	TestEqual(TEXT("write -> parse -> write is byte-identical"), Second, First);
	TestEqual(TEXT("nanite threshold survives as an exact integer"), Parsed.StageActor.NaniteTriangleThreshold, MAX_int32);
	TestEqual(TEXT("filmback aspect survives exactly"), Parsed.Shots[0].Output.ResolutionPolicy.FilmbackAspect, 24.89 / 10.41);
	TestEqual(TEXT("sequence name from rootLayer"), TheatreRender::GetSequenceName(Parsed), FString(TEXT("sc_01")));
	TestTrue(TEXT("integers are written without a fraction"), First.Contains(TEXT("\"width\": 1920")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRenderManifestStrictTest, "Theatre.Render.Manifest.StrictReader",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRenderManifestStrictTest::RunTest(const FString& Parameters)
{
	using namespace TheatreRenderManifestTests;

	ExpectRefusal(*this, TEXT("not JSON"), TEXT("{ nope"), TEXT("$: not a JSON object"));

	ExpectMutationRefused(*this, TEXT("unknown top-level field"),
		[](const TSharedPtr<FJsonObject>& Root) { Root->SetStringField(TEXT("extra"), TEXT("x")); }, TEXT("$.extra: unknown field"));
	ExpectMutationRefused(*this, TEXT("unknown nested field"),
		[](const TSharedPtr<FJsonObject>& Root) { Shot0(Root)->GetObjectField(TEXT("output"))->SetBoolField(TEXT("crop"), true); },
		TEXT("$.shots[0].output.crop: unknown field"));
	ExpectMutationRefused(*this, TEXT("wrong version"),
		[](const TSharedPtr<FJsonObject>& Root) { Root->SetNumberField(TEXT("manifestVersion"), 1); }, TEXT("version 1 is not supported"));
	ExpectMutationRefused(*this, TEXT("missing version"),
		[](const TSharedPtr<FJsonObject>& Root) { Root->RemoveField(TEXT("manifestVersion")); }, TEXT("$.manifestVersion: missing"));
	ExpectMutationRefused(*this, TEXT("missing nested field"),
		[](const TSharedPtr<FJsonObject>& Root) { Root->GetObjectField(TEXT("preset"))->RemoveField(TEXT("id")); }, TEXT("$.preset.id: missing required field"));
	ExpectMutationRefused(*this, TEXT("string where an integer belongs"),
		[](const TSharedPtr<FJsonObject>& Root)
		{
			Shot0(Root)->GetObjectField(TEXT("output"))->GetObjectField(TEXT("resolution"))->SetStringField(TEXT("width"), TEXT("1920"));
		},
		TEXT("$.shots[0].output.resolution.width: expected number, got string"));
	ExpectMutationRefused(*this, TEXT("fractional frame"),
		[](const TSharedPtr<FJsonObject>& Root) { Shot0(Root)->GetObjectField(TEXT("stageRange"))->SetNumberField(TEXT("last"), 963.5); },
		TEXT("$.shots[0].stageRange.last: expected an integer"));
	ExpectMutationRefused(*this, TEXT("null value"),
		[](const TSharedPtr<FJsonObject>& Root) { Root->GetObjectField(TEXT("world"))->SetField(TEXT("gameMode"), MakeShared<FJsonValueNull>()); },
		TEXT("$.world.gameMode: expected string, got null"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRenderManifestSemanticsTest, "Theatre.Render.Manifest.Semantics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRenderManifestSemanticsTest::RunTest(const FString& Parameters)
{
	using namespace TheatreRenderManifestTests;

	// Path escape and path shapes.
	ExpectInvalid(*this, TEXT("outputDir with '..'"), [](FTheatreRenderManifest& M) { M.Shots[0].OutputDir = TEXT("cor/renders/sc_01/sh004/../v001"); }, TEXT("path escape"));
	ExpectInvalid(*this, TEXT("shotDir absolute"), [](FTheatreRenderManifest& M) { M.Shots[0].ShotDir = TEXT("C:/projects/cor/publish/sequences/sc_01/sh004"); }, TEXT("relative to project.rootPath"));
	ExpectInvalid(*this, TEXT("backslash path"), [](FTheatreRenderManifest& M) { M.Stage.ClipsLayer = TEXT("cor\\publish\\sequences\\sc_01\\sc_01_scene_clips.usda"); }, TEXT("forward slashes"));
	ExpectInvalid(*this, TEXT("relative rootPath"), [](FTheatreRenderManifest& M) { M.Project.RootPath = TEXT("projects"); }, TEXT("$.project.rootPath"));
	ExpectInvalid(*this, TEXT("outputDir under publish (pre-Q9 layout)"), [](FTheatreRenderManifest& M) { M.Shots[0].OutputDir = TEXT("cor/publish/sequences/sc_01/sh004/render/v001"); }, TEXT("ADR 59"));
	ExpectInvalid(*this, TEXT("outputDir version too short"), [](FTheatreRenderManifest& M) { M.Shots[0].OutputDir = TEXT("cor/renders/sc_01/sh004/v01"); }, TEXT("ADR 59"));
	ExpectInvalid(*this, TEXT("outputDir for another shot"), [](FTheatreRenderManifest& M) { M.Shots[0].OutputDir = TEXT("cor/renders/sc_01/sh003/v001"); }, TEXT("ADR 59"));
	ExpectInvalid(*this, TEXT("rootLayer not a scene root"), [](FTheatreRenderManifest& M) { M.Stage.RootLayer = TEXT("cor/publish/sequences/sc_01/master/sc_01_master.usda"); }, TEXT("$.stage.rootLayer"));

	// Ranges.
	ExpectInvalid(*this, TEXT("time bases disagree"), [](FTheatreRenderManifest& M) { M.Shots[0].LocalRange.Last = 1120; }, TEXT("slope exactly 1"));
	ExpectInvalid(*this, TEXT("inverted range"), [](FTheatreRenderManifest& M) { M.Shots[0].StageRange.First = 964; M.Shots[0].LocalRange.First = 1122; }, TEXT("first 964 > last 963"));

	// World, stage, preset.
	ExpectInvalid(*this, TEXT("empty game mode"), [](FTheatreRenderManifest& M) { M.World.GameMode.Empty(); }, TEXT("$.world.gameMode: must not be empty"));
	ExpectInvalid(*this, TEXT("30 fps"), [](FTheatreRenderManifest& M) { M.Stage.FramesPerSecond = 30; }, TEXT("v1 requires 24 / 24"));
	ExpectInvalid(*this, TEXT("unknown preset"), [](FTheatreRenderManifest& M) { M.Preset.Id = TEXT("theatre.shot.v2"); }, TEXT("$.preset.id"));
	ExpectInvalid(*this, TEXT("tone curve on"), [](FTheatreRenderManifest& M) { M.Preset.ToneCurve = TEXT("enabled"); }, TEXT("scene-linear"));
	ExpectInvalid(*this, TEXT("FinalImage layer name"), [](FTheatreRenderManifest& M) { M.Preset.BeautyLayerName = TEXT("FinalImage"); }, TEXT("$.preset.beautyLayerName"));
	ExpectInvalid(*this, TEXT("RGBA depth"), [](FTheatreRenderManifest& M) { M.Preset.DepthChannels = TEXT("RGBA"); }, TEXT("$.preset.depthChannels"));
	ExpectInvalid(*this, TEXT("unknown image format"), [](FTheatreRenderManifest& M) { M.Preset.ImageFormat = TEXT("PNG"); }, TEXT("$.preset.imageFormat"));

	// v3 passes and the user-chosen (absolute) render folder.
	ExpectInvalid(*this, TEXT("no passes"), [](FTheatreRenderManifest& M) { M.Preset.Passes.Empty(); }, TEXT("$.preset.passes: must name at least one pass"));
	ExpectInvalid(*this, TEXT("unknown pass"), [](FTheatreRenderManifest& M) { M.Preset.Passes = { TEXT("beauty"), TEXT("cryptomatte") }; }, TEXT("$.preset.passes[1]"));
	ExpectInvalid(*this, TEXT("passes out of order"), [](FTheatreRenderManifest& M) { M.Preset.Passes = { TEXT("depth"), TEXT("beauty") }; }, TEXT("in the order"));
	ExpectInvalid(*this, TEXT("absolute outputDir for another shot"), [](FTheatreRenderManifest& M) { M.Shots[0].OutputDir = TEXT("D:/renders/sc_01/sh003/v001"); }, TEXT("{folder}/sc_01/sh004/v###"));
	ExpectInvalid(*this, TEXT("absolute outputDir with '..'"), [](FTheatreRenderManifest& M) { M.Shots[0].OutputDir = TEXT("D:/renders/../sc_01/sh004/v001"); }, TEXT("{folder}/sc_01/sh004/v###"));
	{
		FTheatreRenderManifest M = MakeCorSh004();
		M.Preset.Passes = { TEXT("beauty"), TEXT("mattes") };
		M.Shots[0].OutputDir = TEXT("D:/client/delivery/sc_01/sh004/v002");
		FTheatreRenderManifest Parsed;
		TArray<FString> Errors;
		TestTrue(TEXT("a subset of passes and an absolute render folder parse"), TheatreRender::ParseManifest(TheatreRender::WriteManifest(M), Parsed, Errors));
		TestEqual(TEXT("passes round-trip"), Parsed.Preset.Passes.Num(), 2);
		TestEqual(TEXT("absolute outputDir round-trips"), Parsed.Shots.IsEmpty() ? FString() : Parsed.Shots[0].OutputDir, M.Shots[0].OutputDir);
	}

	// stageActor tokens.
	ExpectInvalid(*this, TEXT("purposes without default"), [](FTheatreRenderManifest& M) { M.StageActor.Purposes = { TEXT("proxy") }; }, TEXT("must contain 'default'"));
	ExpectInvalid(*this, TEXT("bitmask purpose"), [](FTheatreRenderManifest& M) { M.StageActor.Purposes.Add(TEXT("1")); }, TEXT("$.stageActor.purposes[2]"));
	ExpectInvalid(*this, TEXT("UE enum spelling"), [](FTheatreRenderManifest& M) { M.StageActor.InitialLoadSet = TEXT("LoadAll"); }, TEXT("$.stageActor.initialLoadSet"));

	// Resolution (validated, never recomputed).
	ExpectInvalid(*this, TEXT("odd height with roundToEven"), [](FTheatreRenderManifest& M) { M.Shots[0].Output.Resolution.Y = 803; }, TEXT("odd while resolutionPolicy.roundToEven"));
	ExpectInvalid(*this, TEXT("zero width"), [](FTheatreRenderManifest& M) { M.Shots[0].Output.Resolution.X = 0; }, TEXT("is not positive"));
	ExpectInvalid(*this, TEXT("unknown policy mode"), [](FTheatreRenderManifest& M) { M.Shots[0].Output.ResolutionPolicy.Mode = TEXT("FitWidth"); }, TEXT("resolutionPolicy.mode"));

	// Odd sizes are allowed when roundToEven is false.
	{
		FTheatreRenderManifest M = MakeCorSh004();
		M.Shots[0].Output.Resolution = FIntPoint(1919, 803);
		M.Shots[0].Output.ResolutionPolicy.bRoundToEven = false;
		FTheatreRenderManifest Parsed;
		TArray<FString> Errors;
		TestTrue(TEXT("odd size with roundToEven false parses"), TheatreRender::ParseManifest(TheatreRender::WriteManifest(M), Parsed, Errors));
	}

	// Shots.
	ExpectInvalid(*this, TEXT("no shots"), [](FTheatreRenderManifest& M) { M.Shots.Reset(); }, TEXT("at least one shot"));
	ExpectInvalid(*this, TEXT("same shot twice"), [](FTheatreRenderManifest& M) { const FTheatreRenderManifestShot Copy = M.Shots[0]; M.Shots.Add(Copy); }, TEXT("listed twice"));
	return true;
}

#endif	  // WITH_DEV_AUTOMATION_TESTS
