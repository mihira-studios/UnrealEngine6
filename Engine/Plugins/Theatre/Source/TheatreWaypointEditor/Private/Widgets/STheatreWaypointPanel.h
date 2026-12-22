// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class SVerticalBox;
class UTheatreWaypointEditorSubsystem;
class UTheatreWaypointTake;

/**
 * Floating waypoint panel, mounted top-right over the viewport while a waypoint section is being
 * edited.
 *
 * Reads its state from UTheatreWaypointEditorSubsystem rather than holding any of its own, so a waypoint
 * placed by clicking in the viewport and one deleted from a row both land in the same place.
 */
class STheatreWaypointPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreWaypointPanel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STheatreWaypointPanel() override;

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	/** Rebuild the row list from the edited section's waypoints. */
	void RebuildRows();

	/** One row: index, travel time to this waypoint from the previous one, wait time, speed, delete. */
	TSharedRef<SWidget> BuildRow(int32 WaypointIndex);

	/** One labelled degrees box for a single rotator axis - EAxis::Y tilt (pitch), EAxis::Z turn
	 *  (yaw), EAxis::X roll. */
	TSharedRef<SWidget> BuildOffsetBox(EAxis::Type Axis);

	/** Labels over the row columns, laid out on the same widths as BuildRow. */
	TSharedRef<SWidget> BuildColumnHeader() const;

	/** The path list, its header and legend only show once there is at least one point. */
	EVisibility GetPathListVisibility() const;

	/** Next-step guidance under Add Waypoints; empty once there is nothing to prompt. */
	FText GetPlacementHintText() const;

	/** One sentence saying what the current rotation choice does. */
	FText GetRotationHintText() const;

	/** Every edit control is bound to this - an inactive take is shown but never edited. */
	bool IsTakeEditable() const;

	/** Whether the single selected point sets its own direction. */
	bool IsSelectedPointSteered() const;

	/** What turning the selected point does, or that it already does; empty with none selected. */
	FText GetDirectionHintText() const;

	FReply OnResetDirectionClicked();

	/** Why the controls are disabled; empty while the take is editable. */
	FText GetInactiveWarningText() const;

	UTheatreWaypointEditorSubsystem* GetEditor() const;
	UTheatreWaypointTake* GetTake() const;

	FText GetSummaryText() const;

	void OnPlacementToggled(bool bIsToggled);
	void OnAutoOrientToggled(bool bIsToggled);
	void OnTangentRelativeToggled(bool bIsToggled);
	FReply OnDeleteWaypoint(int32 WaypointIndex);

	/** Deselect the section, which closes the editor and this panel with it. */
	FReply OnCloseClicked();

	/** Push the edited section's path-facing and tangent-lock state onto the toggles, which do not own it. */
	void SyncAutoOrientButton();

	TSharedPtr<SVerticalBox> RowContainer;
	TSharedPtr<class STheatreIconToggleButton> PlacementButton;
	TSharedPtr<class STheatreIconToggleButton> AutoOrientButton;
	TSharedPtr<class STheatreIconToggleButton> TangentRelativeButton;
	FDelegateHandle EditTargetChangedHandle;
};
