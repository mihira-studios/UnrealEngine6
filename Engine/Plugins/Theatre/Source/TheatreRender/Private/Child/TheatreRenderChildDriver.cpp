// Copyright Epic Games, Inc. All Rights Reserved.
//
// Ported from the spike's FTheatreRenderSpikeDriver (render_spike/Plugins/TheatreRenderSpike), proven by S5/S7. File:line
// citations refer to the UE 5.8.2 source tree at C:\dev\UnrealEngine.

#include "Child/TheatreRenderChildDriver.h"

#include "Child/TheatreRenderChildFiles.h"
#include "Child/TheatreRenderPngExport.h"
#include "Child/TheatreRenderShotContext.h"
#include "TheatreClipWindows.h"
#include "TheatreRender.h"

#include "CoreGlobals.h"
#include "DerivedDataCacheInterface.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Editor/EditorPerformanceSettings.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "GameFramework/GameModeBase.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealUSDWrapper.h"
#include "USDStageActor.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"
#include "Widgets/SWindow.h"

namespace
{
	// Two-way doors: tuning for an unattended run; none changes what is rendered.
	/** Core-ticker ticks of grace after GEditor + editor world + Slate exist. */
	constexpr int32 EditorInitTicks = 120;
	constexpr double EditorInitTimeoutSeconds = 600.0;
	/** Ticks to let the level switch settle before touching the new world. */
	constexpr int32 SettleTicksAfterLevel = 30;
	/** NOT a correctness wait (SetRootLayer is synchronous, research Q6): lets streaming / shader work start before PIE. */
	constexpr int32 SettleTicksAfterStage = 60;
	constexpr double PlaySessionStartTimeoutSeconds = 300.0;
	/** Per-shot ceiling; a hung render must not hang the parent forever. */
	constexpr double ShotTimeoutSeconds = 7200.0;
	/** After a timeout asks the shot to stop, wait this long for it to report. */
	constexpr double TimeoutGraceSeconds = 120.0;
	/** render_status.json at most 4 Hz (doc 57 §10). */
	constexpr double StatusIntervalSeconds = 0.25;

	const TCHAR* ShotStatusToken(int32 InStatus)
	{
		static const TCHAR* Tokens[] = { TEXT("queued"), TEXT("rendering"), TEXT("complete"), TEXT("failed"), TEXT("cancelled") };
		return InStatus >= 0 && InStatus < UE_ARRAY_COUNT(Tokens) ? Tokens[InStatus] : TEXT("?");
	}

	TSharedRef<FJsonObject> RangeToJson(const FTheatreRenderFrameRange& InRange)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetNumberField(TEXT("first"), InRange.First);
		Object->SetNumberField(TEXT("last"), InRange.Last);
		return Object;
	}

	/** USD tokens (ADR 58) -> AUsdStageActor settings. Returns false + OutError on an unknown token. */
	bool ApplyStageActorSettings(AUsdStageActor& Actor, const FTheatreRenderManifestStageActor& In, FString& OutError)
	{
		int32 Purposes = 0;   // "default" is always loaded (EUsdPurpose::Default = 0)
		for (const FString& Token : In.Purposes)
		{
			if (Token == TEXT("proxy")) { Purposes |= static_cast<int32>(EUsdPurpose::Proxy); }
			else if (Token == TEXT("render")) { Purposes |= static_cast<int32>(EUsdPurpose::Render); }
			else if (Token == TEXT("guide")) { Purposes |= static_cast<int32>(EUsdPurpose::Guide); }
			else if (Token != TEXT("default")) { OutError = FString::Printf(TEXT("unknown purpose '%s'"), *Token); return false; }
		}

		int32 Kinds = 0;
		for (const FString& Token : In.KindsToCollapse)
		{
			if (Token == TEXT("model")) { Kinds |= static_cast<int32>(EUsdDefaultKind::Model); }
			else if (Token == TEXT("component")) { Kinds |= static_cast<int32>(EUsdDefaultKind::Component); }
			else if (Token == TEXT("group")) { Kinds |= static_cast<int32>(EUsdDefaultKind::Group); }
			else if (Token == TEXT("assembly")) { Kinds |= static_cast<int32>(EUsdDefaultKind::Assembly); }
			else if (Token == TEXT("subcomponent")) { Kinds |= static_cast<int32>(EUsdDefaultKind::Subcomponent); }
			else { OutError = FString::Printf(TEXT("unknown kind '%s'"), *Token); return false; }
		}

		EUsdInitialLoadSet LoadSet;
		if (In.InitialLoadSet == TEXT("loadAll")) { LoadSet = EUsdInitialLoadSet::LoadAll; }
		else if (In.InitialLoadSet == TEXT("loadNone")) { LoadSet = EUsdInitialLoadSet::LoadNone; }
		else { OutError = FString::Printf(TEXT("unknown initialLoadSet '%s'"), *In.InitialLoadSet); return false; }

		EUsdInterpolationType Interpolation;
		if (In.InterpolationType == TEXT("linear")) { Interpolation = EUsdInterpolationType::Linear; }
		else if (In.InterpolationType == TEXT("held")) { Interpolation = EUsdInterpolationType::Held; }
		else { OutError = FString::Printf(TEXT("unknown interpolationType '%s'"), *In.InterpolationType); return false; }

		EGeometryCacheImport GeometryCache;
		if (In.GeometryCacheImport == TEXT("never")) { GeometryCache = EGeometryCacheImport::Never; }
		else if (In.GeometryCacheImport == TEXT("onLoad")) { GeometryCache = EGeometryCacheImport::OnLoad; }
		else if (In.GeometryCacheImport == TEXT("onSave")) { GeometryCache = EGeometryCacheImport::OnSave; }
		else { OutError = FString::Printf(TEXT("unknown geometryCacheImport '%s'"), *In.GeometryCacheImport); return false; }

		EUsdRootMotionHandling RootMotion;
		if (In.RootMotionHandling == TEXT("noAdditionalRootMotion")) { RootMotion = EUsdRootMotionHandling::NoAdditionalRootMotion; }
		else if (In.RootMotionHandling == TEXT("useMotionFromSkelRoot")) { RootMotion = EUsdRootMotionHandling::UseMotionFromSkelRoot; }
		else if (In.RootMotionHandling == TEXT("useMotionFromSkeleton")) { RootMotion = EUsdRootMotionHandling::UseMotionFromSkeleton; }
		else { OutError = FString::Printf(TEXT("unknown rootMotionHandling '%s'"), *In.RootMotionHandling); return false; }

		// "" = allPurpose / universal (ADR 58); UE spells those with its own identifiers.
		const FName MaterialPurpose = In.MaterialPurpose.IsEmpty() ? FName(*UnrealIdentifiers::MaterialAllPurpose) : FName(*In.MaterialPurpose);
		const FName RenderContext = In.RenderContext.IsEmpty() ? UnrealIdentifiers::UniversalRenderContext : FName(*In.RenderContext);

		// All BEFORE SetRootLayer: each setter otherwise reloads the stage (USDStageActor.cpp:2529-2821).
		Actor.SetPurposesToLoad(Purposes);
		Actor.SetKindsToCollapse(Kinds);
		Actor.SetInitialLoadSet(LoadSet);
		Actor.SetInterpolationType(Interpolation);
		Actor.SetGeometryCacheImport(GeometryCache);
		Actor.SetRootMotionHandling(RootMotion);
		Actor.SetMaterialPurpose(MaterialPurpose);
		Actor.SetRenderContext(RenderContext);
		Actor.SetNaniteTriangleThreshold(In.NaniteTriangleThreshold);
		Actor.SetSubdivisionLevel(In.SubdivisionLevel);
		return true;
	}
}

