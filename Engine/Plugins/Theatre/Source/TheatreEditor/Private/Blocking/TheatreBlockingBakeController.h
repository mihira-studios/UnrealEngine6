// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Input/Reply.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/TheatreTimelineBarTypes.h"

class UTheatreGenAnimBaker;
class UTheatreRouteTake;
class UTheatreShots;
struct FTheatreRouteBatchStatus;

/**
 * choreoGRAPH's timeline-bar buttons (doc 92; lead 2026-10-14: "when the take is dirty and the user hits play, we play the current
 * setup's simulation only. when the user hits record, we sim and then record the take. no consoling things now"). Owned by
 * STheatreBlockingDock, so it lives exactly as long as the bar.
 *
 *  - Rows (P1): one per cast member, with the take the tray shows for it (pinned - a Play preview never moves it).
 *  - Play (P2 / P3): every cast member's take (one each; the selected tab first, then cast order) is classified
 *    (TheatreRouteButtons::Classify): clean plays its recording; dirty (NEVER_BAKED, MISSING_ARTIFACT, STALE, SOLVER_DRIFT) is
 *    simulated in ONE batch on the baker (a kept simulation that still matches is reused); anything else is skipped with its reason.
 *    Then the timeline plays from the playhead - unless Esc cancelled, or every simulation failed.
 *  - Record (P4): every dirty cast take is written in one batch (a kept Play simulation that still matches is written as watched,
 *    else simulate-then-write); FRESH ones are left alone; INVALID & co. are skipped with their reason. One summary toast names every
 *    take written / not activated / skipped / failed / cancelled. Record cannot be undone (doc 92 D5, accepted by the lead).
 *  - While a batch runs: the status line + progress on the bar, the transport locked, Esc cancels (D4: what finished is kept),
 *    leaving the mode cancels and drops every kept simulation.
 *
 * Game thread only.
 */
class FTheatreBlockingBakeController
{
public:
	FTheatreBlockingBakeController();
	~FTheatreBlockingBakeController();

	FTheatreBlockingBakeController(const FTheatreBlockingBakeController&) = delete;
	FTheatreBlockingBakeController& operator=(const FTheatreBlockingBakeController&) = delete;

	/** The bar's Play while the timeline is NOT playing (SCameraConsoleTimelineBar::OnPlayClicked; Pause never reaches here). */
	FReply HandlePlayClicked();
	/** The bar's Record (bound to FTheatreBlockingMode::OnRecordRequested while this controller lives). */
	void HandleRecordClicked();

	/** One row per cast member (doc 92 P1): PrimPath = the slot prim, Take = the take the tray shows for it (explicit, so the clip
	 *  lane can draw a Route take), bSelected = the selected tab, Label = "<name> <middle dot> <badge>". Empty cast = one "Cast" row. */
	TArray<FTheatreTimelineBarRow> BuildRows() const;

	/** The bar's status line / progress while this controller's batch runs (empty / unset otherwise). */
	FText GetStatusText() const;
	TOptional<float> GetProgress() const;
	/** The bar's Record glyph: a Record batch is running. */
	bool IsRecording() const;

	/** The bar's transport lock: a bake, a simulation or a batch owns the clock (the whole editor runs on fake time). */
	static bool IsTransportLocked();

private:
	struct FSkip
	{
		FString Name;
		FString Reason;
	};

	static UTheatreGenAnimBaker* GetBaker();
	static UTheatreShots* GetCurrentShot();
	static void PlayTimeline();
	/** The Route take the tray shows for PrimPath (UTheatreRouteEditService::GetChosenTakeForPrim, pinned); null = none. */
	static UTheatreRouteTake* FindChosenTake(UTheatreShots* Shot, const FString& PrimPath);
	static FString NameOfTake(const FString& TakePath);

	/** Classify every cast member's take for Mode (leaders first, then the selected tab): the takes to queue, the ones skipped. Doc 94
	 *  6.3 rule 2: OutRechecks = the FRESH followers a queued leader pulls in (also in OutQueue, after their leaders) - decided by the
	 *  baker once their leaders ran, never counted as dirty. */
	void GatherCast(bool bRecord, TArray<FString>& OutQueue, TArray<FString>& OutRechecks, TArray<FSkip>& OutSkips);
	bool StartBatch(const TArray<FString>& Queue, const TArray<FString>& Rechecks, bool bRecord);
	void HandleBatchFinished(const FTheatreRouteBatchStatus& Finished);
	void HandleExiting();
	/** Doc 94 S7: tell the clearance service which characters to check (the cast); it refreshes on the next tick. */
	void PushCastToClearance() const;
	/** The Esc scope's cancel: true when it cancelled this controller's batch. */
	bool CancelOurBatch();
	void PopEscape();
	FString GetBadge(const UTheatreRouteTake& Take) const;
	/**
	 * Doc 95 "As built (tray layout + takedown setup)" (lead 2026-10-25: Play refused a hand-placed contact mark five times): before Play /
	 * Record, every tied attacker take that this button would run (dirty by the one rule) has its contact mark re-placed onto the spot the
	 * victim's takedown needs when it is more than 2 cm off - ONE labelled undo step over all of them, logged. True = an edit was submitted:
	 * the button runs again (with the check off) once it has landed.
	 */
	bool ReplaceStaleContactsFirst(bool bRecord);
	/** The button pressed again after the re-place landed: skip the check this once. */
	bool bSkipContactCheck = false;
	FTSTicker::FDelegateHandle DeferredButtonHandle;
	void SetOutcome(const FString& TakePath, const FString& Text);
	static FString JoinSkips(const TArray<FSkip>& Skips);

	/** This controller started the open batch (a console bake's or another bar's is not ours). */
	bool bOurBatch = false;
	bool bOurBatchRecords = false;
	/** Takes the batch was not given (classified Skip), for the summary at its end. */
	TArray<FSkip> PendingSkips;
	uint32 EscapeScopeId = 0;

	/** Last button's "Skipped: ..." / "Failed: ..." per take path, with the take's input hash at that time - an edit (a new hash)
	 *  retires it, so a fixed take never keeps an old failure on its row. */
	struct FOutcome
	{
		FString Text;
		FString InputHash;
	};
	TMap<FString, FOutcome> Outcomes;

	/** Review fix 13: the rows of the current frame (GFrameCounter) - the bar asks per paint, from several lambdas; built once per frame. */
	TArray<FTheatreTimelineBarRow> BuildRowsUncached() const;
	mutable uint64 RowsCacheFrame = TNumericLimits<uint64>::Max();
	mutable TArray<FTheatreTimelineBarRow> RowsCache;

	TWeakObjectPtr<UTheatreGenAnimBaker> BoundBaker;
	FDelegateHandle BatchFinishedHandle;
	FDelegateHandle ExitingHandle;
	FDelegateHandle StateChangedHandle;
};
