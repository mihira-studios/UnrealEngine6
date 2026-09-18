// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Body & Sensor sheet (Viewfinder redesign, Phase 3). Near-verbatim lift of the disabled
// SCameraConsolePanel::BuildBodySection/BuildSensorModeSection -- same catalog (FCameraSensorDB via
// FTheatreCameraConsoleModule::GetSensorCatalog), same live-actor-write-on-select contract
// (CommitSensorMode writes Filmback.SensorWidth/Height directly, no USD commit here -- that's
// Commit Pose's job, same as before), just restyled into sheet chrome and with the two former tabs
// (Body, Sensor/Mode) stacked in one scrollable column instead of a top-level tab switch.
//
// KNOWN SIMPLIFICATION: does not pre-select whichever body/mode the camera's CURRENT Filmback
// dimensions happen to match when the sheet opens -- it always opens with no body selected (search
// box empty, mode list empty) regardless of what's already on the actor. Reverse-matching current
// Filmback dimensions against the catalog is a nice-to-have, not required for a first functional
// pass, and the old panel didn't do this either.

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "CameraConsoleState.h"

struct FCameraBodyEntry;
struct FCameraModeEntry;
class SSearchBox;
template <typename T> class SListView;
class ITableRow;
class STableViewBase;

class SCameraSheetBodySensor : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraSheetBodySensor) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState);

private:
	TSharedRef<ITableRow> OnGenerateBodyRow(TSharedPtr<FCameraBodyEntry> Item, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<ITableRow> OnGenerateModeRow(TSharedPtr<FCameraModeEntry> Item, const TSharedRef<STableViewBase>& OwnerTable);
	void OnBodySelected(TSharedPtr<FCameraBodyEntry> Item, ESelectInfo::Type SelectInfo);
	void OnModeSelected(TSharedPtr<FCameraModeEntry> Item, ESelectInfo::Type SelectInfo);
	void OnBodySearchChanged(const FText& NewText);
	void RebuildBodyList();
	void RebuildModeList();
	void CommitSensorMode(const FCameraModeEntry& Mode);

	TSharedPtr<FCameraConsoleState> State;

	TArray<TSharedPtr<FCameraBodyEntry>> AllBodies;
	TArray<TSharedPtr<FCameraBodyEntry>> FilteredBodies;
	TSharedPtr<SListView<TSharedPtr<FCameraBodyEntry>>> BodyListView;
	TSharedPtr<SSearchBox> BodySearchBox;
	TSharedPtr<FCameraBodyEntry> SelectedBody;

	TArray<TSharedPtr<FCameraModeEntry>> FilteredModes;
	TSharedPtr<SListView<TSharedPtr<FCameraModeEntry>>> ModeListView;
	TSharedPtr<FCameraModeEntry> SelectedMode;
};
