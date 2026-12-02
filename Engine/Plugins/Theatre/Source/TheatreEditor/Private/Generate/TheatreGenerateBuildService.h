// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// =====================================================================================
// Generate It build service (doc 140 section 2): the agent request / NDJSON stream / version finish, OUT of the window.
//
// Before: STheatreGenerateWindow owned the request, and closing the window stopped the build. Now this editor subsystem
// owns every build, so a build runs without any tab (the on-seed v001 builds, doc 140 ruling 2) and a tab only ATTACHES
// to the running job for its key (its steps, Stop).
//   - FIFO queue (FTheatreGenerateQueue), ONE job in flight; the user's own "Generate version vN" goes through it too.
//   - A job = generate_session_open (describe=True, for context.asset) -> generate_version_begin -> the chat request
//     (wire format of doc 135 s4, unchanged except `context.reference_images`, sent only when the user added some) ->
//     FTheatreGenerateStreamMapper -> generate_version_finish(ready|failed|stopped) -> OnVersionReady / OnBuildStateChanged.
//   - On seed (UTheatreDressingProposalService::Seed): EnqueueSeedBuilds - v001 for each script prop with a catalog
//     category, once per code, skipped when its session already has a building / ready version (describe=False check).
//   - Engine exit: the request is cancelled with NO Python; the row stays `building` and the tab marks it stopped on its
//     next open (FinishStaleBuildingRows, which asks IsBuildingVersion first).
//   - After Approve (the user's action in the tab): SweepAfterApprove swaps the sequence's stand-ins of that code through
//     the existing blockout tag sweep (doc 140 s4), one undoable transaction, refusals shown.
// Game thread only. Nothing here approves, publishes or accepts.
// =====================================================================================

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "EditorSubsystem.h"
#include "Generate/TheatreGenerateBuildModel.h"
#include "Interfaces/IHttpRequest.h"
#include "TheatreAssetGenerate.h"

#include "TheatreGenerateBuildService.generated.h"

class FJsonObject;
class FTheatreAgentTurn;
class IConsoleObject;
struct FTheatreDressingView;

/** The in-flight job, as a tab reads it. */
struct FTheatreGenerateActiveJob
{
	FTheatreGenerateTarget Target;
	/** 0 until generate_version_begin answered. */
	int32 Version = 0;
	FString Direction;
	FString DraftLayer;
	FTheatreGenerateStreamMapper Mapper;
};

/** The last outcome of a key's build, for the tab's banner. */
struct FTheatreGenerateOutcome
{
	FString Text;
	bool bError = false;
};

DECLARE_MULTICAST_DELEGATE_TwoParams(FTheatreGenerateVersionReady, const FTheatreGenerateTarget& /*Target*/, int32 /*Version*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FTheatreGenerateKeyChanged, const FString& /*Key*/);

