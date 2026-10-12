// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// Manual Route editor, C++ service half (Blocking mode actor tab; doc 66 section 9A.3 / 9A.4, build plan C5 / C6 / D2).
//
// The lead's ruling (2026-10-12): "i do need a manual way of adding and tweaking these beats and stacks". Manual edits
// APPLY IMMEDIATELY - written straight to the take's route file, no proposal, no Accept - with normal Ctrl+Z / Ctrl+Y.
//
// This service is the PROJECTION + write path the Slate actor tab (TheatreEditor: STheatreBlockingActorTab) reads:
//   - the selected character's Route take as data (querylib.get_route_take, or the view an edit returns), merged with the
//     BA1 solve prediction (querylib.preview_route_take_solve: arrive times, per-beat status / offset / length);
//   - REAL-mark handles in the viewport (ATheatreGhostActor copies of the character, draggable) and the predicted path
//     line (ULineBatchComponent), exactly BA3b's technique (TheatreBlockingProposal.cpp);
//   - every edit: ONE call to animlib.apply_manual_route_edit (a thin wrapper that runs the existing animlib atomic with
//     save=True and returns the before/after BLOCK snapshots of the files it changed), ONE FCommandChange, restored through
//     animlib.restore_blocking_layers - the BA3 mechanism (Accept -> Ctrl+Z -> Ctrl+Y), verbatim.
//
// Every Python call made from this file goes through TheatreGenAnim::Edit::RunOutsideTransaction (doc 55 F-1/F-2).
// USD stays the source of truth: nothing here is held that the route file does not hold.
// =====================================================================================

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "EditorSubsystem.h"

#include "TheatreRouteEdit.generated.h"

class ATheatreGhostActor;
class AActor;
class AUsdStageActor;
class FJsonObject;
class FJsonValue;
class UTheatreShots;
class ULineBatchComponent;

/** One beat of a mark. Authored fields come from get_route_take / an edit's returned view; the preview fields are merged in
 *  from querylib.preview_route_take_solve and are ABSENT until it has run (and after an edit, until it re-runs). UE conventions. */
struct THEATRE_API FTheatreRouteBeatView
{
	FString Name;
	FString Kind;
	TOptional<double> DurationSeconds;
	bool bElastic = false;
	bool bUntilShotEnd = false;
	TOptional<double> TurnDegrees;
	TOptional<FVector> FaceDirection;
	FString Target;
	FString PlaceRef;
	TOptional<int32> PlaceSlot;
	FString MomentRef;
	FString Provider;
	FString Variant;
	/** Non-empty = the planner will not bake this kind yet (lookAt until spike S4). */
	FString DisabledReason;

	// ---- preview (marks[].beats[] of the solve preview) ----
	/** modeled | partial | ignored. Empty = no preview has covered this beat. */
	FString Status;
	/** The preview's reason text for a partial / ignored beat, e.g. "duration unknown until baked". */
	FString StatusReason;
	/** Seconds from the mark's arrival to this beat's start, and its length. Set only when the preview reports them. */
	TOptional<double> OffsetSeconds;
	TOptional<double> PreviewDurationSeconds;
};

struct THEATRE_API FTheatreRouteMarkView
{
	FString Name;
	int32 Index = 0;
	/** START | PASS | STOP | GOAL | GOAL_PASS (derived by Python). */
	FString Kind;
	bool bHasLocation = false;
	FVector Location = FVector::ZeroVector;

	// Leg INTO this mark (none applies to START). Empty / unset = unauthored.
	FString Gait;
	TOptional<double> TravelSeconds;
	FString LegPath;
	FString EndBehavior;
	TOptional<double> HoldSeconds;
	FString PlaceRef;
	int32 NumEvents = 0;

	TArray<FTheatreRouteBeatView> Beats;

	// ---- preview ----
	TOptional<double> ArriveSeconds;
	TOptional<double> LeaveSeconds;
	TArray<FString> ArriveCaveats;
	/** Preview's leg into this mark: resolved gait and travel seconds, and where the number came from. */
	FString LegResolvedGait;
	TOptional<double> LegSeconds;
	FString LegSource;
	bool bLegInfeasible = false;
};

struct THEATRE_API FTheatreRouteTakeView
{
	bool bValid = false;
	FString TakePath;
	FString DisplayName;
	FString PrimPath;
	FString Body;
	TArray<FTheatreRouteMarkView> Marks;

	// ---- preview ----
	/** True while the merged prediction predates the last edit (it is re-run after the debounce). */
	bool bPreviewStale = false;
	bool bHasPreview = false;
	bool bPreviewOk = false;
	/** Why there is no prediction: a skipped body, < 2 marks, or the solve's failed_stage + message. */
	FString PreviewMessage;
	double PredictedTotalSeconds = 0.0;
	TArray<FVector> Polyline;

	const FTheatreRouteMarkView* FindMark(const FString& MarkName) const
	{
		return Marks.FindByPredicate([&MarkName](const FTheatreRouteMarkView& M) { return M.Name == MarkName; });
	}
};

/** One Route take of the observed prim, for the take selector. */
struct THEATRE_API FTheatreRouteTakeChoice
{
	FString TakePath;
	FString Label;
	FString State;
	bool bCharacter = false;
};

/**
 * Owns the editor-side projection and the write path of the SELECTED character's Route take. Game thread only. Observing is
 * a stack keyed by prim: the actor tab of the Blocking tray begins observing its prim while it exists; handles and the path
 * line exist only while observed, and nothing is read from Python until a tab observes.
 */
