// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// FTheatreVmBinding — RAII consumer handle onto the VM store. Contract source:
// .crew/design/02-architecture.md, ADR-06 §B. Expansion is per-binding view state
// (two panels must not fight over it); lazy materialization is the union of all
// bindings' holds. This header is pxr-free and compiles against Core alone.
//
// Migration step 5 state: fully implemented (constructor/destructor, delegate relay,
// expansion + materialization-hold bookkeeping). See TheatreUsdStageSync.cpp for the
// bodies — FTheatreVmBinding's methods live there (same translation unit as the sync
// engine's Binding_* hooks they call through the store).
//
// Materialization-hold caveat (recorded, not a defect): the store already materializes
// the whole filtered tree eagerly on attach/resync (step-3 policy — every one of the
// reconciler's 35 existing automation tests depends on that eagerness via BuildInitial's
// nested fixture prims). Step 5 makes the per-binding hold bookkeeping REAL (a genuine
// TSet + a refcounted union threaded through the store, see
// FTheatreUsdStageSync::AddMaterializationHoldInternal/ReleaseMaterializationHoldsInternal)
// so SetExpanded/MaterializeSubtree are honest, forward-compatible calls — but the union
// has no consumer yet (AddSubtree does not gate on it). Wiring the reconciler to skip
// unmaterialized children by default is a LATER phase; the reconciler already carries the
// guards for that (ChildrenById.Find(...) == nullptr ⇒ "never read" throughout
// TheatreVmReconciler.cpp), it is simply never reached from production flows today.

#include "CoreMinimal.h"
#include "TheatreVmTypes.h"

class FTheatreUsdStageVm;

/** RAII consumer handle. Created via Store->CreateBinding(TEXT("StageOutliner")). */
class THEATREUSDOUTLINERVIEWMODELS_API FTheatreVmBinding
{
public:
	~FTheatreVmBinding();                       // unsubscribes, releases materialization holds

	// Non-copyable (matches FTheatreUsdStageVm): an RAII unsubscribe/release handle must
	// never be duplicated — a copy would double-unsubscribe/double-release holds.
	FTheatreVmBinding(const FTheatreVmBinding&) = delete;
	FTheatreVmBinding& operator=(const FTheatreVmBinding&) = delete;

	TheatreVm::FOnVmBatch& OnBatch();           // this binding's delegate (fired after store-level state is consistent)

	// Per-view session state, keyed by FNodeId — survives everything identity survives.
	void SetExpanded(TheatreVm::FNodeId, bool bExpanded);   // also drives lazy materialization (union across bindings)
	bool IsExpanded(TheatreVm::FNodeId) const;

	void MaterializeSubtree(TheatreVm::FNodeId);            // for future search/filter

	/**
	 * Consumers (e.g. FTheatreVmTreeBinder) need read access to the store the binding is
	 * attached to (FindNode/GetChildren/GetRoot) — the binding itself deliberately does not
	 * wrap those reads. Returns null once the store has been torn down.
	 */
	TSharedPtr<FTheatreUsdStageVm> GetStore() const { return Store.Pin(); }

private:
	friend class FTheatreUsdStageVm;            // construct via Store->CreateBinding only

	FTheatreVmBinding(TWeakPtr<FTheatreUsdStageVm> InStore, FName InDebugName);

	/** Relays the store's batch to OwnBatchDelegate — see TheatreUsdStageSync.cpp. */
	void HandleStoreBatch(const TheatreVm::FBatch& Batch);

	TWeakPtr<FTheatreUsdStageVm> Store;
	FName DebugName;

	TSet<TheatreVm::FNodeId> ExpandedNodes;
	TSet<TheatreVm::FNodeId> MaterializationHolds;

	TheatreVm::FOnVmBatch OwnBatchDelegate;
	FDelegateHandle StoreBatchHandle;
};
