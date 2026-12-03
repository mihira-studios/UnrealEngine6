// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreEditor.h"
#include "Generate/TheatreGenerateHost.h"
#include "TheatreRenderChild.h"
#include "TheatreSceneViewLightLock.h"
#include "TheatreDefaultLightRig.h"
#include "TheatreTagOutline.h"
#include "TheatreMatteView.h"

#include "LevelEditor.h"
#include "Interfaces/IMainFrameModule.h"
#include "Modules/ModuleManager.h"
#include "Editor/UnrealEdEngine.h"
#include "UnrealEdGlobals.h"
#include "Subsystems/EditorActorSubsystem.h"
#include "Selection.h"
#include "Components/SceneComponent.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateBrush.h"

#include "Framework/Docking/TabManager.h"
#include "Widgets/SWidget.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Docking/SDockTab.h"
#include "Core/TheatreTabFactory.h"
#include "Widgets/STheatreAutoSaveToast.h"
#include "Widgets/STheatreToast.h"
#include "Sync/TheatreSyncAccess.h"
#include "TheatreSceneCameraSelectionGuard.h"
#include "TheatreSceneCamera.h"
#include "SlateWidgetRegistry.h"
#include "Containers/Ticker.h"

#include "EngineUtils.h"
#include "IDesktopPlatform.h"
#include "DesktopPlatformModule.h"
#include "EditorDirectories.h"
#include "LevelEditorActions.h"
#include "USDStageActor.h"
#include "HAL/PlatformMisc.h"
#include "TheatreStageSettings.h"
#include "Settings/EditorLoadingSavingSettings.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/UsdStage.h"

#include "Actions/TheatreOpenUsdStage.h"
#include "TheatreUsdStageTreeView.h"
#include "TheatreOutliner.h"
#include "TheatreStatics.h"
#include "EngineUtils.h"
#include "USDStageActor.h"
#include "Framework/Commands/GenericCommands.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Docking/SDockTab.h"
#include "HAL/PlatformFileManager.h"
#include "ScopedTransaction.h"
#include "LevelSequence.h"
#include <Subsystems/UnrealEditorSubsystem.h>
#include "LevelEditorViewport.h"
#include <Editor/ObjectPositioning.h>

#include "FTheatreAppStyle.h"
#include "NavigationSystem.h"
#include "Actors/TheatreActor.h"
#include "Components/TheatrePathFollowingComponent.h"
#include "DefaultMovementSet/NavMoverComponent.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "SceneView.h"
#include "SLevelViewport.h"
#include "StatusBarSubsystem.h"
#include "WidgetDrawerConfig.h"

#include "HAL/IConsoleManager.h"
#include "OutputLogModule.h"
#include "Toolkits/FConsoleCommandExecutor.h"
#include "OutputLogCreationParams.h"
#include "Widgets/SWindow.h"

#include "ITheatreViewportService.h"
#include "ITheatreChipFactory.h"
#include "TheatreChipFactory.h"
#include "TheatreSceneDraftCloseGuard.h"
#include "TheatreUnsavedStageCloseGuard.h"
#include "TheatreCameraConsoleModule.h"
#include "Features/IModularFeatures.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"

#include "STheatreDetailsPanel.h"
#include "Details/TheatreDetailsContext.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreIconToggleButton.h"
#include "Widgets/STheatreToggleSwitch.h"
#include "Widgets/STheatreViewportAgentChat.h"
#include "TheatreFeedbackContext.h"
#include "TheatreUsdOutlinerViewModels.h"
#include "Widgets/STheatreMediaPanel.h"
#include "Widgets/STheatreViewportToolbar.h"
#include "Widgets/STheatreTimeline.h"
#include "Systems/TheatreTimeline.h"
#include "Systems/TheatreShotsFromCatalog.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/STheatreNewStageDialog.h"
#include "Widgets/STheatreUsdLayerStackView.h"

#define LOCTEXT_NAMESPACE "FTheatreEditorModule"

namespace TheatreAutoSave
{
	/**
	 * How often TickAutoSave runs - NOT the autosave interval, which is a user setting measured in
	 * minutes. Sub-second because two visible things hang off this tick: the Save button's dirty dot,
	 * which should appear as soon as an edit lands, and the moment the countdown card opens. The tick
	 * itself only reads a few flags and one cached layer's dirty bit; the countdown NUMBER is computed
	 * per paint, so it stays smooth regardless of this rate.
	 */
	constexpr float TickIntervalSeconds = 0.5f;

	/**
	 * Quiet period required before a due autosave is allowed to fire. Saving dispatches Python on the
	 * game thread, so it must not land in the middle of a gizmo drag or a keystroke run. Well under
	 * the engine's own 30s equivalent (AutoSaveInteractionDelayInSeconds): a USD layer write is far
	 * cheaper than a package save, so it needs a pause, not an absence.
	 */
	constexpr double IdleRequiredSeconds = 3.0;

	/** How long the "Stage saved" confirmation stays up after the save. */
	constexpr double SavedToastSeconds = 2.0;

}

namespace
{
	static const FName LevelEditorModuleName("LevelEditor");

	// On-screen HEIGHT of the Asset Library bottom strip (the chip-dock slice thickness / PanelSize).
	// The Outliner's height pin against this lane is now enforced launcher-side (STheatreChipDock
	// EdgeReserve), not from a plugin-side reserve - see BuildOutlinerOverlay.
	// 260 + 44: the category chips moved out of the header onto their own row (STheatreAssetLibrary), and the
	// strip grew by that row so the shelf keeps the height it had.
	constexpr float TheatreAssetLibraryStripHeight = 304.f;

	// Shared drawer-tab metrics. Width 0 auto-sizes the tab to its hint text (the two hints differ in
	// length, and a fixed width would either clip the longer one or pad the shorter). The height is
	// deliberately shallow: the tab is flush against the window bottom, so only its top half reads as
	// a rounded lip - a taller tab starts looking like a docked bar instead of a drawer edge.
	constexpr float TheatreDrawerTabWidth = 0.f;
	constexpr float TheatreDrawerTabHeight = 30.f;

	// On-screen WIDTH of the agent chat pill (MountAgentChatOverlay). A number rather than a fraction of
	// the viewport because the pill shares the bottom-left media row's baseline: what it has to stay clear
	// of is that row, whose width is absolute. Clamped down at layout time on windows too narrow for a
	// centred pill of this width to clear the row.
	constexpr float TheatreAgentChatPillWidth = 720.f;

	/**
	 * The chip dock's standard chrome gap, read from the launcher so plugin chrome spaces itself
	 * IDENTICALLY to the dock's own floats. Never hard-code this: the whole point is that the
	 * Timeline -> Media Panel -> Outliner gaps stay equal to the dock's if it is ever retuned.
	 *
	 * The fallback only applies when there is no chip dock at all (loaded outside Theatre.exe), in
	 * which case nothing is laid out and the value is unused - so it is a placeholder, not a mirror.
	 */
	static float GetChromeGap()
	{
		if (ITheatreViewportService* VS = GetTheatreViewportService())
		{
			const float Gap = VS->GetDockChromeGap();
			if (Gap > 0.f)
			{
				return Gap;
			}
		}
		return 16.f;
	}

	// Single source of truth for the Asset Library chip-dock panel descriptor. Shared by the initial
	// mount (TryMountOutlinerOverlay) and the mode-driven show/hide (SetAssetLibraryChipVisible) so the
	// chip re-appears identically after being hidden. Keep in sync with nothing else - this IS the def.
	//
	// bInitiallyOpen is a PARAMETER rather than a hard-coded true because unregistering the panel
	// destroys the launcher-side open flag: the caller passes the state it snapshotted before hiding,
	// so a drawer the user deliberately collapsed stays collapsed across a mode switch. See
	// FTheatreEditorModule::bAssetLibraryPanelOpen.
	static FTheatreDockPanelDesc MakeAssetLibraryDockDesc(bool bInitiallyOpen)
	{
		FTheatreDockPanelDesc Desc;
		Desc.Id = FName("TheatreAssetLibrary");
		// No dock chip: the minimized affordance is the hand-built restore chip in the bottom-left
		// vertical stack (see MountMediaPanelOverlay), standardized with Outliner/Timeline/Media
		// Panel. ToggleKey below still works -- STheatreChipDock's key routing reads Panels, not
		// Chips, so "3" keeps opening/closing this panel with no chip registered at all.
		Desc.bRegisterChip = false;
		Desc.PanelEdge = ETheatreDockEdge::Bottom;   // full-width bottom bar
		Desc.bDisplaceViewport = false;
		Desc.bFullSpan = true;
		Desc.bWrapInStrip = true;
		Desc.PanelSize = TheatreAssetLibraryStripHeight;  // bar HEIGHT (shared constant)
		Desc.bInitiallyOpen = bInitiallyOpen;
		Desc.ToggleKey = FName("Three");                  // the "press 3" the drawer tab advertises
		return Desc;
	}

	// On-screen HEIGHT of the Timeline bottom strip. Taller than the Asset Library strip (the mockup's
	// shot-track area is ~the bottom third: header + timecode ruler + track rows + "+ New Shot" footer).
	// Tunable - eyeball against new_theatre_chrome_2.png. The Outliner pins above it automatically
	// (STheatreChipDock EdgeReserve reads this PanelSize when the Timeline is registered).
	constexpr float TheatreTimelineStripHeight = 340.f;

	// The Timeline drawer's height for the view it shows. The shot view keeps TheatreTimelineStripHeight for its take
	// rows; the scene view has a single row of shots, so it fits that row: card padding (8 + 8), header with its
	// divider (41), the slim TIMECODE ruler band (about 24), the row's padding (5 above, 11 below) and the row itself.
	static float GetTimelineStripHeight()
	{
		const UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		if (TSS && TSS->GetCurrentShot())
		{
			return TheatreTimelineStripHeight;
		}
		return 16.f + 41.f + 24.f + 16.f + FTheatreAppStyle::Get().GetFloat("Theatre.Timeline.SceneShotRowHeight");
	}

	// Single source of truth for the Timeline chip-dock panel descriptor. Mirrors the Asset Library
	// bottom strip - the two are mutually exclusive (opposite modes), so both being full-span bottom
	// panels is fine. Shared by SetTimelinePanelVisible so re-registration is identical each time.
	// bInitiallyOpen is a parameter for the same reason as MakeAssetLibraryDockDesc above; see
	// FTheatreEditorModule::bTimelinePanelOpen.
	static FTheatreDockPanelDesc MakeTimelineDockDesc(bool bInitiallyOpen)
	{
		FTheatreDockPanelDesc Desc;
		Desc.Id = FName("TheatreTimeline");
		// No dock chip: the minimized affordance is the hand-built restore chip in the bottom-left
		// vertical stack (see MountMediaPanelOverlay), standardized with Outliner/Asset Library/Media
		// Panel. ToggleKey below still works -- STheatreChipDock's key routing reads Panels, not
		// Chips, so "3" keeps opening/closing this panel with no chip registered at all.
		Desc.bRegisterChip = false;
		Desc.PanelEdge = ETheatreDockEdge::Bottom;   // full-width bottom bar
		Desc.bDisplaceViewport = false;
		Desc.bFullSpan = true;
		Desc.bWrapInStrip = true;
		Desc.PanelSize = GetTimelineStripHeight();  // bar HEIGHT: per view, see GetTimelineStripHeight
		// The band the Media Panel occupies above the Timeline's top edge: one chrome gap separating
		// the two, plus the panel's own height. The chip dock adds a further chrome gap above this when
		// pinning perpendicular floats, so the Outliner column ends exactly one gap above the Media
		// Panel - making Timeline -> Media Panel -> Outliner equidistant. Derived, never hard-coded:
		// the Media Panel declares its own height and the dock declares its own gap.
		Desc.ExtraOverflow = GetChromeGap() + STheatreMediaPanel::PanelHeight;
		Desc.bInitiallyOpen = bInitiallyOpen;
		Desc.ToggleKey = FName("Three");                   // same key as the Asset Library; never co-registered
		return Desc;
	}

}

const FName FTheatreEditorModule::TheatreAssetLibraryDrawerId = FName("MvlTheatrePanel");
const FName FTheatreEditorModule::TheatreAgentChatDrawerId = FName("TheatreAgentChat");
const FName FTheatreEditorModule::MVLAnyTabId = FName(TEXT("MVLAnyTab"));
const FName FTheatreEditorModule::TabId_HelloWorld = FName(TEXT("HelloWorld"));


void FTheatreEditorModule::StartupModule()
{
	if (IsRunningCommandlet())
	{
		return;
	}

	// A render child (-TheatreRenderManifest) runs next to the lead's editor on the same project and must stay
	// headless and write-free: no panels, no scene auto-open (it opens only the manifest's stage), and above all no
	// Theatre autosave, which would save stage layers from inside the render. ShutdownModule is null-guarded
	// throughout, so skipping everything below is safe.
	if (TheatreRenderChild::IsRenderChild())
	{
		// The engine's package autosave would still fire on the child's untitled level. In memory only, as in the
		// shell (see DisableEnginePackageAutoSave).
		DisableEnginePackageAutoSave();
		UE_LOG(LogTemp, Display, TEXT("[render child] TheatreEditor UI, scene auto-open and autosave NOT started."));
		return;
	}

	// Session-wide: keep the scene camera (cam_<scope>) and its `cameras` scope out of the editor selection.
	TheatreSceneCameraSelectionGuard::Install();

	PanelState = MakeShareable(new FTheatrePanelState());

	// Selection outline in each slot's colour tag, and the Matte View toggle (ADR 65).
	FTheatreTagOutline::Startup();
	FTheatreSceneViewLightLock::Startup();
	FTheatreMatteView::Startup();
	// Generate It (doc 135; doc 140 s3: one host tab, one document tab per asset): the asset library opens it through
	// FTheatreGenerateWindowHooks. The builds themselves belong to UTheatreGenerateBuildService (an editor subsystem).
	TheatreGenerateHost::Startup();
	// Blocking mode shell (C4). Constructed here (not on first use) so FTheatreBlockingMode::Get() / IsActive() are
	// valid for every visibility lambda below; it stays inert until Enter().
	{
		FTheatreBlockingMode::FHost BlockingHost;
		BlockingHost.IsTimelinePanelRegistered = [this]() { return bTimelinePanelRegistered; };
		BlockingHost.IsShotDesignMode = [this]() { return bIsShotDesignMode; };
		BlockingHost.IsSceneViewActive = [this]() { return IsInShotDesignSceneView(); };
		BlockingMode = MakeUnique<FTheatreBlockingMode>(MoveTemp(BlockingHost));
	}

	// Publish the chip factory so the launcher's chip dock can build chips from the studio
	// STheatreIconButton without static-linking this plugin (mirror of the viewport-service bus).
	// Registered before the panels so the very first chip-dock rebuild already finds it.
	ChipFactory = MakeShared<FTheatreChipFactory>();
	IModularFeatures::Get().RegisterModularFeature(ITheatreChipFactory::GetFeatureName(), ChipFactory.Get());

	SceneDraftCloseGuard = MakeShared<FTheatreSceneDraftCloseGuard>();
	IModularFeatures::Get().RegisterModularFeature(ITheatreAppCloseGuard::GetFeatureName(), SceneDraftCloseGuard.Get());

	// After the scene-draft guard (registration order = ask order): applying a draft rewrites shot files and reloads
	// the scene first, and only then is "is the stage dirty" the right question.
	UnsavedStageCloseGuard = MakeShared<FTheatreUnsavedStageCloseGuard>(
		[this]() { return ResolveStageActorForAutoSave(); },
		[this]() { return IsInShotDesignSceneView(); });
	IModularFeatures::Get().RegisterModularFeature(ITheatreAppCloseGuard::GetFeatureName(), UnsavedStageCloseGuard.Get());

	// --- Engine console command executor ("Cmd") --------------------------------------------------
	// Without this, the Log window's console offers ONLY Python and Python (REPL), so every engine
	// console command (Trace.Start, stat *, Theatre.MeasureRecompose, Theatre.TheatreExecutePythonCmd)
	// is fed to the Python interpreter and comes back as a SyntaxError - which reads like the command
	// not existing rather than like it went to the wrong executor.
	//
	// The reason is structural, not a missing config: UnrealEd registers the "Cmd" executor in
	// FUnrealEdMisc::OnInit (UnrealEdMisc.cpp:305), which runs from EditorInit() - and the Theatre
	// launcher deliberately never calls EditorInit(), so nothing ever registers it. PythonScriptPlugin
	// registers its own executors from its module startup, which is why only those appear.
	//
	// Guarded by an actual capability check rather than a "are we in the shell" test: inside the stock
	// editor UnrealEd has already registered one, and adding a second would put a duplicate "Cmd" in the
	// dropdown. We only own (and therefore only unregister) the one we created.
	{
		bool bCmdExecutorPresent = false;
		for (IConsoleCommandExecutor* Executor :
			 IModularFeatures::Get().GetModularFeatureImplementations<IConsoleCommandExecutor>(
				 IConsoleCommandExecutor::ModularFeatureName()))
		{
			if (Executor && Executor->GetName() == FConsoleCommandExecutor::StaticName())
			{
				bCmdExecutorPresent = true;
				break;
			}
		}

		if (!bCmdExecutorPresent)
		{
			ConsoleCmdExecutor = MakeUnique<FConsoleCommandExecutor>();
			IModularFeatures::Get().RegisterModularFeature(
				IConsoleCommandExecutor::ModularFeatureName(), ConsoleCmdExecutor.Get());
			UE_LOG(LogTemp, Display, TEXT("[console] registered the engine 'Cmd' console executor (EditorInit is skipped in this shell)"));
		}
	}

	// NOTE: the Theatre-styled slow-task dialog is NOT installed here. It is installed from
	// TryMountOutlinerOverlay, because the shell test it needs (the viewport-service bus) is not
	// satisfiable this early - see InstallTheatreFeedbackContext.

	// Register the Slate widget factories (asset library / timeline / agent chat / ...).
	// Register() + Create() both happen inside this module, so they share the single
	// per-DLL FSlateWidgetRegistry instance (it is a header-only singleton; a cross-module
	// Create() would hit a different, empty copy).
	FTheatreTabFactory::RegisterAll();

	// --- Standalone Theatre shell hosting -------------------------------------------
	//
	// Historically the panels were injected into the forked Level Editor via the
	// FLevelEditorModule OnBuildTheatre* delegate seams, kicked off from
	// OnMainFrameCreationFinished. The standalone Theatre.exe shell boots NO Level Editor
	// and NO MainFrame, so those seams never fire (and are being removed from engine
	// source). Instead every panel is registered here as a nomad tab spawner on the GLOBAL
	// tab manager - a properly exported, single-instance Slate singleton shared across all
	// modules - and the shell's window layout docks them by tab id. No engine seams, and
	// every widget-factory Create() call stays inside this module's DLL.
	auto RegisterPanel = [this](FName TabId, const FText& DisplayName)
	{
		if (FGlobalTabmanager::Get()->HasTabSpawner(TabId))
		{
			return;
		}
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
			TabId,
			FOnSpawnTab::CreateRaw(this, &FTheatreEditorModule::SpawnPanelTab, TabId))
			.SetDisplayName(DisplayName)
			.SetMenuType(ETabSpawnerMenuType::Hidden);
	};

	RegisterPanel(FName("TheatreToolbar"),      LOCTEXT("TheatreToolbarTab", "Toolbar"));
	RegisterPanel(FName("TheatreOutliner"),     LOCTEXT("TheatreOutlinerTab", "Outliner"));
	RegisterPanel(FName("TheatreDetails"),      LOCTEXT("TheatreDetailsTab", "Details"));
	RegisterPanel(FName("TheatreAssetLibrary"), LOCTEXT("TheatreAssetLibraryTab", "Asset Library"));
	RegisterPanel(FName("TheatreAgentChat"),    LOCTEXT("TheatreAgentChatTab", "Agent Chat"));

	// Timeline keeps its own spawner (SpawnTheatreTimelineTab).
	if (!FGlobalTabmanager::Get()->HasTabSpawner(FTheatreTabFactory::TabId_Timeline) &&
		!FGlobalTabmanager::Get()->HasTabSpawner(FName("TheatreTimeline")))
	{
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
			FName("TheatreTimeline"),
			FOnSpawnTab::CreateRaw(this, &FTheatreEditorModule::SpawnTheatreTimelineTab))
			.SetDisplayName(LOCTEXT("TheatreTimelineTab", "Timeline"))
			.SetMenuType(ETabSpawnerMenuType::Hidden);
	}

	// Scene auto-open (OpenFile) needs (a) the shell's root window for its modal "new stage"
	// dialog and (b) the mvlShell env context. The plugin module can load before the shell
	// window is built, so defer the open until a root window exists, then run it once.
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(
		this, &FTheatreEditorModule::TryAutoOpenScene), 0.25f);

	// Register the Outliner + Asset Library as chip-dock panels once the viewport-handle bus is
	// available. Polled because the plugin module can load before the launcher has registered the
	// bus (and, outside Theatre.exe, the bus never appears - then we give up).
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(
		this, &FTheatreEditorModule::TryMountOutlinerOverlay), 0.1f);

	// Camera Console viewfinder redesign: hide the Outliner/Timeline-or-AssetLibrary/Media-Panel
	// while the console's full-viewport overlay is open, restoring each on close. See
	// TickConsoleVisibilityCoordination's own comment for why this polls rather than subscribes.
	ConsoleVisibilityTickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(
		this, &FTheatreEditorModule::TickConsoleVisibilityCoordination), 0.1f);

	// Theatre's autosave. Ticked coarsely rather than run off a fixed-interval timer so a change to
	// the interval in Project Settings takes effect without a restart, and so the elapsed clock can be
	// held back while the user is mid-interaction. Runs in BOTH hosts: it no-ops when there is no
	// stage actor, which is every non-Theatre session in the stock editor.
	AutoSaveTickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(
		this, &FTheatreEditorModule::TickAutoSave), TheatreAutoSave::TickIntervalSeconds);
}

