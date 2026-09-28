// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "EditorSubsystem.h"
#include "TheatreGenAnimProximityTypes.h"
#include "Blocking/TheatreGenAnimEdit.h"
#include "TheatreGenAnimEditorSubsystem.generated.h"

class ATheatreGenAnimMarkHandle;
class UTheatreGenAnimPathComponent;
class UTheatreGenAnimTake;
class UTheatreShots;
class UTheatreTimeline;
class UTheatreGenAnimBaker;
class FTheatreGenAnimPlacementInput;
class FTheatreGenAnimTrajectoryCache;
class SWidget;

/**
 * Owns the GenAnimTake card for whichever GenAnim timeline section is currently selected (doc 55
 * Phase F, PF18/PF4), the mark handles the card drives (PF5), and the always-on path/ghost drawing
 * (S9/PF12) that runs whether or not a card is open.
 *
 * Structurally mirrors UTheatreWaypointEditorSubsystem (Source/TheatreWaypointEditor) - selecting a
 * GenAnim section brings up the floating card and spawns a draggable handle per mark; deselecting
 * tears the card and handles down but the templated/ghost path drawing for every ACTIVE take keeps
 * running regardless (unlike the waypoint editor, which draws nothing while not editing). Nothing
 * here is durable state: the USD-backed projection (UTheatreGenAnimTake) is the only source of
 * truth, and every mutation goes through TheatreGenAnim::Edit:: (Blocking/TheatreGenAnimEdit.h).
 */
UCLASS()
class THEATREGENANIMEDITOR_API UTheatreGenAnimEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/** Declared, and defined in the .cpp, purely so the TSharedPtr<FTheatreGenAnimPlacementInput>
	 *  and TSharedPtr<FTheatreGenAnimTrajectoryCache> members below are destroyed where those
	 *  classes are complete - see UTheatreWaypointEditorSubsystem for the same pattern. */
	UTheatreGenAnimEditorSubsystem();
	virtual ~UTheatreGenAnimEditorSubsystem() override;

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	UTheatreGenAnimTake* GetCardedTake() const { return CardedTake.Get(); }
	bool IsEditing() const { return CardedTake.IsValid(); }

	/** While armed, viewport clicks append a mark instead of selecting (doc 55 S4.10). */
	bool IsPlacementArmed() const { return bPlacementArmed; }
	void SetPlacementArmed(bool bArmed);

	/** Append a mark at a world position (the placement input's entry point). GOAL semantics: the
	 *  new mark is appended and becomes the new GOAL (animlib.add_gen_anim_mark). */
	void PlaceMarkAt(const FVector& WorldLocationUE);

	const FString& GetSelectedMarkName() const { return SelectedMarkName; }

	/** Select a mark by name - selects its handle (if the card is open) and vice versa
	 *  (doc 55 S4.3: "selecting a row selects its handle and vice versa"). Empty name clears. */
	void SelectMark(const FString& MarkName);

	/** Removes the selected mark. No-op (and no dispatch) if nothing is selected or the selection
	 *  is the START mark - doc 55 S4.10: "disabled for START and when nothing is selected". */
	void DeleteSelectedMark();

	/** One TheatreGenAnim::Edit::ReorderMarks dispatch for the whole new order (doc 55 S4.10: a
	 *  drag-drop reorder computes the full order and issues ONE call, never per intermediate step). */
	void ReorderMarksTo(const TArray<FString>& NewOrder);

	/** "Show other takes" ghost toggle (doc 55 S9). Initialised from
	 *  UTheatreGenAnimSettings::Get().bShowOtherTakesByDefault on first BeginEditing. */
	bool GetShowOtherTakes() const { return bShowOtherTakes; }
	void SetShowOtherTakes(bool bShow);

	/**
	 * Starts a bake of the carded take (the card's "Bake & Play" / "Re-bake" button, doc 55 S4.6).
	 * On success, arranges for the FIRST OnBakeFinished(bSuccess=true, bActivated=true) reported for
	 * that exact take path to snap the timeline to shot start and play - scoped to a bake THIS
	 * subsystem started, so a console- or agent-triggered bake (Theatre.GenAnim.Bake, /exec) never
	 * hijacks playback the way a naive "any successful+activated bake" wire would.
	 */
	bool StartBakeAndPlayWhenDone(FString& OutError);

	/** D10 proximity warnings (doc 55 PF11) computed for the carded take against every other
	 *  active take, refreshed alongside RefreshPathAndGhosts. Empty when no card is open, the
	 *  carded take has no bake record, or nothing is within the warning distance. */
	const TArray<FTheatreGenAnimProximityWarning>& GetProximityWarnings() const { return LastProximityWarnings; }

	/** Fires whenever the carded take, its bake state, or the mark selection changes - i.e.
	 *  whenever the card should reconsider its lock state / mark-order-dependent structure. Rows'
	 *  individual field VALUES are read live every paint by the card regardless of this delegate
	 *  (doc 55 S4.4 pattern, matching STheatreWaypointPanel's row lambdas). */
	FSimpleMulticastDelegate OnCardStateChanged;

	/** OnDone for every GenAnim write the card, the mark handles and viewport placement start. A refusal (bake
	 *  running, stale take, Python error) is kept as GetLastEditError for the card footer; a success clears it. */
	FOnTheatreGenAnimEditDone MakeEditDone();
	const FString& GetLastEditError() const { return LastEditError; }

