// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// FTheatreUsdStageSync — the VM store's private sync engine (migration steps 2-3).
// Owns the FUsdListener, the any-thread collector, the game-thread pre-tick drain,
// the Detached/Attaching/Live state machine, and the tree the public store surface
// (FTheatreUsdStageVm) answers reads from.
//
// Design sources (normative): .crew/design/02-architecture.md ADR-02 (listening
// surface), ADR-04 (identity/StoreReset semantics), ADR-05 (threading/drain),
// ADR-06 §A/§D (ownership, selection channel); .crew/design/01-usd-notice-diff-derisk.md
// (notice→diff analysis). This header is Private/ — pxr/UsdWrappers types are allowed
// here but the public headers stay pxr-free.
//
// Step-3 state: the drain routes through FTheatreVmReconciler (TheatreVmReconciler.h).
// Scoped change sets produce granular batches; StoreReset remains for stage-level events
// only, where same-stage resets run the full-tree reconcile so matched IDs survive, and
// only stage-identity changes bump StageEpoch (ADR-04 B1 ruling / R8).
//
// Step-4 state: mutation routing (ADR-07/R5). Session-state ops (SetVisibility/
// SetPayloadLoaded — TheatreVmSessionOps.cpp) are synchronous direct-pxr edits with a
// synchronous FieldsChanged batch; their notice echo is suppressed by delta-compare.
// Structural ops (Request* — TheatreVmStructuralOps.cpp) route through
// UTheatreStatics::TheatreExecutePythonCmd to the theatre_py primlib atomics and are
// notice-confirmed: the reconciled batch is the confirmation, a failed dispatch mutates
// nothing. RequestRename ships disabled — no rename_prim atomic exists (RISK-4).
//
// RequestSetTransform/RequestSetCameraIntrinsics (also TheatreVmStructuralOps.cpp) are
// property-value pass-throughs added alongside the structural four: same notice-confirmed
// routing through UTheatreStatics::TheatreExecutePythonCmd (primlib.set_prim_transform /
// primlib.set_camera_intrinsics), but their args aren't plain strings (vec3/quatf/float), so
// they go through RunStructuralDispatchKw instead of the string-only RunStructuralDispatch.

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"

#include "TheatreStatics.h"			// FPythonArg (RunStructuralDispatchKw's arg types)
#include "TheatreUsdStageVm.h"
#include "TheatreVmPrimSource.h"
#include "TheatreVmReconciler.h"	// FPendingChanges (the collector→drain contract), FTheatreVmTree, LogTheatreVm
#include "TheatreVmTypes.h"

#include "USDListener.h"
#include "UsdWrappers/UsdStage.h"

#include <atomic>

class AUsdStageActor;

#if WITH_DEV_AUTOMATION_TESTS
/**
 * Test seam for the step-4 session ops: when installed (via FTheatreVmTestAccess), the
 * USD-authoring half of SetVisibility/SetPayloadLoaded is replaced by these callbacks
 * (which mutate the synthetic ITheatreVmPrimSource) and the synchronous read-back runs
 * against Source instead of a live stage. The snapshot-update/broadcast/echo-suppression
 * pipeline — the part the DoD tests — is the REAL production code either way; only the
 * pxr authoring itself needs the live editor.
 */
struct FTheatreVmTestSessionBackend
{
	const ITheatreVmPrimSource* Source = nullptr;
	TFunction<bool(const TheatreVm::FNodeSnapshot&, bool /*bVisible*/)> AuthorVisibility;
	TFunction<bool(const TheatreVm::FNodeSnapshot&, bool /*bLoaded*/)> AuthorPayload;
};
#endif	  // WITH_DEV_AUTOMATION_TESTS

/** Store attach state machine (ADR-05: Detached → Attaching → Live). */
enum class ETheatreVmAttachState : uint8
{
	Detached,	  // no stage actor / no stage
	Attaching,	  // a stage transition is flagged; only a gated drain performs the rebuild
	Live		  // tree reflects the attached stage as of the last drain
};

/**
 * Private engine behind FTheatreUsdStageVm. Created once per store by Install(); owned
 * by the store (pimpl). All tree/selection/delegate state lives here; the public store
 * methods (defined in TheatreUsdStageSync.cpp) read it on the game thread only.
 */