void FTheatreEditorModule::DisableEnginePackageAutoSave()
{
	// The engine's autosave (FPackageAutoSaver, created by UUnrealEdEngine and ticked every frame)
	// saves UE MAP AND ASSET PACKAGES. In Theatre that is pure churn: the editor world is an untitled
	// map that every USD-generated actor dirties, so it autosaves copies of a map nobody opens, while
	// the USD layers holding the actual work stay unsaved. Theatre's own autosave replaces it.
	//
	// bAutoSaveEnable is the ONLY gate that stops both halves. SuspendAutoSave() looks like the polite
	// lever but is leaky: CanAutoSave() never consults the suspend counter, so the countdown toast
	// still appears, and its "Save Now" button takes the force path, which skips the suspend check.
	//
	// In MEMORY only - deliberately no SaveConfig(), so the user's own EditorPerProjectUserSettings.ini
	// is never rewritten. The launcher's DefaultEditorPerProjectUserSettings.ini carries the same value
	// declaratively; this override is what makes it stick when a saved user ini already has the key.
	//
	// SHELL ONLY (called from TryMountOutlinerOverlay, so the viewport-service bus has confirmed we are
	// in Theatre.exe). Inside the stock editor the setting belongs to the user's whole editor session,
	// not to us - Theatre's autosave simply runs alongside theirs there.
	UEditorLoadingSavingSettings* LoadingSavingSettings = GetMutableDefault<UEditorLoadingSavingSettings>();
	if (!LoadingSavingSettings || !LoadingSavingSettings->bAutoSaveEnable)
	{
		return;
	}

	LoadingSavingSettings->bAutoSaveEnable = false;
	UE_LOG(LogTemp, Display,
		TEXT("[autosave] disabled the engine package autosave; Theatre saves the USD stage instead"));
}

void FTheatreEditorModule::MountAutoSaveToastOverlay()
{
	ITheatreViewportService* ViewportService = GetTheatreViewportService();
	if (!ViewportService)
	{
		// No shell (e.g. loaded inside the stock editor) - autosave still runs, it just has no card.
		return;
	}

	// Bottom-RIGHT, floating clear of whatever the dock currently occupies its edges with. Notifications
	// belong out of the way of the work, and the bottom-left media row plus the bottom-centre chat pill
	// already own the rest of that edge.
	//
	// Mounted ONCE for the session and hidden when idle, like the media panel - a card that mounts and
	// unmounts would have to re-enter the overlay stack at a different Z each time.
	AutoSaveToastOverlayWidget = SNew(SBox)
		.Visibility_Lambda([this]()
		{
			const bool bShow = AutoSaveCountdownEndTime != 0.0 || AutoSaveToastExpiryTime != 0.0;
			// SelfHitTestInvisible, not Visible: this box FILLS the viewport, so anything but this would
			// have its empty area swallow clicks meant for viewport navigation. The card itself keeps
			// normal hit-testing, which is what its two buttons need.
			return bShow ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
		})
		// Ordinary arrow cursor - see STheatreViewportToolbar for why overlay chrome must answer the
		// cursor query itself rather than letting the viewport's gizmo cursor leak through.
		.Cursor(EMouseCursor::Default)
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Bottom)
		.Padding_Lambda([]() -> FMargin
		{
			// Edge-based, not keyed on a drawer Id: the bottom edge holds the Asset Library in Set Design
			// and the Timeline in Shot Design, and GetDockEdgeChromeExtent also reports a COLLAPSED
			// drawer's tab - so the card rides up with an opening drawer and settles onto the tab when it
			// closes, with no invalidation of our own. Re-queried every layout pass.
			//
			// The right edge is cleared the same way, so the Camera Console (which docks there full-height
			// and paints ABOVE viewport overlays) slides the card aside instead of hiding it.
			const float Gap = GetChromeGap();
			float BottomExtent = 0.f;
			float RightExtent = 0.f;
			if (ITheatreViewportService* VS = GetTheatreViewportService())
			{
				BottomExtent = VS->GetDockEdgeChromeExtent(ETheatreDockEdge::Bottom);
				RightExtent = VS->GetDockEdgeChromeExtent(ETheatreDockEdge::Right);
			}

			return FMargin(0.f, 0.f, RightExtent + Gap, BottomExtent + Gap);
		})
		[
			SNew(STheatreAutoSaveToast)
			.Mode_Lambda([this]()
			{
				// Countdown wins while one is running: a Skip-then-immediate-redue sequence would
				// otherwise flash the confirmation over a live countdown.
				return AutoSaveCountdownEndTime != 0.0
					? STheatreAutoSaveToast::EMode::Countdown
					: STheatreAutoSaveToast::EMode::Saved;
			})
			.SecondsRemaining_Lambda([this]()
			{
				if (AutoSaveCountdownEndTime == 0.0)
				{
					return 0;
				}
				// Computed per paint rather than per tick, so the number counts down smoothly however
				// coarsely TickAutoSave runs. Ceil so it shows "1s" for the last whole second and only
				// reaches 0 when the save is actually due.
				// CeilToInt returns int64; narrowed here so both returns of this lambda deduce int32, which
				// is what the attribute is.
				return FMath::Max(0, (int32)FMath::CeilToInt(AutoSaveCountdownEndTime - FPlatformTime::Seconds()));
			})
			.OnSaveNow(FSimpleDelegate::CreateRaw(this, &FTheatreEditorModule::PerformAutoSave))
			.OnSkip(FSimpleDelegate::CreateLambda([this]()
			{
				// Postpone a FULL interval, exactly as the engine's own Cancel button does
				// (FPackageAutoSaver::OnAutoSaveCancel -> ResetAutoSaveTimer). Skipping means "not now",
				// not "not ever", and it deliberately shows no confirmation card.
				AutoSaveCountdownEndTime = 0.0;
				AutoSaveToastExpiryTime = 0.0;
				LastAutoSaveTime = FPlatformTime::Seconds();
				UE_LOG(LogTemp, Display, TEXT("[autosave] skipped by the user; next one in a full interval"));
			}))
		];

	ViewportService->AddViewportOverlay(AutoSaveToastOverlayWidget.ToSharedRef());
	UE_LOG(LogTemp, Display, TEXT("[autosave] mounted the countdown card (bottom-right, drawer-anchored) into shell"));
}

void FTheatreEditorModule::MountToastOverlay()
{
	ITheatreViewportService* ViewportService = GetTheatreViewportService();
	if (!ViewportService)
	{
		// No shell (e.g. loaded inside the stock editor). STheatreToast falls back to the Level Editor
		// viewport there, so the toasts still appear - just on that host's own terms.
		return;
	}

	// Bottom-CENTRE. The bottom-left media row and the bottom-right autosave card leave the middle
	// free, and a recording countdown is the one notification that should sit where the eye already is.
	//
	// Mounted ONCE for the session, like the autosave card - a host that came and went with each toast
	// would re-enter the overlay stack at a different Z every time.
	ToastOverlayWidget = SNew(SBox)
		// SelfHitTestInvisible: this box FILLS the viewport, so anything else would have its empty area
		// swallow clicks meant for viewport navigation. The container inside is HitTestInvisible in
		// turn (STheatreToast::GetOrCreateContainer) - nothing in a toast is clickable, so unlike the
		// autosave card there is no interactive island to keep hit-testable, and no cursor to answer.
		.Visibility(EVisibility::SelfHitTestInvisible)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Bottom)
		.Padding_Lambda([]() -> FMargin
		{
			// Edge-based rather than keyed on a drawer Id, exactly as the autosave card does it: the
			// countdown clears the Timeline drawer in Shot Design and settles onto its tab when it
			// closes, with no invalidation of our own. Re-queried every layout pass.
			const float Gap = GetChromeGap();
			float BottomExtent = 0.f;
			if (ITheatreViewportService* VS = GetTheatreViewportService())
			{
				BottomExtent = VS->GetDockEdgeChromeExtent(ETheatreDockEdge::Bottom);
			}

			return FMargin(0.f, 0.f, 0.f, BottomExtent + Gap);
		})
		[
			STheatreToast::GetOrCreateContainer()
		];

	// AddTopmostOverlay, NOT AddViewportOverlay -- per explicit user report ("recording countdown
	// notification appears behind all UI"), a plain AddViewportOverlay mount sits several Slate
	// layers below the chip dock's blocking-overlay slot, so a toast fired while the Camera Console
	// is open (its full-viewport takeover uses SetDockBlockingOverlay) renders invisibly behind it.
	// ITheatreViewportService::AddTopmostOverlay's own header comment already documents this exact
	// bug and was added specifically to fix it -- this call site just never got switched over to it.
	ViewportService->AddTopmostOverlay(ToastOverlayWidget.ToSharedRef());
	UE_LOG(LogTemp, Display, TEXT("[toast] mounted the toast host (bottom-centre, drawer-anchored) into shell"));
}

AUsdStageActor* FTheatreEditorModule::ResolveStageActorForAutoSave()
{
	if (AUsdStageActor* Cached = CachedAutoSaveStageActor.Get())
	{
		return Cached;
	}

	// World checked explicitly, unlike the user-triggered Save paths: this runs on a ticker from module
	// startup, so it can be reached before the editor world exists. PlayWorld skipped too - autosaving
	// the stage in the middle of a play session is not something the user asked for.
	UWorld* EditorWorld = (GEditor && !GEditor->PlayWorld) ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!EditorWorld)
	{
		return nullptr;
	}

	for (TActorIterator<AUsdStageActor> It(EditorWorld); It; ++It)
	{
		CachedAutoSaveStageActor = *It;
		return *It;
	}

	return nullptr;
}

bool FTheatreEditorModule::IsSafeToAutoSave(bool bRequireIdle) const
{
	// Same subset of tests the engine's own FPackageAutoSaver::CanAutoSave uses, minus everything that
	// is about packages.
	const FSlateApplication& SlateApp = FSlateApplication::Get();

	const bool bHardBlocked = GIsSlowTask
		|| SlateApp.HasAnyMouseCaptor()
		|| SlateApp.IsDragDropping()
		|| SlateApp.AnyMenusVisible();
	if (bHardBlocked)
	{
		return false;
	}

	if (!bRequireIdle)
	{
		return true;
	}

	// Slate's own clock for both halves: LastUserInteractionTime is stamped from GetCurrentTime(), and
	// mouse MOVEMENT stamps it too (ProcessMouseMoveEvent) - which is why this is asked only when
	// OPENING a countdown. Requiring it at the end as well would leave the card sitting at "0s" for as
	// long as the user kept the mouse moving, including while they were reaching for Skip.
	return (SlateApp.GetCurrentTime() - SlateApp.GetLastUserInteractionTime())
		> TheatreAutoSave::IdleRequiredSeconds;
}

void FTheatreEditorModule::PerformAutoSave()
{
	const double Now = FPlatformTime::Seconds();

	// Whatever happens below, the countdown is over and the interval starts again - a failed or
	// impossible save must not leave the card counting down forever.
	AutoSaveCountdownEndTime = 0.0;
	LastAutoSaveTime = Now;

	AUsdStageActor* StageActor = ResolveStageActorForAutoSave();
	if (!StageActor)
	{
		return;
	}

	// The layer the save will write. Read BEFORE saving, for the log line: SaveStage clears the dirty
	// flag, and the edit target is what save_root_layer resolves to Python-side.
	const UE::FUsdStage& Stage = StageActor->GetUsdStage();
	const UE::FSdfLayer EditTarget = Stage ? Stage.GetEditTarget() : UE::FSdfLayer();

	UTheatreStatics::SaveStage(StageActor);
	bStageDirty = false;

	// Swap the card to its confirmation for a couple of seconds. The user was just told a save was
	// coming, so they are looking at the card - saying nothing when it lands reads as it having failed.
	AutoSaveToastExpiryTime = Now + TheatreAutoSave::SavedToastSeconds;

	UE_LOG(LogTemp, Display, TEXT("[autosave] saved '%s'"),
		EditTarget ? *EditTarget.GetRealPath() : TEXT("<no edit target>"));
}

