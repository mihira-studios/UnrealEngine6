// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Per-camera console Slate panel (Doc 16). Five collapsible sections: Body, Sensor/Mode, Lens,
// Pose (+ Aim/Commit), Guides. Registers itself via ITheatreViewportService::RegisterDockPanel on
// first open (FTheatreCameraConsoleModule::OpenConsoleForCamera), matching the Outliner/Asset
// Library/Timeline registration pattern.
//
// Read path (Doc 16 §3.1): resolves the passed prim path to a TheatreVm::FNodeId via the shared
// store, holds a FTheatreVmBinding, and re-reads FindNode(Id) on every relevant batch to detect the
// underlying prim disappearing (stage resync deletes/renames it). Reads NO transform/lens values
// from the store (the VM never carries those) -- those come from the live actor, polled on open and
// while a controller/slider is actively changing them, and from whatever was last committed to USD
// (read back on open so the panel never shows stale values from a previous session).

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "CameraConsoleState.h"
#include "SCameraGuideLayer.h"
#include "TheatreVmTypes.h"

class AActor;
class ACineCameraActor;
class FTheatreVmBinding;
class FTheatreUsdStageVm;
class FCameraMenuNavContext;
struct FCameraBodyEntry;
struct FCameraModeEntry;
class SSearchBox;
template <typename T> class SListView;
class ITableRow;
class STableViewBase;

class SCameraConsolePanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraConsolePanel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Called by FTheatreCameraConsoleModule::OpenConsoleForCamera every time the console is
	 *  (re)opened -- may be the SAME camera re-focused, or a different one. */
	void SetCamera(AActor* InCameraActor, const FString& InPrimPath, TSharedRef<FCameraConsoleState> InState);

private:
	// --- Read path (Doc 16 §3.1) ---
	void OnStoreBatch(const TheatreVm::FBatch& Batch);
	void RefreshFromStore();
	ACineCameraActor* GetCineCameraActor() const;

	// --- Section builders ---
	TSharedRef<SWidget> BuildBodySection();
	TSharedRef<SWidget> BuildSensorModeSection();
	TSharedRef<SWidget> BuildLensSection();
	TSharedRef<SWidget> BuildPoseSection();
	TSharedRef<SWidget> BuildGuidesSection();

	// --- Body / Sensor-Mode pickers ---
	TSharedRef<ITableRow> OnGenerateBodyRow(TSharedPtr<FCameraBodyEntry> Item, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<ITableRow> OnGenerateModeRow(TSharedPtr<FCameraModeEntry> Item, const TSharedRef<STableViewBase>& OwnerTable);
	void OnBodySelected(TSharedPtr<FCameraBodyEntry> Item, ESelectInfo::Type SelectInfo);
	void OnModeSelected(TSharedPtr<FCameraModeEntry> Item, ESelectInfo::Type SelectInfo);
	void OnBodySearchChanged(const FText& NewText);
	void RebuildBodyList();
	void RebuildModeList();
	void CommitSensorMode(const FCameraModeEntry& Mode);
	FReply ToggleControllerBrowse();
	bool IsGamepadAttached() const;

	// --- Lens numeric fields ---
	TOptional<float> GetFocalLength() const;
	void OnFocalLengthChanged(float NewValue);
	TOptional<float> GetFStop() const;
	void OnFStopChanged(float NewValue);
	TOptional<float> GetFocusDistanceCm() const;
	void OnFocusDistanceChanged(float NewValue);
	TOptional<float> GetSensorShiftH() const;
	void OnSensorShiftHChanged(float NewValue);
	TOptional<float> GetSensorShiftV() const;
	void OnSensorShiftVChanged(float NewValue);
	FText GetChannelGlyphForParam(ELogicalParam Param) const;
	bool IsParamHeld(ELogicalParam Param) const;

	// --- Pose section ---
	TOptional<float> GetLocationComponent(int32 Axis) const;
	void OnLocationComponentChanged(float NewValue, int32 Axis);
	TOptional<float> GetRotationComponent(int32 Axis) const; // 0=Pitch,1=Yaw,2=Roll
	void OnRotationComponentChanged(float NewValue, int32 Axis);

	// Re-centring window anchor for the position sliders (X/Y/Z), one per axis. Re-anchors to the
	// camera's current value whenever that value reaches the edge of the current window, so the
	// slider always has room to keep nudging in the same direction rather than clamping at a fixed
	// absolute bound. Mutable: read from a const Min/Max getter bound to the slider, same shape as
	// every other Get* in this section.
	mutable float LocationSliderAnchor[3] = { 0.f, 0.f, 0.f };
	float GetLocationSliderAnchor(int32 Axis) const;
	FReply OnCommitPoseClicked();
	bool IsRecording() const;
	FText GetAimReadoutText() const;
	FSlateColor GetAimReadoutColor() const;
	FReply OnPickTargetClicked();
	FReply OnDisableTrackingClicked();

	// --- Guides section ---
	void OnGuideGridSwitched(bool bRightActive); // false=Thirds, true=Golden
	void OnGuideSafeAreasToggled(bool bToggled);
	void OnGuideAspectMattesToggled(bool bToggled);
	bool CanEnableAspectMattes() const;

	TWeakObjectPtr<AActor> CameraActor;
	FString CameraPrimPath;
	TSharedPtr<FCameraConsoleState> State;

	TSharedPtr<FTheatreVmBinding> VmBinding;
	TheatreVm::FNodeId CameraNodeId = TheatreVm::InvalidNodeId;

	TArray<TSharedPtr<FCameraBodyEntry>> AllBodies;
	TArray<TSharedPtr<FCameraBodyEntry>> FilteredBodies;
	TSharedPtr<SListView<TSharedPtr<FCameraBodyEntry>>> BodyListView;
	TSharedPtr<SSearchBox> BodySearchBox;
	TSharedPtr<FCameraBodyEntry> SelectedBody;

	TArray<TSharedPtr<FCameraModeEntry>> FilteredModes;
	TSharedPtr<SListView<TSharedPtr<FCameraModeEntry>>> ModeListView;
	TSharedPtr<FCameraModeEntry> SelectedMode;

	TSharedPtr<FCameraMenuNavContext> ActiveMenuNavContext; // non-null only while controller-browsing
};
