// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreEditorRun.h"

#include "TheatreMainWindow.h"
#include "TheatreViewportClient.h"

#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "EditorModeManager.h"
#include "EditorViewportClient.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "GameFramework/Actor.h"
#include "Selection.h"
#include "HAL/PlatformSplash.h"
#include "LaunchEngineLoop.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ConfigCacheIni.h"
#include "HAL/FileManager.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimBoneCompressionSettings.h"
#include "Animation/AnimCurveCompressionSettings.h"
#include "AnimationUtils.h"
#include "UObject/UObjectIterator.h"
#include "Misc/FileHelper.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Class.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <wingdi.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogTheatre, Log, All);

namespace
{
	/**
	 * The USD SkelRoot translator creates UAnimSequences (USDSkelRootTranslator.cpp) but
	 * never assigns Bone/CurveCompressionSettings, and in this minimal target they do not
	 * inherit the project defaults - so they stay null, compression fails, and the
	 * skeletal mesh evaluates to its reference (T) pose.
	 *
	 * This assigns the engine's configured default compression settings (these resolve to
	 * the /ACLPlugin/... assets now that ACLPlugin is enabled) to any AnimSequence missing
	 * them, then synchronously rebuilds the compressed data. All symbols are ENGINE_API
	 * (Engine module, already linked) so there is no USD/ACL plugin link dependency.
	 *
	 * Returns the number of sequences fixed this pass (idempotent - already-fixed sequences
	 * no longer match and are skipped).
	 */
	int32 FixUsdAnimCompressionSettings()
	{
		UAnimBoneCompressionSettings* BoneSettings = FAnimationUtils::GetDefaultAnimationBoneCompressionSettings();
		UAnimCurveCompressionSettings* CurveSettings = FAnimationUtils::GetDefaultAnimationCurveCompressionSettings();
		if (!BoneSettings || !CurveSettings)
		{
			// Defaults not resolvable (e.g. ACLPlugin content not mounted); nothing we can do here.
			return 0;
		}

		int32 NumFixed = 0;
		for (TObjectIterator<UAnimSequence> It; It; ++It)
		{
			UAnimSequence* Sequence = *It;
			if (!Sequence)
			{
				continue;
			}

			bool bChanged = false;
			if (Sequence->BoneCompressionSettings == nullptr)
			{
				Sequence->BoneCompressionSettings = BoneSettings;
				bChanged = true;
			}
			if (Sequence->CurveCompressionSettings == nullptr)
			{
				Sequence->CurveCompressionSettings = CurveSettings;
				bChanged = true;
			}

			if (bChanged)
			{
				// Rebuild the compressed animation data for the current platform now that
				// valid settings are present. Synchronous variant so the pose is available
				// on the next evaluation.
				Sequence->CacheDerivedDataForCurrentPlatform();
				++NumFixed;
			}
		}
		return NumFixed;
	}