bool FTheatreEditorModule::TickAutoSave(float /*DeltaTime*/)
{
	// Wall clock, NOT the DeltaTime this callback is handed - see LastAutoSaveTime for why that delta
	// cannot be accumulated.
	const double Now = FPlatformTime::Seconds();

	// Retire the confirmation card independently of everything below, so it disappears on time even
	// while autosave is disabled or the stage has gone away.
	if (AutoSaveToastExpiryTime != 0.0 && Now >= AutoSaveToastExpiryTime)
	{
		AutoSaveToastExpiryTime = 0.0;
	}

	// Dirty state FIRST, before any of the scheduling gates below: it also drives the toolbar Save
	// button's badge, which has to keep telling the truth even with autosave switched off. Tested on the
	// same set of layers SaveStage writes (the edit target, plus master and the rest of the sequence's layer
	// stack - e.g. Camera Console settings land in master while a shot's edits layer is the edit target), so the
	// badge never lies about what a save would do.
	AUsdStageActor* StageActor = ResolveStageActorForAutoSave();
	if (StageActor)
	{
		bStageDirty = UTheatreStatics::HasUnsavedStageChanges(StageActor);
	}
	else
	{
		bStageDirty = false;
	}

	const UTheatreStageSettings& StageSettings = UTheatreStageSettings::Get();
	// Scene view saves nothing (lead 2026-11-05; SaveStage refuses there too), so no countdown either. Nor does a READ-ONLY
	// scene (newer format or show sync: SaveStage refuses it), so no countdown card for a save that cannot happen.
	if (!StageSettings.bAutoSaveEnabled || !StageActor || IsInShotDesignSceneView() || TheatreSync::IsStageReadOnly(StageActor))
	{
		// Hold the clock at "just saved" so re-enabling the setting (or opening a stage) grants a full
		// interval rather than firing immediately, and drop any countdown already on screen.
		LastAutoSaveTime = Now;
		AutoSaveCountdownEndTime = 0.0;
		return true;
	}

	if (LastAutoSaveTime == 0.0)
	{
		LastAutoSaveTime = Now; // first tick - start the clock from here, not from engine start
		return true;
	}

	// --- A countdown is already running -----------------------------------------------------------
	if (AutoSaveCountdownEndTime != 0.0)
	{
		// Saved by hand (or by the agent) while the clock was running: there is nothing left to write,
		// so drop the countdown instead of showing a card for a save that would be a no-op.
		if (!bStageDirty)
		{
			AutoSaveCountdownEndTime = 0.0;
			LastAutoSaveTime = Now;
			return true;
		}

		if (Now >= AutoSaveCountdownEndTime)
		{
			// At zero the save is committed - the user had the whole countdown to skip it. The one thing
			// still deferred is landing it mid-drag or over an open menu: hold at zero (the card clamps
			// its label there) and take the next tick instead. No idle requirement here - see
			// IsSafeToAutoSave.
			if (IsSafeToAutoSave(/*bRequireIdle*/ false))
			{
				PerformAutoSave();
			}
		}
		return true;
	}

	// --- No countdown yet ---------------------------------------------------------------------------
	if (!bStageDirty)
	{
		// Nothing to save, so keep pushing the window forward: the interval measures time since the last
		// save, not time since the editor started.
		LastAutoSaveTime = Now;
		return true;
	}

	const double IntervalSeconds = FMath::Max(1, StageSettings.AutoSaveIntervalMinutes) * 60.0;
	// Clamped to the interval: a warning longer than the gap it warns about would start its countdown
	// the instant the previous save finished.
	const double WarningSeconds = FMath::Min(IntervalSeconds, (double)FMath::Max(0, StageSettings.AutoSaveWarningSeconds));
	if (Now - LastAutoSaveTime < IntervalSeconds - WarningSeconds)
	{
		return true;
	}

	// Don't OPEN a countdown mid-interaction either: a card appearing over the viewport during a drag is
	// its own interruption, and the save at the end would only be deferred anyway.
	if (!IsSafeToAutoSave(/*bRequireIdle*/ true))
	{
		return true;
	}

	if (WarningSeconds <= 0.0)
	{
		PerformAutoSave(); // warning disabled - save straight away, confirmation card only
		return true;
	}

	AutoSaveCountdownEndTime = Now + WarningSeconds;
	return true;
}

bool FTheatreEditorModule::TryMountOutlinerOverlay(float /*DeltaTime*/)
{
	if (bOutlinerOverlayMounted)
	{
		return false; // done
	}

	ITheatreViewportService* ViewportService = GetTheatreViewportService();
	if (!ViewportService)
	{
		// No launcher bus yet. Keep polling for a few seconds, then stop (we're likely not
		// running inside Theatre.exe, so the panels simply won't mount).
		if (++OutlinerOverlayPollFrames > 300)
		{
			UE_LOG(LogTemp, Log, TEXT("Theatre: no viewport-handle bus; skipping chip-dock panels."));
			return false;
		}
		return true;
	}

	// --- Outliner: floating left column ----------------------------------------------------------
	OutlinerOverlayWidget = BuildOutlinerOverlay();
	{
		FTheatreDockPanelDesc Desc;
		Desc.Id = FName("TheatreOutliner");
		// The Left chip strip is unused (STheatreChipDock no longer registers any Left-edge chips) -
		// the "Outliner (O)" restore button (MountMediaPanelOverlay) and the "O" key are the only
		// ways back in while the panel is collapsed. Label/ChipEdge/ChipOrder/ChipWidth/ChipHeight
		// below are ignored once bRegisterChip is false; left unset rather than dead-authored.
		Desc.bRegisterChip = false;
		Desc.PanelEdge = ETheatreDockEdge::Left;    // left column, floating over the 3D view
		Desc.bDisplaceViewport = false;
		Desc.bWrapInStrip = false;                   // the card already paints its own rounded chrome
		Desc.PanelSize = 0.f;                         // content self-sizes (fixed-width card)
		// Starts COLLAPSED so the shell opens on an unobstructed viewport; the bottom-left
		// "Outliner (O)" restore button is the way back in (see MountMediaPanelOverlay).
		Desc.bInitiallyOpen = false;
		Desc.ToggleKey = FName("O");                  // the "(O)" the restore button advertises
		ViewportService->RegisterDockPanel(Desc, OutlinerOverlayWidget.ToSharedRef());
	}

	// --- Asset Library: full-width bottom strip (toggle chip on the bottom bar, order 30) ------
	// Built INSIDE this plugin DLL (FSlateWidgetRegistry::Create is a per-DLL singleton the
	// launcher cannot call) and handed over the bus. It displaces the viewport upward and expands
	// above the chip bar, matching the Figma filmstrip.
	AssetLibraryPanelWidget = BuildTheatreAssetLibrary(nullptr);
	{
		// Descriptor is built by the shared MakeAssetLibraryDockDesc() (see the anonymous namespace at
		// the top of this file) so the mode-driven show/hide path re-registers an IDENTICAL chip.
		// bAssetLibraryPanelOpen is still its initial true here - this is the first mount.
		ViewportService->RegisterDockPanel(MakeAssetLibraryDockDesc(bAssetLibraryPanelOpen), AssetLibraryPanelWidget.ToSharedRef());
	}

	// --- Timeline: built ONCE and retained, registered on demand -------------------------------------
	// Mirrors AssetLibraryPanelWidget: FSlateWidgetRegistry::Create() returns a FRESH STheatreTimeline
	// each call, so we build a single instance here and reuse it for Register/Unregister. NOT registered
	// now (Set Design is the default); it docks as the bottom strip when the mode switch enters Shot
	// Design (SetTimelinePanelVisible). STheatreTimeline subscribes to the UTheatreTimeline subsystem in
	// its Construct and refreshes reactively, so the retained instance stays current across enter/exit.
	TimelinePanelWidget = BuildTheatreTimeline(nullptr);

	// Opening or leaving a shot switches the Timeline between its shot and scene views; refit the drawer to it.
	if (UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		auto FitTimelineToView = [](UTheatreShots*)
		{
			if (ITheatreViewportService* VS = GetTheatreViewportService())
			{
				VS->SetDockPanelSize(FName("TheatreTimeline"), GetTimelineStripHeight());
			}
		};
		TimelineShotLoadedHandle = TSS->OnShotLoaded.AddLambda(FitTimelineToView);
		TimelineShotUnloadedHandle = TSS->OnShotUnloaded.AddLambda(FitTimelineToView);
	}

	// --- Media Panel: standalone bottom-left overlay, NOT a child of the Timeline ------------------
	// Mounted once here and kept for the whole session, so collapsing the Timeline drawer cannot
	// unmount the playback controls with it; the overlay re-anchors above whatever the bottom edge is
	// currently showing. It starts Collapsed (Set Design is the default mode) and reveals itself when
	// SetTimelinePanelVisible flips bTimelinePanelRegistered.
	MountMediaPanelOverlay();

	// --- Agent chat pill: bottom-centre overlay, session-lived, BOTH modes -------------------------
	// Mounted after the Media Panel row because its width clamp measures that row's desired size to
	// stay clear of it.
	MountAgentChatOverlay();

	// The bus is confirmed present by this point, which is the shell test the feedback-context swap
	// needs and could not get in StartupModule. The engine-autosave override wants the same test, for
	// the same reason: it must apply to Theatre.exe and not to the user's stock editor session. The
	// autosave card needs the bus itself, to mount onto.
	InstallTheatreFeedbackContext();
	DisableEnginePackageAutoSave();
	MountAutoSaveToastOverlay();

	// Toast host LAST of the viewport overlays: AddViewportOverlay appends, so mounting it here is what
	// puts a recording countdown above the media row and the autosave card rather than behind them.
	MountToastOverlay();

	// Ctrl+D on the chip dock, so it fires whether the last click was in the Outliner or the viewport.
	// Routed through the store's RequestDuplicate (the MVVM structural-edit path), reading the store's
	// selection - which BOTH panels feed, so one registration covers both.
	// Delete -> remove the selected prims, SET DESIGN ONLY.
	//
	// Shot Design is per-shot layout/animation: its edits belong in the shot's lay layer as overrides on
	// assets the master owns. Deleting there would either fail (no spec in the shot layer to remove) or
	// author a deactivation that silently diverges the shot from master. Placing and removing assets is
	// a Set Design operation, so the gate is on the OPERATION, not on the key: the shortcut stays
	// registered and reports why it declined, rather than appearing broken.
	ViewportService->RegisterGlobalShortcut(
		FName("TheatreDelete"), FName("Delete"), /*bCtrl*/ false, /*bShift*/ false, /*bAlt*/ false,
		FSimpleDelegate::CreateLambda([this]()
		{
			if (bIsShotDesignMode)
			{
				UE_LOG(LogTemp, Display, TEXT("[delete] ignored: deleting prims is a Set Design operation."));
				return;
			}

			const TSharedRef<FTheatreUsdStageVm> Store = FTheatreUsdOutlinerViewModelsModule::Get().GetStageVm();

			// Copy: RequestDelete mutates the stage and the resulting notices can reassign the store's
			// live selection array while we are still iterating it.
			const TArray<TheatreVm::FNodeId> Selection = Store->GetSelection();
			if (Selection.Num() == 0)
			{
				UE_LOG(LogTemp, Display, TEXT("[delete] ignored: nothing selected."));
				return;
			}

			Store->RequestDelete(Selection);
			UE_LOG(LogTemp, Display, TEXT("[delete] Delete -> RequestDelete on %d prim(s)."), Selection.Num());
		}));

	ViewportService->RegisterGlobalShortcut(
		FName("TheatreDuplicate"), FName("D"), /*bCtrl*/ true, /*bShift*/ false, /*bAlt*/ false,
		FSimpleDelegate::CreateLambda([this]()
		{
			if (!Outliner.IsValid())
			{
				return;
			}
			if (const TSharedPtr<FTheatreUsdStageVm> Store = Outliner->GetStore())
			{
				// Copy: RequestDuplicate dispatches Python that mutates the stage, and the resulting
				// notices can reassign the store's live selection array mid-call.
				const TArray<TheatreVm::FNodeId> Selection = Store->GetSelection();
				if (Selection.Num() > 0)
				{
					Store->RequestDuplicate(Selection);
					UE_LOG(LogTemp, Display, TEXT("[duplicate] Ctrl+D -> RequestDuplicate on %d prim(s)"), Selection.Num());
				}
				else
				{
					UE_LOG(LogTemp, Display, TEXT("[duplicate] Ctrl+D ignored: nothing selected."));
				}
			}
		}));

	// Escape -> clear the selection. The Level Editor binds this on
	// FLevelEditorCommands::SelectNone, and this shell never loads the Level Editor's command list, so
	// Escape did nothing here and there was no way to end up with nothing selected.
	//
	// On the chip dock rather than a panel command list so it fires whether the last click landed in the
	// viewport or the Outliner. Handled during BUBBLE routing, so a focused text field (Asset Library
	// search, agent chat pill) still consumes Escape first.
	//
	// Deselects the actor + component sets directly instead of calling GEditor->SelectNone(), which
	// would also clear unrelated selection sets (brushes/UI) - the same reasoning
	// FTheatreViewportClient::ProcessClick and this panel's own outliner deselect paths use. Components
	// go first so the viewport->outliner prim mapping (which reads the selected components) unwinds
	// cleanly, and a single NoteSelectionChange() at the end drives
	// USelection::SelectionChangedEvent - which is what clears the Outliner, whose ViewportSync path
	// already treats an empty editor selection as "clear the prim selection".
	ViewportService->RegisterGlobalShortcut(
		FName("TheatreDeselectAll"), FName("Escape"), /*bCtrl*/ false, /*bShift*/ false, /*bAlt*/ false,
		FSimpleDelegate::CreateLambda([]()
		{
			// Blocking mode owns Esc while it is up (doc 66 section 9A.2 precedence: cancel a gesture, then end pick
			// mode, then close a popup, only then leave the mode). Esc is deliberately NOT a deselect there.
			if (FTheatreBlockingMode::IsActive())
			{
				FTheatreBlockingMode::Get()->HandleEscape();
				return;
			}

			if (!GEditor)
			{
				return;
			}

			USelection* SelectedActors = GEditor->GetSelectedActors();
			USelection* SelectedComponents = GEditor->GetSelectedComponents();

			const int32 NumActors = SelectedActors ? SelectedActors->Num() : 0;
			const int32 NumComponents = SelectedComponents ? SelectedComponents->Num() : 0;
			if (NumActors == 0 && NumComponents == 0)
			{
				UE_LOG(LogTemp, Display, TEXT("[deselect] Escape ignored: nothing selected."));
				return;
			}

			const FScopedTransaction Transaction(LOCTEXT("TheatreDeselectAll", "Deselect All"));
			if (SelectedComponents)
			{
				SelectedComponents->DeselectAll(UActorComponent::StaticClass());
			}
			if (SelectedActors)
			{
				SelectedActors->DeselectAll(AActor::StaticClass());
			}
			GEditor->NoteSelectionChange();

			UE_LOG(LogTemp, Display, TEXT("[deselect] Escape -> cleared selection (%d actor(s), %d component(s))"),
				NumActors, NumComponents);
		}));

	// --- Set/Shot mode switch: always-on top-RIGHT viewport overlay ---------------------------------
	// The toolbar is NOT mounted in the standalone shell, so the switch is surfaced here as a viewport
	// overlay so it is ALWAYS visible in BOTH modes. The wrapper FILLS the viewport (AddOverlayWidget
	// slots with no alignment) and is SelfHitTestInvisible so only the controls themselves are
	// interactive - empty regions pass the mouse through to viewport nav.
	{
		ModeSwitchOverlayWidget = SNew(SBox)
			// Collapsed while the Camera Console's full-viewport overlay is open (Viewfinder
			// redesign): the Set Design/Shot Design tab button has no meaning while the console has
			// taken over the whole screen, and it would otherwise float uselessly beneath the
			// console's blocking overlay. Pure derived attribute -- re-evaluated every layout pass,
			// so it comes back on its own the instant the console closes; no snapshot/restore needed
			// (unlike the dock-panel coordination in TickConsoleVisibilityCoordination), since this
			// is a visibility toggle with no independent open/closed state of its own.
			//
			// Also collapsed while Blocking mode is up (74 Q14: Blocking does not interact with the Set Design / Shot
			// Design toggle, so the toggle is out of reach rather than a way to pull the shot out from under the mode).
			.Visibility_Lambda([]()
			{
				return (FTheatreCameraConsoleModule::Get().IsConsoleOverlayOpen() || FTheatreBlockingMode::IsActive())
					? EVisibility::Collapsed
					: EVisibility::SelfHitTestInvisible;
			})
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Top)
			// Ordinary arrow cursor: this is a CHILD of the viewport widget, so without an explicit
			// cursor Slate's leaf-first walk (SlateUser.cpp:860) falls through to SEditorViewport and
			// shows the gizmo move/plus cursor over these controls. See STheatreViewportToolbar.
			.Cursor(EMouseCursor::Default)
			.Padding(FMargin(0.f, 12.f, 12.f, 0.f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					BuildModeSwitch()
				]
			];
		ViewportService->AddViewportOverlay(ModeSwitchOverlayWidget.ToSharedRef());
		UE_LOG(LogTemp, Display, TEXT("[switch] mounted mode switch overlay (top-right) into shell"));
	}

	// --- Viewport toolbar: top-CENTRE overlay ------------------------------------------------------
	// Deliberately centre-aligned rather than sharing the top-right cluster with the mode switch: at a
	// narrow window width the two would collide, and the toolbar is the primary control surface so it
	// should not be the thing that gets pushed off. The wrapper FILLS the viewport
	// and is SelfHitTestInvisible so only the buttons themselves are interactive - the empty area either
	// side still passes the mouse through to viewport navigation.
	{
		ViewportToolbarOverlayWidget = SNew(SBox)
			// Collapsed while the Camera Console's full-viewport overlay is open -- same reasoning
			// and same pure-derived-attribute idiom as ModeSwitchOverlayWidget's Visibility above.
			// Also collapsed in Shot Design's scene view (lead 2026-11-05): view-only, no gizmo / save / modes there.
			.Visibility_Lambda([this]()
			{
				return FTheatreCameraConsoleModule::Get().IsConsoleOverlayOpen() || IsInShotDesignSceneView()
					? EVisibility::Collapsed
					: EVisibility::SelfHitTestInvisible;
			})
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Top)
			// Ordinary arrow cursor: this is a CHILD of the viewport widget, so without an explicit
			// cursor Slate's leaf-first walk (SlateUser.cpp:860) falls through to SEditorViewport and
			// shows the gizmo move/plus cursor over these controls. See STheatreViewportToolbar.
			.Cursor(EMouseCursor::Default)
			.Padding(FMargin(0.f, 12.f, 0.f, 0.f))
			[
				// Layers and Log live in the toolbar's Settings dropdown. Both open a standalone
				// FLOATING top-level window rather than docked app chrome: they are programmer/debug
				// tools, and a docked right-hand panel would overlap the mode switch.
				SNew(STheatreViewportToolbar)
				.OnToggleLayers(FSimpleDelegate::CreateLambda([this]() { ToggleLayerStackWindow(); }))
				.OnToggleLog(FSimpleDelegate::CreateLambda([this]() { ToggleLogWindow(); }))
				// Read from the autosave scheduler's flag rather than polled from USD here, so the dot and
				// the countdown always agree about whether there is anything to save.
				.IsStageDirty_Lambda([this]() { return bStageDirty; })
				// Blocking mode entry (C4). The mode owns the entry rules; the toolbar only asks.
				.OnEnterBlocking(FSimpleDelegate::CreateLambda([]()
				{
					if (FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
					{
						Mode->Enter();
					}
				}))
				.CanEnterBlocking_Lambda([]()
				{
					const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
					return Mode && Mode->CanEnter();
				})
			];
		ViewportService->AddViewportOverlay(ViewportToolbarOverlayWidget.ToSharedRef());
		UE_LOG(LogTemp, Display, TEXT("[toolbar] mounted viewport toolbar overlay (top-centre) into shell"));
	}

	bOutlinerOverlayMounted = true;
	UE_LOG(LogTemp, Log, TEXT("Theatre: registered Outliner + Asset Library chip-dock panels via bus."));
	return false; // done - unregister ticker
}

