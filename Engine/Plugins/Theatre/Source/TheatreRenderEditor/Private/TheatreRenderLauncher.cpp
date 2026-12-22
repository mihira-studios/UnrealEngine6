// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreRenderLauncher.h"

#include "TheatreClipWindows.h"
#include "TheatreRenderSettings.h"
#include "TheatreRenderUsdChecks.h"
#include "TheatreStageSettings.h"
#include "TheatreTagPalette.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreScene.h"
#include "TimelineObjects/TheatreShots.h"

#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealUSDWrapper.h"
#include "USDStageActor.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/UsdStage.h"
#include "Widgets/Notifications/SNotificationList.h"

namespace
{
	// Theatre conventions the manifest records (update_master_clips authors set1 on /world; doc 57 §4).
	const TCHAR* ClipSetName = TEXT("set1");
	const TCHAR* ClipPrimPath = TEXT("/world");
	const TCHAR* GameModePath = TEXT("/Script/TheatreRender.TheatreRenderGameMode");

	constexpr double PollIntervalSeconds = 0.5;     // 2 Hz (doc 57 §10)
	constexpr double CancelKillSeconds = 60.0;      // then TerminateProc (doc 57 §10)
	/** Explicit-mode aspect mismatch beyond this warns (V14c). FitWidth rounding on sc_01 is 0.13%. */
	constexpr double AspectTolerance = 0.005;

	FString Normalized(FString Path)
	{
		FPaths::NormalizeFilename(Path);
		FPaths::CollapseRelativeDirectories(Path);
		return Path;
	}

	/** InPath relative to InRoot ("a/b/c"), or empty if it is not under InRoot. */
	FString RelativeTo(const FString& InRoot, const FString& InPath)
	{
		const FString Root = Normalized(InRoot) / TEXT("");
		const FString Path = Normalized(InPath);
		return Path.StartsWith(Root, ESearchCase::IgnoreCase) ? Path.RightChop(Root.Len()) : FString();
	}

	FString LatestVersionDir(const FString& InParent)
	{
		int32 Best = -1;
		FString BestName;
		IFileManager::Get().IterateDirectory(*InParent, [&](const TCHAR* Path, bool bIsDirectory)
		{
			const FString Name = FPaths::GetCleanFilename(Path);
			if (bIsDirectory && Name.Len() >= 2 && (Name[0] == TEXT('v') || Name[0] == TEXT('V')) && Name.RightChop(1).IsNumeric())
			{
				const int32 Version = FCString::Atoi(*Name.RightChop(1));
				if (Version > Best)
				{
					Best = Version;
					BestName = Name;
				}
			}
			return true;
		});
		return BestName;
	}

	TArray<FString> PurposeTokens(int32 InPurposes)
	{
		TArray<FString> Tokens = { TEXT("default") };
		if (InPurposes & static_cast<int32>(EUsdPurpose::Proxy)) { Tokens.Add(TEXT("proxy")); }
		if (InPurposes & static_cast<int32>(EUsdPurpose::Render)) { Tokens.Add(TEXT("render")); }
		if (InPurposes & static_cast<int32>(EUsdPurpose::Guide)) { Tokens.Add(TEXT("guide")); }
		return Tokens;
	}

	TArray<FString> KindTokens(int32 InKinds)
	{
		TArray<FString> Tokens;
		if (InKinds & static_cast<int32>(EUsdDefaultKind::Model)) { Tokens.Add(TEXT("model")); }
		if (InKinds & static_cast<int32>(EUsdDefaultKind::Component)) { Tokens.Add(TEXT("component")); }
		if (InKinds & static_cast<int32>(EUsdDefaultKind::Group)) { Tokens.Add(TEXT("group")); }
		if (InKinds & static_cast<int32>(EUsdDefaultKind::Assembly)) { Tokens.Add(TEXT("assembly")); }
		if (InKinds & static_cast<int32>(EUsdDefaultKind::Subcomponent)) { Tokens.Add(TEXT("subcomponent")); }
		return Tokens;
	}

	/** The live stage actor's translation settings as ADR 58 tokens (copied, never re-derived). */
	FTheatreRenderManifestStageActor StageActorToManifest(const AUsdStageActor& Actor)
	{
		FTheatreRenderManifestStageActor Out;
		Out.Purposes = PurposeTokens(Actor.PurposesToLoad);
		const FString MaterialPurpose = Actor.MaterialPurpose.IsNone() ? FString() : Actor.MaterialPurpose.ToString();
		Out.MaterialPurpose = MaterialPurpose == UnrealIdentifiers::MaterialAllPurpose ? FString() : MaterialPurpose;
		Out.RenderContext = (Actor.RenderContext == UnrealIdentifiers::UniversalRenderContext || Actor.RenderContext.IsNone())
			? FString() : Actor.RenderContext.ToString();
		Out.InitialLoadSet = Actor.InitialLoadSet == EUsdInitialLoadSet::LoadNone ? TEXT("loadNone") : TEXT("loadAll");
		Out.InterpolationType = Actor.InterpolationType == EUsdInterpolationType::Held ? TEXT("held") : TEXT("linear");
		Out.KindsToCollapse = KindTokens(Actor.KindsToCollapse);
		Out.NaniteTriangleThreshold = Actor.NaniteTriangleThreshold;
		Out.SubdivisionLevel = Actor.SubdivisionLevel;
		switch (Actor.GeometryCacheImport)
		{
		case EGeometryCacheImport::OnLoad: Out.GeometryCacheImport = TEXT("onLoad"); break;
		case EGeometryCacheImport::OnSave: Out.GeometryCacheImport = TEXT("onSave"); break;
		default:                            Out.GeometryCacheImport = TEXT("never"); break;
		}
		switch (Actor.RootMotionHandling)
		{
		case EUsdRootMotionHandling::UseMotionFromSkelRoot: Out.RootMotionHandling = TEXT("useMotionFromSkelRoot"); break;
		case EUsdRootMotionHandling::UseMotionFromSkeleton: Out.RootMotionHandling = TEXT("useMotionFromSkeleton"); break;
		default:                                             Out.RootMotionHandling = TEXT("noAdditionalRootMotion"); break;
		}
		return Out;
	}