	// ---------------------------------------------------------------------------
	// B1: repoint the blank shell's /Game mount to the SHOW project's UE Content.
	//
	// The Theatre plugin hardcodes /Game/sequences/{MVL_SCOPE}/{scope}_master
	// (TheatreTimeline.cpp:442). In the baked shell, /Game resolves to this program's own
	// (empty) Content, so UTheatreTimeline::LoadScene misses (TheatreTimeline.cpp:446) and
	// CreateScene writes an empty stub (TheatreTimeline.cpp:476,540). This repoints /Game at
	// <PackagesRoot>/<MVL_PROJECT>/Content so those hardcoded paths (and any /Game refs baked
	// into the show's own assets) resolve to the show's REAL data assets, UNCHANGED. We touch
	// no plugin path.
	//
	// VERIFIED mount mechanics (CoreUObject/Private/Misc/PackageName.cpp, THIS engine tree):
	//   * The startup /Game mount is created by
	//       LocalInsertMountPoint(GameRootPath, FPaths::ProjectContentDir(), NotReadOnly)  (:514,:469)
	//     and NotReadOnly == 0x0 (:178), so that mount's bRemovable == false (:211,:178).
	//   * RemoveMountPoint only removes mounts with bRemovable==true (:350), so
	//     UnRegisterMountPoint("/Game/", <shell content>) is a NO-OP against the startup mount
	//     and logs "Mount point remove failed" (:412).
	//     >>> This CONTRADICTS the B1 brief's stated rationale ("earliest-wins, so a 2nd
	//         RegisterMountPoint is a no-op; unregister first"). The earliest-wins rule
	//         (:495-499) lives ONLY in the init-time LocalInsertMountPoint lambda, NOT in the
	//         runtime RegisterMountPoint path. <<<
	//   * Runtime RegisterMountPoint -> InsertMountPoint PREPENDS the new mount and OVERWRITES
	//     RootPathTree["/Game/"] UNCONDITIONALLY (:311). Forward package->filename resolution
	//     reads that tree via FindClosestValue (TryConvertLongPackageNameToFilename :942).
	//     So the repoint takes effect via the RegisterMountPoint ALONE; the preceding
	//     UnRegister is best-effort cleanup of the now-stale duplicate.
	//
	// FAIL-SAFE: any missing precondition (no MVL_PROJECT, unresolved PackagesRoot, missing
	// show Content dir) leaves the shell /Game untouched and returns. Boot must not break; if
	// nothing is repointed, LoadScene simply falls back to its existing empty-stub behavior.
	//
	// GATED by the caller on !bHasExternalProject: B1 is only for the blank-shell path. When an
	// external show .uproject is opened, /Game is already that project's Content.
	// ---------------------------------------------------------------------------
	void RepointGameMountToShowProject()
	{
		// Resolve the show's UE Content dir via one of two paths, in precedence order, then
		// converge on the shared normalize + existence-gate + mount-swap tail below.
		//
		//   (1) EXPLICIT OVERRIDE: -showproject="<.uproject file OR project dir>" on the command
		//       line. Takes precedence and does NOT require MVL_PROJECT / PackagesRoot. Uses a
		//       CUSTOM arg name, deliberately NOT the engine's -project: the engine parses -project
		//       (LaunchEngineLoop.cpp ParseGameProjectFromCommandLine :581) and opens that project
		//       as the stock editor, which is exactly the path B1 exists to avoid.
		//   (2) FALLBACK (original mvlShell path): MVL_PROJECT env + TheatreStageSettings.PackagesRoot,
		//       composing <PackagesRoot>/<MVL_PROJECT>/Content.
		FString ShowContentDir;
		FString ShowProject; // MVL_PROJECT; assigned on the fallback path only (empty under override).

		FString ShowProjectArg;
		// NOTE: the arg is "showprojectpath=", NOT "showproject=". FParse::Value uses a substring
		// (Strifind) match with no word boundary (Parse.cpp:265), and "project=" is a substring of
		// "showproject=" - which would trip this launcher's own external-project parse at
		// FParse::Value(CommandLine, "project=") below (~:340, no .uproject guard), set
		// bHasExternalProject, and prevent RepointGameMountToShowProject from ever running (it is
		// gated on !bHasExternalProject). "showprojectpath=" contains "project" but not "project=",
		// so it collides with neither this launcher's :340 parse nor the engine's LaunchEngineLoop
		// project= parse. Do NOT rename it back to anything ending in "project=".
		if (FParse::Value(FCommandLine::Get(), TEXT("showprojectpath="), ShowProjectArg) && !ShowProjectArg.IsEmpty())
		{
			// (a) Explicit override. FCommandLine was Set at the top of RunTheatreEditor, so
			//     FCommandLine::Get() is valid here. Accept either a .uproject file path (take its
			//     directory) or a project directory as-is.
			ShowProjectArg = ShowProjectArg.TrimQuotes();
			const FString ProjectDir = (FPaths::GetExtension(ShowProjectArg) == TEXT("uproject"))
				? FPaths::GetPath(ShowProjectArg)
				: ShowProjectArg;
			ShowContentDir = FPaths::Combine(ProjectDir, TEXT("Content"));
			UE_LOG(LogTheatre, Display,
				TEXT("[B1] -showprojectpath override: %s -> %s"), *ShowProjectArg, *ShowContentDir);
		}
		else
		{
			// (a) Which show? mvlShell sets MVL_PROJECT (e.g. "bb3") - the same env var the plugin
			//     reads (TheatreStatics.cpp:405, TheatreAnimTake.cpp:44).
			ShowProject = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJECT"));
			if (ShowProject.IsEmpty())
			{
				UE_LOG(LogTheatre, Warning,
					TEXT("[B1] MVL_PROJECT not set; leaving /Game -> shell content. Launch via mvlShell to repoint."));
				return;
			}

			// (b) Resolve PackagesRoot from UTheatreStageSettings (Config=Theatre).
			//
			//     DELIBERATE DEVIATION from the B1 brief: the brief said read this via
			//     GetDefault<UTheatreStageSettings>(). We CANNOT. RunTheatreEditor lives in
			//     TheatreEditorLauncher, which by design does NOT statically link the Theatre plugin
			//     module (TheatreEditorLauncher.Build.cs:75-89) - the plugin DLL lives in the
			//     plugin's Binaries dir, not next to Theatre.exe, so a static reference to
			//     UTheatreStageSettings::StaticClass() (the THEATRE_API import GetDefault<> needs)
			//     would make the OS loader fail to start the exe. Instead we read the value from the
			//     "Theatre" ini hierarchy (Core-only, no plugin link) - the same "avoid a plugin
			//     link, reach it another way" posture the launcher already uses for the USD plugin
			//     (driven by reflection at RunTheatreEditor :365-397). LoadLocalIniFile merges
			//     Default*/Theatre.ini + Saved overrides, so an editor override is still honored.
			//     FRAGILITY: if PackagesRoot is ever moved off Config=Theatre this lookup silently
			//     returns empty and we fail safe (below), rather than repointing to a wrong tree.
			FString PackagesRoot;
			{
				FConfigFile TheatreConfig;
				if (FConfigCacheIni::LoadLocalIniFile(TheatreConfig, TEXT("Theatre"), /*bIsBaseIniName*/ true))
				{
					FString Raw; // e.g. (Path="C:/deployments/packages/TheatreProjects")
					if (TheatreConfig.GetString(TEXT("/Script/Theatre.TheatreStageSettings"), TEXT("PackagesRoot"), Raw))
					{
						// FDirectoryPath serializes as (Path="..."); pull the quoted Path token.
						FParse::Value(*Raw, TEXT("Path="), PackagesRoot);
					}
				}
			}
			if (PackagesRoot.IsEmpty())
			{
				UE_LOG(LogTheatre, Warning,
					TEXT("[B1] Could not resolve TheatreStageSettings.PackagesRoot from the Theatre config; leaving /Game -> shell content."));
				return;
			}

			// Compose <PackagesRoot>/<MVL_PROJECT>/Content.
			ShowContentDir = FPaths::Combine(PackagesRoot, ShowProject, TEXT("Content"));
		}

		// Shared tail (both paths). Require the resolved dir on disk (fail-safe gate: a wrong/empty
		// source yields a non-existent dir -> we bail rather than remount to garbage, so a bad
		// config/override degrades to the current empty-stub behavior, not a crash).
		FPaths::NormalizeDirectoryName(ShowContentDir);
		if (!IFileManager::Get().DirectoryExists(*ShowContentDir))
		{
			UE_LOG(LogTheatre, Warning,
				TEXT("[B1] Show content dir '%s' does not exist; leaving /Game -> shell content (fail-safe)."),
				*ShowContentDir);
			return;
		}

		// (c) Swap the /Game mount. RootPath MUST be exactly "/Game/" (trailing slash) to hit
		//     the same RootPathTree key the engine registered (GameRootPath, PackageName.cpp:458).
		const FString GameRoot = TEXT("/Game/");
		const FString OldGameDir = FPaths::ProjectContentDir(); // the shell's own Content (currently mounted)

		// RegisterMountPoint -> ConstructMountPoint normalizes (ConvertToRelativePath + trailing
		// slash, PackageName.cpp:287-294), so an absolute path is accepted as-is; we add the
		// trailing slash for parity with how the engine stores content paths.
		FString NewGameDir = ShowContentDir;
		if (!NewGameDir.EndsWith(TEXT("/")))
		{
			NewGameDir += TEXT("/");
		}

		UE_LOG(LogTheatre, Display, TEXT("[B1] Repointing /Game mount:"));
		UE_LOG(LogTheatre, Display, TEXT("[B1]   MVL_PROJECT = %s"), *ShowProject);
		UE_LOG(LogTheatre, Display, TEXT("[B1]   old (shell) = %s"), *OldGameDir);
		UE_LOG(LogTheatre, Display, TEXT("[B1]   new (show)  = %s"), *NewGameDir);

		// Best-effort drop of the stale shell mount. Per the header this reports failure today
		// (startup mount is non-removable); the Register below is what actually repoints.
		FPackageName::UnRegisterMountPoint(GameRoot, OldGameDir);
		FPackageName::RegisterMountPoint(GameRoot, NewGameDir);

		// PROVE the repoint from the log: resolve a probe long-package-name and print the
		// on-disk path it now maps to. This is the verifiable evidence the swap took effect,
		// independent of the (expected-to-fail) UnRegister above.
		{
			FString ResolvedFilename;
			const bool bResolved = FPackageName::TryConvertLongPackageNameToFilename(
				FString(TEXT("/Game/sequences")), ResolvedFilename);
			UE_LOG(LogTheatre, Display,
				TEXT("[B1]   /Game/sequences now resolves to: '%s' (resolved=%d) -- expect it under the show tree."),
				*ResolvedFilename, bResolved ? 1 : 0);
		}

		// (d) Make the show assets discoverable to the Asset Registry (the Asset Library panel
		//     enumerates via the registry; a direct StaticLoadObject would also work without
		//     this). Post-Init the AssetRegistry module is up (it is a launcher dependency,
		//     TheatreEditorLauncher.Build.cs:23). bForceRescan=true so entries under the NEW
		//     /Game are (re)scanned.
		//     FRAGILITY: any entries the initial editor scan added for the shell's /Game are NOT
		//     purged here; harmless because the shell content is empty, but noted.
		if (FModuleManager::Get().IsModuleLoaded(TEXT("AssetRegistry")))
		{
			IAssetRegistry& AssetRegistry =
				FModuleManager::GetModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
			const TArray<FString> ScanPaths = { TEXT("/Game/sequences") };
			AssetRegistry.ScanPathsSynchronous(ScanPaths, /*bForceRescan*/ true);
			UE_LOG(LogTheatre, Display,
				TEXT("[B1]   AssetRegistry ScanPathsSynchronous(/Game/sequences, force) done."));
		}
		else
		{
			UE_LOG(LogTheatre, Warning,
				TEXT("[B1]   AssetRegistry module not loaded; skipped scan (StaticLoadObject may still resolve)."));
		}
	}

