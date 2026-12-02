// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Framework/Docking/TabManager.h"
#include "Modules/ModuleManager.h"
#include "TimerManager.h"

#include "Widgets/Layout/SSeparator.h"

#include "Blocking/TheatreBlockingMode.h"

class ILevelEditor;
class ITheatreAppCloseGuard;
class ITheatreChipFactory;
class STableViewBase;
class STheatreUsdStageTreeView;
class STheatreOutliner;
class STheatreDetailsPanel;
class STheatreViewportAgentChat;
class SWidgetSwitcher;
class SMenuAnchor;

class FTabManager;
class FStack;
class SDockTab;
class FTheatreDetailsContext;

struct FTheatrePanelState : public TSharedFromThis<FTheatrePanelState>
{
	TWeakObjectPtr<AActor> SelectedActor;
};

class FTheatreEditorModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	void HandleModuleChanged(FName ModuleName, EModuleChangeReason Reason);
	void TryRegisterTheatreHooks();

	/** Fired once the main editor frame is fully created; auto-opens the scene stage. */
	void OnMainFrameLoaded(TSharedPtr<SWindow> InRootWindow, bool bIsRunningStartupDialog);

	/**
	 * Ticker callback (standalone shell): waits until the shell's root window exists, then
	 * runs OpenFile() once. Returns true to keep polling, false when done. Replaces the
	 * OnMainFrameCreationFinished hook, which never fires without a MainFrame.
	 */
	bool TryAutoOpenScene(float DeltaTime);

	/**
	 * Ticker callback (standalone shell): waits until the launcher's viewport-handle bus
	 * (ITheatreViewportService) is available, then registers the Outliner (left column) and Asset
	 * Library (bottom strip) as chip-dock panels through the bus - each gets a toggle chip on the
	 * bottom bar. Returns true to keep polling, false once registered or when there is no bus (e.g.
	 * loaded outside Theatre.exe) so we stop trying.
	 */
	bool TryMountOutlinerOverlay(float DeltaTime);

	/** Build the Outliner + Details rounded card hosted by the chip dock's left panel. */
	TSharedRef<SWidget> BuildOutlinerOverlay();

	/**
	 * Mount the Timeline's Media Panel (playback controls) as a STANDALONE viewport overlay pinned to
	 * the bottom-left, rather than as a child of STheatreTimeline.
	 *
	 * It used to be STheatreTimeline's MediaControls named slot, which meant collapsing the Timeline
	 * drawer unmounted the playback controls along with it. As a sibling overlay it stays on screen
	 * and simply re-anchors: its bottom offset is a BOUND attribute reading
	 * ITheatreViewportService::GetDockPanelEdgeExtent("TheatreTimeline") each layout pass, so it rides
	 * directly above the Timeline when the drawer is open and drops to sit above the collapsed drawer
	 * tab when it is not - shifting down by exactly the drawer's rendered height, with no hard-coded
	 * launcher layout constants on this side.
	 *
	 * Visibility follows bTimelinePanelRegistered, so the controls appear only in Shot Design (the
	 * same modes the Timeline itself is registered for) - matching the previous behaviour.
	 */
	void MountMediaPanelOverlay();

	/**
	 * Mount the agent chat pill (STheatreViewportAgentChat) as a bottom-CENTRE viewport overlay.
	 *
	 * Shares the Media Panel's baseline: the bottom offset is a bound attribute reading
	 * ITheatreViewportService::GetDockEdgeChromeExtent(Bottom) each layout pass, so the pill rides one
	 * chrome gap above whichever drawer is registered (Asset Library / Timeline) and drops onto the
	 * collapsed drawer tab when neither is open - i.e. it sits BESIDE the bottom-left media row rather
	 * than above it.
	 *
	 * Mounted once for the session, but visible in SET DESIGN only - the mode can flip repeatedly, so
	 * the overlay stays mounted and its visibility is bound to bIsShotDesignMode rather than being
	 * mounted and unmounted. The pill's transcript panel expands upward only when there is something
	 * to show (STheatreViewportAgentChat starts with ChatBox collapsed).
	 *
	 * The wrapper owns the pill's WIDTH because the widget's own sizing is a no-op in this shell: it
	 * derives its 64%-of-viewport margins from GEditor->GetActiveViewport(), which resolves through the
	 * SLevelEditor singleton the standalone shell never creates, so it always reads null there.
	 */
	void MountAgentChatOverlay();

	/**
	 * The agent pill's geometry, as one place so its width and its position can never disagree about
	 * where its edges are.
	 *
	 * OpenWidth is the target when fully open; the other two apply the open/close animation's progress
	 * to it. The pill is centred at both ends, so travelling between those two centred positions is
	 * what walks the circle over to the open pill's left edge before it grows.
	 */
	float GetAgentChatPillOpenWidth() const;
	float GetAgentChatPillWidth() const;
	float GetAgentChatPillLeftOffset() const;

	/**
	 * Swap the global GWarn for FTheatreFeedbackContext, so slow-task progress uses Theatre chrome.
	 * Idempotent.
	 *
	 * Called from TryMountOutlinerOverlay rather than StartupModule: this module loads at
	 * PostEngineInit, i.e. inside GEngineLoop.Init(), whereas the launcher registers the
	 * viewport-service bus later in FTheatreMainWindow::Initialize(). Gating on that bus in
	 * StartupModule is therefore always false, and the swap silently never happens.
	 */
	void InstallTheatreFeedbackContext();

	/**
	 * Build the standalone "Set Design | Shot Design" mode switch (STheatreToggleSwitch + its
	 * OnSwitched mode-transition logic: EnterShotDesign/ExitShotDesign, the TheatreTimeline tab, and
	 * SetAssetLibraryChipVisible). Single definition, used BOTH by BuildTheatreToolbar (the tab path)
	 * and by the standalone shell, which mounts it as a top-right viewport overlay (see
	 * TryMountOutlinerOverlay). Each call returns a NEW widget instance (Slate widgets have one parent).
	 */
	TSharedRef<SWidget> BuildModeSwitch();

	/**
	 * Show/hide the Asset Library "Assets" toggle chip in the standalone shell's chip dock, driven by
	 * the Set/Shot design mode (shown in Set Design, hidden in Shot Design).
	 *
	 * The chip is OWNED BY THE LAUNCHER's chip dock (STheatreChipDock), not this plugin, so it cannot
	 * be collapsed with EVisibility from here. The only in-scope lever is the ITheatreViewportService
	 * bus: hide == UnregisterDockPanel, show == RegisterDockPanel (with the retained panel widget and
	 * the shared MakeAssetLibraryDockDesc()). No-op when no chip dock is present (e.g. loaded outside
	 * Theatre.exe).
	 *
	 * Because unregistering discards the launcher-side open flag, the hide path SNAPSHOTS the drawer's
	 * open/collapsed state into bAssetLibraryPanelOpen first and the show path feeds it back in - so a
	 * drawer the user collapsed does not silently re-open on the next mode switch.
	 */
	void SetAssetLibraryChipVisible(bool bVisible);

	/**
	 * Dock/undock the Timeline as the full-width bottom strip in the standalone shell, driven by the
	 * Set/Shot design mode (docked in Shot Design, removed in Set Design). Mirrors
	 * SetAssetLibraryChipVisible via the ITheatreViewportService bus (Register/UnregisterDockPanel with
	 * the retained TimelinePanelWidget and the shared MakeTimelineDockDesc()). Replaces the old floating
	 * nomad-tab path. No-op when no chip dock is present (e.g. loaded outside Theatre.exe).
	 *
	 * Preserves the drawer's open/collapsed state across mode switches via bTimelinePanelOpen, exactly
	 * as SetAssetLibraryChipVisible does.
	 */
	void SetTimelinePanelVisible(bool bVisible);

	/**
	 * Toggle a standalone FLOATING top-level window hosting the engine output-log widget (a
	 * programmer/debug tool that captures all GLog output live). Opens the window if closed, destroys
	 * it if open. Driven by the toolbar Settings dropdown, so it is available in both modes.
	 */
	void ToggleLogWindow();

	/**
	 * Toggle a standalone FLOATING top-level window hosting the USD layer-stack viewer
	 * (STheatreUsdLayerStackView) - a programmer/debug tool that visualizes the current UsdStage's
	 * root layer and everything sublayered into it, live. Opens the window if closed, destroys it if
	 * open. Driven by the toolbar Settings dropdown, so it is available in both modes.
	 */
	void ToggleLayerStackWindow();

	/**
	 * Turn the ENGINE's package autosave off (UEditorLoadingSavingSettings::bAutoSaveEnable), so it
	 * cannot compete with Theatre's own autosave below. Shell only - see the definition.
	 */
	void DisableEnginePackageAutoSave();

	/**
	 * Theatre's autosave scheduler: tracks the interval, opens the warning countdown, and at zero
	 * invokes the SAME save the toolbar button does (UTheatreStatics::SaveStage, which resolves the
	 * layer to write on the Python side). Ticker callback, always returns true (it lives for the
	 * session); no-ops when there is no stage.
	 */
	bool TickAutoSave(float DeltaTime);

	/** Run the pending autosave right now and show the confirmation. Shared by the tick and "Save Now". */
	void PerformAutoSave();

	/** The stage actor an autosave would write, or null. Cached, because the tick runs continuously. */
	class AUsdStageActor* ResolveStageActorForAutoSave();

	/**
	 * Whether it is a good moment to save. SaveStage dispatches Python on the game thread, so it must
	 * not land mid-drag or over an open menu - those block regardless. bRequireIdle adds the quiet-period
	 * test on top, which is wanted when OPENING a countdown and not when finishing one (mouse movement
	 * counts as interaction, so requiring it at the end would stall the save while the user reached for
	 * the card's own buttons).
	 */
	bool IsSafeToAutoSave(bool bRequireIdle) const;

	/** Mount the autosave countdown card as a viewport overlay (shell only). Session-lived. */
	void MountAutoSaveToastOverlay();

	/**
	 * Mount the STheatreToast host as a viewport overlay (shell only). Session-lived.
	 *
	 * The toasts themselves are raised from wherever the work happens (the camera/VCam takes' recording
	 * countdown, the camera console's refusals) through STheatreToast's static API, which has no panel
	 * of its own - so the container they stack into is mounted here, with the rest of the shell's
	 * viewport chrome, rather than improvised on first use.
	 */
	void MountToastOverlay();

	/**
	 * True while the layer an autosave would write has unsaved edits. Refreshed by TickAutoSave and
	 * read by the toolbar's Save button, which shows a dot while it is set - so the badge costs no USD
	 * work of its own, and the badge and the scheduler can never disagree about what "dirty" means.
	 */
	bool bStageDirty = false;

	/**
	 * FPlatformTime::Seconds() stamp the autosave interval is measured from - reset on every save, and
	 * whenever one comes due but is skipped. 0 until the first tick stamps it.
	 *
	 * A wall-clock stamp rather than an accumulator fed by the ticker's DeltaTime: FTSTicker hands the
	 * delegate the ENGINE FRAME delta, not the element's own delay (Ticker.cpp: Element->Fire(DeltaTime)),
	 * so accumulating that would advance ~16ms per 5s tick and the interval would never be reached.
	 */
	double LastAutoSaveTime = 0.0;

	/**
	 * FPlatformTime::Seconds() the running countdown ends at, or 0 when none is running - which is also
	 * what the toast's visibility is driven from. Non-zero means a save is committed to happen: the
	 * only ways out are the card's Skip button and disabling autosave.
	 */
	double AutoSaveCountdownEndTime = 0.0;

	/** FPlatformTime::Seconds() the "Stage saved" confirmation stops being shown, or 0 when not shown. */
	double AutoSaveToastExpiryTime = 0.0;

	/** Stage actor cache for the tick - re-resolved whenever it goes stale (stage closed/reopened). */
	TWeakObjectPtr<class AUsdStageActor> CachedAutoSaveStageActor;

	/**
	 * Held so ShutdownModule can remove it. TickAutoSave never retires itself (unlike the two mount
	 * tickers, which return false once done), so leaving it registered would call into a raw `this`
	 * after the module is gone.
	 */
	FTSTicker::FDelegateHandle AutoSaveTickerHandle;

	/** Autosave countdown card, mounted over the viewport for the session; hidden when idle. */
	TSharedPtr<SWidget> AutoSaveToastOverlayWidget;

	/** Toast host; see MountToastOverlay. Lives for the session, both modes. */
	TSharedPtr<SWidget> ToastOverlayWidget;

	/**
	 * Plugin-side chip factory (builds chip buttons from the studio STheatreIconButton), registered
	 * as an IModularFeature so the launcher's chip dock can build chips without static-linking this
	 * plugin. Lives for the whole session.
	 */
	TSharedPtr<ITheatreChipFactory> ChipFactory;

	/** Asked by the launcher before the app closes: offers to apply or discard unapplied scene edits. */
	TSharedPtr<ITheatreAppCloseGuard> SceneDraftCloseGuard;

	/** Asked by the launcher before the app closes, after SceneDraftCloseGuard: offers to save unsaved stage edits. */
	TSharedPtr<ITheatreAppCloseGuard> UnsavedStageCloseGuard;

	/**
	 * The engine "Cmd" console executor, which this shell has to register itself: UnrealEd registers it
	 * from FUnrealEdMisc::OnInit via EditorInit(), and the Theatre launcher deliberately skips
	 * EditorInit. Null when something else already provided one (i.e. inside the stock editor), and we
	 * only unregister what we created.
	 */
	TUniquePtr<class FConsoleCommandExecutor> ConsoleCmdExecutor;

	/**
	 * Theatre-styled slow-task progress dialog, installed by swapping the global GWarn in StartupModule
	 * and restored in ShutdownModule. Only created inside the Theatre shell. PreviousFeedbackContext is
	 * whatever GWarn pointed at before us (normally UnrealEd's FFeedbackContextEditor); it is NOT owned.
	 */
	TUniquePtr<class FTheatreFeedbackContext> TheatreFeedbackContext;
	FFeedbackContext* PreviousFeedbackContext = nullptr;

	/** Panel content widgets kept so we can unregister them from the chip dock on shutdown. */
	TSharedPtr<SWidget> OutlinerOverlayWidget;
	TSharedPtr<SWidget> AssetLibraryPanelWidget;
	/** Timeline strip, built once at mount and registered/unregistered on Shot/Set mode switch. */
	TSharedPtr<SWidget> TimelinePanelWidget;

	/** UTheatreTimeline shot load/unload: refit the Timeline drawer to the shot or scene view. */
	FDelegateHandle TimelineShotLoadedHandle;
	FDelegateHandle TimelineShotUnloadedHandle;
	/** Standalone floating debug-log window (engine output log); toggled by the Log button, both modes. */
	TSharedPtr<class SWindow> LogWindow;
	/** Standalone floating USD layer-stack viewer window; toggled by the Layers button, both modes. */
	TSharedPtr<class SWindow> LayerStackWindow;
	/** Mode-switch overlay widget added via AddViewportOverlay; removed on teardown (shell only). */
	TSharedPtr<SWidget> ModeSwitchOverlayWidget;
	/** Media Panel (playback controls) overlay; see MountMediaPanelOverlay. Lives for the session. */
	TSharedPtr<SWidget> MediaPanelOverlayWidget;
	/** Top-centre viewport toolbar overlay (STheatreViewportToolbar). Lives for the session. */
	TSharedPtr<SWidget> ViewportToolbarOverlayWidget;
	/** Agent chat pill overlay; see MountAgentChatOverlay. Lives for the session, both modes. */
	TSharedPtr<SWidget> AgentChatOverlayWidget;
	/**
	 * Whether the Timeline dock panel is currently REGISTERED (i.e. we are in Shot Design). Distinct
	 * from bTimelinePanelOpen, which is whether that registered drawer is expanded. Drives the Media
	 * Panel overlay's visibility, since that overlay outlives the panel it sits above.
	 */
	bool bTimelinePanelRegistered = false;

	/**
	 * Camera Console viewfinder redesign: hides the Outliner, whichever of Timeline/Asset Library is
	 * currently registered, and the Media Panel overlay while the Camera Console's full-viewport
	 * overlay is open (FTheatreCameraConsoleModule::IsConsoleOverlayOpen), restoring each to its
	 * exact prior open/closed state on close. Polled (TickConsoleVisibilityCoordination) rather than
	 * delegate-driven for the same reason WatchForConsoleClose polls in TheatreCameraConsoleModule:
	 * there is no open/closed CHANGE delegate for the blocking-overlay slot.
	 */
	bool bConsoleHideActive = false; // edge-detects IsConsoleOverlayOpen() so the snapshot/restore below only fires once per transition
	/** Outliner + bottom dock ("TheatreTimeline"/"TheatreAssetLibrary", per bTimelinePanelRegistered) open state captured
	 *  when the console opened; shared with the Blocking mode (FTheatreShellPanelSnapshot, doc 66 section 9A.2). */
	FTheatreShellPanelSnapshot ConsolePanelSnapshot;

	/**
	 * The Blocking mode shell (doc 74 / 66 section 9A, build plan C4). Entered from the viewport toolbar's Blocking
	 * button or `Theatre.Blocking.Enter`, left with Close / Esc. Camera and Blocking are mutually exclusive:
	 * TickConsoleVisibilityCoordination (the shell-mode coordinator) hands the tick to it and ends it the moment the
	 * Camera Console opens. Created in StartupModule, destroyed (which exits it) in ShutdownModule.
	 */
	TUniquePtr<FTheatreBlockingMode> BlockingMode;
	bool TickConsoleVisibilityCoordination(float DeltaTime);
	/** Removed explicitly in ShutdownModule -- CreateRaw binds a raw `this`, and this ticker runs for
	 *  the whole session (never self-unregisters), unlike TryMountOutlinerOverlay. */
	FTSTicker::FDelegateHandle ConsoleVisibilityTickerHandle;

	/**
	 * Shot Design scene view (scene_clips playback, no shot open) is a watch-the-sequence surface: game view on,
	 * Outliner card AND its restore chip hidden. Opening a shot or going back to Set Design reverses it (game view
	 * forced off, Outliner back to the open/closed state it had before). Derived from bIsShotDesignMode + "no current
	 * shot" and applied on EDGES from TickConsoleVisibilityCoordination, so it catches every path in and out (mode
	 * switch, shot open, the timeline's Scene button) without flickering through the intermediate states the mode
	 * switch passes on its way (Set Design runs ExitToSceneView -> EnterSceneMode before clearing the mode flag).
	 * Edges only: a G / O press inside a mode is the user's and is never fought.
	 */
	bool bSceneViewChromeActive = false;
	bool bOutlinerWasOpenBeforeSceneView = true;
	bool IsInShotDesignSceneView() const;
	void UpdateSceneViewChrome(class ITheatreViewportService* ViewportService);

	/**
	 * True while the Set/Shot switch is on SHOT DESIGN. Set by BuildModeSwitch's OnSwitched, which is the
	 * single place the mode changes.
	 *
	 * Distinct from bTimelinePanelRegistered (which is about panel registration and merely correlates):
	 * this is the authority for MODE-GATED OPERATIONS - currently Delete, which is Set Design only
	 * because removing an asset is a master-layer edit, not a per-shot override.
	 */
	bool bIsShotDesignMode = false;
	bool bOutlinerOverlayMounted = false;
	int32 OutlinerOverlayPollFrames = 0;
	/**
	 * Frames TryAutoOpenScene has spent waiting for the viewport-service bus before giving up and
	 * loading the stage anyway. Exists so the first (heaviest) stage load waits for the Theatre
	 * progress dialog to be installed, without hanging forever outside the Theatre shell.
	 */
	int32 AutoOpenBusPollFrames = 0;

	/**
	 * Remembered open/collapsed state of each bottom drawer ACROSS mode switches.
	 *
	 * The Set/Shot switch collapses a drawer by UNREGISTERING its dock panel, which discards the
	 * launcher-side open flag entirely; re-registering would otherwise restore the descriptor's
	 * hard-coded bInitiallyOpen and silently re-open a panel the user had deliberately hidden.
	 * Set*Visible(false) snapshots the live state here before unregistering, and Set*Visible(true)
	 * feeds it back in as bInitiallyOpen.
	 *
	 * The Asset Library starts COLLAPSED (its drawer tab showing) so the shell opens on an unobstructed
	 * viewport; the Timeline still starts open on first entry into Shot Design, where the tracks are the
	 * point of the mode.
	 */
	bool bAssetLibraryPanelOpen = false;
	bool bTimelinePanelOpen = true;

	/** Track the delegate registration so we can clean up on shutdown */
	FDelegateHandle ModulesChangedHandle;
	FDelegateHandle PanelDrawerSummonHandle;
	FDelegateHandle MainFrameCreationFinishedHandle;
	bool bTheatreAssetLibraryDelegateBound = false;
	bool bTheatreTimelineDelegateBound = false;
	bool bTheatreToolbarDelegateBound = false;
	bool bTheatreOutlinerDelegateBound = false;
	bool bTheatreStatusbarDelegateBound = false;
	bool bTheatreDetailsDelegateBound = false;
	bool bTimelineTabSpawnerRegistered = false;
	bool bViewportModified = false;
	TSharedPtr<STheatreOutliner> Outliner;
	TSharedPtr<class STheatreTimeline> Timeline;
	TSharedPtr<FTheatrePanelState> PanelState;
	TSharedRef<SDockTab> SpawnTheatreTimelineTab(const FSpawnTabArgs& Args);

	// Standalone-shell tab spawner: builds one Theatre panel (toolbar/outliner/details/
	// asset-library/agent-chat) by id, wrapped in an SDockTab. Registered on the GLOBAL
	// tab manager in StartupModule so the Theatre.exe shell layout can dock the panels
	// directly, with no Level Editor / MainFrame seam.
	TSharedRef<SDockTab> SpawnPanelTab(const FSpawnTabArgs& Args, FName PanelId);
	
	// ------------------------------------------------------------------
	// Details Panel state
	//
	// SelectedActor  – the single actor currently shown in the panel.
	//                  Weak so we never keep a dead actor alive.
	//                  Updated by OnEditorSelectionChanged.
	//
	// DetailsPanel   – weak pointer so the tab system owns the lifetime;
	//                  we just need to be able to call into it if needed.
	//                  TAttribute lambdas capture SelectedActor by pointer
	//                  to this member — safe because both live on the module.
	// ------------------------------------------------------------------
	TWeakObjectPtr<AActor>          SelectedActor;
	TWeakPtr<STheatreDetailsPanel>  DetailsPanel;

	// Follows the USD outliner's prim selection and resolves it into something the details panel
	// can read. Created on first panel build.
	TSharedPtr<FTheatreDetailsContext> DetailsContext;

	// Handle for USelection::SelectionChangedEvent so we can remove it on shutdown
	FDelegateHandle OnEditorSelectionChangedHandle;

	// Called whenever the editor's selection changes, from any source (viewport click,
	// Theatre outliner, level outliner). Reads GEditor's actor selection and applies it.
	void OnEditorSelectionChanged(UObject* NewSelection);

	// Points the panel at a new selection. NewSelection empty clears the panel.
	void OnTheatreSelectionChanged(const TSet<AActor*>& NewSelection);