	const TCHAR* PolicyModeToken(ETheatreRenderResolutionMode InMode)
	{
		switch (InMode)
		{
		case ETheatreRenderResolutionMode::FitHeight: return TEXT("fitHeight");
		case ETheatreRenderResolutionMode::Explicit:  return TEXT("explicit");
		default:                                       return TEXT("fitWidth");
		}
	}

	/** The child's project: -showprojectpath= (Theatre.exe B1, TheatreEditorRun.cpp:156-177), else <PackagesRoot>/<MVL_PROJECT>. */
	FString ResolveChildProject(FString& OutSource)
	{
		FString Arg;
		if (FParse::Value(FCommandLine::Get(), TEXT("showprojectpath="), Arg) && !Arg.IsEmpty())
		{
			Arg = Normalized(Arg.TrimQuotes());
			OutSource = TEXT("-showprojectpath=");
			return FPaths::GetExtension(Arg) == TEXT("uproject") ? Arg : Arg / (FPaths::GetCleanFilename(Arg) + TEXT(".uproject"));
		}
		const FString Proj = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJECT"));
		const FString PackagesRoot = UTheatreStageSettings::Get().PackagesRoot.Path;
		OutSource = TEXT("PackagesRoot/MVL_PROJECT");
		return (PackagesRoot.IsEmpty() || Proj.IsEmpty()) ? FString() : Normalized(PackagesRoot / Proj / (Proj + TEXT(".uproject")));
	}

	TSharedPtr<FJsonObject> ReadJsonFile(const FString& InPath)
	{
		FString Text;
		TSharedPtr<FJsonObject> Object;
		if (FFileHelper::LoadFileToString(Text, *InPath))
		{
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Object);
		}
		return Object;
	}

	FString JoinFirst(const TArray<FString>& InLines, int32 InMax)
	{
		TArray<FString> Shown;
		for (int32 Index = 0; Index < InLines.Num() && Index < InMax; ++Index)
		{
			Shown.Add(TEXT("- ") + InLines[Index]);
		}
		if (InLines.Num() > InMax)
		{
			Shown.Add(FString::Printf(TEXT("... and %d more (Output Log)"), InLines.Num() - InMax));
		}
		return FString::Join(Shown, TEXT("\n"));
	}
}

FTheatreRenderLauncher::~FTheatreRenderLauncher()
{
	FTSTicker::RemoveTicker(TickerHandle);
	if (ChildProcess.IsValid())
	{
		FPlatformProcess::CloseProc(ChildProcess);   // the child keeps running; it owns its own v### dirs
	}
}

bool FTheatreRenderLauncher::CanRender(FText& OutReason) const
{
	if (bRunning)
	{
		OutReason = FText::FromString(FString::Printf(TEXT("A render is already running: %s"), *ProgressText));
		return false;
	}
	return true;
}

FString FTheatreRenderLauncher::GetDefaultOutputFolder() const
{
	// {RootPath}/{proj}/renders, from the one stage actor's root ({RootPath}/{proj}/publish/sequences/{seq}/{seq}_scene.usda).
	const FString Proj = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJECT"));
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (Proj.IsEmpty() || !World)
	{
		return FString();
	}
	for (TActorIterator<AUsdStageActor> It(World); It; ++It)
	{
		const FString SceneRootAbs = Normalized(FPaths::ConvertRelativePathToFull(It->RootLayer.FilePath));
		const FString Marker = FString::Printf(TEXT("/%s/publish/sequences/"), *Proj);
		const int32 At = SceneRootAbs.Find(Marker, ESearchCase::IgnoreCase);
		if (At != INDEX_NONE)
		{
			return SceneRootAbs.Left(At) / Proj / TEXT("renders");
		}
	}
	return FString();
}

void FTheatreRenderLauncher::RequestRender(const UTheatreScene& Scene, const TArray<FName>& ShotNames, const FTheatreRenderRequest& InRequest)
{
	if (bRunning)
	{
		return;
	}
	Request = InRequest;
	ImageFormat = InRequest.Format;
	TArray<FString> Errors;
	TArray<FString> Warnings;
	TArray<FString> SavedLayers;
	if (!PrepareAndLaunch(Scene, ShotNames, Errors, Warnings, SavedLayers))
	{
		for (const FString& Error : Errors)
		{
			UE_LOG(LogTheatreRenderEditor, Error, TEXT("Render refused: %s"), *Error);
		}
		if (!SavedLayers.IsEmpty())
		{
			Warnings.Insert(FString::Printf(TEXT("%d layer(s) were saved before the refusal"), SavedLayers.Num()), 0);
		}
		ShowFailure(TEXT("Render refused"), Errors, Warnings);
		return;
	}
	for (const FString& Warning : Warnings)
	{
		UE_LOG(LogTheatreRenderEditor, Warning, TEXT("Render: %s"), *Warning);
	}
}