	// ---------------------------------------------------------------------------
	// Item 1: deterministically close + destroy every open USD stage, then full-purge GC,
	// BEFORE GEngineLoop.Exit() tears the process (and the USD dlls) down.
	//
	// ROOT CAUSE: AUsdStageActor holds pxr::UsdStage handles + the process-global UsdStageCache,
	// allocated by the usd_*.dll set - a SEPARATE allocator (mimalloc) from UE's GMalloc. If a
	// stage actor survives to the engine exit purge, its native members are released (mi_free)
	// while the USD dlls are being torn down -> access violation. We drain them HERE, while
	// everything is still alive, so the exit purge has no USD-backed objects left to free.
	//
	// ZERO-USD-LINK: the launcher never links the USD plugin, so we reach the stage actor ONLY by
	// reflection (FindObject<UClass> + FindFunction + ProcessEvent), mirroring
	// GetGeneratedComponentByReflection in TheatreViewportClient.cpp. AUsdStageActor::Reset() /
	// UnloadUsdStage() are NOT UFUNCTIONs, so they are unreachable this way; SetRootLayer(const
	// FString&) IS a BlueprintCallable UFUNCTION (USDStageActor.h:199-200), and SetRootLayer("")
	// is the actor's own close idiom (CloseUsdStage -> DiscardStage ->
	// UnrealUSDWrapper::EraseStageFromCache drains the pxr stage cache; USDStageActor.cpp:2483,
	// 3115, 318 - provided no other actor still references the stage, which holds once every
	// stage actor is closed here).
	void TeardownUsdStagesBeforeExit()
	{
		UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!EditorWorld)
		{
			// Not expected: FTheatreMainWindow::Shutdown() tears down UI only and never destroys
			// the editor world or GEditor's world context. Log (do NOT silently no-op) so a future
			// reorder that kills the world before here is caught rather than shipping a dead fix.
			UE_LOG(LogTheatre, Warning, TEXT("[shutdown] No editor world at USD teardown; skipping stage close."));
			return;
		}

