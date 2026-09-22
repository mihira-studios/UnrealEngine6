// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "EditorSubsystem.h"
#include "TheatreWaypointEditorSubsystem.generated.h"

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

	/** Append a waypoint at a world position (the placement input's entry point). */
	void PlaceWaypointAt(const FVector& WorldLocation);

	void RemoveWaypointAt(int32 WaypointIndex);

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
	void HandleWaypointsChanged();

	void BeginEditing(UTheatreWaypointTake* Take, int32 SectionIndex);
	void EndEditing();

	/** Redraw the curve preview from the take's current waypoints. */
	void RefreshPreview();

	/** Respawn one handle per waypoint. Only called when the COUNT changes - rebuilding during a
	 *  gizmo drag would destroy the very actor being dragged. */
	void RebuildHandles();
	void DestroyHandles();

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
	TObjectPtr<UTheatreWaypointPathComponent> PathComponent;

	TSharedPtr<FTheatreWaypointPlacementInput> PlacementInput;
	TSharedPtr<SWidget> PanelOverlay;

	FDelegateHandle SelectionChangedHandle;
	FDelegateHandle ObjectPropertyChangedHandle;
	FDelegateHandle WaypointsChangedHandle;

	bool bPlacementArmed = false;
};