bool FTheatreEditorModule::TickConsoleVisibilityCoordination(float /*DeltaTime*/)
{
	// Camera Console viewfinder redesign: while the console's full-viewport overlay
	// (SetDockBlockingOverlay) is open, the Outliner, whichever of Timeline/Asset Library is
	// currently registered, and the Media Panel overlay should all be out of the way -- the console
	// covers the whole viewport anyway, and its own bottom timeline bar (later phase) replaces the
	// Media Panel's function while it's open. Restoring must return each dock panel to EXACTLY the
	// state it was in before the console opened (not unconditionally re-open), since the user may
	// have already had the Outliner (or the bottom panel) closed.
	//
	// Polls FTheatreCameraConsoleModule::IsConsoleOverlayOpen() rather than subscribing to a
	// delegate for the same reason WatchForConsoleClose (TheatreCameraConsoleModule.cpp) polls its
	// own overlay state: there is no open/closed CHANGE delegate for the blocking-overlay slot.
	// Runs for the whole session (see ConsoleVisibilityTickerHandle's cleanup in ShutdownModule).
	ITheatreViewportService* ViewportService = GetTheatreViewportService();
	if (!ViewportService)
	{
		return true; // no bus yet (or shutting down) -- nothing to coordinate this tick
	}

	const bool bConsoleOpenNow = FTheatreCameraConsoleModule::Get().IsConsoleOverlayOpen();

	// Shell-mode coordinator (doc 66 section 9A.2). Camera keeps its polled path below, unchanged; Blocking owns its own
	// Enter()/Exit() and only needs the poll for two things: yielding to Camera (mutually exclusive, so the two panel
	// snapshots never nest) and ending itself when its shot goes away. Runs FIRST so a Blocking exit has already put the
	// panels back before the Camera snapshot below (or UpdateSceneViewChrome) reads them.
	if (BlockingMode.IsValid())
	{
		BlockingMode->CoordinatorTick(bConsoleOpenNow);
	}

	// While the console is open it owns game view and the Outliner (it snapshots both on open and restores them on
	// close); a scene-view edge that happens under it is applied on the first tick after it closes.
	if (!bConsoleOpenNow && !bConsoleHideActive)
	{
		UpdateSceneViewChrome(ViewportService);
	}

	if (bConsoleOpenNow && !bConsoleHideActive)
	{
		// false -> true transition: snapshot, then force both panels closed.
		ConsolePanelSnapshot.CaptureAndHide(*ViewportService, bTimelinePanelRegistered);

		bConsoleHideActive = true;
	}
	else if (!bConsoleOpenNow && bConsoleHideActive)
	{
		// true -> false transition: restore each panel to its snapshotted value, not unconditionally.
		ConsolePanelSnapshot.Restore(*ViewportService, bTimelinePanelRegistered, /*bSkipBottomDockIfSwitched*/ false);

		bConsoleHideActive = false;
	}

	// STimelineOutliner / TheatreUsdStageTreeView need no separate handling: both are child widgets
	// of the "TheatreTimeline" / "TheatreOutliner" dock panels respectively, so closing those panels
	// above already takes both outliners off-screen.

	return true; // keep polling for the whole session
}

bool FTheatreEditorModule::IsInShotDesignSceneView() const
{
	if (!bIsShotDesignMode)
	{
		return false;
	}
	const UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	return TSS && !TSS->GetCurrentShot();
}

void FTheatreEditorModule::UpdateSceneViewChrome(ITheatreViewportService* ViewportService)
{
	const bool bWant = IsInShotDesignSceneView();
	if (bWant == bSceneViewChromeActive || !ViewportService)
	{
		return;
	}

	if (bWant)
	{
		bOutlinerWasOpenBeforeSceneView = ViewportService->IsDockPanelOpen(FName("TheatreOutliner"));
		ViewportService->SetDockPanelOpen(FName("TheatreOutliner"), false);
		ViewportService->SetGameView(true);
	}
	else
	{
		ViewportService->SetGameView(false);
		ViewportService->SetDockPanelOpen(FName("TheatreOutliner"), bOutlinerWasOpenBeforeSceneView);
	}
	bSceneViewChromeActive = bWant;
	FTheatreSceneViewLightLock::OnSceneViewChanged(bWant);
}

void FTheatreEditorModule::InstallTheatreFeedbackContext()
{
	if (TheatreFeedbackContext.IsValid())
	{
		return; // idempotent - the mount path can be reached more than once
	}

	// Swap the global GWarn so slow tasks (USD stage loads, imports) show Theatre chrome instead of the
	// stock grey editor popup. See FTheatreFeedbackContext for why GWarn is the only viable lever.
	//
	// WHY HERE AND NOT StartupModule: this module is LoadingPhase PostEngineInit, so StartupModule runs
	// inside GEngineLoop.Init() - while the launcher only creates the chip dock and registers the
	// viewport-service bus later, in FTheatreMainWindow::Initialize(). Gating on the bus at
	// StartupModule therefore always failed and the swap silently never happened. This function is
	// called from TryMountOutlinerOverlay, which polls until the bus genuinely exists.
	//
	// Consequence worth knowing: a slow task raised BEFORE the shell window exists still uses the stock
	// dialog. That is the correct trade - there is no Theatre window to look like yet.
	TheatreFeedbackContext = MakeUnique<FTheatreFeedbackContext>();
	PreviousFeedbackContext = GWarn;
	GWarn = TheatreFeedbackContext.Get();
	UE_LOG(LogTemp, Display, TEXT("[progress] installed Theatre slow-task feedback context (replacing %s)"),
		PreviousFeedbackContext ? TEXT("the editor default") : TEXT("nothing"));
}

void FTheatreEditorModule::MountMediaPanelOverlay()
{
	ITheatreViewportService* ViewportService = GetTheatreViewportService();
	if (!ViewportService)
	{
		return; // no shell (e.g. loaded outside Theatre.exe) - nothing to mount onto
	}

	// One restore-chip shape shared by Outliner/Asset Library/Timeline: same width and height as
	// the Media Panel, same card styling, differing only in label/icon/click target. This is what
	// "standardizes" the three -- previously the Outliner had its own hand-built button while Asset
	// Library/Timeline drew a differently-styled, differently-positioned drawer tab via the generic
	// chip dock (see MakeAssetLibraryDockDesc/MakeTimelineDockDesc's bRegisterChip=false).
	// bGapAbove adds the standard chrome gap above the chip; Visibility and Padding live on the SAME
	// SBox so a Collapsed row's gap disappears with it rather than leaving a stray sliver of padding.
	auto MakeRestoreChip = [](FName PanelId, const FText& Label, const FSlateBrush* Icon, TAttribute<EVisibility> Visibility, bool bGapAbove)
	{
		return SNew(SBox)
			.HAlign(HAlign_Left)
			.Visibility(Visibility)
			.Padding_Lambda([bGapAbove]() { return bGapAbove ? FMargin(0.f, GetChromeGap(), 0.f, 0.f) : FMargin(0.f); })
			[
				SNew(STheatreIconButton)
				// NOT bFlat: MakeFlatButtonStyle leaves the resting state TRANSPARENT and only fills
				// on hover, so a flat button cannot match a solid card. MakeRoundedButtonStyle paints
				// DefaultBtnColor at rest (and derives its own hover/pressed tones from it), which is
				// what makes this read as the same surface as the Media Panel above/below it.
				.bFlat(false)
				.CornerRadius(FTheatreAppStyle::ToastBackgroundRadius)
				.Width(TheatreOutlinerOverlayWidth)          // uniform width, matching the Media Panel
				.Height(STheatreMediaPanel::PanelHeight)     // uniform height, matching the Media Panel
				.Label(Label)
				.Icon(Icon)
				.IconSize(16.f)
				// Same fill as the Media Panel's card (Theatre.Toast.Background is built from this
				// exact colour token), so every row in the stack reads as one continuous surface.
				.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ToastBackground"))
				// Non-focusable, like every other control mounted over the viewport: a focus grab here
				// would steal Slate keyboard focus and kill the viewport's F / P / gizmo shortcuts as
				// well as the 3 and O panel shortcuts.
				.IsFocusable(false)
				.OnClicked_Lambda([PanelId]()
				{
					if (ITheatreViewportService* VS = GetTheatreViewportService())
					{
						VS->SetDockPanelOpen(PanelId, true);
					}
					return FReply::Handled();
				})
			];
	};

	// Asset Library/Timeline keep their ORIGINAL drawer-tab look (flat, secondary-colour icon+text,
	// flush-bottom per-corner rounding) via the same plugin-side chip factory STheatreChipDock used
	// to build them, rather than the heavier STheatreIconButton restore-chip style above -- only the
	// Outliner ever used that button look. Still sized/positioned like every other row in the stack
	// (uniform width, same gap-above wrapper). Falls back to MakeRestoreChip if the factory is
	// unavailable (defensive only: this module registers it in StartupModule before this ever runs).
	auto MakeDrawerRestoreChip = [MakeRestoreChip](FName PanelId, const FText& Hint, const FText& Label,
		const FSlateBrush* Icon, TAttribute<EVisibility> Visibility, bool bGapAbove)
	{
		ITheatreChipFactory* Factory = GetTheatreChipFactory();
		if (!Factory)
		{
			return MakeRestoreChip(PanelId, Label, Icon, Visibility, bGapAbove);
		}
		FSimpleDelegate OnClicked = FSimpleDelegate::CreateLambda([PanelId]()
		{
			if (ITheatreViewportService* VS = GetTheatreViewportService())
			{
				VS->SetDockPanelOpen(PanelId, true);
			}
		});
		return SNew(SBox)
			.HAlign(HAlign_Left)
			.Visibility(Visibility)
			.Padding_Lambda([bGapAbove]() { return bGapAbove ? FMargin(0.f, GetChromeGap(), 0.f, 0.f) : FMargin(0.f); })
			[
				// Half the Media Panel/restore-chip row height: shorter than those (this is just a
				// drawer-tab hint, not a control-bearing row), but still a fixed height rather than
				// auto-sizing to content -- auto-size read as too thin against the wider chip below/above.
				Factory->MakeDrawerTab(Hint, Icon, OnClicked, TheatreOutlinerOverlayWidth, STheatreMediaPanel::PanelHeight / 2.f,
					static_cast<uint8>(ETheatreDockEdge::Bottom))
			];
	};

	// Visible only when its panel is closed (re-read per layout pass so a chip appears/disappears
	// with the panel's own "Hide" button and its keyboard shortcut alike, same as before).
	TAttribute<EVisibility> OutlinerRestoreVisibility = TAttribute<EVisibility>::CreateLambda([this]()
	{
		// Shot Design scene view hides the Outliner outright, chip included (UpdateSceneViewChrome).
		if (bSceneViewChromeActive)
		{
			return EVisibility::Collapsed;
		}
		if (ITheatreViewportService* VS = GetTheatreViewportService())
		{
			return VS->IsDockPanelOpen(FName("TheatreOutliner")) ? EVisibility::Collapsed : EVisibility::Visible;
		}
		return EVisibility::Collapsed;
	});
	TAttribute<EVisibility> AssetLibraryRestoreVisibility = TAttribute<EVisibility>::CreateLambda([this]()
	{
		// Set Design only (matches where the Asset Library itself registers), and only while closed.
		if (bTimelinePanelRegistered)
		{
			return EVisibility::Collapsed;
		}
		if (ITheatreViewportService* VS = GetTheatreViewportService())
		{
			return VS->IsDockPanelOpen(FName("TheatreAssetLibrary")) ? EVisibility::Collapsed : EVisibility::Visible;
		}
		return EVisibility::Collapsed;
	});
	TAttribute<EVisibility> TimelineRestoreVisibility = TAttribute<EVisibility>::CreateLambda([this]()
	{
		// Shot Design only (matches where the Timeline itself registers), and only while closed.
		if (!bTimelinePanelRegistered)
		{
			return EVisibility::Collapsed;
		}
		if (ITheatreViewportService* VS = GetTheatreViewportService())
		{
			return VS->IsDockPanelOpen(FName("TheatreTimeline")) ? EVisibility::Collapsed : EVisibility::Visible;
		}
		return EVisibility::Collapsed;
	});

	MediaPanelOverlayWidget = SNew(SBox)
		// SelfHitTestInvisible: this box FILLS the viewport, so without it the empty area around the
		// controls would swallow clicks meant for viewport navigation. The children keep normal
		// hit-testing, so the controls themselves still receive input.
		//
		// Collapsed while the Camera Console's full-viewport overlay is open (Viewfinder redesign):
		// the console's own bottom timeline bar replaces this panel's function while it's up, and it
		// would otherwise float uselessly beneath the console's blocking overlay. Pure derived
		// attribute -- no snapshot/restore needed here, unlike the dock-panel coordination in
		// TickConsoleVisibilityCoordination, since this is a visibility toggle, not an open/close
		// state that could be independently changed while collapsed.
		//
		// Also collapsed while Blocking mode is up: the Blocking dock owns the bottom edge and a self-sizing dock
		// reports no extent, so this stack would otherwise float over the tray.
		.Visibility_Lambda([]()
		{
			return (FTheatreCameraConsoleModule::Get().IsConsoleOverlayOpen() || FTheatreBlockingMode::IsActive())
				? EVisibility::Collapsed
				: EVisibility::SelfHitTestInvisible;
		})
		// Ordinary arrow cursor - see STheatreViewportToolbar for why overlay chrome must answer the
		// cursor query itself rather than letting the viewport's gizmo cursor leak through.
		.Cursor(EMouseCursor::Default)
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Bottom)
		.Padding_Lambda([]() -> FMargin
		{
			// Anchored above whatever currently occupies the bottom edge. The Asset Library and
			// Timeline no longer register a dock chip at all (bRegisterChip=false -- their minimized
			// state is this stack's own restore chip instead), so GetDockEdgeChromeExtent(Bottom)
			// reports 0 whenever both are closed -- in that case the stack sits FLUSH against the
			// window bottom (0 offset) so its bottom-most drawer tab (Asset Library/Timeline) reads as
			// cut off by the window edge, matching MakeDrawerTab's flush corner-rounding. It still
			// reports the real open-panel extent while either is OPEN, so the stack keeps clearing that
			// exactly as before.
			//
			// Re-queried every layout pass and never cached, so the stack tracks panel toggling with no
			// explicit invalidation; the bus is re-fetched here rather than captured, since it can go
			// away during teardown.
			const float Gap = GetChromeGap();
			float BottomOffset = 0.f;
			if (ITheatreViewportService* VS = GetTheatreViewportService())
			{
				const bool bBottomPanelOpen = VS->IsDockPanelOpen(FName("TheatreAssetLibrary"))
					|| VS->IsDockPanelOpen(FName("TheatreTimeline"));
				if (bBottomPanelOpen)
				{
					// Clear the open panel's full height, plus one chrome gap of breathing room above it.
					BottomOffset = VS->GetDockEdgeChromeExtent(ETheatreDockEdge::Bottom) + Gap;
				}
			}
			// Left inset matches the gap the dock keeps its own floats off the window edge by, so this
			// stack's left edge lines up with the Outliner card above it.
			return FMargin(Gap, 0.f, 0.f, BottomOffset);
		})
		[
			// Standardized bottom-left minimized stack, Outliner always on top: in Set Design that's
			// [Outliner, Asset Library]; in Shot Design it's [Outliner, Media Panel, Timeline]. One
			// SVerticalBox rather than independently-positioned overlays, so a Collapsed row (including
			// its own gap-above padding, since Visibility and Padding share one SBox per row) closes the
			// stack up automatically instead of needing computed offsets.
			SNew(SVerticalBox)

			+ SVerticalBox::Slot().AutoHeight()
			[
				MakeRestoreChip(FName("TheatreOutliner"), NSLOCTEXT("Theatre", "OutlinerRestore", "Click here or press O to expand the outliner"),
					FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Scene"), OutlinerRestoreVisibility, /*bGapAbove*/ false)
			]

			+ SVerticalBox::Slot().AutoHeight()
			[
				MakeDrawerRestoreChip(FName("TheatreAssetLibrary"),
					NSLOCTEXT("Theatre", "AssetLibraryDrawerHint", "Click here or press 3 to expand the asset library"),
					NSLOCTEXT("Theatre", "AssetLibraryRestore", "Assets (3)"),
					FTheatreAppStyle::Get().GetBrush("Theatre.Icons.AssetLibrary"), AssetLibraryRestoreVisibility, /*bGapAbove*/ true)
			]

			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBox)
				.HAlign(HAlign_Left)
				.Padding_Lambda([]() { return FMargin(0.f, GetChromeGap(), 0.f, 0.f); })
				// Only in Shot Design, matching where the Timeline itself is registered. Collapsed (not
				// Hidden) so it reserves no space in Set Design. No minimized state of its own -- always
				// shown as-is whenever Shot Design is active, regardless of the Timeline's open state.
				.Visibility_Lambda([this]() { return bTimelinePanelRegistered ? EVisibility::Visible : EVisibility::Collapsed; })
				[
					// Same width as every other row in the stack.
					SNew(STheatreMediaPanel)
					.Width(TheatreOutlinerOverlayWidth)
				]
			]

			+ SVerticalBox::Slot().AutoHeight()
			[
				MakeDrawerRestoreChip(FName("TheatreTimeline"),
					NSLOCTEXT("Theatre", "TimelineDrawerHint", "Click here or press 3 to expand the timeline"),
					NSLOCTEXT("Theatre", "TimelineRestore", "Timeline (3)"),
					FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Timeline"), TimelineRestoreVisibility, /*bGapAbove*/ true)
			]
		];

	ViewportService->AddViewportOverlay(MediaPanelOverlayWidget.ToSharedRef());
	UE_LOG(LogTemp, Display, TEXT("[media] mounted bottom-left minimized stack (Outliner/Asset Library/Timeline restore + Media Panel)"));
}