class FTheatreUsdStageSync
{
public:
	FTheatreUsdStageSync();
	~FTheatreUsdStageSync();

	FTheatreUsdStageSync(const FTheatreUsdStageSync&) = delete;
	FTheatreUsdStageSync& operator=(const FTheatreUsdStageSync&) = delete;

	/** Creates the sync engine on a freshly constructed store and wires all delegates. */
	static void Install(const TSharedRef<FTheatreUsdStageVm>& Store);

	/**
	 * Explicit game-thread teardown — unhooks every delegate and destroys the listener.
	 * MUST be called (module ShutdownModule) BEFORE the owning reference is dropped: the
	 * LAST store reference can be a TBB notice-callback's pin, in which case the destructor
	 * runs off the game thread and may not do any game-thread-only work.
	 */
	static void Teardown(const TSharedRef<FTheatreUsdStageVm>& Store);

#if WITH_DEV_AUTOMATION_TESTS
	/**
	 * Test-only install: creates the sync engine WITHOUT wiring the editor delegates, the
	 * pre-tick drain, or the USD listener. Automation tests (Tests/
	 * TheatreVmReconcilerTests.cpp) drive ApplyResolved/Drain synchronously against a
	 * synthetic ITheatreVmPrimSource — no live stage, fully deterministic.
	 */
	static FTheatreUsdStageSync* InstallForTest(const TSharedRef<FTheatreUsdStageVm>& Store);
#endif

private:
	friend class FTheatreUsdStageVm;
	friend struct FTheatreVmTestAccess;	   // defined by the automation tests only

	void Initialize(const TSharedRef<FTheatreUsdStageVm>& InOwner);
	void TeardownInternal();

	// --- lifecycle (game thread) ---
	void HandleActorLoaded(AUsdStageActor* InActor);
	void BindActorDelegates(AUsdStageActor* InActor);
	void UnbindActorDelegates();
	void BindListener(const UE::FUsdStage& Stage);

	// --- collector (any thread — no USD reads, no store access; ADR-05) ---
	void CollectObjectsChanged(
		const UsdUtils::FObjectChangesByPath& InInfoChanges,
		const UsdUtils::FObjectChangesByPath& InResyncChanges);
	void FlagStageDirty(const TCHAR* Reason);

	// --- drain (game thread, Slate pre-tick — the only place pending changes apply) ---
	void Drain();
	void ApplyPending(FPendingChanges&& InPending, bool bInStageDirty);

	/**
	 * Stage-resolved apply: the reconcile + prune + broadcast core, factored off the
	 * actor/stage resolution so tests can drive it with a synthetic source.
	 * Source == nullptr means "no stage" (detach). bStageIdentityChanged routes per the
	 * B1 ruling: identity change ⇒ epoch bump + discard-without-matching; otherwise a
	 * pending stage-level reset runs the full-tree reconcile (IDs survive) and scoped
	 * changes run the granular reconcile.
	 */
	void ApplyResolved(FPendingChanges&& InPending, const ITheatreVmPrimSource* Source, bool bStageIdentityChanged);

	// --- broadcast / reentrancy (ADR-03) ---
	void BroadcastResetBatch(bool bSelectionPruned);
	void BroadcastBatch(FTheatreVmReconcileOutcome&& Outcome, bool bSelectionPruned);
	void FlushDeferredMutations();
	void SetSelectionInternal(TConstArrayView<TheatreVm::FNodeId> InSelection, ESelectionSource Source);

	// --- session-state ops (step 4, ADR-07; defined in TheatreVmSessionOps.cpp) ---
	bool SetVisibilityInternal(TheatreVm::FNodeId Id, bool bVisible);
	bool SetPayloadLoadedInternal(TheatreVm::FNodeId Id, bool bLoaded);
	/**
	 * Shared session-op tail: reconcile the info-change delta against Source (updates the
	 * snapshots, delta-compares, assembles FieldsChanged records), then either broadcast
	 * ONE synchronous batch or — inside a deferred round (bCoalescingDeferred) — accrue
	 * into the round's single follow-up FieldsChanged batch (ADR-03).
	 */
	void ApplySessionDelta(FPendingChanges&& Delta, const ITheatreVmPrimSource& Source);