UCLASS()
class UTheatreGenerateBuildService : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	static UTheatreGenerateBuildService* Get();

	struct FRequest
	{
		FTheatreGenerateTarget Target;
		/** The user's direction ("" = from the description only). Ignored for seed jobs (built when the job starts). */
		FString Direction;
		/** Absolute image paths for context.reference_images (doc 140 s6); empty = the field is not sent. */
		TArray<FString> ReferenceImages;
		/** An on-seed v001: re-checks the skip rule when it starts, and its direction is MakeSeedDirection. */
		bool bSeed = false;
		FString SeedSequence;
		FString SeedProposalId;
		/** MakeSeedBrief of the proposal entry: name, stand-in size, research reason. */
		FString SeedBrief;
	};

	/** Queue a build. False + OutError when the key is already queued or building, or the target is malformed. */
	bool Enqueue(const FRequest& Request, FString& OutError);

	/** Doc 140 s2, called after the seed's ApplyView. Returns how many builds were queued; OutSkipped = codes "already built". */
	int32 EnqueueSeedBuilds(const FTheatreDressingView& View, TArray<FString>* OutSkipped = nullptr);

	/** The user's Stop: the in-flight job for Key is cancelled and its version marked stopped; a queued one is dropped. */
	void Stop(const FString& Key);

	bool IsBuilding(const FString& Key) const { return Queue.IsActive(Key); }
	bool IsQueued(const FString& Key) const { return Queue.IsPending(Key); }
	int32 GetQueuePosition(const FString& Key) const { return Queue.PendingPosition(Key); }
	/** The asset whose job is in flight (empty when none): a tab's "queued behind X". */
	FString GetActiveName() const;
	/** True only while Key's in-flight job has begun Version (a tab must not mark that row stale). */
	bool IsBuildingVersion(const FString& Key, int32 Version) const;
	/** The in-flight job when it is Key's, else null. */
	const FTheatreGenerateActiveJob* GetActiveJob(const FString& Key) const;

	const FTheatreGenerateKeySummary* FindSummary(const FString& Key) const { return Summaries.Find(Key); }
	/** A tab read the session: keep the panel's status current. */
	void NoteSession(const FString& Key, const TArray<FTheatreGenerateVersion>& Versions);
	/** generate_approve succeeded in a tab this session (the panel says "published" before the view re-reads it). */
	void NoteApproved(const FString& Key) { Approved.Add(Key); OnBuildStateChanged.Broadcast(Key); }
	bool WasApproved(const FString& Key) const { return Approved.Contains(Key); }
	/** The last finished build's message for Key; consumed by the tab that shows it. */
	bool TakeOutcome(const FString& Key, FTheatreGenerateOutcome& Out) { return Outcomes.RemoveAndCopyValue(Key, Out); }

	/** The reference strip (doc 140 s6): per key, this editor session only. */
	const TArray<FString>& GetReferences(const FString& Key) const;
	void SetReferences(const FString& Key, TArray<FString> Paths);

	/**
	 * Doc 140 s4, after a successful generate_approve of a props asset: plan_blockout_sweep on the open stage with
	 * {code: {props, category, code, "uniform-or-none"}}; apply only when the plan has prims for that code, inside ONE
	 * undoable transaction. Refusals / flags are shown as a notification; nothing is forced. Also the console twin
	 * Theatre.Generate.Swap <category> <code>.
	 */
	static void SweepAfterApprove(const FTheatreGenerateTarget& Target);

	/** Version ready (an attached tab reloads; the host opens the tab). */
	FTheatreGenerateVersionReady OnVersionReady;
	/** Queued / started / finished / dropped / approved: the panel and the tab re-read. */
	FTheatreGenerateKeyChanged OnBuildStateChanged;
	/** The in-flight job's steps changed (the attached tab's progress list). */
	FTheatreGenerateKeyChanged OnJobStepsChanged;

private:
	void ScheduleStartNext();
	bool TickStartNext(float DeltaTime);
	void StartNext();
	/** A job that could not get as far as the request: record why, end it, start the next. */
	void FailBeforeRequest(const FString& Key, const FString& Reason, bool bError = true);
	bool SendRequest(const FRequest& Request, const TSharedRef<FJsonObject>& AssetJson, const FString& ProjRoot, FString& OutError);
	void HandleStreamEvent(const TSharedPtr<FJsonObject>& Event);
	/** The stream reached an outcome (the mapper's) or was stopped: finish the version, tell everyone, start the next. */
	void CompleteActive(bool bStoppedByUser);
	/** Stop listening: cancel the HTTP request (its callbacks become no-ops) and end the agent turn. */
	void ReleaseRequest(bool bCancelHttp);
	bool CallGenerate(const FString& Command, const TSharedRef<FJsonObject>& Kwargs, FString& OutJson, FString& OutError) const;
	void FinishVersion(int32 Version, ETheatreGenerateState State, FString& OutError);
	void RefreshSummary(const FString& Key, const TSharedRef<FJsonObject>& BaseKwargs);

	// --- remembering a sequence's script props, and rebuilding their tabs on reopen (doc 140 s3) ---
	void RememberScriptProps(const FString& SequenceDir, const TArray<FTheatreGenerateTarget>& Targets);
	bool TickWatchSequence(float DeltaTime);
	void RestoreTabsFor(const FString& SequenceDir);

	FTheatreGenerateQueue Queue;
	TMap<FString, FRequest> PendingRequests;

	/** The in-flight job (valid while Queue.HasActive()). */
	TUniquePtr<FTheatreGenerateActiveJob> Active;
	TSharedPtr<FJsonObject> ActiveKwargs;
	TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> ActiveRequest;
	TSharedPtr<bool, ESPMode::ThreadSafe> ActiveCancelled;
	TSharedPtr<FTheatreAgentTurn, ESPMode::ThreadSafe> ActiveTurn;
	uint32 RequestSerial = 0;

	TMap<FString, FTheatreGenerateKeySummary> Summaries;
	TMap<FString, FTheatreGenerateOutcome> Outcomes;
	TMap<FString, TArray<FString>> References;
	TSet<FString> Approved;

	FTSTicker::FDelegateHandle StartTicker;
	FTSTicker::FDelegateHandle WatchTicker;
	FString WatchedRootLayer;
	FString WatchedSequenceDir;
	TSet<FString> RestoredSequences;
	IConsoleObject* SwapCommand = nullptr;
};