		// The USDStage class by reflected name; null if the USD plugin was never loaded (no stage
		// ever opened this session) -> nothing to tear down, and no crash risk.
		UClass* StageClass = FindObject<UClass>(nullptr, TEXT("/Script/USDStage.UsdStageActor"));
		if (!StageClass)
		{
			UE_LOG(LogTheatre, Display, TEXT("[shutdown] USDStage class not loaded; no USD stages to close."));
			return;
		}

		// Collect before mutating - destroying actors while iterating the world is unsafe.
		TArray<AActor*> StageActors;
		for (TActorIterator<AActor> It(EditorWorld); It; ++It)
		{
			if (It->IsA(StageClass))
			{
				StageActors.Add(*It);
			}
		}

		const FName SetRootLayerName(TEXT("SetRootLayer"));
		for (AActor* StageActor : StageActors)
		{
			if (!StageActor)
			{
				continue;
			}

			// Close the stage first: SetRootLayer("") -> CloseUsdStage releases the pxr stage and
			// erases it from the stage cache, so destroying the actor frees no USD memory later.
			if (UFunction* SetRootLayerFn = StageActor->FindFunction(SetRootLayerName))
			{
				struct FSetRootLayerParms { FString RootFilePath; };
				FSetRootLayerParms Parms; // RootFilePath defaults to empty -> close the stage
				StageActor->ProcessEvent(SetRootLayerFn, &Parms);
			}
			else
			{
				UE_LOG(LogTheatre, Warning,
					TEXT("[shutdown] AUsdStageActor has no SetRootLayer UFUNCTION; destroying without an explicit close."));
			}

			StageActor->Destroy();
		}

