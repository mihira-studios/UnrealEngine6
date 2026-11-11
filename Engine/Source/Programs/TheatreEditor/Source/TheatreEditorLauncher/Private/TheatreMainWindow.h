// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "TheatreSelectionBridge.h"

class SWindow;
class FTheatreViewportClient;
class FTheatreViewportService;
class STheatreViewport;
class FTheatreVCamViewportSystem;
class STheatreChipDock;
class FTheatrePipController;

/**
 * Owns Theatre's single top-level SWindow and its viewport-only content.
 *
 * The shell is deliberately chrome-free: the window content is JUST the STheatreViewport
 * filling the whole window (no FTabManager, no docked panels, no toolbar). Panels are hosted
 * as floating overlays on the viewport instead - the Theatre plugin mounts them through the
 * viewport-handle bus (ITheatreViewportService), which this window implements and registers.
 * Closing the window requests engine exit, once the plugin's close guards allow it.
 */
class FTheatreMainWindow
{
public:
	static FTheatreMainWindow& Get();

	/** Creates and shows the main window. Call after GEngineLoop.Init(). */
	void Initialize();

	/** Tears down window + bus state. Call after the tick loop exits. */
	void Shutdown();

	/** The viewport client, or null if the viewport is not currently built. */
	TSharedPtr<FTheatreViewportClient> GetViewportClient() const;

private:
	FTheatreMainWindow() = default;

	TSharedRef<SWindow> CreateRootWindow();
	/** Root window close request: closes only when every ITheatreAppCloseGuard lets it. */
	void OnCloseRequested(const TSharedRef<SWindow>& Window);
	void OnWindowClosed(const TSharedRef<SWindow>& Window);

	TSharedPtr<SWindow> RootWindow;
	TSharedPtr<STheatreViewport> Viewport;

	/**
	 * The reusable edge-docked chip framework. It becomes the window content, wraps the viewport,
	 * reserves a thin strip on each used edge for chips, and hosts panels that expand only into the
	 * interior (so a panel can never cover a chip strip). The plugin registers the Outliner/Asset
	 * Library/Timeline panels on it through the bus; the launcher no longer registers any chips of
	 * its own (the former W/E/R gizmo-mode chips lived on the now-unused Left strip - gizmo mode is
	 * still switchable via the W/E/R keys, which SEditorViewport binds independently of any chip).
	 */
	TSharedPtr<STheatreChipDock> ChipDock;

	/** Launcher-side viewport-handle bus, registered with IModularFeatures for the plugin. */
	TSharedPtr<FTheatreViewportService> ViewportService;

	/**
	 * Camera picture-in-picture: a second inset viewport that previews the selected camera and closes
	 * when no camera is selected. Owned here; created after the viewport exists and torn down first on
	 * Shutdown. Unique-ptr to a forward-declared type - the dtor is instantiated in the .cpp.
	 */
	TUniquePtr<FTheatrePipController> PipController;

	/**
	 * Binds an element selection set to GEditor's global actor/component selections and drives
	 * the render-proxy selection push. Without it, selection (and the selection outline) is
	 * dead in the standalone shell - see FTheatreSelectionBridge. Set up BEFORE the plugin
	 * loads so its outliner reconciliation works from the first pick.
	 */
	FTheatreSelectionBridge SelectionBridge;

	/**
	 * Supplies VCam with this shell's viewport, in place of VCam's Level-Editor-only implementation.
	 * Registered after the viewport exists and unregistered first on Shutdown - see
	 * FTheatreVCamViewportSystem.
	 */
	TSharedPtr<FTheatreVCamViewportSystem> VCamViewportSystem;
};
