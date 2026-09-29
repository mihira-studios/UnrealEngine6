// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// DISABLED (Camera Console viewfinder redesign): this 3-tab dock-panel implementation has been
// replaced by SCameraConsoleViewfinder (full-viewport overlay). Kept here, compiled out via
// #if 0/#endif (not /* */ -- the comments below contain their own "*/" sequences that would break
// a naive block-comment wrap), so it can be restored by flipping this to #if 1 and pointing
// FTheatreCameraConsoleModule::ConsolePanel / BuildCameraConsolePanel back at SCameraConsolePanel.
#if 0

// Per-camera console Slate panel (Doc 16). Six collapsible sections -- Body, Sensor/Mode, Lens,
// Pose (+ Aim/Commit), Add Take, Guides -- grouped into 3 tabs (Body & Sensor / Lens & Pose /
// Guides) behind a top-level SWidgetSwitcher (task-prompt tab restructure). Registers itself via
// ITheatreViewportService::RegisterDockPanel on first open
// (FTheatreCameraConsoleModule::OpenConsoleForCamera), matching the Outliner/Asset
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
// FOnClicked lives here (Slate module), NOT in SlateCore's SWidget.h/SCompoundWidget.h chain above --
// needed explicitly now that MakeSegmentedButton's own declaration below names the type directly.
#include "Framework/SlateDelegates.h"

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