		// Deterministic full purge so the (now stage-less) USD objects are collected HERE, while
		// the USD dlls are still loaded - not during the engine exit purge.
		CollectGarbage(RF_NoFlags, /*bPerformFullPurge*/ true);

		// Safety assertion AND confirmation. After the purge we expect ZERO stage actors and ZERO
		// USD-owned scene components; a nonzero count means something still holds a USD object and
		// the exit-purge crash risk remains. USD-generated components are mostly stock Engine
		// classes (UStaticMeshComponent, etc.), so we identify them by their owning stage actor,
		// not by class. Templates/CDOs are excluded (the AUsdStageActor CDO is always resident).
		int32 RemainingStageActors = 0;
		for (TObjectIterator<AActor> It; It; ++It)
		{
			if (It->IsA(StageClass) && !It->IsTemplate())
			{
				++RemainingStageActors;
			}
		}
		int32 RemainingUsdComponents = 0;
		for (TObjectIterator<USceneComponent> It; It; ++It)
		{
			const AActor* Owner = It->GetOwner();
			if (Owner && Owner->IsA(StageClass) && !Owner->IsTemplate())
			{
				++RemainingUsdComponents;
			}
		}

		UE_LOG(LogTheatre, Display,
			TEXT("[shutdown] Closed %d USD stage actor(s); after full purge: %d stage actor(s), %d USD scene component(s) remain (expect 0/0)."),
			StageActors.Num(), RemainingStageActors, RemainingUsdComponents);
	}

}

/**
 * Launch sequence mirrors Engine/Source/Programs/LiveLinkHub/.../LiveLinkHubRun.cpp:
 *   FCommandLine::Set -> set project path -> GEngineLoop.PreInit -> GEngineLoop.Init
 *   -> custom Tick loop until IsEngineExitRequested().
 *
 * We deliberately do NOT call EditorInit() and do NOT load the LevelEditor module,
 * so the stock Level-Editor chrome never appears. We reuse the stock GEditor
 * (UUnrealEdEngine), which FEngineLoop::Init() creates for a TargetType.Editor build
 * (LaunchEngineLoop.cpp: GEngine = GEditor = GUnrealEd = NewObject<UUnrealEdEngine>(...)),
 * along with the editor world (EWorldType::Editor) created inside UEditorEngine::Init.
 */