namespace TheatreRender::Child
{
	TUniquePtr<FChildDriver> FChildDriver::CreateFromCommandLine()
	{
		const TCHAR* CommandLine = FCommandLine::Get();
		FString ManifestPath;
		if (!FParse::Value(CommandLine, TEXT("TheatreRenderManifest="), ManifestPath) || ManifestPath.IsEmpty())
		{
			return nullptr;
		}
		// Test / spike hooks: the automation tests and the spike pass a DUMMY manifest only to keep Theatre's S1d guards on.
		if (FParse::Param(CommandLine, TEXT("TheatreRenderNoChild")))
		{
			UE_LOG(LogTheatreRender, Display, TEXT("Render child NOT started: -TheatreRenderNoChild."));
			return nullptr;
		}
		FString SpikeStage;
		if (FParse::Value(CommandLine, TEXT("TheatreRenderSpikeStage="), SpikeStage))
		{
			UE_LOG(LogTheatreRender, Display, TEXT("Render child NOT started: the spike driver owns this run (-TheatreRenderSpikeStage=)."));
			return nullptr;
		}

		FString Absolute = FPaths::ConvertRelativePathToFull(ManifestPath);
		FPaths::NormalizeFilename(Absolute);
		return TUniquePtr<FChildDriver>(new FChildDriver(Absolute));
	}

