// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Behaviors/ViewportClickBehavior.h"
#include "EditorViewportClient.h"
#include "InputBehaviorSet.h"
#include "UObject/StrongObjectPtr.h"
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
class FTheatreViewportClient : public FEditorViewportClient, public IViewportClickBehaviorTarget
{
public:
	explicit FTheatreViewportClient(const TSharedRef<SEditorViewport>& InEditorViewportWidget);
	virtual ~FTheatreViewportClient() override;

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
	 * What shows where nothing is drawn (no sky mesh: "Hide sky", or a hidden sky dome): the level viewport's colour -
	 * black in perspective, as in Unreal's level editor and in renders. The base class gives a client without a preview
	 * scene a fixed grey (55, 55, 55), which read as a sky that would not hide.
	 */
	virtual FLinearColor GetBackgroundColor() const override;

	/** Draws with EngineShowFlags.Cameras forced off while camera bodies are hidden (see SetCameraBodiesVisible). */
	virtual void Draw(FViewport* InViewport, FCanvas* Canvas) override;

	/** Camera bodies on/off for every Theatre viewport client (main and PIP): shown in Set Design, never in Shot
	 *  Design. Process-wide, so a client created later (a rebuilt viewport, the PIP) follows the current mode. */
	static void SetCameraBodiesVisible(bool bVisible);
	/** Light icons, camera bodies and camera frustums on/off for every Theatre viewport client (the toolbar's Helpers
	 *  toggle); forced at draw time like camera bodies. */
	static void SetHelpersVisible(bool bVisible);
	static bool AreHelpersVisible();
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
	// The gizmo is UE 5.8's ITF gizmo (UEditorTRSGizmo). It does not move anything itself: it
	// drives a UEditorTransformProxy, which reads its position from GetWidgetLocation() and applies
	// every delta through InputWidgetDelta() on the focused viewport client. Both overrides below
	// are therefore on the gizmo's live path, not leftovers from the legacy widget.
	//
	// The gizmo only appears once the mode manager reports a selection - see FTheatreEditorModeManager
	// and the widget gating in Tick().

	/** Place the gizmo at the centroid of GEditor's current selection (not the mode pivot). */
	virtual FVector GetWidgetLocation() const override;

	/**
	 * Gizmo axes. In Local space (chosen, or forced by Scale mode - FEditorModeTools::GetCoordSystem returns
	 * Local whenever the widget mode is Scale) the axes are the rotation of the component the gizmo moves:
	 * the LAST of GatherTransformTargets, standing in for the level editor's "last selected". World space
	 * defers to the base (identity).
	 *
	 * Overridden because the stock Local path (FEditorModeTools::GetCustomCoordinateSystem) does not fit this
	 * shell: it compares against GLevelEditorModeTools(), whose singleton is created in EditorInit() - which
	 * Theatre.exe skips, so the first call hits an ensure and builds a level-editor mode manager on the spot -
	 * and it resolves "last selected" from the typed-element selection, not from the components this client
	 * actually moves. Reading the frame from the same targets as GetWidgetLocation / InputWidgetDelta keeps
	 * the drawn axes and the moved thing the same object by construction.
	 */
	virtual FMatrix GetWidgetCoordSystem() const override;

	/** Only World and Local are offered: anything else (Parent / Explicit) is stored as World. */
	virtual void SetWidgetCoordSystemSpace(ECoordSystem NewCoordSystem) override;

	/** The space the user chose (World / Local), NOT the effective one (Scale mode reports Local regardless). */
	ECoordSystem GetChosenCoordSpace() const;

	/**
	 * Apply an axis delta to the selected prim(s). The base forwards to the active mode (which does
	 * nothing for actors); we move the selected actors' root components (or, if only components are
	 * selected, those components) in world space. USD write-back is deferred to EndTransform so the
	 * stage is written once per drag, not once per frame.
	 */
	virtual bool InputWidgetDelta(FViewport* InViewport, EAxisList::Type CurrentAxis, FVector& Drag, FRotator& Rot, FVector& Scale) override;

