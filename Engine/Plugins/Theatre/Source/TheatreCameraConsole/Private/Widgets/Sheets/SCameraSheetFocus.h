// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Focus sheet (Viewfinder redesign). Auto-populated, scrollable Target list of every real actor
// currently trackable in the loaded USD scene (CameraConsoleCameraAccess.h's
// GetTrackableActorsInScene) -- REPLACES the earlier interactive "Pick Target..." click-in-viewport
// flow entirely, per explicit request; FCameraTargetPickContext itself is left untouched in the
// codebase (nothing else currently constructs it), just no longer used from this sheet.
//
// Manual/Tracking segmented control, matching the design exactly: Manual disables (dims) the
// Target list AND both lock cards; Tracking enables them. Locks additionally require a target to
// already be selected -- toggling a lock is a no-op with no target picked yet, even in Tracking
// mode.
//
// Focus Lock and Look Lock drive the live camera's NATIVE per-frame target tracking:
//  - Focus Lock  -> UCineCameraComponent::FocusSettings.FocusMethod = Tracking,
//                   FocusSettings.TrackingFocusSettings.ActorToTrack = the selected target.
//                   The engine itself recomputes focus distance to the target every frame,
//                   including through animation/movement -- no hand-rolled Tick() needed.
//  - Look Lock   -> ACineCameraActor::LookatTrackingSettings.bEnableLookAtTracking = true,
//                   LookatTrackingSettings.ActorToTrack = the selected target. Same story: the
//                   engine's own camera-actor code re-aims every frame.
// Both require a target to be selected first; toggling a lock on with no target selected is a
// no-op (the button is disabled in that state).

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "CameraConsoleState.h"

class ITableRow;
class STableViewBase;
template <typename T> class SListView;

class SCameraSheetFocus : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraSheetFocus) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState);

private:
	TSharedRef<ITableRow> OnGenerateTargetRow(TWeakObjectPtr<AActor> Item, const TSharedRef<STableViewBase>& OwnerTable);
	void OnTargetSelected(TWeakObjectPtr<AActor> Item, ESelectInfo::Type SelectInfo);
	FReply OnDisableTrackingClicked();
	FText GetAimReadoutText() const;

	TSharedRef<SWidget> MakeModeButton(const FText& Label, bool bWantsTracking);
	FReply OnFocusModeButtonClicked(bool bWantsTracking);
	FSlateColor GetModeTint(bool bForTracking) const;
	bool IsTrackingMode() const;
	bool CanUseLocks() const;

	TSharedRef<SWidget> MakeLockCard(const FText& Title, const FText& SubtitleOn, const FText& SubtitleOff, bool FCameraConsoleState::* Field);
	FReply OnLockToggled(bool FCameraConsoleState::* Field);
	/** bEnabled==true only actually engages native tracking if State->TrackingTargetActor is valid --
	 *  see this class's banner comment. */
	void ApplyFocusLock(bool bEnabled);
	void ApplyLookLock(bool bEnabled);

	/** Recomputes Cine->LookatTrackingSettings.RelativeOffset from the tracked target's bounding-box
	 *  centre PLUS the 3 operator-adjustable offset sliders (State->LookLockOffsetForward/Right/UpCm),
	 *  all in the target's own local space. Called from ApplyLookLock(true) (target change/re-lock)
	 *  and directly from each offset slider's OnValueChanged while already locked -- a no-op if Look
	 *  Lock isn't currently on or there's no valid target. */
	void RecomputeLookAtOffset();
	/** Offset slider handler shared by the 3 rows below -- writes NewValueMetres*100 into *Field, then
	 *  recomputes the live offset immediately. */
	void OnLookLockOffsetChanged(float NewValueMetres, float FCameraConsoleState::* Field);
	/** Smooth Transition toggle -- flips State->bSmoothTargetTransition and, if Look Lock is already
	 *  on, re-pushes the new LookAtTrackingInterpSpeed to the live camera immediately rather than
	 *  waiting for the next lock/target change to pick it up. */
	void OnSmoothTransitionToggled(bool bNewValue);
	/** Visible only while a bounding-box-centre look-at point actually exists to offset from --
	 *  Tracking mode, a valid target, and Look Lock all on. Gates the 3 offset-slider rows. */
	bool CanShowLookLockOffsets() const;
	/** Resets all 3 offset sliders to zero and recomputes immediately -- per explicit user request. */
	FReply OnRevertLookLockOffsetClicked();

	TSharedPtr<FCameraConsoleState> State;
	TArray<TWeakObjectPtr<AActor>> TargetActors;
	TSharedPtr<SListView<TWeakObjectPtr<AActor>>> TargetListView;
};
