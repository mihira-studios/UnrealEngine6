// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreEditor.h"

#include "LevelEditor.h"
#include "Interfaces/IMainFrameModule.h"
#include "Modules/ModuleManager.h"
#include "Editor/UnrealEdEngine.h"
#include "UnrealEdGlobals.h"
#include "Subsystems/EditorActorSubsystem.h"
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

#include "Actions/TheatreOpenUsdStage.h"
#include "Actions/TheatreTraverseStage.h"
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

#include "OutputLogModule.h"
#include "OutputLogCreationParams.h"
#include "Widgets/SWindow.h"

#include "ITheatreViewportService.h"
#include "ITheatreChipFactory.h"
#include "TheatreChipFactory.h"
#include "Features/IModularFeatures.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"

#include "STheatreDetailsPanel.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreIconToggleButton.h"
#include "Widgets/STheatreToggleSwitch.h"
#include "Widgets/STheatreViewportAgentChat.h"
#include "Widgets/STheatreMediaPanel.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/STheatreNewStageDialog.h"
#include "Widgets/STheatreUsdLayerStackView.h"

#define LOCTEXT_NAMESPACE "FTheatreEditorModule"

namespace
{
	static const FName LevelEditorModuleName("LevelEditor");

	// Max width of the left Outliner+Details overlay card (TheatreEditor.cpp BuildOutlinerOverlay).
	//
	// NOTE ON THE "asset-library-expanded width": in the standalone shell the Asset Library is a
	// FULL-WIDTH bottom strip (FTheatreDockPanelDesc::PanelEdge=Bottom, PanelSize is a HEIGHT), so
	// there is no horizontal asset-library width to cap the outliner against. The only established
	// width is this card's own (formerly a hard WidthOverride(340)). It is promoted here to a shared
	// constant and applied as a MAX (MaxDesiredWidth) so the card can shrink but never grow past it.
	// If a real shared asset-library width is ever introduced, point this constant at it.
	constexpr float TheatreOutlinerOverlayMaxWidth = 340.f;

	// On-screen HEIGHT of the Asset Library bottom strip (the chip-dock slice thickness / PanelSize).
	// The Outliner's height pin against this lane is now enforced launcher-side (STheatreChipDock
	// EdgeReserve), not from a plugin-side reserve - see BuildOutlinerOverlay.
	constexpr float TheatreAssetLibraryStripHeight = 260.f;

	// Single source of truth for the Asset Library chip-dock panel descriptor. Shared by the initial
	// mount (TryMountOutlinerOverlay) and the mode-driven show/hide (SetAssetLibraryChipVisible) so the
	// chip re-appears identically after being hidden. Keep in sync with nothing else - this IS the def.
	static FTheatreDockPanelDesc MakeAssetLibraryDockDesc()
	{
		FTheatreDockPanelDesc Desc;
		Desc.Id = FName("TheatreAssetLibrary");
		Desc.Label = NSLOCTEXT("Theatre", "AssetLibraryChip", "Assets");
		Desc.ChipEdge = ETheatreDockEdge::Bottom;    // chip sits on the BOTTOM edge strip, left-aligned
		Desc.ChipOrder = 10;
		Desc.ChipWidth = 90.f;
		Desc.ChipHeight = 28.f;
		Desc.PanelEdge = ETheatreDockEdge::Bottom;   // full-width bottom bar
		Desc.bDisplaceViewport = false;
		Desc.bFullSpan = true;
		Desc.bWrapInStrip = true;
		Desc.PanelSize = TheatreAssetLibraryStripHeight;  // bar HEIGHT (shared constant)
		Desc.bInitiallyOpen = true;
		return Desc;
	}

	// On-screen HEIGHT of the Timeline bottom strip. Taller than the Asset Library strip (the mockup's
	// shot-track area is ~the bottom third: header + timecode ruler + track rows + "+ New Shot" footer).
	// Tunable - eyeball against new_theatre_chrome_2.png. The Outliner pins above it automatically
	// (STheatreChipDock EdgeReserve reads this PanelSize when the Timeline is registered).
	constexpr float TheatreTimelineStripHeight = 340.f;