public:
	/** Build the main Theatre Panel */
	TSharedRef<SWidget> BuildTheatreAssetLibrary(const TSharedPtr<ILevelEditor>& LevelEditor);
	TSharedRef<SWidget> BuildTheatreAgentChat(const TSharedPtr<ILevelEditor>& LevelEditor);
	TSharedRef<SWidget> BuildTheatreTimeline(const TSharedPtr<ILevelEditor>& LevelEditor);
	TSharedPtr<SWidget> BuildTheatreToolbar(const TSharedPtr<ILevelEditor>& LevelEditor);
	TSharedPtr<SWidget> BuildTheatreOutliner(const TSharedPtr<ILevelEditor>& LevelEditor);
	TSharedPtr<SWidget> BuildTheatreStatusbar(const TSharedRef<ILevelEditor>& LevelEditor);
	TSharedPtr<SWidget> BuildTheatreDetailsPanel(const TSharedPtr<ILevelEditor>& LevelEditor);
	void BuildTheatreViewport(const TSharedRef<ILevelEditor>& LevelEditor);
	
	TSharedPtr<STheatreOutliner> GetOutliner() const { return Outliner; }

	// Fixed width of the left Outliner overlay card (BuildOutlinerOverlay); the Timeline's
	// media panel matches it so the two left-edge panels align.
	static constexpr float TheatreOutlinerOverlayWidth = 378.f;

private:
	// Overrides for the In-Editor commands

	void OnDelete();
	bool CanDelete() const;
	
	bool bTheatreDrawerRegistered = false;
	bool bTheatreAgentChatDrawerRegistered = false;

	TSharedPtr<SWidget> CachedTheatrePanelContent;

	FReply AddLight(FString LightType) const;

	// One spawner to spawn them all
	static const FName MVLAnyTabId;
	static const FName TabId_HelloWorld;
	
	static const FName TheatreAssetLibraryDrawerId;
	static const FName TheatreAgentChatDrawerId;

	FTimerHandle TheatreDrawerTimerHandle;
	FTimerHandle TheatreAgentChatDrawerTimerHandle;

	FString OpenFile() const;
	TSharedPtr<SWidgetSwitcher> ViewportMenuSwitcher;
	TSharedPtr<STheatreViewportAgentChat> ViewportAgentChat;
	TSharedPtr<SMenuAnchor> LightMenuAnchor;
};