	/**
	 * Drag lifecycle. UEditorGizmoStateTarget::BeginUpdate/EndUpdate/CancelUpdate call these through
	 * FEditorModeTools::BeginTransform/EndTransform/OnTransformCanceled. This is the ITF replacement
	 * for TrackingStarted/TrackingStopped, which only ever fire from FMouseDeltaTracker and so never
	 * run while the ITF gizmo owns the drag.
	 */
	virtual bool BeginTransform(const FGizmoState& InState) override;
	virtual bool EndTransform(const FGizmoState& InState) override;
	virtual bool OnTransformCanceled(const FGizmoState& InState) override;
	//~ End FEditorViewportClient interface

	// --- Ctrl+click select vs ctrl+drag manipulate (5.8 ITF gizmo) -----------------
	//
	// The ITF gizmo binds ctrl + LMB/RMB/MMB to "indirect manipulation" (drag an axis without
	// grabbing its handle) via a UViewportClickDragBehavior, which takes mouse capture on the
	// PRESS. Once it holds capture FEditorModeTools::InputKey reports the event handled and
	// FEditorViewportClient::Internal_InputKey returns before StartTrackingDueToInput, so the
	// release is never classified as a click and ProcessClick never runs.
	//
	// The engine resolves this by competition, not by disabling anything: the level editor also
	// registers a UViewportClickBehavior for the same chord, and the two are ordered by capture
	// priority. Pending (pre-threshold) indirect drag sits at DRAG_PRIORITY, one binding step
	// BELOW click; once the cursor passes the behavior's 2px drag threshold the drag re-prices
	// itself at DRAG_CONFIRMED_PRIORITY, one step ABOVE click, and steals the capture. Press and
	// release without moving therefore selects; press and drag manipulates.
	//
	// That competing behavior is registered by SLevelEditor, which this shell is not, so we
	// register our own. This client is its target: OnClickUp routes back into ProcessClick above.
	//
	// Scoped to ctrl+LMB only, so plain clicks and camera navigation stay on the base client's own
	// FMouseDeltaTracker path, untouched.
	//~ Begin IViewportClickBehaviorTarget
	virtual FInputRayHit IsHitByClick(const FInputDeviceRay& InPressPos) override;
	virtual void OnClickDown(const FInputDeviceRay& InClickPos) override {}
	virtual void OnClickUp(const FInputDeviceRay& InClickPos) override;
	virtual void OnStateUpdated(const FInputDeviceState& InInputDeviceState) override;
	//~ End IViewportClickBehaviorTarget

private:
	/** Create the ctrl+click behavior and register it with the mode manager's ITF input router. */
	void RegisterCtrlClickBehavior();
	/** Take it back off the router (destructor). */
	void UnregisterCtrlClickBehavior();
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

	/** Open the undo transaction + reset per-drag state (called from BeginTransform). */
	void BeginGizmoManipulation();
	/** Push the moved transforms to USD (OnObjectPropertyChanged) + close the transaction. */
	void EndGizmoManipulationAndWriteBack();

	/**
	 * Ctrl+click behavior and the one-behavior set/source that publishes it to the input router.
	 * Strong pointers: nothing else in the graph references them, and this client is not a UObject.
	 */
	TStrongObjectPtr<UViewportClickBehavior> CtrlClickBehavior;
	TStrongObjectPtr<UInputBehaviorSet> CtrlClickBehaviorSet;
	TStrongObjectPtr<ULocalInputBehaviorSource> CtrlClickBehaviorSource;

	/** Button + event of the last state change seen by the click behavior, replayed into ProcessClick. */
	FKey CtrlClickButton = EKeys::LeftMouseButton;
	EInputEvent CtrlClickEvent = IE_Released;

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
	/** True between BeginTransform/EndTransform for an active gizmo drag. */
	bool bIsManipulating = false;
	/** Which transform channels changed during the current drag (drives which USD property we write). */
	bool bDragChangedLocation = false;
	bool bDragChangedRotation = false;
	bool bDragChangedScale = false;
	/** Components moved during the current drag; broadcast a property change for each on drag end. */
	TArray<TWeakObjectPtr<class USceneComponent>> DraggedComponents;
};