	// Single source of truth for the Timeline chip-dock panel descriptor. Mirrors the Asset Library
	// bottom strip - the two are mutually exclusive (opposite modes), so both being full-span bottom
	// panels is fine. Shared by SetTimelinePanelVisible so re-registration is identical each time.
	static FTheatreDockPanelDesc MakeTimelineDockDesc()
	{
		FTheatreDockPanelDesc Desc;
		Desc.Id = FName("TheatreTimeline");
		Desc.Label = NSLOCTEXT("Theatre", "TimelineChip", "Timeline");
		Desc.ChipEdge = ETheatreDockEdge::Bottom;    // chip sits on the BOTTOM edge strip
		Desc.ChipOrder = 20;                          // after the Asset Library chip (they never co-exist)
		Desc.ChipWidth = 90.f;
		Desc.ChipHeight = 28.f;
		Desc.PanelEdge = ETheatreDockEdge::Bottom;   // full-width bottom bar
		Desc.bDisplaceViewport = false;
		Desc.bFullSpan = true;
		Desc.bWrapInStrip = true;
		Desc.PanelSize = TheatreTimelineStripHeight;  // bar HEIGHT (taller than the Asset Library)
		Desc.bInitiallyOpen = true;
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

	PanelState = MakeShareable(new FTheatrePanelState());

	// Publish the chip factory so the launcher's chip dock can build chips from the studio
	// STheatreIconButton without static-linking this plugin (mirror of the viewport-service bus).
	// Registered before the panels so the very first chip-dock rebuild already finds it.
	ChipFactory = MakeShared<FTheatreChipFactory>();
	IModularFeatures::Get().RegisterModularFeature(ITheatreChipFactory::GetFeatureName(), ChipFactory.Get());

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

	// --- Outliner: floating left column (toggle chip on the bottom bar, order 10) --------------
	OutlinerOverlayWidget = BuildOutlinerOverlay();
	{
		FTheatreDockPanelDesc Desc;
		Desc.Id = FName("TheatreOutliner");
		Desc.Label = NSLOCTEXT("Theatre", "OutlinerChip", "O");
		Desc.ChipEdge = ETheatreDockEdge::Left;     // chip sits on the LEFT edge strip (above W/E/R)
		Desc.ChipOrder = 10;
		Desc.ChipWidth = 44.f;                       // compact, matching the W/E/R chips
		Desc.ChipHeight = 34.f;
		Desc.PanelEdge = ETheatreDockEdge::Left;    // left column, floating over the 3D view
		Desc.bDisplaceViewport = false;
		Desc.bWrapInStrip = false;                   // the card already paints its own rounded chrome
		Desc.PanelSize = 0.f;                         // content self-sizes (fixed-width card)
		Desc.bInitiallyOpen = true;                   // shown by default (matches the target chrome)
		ViewportService->RegisterDockPanel(Desc, OutlinerOverlayWidget.ToSharedRef());
	}

	// --- Save USD: momentary action chip on the LEFT strip, directly under the Outliner "O" chip -
	// ALWAYS visible in both Set and Shot design (like "O"); NOT gated on the mode switch. Same
	// compact 44x34 footprint as "O"/W/E/R, order 15 so it sits between "O" (10) and W (20). The
	// save is pure plugin code (this DLL links UTheatreStatics) - no reflection needed, unlike the
	// launcher side - and is lifted verbatim from the erstwhile toolbar's "Save Changes" button.
	{
		ViewportService->RegisterActionChip(
			FName("TheatreSaveStage"),
			NSLOCTEXT("Theatre", "SaveStageChip", "S"),
			nullptr,
			ETheatreDockEdge::Left,
			/*ChipOrder*/ 15,
			/*ChipWidth*/ 44.f,
			/*ChipHeight*/ 34.f,
			FSimpleDelegate::CreateLambda([]()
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
					return;
				}
				UTheatreStatics::SaveStage(UsdStage);
			}));
	}

	// --- Asset Library: full-width bottom strip (toggle chip on the bottom bar, order 30) ------
	// Built INSIDE this plugin DLL (FSlateWidgetRegistry::Create is a per-DLL singleton the
	// launcher cannot call) and handed over the bus. It displaces the viewport upward and expands
	// above the chip bar, matching the Figma filmstrip.
	AssetLibraryPanelWidget = BuildTheatreAssetLibrary(nullptr);
	{
		// Descriptor is built by the shared MakeAssetLibraryDockDesc() (see the anonymous namespace at
		// the top of this file) so the mode-driven show/hide path re-registers an IDENTICAL chip.
		ViewportService->RegisterDockPanel(MakeAssetLibraryDockDesc(), AssetLibraryPanelWidget.ToSharedRef());
	}

	// --- Timeline: built ONCE and retained, registered on demand -------------------------------------
	// Mirrors AssetLibraryPanelWidget: FSlateWidgetRegistry::Create() returns a FRESH STheatreTimeline
	// each call, so we build a single instance here and reuse it for Register/Unregister. NOT registered
	// now (Set Design is the default); it docks as the bottom strip when the mode switch enters Shot
	// Design (SetTimelinePanelVisible). STheatreTimeline subscribes to the UTheatreTimeline subsystem in
	// its Construct and refreshes reactively, so the retained instance stays current across enter/exit.
	TimelinePanelWidget = BuildTheatreTimeline(nullptr);

	// --- Set/Shot mode switch + Log button: always-on top-RIGHT viewport overlay --------------------
	// The toolbar is NOT mounted in the standalone shell, so the switch AND the debug Log toggle are
	// surfaced here as a viewport overlay so they are ALWAYS visible in BOTH modes. The wrapper FILLS
	// the viewport (AddOverlayWidget slots with no alignment) and is SelfHitTestInvisible so only the
	// controls themselves are interactive - empty regions pass the mouse through to viewport nav.
	// The Log button toggles a standalone FLOATING top-level window (ToggleLogWindow): it is a
	// programmer/debug tool (the engine output log), so it lives in its own SWindow rather than docked
	// app chrome - which also sidesteps a docked right-panel overlapping this switch.
	{
		ModeSwitchOverlayWidget = SNew(SBox)
			.Visibility(EVisibility::SelfHitTestInvisible)
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Top)
			.Padding(FMargin(0.f, 12.f, 12.f, 0.f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(FMargin(0.f, 0.f, 8.f, 0.f))   // gap before the next control
				[
					SNew(STheatreIconButton)
					.bFlat(true)
					.CornerRadius(15.f)
					.Height(30.f)
					.Width(80.f)
					.Label(FText::FromString("Layers"))
					// Non-focusable: this overlay button is a CHILD of the viewport widget, so clicking it
					// would steal Slate keyboard focus from the viewport and kill its F / P / gizmo shortcuts
					// (OnMouseEnter cannot re-arm them here - moving from a child to the 3D area never leaves
					// and re-enters the viewport widget). Keeping focus where it was preserves the shortcuts.
					.IsFocusable(false)
					.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"))
					.OnClicked_Lambda([this]() { ToggleLayerStackWindow(); return FReply::Handled(); })
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(FMargin(0.f, 0.f, 8.f, 0.f))   // gap before the switch; keeps the switch rightmost
				[
					SNew(STheatreIconButton)
					.bFlat(true)
					.CornerRadius(15.f)
					.Height(30.f)
					.Width(70.f)
					.Label(FText::FromString("Log"))
					// Non-focusable for the same reason as the "Layers" button above: it is a child of the
					// viewport widget, so a focus grab here would kill the viewport's keyboard shortcuts.
					.IsFocusable(false)
					.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"))
					.OnClicked_Lambda([this]() { ToggleLogWindow(); return FReply::Handled(); })
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					BuildModeSwitch()
				]
			];
		ViewportService->AddViewportOverlay(ModeSwitchOverlayWidget.ToSharedRef());
		UE_LOG(LogTemp, Display, TEXT("[switch] mounted mode switch + Log button overlay (top-right) into shell"));
	}

	bOutlinerOverlayMounted = true;
	UE_LOG(LogTemp, Log, TEXT("Theatre: registered Outliner + Asset Library chip-dock panels via bus."));
	return false; // done - unregister ticker
}