bool FTheatreRenderLauncher::PrepareAndLaunch(const UTheatreScene& Scene, const TArray<FName>& ShotNames, TArray<FString>& Errors,
	TArray<FString>& Warnings, TArray<FString>& SavedLayers)
{
	UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!Timeline || !World)
	{
		Errors.Add(TEXT("no editor / timeline"));
		return false;
	}

	// ---- 1. Pre-save preflight -------------------------------------------------------------------------------------
	// V1 inside a shot, only that shot renders, and the caller has already re-flattened its clip
	// (UTheatreTimeline::RefreshCurrentShotClip, 2026-12-04); from the scene view, any shots.
	const UTheatreShots* OpenShot = Timeline->GetCurrentShot();
	if (OpenShot && (ShotNames.Num() != 1 || ShotNames[0] != OpenShot->ShotName))
	{
		Errors.Add(FString::Printf(TEXT("V1: inside shot '%s' only that shot can render"), *OpenShot->ShotName.ToString()));
	}
	if (Request.Passes == ETheatreRenderPass::None)
	{
		Errors.Add(TEXT("no passes selected"));
	}
	// V2 no GenAnim bake running.
	FText CannotLeave;
	if (!Timeline->CanLeaveCurrentShot(&CannotLeave))
	{
		Errors.Add(FString::Printf(TEXT("V2: %s"), *CannotLeave.ToString()));
	}

	const FString Proj = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJECT"));
	const FString Seq = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
	if (Proj.IsEmpty() || Seq.IsEmpty())
	{
		Errors.Add(TEXT("MVL_PROJECT / MVL_SCOPE are not set (launch via mvlShell)"));
		return false;
	}

	// V3 exactly one loaded stage actor whose root is {RootPath}/{proj}/publish/sequences/{seq}/{seq}_scene.usda.
	TArray<AUsdStageActor*> StageActors;
	for (TActorIterator<AUsdStageActor> It(World); It; ++It)
	{
		StageActors.Add(*It);
	}
	if (StageActors.Num() != 1)
	{
		Errors.Add(FString::Printf(TEXT("V3: the level holds %d USD stage actor(s); the render needs exactly one"), StageActors.Num()));
		return false;
	}
	AUsdStageActor& StageActor = *StageActors[0];
	const UE::FUsdStage& UsdStage = StageActor.GetUsdStage();
	if (!UsdStage)
	{
		Errors.Add(TEXT("V3: the USD stage actor has no open stage"));
		return false;
	}
	const FString SceneRootAbs = Normalized(FPaths::ConvertRelativePathToFull(StageActor.RootLayer.FilePath));
	const FString SceneSuffix = FString::Printf(TEXT("/%s/publish/sequences/%s/%s_scene.usda"), *Proj, *Seq, *Seq);
	if (!SceneRootAbs.EndsWith(SceneSuffix, ESearchCase::IgnoreCase))
	{
		Errors.Add(FString::Printf(TEXT("V3: the stage root is '%s', not .../%s"), *SceneRootAbs, *SceneSuffix.RightChop(1)));
		return false;
	}
	const FString RootPath = SceneRootAbs.LeftChop(SceneSuffix.Len());   // e.g. C:/projects
	const FString SettingsRoot = Normalized(UTheatreStageSettings::Get().RootPath.Path);
	if (!SettingsRoot.IsEmpty() && !Normalized(SettingsRoot).Equals(RootPath, ESearchCase::IgnoreCase))
	{
		Errors.Add(FString::Printf(TEXT("V3: the stage lives under '%s' but Theatre Stage Settings RootPath is '%s'"), *RootPath, *SettingsRoot));
	}
	const FString SeqDir = FPaths::GetPath(SceneRootAbs);
	const FString ClipsAbs = SeqDir / (Seq + TEXT("_scene_clips.usda"));
	// The pipeline's render folder (ADR 59), or the folder chosen in the render menu (manifest v3, written absolute).
	const bool bCustomFolder = !Request.OutputFolder.IsEmpty()
		&& !Normalized(Request.OutputFolder).Equals(RootPath / Proj / TEXT("renders"), ESearchCase::IgnoreCase);
	RenderRoot = bCustomFolder ? Normalized(FPaths::ConvertRelativePathToFull(Request.OutputFolder)) / Seq : RootPath / Proj / TEXT("renders") / Seq;
	if (bCustomFolder && FPaths::IsRelative(Request.OutputFolder))
	{
		Errors.Add(FString::Printf(TEXT("the render folder '%s' is not an absolute path"), *Request.OutputFolder));
	}

	// Shots, by name, in scene order.
	TArray<const UTheatreShots*> SelectedShots;
	for (const FName& Name : ShotNames)
	{
		const TObjectPtr<UTheatreShots>* Found = Scene.GetShots().FindByPredicate([&Name](const TObjectPtr<UTheatreShots>& S) { return S && S->ShotName == Name; });
		if (!Found)
		{
			Errors.Add(FString::Printf(TEXT("shot '%s' is not in the scene"), *Name.ToString()));
			continue;
		}
		SelectedShots.Add(Found->Get());
	}
	if (SelectedShots.IsEmpty() && Errors.IsEmpty())
	{
		Errors.Add(TEXT("no shots selected"));
	}

	// V12 the child exe and project resolve (never GetExecutableForCommandlets(): it returns Theatre.exe under the shell).
	const FString ChildExe = Normalized(FPaths::ConvertRelativePathToFull(FPaths::EngineDir() / TEXT("Binaries/Win64/UnrealEditor.exe")));
	if (!FPaths::FileExists(ChildExe))
	{
		Errors.Add(FString::Printf(TEXT("V12: the render child '%s' is not built"), *ChildExe));
	}
	FString ProjectSource;
	const FString ChildProject = ResolveChildProject(ProjectSource);
	if (ChildProject.IsEmpty() || !FPaths::FileExists(ChildProject))
	{
		Errors.Add(FString::Printf(TEXT("V12: the project to render with ('%s', from %s) does not exist"), *ChildProject, *ProjectSource));
	}

	// The dirty-layer plan (V4). The scene ROOT is never saved; anything else dirty must live under RootPath.
	const UE::FSdfLayer SessionLayer = UsdStage.GetSessionLayer();
	TArray<UE::FSdfLayer> ToSave;
	for (const UE::FSdfLayer& Layer : UsdStage.GetUsedLayers(/*bIncludeClipLayers*/ true))
	{
		if (!Layer.IsDirty() || Layer.IsAnonymous() || Layer == SessionLayer)
		{
			continue;
		}
		const FString RealPath = Normalized(Layer.GetRealPath());
		if (RealPath.Equals(SceneRootAbs, ESearchCase::IgnoreCase))
		{
			bool bDiffers = false;
			FString Error;
			if (!TheatreRender::LiveLayerDiffersFromDiskBeyondSubLayers(Layer.GetIdentifier(), bDiffers, Error))
			{
				Errors.Add(FString::Printf(TEXT("V4: %s"), *Error));
			}
			else if (bDiffers)
			{
				Errors.Add(FString::Printf(TEXT("V4: '%s' has unsaved edits other than the scene-clips sublayer; the render reads it from disk, so they would not render"), *RealPath));
			}
			continue;   // the clips insert alone: expected, never saved
		}
		if (RelativeTo(RootPath, RealPath).IsEmpty())
		{
			Errors.Add(FString::Printf(TEXT("V4: dirty layer '%s' is outside the project root '%s'; save or revert it yourself"), *RealPath, *RootPath));
			continue;
		}
		ToSave.Add(Layer);
	}

	// V10 / V11 warnings (not rendered).
	if (World->GetPackage()->IsDirty())
	{
		Warnings.Add(TEXT("V10: the editor level has unsaved changes; the render builds its own level from the render template"));
	}
	if (SessionLayer && !SessionLayer.IsEmpty())
	{
		Warnings.Add(TEXT("V11: the session layer has opinions (e.g. outliner visibility); they are not rendered"));
	}
	// V15 (ADR 65): untagged characters/props/environments get no matte layer. A warning, never a refusal;
	// the beauty and the Cryptomatte mattes are unaffected.
	{
		TheatreRender::FColourTagCensus Census;
		FString CensusError;
		if (TheatreRender::CountColourTags(UsdStage, Census, CensusError))
		{
			constexpr int32 MaxNamed = 5;
			const auto NameList = [](const TArray<FString>& Items)
			{
				TArray<FString> Names;
				for (int32 Index = 0; Index < Items.Num() && Index < MaxNamed; ++Index)
				{
					Names.Add(Items[Index]);
				}
				const FString More = Items.Num() > MaxNamed ? FString::Printf(TEXT(" and %d more"), Items.Num() - MaxNamed) : FString();
				return FString::Join(Names, TEXT(", ")) + More;
			};

			// Same validation as the render child (CollectShotTags): a key missing from the palette, or of another kind than
			// the slot's folder, renders untagged; the user should hear that before the render, not from the comp.
			const FTheatreTagPalette& Palette = FTheatreTagPalette::Get();
			TArray<FString> Invalid;
			for (const TPair<FString, FString>& Tagged : Census.Tagged)
			{
				const FTheatreTagColour* Colour = Palette.Find(Tagged.Value);
				if (!Colour || !Colour->Kind.Equals(FTheatreTagPalette::GetSlotKind(Tagged.Key), ESearchCase::CaseSensitive))
				{
					Invalid.Add(FString::Printf(TEXT("%s = \"%s\""), *FPaths::GetCleanFilename(Tagged.Key), *Tagged.Value));
				}
			}
			if (!Invalid.IsEmpty())
			{
				Warnings.Add(FString::Printf(TEXT("V15: %d slot(s) have a colour tag that is not a valid colour for their kind (%s); they get no matte layer in the render"),
					Invalid.Num(), *NameList(Invalid)));
			}
			if (!Census.Untagged.IsEmpty())
			{
				TArray<FString> Names;
				for (const FString& Path : Census.Untagged)
				{
					Names.Add(FPaths::GetCleanFilename(Path));	// the slot name, e.g. "kattap1"
				}
				Warnings.Add(FString::Printf(TEXT("V15: %d of %d character/prop/environment slot(s) have no colour tag (%s); they get no matte layer in the render"),
					Census.Untagged.Num(), Census.NumSlots, *NameList(Names)));
			}
		}
	}

	if (!Errors.IsEmpty())
	{
		return false;
	}

	// ---- 2. V4 save -------------------------------------------------------------------------------------------------
	TArray<FString> SavedRelative;
	for (const UE::FSdfLayer& Layer : ToSave)
	{
		const FString RealPath = Normalized(Layer.GetRealPath());
		if (!Layer.Save())
		{
			Errors.Add(FString::Printf(TEXT("V4: could not save '%s'"), *RealPath));
			continue;
		}
		UE_LOG(LogTheatreRenderEditor, Display, TEXT("Render: saved dirty layer '%s'."), *RealPath);
		SavedLayers.Add(RealPath);
		SavedRelative.Add(RelativeTo(RootPath, RealPath));
	}
	if (!Errors.IsEmpty())
	{
		return false;
	}

	// ---- 3. Post-save preflight + manifest ----------------------------------------------------------------------------
	FTheatreRenderManifest Manifest;
	Manifest.RenderId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	const TSharedPtr<IPlugin> TheatrePlugin = IPluginManager::Get().FindPlugin(TEXT("Theatre"));
	Manifest.Writer.Tool = TEXT("Theatre");
	Manifest.Writer.PluginVersion = TheatrePlugin ? TheatrePlugin->GetDescriptor().VersionName : FString();
	Manifest.Writer.EngineBuild = FEngineVersion::Current().ToString();
	Manifest.Writer.WrittenUtc = FDateTime::UtcNow().ToIso8601();
	Manifest.Project.RootPath = RootPath;
	Manifest.Project.Proj = Proj;
	Manifest.Project.Scope = Seq;

	const UTheatreRenderSettings& Settings = UTheatreRenderSettings::Get();
	Manifest.World.Map = Settings.GetRenderLevelPackageName();
	Manifest.World.GameMode = GameModePath;

	Manifest.Stage.RootLayer = RelativeTo(RootPath, SceneRootAbs);
	Manifest.Stage.ClipsLayer = RelativeTo(RootPath, ClipsAbs);
	Manifest.Stage.ClipSet = ClipSetName;
	Manifest.Stage.ClipPrimPath = ClipPrimPath;
	Manifest.Stage.SavedLayers = SavedRelative;

	// V8 24 / 24, read from the saved root.
	double Tcps = 0.0, Fps = 0.0;
	FString RateError;
	if (!TheatreRender::ReadLayerTimeRates(SceneRootAbs, Tcps, Fps, RateError))
	{
		Errors.Add(FString::Printf(TEXT("V8: %s"), *RateError));
	}
	else if (Tcps != 24.0 || Fps != 24.0)
	{
		Errors.Add(FString::Printf(TEXT("V8: the scene authors %g TCPS / %g FPS; v1 renders 24 / 24 only"), Tcps, Fps));
	}
	Manifest.Stage.TimeCodesPerSecond = 24;
	Manifest.Stage.FramesPerSecond = 24;

	Manifest.StageActor = StageActorToManifest(StageActor);

	Manifest.Preset.Id = TheatreRender::PresetIdV1;
	Manifest.Preset.Movie = TEXT("none");
	Manifest.Preset.bMotionBlur = Settings.bMotionBlur;
	Manifest.Preset.ToneCurve = TEXT("disabled");
	Manifest.Preset.BeautyLayerName = TEXT("beauty");
	Manifest.Preset.DepthChannels = TEXT("Z");
	Manifest.Preset.ImageFormat = ImageFormat == ETheatreRenderImageFormat::Png ? TEXT("png") : TEXT("exr");
	// Canonical order (the manifest validator checks it).
	const TPair<ETheatreRenderPass, const TCHAR*> PassTokens[] = { { ETheatreRenderPass::Beauty, TheatreRender::PassBeauty },
		{ ETheatreRenderPass::Depth, TheatreRender::PassDepth }, { ETheatreRenderPass::Normal, TheatreRender::PassNormal },
		{ ETheatreRenderPass::Mattes, TheatreRender::PassMattes } };
	for (const TPair<ETheatreRenderPass, const TCHAR*>& Pass : PassTokens)
	{
		if (EnumHasAnyFlags(Request.Passes, Pass.Key))
		{
			Manifest.Preset.Passes.Add(Pass.Value);
		}
	}

	// V5 clip windows from the SAVED clips layer.
	TArray<FTheatreClipWindow> Windows;
	TArray<FString> ClipErrors;
	if (!TheatreRender::ReadClipWindows(ClipsAbs, ClipPrimPath, ClipSetName, Windows, ClipErrors))
	{
		for (const FString& Error : ClipErrors)
		{
			Errors.Add(FString::Printf(TEXT("V5: %s"), *Error));
		}
		return false;
	}

	const FString CameraPrim = FString::Printf(TEXT("/world/%s/cameras/cam_%s"), *Seq, *Seq);   // UTheatreTimeline::GetSceneCameraPrimPath
	const FTheatreRenderResolutionPolicy Policy = Settings.GetResolutionPolicy();
	for (const UTheatreShots* Shot : SelectedShots)
	{
		const FString Name = Shot->ShotName.ToString();
		const FString ShotDirAbs = SeqDir / Name;
		const FString ClipAbs = ShotDirAbs / TEXT("clip") / FString::Printf(TEXT("%s_%s_clip.usda"), *Seq, *Name);

		const FTheatreClipWindow* Window = TheatreRender::FindClipWindowByResolvedPath(Windows, ClipAbs);
		if (!Window)
		{
			Errors.Add(FString::Printf(TEXT("V5: shot '%s' has no clip window in scene_clips (enter and exit the shot once)"), *Name));
			continue;
		}

		// V7 the clip is newer than the shot's lay / edits layers.
		const FString LayBase = ShotDirAbs / TEXT("lay") / TEXT("layout");
		const FString Version = LatestVersionDir(LayBase);
		if (!Version.IsEmpty())
		{
			const FDateTime ClipTime = IFileManager::Get().GetTimeStamp(*ClipAbs);
			for (const FString& Layer : { FString::Printf(TEXT("%s_%s_lay_%s.usda"), *Seq, *Name, *Version),
										  FString::Printf(TEXT("%s_%s_lay_%s_edits.usda"), *Seq, *Name, *Version) })
			{
				const FString LayerAbs = LayBase / Version / Layer;
				const FDateTime LayerTime = IFileManager::Get().GetTimeStamp(*LayerAbs);
				if (LayerTime != FDateTime::MinValue() && LayerTime > ClipTime)
				{
					Errors.Add(FString::Printf(TEXT("V7: shot '%s': '%s' is newer than its clip; enter and exit the shot to refresh it"), *Name, *Layer));
				}
			}
		}

		// V6 cameras: ActiveCamera on the shot root; cam_<scope> baked into the clip.
		FString CameraError;
		const FString ShotRoot = ShotDirAbs / FString::Printf(TEXT("%s_%s.usda"), *Seq, *Name);
		if (Shot->ActiveCamera.IsEmpty())
		{
			Errors.Add(FString::Printf(TEXT("V6: shot '%s' has no active camera"), *Name));
		}
		else if (!TheatreRender::IsCameraOnStage(ShotRoot, Shot->ActiveCamera, CameraError))
		{
			Errors.Add(FString::Printf(TEXT("V6: shot '%s': %s"), *Name, *CameraError));
		}
		if (!TheatreRender::LayerHasTimeSamplesOnPrim(ClipAbs, CameraPrim, CameraError))
		{
			Errors.Add(FString::Printf(TEXT("V6: shot '%s': %s"), *Name, *CameraError));
		}

		// V14 resolution from cam_<scope>'s filmback at the shot's first frame, on the live composed stage. Inside a shot
		// the live stage holds the shot's lay, not the clips, so read the active camera (what the bake copies onto
		// cam_<scope>) over the shot's own frames instead.
		TheatreRender::FCameraFilmback Filmback;
		double Aspect = 16.0 / 9.0;
		const bool bReadOpenShot = OpenShot != nullptr;
		const FString FilmbackPrim = bReadOpenShot ? Shot->ActiveCamera : CameraPrim;
		if (!TheatreRender::ReadCameraFilmback(UsdStage, FilmbackPrim, bReadOpenShot ? Window->LocalRange : Window->StageRange, Filmback, CameraError))
		{
			Errors.Add(FString::Printf(TEXT("V14: shot '%s': %s"), *Name, *CameraError));
			continue;
		}
		if (Filmback.bTimeVarying)
		{
			Errors.Add(FString::Printf(TEXT("V14: shot '%s': the camera's aperture changes within the shot; one image sequence has one size"), *Name));
			continue;
		}
		if (!Filmback.bAuthored || Filmback.HorizontalAperture <= 0.0 || Filmback.VerticalAperture <= 0.0)
		{
			Warnings.Add(FString::Printf(TEXT("V14: shot '%s': no usable filmback on %s; using 16:9"), *Name, *FilmbackPrim));
		}
		else
		{
			Aspect = Filmback.Aspect();
		}
		FIntPoint Resolution;
		FString ResolutionError;
		if (!TheatreRender::ResolveOutputResolution(Policy, Aspect, 1.0, Resolution, ResolutionError))
		{
			Errors.Add(FString::Printf(TEXT("V14: shot '%s': %s"), *Name, *ResolutionError));
			continue;
		}
		if (Policy.Mode == ETheatreRenderResolutionMode::Explicit
			&& FMath::Abs(static_cast<double>(Resolution.X) / Resolution.Y - Aspect) / Aspect > AspectTolerance)
		{
			Warnings.Add(FString::Printf(TEXT("V14: shot '%s': explicit %dx%d does not match the camera aspect %.3f; it will letterbox"),
				*Name, Resolution.X, Resolution.Y, Aspect));
		}

		FTheatreRenderManifestShot& Entry = Manifest.Shots.AddDefaulted_GetRef();
		Entry.Name = Name;
		Entry.ShotDir = RelativeTo(RootPath, ShotDirAbs);
		Entry.Clip.AssetPath = Window->AssetPath;
		Entry.Clip.Index = Window->Index;
		Entry.StageRange = Window->StageRange;
		Entry.LocalRange = Window->LocalRange;
		Entry.Camera.RenderPrimPath = CameraPrim;
		Entry.Camera.SourceActiveCamera = Shot->ActiveCamera;
		Entry.Output.Resolution = Resolution;
		Entry.Output.ResolutionPolicy.Mode = PolicyModeToken(Policy.Mode);
		Entry.Output.ResolutionPolicy.Anchor = Policy.Anchor;
		Entry.Output.ResolutionPolicy.bRoundToEven = Policy.bRoundToEven;
		Entry.Output.ResolutionPolicy.FilmbackAspect = Aspect;
	}
	if (!Errors.IsEmpty())
	{
		return false;
	}

	// ---- 4. Claim every shot, THEN write the manifest into each (ADR 59; 2026-10-01 ordering fix) ---------------------
	Shots.Reset();
	for (FTheatreRenderManifestShot& Entry : Manifest.Shots)
	{
		FString VersionDir;
		FString ClaimError;
		if (!TheatreRender::ClaimVersionDir(RenderRoot / Entry.Name, Manifest.RenderId, VersionDir, ClaimError))
		{
			Errors.Add(FString::Printf(TEXT("V9: shot '%s': %s"), *Entry.Name, *ClaimError));
			continue;
		}
		Entry.OutputDir = bCustomFolder ? Normalized(VersionDir) : RelativeTo(RootPath, VersionDir);
		FShotRun& Run = Shots.AddDefaulted_GetRef();
		Run.Name = Entry.Name;
		Run.OutputDir = VersionDir;
		Run.FramesTotal = Entry.LocalRange.Num();
	}
	if (!Errors.IsEmpty())
	{
		return false;   // claimed versions stay (never reused or deleted, ADR 59); none has a manifest, so none renders
	}

	// The writer's output must pass the reader the child runs (catches a writer bug before anything launches).
	const FString ManifestText = TheatreRender::WriteManifest(Manifest);
	FTheatreRenderManifest RoundTrip;
	TArray<FString> ManifestErrors;
	if (!TheatreRender::ParseManifest(ManifestText, RoundTrip, ManifestErrors))
	{
		for (const FString& Error : ManifestErrors)
		{
			Errors.Add(FString::Printf(TEXT("manifest: %s"), *Error));
		}
		return false;
	}
	for (const FShotRun& Run : Shots)
	{
		if (!FFileHelper::SaveStringToFile(ManifestText, *(Run.OutputDir / TEXT("render_manifest.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			Errors.Add(FString::Printf(TEXT("could not write the manifest into '%s'"), *Run.OutputDir));
		}
	}
	if (!Errors.IsEmpty())
	{
		return false;
	}

	// ---- 5. Launch ---------------------------------------------------------------------------------------------------
	ManifestDir = Shots[0].OutputDir;
	TArray<FString> PluginNames;
	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetEnabledPlugins())
	{
		PluginNames.Add(Plugin->GetName());
	}
	PluginNames.Sort();
	// -EnablePlugins (PluginManager.cpp:1546): the child mounts at least everything this editor does (plugin parity,
	// 2026-10-01: Theatre.exe mounts 11 plugins cor.uproject does not).
	const FString Args = FString::Printf(
		TEXT("\"%s\" \"-TheatreRenderManifest=%s\" -EnablePlugins=%s -nosplash -unattended \"-abslog=%s\" \"-ini:Engine:[/Script/PythonScriptPlugin.PythonScriptPluginSettings]:bRunPipInstallOnStartup=False\""),
		*ChildProject, *(ManifestDir / TEXT("render_manifest.json")), *FString::Join(PluginNames, TEXT(",")), *(ManifestDir / TEXT("render.log")));

	UE_LOG(LogTheatreRenderEditor, Display, TEXT("Render %s: %d shot(s) as %s, project '%s' (from %s), child '%s'."), *Manifest.RenderId, Shots.Num(),
		*Manifest.Preset.ImageFormat.ToUpper(), *ChildProject, *ProjectSource, *ChildExe);
	UE_LOG(LogTheatreRenderEditor, Display, TEXT("Render command line: \"%s\" %s"), *ChildExe, *Args);

	uint32 ProcessId = 0;
	ChildProcess = FPlatformProcess::CreateProc(*ChildExe, *Args, /*bLaunchDetached*/ true, /*bLaunchHidden*/ false,
		/*bLaunchReallyHidden*/ false, &ProcessId, /*PriorityModifier*/ 0, /*OptionalWorkingDirectory*/ nullptr, /*PipeWriteChild*/ nullptr);
	if (!ChildProcess.IsValid())
	{
		Errors.Add(FString::Printf(TEXT("could not start '%s'"), *ChildExe));
		return false;
	}

	bRunning = true;
	bCancelRequested = false;
	StartSeconds = FPlatformTime::Seconds();
	LastPollSeconds = 0.0;
	ProgressText = FString::Printf(TEXT("starting (%d shot(s))"), Shots.Num());

	FNotificationInfo Info(FText::FromString(FString::Printf(TEXT("Rendering %d shot(s) as %s: starting..."), Shots.Num(), *Manifest.Preset.ImageFormat.ToUpper())));
	Info.bFireAndForget = false;
	Info.bUseThrobber = true;
	Info.FadeOutDuration = 1.0f;
	Info.ButtonDetails.Add(FNotificationButtonInfo(FText::FromString(TEXT("Cancel")), FText::FromString(TEXT("Stop the render after the current frame")),
		FSimpleDelegate::CreateRaw(this, &FTheatreRenderLauncher::RequestCancel), SNotificationItem::CS_Pending));
	Notification = FSlateNotificationManager::Get().AddNotification(Info);
	if (Notification)
	{
		Notification->SetCompletionState(SNotificationItem::CS_Pending);
	}
	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FTheatreRenderLauncher::Tick), 0.0f);
	UE_LOG(LogTheatreRenderEditor, Display, TEXT("Render %s launched (pid %u); %d warning(s)."), *Manifest.RenderId, ProcessId, Warnings.Num());
	return true;
}