int32 RunTheatreEditor(const TCHAR* CommandLine)
{
	FTaskTagScope Scope(ETaskTag::EGameThread);

	// Needs to be initialized early for splash / mount points / plugin search paths.
	FCommandLine::Set(CommandLine);

	const FText AppName = NSLOCTEXT("Theatre", "SplashTextName", "Theatre");
	// Splash text layout. Rects are ABSOLUTE pixels in the splash bitmap's own space - the
	// splash window is created at the raw bitmap size (WindowsPlatformSplash.cpp:495), so
	// there is no DPI scaling to compensate for. RegisterUserSplashText runs BEFORE the
	// bitmap is loaded, so these cannot be expressed relative to the image at runtime:
	// keep SplashW/H in sync with Content/Splash/EdSplash.png by hand.
	constexpr int32 SplashW = 1440;
	constexpr int32 SplashH = 640;

	constexpr int32 MarginX = 10;              // left gutter, shared by every line
	constexpr int32 FirstLineY = SplashH - 75; // top of the first line
	constexpr int32 LineGap = 32;              // <-- "spacing between them" lives here

	struct FSplashLine
	{
	      SplashTextType::Type      Slot;
	      ESplashTextSizeType       Size;
	      ESplashTextBrightnessType Brightness;
	      FText                     Text;
	};

	const FSplashLine Lines[] =
	{
	      { SplashTextType::User1, ESplashTextSizeType::Title,  ESplashTextBrightnessType::High, NSLOCTEXT("Theatre", "SplashName",    "Theatre")            },
	      { SplashTextType::User2, ESplashTextSizeType::Normal, ESplashTextBrightnessType::Low,  NSLOCTEXT("Theatre", "SplashVersion", "2.3.0")              },
	};

	int32 CursorY = FirstLineY;
	for (const FSplashLine& Line : Lines)
	{
	      FPlatformRect Rect;
	      Rect.Left   = MarginX;
	      Rect.Top    = CursorY;
	      Rect.Right  = SplashW - MarginX;
	      Rect.Bottom = CursorY + LineGap;

	      FPlatformSplash::RegisterUserSplashText(Line.Slot, Rect, Line.Size, Line.Brightness);
	      FPlatformSplash::SetSplashText(Line.Slot, Line.Text);

	      CursorY += LineGap;   // per-line offsets: give each entry its own gap if you want
	}

	// Suppress the stock bottom-left cluster - its rects are hardcoded (lines 657-693) and
	// cannot move without another engine edit. The paint loop skips empty text (line 116).
	const FText Blank = FText::FromString(TEXT(" "));
	FPlatformSplash::SetSplashText(SplashTextType::GameName,	  Blank);
	FPlatformSplash::SetSplashText(SplashTextType::VersionInfo1,  Blank);
	FPlatformSplash::SetSplashText(SplashTextType::CopyrightInfo, NSLOCTEXT("Theatre", "SplashCopyright", "\u00A9 Mihira Visual Labs"));
#if PLATFORM_WINDOWS
     // --- Splash typography ---------------------------------------------------------------
     // MUST run before GEngineLoop.PreInit: PreInit calls FPlatformSplash::Show(), which spawns
     // the splash thread and creates the GDI fonts. RegisterUserSplashFont check()s that the
     // thread does not exist yet.
     //
     // Requires the RegisterUserSplashFont hook in ApplicationCore's WindowsPlatformSplash
     // (see Tools/engine-patches/splash-font-hook.patch). If that patch is missing after an
     // engine resync this block will not compile - that is the intended failure mode.
     {
             // Inter is NOT a Windows system font. Load it privately into this process so we do not
             // depend on a per-machine install: FR_PRIVATE fonts are visible to this process only,
             // on every thread, so the splash thread's CreateFontIndirect can resolve it.
             const FString FontPath = FPaths::ConvertRelativePathToFull(FPaths::EnginePluginsDir() / TEXT("Theatre/Content/Slate/Fonts/Inter-Medium.ttf"));

             if (AddFontResourceExW(*FontPath, FR_PRIVATE, nullptr) == 0)
             {
                     UE_LOG(LogTheatre, Warning, TEXT("Splash font not loaded: '%s'. Splash text falls back to the system font."), *FontPath);
             }

             // NOTE lfHeight sign: NEGATIVE = em height, which is what design tools mean by "10px".
             // The engine's own defaults (11/12/18) are POSITIVE cell heights (glyphs ~25% smaller),
             // so do not copy those numbers across.
             //
             // NOTE face name: GDI's family model holds 4 styles max, so Inter's non-RIBBI weights
             // install as their own families. Verify the real name before trusting "Inter Medium".
             const TCHAR* SplashFace = TEXT("Inter 18pt 18pt Medium");
             FPlatformSplash::RegisterUserSplashFont(ESplashTextSizeType::Small,  SplashFace, -12, FW_MEDIUM);
             FPlatformSplash::RegisterUserSplashFont(ESplashTextSizeType::Normal, SplashFace, -14, FW_MEDIUM);
             FPlatformSplash::RegisterUserSplashFont(ESplashTextSizeType::Title,  SplashFace, -20, FW_MEDIUM);
     }
#endif // PLATFORM_WINDOWS

#if !UE_BUILD_SHIPPING
	if (FParse::Param(CommandLine, TEXT("WaitForDebugger")))
	{
		while (!FPlatformMisc::IsDebuggerPresent())
		{
			FPlatformProcess::Sleep(0.1f);
		}
		UE_DEBUG_BREAK();
	}
#endif

	// Resolve which project to open.
	//
	// Multi-project ("Option A") path: if the caller passes an external project on the
	// command line - either -project="<path>" or a leading <path>.uproject token - we open
	// THAT project so Theatre.exe runs in a show's content + plugin context (e.g. a show's
	// bb3.uproject, whose UTheatreShots assets need the Theatre plugin to deserialize).
	// This mirrors the generic engine resolution in LaunchEngineLoop.cpp
	// (ParseGameProjectFromCommandLine / LaunchSetGameName), where -project= takes
	// precedence over the first token.
	//
	// Default path: with no external project we fall back to our own minimal baked
	// TheatreEditor.uproject shipped next to this program (relative to Engine/Binaries/Win64).
	FString ExternalProjectPath;
	{
		FString ProjectOption;
		if (FParse::Value(CommandLine, TEXT("project="), ProjectOption) && !ProjectOption.IsEmpty())
		{
			ExternalProjectPath = ProjectOption.TrimQuotes();
		}
		else
		{
			const TCHAR* TokenCursor = CommandLine;
			FString FirstToken = FParse::Token(TokenCursor, /*bUseEscape*/ false);
			FirstToken.TrimStartInline();
			if (FirstToken.Len() && !FirstToken.StartsWith(TEXT("-")) &&
				FPaths::GetExtension(FirstToken) == TEXT("uproject"))
			{
				ExternalProjectPath = MoveTemp(FirstToken);
			}
		}
	}

	const bool bHasExternalProject = !ExternalProjectPath.IsEmpty();

	if (bHasExternalProject)
	{
		if (FPaths::FileExists(ExternalProjectPath))
		{
			FPaths::SetProjectFilePath(ExternalProjectPath);
			UE_LOG(LogTheatre, Display, TEXT("Opening external project: %s"), *ExternalProjectPath);
		}
		else
		{
			// Fail loud at the boundary: an explicit project request that does not resolve
			// is a caller error, not something to silently paper over with the baked project.
			UE_LOG(LogTheatre, Error, TEXT("Requested project '%s' does not exist; aborting."), *ExternalProjectPath);
			return 1;
		}
	}
	else
	{
		const TCHAR* const DevelopmentProjectPath = TEXT("../../Source/Programs/TheatreEditor/TheatreEditor.uproject");
		if (FPaths::FileExists(DevelopmentProjectPath))
		{
			FPaths::SetProjectFilePath(DevelopmentProjectPath);
		}
		else
		{
			UE_LOG(LogTheatre, Warning, TEXT("Could not find TheatreEditor.uproject at '%s'; continuing without project context."), DevelopmentProjectPath);
		}
	}

	// Used by Live Coding, among other things.
	FPlatformMisc::SetUBTTargetName(TEXT("TheatreEditor"));

	// Start up the main loop. We pass the project path first so it is treated as the
	// project token (same as LiveLinkHub).
	int32 Result = GEngineLoop.PreInit(*FString::Printf(TEXT("%s %s"),
		*FPaths::GetProjectFilePath(), CommandLine));

	// Ensure FEngineLoop::Exit is called on every return path.
	ON_SCOPE_EXIT
	{
		GEngineLoop.Exit();
	};

	if (Result != 0)
	{
		UE_LOG(LogTheatre, Error, TEXT("EngineLoop PreInit failed (%i)"), Result);
	}

	if (Result != 0 || IsEngineExitRequested())
	{
		return Result;
	}

	// Register the viewport navigation command set. Normally EditorInit() does this
	// (UnrealEd/Private/UnrealEdMisc.cpp), but we deliberately skip EditorInit to avoid
	// summoning the Level Editor - so we must register it ourselves or the first
	// FEditorViewportClient::Tick() asserts in TCommands<FViewportNavigationCommands>::Get().
	// This mirrors the standalone ChaosVisualDebugger program, which registers exactly
	// this one command set between PreInit and Init. (FEditorViewportCommands is
	// registered separately inside SEditorViewport::Construct.)
	FViewportNavigationCommands::Register();

	Result = GEngineLoop.Init();

	// At this point GEditor (UUnrealEdEngine) exists and the editor world is live.
	// Avoid CPU throttling so the realtime viewport keeps rendering while unfocused.
	if (GEditor)
	{
		GEditor->ShouldDisableCPUThrottlingDelegates.Add(
			UEditorEngine::FShouldDisableCPUThrottling::CreateLambda([]() { return true; }));
	}

	// The editor world created by UEditorEngine::Init is EMPTY (no floor / sky / lights),
	// so the viewport renders a flat grey clear. Load the stock engine "Default" template
	// (Floor + DirectionalLight + SkyLight + SkyAtmosphere) so there is real geometry and
	// lighting to prove the renderer/Lumen path. LoadAsTemplate=true loads it into an
	// untitled package (nothing to save, no prompt) - the same path the Level Editor's
	// "New Level from Template" uses (LevelEditorActions.cpp). Because our viewport client
	// resolves GetEditorWorldContext().World() dynamically each frame, it picks up this
	// newly loaded world automatically.
	// Only force the stock template when running our own baked shell. When an external
	// show project is opened, let it bring up its own content / editor-startup map
	// normally instead of overwriting it with the engine template.
	if (!bHasExternalProject)
	{
		const FString TemplatePackage = TEXT("/Engine/Maps/Templates/Template_Default");
		const FString TemplateFilename = FPackageName::LongPackageNameToFilename(
			TemplatePackage, FPackageName::GetMapPackageExtension());

		const bool bLoaded = FEditorFileUtils::LoadMap(TemplateFilename, /*LoadAsTemplate*/ true, /*bShowProgress*/ false);

		if (UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr)
		{
			const int32 NumActors = EditorWorld->PersistentLevel ? EditorWorld->PersistentLevel->Actors.Num() : -1;
			UE_LOG(LogTheatre, Display, TEXT("Template map load %s. Editor world '%s' has %d actors."),
				bLoaded ? TEXT("succeeded") : TEXT("FAILED"), *EditorWorld->GetName(), NumActors);
		}
		else
		{
			UE_LOG(LogTheatre, Error, TEXT("No editor world available after template map load attempt (loaded=%d)."), bLoaded ? 1 : 0);
		}
	}

	// B1: repoint /Game from the shell's own (empty) Content to the show project's UE Content.
	// MUST run here: after GEngineLoop.Init() (the Theatre plugin module is PostEngineInit, so
	// it - and its config - is already loaded), and BEFORE FTheatreMainWindow::Get().Initialize()
	// below. Ordering is load-bearing: the plugin's TryAutoOpenScene ticker (TheatreEditor.cpp:272)
	// keeps polling until the shell's root window exists (created inside Initialize()), so
	// OpenFile -> UTheatreTimeline::LoadScene cannot touch /Game until AFTER this repoint.
	// Nothing between Init() and here loads a /Game asset (the template map above is /Engine).
	// Blank-shell only: see RepointGameMountToShowProject().
	if (!bHasExternalProject)
	{
		RepointGameMountToShowProject();
	}

	// Build our own branded window + viewport, and hide the splash, BEFORE loading any
	// USD. A cold USD load (mesh + Nanite + DDC build of a full film shot) blocks the
	// game thread for a long time; doing it after the window exists means the user sees
	// the Theatre window populate rather than staring at the splash screen.
	FTheatreMainWindow::Get().Initialize();
	FPlatformSplash::Hide();

	// USD AnimSequence compression fix-up, run as a lightweight periodic poll for the WHOLE
	// session. The USD SkelRoot translator creates UAnimSequences (USDSkelRootTranslator.cpp)
	// with null Bone/CurveCompressionSettings; in this minimal target they do not inherit the
	// project defaults, so compression fails and the skeletal mesh evaluates to its reference
	// (T) pose with an "AnimationCompression request failed" warning.
	//
	// These sequences appear ASYNCHRONOUSLY and at unpredictable times in the real mvlShell
	// flow - after the plugin's initial OpenFile -> OpenStage, AND after each EnterShotDesign
	// (value-clip anims loaded on Shot Design entry). There is no single deterministic point
	// to run the fix, so we poll for the entire session rather than once at startup. It is NOT
	// gated on any command-line stage load (that dev path has been removed).
	//
	// FixUsdAnimCompressionSettings is idempotent and cheap: it early-outs per sequence unless
	// Bone/Curve settings are null, so a steady-state pass (nothing to fix) is just a
	// TObjectIterator sweep. We poll every ~30 ticks (~0.5s @ 60fps) to keep even that cost
	// negligible, and only log when we actually fixed something (NumFixed > 0) to avoid spam.
	constexpr int32 AnimFixPollIntervalTicks = 30;
	int32 TickCount = 0;

	while (!IsEngineExitRequested())
	{
		GEngineLoop.Tick();

		if ((TickCount % AnimFixPollIntervalTicks) == 0)
		{
			const int32 NumFixed = FixUsdAnimCompressionSettings();
			if (NumFixed > 0)
			{
				UE_LOG(LogTheatre, Display, TEXT("Assigned default compression settings + recompressed %d USD AnimSequence(s)."), NumFixed);
			}
		}
		++TickCount;
	}

	FTheatreMainWindow::Get().Shutdown();

	// Item 1: close + destroy every open USD stage and full-purge GC while GEditor, the editor
	// world, and the USD dlls are all still alive - BEFORE the ON_SCOPE_EXIT GEngineLoop.Exit()
	// above fires its exit purge (which would otherwise free USD-backed objects during USD dll
	// teardown -> mi_free access violation). Safe to run after Shutdown(): that tears down UI
	// only and leaves GEditor's editor world context intact.
	TeardownUsdStagesBeforeExit();

	return Result;
}
