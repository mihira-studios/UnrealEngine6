// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class SWidget;
class STheatreViewport;
class STheatreChipDock;
class FTheatreViewportClient;
class UObject;

/**
 * Owns the camera picture-in-picture inset.
 *
 * On camera selection, mounts a small SECOND viewport (not a SceneCapture - a real STheatreViewport,
 * so the inset renders the editor world with the same Lumen and the same pilot/DoF path as the main
 * view) pilot-locked to the selected camera, floated over the main viewport as a display-only overlay.
 * It closes when no camera is selected.
 *
 * State model: the inset tracks the SELECTION; the main view separately LATCHES a piloted camera (via
 * the P hotkey). The two are reconciled through one Reconcile() driven by both the editor selection
 * change event and the main client's OnPilotActorChanged. Key rule: if the selected camera IS the one
 * the main view is already piloting, the inset is suppressed - the main view already shows that exact
 * frame, so a PIP would only pay for a second, identical scene render.
 *
 * Also suppressed while ULevelEditorViewportSettings::bPreviewSelectedCameras is false - which the Camera
 * Console forces while it is open (lead ruling 2026-09-28: PIPs everywhere except with the console open).
 *
 * Owned by FTheatreMainWindow; Initialize after the viewport exists, Shutdown before it is torn down.
 */
class FTheatrePipController
{
public:
	/**
	 * Subscribe to selection + pilot-change and reconcile once. InMainClient is the primary view.
	 * InChipDock is used only to keep the inset clear of whatever the bottom edge is showing (see
	 * MountPip); held weakly, and the inset falls back to a plain corner margin without it.
	 */
	void Initialize(const TSharedRef<STheatreViewport>& InMainViewport,
		const TSharedRef<FTheatreViewportClient>& InMainClient,
		const TSharedPtr<STheatreChipDock>& InChipDock);

	/** Unsubscribe and tear down any mounted inset. Safe to call more than once. */
	void Shutdown();

private:
	/** Editor selection changed (USelection::SelectionChangedEvent signature). */
	void OnSelectionChanged(UObject* SelectionObject);

	/** Decide whether an inset should be shown, for which camera, and mount/retarget/tear down to match. */
	void Reconcile();

	/** Build + mount the inset viewport pilot-locked to CameraActor. */
	void MountPip(AActor* CameraActor);

	/** Remove + destroy the inset (stops its second scene render). */
	void TearDownPip();

	TWeakPtr<STheatreViewport> MainViewport;
	TWeakPtr<FTheatreViewportClient> MainClient;
	/** Read each layout pass to keep the inset above the bottom drawer; never owned. */
	TWeakPtr<STheatreChipDock> ChipDock;

	FDelegateHandle SelectionChangedHandle;
	FDelegateHandle PilotChangedHandle;
	/** Polls ULevelEditorViewportSettings::bPreviewSelectedCameras (Camera Console open = off) and reconciles on change. */
	FTSTicker::FDelegateHandle GateTickerHandle;
	bool bLastPreviewsAllowed = true;

	/** The widget added to the main viewport overlay (null when no inset is shown). */
	TSharedPtr<SWidget> PipOverlayWidget;
	/** The inset's own viewport; holding this shared ref is what keeps the second render alive. */
	TSharedPtr<STheatreViewport> PipViewport;
	/** The camera the inset is currently previewing. */
	TWeakObjectPtr<AActor> PipCameraActor;

	bool bInitialized = false;
};