float FTheatreEditorModule::GetAgentChatPillOpenWidth() const
{
	// As wide as clears the bottom-left media row - below that, shrink rather than overlap. Measured
	// off the row's own desired width, since its contents auto-size and collapse per mode (the restore
	// button only while the Outliner is closed, the Media Panel only in Shot Design), so there is no
	// second copy of those metrics here.
	const float ViewportWidth = AgentChatOverlayWidget.IsValid()
		? AgentChatOverlayWidget->GetTickSpaceGeometry().GetLocalSize().X : 0.f;
	const float RowRight = MediaPanelOverlayWidget.IsValid()
		? MediaPanelOverlayWidget->GetDesiredSize().X : 0.f;
	if (ViewportWidth <= 0.f || RowRight <= 0.f)
	{
		return TheatreAgentChatPillWidth; // first layout pass - nothing measured yet
	}

	const float Available = ViewportWidth - 2.f * (RowRight + GetChromeGap());
	return FMath::Min(TheatreAgentChatPillWidth, FMath::Max(0.f, Available));
}

float FTheatreEditorModule::GetAgentChatPillWidth() const
{
	const float ClosedWidth = STheatreViewportAgentChat::GetCollapsedSize();
	if (!ViewportAgentChat.IsValid())
	{
		return ClosedWidth;
	}

	// The first stage is the one that moves the width; the second only settles the contents inside it.
	return FMath::Lerp(ClosedWidth, GetAgentChatPillOpenWidth(), ViewportAgentChat->GetPillGrowAlpha());
}

float FTheatreEditorModule::GetAgentChatPillLeftOffset() const
{
	const float ViewportWidth = AgentChatOverlayWidget.IsValid()
		? AgentChatOverlayWidget->GetTickSpaceGeometry().GetLocalSize().X : 0.f;
	if (ViewportWidth <= 0.f)
	{
		return 0.f;
	}

	// Centred on whatever width it currently has, so it stays centred through the whole animation and
	// therefore opens outward in BOTH directions from where the circle sat. Expressed as an offset
	// rather than HAlign_Center because the number is what a later change would animate to park it in a
	// corner instead.
	return FMath::Max(0.f, (ViewportWidth - GetAgentChatPillWidth()) * 0.5f);
}

void FTheatreEditorModule::MountAgentChatOverlay()
{
	ITheatreViewportService* ViewportService = GetTheatreViewportService();
	if (!ViewportService)
	{
		return; // no shell (e.g. loaded outside Theatre.exe) - nothing to mount onto
	}

	AgentChatOverlayWidget = SNew(SBox)
		// Shown in Set Design and inside an entered shot; hidden in Shot Design's scene view (no shot
		// entered, the value clips playing back), where there is nothing for the agent to author into
		// (lead, 2026-10-10). Collapsed rather than unmounted because the overlay is mounted once for
		// the session and the mode can flip repeatedly - a half-typed prompt survives the round trip.
		//
		// SelfHitTestInvisible while shown: this box FILLS the viewport, so without it the empty area
		// around the pill would swallow clicks meant for viewport navigation. The pill keeps normal
		// hit-testing.
		.Visibility_Lambda([this]()
		{
			if (IsInShotDesignSceneView())
			{
				return EVisibility::Collapsed;
			}
			// Hidden while a GenAnim bake runs (lead, 2026-10-10): the bake owns the shot's stage, and an agent
			// edit mid-bake would land under a running simulation. Same gate that refuses leaving the shot.
			if (const UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
			{
				if (!TSS->CanLeaveCurrentShot())
				{
					return EVisibility::Collapsed;
				}
			}
			// Also collapse while the Camera Console's full-viewport overlay is open, same reasoning
			// and same pure-derived-attribute idiom as ModeSwitchOverlayWidget/ViewportToolbarOverlayWidget's
			// console-open gate. Blocking mode too: the pill clears the bottom edge by the dock's reported extent, which is
			// 0 for the self-sizing Blocking dock, so it would sit on top of the tray.
			return (FTheatreCameraConsoleModule::Get().IsConsoleOverlayOpen() || FTheatreBlockingMode::IsActive())
				? EVisibility::Collapsed
				: EVisibility::SelfHitTestInvisible;
		})
		// Ordinary arrow cursor - see STheatreViewportToolbar for why overlay chrome must answer the
		// cursor query itself rather than letting the viewport's gizmo cursor leak through.
		.Cursor(EMouseCursor::Default)
		// Left-aligned with an explicit left offset rather than HAlign_Center. Centring is still what
		// it LOOKS like - the offset is computed to centre it - but expressing the position as a number
		// is what will let the collapsed circle slide sideways before the pill opens out of it, without
		// having to take the layout apart at that point.
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Bottom)
		.Padding_Lambda([this]() -> FMargin
		{
			// One chrome gap above whatever occupies the bottom edge - edge-based rather than keyed on
			// a drawer Id, so it clears whichever panel is registered there. Re-queried every layout
			// pass, so the pill tracks panel toggling with no explicit invalidation.
			//
			// Nothing is reserved when the edge is empty. The Asset Library moved to the left edge, so
			// Set Design the bottom edge is now bare, and a drawer-tab-sized allowance would just float the
			// pill above nothing. Inside a shot the Timeline strip docks there, and this offset clears it.
			const float Gap = GetChromeGap();
			float BottomOffset = 0.f;
			if (ITheatreViewportService* VS = GetTheatreViewportService())
			{
				BottomOffset = VS->GetDockEdgeChromeExtent(ETheatreDockEdge::Bottom);
			}

			return FMargin(GetAgentChatPillLeftOffset(), 0.f, 0.f, BottomOffset + Gap);
		})
		[
			SNew(SBox)
			// The pill's own width. STheatreViewportAgentChat sizes itself to 64% of
			// GEditor->GetActiveViewport(), which is null in this shell (that path resolves through the
			// SLevelEditor singleton the standalone launcher never creates), so it would otherwise fall
			// back to its near-full-width default. Overriding here leaves the widget untouched.
			.WidthOverride_Lambda([this]() -> FOptionalSize
			{
				return GetAgentChatPillWidth();
			})
			[
				SAssignNew(ViewportAgentChat, STheatreViewportAgentChat)
			]
		];

	ViewportService->AddViewportOverlay(AgentChatOverlayWidget.ToSharedRef());
	UE_LOG(LogTemp, Display, TEXT("[agent] mounted bottom-centre agent chat pill, drawer-anchored"));
}

TSharedRef<SWidget> FTheatreEditorModule::BuildOutlinerOverlay()
{
	// Build the outliner FIRST: it attaches the VM store to the stage actor, and the details
	// panel follows that store's selection channel.
	TSharedPtr<SWidget> OutlinerPanel = BuildTheatreOutliner(nullptr);
	TSharedPtr<SWidget> DetailsPanelWidget = BuildTheatreDetailsPanel(nullptr);

	// The Outliner + Details rounded card: Outliner on top, Details/Inspector below, in a
	// fixed-width column. The chip dock hosts this as a floating left panel (VAlign_Fill gives
	// the tree real vertical room; the card is shortened automatically when the Asset Library
	// or Timeline strip displaces the interior from the bottom). Split ~60/40; draggable divider.
	//
	// WidthOverride is a hard clamp, not a cap: without it, a long detail value (e.g. an
	// unformatted transform component) can force the column wider than intended, since SBox's
	// MaxDesiredWidth only bounds what the box reports upward, not what its content can force it
	// to render at. Clipping(ClipToBoundsAlways) on the SBorder truncates any content that still
	// doesn't fit rather than letting it expand the card.
	return SNew(SBox)
		.WidthOverride(TheatreOutlinerOverlayWidth)
		[
			SNew(SBorder)
			.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Overlay.Panel.Background"))
			.Padding(FMargin(12.f))
			.Clipping(EWidgetClipping::ClipToBoundsAlways)
			[
				SNew(SSplitter)
				.Orientation(Orient_Vertical)
				+ SSplitter::Slot()
				.Value(0.6f)
				[
					OutlinerPanel.IsValid() ? OutlinerPanel.ToSharedRef() : StaticCastSharedRef<SWidget>(SNew(SBorder))
				]
				+ SSplitter::Slot()
				.Value(0.4f)
				[
					DetailsPanelWidget.IsValid() ? DetailsPanelWidget.ToSharedRef() : StaticCastSharedRef<SWidget>(SNew(SBorder))
				]
			]
		];
}

void FTheatreEditorModule::SetAssetLibraryChipVisible(bool bVisible)
{
	// Re-query every call (never cache): the bus degrades to a no-op if the launcher is absent.
	ITheatreViewportService* ViewportService = GetTheatreViewportService();
	if (!ViewportService)
	{
		return; // no chip dock (e.g. loaded outside Theatre.exe) - nothing to toggle
	}

	if (bVisible)
	{
		// Re-add the Asset Library drawer + its tab. AddPanel is idempotent per Id, so this is a no-op
		// if it is already registered. Reuses the panel widget built once at mount, and restores the
		// open/collapsed state snapshotted on the way out rather than forcing it back open.
		if (AssetLibraryPanelWidget.IsValid())
		{
			ViewportService->RegisterDockPanel(MakeAssetLibraryDockDesc(bAssetLibraryPanelOpen), AssetLibraryPanelWidget.ToSharedRef());
		}
	}
	else
	{
		// Snapshot BEFORE unregistering - unregistering discards the launcher's open flag, so this is
		// the last moment the user's choice is still readable.
		bAssetLibraryPanelOpen = ViewportService->IsDockPanelOpen(FName("TheatreAssetLibrary"));

		// Remove the drawer (and its panel if open). The panel WIDGET is retained in
		// AssetLibraryPanelWidget, so re-showing rebinds the same instance.
		ViewportService->UnregisterDockPanel(FName("TheatreAssetLibrary"));
	}
}

void FTheatreEditorModule::SetTimelinePanelVisible(bool bVisible)
{
	// Dock/undock the Timeline as the full-width BOTTOM strip in the standalone shell (mirrors
	// SetAssetLibraryChipVisible). Replaces the old floating nomad-tab path, which drifted off as a
	// separate window because the shell has no tab-dock area. Re-query the bus every call (never cache).
	ITheatreViewportService* ViewportService = GetTheatreViewportService();
	if (!ViewportService)
	{
		return; // no chip dock (e.g. loaded outside Theatre.exe) - nothing to dock
	}

	if (bVisible)
	{
		// Register the retained Timeline instance as the bottom drawer. AddPanel is idempotent per Id.
		// Restores the open/collapsed state snapshotted on the way out (see bTimelinePanelOpen).
		if (TimelinePanelWidget.IsValid())
		{
			ViewportService->RegisterDockPanel(MakeTimelineDockDesc(bTimelinePanelOpen), TimelinePanelWidget.ToSharedRef());
			// Reveals the Media Panel overlay, which is mounted for the session and gated on this flag.
			bTimelinePanelRegistered = true;
			UE_LOG(LogTemp, Display, TEXT("[timeline] docked bottom drawer via bus (Shot Design, open=%d)"), bTimelinePanelOpen ? 1 : 0);
		}
	}
	else
	{
		// Snapshot BEFORE unregistering - unregistering discards the launcher's open flag, so this is
		// the last moment the user's choice is still readable.
		bTimelinePanelOpen = ViewportService->IsDockPanelOpen(FName("TheatreTimeline"));

		// Remove the Timeline drawer. The WIDGET is retained in TimelinePanelWidget, so re-showing
		// rebinds the same (reactively-refreshing) instance.
		ViewportService->UnregisterDockPanel(FName("TheatreTimeline"));
		// Hide the Media Panel overlay too: the playback controls belong to Shot Design, and with no
		// Timeline registered GetDockPanelEdgeExtent would anchor them above a tab that is not there.
		bTimelinePanelRegistered = false;
	}
}

void FTheatreEditorModule::ToggleLogWindow()
{
	// Programmer/debug tool: a standalone, NON-modal, top-level window hosting the engine output-log
	// widget (captures all GLog output live). Toggle - destroy if open, (re)create if not. Independent
	// of the chip dock / mode switch, so it is available in both Set and Shot Design.
	if (LogWindow.IsValid())
	{
		LogWindow->RequestDestroyWindow();
		LogWindow.Reset();
		UE_LOG(LogTemp, Display, TEXT("[log] floating log window toggled (open=0)"));
		return;
	}

	FOutputLogModule* OutputLogModule = FModuleManager::LoadModulePtr<FOutputLogModule>("OutputLog");
	if (!OutputLogModule)
	{
		UE_LOG(LogTemp, Warning, TEXT("[log] OutputLog module unavailable; cannot open log window."));
		return;
	}

	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(NSLOCTEXT("Theatre", "TheatreLogWindowTitle", "Theatre Log"))
		.ClientSize(FVector2D(900.f, 400.f))
		.SizingRule(ESizingRule::UserSized)
		.SupportsMaximize(true)
		.SupportsMinimize(true);

	// MakeOutputLogWidget ALREADY includes a console input box at the bottom - do NOT add another via
	// MakeConsoleInputBox, which yields two identical inputs (tried and reverted).
	//
	// The console's executor (Cmd / Python / Python REPL) is picked from
	// [OutputLog] PreferredCommandExecutor in GEditorPerProjectIni (SOutputLog.cpp:199, written back on
	// change at :734). With PythonScriptPlugin loaded, Python wins by default, which silently feeds
	// engine console commands to the Python interpreter as a SyntaxError. Theatre pins it to "Cmd" in
	// Config/DefaultEditorPerProjectUserSettings.ini; the dropdown still switches it per-session.
	Window->SetContent(OutputLogModule->MakeOutputLogWidget(FOutputLogCreationParams()));

	// If the user closes the window via its own chrome, clear our handle so the next toggle recreates it.
	Window->SetOnWindowClosed(FOnWindowClosed::CreateLambda([this](const TSharedRef<SWindow>&)
	{
		LogWindow.Reset();
	}));

	// Non-modal top-level window (the shell already opens secondary windows: dialogs, the timeline tab).
	FSlateApplication::Get().AddWindow(Window);
	LogWindow = Window;
	UE_LOG(LogTemp, Display, TEXT("[log] floating log window toggled (open=1)"));
}

void FTheatreEditorModule::ToggleLayerStackWindow()
{
	// Programmer/debug tool: a standalone, NON-modal, top-level window hosting the USD layer-stack
	// viewer (the current stage's root layer + everything sublayered into it, live). Toggle - destroy
	// if open, (re)create if not. Independent of the chip dock / mode switch (mirrors ToggleLogWindow),
	// so it is available in both Set and Shot Design.
	UE_LOG(LogTemp, Display, TEXT("[layers] layer-stack window toggled"));

	if (LayerStackWindow.IsValid())
	{
		LayerStackWindow->RequestDestroyWindow();
		LayerStackWindow.Reset();
		return;
	}

	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(NSLOCTEXT("Theatre", "TheatreLayerStackWindowTitle", "USD Layer Stack"))
		.ClientSize(FVector2D(700.f, 500.f))
		.SizingRule(ESizingRule::UserSized)
		.SupportsMaximize(true)
		.SupportsMinimize(true);

	Window->SetContent(SNew(STheatreUsdLayerStackView));

	// If the user closes the window via its own chrome, clear our handle so the next toggle recreates it.
	Window->SetOnWindowClosed(FOnWindowClosed::CreateLambda([this](const TSharedRef<SWindow>&)
	{
		LayerStackWindow.Reset();
	}));

	// Non-modal top-level window (the shell already opens secondary windows: dialogs, the log window).
	FSlateApplication::Get().AddWindow(Window);
	LayerStackWindow = Window;
}

bool FTheatreEditorModule::TryAutoOpenScene(float /*DeltaTime*/)
{
	// Wait for the shell's root window (the OpenFile modal needs a parent window).
	if (!FGlobalTabmanager::Get()->GetRootWindow().IsValid())
	{
		return true; // keep polling
	}

	// Hold the FIRST stage load until the Theatre progress dialog is installed. This load is the
	// heaviest of the session (cold USD read + Nanite + DDC build), so it is precisely the one that
	// must not run behind the stock grey dialog - and it used to, because this ticker only ever waited
	// on the root window while the swap needs the viewport-service bus, which comes up separately.
	if (!TheatreFeedbackContext.IsValid())
	{
		if (GetTheatreViewportService())
		{
			InstallTheatreFeedbackContext();
		}
		else if (++AutoOpenBusPollFrames <= 300)
		{
			// Bus not up yet. Keep waiting rather than loading behind the stock dialog - a few frames of
			// delay is invisible next to the load itself.
			return true;
		}
		// Budget exhausted: no chip-dock bus, so this is not the Theatre shell (the plugin is loaded in
		// the stock editor). Fall through and open - the editor's own dialog is the correct one there.
	}

	const FString FileName = OpenFile();
	UE_LOG(LogTemp, Log, TEXT("Theatre: auto-open scene attempt on shell ready: %s"), *FileName);
	return false; // done - unregister ticker
}


void FTheatreEditorModule::OnMainFrameLoaded(TSharedPtr<SWindow> InRootWindow, bool bIsRunningStartupDialog)
{
	// Defer to the next tick: showing OpenFile's modal dialog from within the
	// main-frame-creation callback can re-enter Slate while it is still standing
	// the window up. By next tick the editor UI is settled.
	if (GEditor)
	{
		GEditor->GetTimerManager()->SetTimerForNextTick(FTimerDelegate::CreateLambda([this]()
		{
			const FString FileName = OpenFile();
			UE_LOG(LogTemp, Log, TEXT("Theatre: auto-opened scene stage on editor load: %s"), *FileName);
		}));
	}
}


