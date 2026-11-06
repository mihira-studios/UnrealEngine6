// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// Blocking proposal layer, C++ half (BA3b; doc 80b section 8, design record .crew/design/80b-BA3-proposal-layer.md).
//
// The proposal itself lives in Python module state (theatre_py animlib/_blocking_proposal.py). Everything here is a
// PROJECTION of it, exactly as UTheatreRouteTake is a projection of Route files:
//   - UTheatreBlockingProposalLibrary::NotifyProposalChanged: the Python -> C++ "something changed" ping.
//   - UTheatreBlockingProposalService: reads querylib.get_blocking_proposal (+ preview_blocking_proposal), keeps the
//     parsed view the Slate tray reads, draws ghost marks + the ghost path, turns a ghost drag into a hand-edit op,
//     and runs Accept / Reject with ONE undo step for Accept.
//
// Every Python call made from this file goes through TheatreGenAnim::Edit::RunOutsideTransaction (the GenAnim gate):
// each proposal read and write replays the op list through the real atomics in memory, and a write recorded inside an
// open UE transaction would be replayed by the USD transactor into the wrong edit target on undo (doc 55 F-1/F-2).
// =====================================================================================

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "EditorSubsystem.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "TheatreBlockingProposal.generated.h"

class ATheatreGhostActor;
class AUsdStageActor;
class UTheatreShots;
class AActor;
class ULineBatchComponent;

/** One mark of a proposed take, from querylib.get_blocking_proposal (takes[].marks[]). UE world cm. */
struct THEATRE_API FTheatreProposalMark
{
	/** Handle (@mark3) for a mark the proposal creates, else the real mark name (m003). Key everything by this. */
	FString Ref;
	FString Name;
	/** added | changed | unchanged */
	FString Status;
	int32 Index = 0;
	bool bHasLocation = false;
	FVector Location = FVector::ZeroVector;
	FString Gait;
};

struct THEATRE_API FTheatreProposalTake
{
	/** Handle (@take1) for a take the proposal creates, else its composed take path. */
	FString TakeRef;
	FString TakePath;
	FString PrimPath;
	FString Body;
	bool bCreated = false;
	TArray<FTheatreProposalMark> Marks;
};

struct THEATRE_API FTheatreProposalChange
{
	/** The Python `change` kind, e.g. mark_added, mark_changed, take_created; or, for a take-level setting the Python diff
	 *  does not list (follow, bank, camera follow, clearance, camera aim), the op's atomic name, e.g. set_route_follow. */
	FString Kind;
	/** One human line for the tray. */
	FString Text;
};

/**
 * Path prediction for one proposed take (preview_blocking_proposal previews[]): the BA1 solve for a CHARACTER take
 * (`result`), or the kinematic evaluation for a PROP / CAMERA take (`kinematic`, querylib.preview_route_kinematic's
 * shape evaluated on the PROPOSED state - the only path a convoy follower or a follow camera has).
 */
struct THEATRE_API FTheatreProposalPathPreview
{
	FString TakeRef;
	FString PrimPath;
	/** character | prop | camera (empty when the row did not say). */
	FString Body;
	/** True = a kinematic row (prop / camera): Polyline is the per-frame path, Message the reason it cannot record. */
	bool bKinematic = false;
	/** Non-empty = this take was not previewed (< 2 marks, an unresolvable place...). */
	FString Skipped;
	bool bOk = false;
	/** failed_stage + message of a solve that failed, or a kinematic take's not-bakeable reason (a finding, not an error). */
	FString Message;
	/** Kinematic rows: the amber sentences (ground clearance lift, bank, warnings), shown as they are. */
	TArray<FString> Notes;
	TArray<FVector> Polyline;
	/** Solver mark i -> the proposal's mark ref (so a predicted time maps back to its ghost). */
	TArray<FString> MarkRefs;
	TArray<double> ArriveSeconds;
	/** Per solver mark: the arrive time carries the BA1 `unsynchronised` caveat (it follows a moment chip). */
	TArray<bool> ArriveUnsynchronised;
	double TotalSeconds = 0.0;
};

/** The shot's open proposal as the tray / ghosts read it. bValid false = no open proposal. */
struct THEATRE_API FTheatreProposalView
{
	bool bValid = false;
	FString ProposalId;
	FString Summary;
	int32 Revision = 0;
	int32 NumOps = 0;
	bool bAcceptReady = false;
	/** True when the replay produced a proposed model (integrity present); false = the proposal is BROKEN. */
	bool bReplayed = false;
	TArray<FString> AcceptBlockers;
	/** Non-empty = the proposal is BROKEN: "op N: error". */
	FString Broken;
	/** Layer paths whose blocks changed outside the proposal since it was built. */
	TArray<FString> BaseChanged;
	TArray<FTheatreProposalChange> Changes;
	TArray<FTheatreProposalTake> Takes;
	TArray<FTheatreProposalPathPreview> Previews;
};