TSharedRef<SWidget> FTheatreEditorModule::BuildOutlinerOverlay()
{
	// Build the outliner FIRST (this creates the STheatreOutliner that the details panel binds
	// its selection-changed handler to), then the details panel, which reflects the selected
	// prim via PanelState->SelectedActor.
	TSharedPtr<SWidget> OutlinerPanel = BuildTheatreOutliner(nullptr);
	TSharedPtr<SWidget> DetailsPanelWidget = BuildTheatreDetailsPanel(nullptr);

	// The Outliner + Details rounded card, matching the target chrome's left panel: Outliner on
	// top, Details/Inspector below, in a fixed-width column. The chip dock hosts this as a floating
	// left panel (it applies edge alignment + padding, and VAlign_Fill gives the tree real vertical
	// room - and, because the Asset Library strip displaces the interior from the bottom, the card
	// is automatically SHORTENED to sit above that strip). Split ~60/40; the user can drag the
	// divider.
	//
	// Rounded floating card: a single SBorder with a FSlateRoundedBoxBrush wraps the whole column so
	// it reads as one curved panel (see new_theatre_chrome.png). The corners stay clean via inner
	// Padding >= the brush corner radius (12px): the sub-panels paint OPAQUE SQUARE backgrounds and
	// Slate clipping is rectangular only (FSlateClippingZone is a 4-corner quad - no rounded
	// scissor), so padding, not clipping, keeps the square child corners out of the rounded notches.
	// Width is CAPPED (not fixed): MaxDesiredWidth reports the cap only when it is smaller than the
	// content's desired width, so the card can shrink below TheatreOutlinerOverlayMaxWidth but never
	// grow past it. (Was a hard WidthOverride(340).) See the constant's note re: the asset-library width.
	//
	// HEIGHT: pinning the card above the bottom lane is done LAUNCHER-side, not here. The chip dock
	// mounts this panel VAlign_Fill (STheatreChipDock FloatVAlign(Left)), so a desired-size cap is
	// ignored; and any plugin-side reserve keyed on our mode state can't see the Asset Library being
	// collapsed via its OWN chip (or the Timeline). The dock now reserves the bottom lane from the
	// REGISTERED bottom panel regardless of its open state (STheatreChipDock EdgeReserve), which keeps
	// this card pinned across every Asset Library show/hide path. See report for the Shot Design /
	// Timeline case (bounded by the shell tab layout).
	return SNew(SBox)
		.MaxDesiredWidth(TheatreOutlinerOverlayMaxWidth)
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
		// Re-add the "Assets" toggle chip + its panel. AddPanel is idempotent per Id, so this is a
		// no-op if it is already registered. Reuses the panel widget built once at mount; the chip's
		// open state resets to Desc.bInitiallyOpen (true) on re-registration - see fragility notes.
		if (AssetLibraryPanelWidget.IsValid())
		{
			ViewportService->RegisterDockPanel(MakeAssetLibraryDockDesc(), AssetLibraryPanelWidget.ToSharedRef());
		}
	}
	else
	{
		// Remove the "Assets" chip (and its panel if open). The panel WIDGET is retained in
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
		// Register the retained Timeline instance as the bottom strip. AddPanel is idempotent per Id.
		if (TimelinePanelWidget.IsValid())
		{
			ViewportService->RegisterDockPanel(MakeTimelineDockDesc(), TimelinePanelWidget.ToSharedRef());
			UE_LOG(LogTemp, Display, TEXT("[timeline] docked bottom strip via bus (Shot Design)"));
		}
	}
	else
	{
		// Remove the Timeline strip. The WIDGET is retained in TimelinePanelWidget, so re-showing
		// rebinds the same (reactively-refreshing) instance.
		ViewportService->UnregisterDockPanel(FName("TheatreTimeline"));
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
		}
		OutlinerOverlayWidget.Reset();
		AssetLibraryPanelWidget.Reset();
		TimelinePanelWidget.Reset();
		ModeSwitchOverlayWidget.Reset();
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

	if (Outliner.IsValid() && OnTheatreSelectionChangedHandle.IsValid())
	{
		Outliner->OnTheatreSelectionChanged.Remove(OnTheatreSelectionChangedHandle);
		OnTheatreSelectionChangedHandle.Reset();
	}
	SelectedActor = nullptr;
	PanelState.Reset();

	if (ChipFactory.IsValid())
	{
		IModularFeatures::Get().UnregisterModularFeature(ITheatreChipFactory::GetFeatureName(), ChipFactory.Get());
		ChipFactory.Reset();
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

TSharedRef<SWidget> FTheatreEditorModule::BuildModeSwitch()
{
	// Segmented "Set Design | Shot Design" pill switch (mockup: new_theatre_chrome*.png).
	// Mapping preserves the mode transition exactly:
	//   left  (Set Design)  -> ExitShotDesign  + show Asset Library bottom strip + remove Timeline
	//   right (Shot Design) -> EnterShotDesign + hide Asset Library + dock Timeline bottom strip
	// bRightActive(false) starts on Set Design, mirroring the old bIsToggled(false).
	return SNew(STheatreToggleSwitch)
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
	.OnSwitched_Lambda([this](bool bShotDesign)
	{
		if (bShotDesign)
		{
			// Sublayer the scene_clips on the loaded stage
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
			SetAssetLibraryChipVisible(false);
			SetTimelinePanelVisible(true);
		}
		else
		{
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
			// Set Design surface: remove the Timeline bottom strip, then restore the Asset Library in
			// its place (same ordering rule - never two full-span bottom panels at once).
			SetTimelinePanelVisible(false);
			SetAssetLibraryChipVisible(true);
		}
	});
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
					.OnGetMenuContent_Lambda([this] -> TSharedRef<SWidget>
					{
						struct FLightOption {FString Type; FText Label; const FSlateBrush* Icon; };
						const TArray<FLightOption> Options =
						{
							{"Sphere", FText::FromString("Sphere Light"), FTheatreAppStyle::Get().GetBrush("Theatre.Icons.PointLight")},	
							{"Rect", FText::FromString("Rect Light"), FAppStyle::GetBrush("ClassIcon.SpotLightComponent")},	
							{"Disk", FText::FromString("Disk Light"), FAppStyle::GetBrush("ClassIcon.Light")},	
							{"Dome", FText::FromString("Dome Light"), FTheatreAppStyle::Get().GetBrush("Theatre.Icons.PointLight")},	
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
	
	// --- HELPER LAMBDA: Transaction Management ---
	// We need a flag to know if we are currently inside a drag operation
	TSharedPtr<bool> bIsDragging = MakeShareable(new bool(false));
	
	TSharedPtr<FTheatrePanelState> State = this->PanelState;
	TSharedPtr<STheatreOutliner> OutlinerPtr = this->Outliner;

	auto HandleBeginSlider = [this, bIsDragging]()
	{
		if (AActor* Actor = SelectedActor.Get())
		{
			*bIsDragging = true;
			GEditor->BeginTransaction(FText::FromString("Transform Actor"));
			Actor->Modify();
		}
	};

	auto HandleEndSlider = [bIsDragging](float)
	{
		if (*bIsDragging)
		{
			GEditor->EndTransaction();
			*bIsDragging = false;
		}
	};
	// ---------------------------------------------
	
    TSharedRef<STheatreDetailsPanel> NewDetailsPanel =
        SNew(STheatreDetailsPanel)

        // ── Actor info ────────────────────────────────────────────────────
        .ActorName(TAttribute<FText>::CreateLambda([State]() -> FText
        {
            if (State->SelectedActor.IsValid())
                return FText::FromString(State->SelectedActor->GetActorLabel());
            return FText::FromString("None");
        }))
        .Category(TAttribute<FText>::CreateLambda([State]() -> FText
        {
            if (State->SelectedActor.IsValid())
                return FText::FromString(State->SelectedActor->GetClass()->GetName());
            return FText::FromString("None");
        }))
        .HierarchyPath(TAttribute<FText>::CreateLambda([OutlinerPtr]() -> FText
        {
            if (OutlinerPtr.IsValid())
            {
                FString PrimPath = OutlinerPtr->GetSelectedPrimPath();
                if (!PrimPath.IsEmpty())
                {
                    TArray<FString> PathParts;
                    PrimPath.ParseIntoArray(PathParts, TEXT("/"), true);
                    
                    FString DisplayPath;
                    for (int32 i = 0; i < PathParts.Num(); ++i)
                    {
                        if (i > 0) DisplayPath += TEXT("\n");
                        for (int32 d = 0; d < i; ++d) DisplayPath += TEXT("  ");
                        DisplayPath += TEXT("> ") + PathParts[i];
                    }
                    return FText::FromString(DisplayPath);
                }
            }
            return FText::GetEmpty();
        }))


        // ── Location (Display + Change + Commit) ─────────────────────────────
        .LocationX(TAttribute<TOptional<float>>::CreateLambda([State]() -> TOptional<float> {
            return State->SelectedActor.IsValid() ? TOptional<float>(State->SelectedActor->GetActorLocation().X) : TOptional<float>();
        }))
        .OnLocationXChanged_Lambda([State](float NewValue) {
            if (AActor* Actor = State->SelectedActor.Get()) {
                FVector Loc = Actor->GetActorLocation(); Loc.X = NewValue; Actor->SetActorLocation(Loc);
            	GEditor->RedrawLevelEditingViewports(false);
            }
        })
        .OnLocationXCommitted_Lambda([State](float NewValue, ETextCommit::Type) {
            if (AActor* Actor = State->SelectedActor.Get()) {
                FScopedTransaction Transaction(FText::FromString("Set Location X"));
                Actor->Modify(); FVector Loc = Actor->GetActorLocation(); Loc.X = NewValue; Actor->SetActorLocation(Loc);
            }
        })

        .LocationY(TAttribute<TOptional<float>>::CreateLambda([State]() -> TOptional<float> {
            return State->SelectedActor.IsValid() ? TOptional<float>(State->SelectedActor->GetActorLocation().Y) : TOptional<float>();
        }))
        .OnLocationYChanged_Lambda([State](float NewValue) {
            if (AActor* Actor = State->SelectedActor.Get()) {
                FVector Loc = Actor->GetActorLocation(); Loc.Y = NewValue; Actor->SetActorLocation(Loc);
            	GEditor->RedrawLevelEditingViewports(false);
            }
        })
        .OnLocationYCommitted_Lambda([State](float NewValue, ETextCommit::Type) {
            if (AActor* Actor = State->SelectedActor.Get()) {
                FScopedTransaction Transaction(FText::FromString("Set Location Y"));
                Actor->Modify(); FVector Loc = Actor->GetActorLocation(); Loc.Y = NewValue; Actor->SetActorLocation(Loc);
            }
        })

        .LocationZ(TAttribute<TOptional<float>>::CreateLambda([State]() -> TOptional<float> {
            return State->SelectedActor.IsValid() ? TOptional<float>(State->SelectedActor->GetActorLocation().Z) : TOptional<float>();
        }))
        .OnLocationZChanged_Lambda([State](float NewValue) {
            if (AActor* Actor = State->SelectedActor.Get()) {
                FVector Loc = Actor->GetActorLocation(); Loc.Z = NewValue; Actor->SetActorLocation(Loc);
            	GEditor->RedrawLevelEditingViewports(false);
            }
        })
        .OnLocationZCommitted_Lambda([State](float NewValue, ETextCommit::Type) {
            if (AActor* Actor = State->SelectedActor.Get()) {
                FScopedTransaction Transaction(FText::FromString("Set Location Z"));
                Actor->Modify(); FVector Loc = Actor->GetActorLocation(); Loc.Z = NewValue; Actor->SetActorLocation(Loc);
            }
        })

        // ── Rotation (Display + Change + Commit) ─────────────────────────────
        .RotationRoll(TAttribute<TOptional<float>>::CreateLambda([State]() -> TOptional<float> {
            return State->SelectedActor.IsValid() ? TOptional<float>(State->SelectedActor->GetActorRotation().Roll) : TOptional<float>();
        }))
        .OnRotationRollChanged_Lambda([State](float NewValue) {
            if (AActor* Actor = State->SelectedActor.Get()) {
                FRotator Rot = Actor->GetActorRotation(); Rot.Roll = NewValue; Actor->SetActorRotation(Rot);
            	GEditor->RedrawLevelEditingViewports(false);
            }
        })
        .OnRotationRollCommitted_Lambda([State](float NewValue, ETextCommit::Type) {
            if (AActor* Actor = State->SelectedActor.Get()) {
                FScopedTransaction Transaction(FText::FromString("Set Roll"));
                Actor->Modify(); FRotator Rot = Actor->GetActorRotation(); Rot.Roll = NewValue; Actor->SetActorRotation(Rot);
            }
        })

        .RotationPitch(TAttribute<TOptional<float>>::CreateLambda([State]() -> TOptional<float> {
            return State->SelectedActor.IsValid() ? TOptional<float>(State->SelectedActor->GetActorRotation().Pitch) : TOptional<float>();
        }))
        .OnRotationPitchChanged_Lambda([State](float NewValue) {
            if (AActor* Actor = State->SelectedActor.Get()) {
                FRotator Rot = Actor->GetActorRotation(); Rot.Pitch = NewValue; Actor->SetActorRotation(Rot);
            	GEditor->RedrawLevelEditingViewports(false);
            }
        })
        .OnRotationPitchCommitted_Lambda([State](float NewValue, ETextCommit::Type) {
            if (AActor* Actor = State->SelectedActor.Get()) {
                FScopedTransaction Transaction(FText::FromString("Set Pitch"));
                Actor->Modify(); FRotator Rot = Actor->GetActorRotation(); Rot.Pitch = NewValue; Actor->SetActorRotation(Rot);
            }
        })

        .RotationYaw(TAttribute<TOptional<float>>::CreateLambda([State]() -> TOptional<float> {
            return State->SelectedActor.IsValid() ? TOptional<float>(State->SelectedActor->GetActorRotation().Yaw) : TOptional<float>();
        }))
        .OnRotationYawChanged_Lambda([State](float NewValue) {
            if (AActor* Actor = State->SelectedActor.Get()) {
                FRotator Rot = Actor->GetActorRotation(); Rot.Yaw = NewValue; Actor->SetActorRotation(Rot);
            	GEditor->RedrawLevelEditingViewports(false);
            }
        })
        .OnRotationYawCommitted_Lambda([State](float NewValue, ETextCommit::Type) {
            if (AActor* Actor = State->SelectedActor.Get()) {
                FScopedTransaction Transaction(FText::FromString("Set Yaw"));
                Actor->Modify(); FRotator Rot = Actor->GetActorRotation(); Rot.Yaw = NewValue; Actor->SetActorRotation(Rot);
            }
        })

        // ── Scale (Display + Change + Commit) ─────────────────────────────
        .ScaleX(TAttribute<TOptional<float>>::CreateLambda([State]() -> TOptional<float> {
            return State->SelectedActor.IsValid() ? TOptional<float>(State->SelectedActor->GetActorScale3D().X) : TOptional<float>();
        }))
        .OnScaleXChanged_Lambda([State](float NewValue) {
            if (AActor* Actor = State->SelectedActor.Get()) {
                FVector Scale = Actor->GetActorScale3D(); Scale.X = NewValue; Actor->SetActorScale3D(Scale);
            	GEditor->RedrawLevelEditingViewports(false);
            }
        })
        .OnScaleXCommitted_Lambda([State](float NewValue, ETextCommit::Type) {
            if (AActor* Actor = State->SelectedActor.Get()) {
                FScopedTransaction Transaction(FText::FromString("Set Scale X"));
                Actor->Modify(); FVector Scale = Actor->GetActorScale3D(); Scale.X = NewValue; Actor->SetActorScale3D(Scale);
            }
        })

        .ScaleY(TAttribute<TOptional<float>>::CreateLambda([State]() -> TOptional<float> {
            return State->SelectedActor.IsValid() ? TOptional<float>(State->SelectedActor->GetActorScale3D().Y) : TOptional<float>();
        }))
        .OnScaleYChanged_Lambda([State](float NewValue) {
            if (AActor* Actor = State->SelectedActor.Get()) {
                FVector Scale = Actor->GetActorScale3D(); Scale.Y = NewValue; Actor->SetActorScale3D(Scale);
            	GEditor->RedrawLevelEditingViewports(false);
            }
        })
        .OnScaleYCommitted_Lambda([State](float NewValue, ETextCommit::Type) {
            if (AActor* Actor = State->SelectedActor.Get()) {
                FScopedTransaction Transaction(FText::FromString("Set Scale Y"));
                Actor->Modify(); FVector Scale = Actor->GetActorScale3D(); Scale.Y = NewValue; Actor->SetActorScale3D(Scale);
            }
        })

        .ScaleZ(TAttribute<TOptional<float>>::CreateLambda([State]() -> TOptional<float> {
            return State->SelectedActor.IsValid() ? TOptional<float>(State->SelectedActor->GetActorScale3D().Z) : TOptional<float>();
        }))
        .OnScaleZChanged_Lambda([State](float NewValue) {
            if (AActor* Actor = State->SelectedActor.Get()) {
                FVector Scale = Actor->GetActorScale3D(); Scale.Z = NewValue; Actor->SetActorScale3D(Scale);
            	GEditor->RedrawLevelEditingViewports(false);
            }
        })
        .OnScaleZCommitted_Lambda([State](float NewValue, ETextCommit::Type) {
            if (AActor* Actor = State->SelectedActor.Get()) {
                FScopedTransaction Transaction(FText::FromString("Set Scale Z"));
                Actor->Modify(); FVector Scale = Actor->GetActorScale3D(); Scale.Z = NewValue; Actor->SetActorScale3D(Scale);
            }
        })

        // ── Transaction Events ─────────────────────────────────────────────
        .OnTransformBeginChange_Lambda(HandleBeginSlider)
        .OnTransformEndChange_Lambda(HandleEndSlider)
    	

        // ── Brightness (Placeholder) ───────────────────────────────────────
        .Brightness(TAttribute<TOptional<float>>::CreateLambda([this]() -> TOptional<float>
        {
            return TOptional<float>();
        }))

        // ── Action Buttons ─────────────────────────────────────────────────
        .OnControlClicked_Lambda([this]()
        {
            UE_LOG(LogTemp, Log, TEXT("Theatre Details: CONTROL clicked for %s"),
                SelectedActor.IsValid() ? *SelectedActor->GetActorLabel() : TEXT("None"));
        })
        .OnTrackClicked_Lambda([this]()
        {
            UE_LOG(LogTemp, Log, TEXT("Theatre Details: TRACK clicked"));
        })
        .OnRefreshClicked_Lambda([this]()
        {
            UE_LOG(LogTemp, Log, TEXT("Theatre Details: REFRESH clicked"));
        });

    DetailsPanel = NewDetailsPanel;

    if (Outliner.IsValid() && !OnTheatreSelectionChangedHandle.IsValid())
    {
        OnTheatreSelectionChangedHandle = Outliner->OnTheatreSelectionChanged.AddRaw(
            this, &FTheatreEditorModule::OnTheatreSelectionChanged);
    }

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
				+SOverlay::Slot()
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Bottom)
				.Padding(8.f)
				[
					SAssignNew(MediaPanel, STheatreMediaPanel)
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

		if (!DialogContent->WasConfirmed())
			return TEXT("");

		UTheatreStatics::CreateSceneStage(
			SeqSceneFile,
			DialogContent->GetSelectedEnvironment(),
			DialogContent->GetSelectedCharacters());

		// CreateStage already calls OpenStage internally; instead set the edit layer
		TArray<FPythonArg> DupPosArgs;
		DupPosArgs.Add(FPythonArg::From(SeqSceneFile));
		DupPosArgs.Add(FPythonArg::From(SeqMasterFile));
		UTheatreStatics::TheatreExecutePythonCmd(TEXT("set_edit_target"), DupPosArgs, TMap<FString, FPythonArg>());
		return TEXT("");
	}

	UTheatreStatics::OpenStage(SeqSceneFile);
	TArray<FPythonArg> DupPosArgs;
	DupPosArgs.Add(FPythonArg::From(SeqSceneFile));
	DupPosArgs.Add(FPythonArg::From(SeqMasterFile));
	UTheatreStatics::TheatreExecutePythonCmd(TEXT("set_edit_target"), DupPosArgs, TMap<FString, FPythonArg>());
	
	return TEXT("");
}

void FTheatreEditorModule::OnDuplicate()
{
	UE_LOG(LogTemp, Warning, TEXT("ATTEMPTING A THEATRE DUPLICATE!"));
	bool bNativeDuplicate = false;
	TArray<UE::FUsdPrim> SelPrims;
	
	if (!Outliner.IsValid())
	{
		// In case we have no outliner, just duplicate whatever is selected
		bNativeDuplicate = true;
	}
	else
	{
		SelPrims = Outliner->GetSelectedPrims();
		if (SelPrims.Num() == 0)
		{
			// In case we have no USD prims selected, just duplicate whatever is selected
			bNativeDuplicate = true;
		}
	}

	if (!bNativeDuplicate)
	{
		const FString StagePath = Outliner->GetStageActor()->GetUsdStage().GetRootLayer().GetRealPath();
		for (UE::FUsdPrim Prim : SelPrims)
		{
			const FString PrimPath = Prim.GetPrimPath().GetString();
			TArray<FPythonArg> DupPosArgs;
			DupPosArgs.Add(FPythonArg::From(StagePath));
			DupPosArgs.Add(FPythonArg::From(PrimPath));

			UTheatreStatics::TheatreExecutePythonCmd(TEXT("duplicate_asset"), DupPosArgs, TMap<FString, FPythonArg>());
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
			UE_LOG(LogTemp, Warning, TEXT("No editor world � can't duplicate selection"));
			return;
		}

		if (UUnrealEdEngine* UnrealEd = Cast<UUnrealEdEngine>(GEditor))
		{
			FScopedTransaction Transaction(NSLOCTEXT("Theatre", "DuplicateActors", "Duplicate Actors"));
			UnrealEd->DuplicateSelectedActors(EditorWorld);
		}
	}
}

bool FTheatreEditorModule::CanDuplicate() const
{
	return true;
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

void FTheatreEditorModule::OnTheatreSelectionChanged(const TSet<AActor*>& NewSelection)
{
	// Safety check
	if (!PanelState.IsValid()) return;

	if (NewSelection.Num() == 0)
	{
		PanelState->SelectedActor = nullptr;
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