void FTheatreEditorModule::ShutdownModule()
{
	TheatreGenerateHost::Shutdown();
	FTheatreMatteView::Shutdown();
	FTheatreSceneViewLightLock::Shutdown();
	FTheatreTagOutline::Shutdown();
	TheatreSceneCameraSelectionGuard::Uninstall();

	// The autosave ticker is the only one that never retires itself, so it has to come off here or it
	// keeps calling into a raw `this`.
	if (AutoSaveTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(AutoSaveTickerHandle);
		AutoSaveTickerHandle.Reset();
	}

	// Same reasoning as AutoSaveTickerHandle above -- TickConsoleVisibilityCoordination never
	// retires itself either.
	if (ConsoleVisibilityTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(ConsoleVisibilityTickerHandle);
		ConsoleVisibilityTickerHandle.Reset();
	}

	// Leave Blocking mode (restoring panels / selection) while the bus is still up, then drop it.
	BlockingMode.Reset();

	// Drop the "Cmd" console executor if WE registered it (see StartupModule). Unregister before the
	// TUniquePtr releases it, or the modular-feature registry keeps a dangling pointer.
	if (ConsoleCmdExecutor.IsValid())
	{
		IModularFeatures::Get().UnregisterModularFeature(
			IConsoleCommandExecutor::ModularFeatureName(), ConsoleCmdExecutor.Get());
		ConsoleCmdExecutor.Reset();
	}

	// Put GWarn back BEFORE destroying our context - the order matters. Destroying first would leave
	// the global pointing at freed memory for the rest of teardown, and anything that logs a warning in
	// that window would crash. Only restore if GWarn is still OURS: if something else swapped it after
	// us, clobbering that would be worse than leaking the override.
	if (TheatreFeedbackContext.IsValid())
	{
		if (GWarn == TheatreFeedbackContext.Get())
		{
			GWarn = PreviousFeedbackContext;
		}
		PreviousFeedbackContext = nullptr;
		TheatreFeedbackContext.Reset();
	}

	// Unregister the panel tab spawners from the global tab manager (mirrors the
	// nomad spawners registered in StartupModule).
	if (FSlateApplication::IsInitialized())
	{
		static const FName PanelTabIds[] = {
			FName("TheatreToolbar"), FName("TheatreOutliner"), FName("TheatreDetails"),
			FName("TheatreAssetLibrary"), FName("TheatreAgentChat"), FName("TheatreTimeline") };
		for (const FName& TabId : PanelTabIds)
		{
			if (FGlobalTabmanager::Get()->HasTabSpawner(TabId))
			{
				FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabId);
			}
		}
	}

	// Pull the chip-dock panels back off the dock (if the bus is still around).
	if (bOutlinerOverlayMounted)
	{
		if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
		{
			ViewportService->UnregisterDockPanel(FName("TheatreOutliner"));
			ViewportService->UnregisterDockPanel(FName("TheatreAssetLibrary"));
			// The Timeline is only registered while in Shot Design, but UnregisterDockPanel is a no-op
			// if it is not currently registered, so unconditionally pulling it here is safe.
			ViewportService->UnregisterDockPanel(FName("TheatreTimeline"));
			// Pull the mode-switch overlay back off the viewport overlay stack (mirrors the chip
			// panels above). Guarded by the same bValid check via the widget handle below.
			if (ModeSwitchOverlayWidget.IsValid())
			{
				ViewportService->RemoveViewportOverlay(ModeSwitchOverlayWidget.ToSharedRef());
			}
			// Same for the Media Panel overlay. It is mounted for the session (not per mode), so unlike
			// the Timeline drawer it is never pulled off during normal operation and MUST come off here.
			if (MediaPanelOverlayWidget.IsValid())
			{
				ViewportService->RemoveViewportOverlay(MediaPanelOverlayWidget.ToSharedRef());
			}
			if (ViewportToolbarOverlayWidget.IsValid())
			{
				ViewportService->RemoveViewportOverlay(ViewportToolbarOverlayWidget.ToSharedRef());
			}
			// Same for the autosave card: mounted once for the session, so nothing else pulls it off.
			if (AutoSaveToastOverlayWidget.IsValid())
			{
				ViewportService->RemoveViewportOverlay(AutoSaveToastOverlayWidget.ToSharedRef());
			}
			// Same for the toast host -- mounted via AddTopmostOverlay above, so removed via its
			// matching RemoveTopmostOverlay, not RemoveViewportOverlay.
			if (ToastOverlayWidget.IsValid())
			{
				ViewportService->RemoveTopmostOverlay(ToastOverlayWidget.ToSharedRef());
			}
			// Same for the agent chat pill: session-lived in both modes, so nothing else ever pulls it.
			if (AgentChatOverlayWidget.IsValid())
			{
				ViewportService->RemoveViewportOverlay(AgentChatOverlayWidget.ToSharedRef());
			}
		}
		OutlinerOverlayWidget.Reset();
		AssetLibraryPanelWidget.Reset();
		TimelinePanelWidget.Reset();
		ModeSwitchOverlayWidget.Reset();
		MediaPanelOverlayWidget.Reset();
		ViewportToolbarOverlayWidget.Reset();
		AutoSaveToastOverlayWidget.Reset();
		ToastOverlayWidget.Reset();
		// Drops STheatreToast's shared container too, so a toast raised after this cannot stack into a
		// container that is no longer on screen.
		STheatreToast::Shutdown();
		AgentChatOverlayWidget.Reset();
		ViewportAgentChat.Reset();
		bTimelinePanelRegistered = false;
		bOutlinerOverlayMounted = false;
	}

	// Destroy the floating debug-log window if it is open (independent of the chip dock / bus).
	if (LogWindow.IsValid())
	{
		LogWindow->RequestDestroyWindow();
		LogWindow.Reset();
	}

	// Destroy the floating USD layer-stack viewer window if it is open (independent of the chip dock / bus).
	if (LayerStackWindow.IsValid())
	{
		LayerStackWindow->RequestDestroyWindow();
		LayerStackWindow.Reset();
	}

	if (OnEditorSelectionChangedHandle.IsValid())
	{
		USelection::SelectionChangedEvent.Remove(OnEditorSelectionChangedHandle);
		OnEditorSelectionChangedHandle.Reset();
	}
	SelectedActor = nullptr;
	PanelState.Reset();

	if (DetailsContext.IsValid())
	{
		DetailsContext->Stop();
		DetailsContext.Reset();
	}

	if (ChipFactory.IsValid())
	{
		IModularFeatures::Get().UnregisterModularFeature(ITheatreChipFactory::GetFeatureName(), ChipFactory.Get());
		ChipFactory.Reset();
	}

	if (UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		TSS->OnShotLoaded.Remove(TimelineShotLoadedHandle);
		TSS->OnShotUnloaded.Remove(TimelineShotUnloadedHandle);
	}

	if (SceneDraftCloseGuard.IsValid())
	{
		IModularFeatures::Get().UnregisterModularFeature(ITheatreAppCloseGuard::GetFeatureName(), SceneDraftCloseGuard.Get());
		SceneDraftCloseGuard.Reset();
	}
	if (UnsavedStageCloseGuard.IsValid())
	{
		IModularFeatures::Get().UnregisterModularFeature(ITheatreAppCloseGuard::GetFeatureName(), UnsavedStageCloseGuard.Get());
		UnsavedStageCloseGuard.Reset();
	}

	FTheatreTabFactory::UnregisterAll();
}


void FTheatreEditorModule::HandleModuleChanged(FName ModuleName, EModuleChangeReason Reason)
{
	if (ModuleName == LevelEditorModuleName && Reason == EModuleChangeReason::ModuleLoaded)
	{
		TryRegisterTheatreHooks();
	}
	else if (ModuleName == LevelEditorModuleName && Reason == EModuleChangeReason::ModuleUnloaded)
	{
		if (bTheatreDrawerRegistered)
		{
			if (UStatusBarSubsystem* StatusBarSubsystem = GEditor ? GEditor->GetEditorSubsystem<UStatusBarSubsystem>() : nullptr)
			{
				const FName LevelEditorStatusBarName("Theatre.Statusbar");
				StatusBarSubsystem->UnregisterDrawer(LevelEditorStatusBarName, TheatreAssetLibraryDrawerId);
			}
			bTheatreDrawerRegistered = false;
			CachedTheatrePanelContent.Reset();
		}
		
		bTheatreAssetLibraryDelegateBound = false;
		bTheatreTimelineDelegateBound = false;
		bTheatreToolbarDelegateBound = false;
		bTheatreStatusbarDelegateBound = false;
		bTheatreOutlinerDelegateBound = false;
		bTheatreDetailsDelegateBound = false;
		bTheatreDrawerRegistered = false;
		bTimelineTabSpawnerRegistered = false;
		bViewportModified = false;
	}
}


void FTheatreEditorModule::TryRegisterTheatreHooks()
{
	// Deprecated: the panels used to be injected into the forked Level Editor via the
	// FLevelEditorModule OnBuildTheatre* delegate seams. Those seams have been removed
	// from engine source; the standalone shell now hosts panels via the global tab
	// manager (see StartupModule). Intentionally a no-op, kept only so any remaining
	// caller compiles.
}

TSharedRef<SWidget> FTheatreEditorModule::BuildTheatreAssetLibrary(const TSharedPtr<ILevelEditor>& LevelEditor)
{
	if (TSharedPtr<SWidget> Wdg = FSlateWidgetRegistry::Get().Create(FTheatreTabFactory::TabId_AssetLibrary))
		return Wdg.ToSharedRef();

	return SNullWidget::NullWidget;
}

TSharedRef<SWidget> FTheatreEditorModule::BuildTheatreAgentChat(const TSharedPtr<ILevelEditor>& LevelEditor)
{
	if (TSharedPtr<SWidget> Wdg = FSlateWidgetRegistry::Get().Create(FTheatreTabFactory::TabId_AgentChat))
		return Wdg.ToSharedRef();

	return SNullWidget::NullWidget;
}

TSharedRef<SWidget> FTheatreEditorModule::BuildTheatreTimeline(const TSharedPtr<ILevelEditor>& LevelEditor)
{
	if (TSharedPtr<SWidget> Wdg = FSlateWidgetRegistry::Get().Create(FTheatreTabFactory::TabId_Timeline))
		return Wdg.ToSharedRef();
	
	return SNullWidget::NullWidget;
}

// Unattended runs (main agent, 2026-10-25: the lead let it build + run spikes itself): the Set / Shot Design pill and the timeline's
// shot double-click, from the console. Both go through the SAME code the clicks run (the pill's OnSwitched, UTheatreTimeline::LoadShot).
static TWeakPtr<STheatreToggleSwitch> GTheatreModeSwitch;

static FAutoConsoleCommand GTheatreShellShotDesignCmd(
	TEXT("Theatre.Shell.ShotDesign"),
	TEXT("Switch the shell to Shot Design (1, default) or Set Design (0) - exactly as clicking the Set / Shot Design pill."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		const bool bShot = Args.Num() == 0 || Args[0] != TEXT("0");
		if (TSharedPtr<STheatreToggleSwitch> Switch = GTheatreModeSwitch.Pin())
		{
			Switch->SetRightActive(bShot, /*bBroadcast=*/true);
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("Theatre.Shell.ShotDesign: the mode switch is not built yet (shell not ready)."));
		}
	}));

static FAutoConsoleCommand GTheatreShotLoadCmd(
	TEXT("Theatre.Shot.Load"),
	TEXT("Open a shot in Shot Design: Theatre.Shot.Load <shot name, e.g. sh003> - exactly as double-clicking it on the timeline."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		if (!TSS || Args.Num() != 1)
		{
			UE_LOG(LogTemp, Warning, TEXT("Theatre.Shot.Load: usage Theatre.Shot.Load <shot> (Shot Design must be on)."));
			return;
		}
		UTheatreShots* Shot = TSS->LoadShot(FName(*Args[0]));
		UE_LOG(LogTemp, Display, TEXT("Theatre.Shot.Load %s: %s"), *Args[0], Shot ? TEXT("loaded") : TEXT("FAILED (see above)"));
	}));

static FAutoConsoleCommand GTheatreShotCreateCmd(
	TEXT("Theatre.Shot.Create"),
	TEXT("Create a shot in the open scene: Theatre.Shot.Create <shot name, e.g. sh0010> <frames it plays, at least 2> - exactly as the New Shot dialog's Create. Refused while other scene edits are unapplied."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		if (!TSS || Args.Num() != 2 || !Args[1].IsNumeric() || FCString::Atoi(*Args[1]) < 2)
		{
			UE_LOG(LogTemp, Warning, TEXT("Theatre.Shot.Create: usage Theatre.Shot.Create <shot> <frames, at least 2> (a scene must be open)."));
			return;
		}
		// Doc 117 item 14: Apply would also write any OTHER pending scene edit - refuse instead of applying it unseen.
		if (TSS->HasSceneDraft())
		{
			UE_LOG(LogTemp, Warning, TEXT("Theatre.Shot.Create %s: refused - the scene has unapplied edits; apply or discard them first."), *Args[0]);
			return;
		}
		// DraftAddShot takes SECONDS and stores round(seconds x fps) + 1 frames, so N frames = (N - 1) / fps seconds.
		const int32 Frames = FCString::Atoi(*Args[1]);
		const float Fps = TSS->GetTargetFrameRate() > 0.f ? TSS->GetTargetFrameRate() : 24.f;
		FText Error;
		const UTheatreShots* Shot = TSS->DraftAddShot(FName(*Args[0]), (Frames - 1) / Fps, &Error);
		if (!Shot)
		{
			UE_LOG(LogTemp, Warning, TEXT("Theatre.Shot.Create %s %s: FAILED - %s"), *Args[0], *Args[1], *Error.ToString());
			return;
		}
		const bool bApplied = TSS->ApplySceneDraft(&Error);
		UE_LOG(LogTemp, Display, TEXT("Theatre.Shot.Create %s %d: %s%s"), *Args[0], Frames,
			bApplied ? TEXT("created") : TEXT("FAILED - "), bApplied ? TEXT("") : *Error.ToString());
	}));

TSharedRef<SWidget> FTheatreEditorModule::BuildModeSwitch()
{
	// Segmented "Set Design | Shot Design" pill switch (mockup: new_theatre_chrome*.png).
	// Mapping preserves the mode transition exactly:
	//   left  (Set Design)  -> ExitShotDesign  + show Asset Library bottom strip + remove Timeline
	//   right (Shot Design) -> EnterShotDesign + hide Asset Library + dock Timeline bottom strip
	// bRightActive(false) starts on Set Design, mirroring the old bIsToggled(false).
	// Filled after construction so the OnSwitched lambda can snap the pill back if leaving the shot is refused.
	TSharedRef<TWeakPtr<STheatreToggleSwitch>> WeakSwitchHolder = MakeShared<TWeakPtr<STheatreToggleSwitch>>();
	TSharedRef<STheatreToggleSwitch> ModeSwitch = SNew(STheatreToggleSwitch)
	// Leaving Shot Design leaves the shot; refused mid-bake (UTheatreTimeline::CanLeaveCurrentShot).
	.IsEnabled_Lambda([]() -> bool
	{
		const UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		return !TSS || TSS->CanLeaveCurrentShot();
	})
	.ToolTipText_Lambda([]() -> FText
	{
		const UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		FText Reason;
		return TSS && !TSS->CanLeaveCurrentShot(&Reason) ? Reason : FText::GetEmpty();
	})
	.Height(30.f)
	.SegmentWidth(120.f)
	.CornerRadius(15.f)
	// Non-focusable: the mode switch is a child of the viewport overlay and is the repro's exact
	// end-state (switch back to Set Design). Clicking a focusable segment would steal viewport
	// keyboard focus and kill F / P / gizmo shortcuts; OnMouseEnter cannot re-arm them for a child
	// of the viewport widget, so the switch itself must never take focus.
	.IsFocusable(false)
	.LeftLabel(FText::FromString("Set Design"))
	.RightLabel(FText::FromString("Shot Design"))
	.LeftIcon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.AnimationTake"))   // placeholder icon - see report
	.RightIcon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.WaypointTake"))   // placeholder icon - see report
	.ActiveColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
	.bRightActive(false)
	.OnSwitched_Lambda([this, WeakSwitchHolder](bool bShotDesign)
	{
		// Console camera moves still inside their write-back idle window are Set Design edits: author them before
		// the mode (and with it the stage composition / edit target) changes.
		FTheatreCameraConsoleModule::Get().FlushPendingCameraWriteBacks();

		if (!bShotDesign)
		{
			// Defence in depth behind IsEnabled: never half-leave the shot (ExitShotDesign + panel swap without
			// the timeline actually exiting).
			const UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
			FText Reason;
			if (TSS && !TSS->CanLeaveCurrentShot(&Reason))
			{
				UE_LOG(LogTemp, Warning, TEXT("Set Design switch refused: %s"), *Reason.ToString());
				if (TSharedPtr<STheatreToggleSwitch> Switch = WeakSwitchHolder->Pin())
				{
					Switch->SetRightActive(true, /*bBroadcast=*/false);
				}
				return;
			}
		}

		if (bShotDesign)
		{
			UE_LOG(LogTemp, Warning, TEXT("[DEBUG] SwitchMode: SHOT"));
			
			// Sublayer the scene_clips on the loaded stage
			AUsdStageActor* StageActor = nullptr;
			for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
			{
				StageActor = *It;
				break;
			}
			FString StagePath;
			if (StageActor)
			{
				StagePath = StageActor->RootLayer.FilePath;
				if (!StagePath.IsEmpty())
				{
					UTheatreStatics::EnterShotDesign(StagePath);
				}
				else
				{
					UE_LOG(LogTemp, Warning, TEXT("Shot Design: stage actor has no root layer."));
				}
			}
			else
			{
				UE_LOG(LogTemp, Warning, TEXT("Shot Design: no stage actor found."));
			}
			// Shot Design surface: hide the Asset Library bottom strip, then dock the Timeline in its
			// place. Order matters - unregister the Asset Library BEFORE registering the Timeline so
			// two full-span bottom panels are never registered at once. (Was: TryInvokeTab, which
			// floated off as a separate window because the shell has no tab-dock area.)
			bIsShotDesignMode = true;
			// Mirror into Theatre module's plain queryable (TheatreStatics.h) -- the only cross-module
			// reach for this flag; TheatreCameraConsole depends on Theatre but not on TheatreEditor
			// (this module depends on TheatreCameraConsole, so the reverse link would be circular).
			UTheatreStatics::SetShotDesignModeFlag(true);
			SetAssetLibraryChipVisible(false);
			SetTimelinePanelVisible(true);
			
			
			// Possess cam_<scope> the moment Shot Design is entered, not only after
			// the user later opens and exits a shot via the Timeline's own Scene
			// button. MUST run after SetTimelinePanelVisible above: STheatreTimeline's
			// construction calls LoadScene(), and EnterSceneMode silently no-ops
			// without a CurrentScene loaded yet.
			if (!StagePath.IsEmpty())
			{
				if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
				{
					TSS->EnterSceneMode(StagePath);
				}
				// Doc 136: a scene with no shots, launched on a sequence (MVL_SEQUENCE_ID) - offer the script's shots, once
				// per scene per session, on the next tick (the timeline is docked first). Does nothing otherwise.
				TheatreShotsFromCatalog::OfferOnShotDesignEnter(StagePath);
			}
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("[DEBUG] SwitchMode: SET"));
			
			if (TSharedPtr<STheatreTimeline> Timeline = StaticCastSharedPtr<STheatreTimeline>(TimelinePanelWidget))
			{
				// Refused or failed (exit_shot raised - the timeline has already re-entered the shot and toasted):
				// stay in Shot Design inside the shot rather than tearing scene_clips down around it.
				if (!Timeline->ExitToSceneView())
				{
					if (TSharedPtr<STheatreToggleSwitch> Switch = WeakSwitchHolder->Pin())
					{
						Switch->SetRightActive(true, /*bBroadcast=*/false);
					}
					return;
				}
			}
			
			// Remove the sublayer the scene_clips on the loaded stage
			AUsdStageActor* StageActor = nullptr;
			for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
			{
				StageActor = *It;
				break;
			}
			if (StageActor)
			{
				const FString StagePath = StageActor->RootLayer.FilePath;
				if (!StagePath.IsEmpty())
				{
					UTheatreStatics::ExitShotDesign(StagePath);
				}
				else
				{
					UE_LOG(LogTemp, Warning, TEXT("Shot Design: stage actor has no root layer."));
				}
			}
			else
			{
				UE_LOG(LogTemp, Warning, TEXT("Shot Design: no stage actor found."));
			}

			// cam_<scope> has no clips to follow in Set Design: put the viewport on the camera last chosen in a shot,
			// else the first camera.
			if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
			{
				TSS->PilotLastShotCamera();
			}

			// Mirror EnterSceneMode above: release the viewport lock and unregister
			// the per-frame delegate now that Shot Design (and scene_clips
			// composition) is going away entirely, not just leaving it dangling.
			// if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
			// {
			//		TSS->ExitSceneMode();
			//	}

			// Set Design surface: remove the Timeline bottom strip, then restore the Asset Library in
			// its place (same ordering rule - never two full-span bottom panels at once).
			bIsShotDesignMode = false;
			UTheatreStatics::SetShotDesignModeFlag(false);
			SetTimelinePanelVisible(false);
			SetAssetLibraryChipVisible(true);

		}
	});
	*WeakSwitchHolder = ModeSwitch;
	GTheatreModeSwitch = ModeSwitch;
	return ModeSwitch;
}