UCLASS()
class THEATRE_API UTheatreRouteEditService : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	static UTheatreRouteEditService* Get();

	/** The view's STRUCTURE changed (take selected / edited / reloaded, selection, refusal, busy): rebuild the tab. */
	FSimpleMulticastDelegate OnViewChanged;
	/** Only the preview-derived fields changed (arrive times, beat offsets): the tab's bound texts re-read; no rebuild. */
	FSimpleMulticastDelegate OnPreviewChanged;

	// ---- observing ----
	void BeginObserving(const FString& PrimPath);
	void EndObserving(const FString& PrimPath);
	/** The prim whose take the view shows (the most recent observer). Empty = nothing observed. */
	const FString& GetObservedPrim() const { return ObservedPrim; }

	// ---- read ----
	/** The shot's projected Route takes for the observed prim (TheatreRoute::RefreshProjection's holder). */
	TArray<FTheatreRouteTakeChoice> GetTakeChoices() const;
	const FString& GetSelectedTakePath() const { return SelectedTakePath; }
	void SelectTake(const FString& TakePath);

	const FTheatreRouteTakeView& GetView() const { return View; }
	const FString& GetSelectedMark() const { return SelectedMark; }
	void SelectMark(const FString& MarkName);

	/** The last edit's refusal / failure message (verbatim from Python, traceback stripped). Empty = none. Cleared by the next edit. */
	const FString& GetLastRefusal() const { return LastRefusal; }
	void ClearRefusal();
	/** Show a message the UI itself found (an unparsable number in a field) the way a Python refusal is shown. Nothing is written. */
	void ReportInputError(const FString& Message);
	/** An edit / restore / read is queued or running. */
	bool IsBusy() const { return NumInFlight > 0; }
	/** A manual edit landed while a Blocking agent proposal was open on this shot: it may now be refused at Accept. */
	bool ProposalMayBeRefused() const { return bProposalMayBeRefused; }

	// ---- write: ONE animlib atomic, applied now, ONE undo step ----
	/**
	 * Run Cmd (one of the animlib route atomics, e.g. "animlib.set_route_mark") with Kwargs (its arguments minus stage_path /
	 * shot / save; take_path is filled with the selected take when absent). Returns immediately; the edit runs through the
	 * open-transaction gate. Refused while a bake runs. Label names the undo step.
	 */
	void SubmitEdit(const FString& Cmd, const TSharedRef<FJsonObject>& Kwargs, const FText& Label);

	/** Re-read the selected take (one get_route_take) and schedule the path preview. */
	void RequestReload();

	// ---- called by the undo step (internal) ----
	void HandleRestored(const FString& ShotKeyAtRecord);

private:
	struct FHandle
	{
		TWeakObjectPtr<ATheatreGhostActor> Actor;
		FString MarkName;
		FVector Expected = FVector::ZeroVector;
		bool bCommitInFlight = false;
	};

	bool ResolveContext(UTheatreShots*& OutShot, FString& OutStagePath, FString& OutShotId) const;
	void ObservedChanged();
	void ChooseTakeForObservedPrim();

	/** Parse a take view (get_route_take, or an atomic's return) into View, carrying the old preview over by name. */
	bool ApplyTakeView(const TSharedPtr<FJsonObject>& Root);
	void ClearView();
	/** TheatreRoute::RefreshProjection finished (ours or anyone's): refresh the take selector, re-read if someone else edited. */
	void HandleProjectionChanged();
	/** Remember the projection's input hash of the selected take: a later DIFFERENT hash means an outside edit. */
	void RecordBaselineHash();
	void ReloadNow();
	void SchedulePreview();
	void RunPreview();
	void MergePreview(const TSharedPtr<FJsonObject>& Root);
	bool TickWork(float DeltaTime);

	/** Place a handle per mark of the view. ForceMark (a mark name) is moved to USD's location even if the user dragged it. */
	void SyncHandles(const FString& ForceMark);
	void DestroyHandles();
	void DrawLines();
	void PollSelection();
	void CommitHandleDrag(const FString& MarkName, const FVector& NewLocation);

	void SetRefusal(const FString& Message);

	FString ObservedPrim;
	TArray<FString> Observers;
	TMap<FString, FString> SelectedTakeByPrim;
	FString SelectedTakePath;
	FString SelectedMark;
	FTheatreRouteTakeView View;
	FString LastRefusal;
	int32 NumInFlight = 0;
	bool bProposalMayBeRefused = false;
	bool bReloadQueued = false;
	/** The tab must rebuild (set by anything that changed the view's structure; broadcast from the tick, never mid-callback). */
	bool bViewDirty = false;
	/** "path=state;" of the observed prim's takes, to tell when the selector needs a rebuild. */
	FString TakeChoicesSig;
	/** UTheatreRouteTake::GetInputHash of the selected take when View was last in step with USD. */
	FString ViewInputHash;

	TWeakObjectPtr<UTheatreShots> BoundShot;
	/** The timeline's current shot the last time the tick looked (a pointer compare detects a shot change without Python). */
	TWeakObjectPtr<UTheatreShots> LastSeenShot;
	FDelegateHandle RouteTakesChangedHandle;

	TArray<FHandle> Handles;
	TWeakObjectPtr<AActor> LineHolder;
	TWeakObjectPtr<ULineBatchComponent> Lines;

	FTSTicker::FDelegateHandle TickHandle;
	bool bPreviewPending = false;
	double PreviewDueTime = 0.0;
	FString LastSelectionSig;
};
