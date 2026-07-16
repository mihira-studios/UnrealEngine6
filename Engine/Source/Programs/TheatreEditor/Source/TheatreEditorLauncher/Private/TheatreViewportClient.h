// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EditorViewportClient.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class SEditorViewport;

/**
 * Viewport client that renders the EDITOR world (EWorldType::Editor), not a
 * preview scene.
 *
 * This is the whole point of the exercise: we pass PreviewScene == nullptr, so
 * FEditorViewportClient::GetWorld() falls back to GWorld (the editor world), and
 * we additionally override GetWorld() to bind explicitly to
 * GEditor->GetEditorWorldContext().World(). Because that world is EWorldType::Editor
 * (not EditorPreview), the Lumen scene's bTrackAllPrimitives gate stays true
 * (see Renderer/Private/Lumen/LumenScene.cpp), so Lumen GI / RTGI are live.
 * FPreviewScene / FAdvancedPreviewScene would create an EditorPreview world and
 * silently disable Lumen tracking, which is exactly what we avoid here.
 */
class FTheatreViewportClient : public FEditorViewportClient
{
public:
	explicit FTheatreViewportClient(const TSharedRef<SEditorViewport>& InEditorViewportWidget);

	/**
	 * Request that the camera frame a USD prim once the stage actor has finished
	 * generating its components. USD stage composition is not instantaneous
	 * (payloads/meshes stream in), so we poll on Tick until the target prim's
	 * component subtree exists and has valid bounds, then FocusViewportOnBox.
	 *
	 * InStageActor is an AUsdStageActor passed as a plain AActor* so this launcher keeps
	 * no compile/link dependency on the USD plugin; GetGeneratedComponent is invoked via
	 * reflection (it is a BlueprintCallable UFUNCTION).
	 */
	void RequestFocusOnPrim(AActor* InStageActor, const FString& InPrimPath);

	// --- Camera pilot (PATH B) ---------------------------------------------------
	//
	// FEditorViewportClient has no SetActorLock/MoveCameraToLockedActor (those live on
	// FLevelEditorViewportClient, which we deliberately do not derive from). We reimplement
	// pilot here: hold a locked actor and, each Tick, drive the view transform from its
	// UCameraComponent (location + rotation + horizontal FOV). This is the launcher half of
	// the viewport-handle bus's pilot ops.

	/** Lock the view to follow InActor's camera each tick; snaps to it immediately. */
	void SetPilotActor(AActor* InActor);

	/** Stop following; leaves the view where it is. */
	void ClearPilotActor();

	/** The actor currently being piloted, or nullptr. */
	AActor* GetPilotActor() const { return PilotedActor.Get(); }

	/** Frame the view on InActor's world bounds (does not enter pilot). */
	void FrameActor(AActor* InActor);

	/**
	 * Broadcast whenever the piloted actor changes (enter, exit, or re-target), AFTER all pilot
	 * state has settled. The PIP controller listens so a pilot change made via the P hotkey
	 * reconciles the inset exactly as a selection change does.
	 */
	FSimpleMulticastDelegate OnPilotActorChanged;

	//~ Begin FEditorViewportClient interface
	virtual UWorld* GetWorld() const override;
	virtual void Tick(float DeltaSeconds) override;
	/**
	 * Click-to-select. FEditorViewportClient::ProcessClick only forwards the click to the
	 * active editor mode (which selects nothing under the default mode); actor selection on
	 * click lives on FLevelEditorViewportClient, which we deliberately do NOT derive from.
	 * We reimplement the level-editor's select-on-click here: resolve the HActor hit proxy,
	 * then drive GEditor's process-global USelection (SelectActor/SelectComponent). Because
	 * the plugin's outliner listens on USelection::SelectionChangedEvent, this one call also
	 * lights up the outliner row and (via the SelectionOutline show flag) the viewport outline.
	 */
	virtual void ProcessClick(FSceneView& View, HHitProxy* HitProxy, FKey Key, EInputEvent Event, uint32 HitX, uint32 HitY) override;