// NOTE: ETakeRotationAxis (owned by the parallel task's TakeMode/FTakeControlArbitration.h, which
// does not exist at the time this file was written -- see BuildAddTakeSection's header comment) is
// deliberately NOT forward-declared here. Forward-declaring an enum class requires committing to
// its underlying type, which this file has no way to verify against a header that doesn't exist
// yet. Instead, ReclaimedRotationAxisSelection below is a plain int32 -- this header carries NO
// dependency on that file's existence or declaration at all; only the .cpp's Arm-take call site,
// which already depends on that header for FTakeControlLockState/FCameraTakeRecordingContext, pays
// that cost via a static_cast at the point of use.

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

	/** STheatreHeader's "Hide" button. CLOSES the console outright (there is no minimized/restore
	 *  state for it -- see FTheatreDockPanelDesc::bRegisterChip=false in BuildCameraConsolePanel), it
	 *  does not merely collapse it. Just flips the dock panel closed; FTheatreCameraConsoleModule's
	 *  own WatchForConsoleClose ticker (already running since the console opened) detects that and
	 *  un-pilots the camera + restores Game View on its own -- no duplicate cleanup needed here. */
	FReply OnHideClicked();

	// --- Section builders ---
	TSharedRef<SWidget> BuildBodySection();
	TSharedRef<SWidget> BuildSensorModeSection();
	TSharedRef<SWidget> BuildLensSection();
	TSharedRef<SWidget> BuildPoseSection();
	TSharedRef<SWidget> BuildGuidesSection();
	TSharedRef<SWidget> BuildAddTakeSection();

	// --- Tab restructure (task-prompt) helpers ---
	/**
	 * One segmented-choice button: builds BOTH an active-look and inactive-look STheatreIconButton
	 * up front and visibility-swaps them, because STheatreIconButton's bFlat/DefaultBtnColor are
	 * construction-time SLATE_ARGUMENTs (not attributes) and cannot be re-colored live once built --
	 * same documented limitation and same fix STheatreViewportToolbar::MakeGizmoButton already uses
	 * for its gizmo-mode group (see that file's comment). Used for the 3 tab headers, the
	 * VCam/Controller choice, and the Pitch/Yaw/Roll axis picker -- one shared implementation
	 * instead of three copies of the same swap.
	 */
	TSharedRef<SWidget> MakeSegmentedButton(const FText& Label, TAttribute<bool> IsActiveAttr, FOnClicked OnClickedDelegate);

	/**
	 * One lock-toggle row (Focus Distance / Focal Length): same visibility-swap idiom as
	 * MakeSegmentedButton, but over STheatreIconToggleButton, because the glyph the task asks for
	 * (bullet-prefixed Label) is ALSO a construction-time SLATE_ARGUMENT on that widget -- its own
	 * internal bToggled flip (HandleClicked) reactively re-colors the button but never re-derives
	 * Label text, so a plain single instance cannot show a live-updating glyph. *bUnlockedFlag is
	 * flipped directly by whichever variant is currently visible/clickable.
	 */
	TSharedRef<SWidget> MakeLockToggleRow(const FText& BaseLabel, bool* bUnlockedFlag);

	FReply OnTabHeaderClicked(int32 TabIndex);
	FReply OnVCamTakeClicked();
	FReply OnControllerTakeClicked();
	void OnAutoOrientTakeToggled(bool bNewValue);
	FReply OnReclaimedAxisSelected(int32 AxisOrdinal); // 0=Pitch,1=Yaw,2=Roll -- see ReclaimedRotationAxisSelection
	FReply OnArmTakeClicked();

	/** Exactly one of the two focus-lock toggles held AND Auto-Orient off (task-prompt's enable
	 *  rule for the reclaimed-axis picker). Shared by the picker's IsEnabled_Lambda and by
	 *  OnArmTakeClicked so both agree on when a selected axis is actually meaningful. */
	bool CanEditReclaimedAxis() const;

	/** CameraActor valid AND FTheatreCameraConsoleModule::IsOverlayActiveForCamera says no overlay
	 *  is currently stacked for it. Shared by Arm Take and Pick Target's gates; the D-Pad-Browse
	 *  toggle needs one extra self-exception on top of this (see ToggleControllerBrowse's own
	 *  IsEnabled_Lambda in BuildBodySection) so it can still pop ITSELF back off. */
	bool CanPushNewOverlay() const;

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
	// Axis: 0=Dolly (forward), 1=Truck (right/lateral), 2=Pedestal (up). Directions are derived from
	// the camera's current Yaw only -- Pitch and Roll are neutralized -- so nudging Dolly/Truck always
	// moves along the camera's horizontal facing/lateral axes rather than mixing in whatever tilt or
	// dutch angle happens to be dialed in. Pedestal reduces to world +Z regardless of Yaw.
	TOptional<float> GetLocationComponent(int32 Axis) const;
	void OnLocationComponentChanged(float NewValue, int32 Axis);
	TOptional<float> GetRotationComponent(int32 Axis) const; // 0=Pitch,1=Yaw,2=Roll
	void OnRotationComponentChanged(float NewValue, int32 Axis);

	// GetLocationComponent no longer reads the actor's world X/Y/Z directly (those axes rotate with
	// the camera's Yaw for Dolly/Truck, so there's no fixed "absolute value" to read back). Instead
	// each axis tracks its own running logical coordinate here -- the distance nudged along that
	// axis's direction since the camera was assigned to this panel -- and OnLocationComponentChanged
	// applies the delta between old and new slider value along the axis's current direction vector.
	// Reset to zero in SetCamera so a newly-assigned camera starts each axis at "no offset yet".
	mutable float PoseAxisValue[3] = { 0.f, 0.f, 0.f };

	// Re-centring window anchor for the position sliders (Dolly/Truck/Pedestal), one per axis.
	// Re-anchors to PoseAxisValue whenever that value reaches the edge of the current window, so the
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

	// --- Tab restructure (task-prompt) ---
	/** 0=Body & Sensor (default), 1=Lens & Pose, 2=Guides. Drives the top-level SWidgetSwitcher
	 *  built in Construct(). */
	int32 ActiveTabIndex = 0;

	// --- Add-Take section (task-prompt) ---
	/** Reveals the lock-configuration block when the "Controller" choice is picked; "VCam" clears
	 *  it back to false (see OnVCamTakeClicked/OnControllerTakeClicked). */
	bool bShowControllerTakeConfig = false;

	/** Lock state for the two Take-mode focus toggles. Matches FTakeControlLockState's own field
	 *  names 1:1 (bFocusDistanceUnlocked/bFocalLengthUnlocked) so OnArmTakeClicked can assign them
	 *  straight across with no remapping. Default true (live/unlocked) -- a fresh console session
	 *  starts with neither control held; this is a judgment call (task-prompt disclosed no
	 *  default), recorded here rather than escalated since it's a two-way door local to this file. */
	bool bFocusDistanceUnlocked = true;
	bool bFocalLengthUnlocked = true;

	/** Auto-Orient toggle's own checked state; feeds FTakeControlLockState::bAimLockEnabled. */
	bool bAutoOrientToggled = false;

	/** 0=Pitch,1=Yaw,2=Roll. Plain int, not ETakeRotationAxis -- see the forward-declare comment
	 *  above; only OnArmTakeClicked's TakeMode/FTakeControlArbitration.h-including .cpp body
	 *  static_casts this into the real enum, so this header never needs that not-yet-existing
	 *  header at all. Assumes the parallel task declares Pitch/Yaw/Roll in that ordinal order --
	 *  flagged as a compile-risk item in the task report, cheap to fix (3 int literals) if wrong. */
	int32 ReclaimedRotationAxisSelection = 0;
};

#endif // 0 -- SCameraConsolePanel disabled, see banner comment at top of file