private:
	void HandleSectionSelectionChanged();
	void HandleShotLoaded(UTheatreShots* Shot);
	/** Marks, paths and handles are shot-scoped: everything drawn is destroyed on exit and rebuilt
	 *  by HandleShotLoaded on the next enter, so no other shot's marks leak into scene/set design. */
	void HandleShotUnloaded(UTheatreShots* Shot);
	/** New map / world torn down: tear down like a shot exit and stay dark until the next shot load. */
	void HandleMapChange(uint32 MapChangeFlags);
	/** The shared teardown behind shot exit and map change: card, handles, subscription, cache, preview actor. */
	void TearDownShotScope();
	void HandleObjectPropertyChanged(UObject* Object, struct FPropertyChangedEvent& Event);
	void HandleEditorSelectionChanged(UObject* SelectionObject);
	void HandleGenAnimTakesChanged();
	void HandleBakeProgress(const FString& TakePath, float Fraction, const FText& Phase);
	void HandleBakeFinished(const FString& TakePath, bool bSuccess, const FString& Error,
		const TArray<FString>& Warnings, const FString& CachePath, bool bActivated);

	void BeginEditing(UTheatreGenAnimTake* Take);
	/** bRefresh=false when the caller redraws itself (BeginEditing) or destroys the drawing (teardown). */
	void EndEditing(bool bRefresh = true);

	void MountCard();
	void UnmountCard();

	/** Respawn one handle per mark. Only called when the ORDERED MARK-NAME LIST changes (doc 55 S9)
	 *  - rebuilding during a gizmo drag would destroy the very actor being dragged. */
	void RebuildHandlesIfOrderChanged();
	void DestroyHandles();
	ATheatreGenAnimMarkHandle* FindHandleForMark(const FString& MarkName) const;

	void EnsurePreviewActor();
	void DestroyPreviewActor();
	/** Rebuilds every drawn entry (carded take's real path, templated/ghost others, proximity
	 *  lines) from the current shot's GenAnimTakes. Runs regardless of whether a card is open. */
	void RefreshPathAndGhosts();

	UWorld* GetEditorWorld() const;
	UTheatreTimeline* GetTimeline() const;
	UTheatreGenAnimBaker* GetBaker() const;

	TWeakObjectPtr<UTheatreGenAnimTake> CardedTake;
	FString SelectedMarkName;
	TArray<FString> LastHandleMarkOrder;
	TArray<FTheatreGenAnimProximityWarning> LastProximityWarnings;

	/** Non-empty iff a bake THIS subsystem started (via StartBakeAndPlayWhenDone) is outstanding;
	 *  holds the take path so HandleBakeFinished can recognise it and only that call auto-plays. */
	FString PendingAutoPlayTakePath;

	UPROPERTY(Transient)
	TArray<TObjectPtr<ATheatreGenAnimMarkHandle>> Handles;

	UPROPERTY(Transient)
	TObjectPtr<AActor> PreviewActor;

	UPROPERTY(Transient)
	TObjectPtr<UTheatreGenAnimPathComponent> PathComponent;

	TSharedPtr<FTheatreGenAnimPlacementInput> PlacementInput;
	TSharedPtr<SWidget> CardOverlay;
	/** TSharedPtr rather than TUniquePtr (F2): a shared pointer's deleter is bound at MakeShared, so the
	 *  UHT-generated constructors in the .gen.cpp never need FTheatreGenAnimTrajectoryCache complete. */
	TSharedPtr<FTheatreGenAnimTrajectoryCache> TrajectoryCache;

	/** The shot currently subscribed to for OnGenAnimTakesChanged, so a shot change can unsubscribe
	 *  from the OLD shot even though FShotPayloadDelegate only hands us the NEW one. */
	TWeakObjectPtr<UTheatreShots> SubscribedShot;

	FDelegateHandle SelectionChangedHandle;
	FDelegateHandle ShotLoadedHandle;
	FDelegateHandle ShotUnloadedHandle;
	FDelegateHandle MapChangeHandle;
	FDelegateHandle ObjectPropertyChangedHandle;
	FDelegateHandle EditorSelectionChangedHandle;
	FDelegateHandle GenAnimTakesChangedHandle;
	FDelegateHandle BakeProgressHandle;
	FDelegateHandle BakeFinishedHandle;

	bool bPlacementArmed = false;
	bool bShowOtherTakes = true;
	/** Set on map change / Deinitialize, cleared by HandleShotLoaded: RefreshPathAndGhosts draws (and spawns the
	 *  preview actor) only while false, so nothing respawns into a world the current shot does not belong to. */
	bool bSuspendedUntilShotLoad = false;

	void ReportEditResult(const FTheatreGenAnimEditResult& Result);
	FString LastEditError;
};