/**
 * Python entry point (theatre_py utils/ue_bridge.notify_blocking_proposal_changed): "this shot's proposal changed".
 * Returns nothing, on purpose: UE Python treats a bool return plus out-params as a success flag, and a void,
 * no-out-param function has no such shape to get wrong. The broadcast happens on the NEXT tick - Python is never
 * re-entered from inside the notify, which fires in the middle of a propose/accept call.
 */
UCLASS()
class THEATRE_API UTheatreBlockingProposalLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Python: unreal.TheatreBlockingProposalLibrary.notify_proposal_changed(stage_path, shot, proposal_id, revision, status)
	 * Status: open | accepted | rejected.
	 */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Blocking", meta = (CallInEditor = "true"))
	static void NotifyProposalChanged(const FString& StagePath, const FString& Shot, const FString& ProposalId, int32 Revision, const FString& Status);
};

DECLARE_MULTICAST_DELEGATE(FTheatreBlockingProposalViewChanged);

/**
 * Owns the editor-side projection of the current shot's Blocking proposal. Game thread only.
 * Observing is reference counted: the Blocking tray's proposal panel holds one while it exists; ghosts and path lines
 * exist only while observed, and a proposal is only READ (a full in-memory replay) while observed.
 */
UCLASS()
class THEATRE_API UTheatreBlockingProposalService : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	static UTheatreBlockingProposalService* Get();

	/** Fires whenever the view (or its preview, or the busy state) changed. */
	FTheatreBlockingProposalViewChanged OnViewChanged;

	const FTheatreProposalView& GetView() const { return View; }
	/** An Accept / Reject is in flight (deferred behind an open transaction, or running). */
	bool IsBusy() const { return bBusy; }

	void BeginObserving();
	void EndObserving();

	/** Re-read the proposal through the transaction gate (coalesced: at most one read queued). */
	void RequestRefresh();

	/** The tray's buttons. Accept runs only when the view says accept_ready, with the revision the tray SHOWS. */
	void Accept();
	void Reject();

	/** From the library. */
	void HandleNotify(const FString& StagePath, const FString& Shot, const FString& ProposalId, int32 Revision, const FString& Status);

	/** Instrumentation sink (doc 80b item 8): one timed proposal-related Python call. Logged at Verbose; summarised once at Log. */
	void RecordCall(const TCHAR* Label, double Ms, int32 Notices);

private:
	struct FKnownProposal
	{
		FString ProposalId;
		int32 Revision = 0;
		bool bOpen = false;
	};

	struct FGhost
	{
		TWeakObjectPtr<ATheatreGhostActor> Actor;
		FString TakeRef;
		FString MarkRef;
		FString Status;
		/** Where the proposal says this mark is; a drag is "actor location != this". */
		FVector Expected = FVector::ZeroVector;
		bool bCommitInFlight = false;
	};

	struct FCallStat
	{
		int32 Count = 0;
		double TotalMs = 0.0;
		double MaxMs = 0.0;
		int32 Notices = 0;
	};

	// ---- reading ----
	/** Key into Known for (stage, shot): the exact normalised match, else the only entry for that shot id (Python and the
	 *  stage actor may spell the same scene path differently). Empty = none. */
	FString FindKnownKey(const FString& StagePath, const FString& ShotId) const;
	bool ResolveContext(UTheatreShots*& OutShot, FString& OutStagePath, FString& OutShotId) const;
	void DoRefresh();
	void ClearView(const TCHAR* Why);
	void SchedulePreview();
	void RunPreview();
	bool TickWork(float DeltaTime);

	// ---- ghosts / path ----
	void SyncGhosts();
	void DestroyGhosts();
	void DrawPaths();
	void CommitGhostDrag(FGhost& Ghost, const FVector& NewLocation);

	// ---- instrumentation (doc 80b: each propose replays the whole list and fires stage notices twice) ----
	void BindNoticeCounter(UTheatreShots* Shot);
	void UnbindNoticeCounter();
	void LogProposalSummary(const TCHAR* Outcome);

	FTheatreProposalView View;
	TMap<FString, FKnownProposal> Known;
	int32 ObserverCount = 0;
	bool bBusy = false;
	bool bRefreshQueued = false;
	bool bNotifyTickQueued = false;

	TArray<FGhost> Ghosts;
	TWeakObjectPtr<AActor> PathHolder;
	TWeakObjectPtr<ULineBatchComponent> PathLines;

	FTSTicker::FDelegateHandle TickHandle;
	int32 PreviewedRevision = -1;
	FString PreviewedProposalId;
	double PreviewDueTime = 0.0;
	bool bPreviewPending = false;

	TWeakObjectPtr<AUsdStageActor> NoticeActor;
	FDelegateHandle NoticeHandle;
	int32 NoticeCount = 0;
	int32 NoticesAtLastNotify = 0;

	FString StatsProposalId;
	double StatsFirstSeen = 0.0;
	TMap<FString, FCallStat> Stats;
};
