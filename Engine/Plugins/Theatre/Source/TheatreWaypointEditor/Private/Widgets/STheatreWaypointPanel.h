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

	/** One row: index, travel time to the next waypoint, wait time, delete. */
	TSharedRef<SWidget> BuildRow(int32 WaypointIndex);

	UTheatreWaypointEditorSubsystem* GetEditor() const;
	UTheatreWaypointTake* GetTake() const;

	FText GetSummaryText() const;

	void OnPlacementToggled(bool bIsToggled);
	FReply OnDeleteWaypoint(int32 WaypointIndex);

	TSharedPtr<SVerticalBox> RowContainer;
	TSharedPtr<class STheatreIconToggleButton> PlacementButton;
	FDelegateHandle EditTargetChangedHandle;
};