TSharedPtr<SWidget> FTheatreEditorModule::BuildTheatreToolbar(const TSharedPtr<ILevelEditor>& LevelEditor)
{
	return SNew(SBorder)
		.Padding(FMargin(4.0f, 2.0f))
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STheatreIconButton)
				.bFlat(true)
				.CornerRadius(5.f)
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.FolderOpen"))
				.Height(30.f)
				.Width(120.f)
				.Label(FText::FromString("Open Scene"))
				.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
				.OnClicked_Lambda([this]()
				{
					FString FileName = OpenFile();
					UE_LOG(LogTemp, Warning, TEXT("Opened Scene Stage %s"), *FileName);
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STheatreIconButton)
				.bFlat(true)
				.CornerRadius(5.f)
				.Icon(FAppStyle::GetBrush("Icons.Save"))
				.Height(30.f)
				.Width(120.f)
				.Label(FText::FromString("Save Changes"))
				.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
				.OnClicked_Lambda([this]()
				{
					AUsdStageActor* UsdStage = nullptr;
					for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
					{
						UsdStage = *It;
						break;
					}

					if (!UsdStage)
					{
						UE_LOG(LogTemp, Warning, TEXT("No USD Stage Actor found in scene"));
						return FReply::Handled();
					}
					UTheatreStatics::SaveStage(UsdStage);
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth().Padding(4.0f, 2.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STheatreIconButton)
				.bFlat(true)
				.CornerRadius(5.f)
				.Icon(FAppStyle::GetBrush("Icons.Refresh"))
				.Height(30.f)
				.Width(120.f)
				.Label(FText::FromString("Refresh Stage"))
				.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
				.OnClicked_Lambda([this]()
				{
					AUsdStageActor* UsdStage = nullptr;
					for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
					{
						UsdStage = *It;
						break;
					}

					if (!UsdStage)
					{
						UE_LOG(LogTemp, Warning, TEXT("No USD Stage Actor found in scene"));
						return FReply::Handled();
					}
						
					UTheatreStatics::RefreshStage(UsdStage);
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SSeparator)
				.Thickness(1.f)
				.Orientation(Orient_Vertical)
				.ColorAndOpacity(FStyleColors::AccentFolder.GetSpecifiedColor())
			]
			+ SHorizontalBox::Slot()
			.AutoWidth().Padding(FMargin(4.0f, 2.0f))
			.VAlign(VAlign_Center)
			[
				SNew(STheatreIconButton)
				.bFlat(true)
				.CornerRadius(5.f)
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Camera"))
				.Height(30.f)
				.Width(125.f)
				.Label(FText::FromString("Create Camera"))
				.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
				.OnClicked_Lambda([this]()
				{
					AUsdStageActor* UsdStage = nullptr;
					for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
					{
						UsdStage = *It;
						break;
					}

					if (!UsdStage)
					{
						UE_LOG(LogTemp, Warning, TEXT("No USD Stage Actor found in scene"));
						return FReply::Handled();
					}
					FVector Location = FVector::ZeroVector;
					FRotator Rotation = FRotator::ZeroRotator;
					UUnrealEditorSubsystem* EditorSubsystem = GEditor->GetEditorSubsystem<UUnrealEditorSubsystem>();
					if (EditorSubsystem)
					{
						EditorSubsystem->GetLevelViewportCameraInfo(Location, Rotation);
					}
					UTheatreStatics::AddCameraToStage(UsdStage, Location, Rotation);
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SHorizontalBox)
				+SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SAssignNew(LightMenuAnchor, SMenuAnchor)
					.Placement(MenuPlacement_BelowAnchor)
					.OnGetMenuContent_Lambda([this]() -> TSharedRef<SWidget>
					{
						struct FLightOption {FString Type; FText Label; const FSlateBrush* Icon; };
						const TArray<FLightOption> Options =
						{
							{"Sphere", FText::FromString("Sphere Light"), FTheatreAppStyle::Get().GetBrush("Theatre.Icons.PointLight")},	
							{"Rect", FText::FromString("Rect Light"), FAppStyle::GetBrush("ClassIcon.SpotLightComponent")},	
							{"Disk", FText::FromString("Disk Light"), FAppStyle::GetBrush("ClassIcon.Light")},	
							{"Distance", FText::FromString("Distance Light"), FAppStyle::GetBrush("ClassIcon.DirectionalLightComponent")},	
						};
						
						TSharedRef<SVerticalBox> List = SNew(SVerticalBox);
						for (const FLightOption& Option : Options)
						{
							FString LightType = Option.Type;
							List->AddSlot()
							.AutoHeight()
							.Padding(0.f, 2.f)
							[
								SNew(STheatreIconButton)
								.bFlat(true)
								.CornerRadius(5.f)
								.Icon(Option.Icon)
								.Height(30.f)
								.Width(125.f)
								.Label(Option.Label)
								.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
								.OnClicked_Lambda([this, LightType]()
									{
										AddLight(LightType);
										LightMenuAnchor->SetIsOpen(false);
										return FReply::Handled();
									})
							];
						}
						
						return SNew(SBorder)
							.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
							.Padding(FMargin(4.f))
							[ List ];
					})
					[
						SNew(STheatreIconButton)
						.bFlat(true)
		                .CornerRadius(5.f)
						.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.PointLight"))
						.Height(30.f)
						.Width(120.f)
						.Label(FText::FromString("Create Lights"))
		                .DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
						.OnClicked_Lambda([this]()
						{
							LightMenuAnchor->SetIsOpen(!LightMenuAnchor->IsOpen());
							return FReply::Handled();
						})
					]
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SSeparator)
				.Thickness(1.f)
				.Orientation(Orient_Vertical)
				.ColorAndOpacity(FStyleColors::AccentFolder.GetSpecifiedColor())
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				BuildModeSwitch()
			]
		];
}


TSharedPtr<SWidget> FTheatreEditorModule::BuildTheatreOutliner(const TSharedPtr<ILevelEditor>& LevelEditor)
{
	Outliner = SAssignNew(Outliner, STheatreOutliner);

	// Just the outliner tree. The old empty "Natural Language Interface" placeholder slot
	// was dropped; the left overlay now stacks the real Details panel below the outliner
	// (see BuildOutlinerOverlay).
	return SNew(SBorder)
		.Padding(2.f)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
		[
			Outliner.ToSharedRef()
		];
}

TSharedPtr<SWidget> FTheatreEditorModule::BuildTheatreStatusbar(const TSharedRef<ILevelEditor>& LevelEditor)
{
	const bool bAssetLibraryNeedsRegistration = !bTheatreDrawerRegistered;
	const bool bAgentChatNeedsRegistration   = !bTheatreAgentChatDrawerRegistered;

	if (bAssetLibraryNeedsRegistration || bAgentChatNeedsRegistration)
	{
		if (UStatusBarSubsystem* StatusBarSubsystem = GEditor->GetEditorSubsystem<UStatusBarSubsystem>())
		{
			const FName TheatreStatusBarName = FName("Theatre.Statusbar");

			// Build the asset-library drawer config (only if not already registered).
			TSharedPtr<FWidgetDrawerConfig> AssetLibraryConfig;
			if (bAssetLibraryNeedsRegistration)
			{
				AssetLibraryConfig = MakeShared<FWidgetDrawerConfig>(TheatreAssetLibraryDrawerId);
				AssetLibraryConfig->GetDrawerContentDelegate.BindLambda([this]() -> TSharedRef<SWidget>
					{
						FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked< FLevelEditorModule >(LevelEditorModuleName);
						if (TSharedPtr<ILevelEditor> LevelEditor = LevelEditorModule.GetLevelEditorInstance().Pin())
						{
							return BuildTheatreAssetLibrary(LevelEditor);
						}
						return SNew(SBorder);
					});
				AssetLibraryConfig->OnDrawerDismissedDelegate.BindLambda([this](const TSharedPtr<SWidget>&) {});
				AssetLibraryConfig->ButtonText  = NSLOCTEXT("Theatre", "TheatrePanelDrawerButton", "Asset Library");
				AssetLibraryConfig->ToolTipText = NSLOCTEXT("Theatre", "TheatrePanelDrawerToolTip", "Open the Mvl Asset Library");
				AssetLibraryConfig->Icon        = FTheatreAppStyle::Get().GetBrush("Theatre.Icons.AnimationTake");
			}

			// Build the agent-chat drawer config (only if not already registered).
			TSharedPtr<FWidgetDrawerConfig> AgentChatConfig;
			if (bAgentChatNeedsRegistration)
			{
				AgentChatConfig = MakeShared<FWidgetDrawerConfig>(TheatreAgentChatDrawerId);
				AgentChatConfig->GetDrawerContentDelegate.BindLambda([this]() -> TSharedRef<SWidget>
					{
						FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked< FLevelEditorModule >(LevelEditorModuleName);
						if (TSharedPtr<ILevelEditor> LevelEditor = LevelEditorModule.GetLevelEditorInstance().Pin())
						{
							return BuildTheatreAgentChat(LevelEditor);
						}
						return SNew(SBorder);
					});
				AgentChatConfig->OnDrawerDismissedDelegate.BindLambda([this](const TSharedPtr<SWidget>&) {});
				AgentChatConfig->ButtonText  = NSLOCTEXT("Theatre", "TheatreAgentChatDrawerButton", "Agent Chat");
				AgentChatConfig->ToolTipText = NSLOCTEXT("Theatre", "TheatreAgentChatDrawerToolTip", "Talk to the Theatre agents");
				AgentChatConfig->Icon        = FTheatreAppStyle::Get().GetBrush("Theatre.Icons.HelpCircle");
			}

			// Cancel any in-flight registration timer; we re-schedule a single
			// consolidated one below. Prevents stacked duplicate registrations
			// when this builder runs more than once before the previous tick.
			if (TheatreDrawerTimerHandle.IsValid())
			{
				GEditor->GetTimerManager()->ClearTimer(TheatreDrawerTimerHandle);
				TheatreDrawerTimerHandle.Invalidate();
			}
			if (TheatreAgentChatDrawerTimerHandle.IsValid())
			{
				GEditor->GetTimerManager()->ClearTimer(TheatreAgentChatDrawerTimerHandle);
				TheatreAgentChatDrawerTimerHandle.Invalidate();
			}

			// Register both drawers in a single next-tick callback. The
			// SStatusBar widget gets MakeStatusBarWidget'd between this
			// scheduling and the tick — by the time the lambda fires, the
			// status bar exists and RegisterDrawer can attach its buttons.
			TheatreDrawerTimerHandle = GEditor->GetTimerManager()->SetTimerForNextTick(
				FTimerDelegate::CreateLambda(
				[this, StatusBarSubsystem, TheatreStatusBarName, AssetLibraryConfig, AgentChatConfig]() mutable
					{
						if (AssetLibraryConfig.IsValid())
						{
							StatusBarSubsystem->RegisterDrawer(TheatreStatusBarName, MoveTemp(*AssetLibraryConfig));
							bTheatreDrawerRegistered = true;
							UE_LOG(LogTemp, Log, TEXT("Theatre: registered Asset Library drawer on %s"), *TheatreStatusBarName.ToString());
						}
						if (AgentChatConfig.IsValid())
						{
							StatusBarSubsystem->RegisterDrawer(TheatreStatusBarName, MoveTemp(*AgentChatConfig));
							bTheatreAgentChatDrawerRegistered = true;
							UE_LOG(LogTemp, Log, TEXT("Theatre: registered Agent Chat drawer on %s"), *TheatreStatusBarName.ToString());
						}
					}
			));
		}

		TSharedPtr<FTabManager> LE_TabManager = LevelEditor->GetTabManager();
		if (LE_TabManager.IsValid() && !bTimelineTabSpawnerRegistered)
		{
			LE_TabManager->RegisterTabSpawner(
				FTheatreTabFactory::TabId_Timeline,
				FOnSpawnTab::CreateRaw(this, &FTheatreEditorModule::SpawnTheatreTimelineTab))
			.SetDisplayName(LOCTEXT("TheatreTimeline", "Theatre Timeline"))
			.SetMenuType(ETabSpawnerMenuType::Hidden);
			bTimelineTabSpawnerRegistered = true;
		}
	}

	return SNew(SBorder);
}


TSharedPtr<SWidget> FTheatreEditorModule::BuildTheatreDetailsPanel(const TSharedPtr<ILevelEditor>& LevelEditor)
{
	// The outliner's prim selection is the panel's input. Started here rather than at module
	// startup so the VM store is only created once a panel wants it.
	if (!DetailsContext.IsValid())
	{
		DetailsContext = MakeShared<FTheatreDetailsContext>();
		DetailsContext->Start();
	}

	TSharedPtr<FTheatreDetailsContext> Context = DetailsContext;

	TSharedRef<STheatreDetailsPanel> NewDetailsPanel =
		SNew(STheatreDetailsPanel)
		.Context(Context)
		.ActorName(TAttribute<FText>::CreateLambda([Context]() -> FText
		{
			const TArray<FResolvedSubject>& Subjects = Context->GetSubjects();
			if (Subjects.Num() == 1)
			{
				return FText::FromString(Subjects[0].DisplayName);
			}
			if (Subjects.Num() > 1)
			{
				return FText::Format(
					NSLOCTEXT("Theatre", "TheatreDetailsMultiSelected", "{0} selected"),
					FText::AsNumber(Subjects.Num()));
			}
			return FText::FromString("None");
		}));

	DetailsPanel = NewDetailsPanel;

	return SNew(SBorder)
		.Padding(2.f)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		[
			NewDetailsPanel
		];
}

void FTheatreEditorModule::BuildTheatreViewport(const TSharedRef<ILevelEditor>& LevelEditor)
{
	// Try and access the LevelViewport here?
	TSharedPtr<SLevelViewport> LevelViewport = LevelEditor->GetActiveViewportInterface();
	if (LevelViewport.IsValid())
	{
		// Hide the Viewport Toolbar if it's visible
		if (LevelViewport->IsViewportToolbarVisible())
		 	LevelViewport->ToggleViewportToolbarVisibility();
			
		static FSlateBrush PillBorderBrush;
		static bool bStylesInitialized = false;
		if (!bStylesInitialized)
		{
			bStylesInitialized = true;
			
			PillBorderBrush.DrawAs = ESlateBrushDrawType::RoundedBox;
			PillBorderBrush.OutlineSettings = FSlateBrushOutlineSettings(24.f);
			PillBorderBrush.TintColor = FSlateColor(FLinearColor(0.6f, 0.6f, 0.6f, 0.35f));
		}
		
		// Construct the Overlay Widget for the viewport
		LevelViewport->AddOverlayWidget(
			SNew(SOverlay)
				/*+SOverlay::Slot() //Top-Right widget
				.HAlign(HAlign_Right)
				.VAlign(VAlign_Top)
				.Padding(8.f)
				[
					SNew(SBorder)
					.BorderImage(&PillBorderBrush)
					.Padding(FMargin(8.f, 6.f))
					[
						SNew(SHorizontalBox)
						+SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(4.f)
						[
							SNew(STheatreIconButton)
							.Width(40.f)
							.Height(40.f)
							.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Rewind"))
							.OnClicked_Lambda([] () {return FReply::Handled();})
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(4.f)
						[
							SNew(STheatreIconButton)
							.Width(40.f)
							.Height(40.f)
							.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Play"))
							.OnClicked_Lambda([] () {return FReply::Handled();})
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(4.f)
						[
							SNew(STheatreIconButton)
							.Width(40.f)
							.Height(40.f)
							.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Forward"))
							.OnClicked_Lambda([] () {return FReply::Handled();})
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(4.f)
						[
							SNew(STheatreIconButton)
							.Width(40.f)
							.Height(40.f)
							.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Record"))
							.OnClicked_Lambda([] () {return FReply::Handled();})
						]
					]
				]*/
				+SOverlay::Slot()
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Bottom)
				.Padding(0.f, 0.f, 0.f, 8.f)
				[
					SNew(SBorder)
					.BorderImage(&PillBorderBrush)
					.Padding(FMargin(8.f, 6.f))
					.Visibility(EVisibility::Collapsed)
					[
						SAssignNew(ViewportMenuSwitcher, SWidgetSwitcher)
						.WidgetIndex(0)
						// Slot 0: Default: Two Primary Buttons
						+SWidgetSwitcher::Slot()
						[
							SNew(SHorizontalBox)
							+SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f)
							[
								SNew(STheatreIconButton)
								.Width(120.f)
								.Height(40.f)
								.bFlat(true)
								.Label(FText::FromString("Cameras"))
								.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Camera"))
								.OnClicked_Lambda([this]()
									{
										if (ViewportMenuSwitcher.IsValid())
											ViewportMenuSwitcher->SetActiveWidgetIndex(1);
										return FReply::Handled();
									}
								)
							]
							+SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f)
							[
								SNew(STheatreIconButton)
								.Width(120.f)
								.Height(40.f)
								.bFlat(true)
								.Label(FText::FromString("Actors"))
								.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Actors"))
								.OnClicked_Lambda([this]()
									{
										if (ViewportMenuSwitcher.IsValid())
											ViewportMenuSwitcher->SetActiveWidgetIndex(2);
										return FReply::Handled();
									}
								)
							]
						]
						+SWidgetSwitcher::Slot()
						[
							SNew(SHorizontalBox)
							+SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f)
							[
								SNew(STheatreIconButton)
								.Width(40.f)
								.Height(40.f)
								.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Previous"))
								.DefaultBtnColor(FLinearColor(0.2f, 0.2f, 0.2f, 0.05f))
								.bFlat(true)
								.OnClicked_Lambda([this]()
									{
										if (ViewportMenuSwitcher.IsValid())
											ViewportMenuSwitcher->SetActiveWidgetIndex(0);
										return FReply::Handled();
									})
							]
							+SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f)
							[
								SNew(STheatreIconButton)
								.Width(120.f)
								.Height(40.f)
								.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Orientation"))
								.Label(FText::FromString("Orientation"))
								.DefaultBtnColor(FLinearColor(0.2f, 0.2f, 0.2f, 0.05f))
								.bFlat(true)
							]
							+SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f)
							[
								SNew(STheatreIconButton)
								.Width(120.f)
								.Height(40.f)
								.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.MoveCamera"))
								.Label(FText::FromString("Move"))
								.DefaultBtnColor(FLinearColor(0.2f, 0.2f, 0.2f, 0.05f))
								.bFlat(true)
							]
							+SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f)
							[
								SNew(STheatreIconButton)
								.Width(120.f)
								.Height(40.f)
								.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.CameraAngles"))
								.Label(FText::FromString("Angles"))
								.DefaultBtnColor(FLinearColor(0.2f, 0.2f, 0.2f, 0.05f))
								.bFlat(true)
							]
							+SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f)
							[
								SNew(STheatreIconButton)
								.Width(120.f)
								.Height(40.f)
								.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Lenses"))
								.Label(FText::FromString("Lenses"))
								.DefaultBtnColor(FLinearColor(0.2f, 0.2f, 0.2f, 0.05f))
								.bFlat(true)
							]
							+SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f)
							[
								SNew(STheatreIconButton)
								.Width(40.f)
								.Height(40.f)
								.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Next"))
								.DefaultBtnColor(FLinearColor(0.2f, 0.2f, 0.2f, 0.05f))
								.bFlat(true)
								.OnClicked_Lambda([this]()
									{
										if (ViewportMenuSwitcher.IsValid())
											ViewportMenuSwitcher->SetActiveWidgetIndex(0);
										return FReply::Handled();
									})
							]
						]
						+SWidgetSwitcher::Slot()
						[
							SNew(SHorizontalBox)
							+SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f)
							[
								SNew(STheatreIconButton)
								.Width(40.f)
								.Height(40.f)
								.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Previous"))
								.bFlat(true)
								.OnClicked_Lambda([this]()
									{
										if (ViewportMenuSwitcher.IsValid())
											ViewportMenuSwitcher->SetActiveWidgetIndex(0);
										return FReply::Handled();
									})
							]
							+SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f)
							[
								SNew(STheatreIconButton)
								.Width(120.f)
								.Height(40.f)
								.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Variants"))
								.Label(FText::FromString("Variants"))
								.DefaultBtnColor(FLinearColor(0.2f, 0.2f, 0.2f, 0.05f))
								.bFlat(true)
							]
							+SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f)
							[
								SNew(STheatreIconButton)
								.Width(120.f)
								.Height(40.f)
								.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Orientation"))
								.Label(FText::FromString("Orient"))
								.DefaultBtnColor(FLinearColor(0.2f, 0.2f, 0.2f, 0.05f))
								.bFlat(true)
							]
							+SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f)
							[
								SNew(STheatreIconButton)
								.Width(120.f)
								.Height(40.f)
								.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.LoadAnimation"))
								.Label(FText::FromString("Move"))
								.DefaultBtnColor(FLinearColor(0.2f, 0.2f, 0.2f, 0.05f))
								.bFlat(true)
							]
							+SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f)
							[
								SNew(STheatreIconButton)
								.Width(120.f)
								.Height(40.f)
								.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.GenAnimation"))
								.Label(FText::FromString("Puppet"))
								.DefaultBtnColor(FLinearColor(0.2f, 0.2f, 0.2f, 0.05f))
								.bFlat(true)
							]
							+SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f)
							[
								SNew(STheatreIconButton)
								.Width(40.f)
								.Height(40.f)
								.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Next"))
								.DefaultBtnColor(FLinearColor(0.2f, 0.2f, 0.2f, 0.05f))
								.bFlat(true)
								.OnClicked_Lambda([this]()
									{
										if (ViewportMenuSwitcher.IsValid())
											ViewportMenuSwitcher->SetActiveWidgetIndex(0);
										return FReply::Handled();
									})
							]
						]
					]
				]
				+SOverlay::Slot()
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Bottom)
				.Padding(0.f, 0.f, 0.f, 8.f)
				[
					SAssignNew(ViewportAgentChat, STheatreViewportAgentChat)
				]
		);
	}
}