bool FTheatreRenderLauncher::Tick(float /*InDeltaTime*/)
{
	if (!bRunning)
	{
		return false;
	}
	const double Now = FPlatformTime::Seconds();
	if (Now - LastPollSeconds < PollIntervalSeconds)
	{
		return true;
	}
	LastPollSeconds = Now;

	// Progress: the first shot whose status says rendering. An unreadable status file is "no update" (doc 57 §10).
	for (int32 Index = 0; Index < Shots.Num(); ++Index)
	{
		const TSharedPtr<FJsonObject> Status = ReadJsonFile(Shots[Index].OutputDir / TEXT("render_status.json"));
		if (Status && Status->GetStringField(TEXT("state")) == TEXT("rendering"))
		{
			ProgressText = FString::Printf(TEXT("%s (%d/%d) frame %d/%d"), *Shots[Index].Name, Index + 1, Shots.Num(),
				static_cast<int32>(Status->GetNumberField(TEXT("frame"))), Shots[Index].FramesTotal);
			break;
		}
	}
	if (Notification)
	{
		Notification->SetText(FText::FromString(FString::Printf(TEXT("%s: %s"), bCancelRequested ? TEXT("Cancelling") : TEXT("Rendering"), *ProgressText)));
	}

	if (!FPlatformProcess::IsProcRunning(ChildProcess))
	{
		Finish();
		return false;
	}
	if (bCancelRequested && Now > CancelDeadline)
	{
		UE_LOG(LogTheatreRenderEditor, Warning, TEXT("Render did not stop within %.0f s of cancel; terminating the child."), CancelKillSeconds);
		FPlatformProcess::TerminateProc(ChildProcess, /*KillTree*/ true);
		for (const FShotRun& Run : Shots)
		{
			const TSharedPtr<FJsonObject> Status = ReadJsonFile(Run.OutputDir / TEXT("render_status.json"));
			const FString State = Status ? Status->GetStringField(TEXT("state")) : FString();
			if (State != TEXT("complete") && State != TEXT("failed") && State != TEXT("cancelled"))
			{
				// doc 57 §10: the editor records state=killed for whatever the child could not finish.
				FFileHelper::SaveStringToFile(FString::Printf(TEXT("{ \"state\": \"killed\", \"updatedUtc\": \"%s\", \"message\": \"terminated %.0f s after cancel\" }"),
					*FDateTime::UtcNow().ToIso8601(), CancelKillSeconds), *(Run.OutputDir / TEXT("render_status.json")));
			}
		}
		Finish();
		return false;
	}
	return true;
}