	// --- Transform gizmo (translate / rotate / scale) -----------------------------
	//
	// The transform widget is drawn by the active editor mode's widget helper. The default
	// mode (EM_Default) uses FLevelEditorSelectModeWidgetHelper, whose ShouldDrawWidget()
	// depends on the GLOBAL GCurrentLevelEditingViewportClient (a level-editor viewport we
	// never create) - so in this standalone shell it returns false and NO widget (and no
	// HWidgetAxis hit proxy) is ever drawn, which is why a drag fell through to the camera.
	// The ctor switches the mode manager's default mode to EM_AssetDefault (whose helper
	// FAssetEdModeWidgetHelper::ShouldDrawWidget() is unconditional and needs no LE client),
	// so the widget draws and is hit-testable. These overrides then place the widget on the
	// selection and apply the drag delta to the selected prim (which the base class routes to
	// the mode, which does NOT move actors - actor movement is FLevelEditorViewportClient's job).

	/** Draw the widget at the centroid of GEditor's current selection (not the mode pivot). */
	virtual FVector GetWidgetLocation() const override;

	/**
	 * Apply a widget-axis drag to the selected prim(s). The base forwards to the active mode
	 * (which does nothing for actors); we move the selected actors' root components (or, if no
	 * actor is selected, the selected scene components) in world space. USD write-back is
	 * deferred to TrackingStopped so the stage is written once per drag, not once per frame.
	 */
	virtual bool InputWidgetDelta(FViewport* InViewport, EAxisList::Type CurrentAxis, FVector& Drag, FRotator& Rot, FVector& Scale) override;

	/** Open an undo transaction when a widget-axis drag begins. */
	virtual void TrackingStarted(const struct FInputEventState& InInputState, bool bIsDraggingWidget, bool bNudge) override;

	/** Close the transaction and push the final transform to the USD stage (write-back). */
	virtual void TrackingStopped() override;
	//~ End FEditorViewportClient interface

private:
	/** Copy InActor's current camera view onto this viewport's view transform. */
	void DriveViewFromPilotedActor(float DeltaSeconds);

	/**
	 * Unified pilot teardown: turn the controlling-actor post-process override off, restore the
	 * pre-pilot view, drop the piloted actor, and broadcast. Shared by ClearPilotActor and the
	 * stale-actor branch in Tick so a destroyed camera unwinds identically to a manual exit.
	 */
	void EndPilot();

	/**
	 * The scene components the transform gizmo should manipulate for the current selection:
	 * the root component of each selected actor (moving the whole prim), or - if only
	 * components are selected - those components. Reads GEditor's process-global selection,
	 * which is what click-select and the outliner both drive.
	 */
	void GatherTransformTargets(TArray<class USceneComponent*>& OutTargets) const;

	/** Open the undo transaction + reset per-drag state (called from TrackingStarted). */
	void BeginGizmoManipulation();
	/** Push the moved transforms to USD (OnObjectPropertyChanged) + close the transaction. */
	void EndGizmoManipulationAndWriteBack();

	TWeakObjectPtr<AActor> PendingFocusStageActor;
	FString PendingFocusPrimPath;
	bool bHasPendingFocus = false;
	int32 FocusPollFrames = 0;

	/** Actor whose camera the view follows while piloting (weak: cleared if it dies). */
	TWeakObjectPtr<AActor> PilotedActor;

	/**
	 * Pre-pilot free-cam view, snapshotted the first time we enter pilot and restored on exit so
	 * leaving pilot returns the user to where they were looking. bHasSavedView doubles as the
	 * pilot-session latch (true iff a pilot is active, including one whose camera was destroyed).
	 */
	bool bHasSavedView = false;
	FVector SavedViewLocation = FVector::ZeroVector;
	FRotator SavedViewRotation = FRotator::ZeroRotator;
	float SavedViewFOV = 0.0f;

	// --- Gizmo drag state (one entry per drag) ---
	/** True between TrackingStarted/TrackingStopped for an active widget-axis drag. */
	bool bIsManipulating = false;
	/** Which transform channels changed during the current drag (drives which USD property we write). */
	bool bDragChangedLocation = false;
	bool bDragChangedRotation = false;
	bool bDragChangedScale = false;
	/** Components moved during the current drag; broadcast a property change for each on drag end. */
	TArray<TWeakObjectPtr<class USceneComponent>> DraggedComponents;
};