	// --- structural ops (step 4, ADR-07/R5; defined in TheatreVmStructuralOps.cpp) ---
	void RequestDefinePrimInternal(TheatreVm::FNodeId ParentId, const FString& Name, const FString& TypeName, FOnVmOpCompleted OnCompleted);
	void RequestDeleteInternal(const TArray<TheatreVm::FNodeId>& Ids, FOnVmOpCompleted OnCompleted);
	void RequestDuplicateInternal(const TArray<TheatreVm::FNodeId>& Ids, FOnVmOpCompleted OnCompleted);
	void RequestRenameInternal(TheatreVm::FNodeId Id, const FString& NewName, FOnVmOpCompleted OnCompleted);
	/** Property-value pass-throughs (ADR-07 override for the camera console; see TheatreUsdStageVm.h). */
	void RequestSetTransformInternal(TheatreVm::FNodeId Id, const FVector& Location, const FQuat& Rotation, FOnVmOpCompleted OnCompleted);
	void RequestSetCameraIntrinsicsInternal(TheatreVm::FNodeId Id, const TMap<FString, float>& Intrinsics, FOnVmOpCompleted OnCompleted);
	/** Colour tag (ADR 65); string args only, so it goes through RunStructuralDispatch (and its test seam). */
	void RequestSetTagColorInternal(TheatreVm::FNodeId Id, const FString& Key, FOnVmOpCompleted OnCompleted);
	/** Root layer real path of the attached stage — the src_stage/layer_path arg the primlib atomics take. */
	FString ResolveStageRootLayerPath(FString& OutError) const;

	/** One dispatch through UTheatreStatics::TheatreExecutePythonCmd (or the test override). */
	FString RunStructuralDispatch(const FString& Cmd, const TArray<FString>& StringArgs);
	/**
	 * Typed-kwargs sibling of RunStructuralDispatch, for ops whose args aren't plain strings
	 * (vec3/quatf/float) — RequestSetTransform/RequestSetCameraIntrinsics. Calls
	 * UTheatreStatics::TheatreExecutePythonCmd directly; unlike RunStructuralDispatch there is
	 * NO WITH_DEV_AUTOMATION_TESTS override yet (TheatreVmReconcilerTests.cpp's
	 * TestDispatchOverride seam is string-args-only) — a known test-coverage gap, not fixed here.
	 */
	FString RunStructuralDispatchKw(const FString& Cmd, const TArray<FPythonArg>& PosArgs, const TMap<FString, FPythonArg>& KeyArgs);

	/** Drops selection entries whose node no longer resolves (M4: during batch application, before delegates). */
	bool PruneSelectionToLiveNodes();

	// --- binding materialization holds (step 5, ADR-06 §B; FTheatreVmBinding's acquire/
	// release calls, routed through FTheatreUsdStageVm::Binding_*). Refcounted union across
	// every live binding's expansion set + explicit MaterializeSubtree holds. Phase 1: the
	// store already materializes the whole filtered tree eagerly (AddSubtree, step-3 policy),
	// so this union has no consumer yet — see the caveat in TheatreVmBinding.h. It exists so
	// acquire/release is symmetric now and a future phase can gate materialization on it
	// without touching the binding/binder contract.
	void AddMaterializationHoldInternal(TheatreVm::FNodeId Id);
	/**
	 * M5 ruling: no batch, no trimming — the store never proactively frees a de-materialized
	 * subtree; trimming (if ever implemented) happens on the next reconcile that touches it.
	 * Takes an ARRAY, not a set: a binding's expansion hold and its MaterializeSubtree hold
	 * on the SAME node are two independent acquisitions (ADR-06 §B — expansion and explicit
	 * materialization are separate channels) and must decrement the shared refcount once
	 * each; a set would silently under-release a node held via both channels.
	 */
	void ReleaseMaterializationHoldsInternal(TArray<TheatreVm::FNodeId>&& Ids);

private:
	// --- owner (for weak-pin delegate discipline; see TheatreOutliner.cpp:259-295 pattern) ---
	TWeakPtr<FTheatreUsdStageVm> WeakOwner;

