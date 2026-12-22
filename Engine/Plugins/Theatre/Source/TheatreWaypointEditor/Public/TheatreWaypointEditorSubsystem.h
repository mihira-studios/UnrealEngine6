// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "EditorSubsystem.h"
#include "TheatreWaypointEditorSubsystem.generated.h"

class ATheatreWaypointGhost;
class ATheatreWaypointHandle;
class UTheatreWaypointPathComponent;
class UTheatreWaypointTake;
class FTheatreWaypointPlacementInput;
class SWidget;

/**
 * Owns waypoint editing for whichever waypoint section is currently selected on the timeline.
 *
 * Selecting a waypoint section brings up the floating panel, spawns a draggable handle per
 * waypoint, and draws the curve preview; deselecting tears all three down. Nothing here persists:
 * the take's waypoint array is the only durable state.
 */
UCLASS()
class THEATREWAYPOINTEDITOR_API UTheatreWaypointEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/** Declared, and defined in the .cpp, purely so the TSharedPtr<FTheatreWaypointPlacementInput>
	 *  member below is destroyed where that class is complete - it is defined in the .cpp, not here. */
	UTheatreWaypointEditorSubsystem();
	virtual ~UTheatreWaypointEditorSubsystem() override;

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	UTheatreWaypointTake* GetActiveTake() const { return ActiveTake.Get(); }
	int32 GetActiveSectionIndex() const { return ActiveSectionIndex; }
	bool IsEditing() const { return ActiveTake.IsValid() && ActiveSectionIndex != INDEX_NONE; }

	/** While armed, viewport clicks append a waypoint instead of selecting. */
	bool IsPlacementArmed() const { return bPlacementArmed; }
	void SetPlacementArmed(bool bArmed);

	/** Append a waypoint at a world position. */
	void PlaceWaypointAt(const FVector& WorldLocation);

	/**
	 * A placement click (the placement input's entry point). A click on the path splits the leg it
	 * lands on with a new waypoint there; anywhere else appends one at HitLocation.
	 */
	void PlaceWaypointFromClick(const FVector& HitLocation, const FVector& RayOrigin, const FVector& RayDirection);

	void RemoveWaypointAt(int32 WaypointIndex);

	/** Whether the handle for this waypoint is selected in the viewport. */
	bool IsWaypointSelected(int32 WaypointIndex) const;

	/** The waypoint whose handle is the only one selected, or INDEX_NONE. */
	int32 GetSelectedWaypointIndex() const;

	/** Hand the single selected waypoint's direction back to the automatic curve. */
	void ResetSelectedWaypointDirection();

	/** Fires when the edited section changes, or its waypoints are added to / removed from. */
	FSimpleMulticastDelegate OnEditTargetChanged;

private:
	void HandleSectionSelectionChanged();

	/**
	 * Gizmo write-back for a waypoint handle.
	 *
	 * The standalone shell's ITF gizmo never calls AActor::PostEditMove - its own header notes that
	 * TrackingStarted/TrackingStopped "never run while the ITF gizmo owns the drag". What it does do
	 * is broadcast a component transform property change on drag end
	 * (FTheatreViewportClient::EndGizmoManipulationAndWriteBack), so that is what this listens for.
	 */
	void HandleObjectPropertyChanged(UObject* Object, struct FPropertyChangedEvent& Event);

	/** End the session when the shot that owns the edited take is no longer the one loaded. */
	void HandleShotLoaded(class UTheatreShots* Shot);

	/** End the session when the shot is exited to scene view / set design. */
	void HandleShotUnloaded(class UTheatreShots* Shot);

	/** Show the ghost when exactly one waypoint handle is selected, hide it otherwise. */
	void HandleEditorSelectionChanged(UObject* SelectionObject);

	/** Spawn the ghost on Handle, posed from the driven prim. Destroys any previous one. */
	void ShowGhostFor(ATheatreWaypointHandle* Handle);

	/** Re-pose the live ghost. Cheap and safe with no ghost up, so anything that can change where a
	 *  waypoint points - a drag, the Face Path toggle, an offset edit - can just call it. */
	void UpdateGhostPose();
	void DestroyGhost();
	void HandleWaypointsChanged();

	/** The edited take was activated or deactivated: edits lock or unlock, and the preview follows. */
	void HandleActiveStateChanged();

	/** Make Take the timeline's preview take (null clears), restoring the prim the previous preview
	 *  left posed. An inactive edited take is previewed; an active one plays as itself. */
	void SetPreviewTake(UTheatreWaypointTake* Take);

	/** The one selected waypoint handle, or null when none or several are selected. */
	ATheatreWaypointHandle* FindSingleSelectedHandle() const;

	/** Draw the path tangent at the single selected waypoint, or clear it. Cheap and safe to call
	 *  from anything that can move a waypoint or change the selection. */
	void RefreshTangentPreview();

	void BeginEditing(UTheatreWaypointTake* Take, int32 SectionIndex);
	void EndEditing();

	/** Redraw the curve preview from the take's current waypoints. */
	void RefreshPreview();

	/** Respawn one handle per waypoint. Only called when the COUNT changes - rebuilding during a
	 *  gizmo drag would destroy the very actor being dragged. */
	void RebuildHandles();
	void DestroyHandles();

	/** Turn every handle to the path's direction through its waypoint. */
	void ShowHandleDirections();

	void MountPanel();
	void UnmountPanel();

	UWorld* GetEditorWorld() const;

	TWeakObjectPtr<UTheatreWaypointTake> ActiveTake;
	int32 ActiveSectionIndex = INDEX_NONE;

	UPROPERTY(Transient)
	TArray<TObjectPtr<ATheatreWaypointHandle>> Handles;

	UPROPERTY(Transient)
	TObjectPtr<AActor> PreviewActor;

	UPROPERTY(Transient)
	TObjectPtr<ATheatreWaypointGhost> Ghost;

	UPROPERTY(Transient)
	TObjectPtr<UTheatreWaypointPathComponent> PathComponent;

	TSharedPtr<FTheatreWaypointPlacementInput> PlacementInput;
	TSharedPtr<SWidget> PanelOverlay;

	FDelegateHandle SelectionChangedHandle;
	FDelegateHandle ObjectPropertyChangedHandle;
	FDelegateHandle EditorSelectionChangedHandle;
	FDelegateHandle WaypointsChangedHandle;
	FDelegateHandle TakeRemovedHandle;
	FDelegateHandle ActiveStateChangedHandle;
	FDelegateHandle ShotLoadedHandle;
	FDelegateHandle ShotUnloadedHandle;

	bool bPlacementArmed = false;
};