	FChildDriver::FChildDriver(const FString& InManifestPath)
		: ManifestPath(InManifestPath)
	{
		DriverStartSeconds = FPlatformTime::Seconds();
		Runner.OnFinished = [this](const FShotResult& InResult) { OnShotFinished(InResult); };

		// Hidden by default (lead, "6. yes": headless flashes accepted). -RenderOffscreen does NOT hide the editor on this
		// route (2026-10-01), so every Slate window is hidden each tick, notifications are suppressed (toasts re-show while
		// animating), and the not-foreground CPU throttle is turned off. In memory only, restored in the destructor.
		bHideWindows = !FParse::Param(FCommandLine::Get(), TEXT("TheatreRenderShowWindows"));
		if (bHideWindows)
		{
			if (UEditorPerformanceSettings* Perf = GetMutableDefault<UEditorPerformanceSettings>())
			{
				bPrevThrottleCPU = Perf->bThrottleCPUWhenNotForeground;
				Perf->bThrottleCPUWhenNotForeground = false;
				bOverrodeThrottle = true;
			}
			FSlateNotificationManager::Get().SetAllowNotifications(false);
		}

		// Bound from the start so a save ANYWHERE in the run is caught (Package.h:285, :288).
		PreSaveHandle = UPackage::PreSavePackageWithContextEvent.AddRaw(this, &FChildDriver::OnPreSavePackage);
		SavedHandle = UPackage::PackageSavedWithContextEvent.AddRaw(this, &FChildDriver::OnPackageSaved);

		// NEVER let the USD plugin save, or offer to save, a layer. Our root layer is deliberately dirty (the clips insert),
		// and the Save-Layers dialog preselects Save (USDStageEditorModule.cpp:62-79, :157): it would write the insert into
		// the published scene file (the lead saw that dialog on 2026-10-01). In memory only; NeverSave returns before any
		// SaveConfig (:64-67). Restored in the destructor.
		if (UUsdProjectSettings* UsdSettings = GetMutableDefault<UUsdProjectSettings>())
		{
			PrevSaveWhenClosing = UsdSettings->ShowSaveLayersDialogWhenClosing;
			PrevSaveWhenSaving = UsdSettings->ShowSaveLayersDialogWhenSaving;
			UsdSettings->ShowSaveLayersDialogWhenClosing = EUsdSaveDialogBehavior::NeverSave;
			UsdSettings->ShowSaveLayersDialogWhenSaving = EUsdSaveDialogBehavior::NeverSave;
			bOverrodeUsdSaveDialogs = true;
		}
		else
		{
			ViolationReason = TEXT("could not suppress the USD save-layers dialog (no UUsdProjectSettings)");
		}

		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FChildDriver::Tick), 0.0f);
		UE_LOG(LogTheatreRender, Display, TEXT("Render child: manifest '%s', windows %s."), *ManifestPath, bHideWindows ? TEXT("hidden") : TEXT("shown"));
	}

	FChildDriver::~FChildDriver()
	{
		FTSTicker::RemoveTicker(TickerHandle);
		if (PreSaveHandle.IsValid())
		{
			UPackage::PreSavePackageWithContextEvent.Remove(PreSaveHandle);
		}
		if (SavedHandle.IsValid())
		{
			UPackage::PackageSavedWithContextEvent.Remove(SavedHandle);
		}
		Runner.OnFinished = nullptr;
		if (bOverrodeThrottle)
		{
			if (UEditorPerformanceSettings* Perf = GetMutableDefault<UEditorPerformanceSettings>())
			{
				Perf->bThrottleCPUWhenNotForeground = bPrevThrottleCPU;
			}
		}
		if (bOverrodeUsdSaveDialogs)
		{
			if (UUsdProjectSettings* UsdSettings = GetMutableDefault<UUsdProjectSettings>())
			{
				UsdSettings->ShowSaveLayersDialogWhenClosing = PrevSaveWhenClosing;
				UsdSettings->ShowSaveLayersDialogWhenSaving = PrevSaveWhenSaving;
			}
		}
		if (bChangedMotionBlurCVar)
		{
			if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MotionBlurQuality")))
			{
				CVar->Set(PrevMotionBlurQuality, ECVF_SetByCode);
			}
		}
		// HeldRootLayer is released by its destructor. Nothing here ever saves it.
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Tick
	// ---------------------------------------------------------------------------------------------------------------

	bool FChildDriver::Tick(float /*InDeltaTime*/)
	{
		// Editor calls below pump Slate and can re-enter the core ticker (a nested tick mid-level-switch crashed in SaveWorld
		// during the spike). Skip nested ticks.
		if (bInTick)
		{
			return true;
		}
		TGuardValue<bool> InTickGuard(bInTick, true);

		HideWindows();

		if (State == EState::Done || IsEngineExitRequested())
		{
			return false;
		}
		if (SettleTicksRemaining > 0)
		{
			if (--SettleTicksRemaining == 0)
			{
				State = NextAfterSettle;
			}
			return true;
		}

		// A save before the shots start invalidates the run; don't render against it.
		if (!ViolationReason.IsEmpty() && State != EState::WaitShot && State != EState::StartShot && State != EState::Finalize)
		{
			FailRun(EExitCode::SetupFailed, FString::Printf(TEXT("never-save violation: %s"), *ViolationReason));
		}

		switch (State)
		{
		case EState::WaitEditor:
		{
			const bool bEditorUp = GEditor && GEditor->GetEditorWorldContext().World() && FSlateApplication::IsInitialized();
			if (!bEditorUp)
			{
				if (FPlatformTime::Seconds() - DriverStartSeconds > EditorInitTimeoutSeconds)
				{
					FailRun(EExitCode::SetupFailed, TEXT("the editor did not finish initializing within the timeout"));
				}
				break;
			}
			if (++WaitEditorTicks >= EditorInitTicks)
			{
				State = EState::Validate;
			}
			break;
		}
		case EState::Validate:      StepValidate();      break;
		case EState::CreateLevel:   StepCreateLevel();   break;
		case EState::AssembleScene: StepAssembleScene(); break;
		case EState::SpawnStage:    StepSpawnStage();    break;
		case EState::VerifyStage:   StepVerifyStage();   break;
		case EState::StartShot:     StepStartShot();     break;
		case EState::WaitShot:      StepWaitShot();      break;
		case EState::Finalize:      StepFinalize();      break;
		case EState::Done:          return false;
		}
		return State != EState::Done;
	}

	void FChildDriver::SettleThen(int32 InTicks, EState InNext)
	{
		NextAfterSettle = InNext;
		SettleTicksRemaining = InTicks;
	}

	void FChildDriver::HideWindows()
	{
		if (!bHideWindows || !FSlateApplication::IsInitialized())
		{
			return;
		}
		// Recursive: floating tab windows (USD Stage Editor) and transient windows are children of the hidden main frame.
		// The one exception is the shot's preview window (MRQ's render preview), which stays up.
		const TSharedPtr<SWindow> Preview = Runner.GetPreviewWindow();
		TFunction<void(const TSharedRef<SWindow>&)> HideTree = [&HideTree, &Preview](const TSharedRef<SWindow>& Window)
		{
			if (Window == Preview)
			{
				return;
			}
			if (Window->IsVisible())
			{
				Window->HideWindow();
			}
			for (const TSharedRef<SWindow>& Child : Window->GetChildWindows())
			{
				HideTree(Child);
			}
		};
		for (const TSharedRef<SWindow>& Window : FSlateApplication::Get().GetTopLevelWindows())
		{
			HideTree(Window);
		}
	}

	FString FChildDriver::ResolvePath(const FString& InRelative) const
	{
		FString Path = FPaths::Combine(Manifest.Project.RootPath, InRelative);
		FPaths::NormalizeFilename(Path);
		return Path;
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Steps
	// ---------------------------------------------------------------------------------------------------------------

	void FChildDriver::StepValidate()
	{
		TArray<FString> Errors;
		if (!LoadManifestFile(ManifestPath, Manifest, Errors))
		{
			FailRun(EExitCode::ManifestInvalid, FString::Printf(TEXT("manifest invalid: %s"), *FString::Join(Errors, TEXT(" | "))));
			return;
		}
		bManifestLoaded = true;

		const FString Seq = GetSequenceName(Manifest);
		StageRootPath = ResolvePath(Manifest.Stage.RootLayer);
		ClipsLayerPath = ResolvePath(Manifest.Stage.ClipsLayer);

		// Per-shot output dirs: claimed by the editor (ADR 59) and fresh. A pre-populated v### is a bug, so refuse it.
		const FString ManifestDir = FPaths::GetPath(ManifestPath);
		for (const FTheatreRenderManifestShot& Shot : Manifest.Shots)
		{
			FShotState& Entry = Shots.AddDefaulted_GetRef();
			Entry.Job.Shot = Shot;
			// v3: a user-chosen render folder is written absolute; ADR 59's is relative to project.rootPath.
			Entry.Job.OutputDir = TheatreRender::IsAbsoluteOutputDir(Shot.OutputDir) ? Shot.OutputDir : ResolvePath(Shot.OutputDir);
			FPaths::NormalizeFilename(Entry.Job.OutputDir);
			Entry.Job.Passes = TSet<FString>(Manifest.Preset.Passes);
			Entry.Job.ExrDir = FPaths::Combine(Entry.Job.OutputDir, ExrDirName);
			Entry.Job.FileStem = FString::Printf(TEXT("%s_%s_%s"), *Seq, *Shot.Name, *FPaths::GetCleanFilename(Entry.Job.OutputDir));
			Entry.Job.bExportPng = Manifest.Preset.ImageFormat == TEXT("png");
			Entry.Job.PngDir = FPaths::Combine(Entry.Job.OutputDir, PngDirName);
			const bool bDirExists = IFileManager::Get().DirectoryExists(*Entry.Job.OutputDir);
			Entry.MarkerDir = bDirExists ? Entry.Job.OutputDir : ManifestDir;

			if (!bDirExists)
			{
				Errors.Add(FString::Printf(TEXT("shot '%s': output dir '%s' was not claimed (does not exist)"), *Shot.Name, *Entry.Job.OutputDir));
				continue;
			}
			if (FPaths::FileExists(FPaths::Combine(Entry.Job.OutputDir, ResultFileName)))
			{
				Errors.Add(FString::Printf(TEXT("shot '%s': '%s' already holds a %s; a version is never reused (ADR 59)"), *Shot.Name, *Entry.Job.OutputDir, ResultFileName));
			}
			for (const FString& Dir : { Entry.Job.ExrDir, Entry.Job.PngDir })
			{
				TArray<FString> Existing;
				IFileManager::Get().FindFilesRecursive(Existing, *Dir, TEXT("*"), /*Files*/ true, /*Directories*/ false);
				if (!Existing.IsEmpty())
				{
					Errors.Add(FString::Printf(TEXT("shot '%s': '%s' is not empty (%d file(s)); a fresh v### is never pre-populated (ADR 59)"),
						*Shot.Name, *Dir, Existing.Num()));
				}
			}
		}

		// Re-derive everything time-related from the saved clips (ADR 58 §3: the child refuses on mismatch).
		if (!FPaths::FileExists(StageRootPath))
		{
			Errors.Add(FString::Printf(TEXT("stage root layer '%s' does not exist"), *StageRootPath));
		}
		double Tcps = 0.0, Fps = 0.0;
		FString RateError;
		if (!ReadLayerTimeRates(StageRootPath, Tcps, Fps, RateError))
		{
			Errors.Add(RateError);
		}
		else if (Tcps != Manifest.Stage.TimeCodesPerSecond || Fps != Manifest.Stage.FramesPerSecond)
		{
			Errors.Add(FString::Printf(TEXT("'%s' authors %g TCPS / %g FPS; the manifest says %d / %d (V8)"), *StageRootPath, Tcps, Fps,
				Manifest.Stage.TimeCodesPerSecond, Manifest.Stage.FramesPerSecond));
		}
		TArray<FTheatreClipWindow> Windows;
		if (ReadClipWindows(ClipsLayerPath, Manifest.Stage.ClipPrimPath, Manifest.Stage.ClipSet, Windows, Errors))
		{
			for (const FTheatreRenderManifestShot& Shot : Manifest.Shots)
			{
				FString Mismatch;
				if (!CheckShotAgainstWindows(Shot, Windows, Mismatch))
				{
					Errors.Add(Mismatch);
				}
			}
		}

		// world (ADR 58): the no-pawn game mode is mandatory, and the map must be a real template.
		UClass* GameModeClass = LoadClass<AGameModeBase>(nullptr, *Manifest.World.GameMode);
		if (!GameModeClass)
		{
			Errors.Add(FString::Printf(TEXT("world.gameMode '%s' is not a loadable AGameModeBase class"), *Manifest.World.GameMode));
		}
		else if (const AGameModeBase* GameModeCDO = GameModeClass->GetDefaultObject<AGameModeBase>(); GameModeCDO && GameModeCDO->DefaultPawnClass)
		{
			Errors.Add(FString::Printf(TEXT("world.gameMode '%s' spawns a pawn (%s); the render needs a no-pawn game mode (ADR 58)"),
				*Manifest.World.GameMode, *GetNameSafe(GameModeCDO->DefaultPawnClass.Get())));
		}
		if (!FPackageName::DoesPackageExist(Manifest.World.Map))
		{
			Errors.Add(FString::Printf(TEXT("world.map '%s' does not exist"), *Manifest.World.Map));
		}

		if (!Errors.IsEmpty())
		{
			FailRun(EExitCode::ValidationMismatch, FString::Join(Errors, TEXT(" | ")));
			return;
		}
		// One visible window per shot showing MRQ's render preview (lead, 2026-10-01: "like the MRQ shows the render
		// window, can you show just that one window?"). -TheatreRenderNoPreview = fully headless.
		const bool bShowPreview = !FParse::Param(FCommandLine::Get(), TEXT("TheatreRenderNoPreview"));
		for (FShotState& Shot : Shots)
		{
			Shot.Job.GameMode = GameModeClass;
			Shot.Job.bShowPreviewWindow = bShowPreview;
		}

		// Motion blur for the whole run (ADR 58 preset.motionBlur; default off). Off = r.MotionBlurQuality 0 at SetByCode,
		// which outranks the scalability value (4 on cor). Restored in the destructor.
		if (!Manifest.Preset.bMotionBlur)
		{
			if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MotionBlurQuality")))
			{
				PrevMotionBlurQuality = CVar->GetInt();
				CVar->Set(0, ECVF_SetByCode);
				bChangedMotionBlurCVar = true;
			}
		}

		for (int32 Index = 0; Index < Shots.Num(); ++Index)
		{
			WriteStatus(Index, /*bForce*/ true);
		}
		UE_LOG(LogTheatreRender, Display, TEXT("Render child: manifest valid, %d shot(s), clip windows match, motion blur %s."),
			Shots.Num(), Manifest.Preset.bMotionBlur ? TEXT("ON") : TEXT("OFF"));
		State = EState::CreateLevel;
	}

	void FChildDriver::StepCreateLevel()
	{
		// NEVER ULevelEditorSubsystem::NewLevelFromTemplate: it always saves (LevelEditorSubsystem.cpp:528-533).
		// NewMapFromTemplate loads the template into an untitled package; bSaveExistingMap=false skips SaveDirtyPackages
		// (FileHelpers.cpp:5885-5900). Same unattended guard NewLevelFromTemplate takes (LevelEditorSubsystem.cpp:470).
		TGuardValue<bool> UnattendedScriptGuard(GIsRunningUnattendedScript, true);
		UWorld* NewWorld = UEditorLoadingAndSavingUtils::NewMapFromTemplate(Manifest.World.Map, /*bSaveExistingMap*/ false);
		if (!NewWorld)
		{
			FailRun(EExitCode::SetupFailed, FString::Printf(TEXT("NewMapFromTemplate('%s') returned null"), *Manifest.World.Map));
			return;
		}
		UE_LOG(LogTheatreRender, Display, TEXT("Render child: unsaved level '%s' from template '%s'."), *NewWorld->GetName(), *Manifest.World.Map);
		SettleThen(SettleTicksAfterLevel, EState::AssembleScene);
	}

	void FChildDriver::StepAssembleScene()
	{
		RunStartUtc = FDateTime::UtcNow();

		// Lead's scene assembly (CLAUDE.md "Sequence Layer Layout"): open {seq}_scene.usda, sublayer the clips layer at index 0
		// (above master), IN MEMORY, never saved, BEFORE the stage actor sees the layer. The wrapper's FSdfLayer is a strong
		// ref and Sdf's registry is weak-only, so HOLDING it is what makes the stage actor's own FindOrOpen return it.
		UE::FSdfLayer Root = UE::FSdfLayer::FindOrOpen(*StageRootPath);
		if (!Root)
		{
			FailRun(EExitCode::SetupFailed, FString::Printf(TEXT("could not open root layer '%s'"), *StageRootPath));
			return;
		}
		// clipsLayer sits beside rootLayer (manifest rule), so the sublayer path is its file name.
		const FString ClipsSubLayer = FPaths::GetCleanFilename(ClipsLayerPath);
		if (!Root.GetSubLayerPaths().Contains(ClipsSubLayer))
		{
			Root.InsertSubLayerPath(ClipsSubLayer, 0);
			bInsertedClips = true;
		}
		HeldRootLayer = Root;
		UE_LOG(LogTheatreRender, Display, TEXT("Render child: assembled in memory, subLayers=[%s] insertedClips=%s."),
			*FString::Join(HeldRootLayer.GetSubLayerPaths(), TEXT(", ")), bInsertedClips ? TEXT("true") : TEXT("false"));
		State = EState::SpawnStage;
	}

	void FChildDriver::StepSpawnStage()
	{
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!World)
		{
			FailRun(EExitCode::SetupFailed, TEXT("no editor world to spawn the stage actor into"));
			return;
		}
		// The level is a fresh template instance, so there is nothing to repoint: always spawn exactly one.
		AUsdStageActor* Stage = World->SpawnActor<AUsdStageActor>(FVector::ZeroVector, FRotator::ZeroRotator);
		if (!Stage)
		{
			FailRun(EExitCode::SetupFailed, TEXT("SpawnActor<AUsdStageActor> returned null"));
			return;
		}
		StageActor = Stage;

		FString SettingsError;
		if (!ApplyStageActorSettings(*Stage, Manifest.StageActor, SettingsError))
		{
			FailRun(EExitCode::ManifestInvalid, FString::Printf(TEXT("stageActor: %s"), *SettingsError));
			return;
		}

		// Synchronous: LoadUsdStage runs CompleteTasks before returning (research Q6).
		Stage->SetRootLayer(StageRootPath);
		const UE::FUsdStage& UsdStage = Stage->GetUsdStage();
		if (!UsdStage)
		{
			FailRun(EExitCode::SetupFailed, FString::Printf(TEXT("stage actor has no open stage after SetRootLayer('%s')"), *StageRootPath));
			return;
		}

		// The insert only counts if the stage composed THIS layer object. A different identifier would get a fresh from-disk
		// layer: the static master, no animation, no error anywhere.
		if (!(UsdStage.GetRootLayer() == HeldRootLayer))
		{
			FailRun(EExitCode::SetupFailed, TEXT("the stage composed a different root layer object than the one holding the in-memory clips insert; refusing to render a static scene"));
			return;
		}
		const FString ClipsFileName = FPaths::GetCleanFilename(ClipsLayerPath);
		bool bClipsComposed = false;
		for (const UE::FSdfLayer& Used : UsdStage.GetUsedLayers(/*bIncludeClipLayers*/ true))
		{
			if (FPaths::GetCleanFilename(Used.GetRealPath()).Equals(ClipsFileName, ESearchCase::IgnoreCase))
			{
				bClipsComposed = true;
				break;
			}
		}
		if (!bClipsComposed)
		{
			FailRun(EExitCode::SetupFailed, FString::Printf(TEXT("clips layer '%s' is not among the stage's used layers; the scene would be static"), *ClipsFileName));
			return;
		}
		UE_LOG(LogTheatreRender, Display, TEXT("Render child: stage loaded '%s'; root layer is the held object; clips layer composed."), *StageRootPath);
		SettleThen(SettleTicksAfterStage, EState::VerifyStage);
	}

	void FChildDriver::StepVerifyStage()
	{
		const AUsdStageActor* Stage = StageActor.Get();
		const UE::FUsdStage& UsdStage = Stage ? Stage->GetUsdStage() : UE::FUsdStage();
		if (!UsdStage)
		{
			FailRun(EExitCode::SetupFailed, TEXT("stage closed before verification"));
			return;
		}

		// ADR 58 §3: camera.renderPrimPath must be a UsdGeomCamera on the composed scene stage.
		TArray<FString> Errors;
		for (const FShotState& Shot : Shots)
		{
			const FString& CameraPath = Shot.Job.Shot.Camera.RenderPrimPath;
			const UE::FUsdPrim Prim = UsdStage.GetPrimAtPath(UE::FSdfPath(*CameraPath));
			if (!Prim || !Prim.IsA(TEXT("Camera")))
			{
				Errors.Add(FString::Printf(TEXT("shot '%s': camera '%s' is not a UsdGeomCamera on the composed scene stage"), *Shot.Job.Shot.Name, *CameraPath));
			}
		}
		if (!Errors.IsEmpty())
		{
			FailRun(EExitCode::ValidationMismatch, FString::Join(Errors, TEXT(" | ")));
			return;
		}

		// render_provenance.json (doc 57 §9): every layer USD opened, hashed as it is on disk.
		TArray<FProvenanceLayer> Layers;
		for (const UE::FSdfLayer& Layer : UsdStage.GetUsedLayers(/*bIncludeClipLayers*/ true))
		{
			FProvenanceLayer& Entry = Layers.AddDefaulted_GetRef();
			Entry.Identifier = Layer.GetIdentifier();
			Entry.RealPath = Layer.IsAnonymous() ? FString() : Layer.GetRealPath();
			Entry.bDirtyInMemory = Layer.IsDirty();
		}
		TArray<FString> InMemoryEdits;
		if (bInsertedClips)
		{
			InMemoryEdits.Add(FString::Printf(TEXT("%s: subLayers.insert(0, '%s') (never saved)"), *StageRootPath, *FPaths::GetCleanFilename(ClipsLayerPath)));
		}
		TArray<FString> HashErrors;
		const double HashStart = FPlatformTime::Seconds();
		const TSharedRef<FJsonObject> Provenance = BuildProvenance(Manifest, Layers, InMemoryEdits, HashErrors);
		if (!HashErrors.IsEmpty())
		{
			FailRun(EExitCode::SetupFailed, FString::Printf(TEXT("provenance hashing failed: %s"), *FString::Join(HashErrors, TEXT(" | "))));
			return;
		}
		for (const FShotState& Shot : Shots)
		{
			FString WriteError;
			if (!WriteJsonFileAtomic(FPaths::Combine(Shot.Job.OutputDir, ProvenanceFileName), Provenance, WriteError))
			{
				FailRun(EExitCode::SetupFailed, WriteError);
				return;
			}
		}
		UE_LOG(LogTheatreRender, Display, TEXT("Render child: provenance for %d layer(s) hashed in %.2f s."), Layers.Num(), FPlatformTime::Seconds() - HashStart);
		CurrentShot = INDEX_NONE;
		State = EState::StartShot;
	}

	void FChildDriver::StepStartShot()
	{
		if (!ViolationReason.IsEmpty())
		{
			CancelRemaining(FString::Printf(TEXT("not rendered: never-save violation: %s"), *ViolationReason));
			ExitCode = EExitCode::SetupFailed;
			State = EState::Finalize;
			return;
		}
		if (IsCancelRequested())
		{
			bCancelRequested = true;
			CancelRemaining(TEXT("cancelled before this shot started (cancel.request)"));
			State = EState::Finalize;
			return;
		}

		++CurrentShot;
		if (!Shots.IsValidIndex(CurrentShot))
		{
			State = EState::Finalize;
			return;
		}

		FShotState& Shot = Shots[CurrentShot];
		Shot.Status = EShotStatus::Rendering;
		WriteStatus(CurrentShot, /*bForce*/ true);

		bShotFinishedPending = false;
		bShotTimedOut = false;
		ShotStartSeconds = FPlatformTime::Seconds();
		FString Reason;
		if (!Runner.Start(Shot.Job, Reason))
		{
			FShotResult Failed;
			Failed.Reason = Reason;
			FinishShot(CurrentShot, Failed);
			return;   // stays in StartShot: the next shot is still rendered (RULED: failures are per shot)
		}
		State = EState::WaitShot;
	}

	void FChildDriver::StepWaitShot()
	{
		if (bShotFinishedPending)
		{
			bShotFinishedPending = false;
			FinishShot(CurrentShot, PendingResult);
			State = EState::StartShot;
			return;
		}

		if (!bCancelRequested && IsCancelRequested())
		{
			bCancelRequested = true;
			Runner.Cancel();
		}

		const double Elapsed = FPlatformTime::Seconds() - ShotStartSeconds;
		if (bShotTimedOut)
		{
			if (FPlatformTime::Seconds() > ShotTimeoutDeadline)
			{
				// The shot never reported after being asked to stop. Report it and leave: nothing more can run safely.
				FShotResult Failed;
				Failed.Reason = TEXT("timed out and did not stop within the grace period");
				FinishShot(CurrentShot, Failed);
				CancelRemaining(TEXT("not rendered: an earlier shot hung"));
				ExitCode = EExitCode::SetupFailed;
				State = EState::Finalize;
			}
			return;
		}
		if (!Runner.IsPlaySessionUp() && Elapsed > PlaySessionStartTimeoutSeconds)
		{
			bShotTimedOut = true;
			ShotTimeoutDeadline = FPlatformTime::Seconds() + TimeoutGraceSeconds;
			Runner.Abort(FString::Printf(TEXT("PIE did not start within %.0f s"), PlaySessionStartTimeoutSeconds));
			return;
		}
		if (Elapsed > ShotTimeoutSeconds)
		{
			bShotTimedOut = true;
			ShotTimeoutDeadline = FPlatformTime::Seconds() + TimeoutGraceSeconds;
			Runner.Abort(FString::Printf(TEXT("shot exceeded the %.0f s ceiling"), ShotTimeoutSeconds));
			return;
		}

		WriteStatus(CurrentShot, /*bForce*/ false);
	}

	void FChildDriver::StepFinalize()
	{
		// 1. Audit, with the stage still open.
		AuditDirtyLayers();

		// 2. A never-save violation turns every "complete" marker into failed.
		if (!ViolationReason.IsEmpty())
		{
			for (int32 Index = 0; Index < Shots.Num(); ++Index)
			{
				if (Shots[Index].Status == EShotStatus::Complete)
				{
					Shots[Index].Status = EShotStatus::Failed;
					Shots[Index].Reason = FString::Printf(TEXT("never-save violation: %s"), *ViolationReason);
					WriteResult(Index);
					WriteStatus(Index, /*bForce*/ true);
				}
			}
			ExitCode = EExitCode::SetupFailed;
		}

		// 3. Close the stage BEFORE reloading its root layer, so the reload does not fan change notices into a live actor
		//    mid-teardown. Destroying the actor only closes the stage; it saves nothing.
		if (AUsdStageActor* Stage = StageActor.Get())
		{
			if (UWorld* World = Stage->GetWorld())
			{
				World->DestroyActor(Stage);
			}
			StageActor.Reset();
		}

		// 4. Drop the in-memory clips insert: force-reload from disk, then release our reference.
		if (HeldRootLayer)
		{
			if (HeldRootLayer.IsDirty())
			{
				HeldRootLayer.Reload(/*bForce*/ true);
			}
			if (HeldRootLayer.IsDirty())
			{
				UE_LOG(LogTheatreRender, Error, TEXT("Render child: root layer STILL dirty after a forced reload; it dies with the process, nothing saves it."));
			}
			HeldRootLayer = UE::FSdfLayer();
		}

		// 5. Exit code (render_result.json stays the primary signal).
		if (ExitCode == EExitCode::Ok)
		{
			bool bAnyFailed = false;
			bool bAnyCancelled = false;
			for (const FShotState& Shot : Shots)
			{
				bAnyFailed |= Shot.Status == EShotStatus::Failed;
				bAnyCancelled |= Shot.Status == EShotStatus::Cancelled || Shot.Status == EShotStatus::Queued;
			}
			ExitCode = bAnyCancelled ? EExitCode::Cancelled : bAnyFailed ? EExitCode::ShotFailed : EExitCode::Ok;
		}
		ExitProcess();
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Shots, files
	// ---------------------------------------------------------------------------------------------------------------

	void FChildDriver::FailRun(EExitCode InCode, const FString& InReason)
	{
		UE_LOG(LogTheatreRender, Error, TEXT("Render child FAILED (%d): %s"), static_cast<int32>(InCode), *InReason);
		if (ExitCode == EExitCode::Ok)
		{
			ExitCode = InCode;
			RunFailureReason = InReason;
		}

		if (Shots.IsEmpty())
		{
			// No usable manifest: one failed marker next to the manifest, so the parent still sees a result.
			TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetStringField(TEXT("status"), TEXT("failed"));
			Root->SetStringField(TEXT("reason"), InReason);
			Root->SetNumberField(TEXT("exitCode"), static_cast<int32>(InCode));
			Root->SetStringField(TEXT("manifest"), ManifestPath);
			Root->SetStringField(TEXT("writtenUtc"), FDateTime::UtcNow().ToIso8601());
			FString Error;
			if (!WriteJsonFileAtomic(FPaths::Combine(FPaths::GetPath(ManifestPath), ResultFileName), Root, Error))
			{
				UE_LOG(LogTheatreRender, Error, TEXT("Render child: %s; the parent will see no result."), *Error);
			}
		}
		else
		{
			for (int32 Index = 0; Index < Shots.Num(); ++Index)
			{
				FShotState& Shot = Shots[Index];
				if (Shot.Status == EShotStatus::Queued || Shot.Status == EShotStatus::Rendering)
				{
					Shot.Status = EShotStatus::Failed;
					Shot.Reason = InReason;
					WriteResult(Index);
					WriteStatus(Index, /*bForce*/ true);
				}
			}
		}
		SettleTicksRemaining = 0;
		State = EState::Finalize;
	}

	void FChildDriver::FinishShot(int32 InIndex, const FShotResult& InResult)
	{
		if (!Shots.IsValidIndex(InIndex))
		{
			return;
		}
		FShotState& Shot = Shots[InIndex];
		Shot.Result = InResult;
		Shot.Status = InResult.bSuccess ? EShotStatus::Complete : InResult.bCancelled ? EShotStatus::Cancelled : EShotStatus::Failed;
		Shot.Reason = InResult.Reason;
		WriteResult(InIndex);
		WriteStatus(InIndex, /*bForce*/ true);
		UE_LOG(LogTheatreRender, Display, TEXT("Shot '%s' %s in %.1f s: %d file(s)%s%s"), *Shot.Job.Shot.Name, ShotStatusToken(static_cast<int32>(Shot.Status)),
			InResult.RenderSeconds, InResult.FilesKept, Shot.Reason.IsEmpty() ? TEXT("") : TEXT(". "), *Shot.Reason);
	}

	void FChildDriver::CancelRemaining(const FString& InReason)
	{
		for (int32 Index = 0; Index < Shots.Num(); ++Index)
		{
			if (Shots[Index].Status == EShotStatus::Queued)
			{
				Shots[Index].Status = EShotStatus::Cancelled;
				Shots[Index].Reason = InReason;
				WriteResult(Index);
				WriteStatus(Index, /*bForce*/ true);
			}
		}
	}

	void FChildDriver::WriteResult(int32 InIndex)
	{
		FShotState& Shot = Shots[InIndex];
		const FTheatreRenderManifestShot& M = Shot.Job.Shot;
		const FShotResult& R = Shot.Result;

		TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetStringField(TEXT("status"), ShotStatusToken(static_cast<int32>(Shot.Status)));
		Root->SetStringField(TEXT("reason"), Shot.Reason);
		Root->SetStringField(TEXT("renderId"), Manifest.RenderId);
		Root->SetNumberField(TEXT("manifestVersion"), Manifest.ManifestVersion);
		Root->SetStringField(TEXT("presetId"), Manifest.Preset.Id);
		Root->SetStringField(TEXT("shot"), M.Name);
		Root->SetObjectField(TEXT("stageRange"), RangeToJson(M.StageRange));
		Root->SetObjectField(TEXT("localRange"), RangeToJson(M.LocalRange));
		Root->SetNumberField(TEXT("framesExpected"), M.LocalRange.Num());
		Root->SetNumberField(TEXT("framesWritten"), R.FilesKept);   // AFTER priming deletion and the convention rewrite (ADR 59)
		Root->SetStringField(TEXT("firstFile"), FPaths::GetCleanFilename(R.FirstFile));
		Root->SetStringField(TEXT("lastFile"), FPaths::GetCleanFilename(R.LastFile));
		Root->SetStringField(TEXT("camera"), M.Camera.RenderPrimPath);
		TSharedRef<FJsonObject> Resolution = MakeShared<FJsonObject>();
		Resolution->SetNumberField(TEXT("width"), M.Output.Resolution.X);
		Resolution->SetNumberField(TEXT("height"), M.Output.Resolution.Y);
		Root->SetObjectField(TEXT("resolution"), Resolution);
		Root->SetBoolField(TEXT("motionBlur"), Manifest.Preset.bMotionBlur);
		Root->SetNumberField(TEXT("primingFrames"), PrimingFrames);
		Root->SetNumberField(TEXT("warmUpFrames"), NumWarmUpFrames);
		Root->SetNumberField(TEXT("primingFilesDeleted"), R.PrimingFilesDeleted);
		Root->SetNumberField(TEXT("primingFlushes"), R.Stats.PrimingFlushes);
		Root->SetNumberField(TEXT("conventionRewrites"), R.ConventionRewrites);
		Root->SetStringField(TEXT("imageFormat"), Manifest.Preset.ImageFormat);
		Root->SetNumberField(TEXT("pngFilesWritten"), R.PngFilesWritten);
		Root->SetNumberField(TEXT("clamps"), R.Stats.Clamps);
		TSharedRef<FJsonObject> Snaps = MakeShared<FJsonObject>();
		Snaps->SetNumberField(TEXT("timeSets"), R.Stats.TimeSets);
		Snaps->SetNumberField(TEXT("count"), R.Stats.Snaps);
		Snaps->SetNumberField(TEXT("maxResidual"), R.Stats.MaxSnapResidual);
		Snaps->SetNumberField(TEXT("maxResidualAtIncomingFrame"), R.Stats.MaxSnapResidualAt);
		Root->SetObjectField(TEXT("snaps"), Snaps);
		Root->SetNumberField(TEXT("renderSeconds"), R.RenderSeconds);
		Root->SetStringField(TEXT("writtenUtc"), FDateTime::UtcNow().ToIso8601());

		FString Error;
		if (WriteJsonFileAtomic(FPaths::Combine(Shot.MarkerDir, ResultFileName), Root, Error))
		{
			Shot.bResultWritten = true;
		}
		else
		{
			UE_LOG(LogTheatreRender, Error, TEXT("Render child: %s; the parent will see no result for shot '%s'."), *Error, *M.Name);
		}
	}

	void FChildDriver::WriteStatus(int32 InIndex, bool bForce)
	{
		if (!Shots.IsValidIndex(InIndex))
		{
			return;
		}
		FShotState& Shot = Shots[InIndex];
		const double Now = FPlatformTime::Seconds();
		if (!bForce && Now - Shot.LastStatusWriteSeconds < StatusIntervalSeconds)
		{
			return;
		}
		Shot.LastStatusWriteSeconds = Now;

		const FTheatreRenderManifestShot& M = Shot.Job.Shot;
		int32 Frame = 0;
		if (Shot.Status == EShotStatus::Rendering)
		{
			const int32 Last = GetMutableShotStats().LastOutputLocalFrame;
			Frame = Last == INDEX_NONE ? 0 : Last - M.LocalRange.First + 1;
			if (const TSharedPtr<SWindow> Preview = Runner.GetPreviewWindow())
			{
				Preview->SetTitle(FText::FromString(FString::Printf(TEXT("Theatre Render - %s - shot %d/%d - frame %d/%d"),
					*Shot.Job.FileStem, InIndex + 1, Shots.Num(), Frame, M.LocalRange.Num())));
			}
		}
		else
		{
			Frame = Shot.Result.FilesKept;   // final states: what is actually on disk
		}

		TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetStringField(TEXT("state"), ShotStatusToken(static_cast<int32>(Shot.Status)));
		Root->SetNumberField(TEXT("shotIndex"), InIndex);
		Root->SetNumberField(TEXT("shotCount"), Shots.Num());
		Root->SetNumberField(TEXT("frame"), Frame);
		Root->SetNumberField(TEXT("framesTotal"), M.LocalRange.Num());
		Root->SetStringField(TEXT("updatedUtc"), FDateTime::UtcNow().ToIso8601());
		Root->SetStringField(TEXT("message"), Shot.Reason);
		FString Error;
		WriteJsonFileAtomic(FPaths::Combine(Shot.MarkerDir, StatusFileName), Root, Error);   // best effort: an unreadable status is "no update"
	}

	bool FChildDriver::IsCancelRequested() const
	{
		if (FPaths::FileExists(FPaths::Combine(FPaths::GetPath(ManifestPath), CancelFileName)))
		{
			return true;
		}
		return Shots.IsValidIndex(CurrentShot) && FPaths::FileExists(FPaths::Combine(Shots[CurrentShot].MarkerDir, CancelFileName));
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Callbacks, audit, exit
	// ---------------------------------------------------------------------------------------------------------------

	void FChildDriver::OnShotFinished(const FShotResult& InResult)
	{
		// Inside the EndPIE broadcast: only record. StepWaitShot acts on the next tick.
		PendingResult = InResult;
		bShotFinishedPending = true;
	}

	void FChildDriver::OnPreSavePackage(UPackage* InPackage, FObjectPreSaveContext InContext)
	{
		RecordViolation(FString::Printf(TEXT("package '%s' is being saved (target '%s')"), *GetNameSafe(InPackage), InContext.GetTargetFilename()));
	}

	void FChildDriver::OnPackageSaved(const FString& InFilename, UPackage* InPackage, FObjectPostSaveContext /*InContext*/)
	{
		RecordViolation(FString::Printf(TEXT("package '%s' was saved to '%s'"), *GetNameSafe(InPackage), *InFilename));
	}

	void FChildDriver::RecordViolation(const FString& InReason)
	{
		UE_LOG(LogTheatreRender, Error, TEXT("NEVER-SAVE VIOLATION: %s"), *InReason);
		if (!ViolationReason.IsEmpty())
		{
			return;   // first one wins
		}
		ViolationReason = InReason;
		if (Runner.IsBusy())
		{
			Runner.Abort(FString::Printf(TEXT("never-save violation: %s"), *InReason));
		}
	}

	void FChildDriver::AuditDirtyLayers()
	{
		const AUsdStageActor* Stage = StageActor.Get();
		const UE::FUsdStage& UsdStage = Stage ? Stage->GetUsdStage() : UE::FUsdStage();
		if (!UsdStage)
		{
			return;
		}
		int32 NumUsed = 0;
		int32 NumDirty = 0;
		for (const UE::FSdfLayer& Layer : UsdStage.GetUsedLayers(/*bIncludeClipLayers*/ true))
		{
			++NumUsed;
			if (!Layer.IsDirty())
			{
				continue;
			}
			++NumDirty;
			if (Layer == HeldRootLayer)
			{
				continue;   // expected: our clips insert
			}
			// Dirty + a file on disk newer than this run's start: somebody wrote the file while we hold unsaved edits to it.
			const FString RealPath = Layer.GetRealPath();
			const FDateTime DiskTime = (!Layer.IsAnonymous() && !RealPath.IsEmpty()) ? IFileManager::Get().GetTimeStamp(*RealPath) : FDateTime::MinValue();
			UE_LOG(LogTheatreRender, Warning, TEXT("Render child: UNEXPECTED dirty layer '%s'. Nothing in this run authors to it."), *Layer.GetIdentifier());
			if (DiskTime != FDateTime::MinValue() && DiskTime > RunStartUtc)
			{
				RecordViolation(FString::Printf(TEXT("layer '%s' is dirty in memory AND its file changed on disk during the run"), *Layer.GetIdentifier()));
			}
		}
		UE_LOG(LogTheatreRender, Display, TEXT("Render child: dirty-layer audit: %d layer(s) used, %d dirty."), NumUsed, NumDirty);
	}

	void FChildDriver::ExitProcess()
	{
		State = EState::Done;
		const uint8 Code = static_cast<uint8>(ExitCode);
		UE_LOG(LogTheatreRender, Display, TEXT("Render child: finished, exit code %d%s%s. Flushing and exiting."), Code,
			RunFailureReason.IsEmpty() ? TEXT("") : TEXT(": "), *RunFailureReason);

		// FORCED exit (main agent's decision, 2026-10-01): a clean editor exit returns the init error level (Launch.cpp:204),
		// so PostQuitMessage's code never reaches the parent; TerminateProcess(code) does (WindowsPlatformMisc.cpp:1493-1513).
		// It also skips the post-success teardown crash (ACCEPTED KNOWN ISSUE) and the EditorLayout.ini write-back. Everything
		// the parent reads is already on disk (markers and status are written atomically above; MRQ finished its writes before
		// reporting). Flush the DDC first so shader work this child compiled is reused by the next one.
		if (FDerivedDataCacheInterface* DDC = GetDerivedDataCache())
		{
			DDC->WaitForQuiescence(/*bShutdown*/ false);
		}
		if (GLog)
		{
			GLog->Flush();
		}
		FPlatformMisc::RequestExitWithStatus(/*Force*/ true, Code, TEXT("TheatreRender child"));
	}
}