void FTheatreRenderLauncher::RequestCancel()
{
	if (!bRunning || bCancelRequested)
	{
		return;
	}
	bCancelRequested = true;
	CancelDeadline = FPlatformTime::Seconds() + CancelKillSeconds;
	FFileHelper::SaveStringToFile(FString(), *(ManifestDir / TEXT("cancel.request")));
	UE_LOG(LogTheatreRenderEditor, Display, TEXT("Render cancel requested (%s)."), *(ManifestDir / TEXT("cancel.request")));
}

void FTheatreRenderLauncher::Finish()
{
	int32 ExitCode = -1;
	FPlatformProcess::GetProcReturnCode(ChildProcess, &ExitCode);
	FPlatformProcess::CloseProc(ChildProcess);
	ChildProcess = FProcHandle();
	bRunning = false;

	// render_result.json is the success signal; the exit code is secondary (ADR 59).
	int32 Complete = 0;
	TArray<FString> Problems;
	for (const FShotRun& Run : Shots)
	{
		const TSharedPtr<FJsonObject> Result = ReadJsonFile(Run.OutputDir / TEXT("render_result.json"));
		const FString Status = Result ? Result->GetStringField(TEXT("status")) : FString(TEXT("no result"));
		if (Status == TEXT("complete"))
		{
			++Complete;
			continue;
		}
		const FString Reason = Result ? Result->GetStringField(TEXT("reason")) : FString(TEXT("the child left no render_result.json"));
		Problems.Add(FString::Printf(TEXT("%s: %s%s%s"), *Run.Name, *Status, Reason.IsEmpty() ? TEXT("") : TEXT(" - "), *Reason));
	}

	const double Seconds = FPlatformTime::Seconds() - StartSeconds;
	const bool bAllComplete = Complete == Shots.Num();
	const FString Summary = bAllComplete
		? FString::Printf(TEXT("Render complete: %d shot(s) as %s in %.0f s"), Complete, ImageFormat == ETheatreRenderImageFormat::Png ? TEXT("PNG") : TEXT("EXR"), Seconds)
		: FString::Printf(TEXT("Render finished: %d of %d shot(s) complete (exit %d)\n%s"), Complete, Shots.Num(), ExitCode, *JoinFirst(Problems, 5));
	UE_LOG(LogTheatreRenderEditor, Display, TEXT("%s"), *Summary);
	for (const FString& Problem : Problems)
	{
		UE_LOG(LogTheatreRenderEditor, Error, TEXT("Render: %s"), *Problem);
	}

	// Lead, 2026-10-01: a notification with a link, never an auto-opened folder.
	const FString Folder = RenderRoot;
	if (Notification)
	{
		Notification->SetText(FText::FromString(Summary));
		Notification->SetHyperlink(FSimpleDelegate::CreateLambda([Folder]() { FPlatformProcess::ExploreFolder(*Folder); }),
			FText::FromString(TEXT("Open renders folder")));
		Notification->SetCompletionState(bAllComplete ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
		Notification->SetExpireDuration(bAllComplete ? 15.0f : 60.0f);
		Notification->ExpireAndFadeout();
		Notification.Reset();
	}
}

void FTheatreRenderLauncher::ShowFailure(const FString& InTitle, const TArray<FString>& InErrors, const TArray<FString>& InWarnings) const
{
	FString Text = FString::Printf(TEXT("%s\n%s"), *InTitle, *JoinFirst(InErrors, 6));
	if (!InWarnings.IsEmpty())
	{
		Text += FString::Printf(TEXT("\nWarnings:\n%s"), *JoinFirst(InWarnings, 3));
	}
	FNotificationInfo Info(FText::FromString(Text));
	Info.ExpireDuration = 20.0f;
	Info.bUseSuccessFailIcons = true;
	if (const TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
	{
		Item->SetCompletionState(SNotificationItem::CS_Fail);
	}
}