FString FTheatreEditorModule::OpenFile() const
{
	IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();

	const UTheatreStageSettings* StageSettings = GetDefault<UTheatreStageSettings>();
	const FString ProjRoot = StageSettings->RootPath.Path;
	
	if (ProjRoot == TEXT("") || ProjRoot.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("No project root defined."));
		return TEXT("");
	}

	const FString ProjName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJECT"));
	const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
	const FString ShtName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_CONTAINER"));

	if (ProjName.IsEmpty() || SeqName.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("Context hasn't been set properly. Please launch via mvlShell."));
		return TEXT("");
	}

	if (ShtName != TEXT("master"))
	{
		UE_LOG(LogTemp, Error, TEXT("We can currently only use Theatre to edit master shots."));
		return TEXT("");
	}

	const FString Step = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_STEP"));
	const FString Task = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_task"));

	const FString SeqPath = FPaths::Combine(ProjRoot, ProjName, TEXT("publish"), TEXT("sequences"), SeqName);
	const FString SeqSceneFile = FString::Printf(TEXT("%s/%s_scene.usda"), *SeqPath, *SeqName);
	const FString SeqMasterFile = FString::Printf(TEXT("%s/master/%s_master.usda"), *SeqPath, *SeqName);

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	if (!PlatformFile.DirectoryExists(*SeqPath))
	{
		if (PlatformFile.CreateDirectoryTree(*SeqPath))
		{
			UE_LOG(LogTemp, Log, TEXT("Directory Structure didn't exist; created it."))
		}
	}

	if (!PlatformFile.FileExists(*SeqSceneFile))
	{
		TArray<FString> EnvOptions = UTheatreStatics::GetCategoriesForType("environments");		
		if (!EnvOptions.IsEmpty())
		{
			TArray<FString> CharOptions = UTheatreStatics::GetAssetsForType("characters");
			TSharedRef<SWindow> DialogWindow = SNew(SWindow)
			 .Title(FText::FromString(TEXT("Create New Stage")))
			 .SizingRule(ESizingRule::Autosized)
			 .SupportsMaximize(false)
			 .SupportsMinimize(false)
			 .IsTopmostWindow(true);

			TSharedRef<STheatreNewStageDialog> DialogContent =
				SNew(STheatreNewStageDialog)
				.MasterFilePath(SeqSceneFile)
				.ParentWindow(TWeakPtr<SWindow>(DialogWindow))
				.EnvOptions(EnvOptions)
				.CharOptions(CharOptions);

			DialogWindow->SetContent(DialogContent);

			FSlateApplication::Get().AddModalWindow(
				DialogWindow, FGlobalTabmanager::Get()->GetRootWindow());

			if (DialogContent->WasConfirmed())
			{
				UTheatreStatics::CreateSceneStage(SeqSceneFile,
					DialogContent->GetSelectedEnvironment(),
					DialogContent->GetSelectedCharacters());
			}
			else
			{
				UTheatreStatics::CreateSceneStage(SeqSceneFile);
			}
		}
		else
		{
			UTheatreStatics::CreateSceneStage(SeqSceneFile);
		}

		// CreateStage already calls OpenStage internally; instead set the edit layer
		TArray<FPythonArg> DupPosArgs;
		DupPosArgs.Add(FPythonArg::From(SeqSceneFile));
		DupPosArgs.Add(FPythonArg::From(SeqMasterFile));
		UTheatreStatics::TheatreExecutePythonCmd(TEXT("set_edit_target"), DupPosArgs, TMap<FString, FPythonArg>());
		// The level's default sun and sky light become the scene's USD light rig (once per scene).
		TheatreDefaultLightRig::AddToEditorScene();
		return TEXT("");
	}

	UTheatreStatics::OpenStage(SeqSceneFile);
	TArray<FPythonArg> DupPosArgs;
	DupPosArgs.Add(FPythonArg::From(SeqSceneFile));
	DupPosArgs.Add(FPythonArg::From(SeqMasterFile));
	UTheatreStatics::TheatreExecutePythonCmd(TEXT("set_edit_target"), DupPosArgs, TMap<FString, FPythonArg>());
	// The level's default sun and sky light become the scene's USD light rig (once per scene).
	TheatreDefaultLightRig::AddToEditorScene();
	
	return TEXT("");
}

void FTheatreEditorModule::OnDelete()
{
	UE_LOG(LogTemp, Warning, TEXT("ATTEMPTING A THEATRE DELETE!"));
	bool bNativeDelete = false;
	TArray<UE::FUsdPrim> SelPrims;

	if (!Outliner.IsValid())
	{
		// In case we have no outliner, just delete whatever is selected
		bNativeDelete = true;
	}
	else
	{
		SelPrims = Outliner->GetSelectedPrims();
		if (SelPrims.Num() == 0)
		{
			// In case we have no USD prims selected, just delete whatever is selected
			bNativeDelete = true;
		}
	}

	if (!bNativeDelete)
	{
		const FString StagePath = Outliner->GetStageActor()->GetUsdStage().GetRootLayer().GetRealPath();
		UE_LOG(LogTemp, Warning, TEXT("%s"), *StagePath)
			for (UE::FUsdPrim Prim : SelPrims)
			{
				const FString PrimPath = Prim.GetPrimPath().GetString();
				// Backstop for the selection filter: this legacy bridge calls delete_asset directly, past the
				// store's Request* ops, so it checks itself. Scene camera / cameras scope is never deleted by hand.
				if (TheatreSceneCamera::RefuseProtectedPrimPath(PrimPath, TEXT("delete the scene camera")))
				{
					continue;
				}
				TArray<FPythonArg> DelPosArgs;
				DelPosArgs.Add(FPythonArg::From(StagePath));
				DelPosArgs.Add(FPythonArg::From(PrimPath));

				UTheatreStatics::TheatreExecutePythonCmd(TEXT("delete_asset"), DelPosArgs, TMap<FString, FPythonArg>());
			}
	}
	else
	{
		if (!GEditor)
		{
			return;
		}

		UWorld* EditorWorld = GEditor->GetEditorWorldContext().World();
		if (!EditorWorld)
		{
			UE_LOG(LogTemp, Warning, TEXT("No editor world � can't delete selection"));
			return;
		}

		if (UEditorActorSubsystem* ActorSubsystem =
			GEditor->GetEditorSubsystem<UEditorActorSubsystem>())
		{
			// This is the default "Delete selected actors" behavior
			ActorSubsystem->DeleteSelectedActors(EditorWorld);
		}
	}
}

bool FTheatreEditorModule::CanDelete() const
{
	return true;
}

FReply FTheatreEditorModule::AddLight(FString LightType) const
{
	AUsdStageActor* UsdStage = nullptr;
	for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
	{
		UsdStage = *It;
		break;
	}

	if (!UsdStage)
	{
		UE_LOG(LogTemp, Warning, TEXT("No USD Stage Actor found in scene"));
		return FReply::Handled();
	}
	FVector Location = FVector::ZeroVector;
	for (FLevelEditorViewportClient* LevelVC : GEditor->GetLevelViewportClients())
	{
		if (LevelVC && LevelVC->IsPerspective())
		{
			FCollisionQueryParams CollisionQueryParams;

			FSceneViewFamilyContext ViewFamily(FSceneViewFamily::ConstructionValues(
				LevelVC->Viewport,
				LevelVC->GetScene(),
				LevelVC->EngineShowFlags)
				.SetRealtimeUpdate(LevelVC->IsRealtime()));
			FSceneView* View = LevelVC->CalcSceneView(&ViewFamily);
			FIntPoint Origin, Size;
			LevelVC->GetViewportDimensions(Origin, Size);
			FViewportCursorLocation Cursor(View, LevelVC, Origin.X + Size.X/2, Origin.Y + Size.Y/2);

			const UE::Positioning::FObjectPositioningTraceResult TraceResult = UE::Positioning::TraceWorldForPositionWithDefault(Cursor, *View, &CollisionQueryParams);
			Location = TraceResult.Location;

			break;
		}
	}

	UTheatreStatics::AddLightToStage(UsdStage, LightType, Location);
	return FReply::Handled();
}

TSharedRef<SDockTab> FTheatreEditorModule::SpawnTheatreTimelineTab(const FSpawnTabArgs& Args)
{
	TSharedPtr<SWidget> TheatreTimeline = FSlateWidgetRegistry::Get().Create(FTheatreTabFactory::TabId_Timeline);
	if (!TheatreTimeline.IsValid())
		return SNew(SDockTab);
	
	return SNew(SDockTab)
		.TabRole(PanelTab)
		[
			TheatreTimeline.ToSharedRef()
		];
}

TSharedRef<SDockTab> FTheatreEditorModule::SpawnPanelTab(const FSpawnTabArgs& Args, FName PanelId)
{
	TSharedPtr<SWidget> Content;
	if (PanelId == FName("TheatreToolbar"))
	{
		Content = BuildTheatreToolbar(nullptr);
	}
	else if (PanelId == FName("TheatreOutliner"))
	{
		Content = BuildTheatreOutliner(nullptr);
	}
	else if (PanelId == FName("TheatreDetails"))
	{
		Content = BuildTheatreDetailsPanel(nullptr);
	}
	else if (PanelId == FName("TheatreAssetLibrary"))
	{
		Content = BuildTheatreAssetLibrary(nullptr);
	}
	else if (PanelId == FName("TheatreAgentChat"))
	{
		Content = BuildTheatreAgentChat(nullptr);
	}

	return SNew(SDockTab)
		.TabRole(PanelTab)
		[
			Content.IsValid() ? Content.ToSharedRef() : StaticCastSharedRef<SWidget>(SNew(SBorder))
		];
}

void FTheatreEditorModule::OnEditorSelectionChanged(UObject* NewSelection)
{
	if (!GEditor || !PanelState.IsValid())
	{
		return;
	}

	// Component and asset selections broadcast on this same event, so read the actor selection
	// rather than the USelection we were handed - it is the one the panel is driven by.
	USelection* ActorSelection = GEditor->GetSelectedActors();
	if (!ActorSelection)
	{
		return;
	}

	TSet<AActor*> Actors;
	Actors.Reserve(ActorSelection->Num());
	for (FSelectionIterator It(*ActorSelection); It; ++It)
	{
		if (AActor* Actor = Cast<AActor>(*It))
		{
			Actors.Add(Actor);
		}
	}

	OnTheatreSelectionChanged(Actors);
}

void FTheatreEditorModule::OnTheatreSelectionChanged(const TSet<AActor*>& NewSelection)
{
	// Safety check
	if (!PanelState.IsValid()) return;

	if (NewSelection.Num() == 0)
	{
		PanelState->SelectedActor = nullptr;
		SelectedActor = nullptr;
		return;
	}

	// Get the first actor
	AActor* First = nullptr;
	for (AActor* A : NewSelection)
	{
		First = A;
		break;
	}
	PanelState->SelectedActor = First;
	SelectedActor = PanelState->SelectedActor;
}


#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FTheatreEditorModule, TheatreEditor)