	// --- collector state (any thread; PendingLock guards Pending + bStageDirty) ---
	FCriticalSection PendingLock;
	FPendingChanges Pending;
	bool bStageDirty = false;
	std::atomic<bool> bAnyPending{false};

	// --- attach state ---
	std::atomic<ETheatreVmAttachState> AttachState{ETheatreVmAttachState::Detached};
	TWeakObjectPtr<AUsdStageActor> StageActorPtr;	 // game thread
	UE::FUsdStageWeak AttachedStage;				 // game thread (drain only)
	bool bHasAttachedStage = false;					 // game thread — survives AttachedStage weak expiry
	TUniquePtr<FUsdListener> Listener;				 // own instance, never the actor's (ADR-02)
	uint64 StageEpoch = 0;							 // bumps ONLY on stage-identity change (ADR-04/R8)

	// --- tree + identity index (game thread; reconciled by FTheatreVmReconciler) ---
	FTheatreVmTree Tree;

	/**
	 * Snapshots of nodes removed by the batch currently being broadcast — the ADR-03
	 * teardown exception behind FindRemovedNode. Populated for granular batches only
	 * (StoreReset is excluded by contract), freed when the broadcast returns.
	 */
	TMap<TheatreVm::FNodeId, TheatreVm::FNodeSnapshot> RemovedNodes;

	// --- broadcast / reentrancy / selection (game thread) ---
	bool bInDrain = false;
	bool bBroadcasting = false;
	bool bFlushingDeferred = false;	   // FlushDeferredMutations latch — nested entries no-op (ADR-03 cascade bound)
	bool bCoalescingDeferred = false;  // inside a deferred round: selection mutates silently, ONE broadcast at round end
	ESelectionSource CoalescedSelectionSource = ESelectionSource::Programmatic;
	bool bLoggedSlowTaskDefer = false;
	TArray<TFunction<void()>> DeferredMutations;
	TheatreVm::FOnVmBatch OnBatchDelegate;
	FOnVmSelectionChanged OnSelectionChangedDelegate;
	TArray<TheatreVm::FNodeId> Selection;

	// --- binding materialization holds (step 5) — refcounted union, see
	// AddMaterializationHoldInternal/ReleaseMaterializationHoldsInternal above.
	TMap<TheatreVm::FNodeId, int32> MaterializationHoldRefCounts;

	// Session-op field deltas accrued during a deferred round (bCoalescingDeferred), OR-ed
	// per node (ADR-03 rule 5) and emitted as the round's ONE follow-up FieldsChanged batch
	// by FlushDeferredMutations. Order array keeps the broadcast deterministic.
	TMap<TheatreVm::FNodeId, TheatreVm::ENodeField> DeferredSessionFields;
	TArray<TheatreVm::FNodeId> DeferredSessionFieldOrder;

#if WITH_DEV_AUTOMATION_TESTS
	// Test seams (set via FTheatreVmTestAccess only). TestSessionBackend swaps the session
	// ops' pxr authoring for synthetic-source mutation; TestStagePathOverride/
	// TestDispatchOverride let structural-op tests run the full routing (arg assembly,
	// result interpretation, completion callbacks) without an editor stage or Python.
	TOptional<FTheatreVmTestSessionBackend> TestSessionBackend;
	TOptional<FString> TestStagePathOverride;
	TFunction<FString(const FString& /*Cmd*/, const TArray<FString>& /*Args*/)> TestDispatchOverride;
#endif	  // WITH_DEV_AUTOMATION_TESTS

	// --- teardown (written on the game thread by TeardownInternal; read by the destructor,
	// which may run on a TBB worker when a notice-callback pin is the last reference) ---
	std::atomic<bool> bTornDown{false};

	// --- delegate handles ---
	FDelegateHandle OnActorLoadedHandle;
	FDelegateHandle PreTickHandle;
	FDelegateHandle OnStageChangedHandle;
	FDelegateHandle OnActorDestroyedHandle;
	FDelegateHandle OnObjectsChangedHandle;
};
